#include "project-budget.h"
#include "workspace-permissions.h"
#include <cmath>

namespace {
void need(bool valid, const QString &message) { if (!valid) throw Failure(message); }
bool integer(const QJsonValue &value, bool signedValue = false) {
    const double number = value.toDouble();
    return value.isDouble() && std::isfinite(number) && std::floor(number) == number &&
        std::abs(number) <= ProjectBudget::MaximumMicros && (signedValue || number >= 0);
}
}
qint64 ProjectBudget::parseAmount(const QString &text) {
    const auto match = QRegularExpression("^([0-9]{1,10})(?:\\.([0-9]{1,6}))?$").match(text.trimmed());
    need(match.hasMatch(), "请输入非负金额，最多6位小数");
    const auto whole = match.captured(1).toLongLong();
    const auto fraction = match.captured(2).leftJustified(6, '0').toLongLong();
    const qint64 result = whole * 1000000LL + fraction;
    need(result <= MaximumMicros, "金额超过可精确记录的范围");
    return result;
}
QString ProjectBudget::decimalAmount(qint64 micros) {
    need(micros >= -MaximumMicros && micros <= MaximumMicros, "金额超过可精确记录的范围");
    const bool negative = micros < 0;
    const auto magnitude = negative ? -micros : micros;
    auto fraction = QString::number(magnitude % 1000000).rightJustified(6, '0');
    while (fraction.endsWith('0')) fraction.chop(1);
    return (negative ? "-" : "") + QString::number(magnitude / 1000000) + (fraction.isEmpty() ? "" : "." + fraction);
}
QString ProjectBudget::displayAmount(const QJsonValue &value, const QString &currency) {
    if (!integer(value, true)) return "待核对";
    return (currency == "USD" ? "US$" : "¥") + decimalAmount(qint64(value.toDouble()));
}
Object ProjectBudget::row(const Object &snapshot, const QString &currency) {
    for (const auto &value : snapshot["budgets"].toArray()) if (value.toObject()["currency"] == currency) return value.toObject();
    return {};
}
Object ProjectBudget::validateRow(const Object &value, const QString &currency) {
    need(value["currency"] == currency && QStringList{"CNY", "USD"}.contains(currency) && value["configured"].isBool() && value["enabled"].isBool(), "项目费用回执格式无效");
    need(integer(value["revision"]), "项目费用版本无效");
    // Old cap fields are accepted for compatibility, never interpreted as spending permission.
    for (const auto key : {"metered_amount_micros", "committed_amount_micros", "reserved_amount_micros"})
        need(integer(value[key]), "项目费用金额回执无效");
    for (const auto key : {"released_amount_micros", "actual_charge_micros", "refund_amount_micros"})
        if (value.contains(key)) need(value[key].isNull() || integer(value[key]), "项目费用核对金额无效");
    return value;
}
Object ProjectBudget::validateSnapshot(const Object &value, const QString &projectId) {
    need(value["schema"] == "desktop-project-budgets/1" && value["project_id"] == projectId && value["budgets"].isArray() && value["budgets"].toArray().size() == 2, "项目费用回执与当前项目不符");
    for (const auto currency : {"CNY", "USD"}) {
        const auto current = validateRow(row(value, currency), currency);
        need(!current.contains("project_id") || current.value("project_id") == projectId, "项目费用分币种回执与当前项目不符");
    }
    return value;
}
Object ProjectBudget::validateDirectorConfig(const Object &value) {
    need(value["schema"] == "desktop-director-config/1" && value["configured"].isBool(), "导演引擎配置回执无效，请稍后重试");
    need(value["configured"].toBool(), "导演引擎暂未就绪，请稍后重试");
    const auto currency = value["currency"].toString();
    need(QStringList{"CNY", "USD"}.contains(currency), "导演引擎计费币种尚未核实，请稍后重试");
    need(value["model_label"].isString(), "导演引擎名称回执无效，请稍后重试");
    auto label = Access::publicText(value["model_label"].toString()).simplified();
    if (label.isEmpty() || label.size() > 80 || label.contains(QRegularExpression("[<>\\x00-\\x1f\\x7f]"))) label = "导演引擎";
    Object result{{"schema", "desktop-director-config/1"}, {"configured", true}, {"model_label", label}, {"currency", currency}};
    if (value.contains("orchestration")) {
        need(value["orchestration"] == "harness-v1" && label == "Sonnet 5.5", "导演编排能力回执无效，请稍后重试");
        result["orchestration"] = value["orchestration"];
        if (value.value(WorkspacePermissions::capability) == WorkspacePermissions::capabilityVersion)
            result[WorkspacePermissions::capability] = WorkspacePermissions::capabilityVersion;
    }
    return result;
}
ProjectBudgetPanel::ProjectBudgetPanel(CloudSession &cloud, QString projectId, QWidget *parent,
                                     std::function<void(const Object &)> applied, bool useCached,
                                     const QString &initialCurrency)
    : QWidget(parent), cloud_(cloud), projectId_(std::move(projectId)) {
    Q_UNUSED(applied); Q_UNUSED(initialCurrency);
    setObjectName("projectUsagePanel");
    auto layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 8);
    layout->addWidget(new QLabel("项目费用记录", this));
    table_ = new QTableWidget(2, 7, this); table_->setObjectName("projectUsageTable");
    table_->setHorizontalHeaderLabels({"币种", "按量已计", "已承诺", "已预留", "已释放", "实际扣费", "已确认退款"});
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers); table_->verticalHeader()->hide();
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents); table_->horizontalHeader()->setStretchLastSection(true);
    table_->setFocusPolicy(Qt::NoFocus); table_->setFixedHeight(106); layout->addWidget(table_);
    refresh_ = new QPushButton("刷新费用记录", this); refresh_->setObjectName("refreshProjectUsage"); layout->addWidget(refresh_);
    status_ = new QLabel("正在读取服务器全项目费用记录…", this); status_->setObjectName("projectUsageStatus"); status_->setWordWrap(true); layout->addWidget(status_);
    connect(refresh_, &QPushButton::clicked, this, &ProjectBudgetPanel::refresh);
    accountScope_ = cloud_.account().value("draft_scope").toString(cloud_.account().value("id").toString());
    connect(&cloud_, &CloudSession::identityChanged, this, [this] {
        accountScope_ = cloud_.account().value("draft_scope").toString(cloud_.account().value("id").toString());
        snapshot_ = {}; table_->clearContents(); status_->setText("账号状态已变化，请刷新费用记录");
    });
    const auto cached = cloud_.cachedProjectBudgets(projectId_);
    if (useCached && !cached.isEmpty()) {
        snapshot_ = ProjectBudget::validateSnapshot(cached, projectId_); render();
        status_->setText("服务器费用缓存；刷新后核对最新计量。未核实实际扣费保持待核对。");
    } else refresh();
}
void ProjectBudgetPanel::render() {
    for (int index = 0; index < 2; ++index) {
        const auto currency = index == 0 ? QString("CNY") : QString("USD");
        const auto current = ProjectBudget::row(snapshot_, currency);
        const QJsonValue actual = current.value("actual_charge_micros");
        const QStringList values{currency, ProjectBudget::displayAmount(current.value("metered_amount_micros"), currency),
            ProjectBudget::displayAmount(current.value("committed_amount_micros"), currency), ProjectBudget::displayAmount(current.value("reserved_amount_micros"), currency),
            ProjectBudget::displayAmount(current.value("released_amount_micros"), currency), ProjectBudget::displayAmount(actual, currency),
            ProjectBudget::displayAmount(current.value("refund_amount_micros"), currency)};
        for (int column = 0; column < values.size(); ++column) table_->setItem(index, column, new QTableWidgetItem(values[column]));
    }
}
void ProjectBudgetPanel::refresh() {
    if (busy_) return; busy_ = true; refresh_->setEnabled(false);
    cloud_.projectBudgets(projectId_, this, [this](QJsonValue value, QString error, int) {
        busy_ = false; refresh_->setEnabled(true);
        if (!error.isEmpty()) { status_->setText("服务器费用暂未核实：" + error + "。缓存不代表最新全量账目。"); return; }
        snapshot_ = value.toObject(); render();
        status_->setText("按项目记录用量、扣费和退款。实际扣费待确认时显示「待核对」。");
    });
}
