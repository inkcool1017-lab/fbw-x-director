#include "billing.h"
#include "usage-analytics.h"
#include "window.h"
#include <QFileDialog>
#include <QPainter>
#include "access.h"
#include <algorithm>
#include <cmath>

namespace {
QJsonValue nonnegative(const QJsonValue &value) {
    return value.isDouble() && std::isfinite(value.toDouble()) && value.toDouble() >= 0 ? value
                                                                                        : QJsonValue();
}
QJsonValue micros(const QJsonValue &value) {
    const auto valid = nonnegative(value);
    const auto number = valid.toDouble(-1);
    return number <= 9007199254740991. && std::floor(number) == number ? valid : QJsonValue();
}
double timestamp(const QJsonValue &value) {
    if (value.isDouble())
        return value.toDouble();
    return QDateTime::fromString(value.toString(), Qt::ISODateWithMs).toMSecsSinceEpoch() / 1000.;
}
QString purpose(const Object &job, const Object &entry) {
    const auto role = entry["role"].toString();
    if (role == "direction_review" && entry["review_stage"] == "verified") return "导演证据核证";
    const QMap<QString, QString> roles{{"main", "导演对话"},
                                       {"direction_review", "导演设计审查"},
                                       {"direction_review_claims", "导演设计审查"},
                                       {"direction_review_verification", "导演证据核证"},
                                       {"direction_design", "独立导演设计"},
                                       {"film_review", "成片语义审查"},
                                       {"asset_review", "资产审查"},
                                       {"storyboard_review", "分镜审查"},
                                       {"audio_transcription", "对白转写"},
                                       {"audio_capability_probe", "声音能力核对"}};
    if (roles.contains(role))
        return roles[role];
    const auto plan = job["payload"].toObject()["plan"].toObject();
    const QMap<QString, QString> purposes{
        {"asset", "资产图像"}, {"storyboard", "分镜图像"}, {"video", "视频生成"}, {"canvas", "画布生成"}};
    if (job["kind"] == "agent")
        return "导演对话";
    if (job["kind"] == "storyboard-review")
        return "分镜审查";
    return purposes.value(plan["purpose"].toString(), "导演任务");
}
QString stateLabel(const QString &state) {
    const QMap<QString, QString> labels{{"reserved", "额度已预留"},
                                        {"metered", "已计量 · 待对账"},
                                        {"provider_confirmed", "扣款已核对"},
                                        {"released", "预留已释放"},
                                        {"uncertain", "待核验"},
                                        {"quoted", "仅预估"},
                                        {"legacy", "历史计费待核对"},
                                        {"estimated_usage", "用量估计 · 待对账"}};
    return labels.value(state, "待回执");
}
} // namespace

Object Billing::summarize(const Object &project, const Array &jobs) {
    QMap<QString, Object> records;
    QMap<QString, double> tokenReceiptTimes;
    const QString projectId = project["id"].toString();
    for (const auto &value : jobs) {
        const auto job = value.toObject();
        if (!projectId.isEmpty() && job["project"].toString() != projectId)
            continue;
        const auto plan = job["payload"].toObject()["plan"].toObject();
        auto entries = job["service_usage"].toArray();
        for (const auto &candidate :
             Array{job.value("billing"), job.value("result").toObject().value("billing")})
            if (candidate.isObject())
                entries.append(Object{{"billing", candidate}});
        for (const auto &item : entries) {
            const auto entry = item.toObject();
            const auto bill = entry["billing"].toObject();
            const auto ledger = bill["ledger_ref"].toString(bill["ledger_id"].toString());
            const auto run = entry["run_id"].toString(job["id"].toString());
            const auto unit = bill["currency"].toString();
            const bool monetary =
                bill["schema"] == "desktop-api-cost/1" && QStringList{"CNY", "USD"}.contains(unit);
            const bool legacy = bill["unit"] == "credits" || bill.contains("charged_credits") ||
                                bill.contains("reserved_credits");
            const auto key = ledger.isEmpty() ? "task/" + run + "/" + entry["role"].toString() + "/" +
                                                    QString::number(entry["seq"].toInt(-1))
                                              : "ledger/" + ledger + "/" + unit;
            auto row = records.value(key);
            if (row.isEmpty()) {
                row = {{"task", purpose(job, entry)},
                       {"model", Access::publicText(entry["model_label"].toString(job["model_label"].toString(
                                     plan["model_label"].toString("未返回模型"))))},
                       {"created", bill.value("created").isDouble() ? bill["created"] : job["created"]},
                       {"unit", monetary ? unit : QString()},
                       {"ledger_ref", ledger},
                       {"state", legacy ? "legacy" : "uncertain"}};
            }
            const auto updated =
                bill.contains("updated") ? timestamp(bill["updated"]) : timestamp(job["finished"]);
            if (!bill.isEmpty() &&
                (!row.contains("receipt_time") || updated >= row["receipt_time"].toDouble())) {
                row["receipt_time"] = updated;
                row["state"] = monetary ? bill["state"].toString("uncertain")
                               : legacy ? "legacy"
                                        : "uncertain";
                if (monetary) {
                    const QMap<QString, QString> fields{
                        {"estimated", "estimated_amount_micros"}, {"reserved", "reserved_amount_micros"},
                        {"metered", "usage_cost_micros"},         {"charged", "actual_charge_micros"},
                        {"released", "released_amount_micros"},   {"refunded", "refund_amount_micros"}};
                    for (auto field = fields.begin(); field != fields.end(); ++field)
                        row[field.key()] = micros(bill[field.value()]);
                    row["metered_estimate"] =
                        bill["usage_cost_estimate"].toBool() ? row["metered"] : QJsonValue();
                    if (row["metered_estimate"].isDouble()) {
                        row["metered"] = QJsonValue();
                        row["state"] = "estimated_usage";
                    }
                    row["settlement"] = bill["settlement"];
                    if (bill["settlement"] == "provider_confirmed" && row["charged"].isDouble())
                        row["state"] = "provider_confirmed";
                    else if (bill["settlement"] != "not_dispatched") {
                        row["charged"] = QJsonValue();
                        row["refunded"] = QJsonValue();
                    }
                    const auto source = bill["price_source"].toObject();
                    row["price_source"] = Access::publicText(source["label"].toString());
                    row["price_version"] = Access::publicText(source["version"].toString());
                    row["credential_owner"] =
                        bill["credential_owner"] == "user" ? "用户自有 API" : "平台 API";
                }
                row["model"] = Access::publicText(bill["model_name"].toString(row["model"].toString()));
            }
            if ((entry["usage"].isObject() || bill["usage"].isObject()) &&
                (!tokenReceiptTimes.contains(key) || updated >= tokenReceiptTimes[key])) {
                const auto usage =
                    entry["usage"].isObject() ? entry["usage"].toObject() : bill["usage"].toObject();
                const auto input = nonnegative(usage["prompt_tokens"].isDouble() ? usage["prompt_tokens"]
                                                                                 : usage["input_tokens"]);
                const auto output =
                    nonnegative(usage["completion_tokens"].isDouble() ? usage["completion_tokens"]
                                                                      : usage["output_tokens"]);
                if (input.isDouble())
                    row["input_tokens"] = input;
                if (output.isDouble())
                    row["output_tokens"] = output;
                if (input.isDouble() || output.isDouble())
                    tokenReceiptTimes[key] = updated;
            }
            records[key] = row;
        }
    }
    Object totals;
    Array rows;
    int pending = 0, legacy = 0;
    auto ordered = records.values();
    std::sort(ordered.begin(), ordered.end(), [](const Object &left, const Object &right) {
        return left["created"].toDouble() > right["created"].toDouble();
    });
    for (const auto &row : ordered) {
        if (row["state"] == "legacy") {
            ++legacy;
            rows.append(row);
            continue;
        }
        auto total = totals[row["unit"].toString()].toObject();
        for (const auto &field :
             {"charged", "metered", "metered_estimate", "reserved", "released", "refunded"})
            if (row[field].isDouble())
                total[field] = total[field].toDouble() + row[field].toDouble();
        if (!row["unit"].toString().isEmpty())
            totals[row["unit"].toString()] = total;
        if (row["settlement"] != "provider_confirmed" && row["settlement"] != "not_dispatched" && row["settlement"] != "failed_generation_refund")
            ++pending;
        rows.append(row);
    }
    return {{"rows", rows}, {"totals", totals}, {"pending", pending}, {"legacy", legacy}};
}

QString Billing::amount(const QJsonValue &value, const QString &unit) {
    if (!micros(value).isDouble())
        return "待回执";
    if (!QStringList{"CNY", "USD"}.contains(unit))
        return "待核对";
    auto number = QString::number(value.toDouble() / 1000000., 'f', 6);
    while (number.endsWith('0'))
        number.chop(1);
    if (number.endsWith('.'))
        number.chop(1);
    return (unit == "CNY" ? "¥" : "US$") + number;
}

namespace {
class TopologyBar final : public QWidget {
  public:
    explicit TopologyBar(QWidget *parent = nullptr) : QWidget(parent) { setFixedHeight(14); }
    void setCounts(int online, int local, int remote) {
        online_ = qMax(0, online);
        local_ = qMax(0, local);
        remote_ = qMax(0, remote);
        update();
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF track(0, 2, width(), height() - 4);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#1C202D"));
        p.drawRoundedRect(track, 5, 5);
        const int total = online_ + local_ + remote_;
        if (total <= 0) return;
        double x = track.left();
        auto drawSeg = [&](int count, const QColor &color) {
            if (count <= 0) return;
            const double w = qMax(6.0, track.width() * (double(count) / double(total)));
            const double clippedW = qMin(w, track.right() - x);
            if (clippedW <= 0.5) return;
            p.setBrush(color);
            p.drawRoundedRect(QRectF(x, track.top(), clippedW, track.height()), 4, 4);
            x += clippedW + 2.0;
        };
        drawSeg(online_, QColor("#8B6DFF"));
        drawSeg(local_, QColor("#3AD29F"));
        drawSeg(remote_, QColor("#63B3FF"));
    }

  private:
    int online_ = 0, local_ = 0, remote_ = 0;
};
} // namespace

bool Window::billingDetails(const QString &requiredCurrency) {
    Q_UNUSED(requiredCurrency);
    QDialog dialog(this);
    dialog.setObjectName("billingDialog");
    dialog.setWindowTitle("用量与费用统计中心 · " + project_["title"].toString());
    const auto area = screen() ? screen()->availableGeometry() : QRect(0, 0, 1440, 940);
    dialog.resize(qMin(1160, area.width() - 32), qMin(820, area.height() - 40));
    if (Access::offlineTest()) dialog.setAttribute(Qt::WA_ShowWithoutActivating);

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(22, 18, 22, 18);
    layout->setSpacing(12);

    // ---- Header row ----
    auto *headerRow = new QHBoxLayout;
    auto *titleBox = new QVBoxLayout;
    titleBox->setSpacing(2);
    auto *title = new QLabel("用量与费用统计中心", &dialog);
    title->setObjectName("pageTitle");
    auto *subtitle = new QLabel("实时汇总在线 API、本机免费引擎、私有服务器算力用量与工作流缓存节省", &dialog);
    subtitle->setObjectName("caption");
    titleBox->addWidget(title);
    titleBox->addWidget(subtitle);
    headerRow->addLayout(titleBox);
    headerRow->addStretch();

    auto *scopePicker = new QComboBox(&dialog);
    scopePicker->addItem("当前项目", project_["id"].toString());
    scopePicker->addItem("全工作室所有项目", QString());
    scopePicker->setFixedHeight(32);
    auto *refreshBtn = new QPushButton("刷新统计", &dialog);
    refreshBtn->setProperty("chip", true);
    refreshBtn->setFixedHeight(32);
    auto *exportCsvBtn = new QPushButton("导出 CSV 报表", &dialog);
    exportCsvBtn->setProperty("primary", true);
    exportCsvBtn->setFixedHeight(32);
    headerRow->addWidget(scopePicker);
    headerRow->addWidget(refreshBtn);
    headerRow->addWidget(exportCsvBtn);
    layout->addLayout(headerRow);

    // ---- 4 Executive KPI Cards ----
    auto *kpiRow = new QHBoxLayout;
    kpiRow->setSpacing(10);
    auto makeKpiCard = [&](const QString &labelText, const QString &accentHex, QLabel *&valueOut, QLabel *&subOut) {
        auto *card = new QFrame(&dialog);
        card->setObjectName("panel");
        auto *box = new QVBoxLayout(card);
        box->setContentsMargins(14, 12, 14, 12);
        box->setSpacing(4);
        auto *lbl = new QLabel(labelText, card);
        lbl->setObjectName("overline");
        valueOut = new QLabel("0", card);
        valueOut->setStyleSheet(QString("font-family:'Segoe UI Variable Display','Cascadia Mono';font-size:22px;font-weight:700;color:%1;").arg(accentHex));
        subOut = new QLabel("", card);
        subOut->setStyleSheet("color:#959BB0;font-size:11px;font-weight:500;");
        subOut->setWordWrap(true);
        box->addWidget(lbl);
        box->addWidget(valueOut);
        box->addWidget(subOut);
        kpiRow->addWidget(card, 1);
    };
    QLabel *kpiCallsVal = nullptr, *kpiCallsSub = nullptr;
    QLabel *kpiCostVal = nullptr, *kpiCostSub = nullptr;
    QLabel *kpiMediaVal = nullptr, *kpiMediaSub = nullptr;
    QLabel *kpiEffVal = nullptr, *kpiEffSub = nullptr;
    makeKpiCard("总调用与执行", "#F5F4F0", kpiCallsVal, kpiCallsSub);
    makeKpiCard("累计费用与节省", "#B7A4FF", kpiCostVal, kpiCostSub);
    makeKpiCard("Token 与多模态产出", "#63B3FF", kpiMediaVal, kpiMediaSub);
    makeKpiCard("缓存命中与质检通过", "#3AD29F", kpiEffVal, kpiEffSub);
    layout->addLayout(kpiRow);

    // ---- Visual Analytics Strip (Topology Split + Top Providers) ----
    auto *vizRow = new QHBoxLayout;
    vizRow->setSpacing(10);

    auto *topoCard = new QFrame(&dialog);
    topoCard->setObjectName("panel");
    auto *topoBox = new QVBoxLayout(topoCard);
    topoBox->setContentsMargins(14, 12, 14, 12);
    topoBox->setSpacing(8);
    auto *topoTitle = new QLabel("三模混合算力分布（在线 / 本机 / 私有服务器）", topoCard);
    topoTitle->setObjectName("sectionTitle");
    auto *topoBar = new TopologyBar(topoCard);
    auto *topoLegend = new QLabel(topoCard);
    topoLegend->setObjectName("mono");
    topoBox->addWidget(topoTitle);
    topoBox->addWidget(topoBar);
    topoBox->addWidget(topoLegend);
    vizRow->addWidget(topoCard, 1);

    auto *provCard = new QFrame(&dialog);
    provCard->setObjectName("panel");
    auto *provBox = new QVBoxLayout(provCard);
    provBox->setContentsMargins(14, 12, 14, 12);
    provBox->setSpacing(6);
    auto *provTitle = new QLabel("高频模型与线路排行", provCard);
    provTitle->setObjectName("sectionTitle");
    auto *provSummary = new QLabel("暂无调用记录", provCard);
    provSummary->setObjectName("mono");
    provSummary->setWordWrap(true);
    provBox->addWidget(provTitle);
    provBox->addWidget(provSummary);
    vizRow->addWidget(provCard, 1);
    layout->addLayout(vizRow);

    // Preserved billingTotals summary label for legacy & self-test readback
    auto *total = new QLabel(&dialog);
    total->setObjectName("billingTotals");
    total->setStyleSheet("color:#B8BCCB;font-size:12px;font-weight:600;padding:2px 2px;");
    total->setWordWrap(true);
    layout->addWidget(total);

    // ---- Budget Guardrail Strip (Project/Daily cap + Auto-downgrade to free local GPU) ----
    auto *guardCard = new QFrame(&dialog);
    guardCard->setObjectName("panel");
    auto *guardRow = new QHBoxLayout(guardCard);
    guardRow->setContentsMargins(14, 9, 14, 9);
    guardRow->setSpacing(10);
    const auto gCfg = UsageAnalytics::budgetGuardrail(store_);
    auto *guardCheck = new QCheckBox("启用预算红线保护", guardCard);
    guardCheck->setObjectName("budgetGuardrailEnabled");
    guardCheck->setChecked(gCfg["enabled"].toBool(false));
    auto *projCapSpin = new QDoubleSpinBox(guardCard);
    projCapSpin->setPrefix("单项目 ¥");
    projCapSpin->setRange(0.0, 100000.0);
    projCapSpin->setDecimals(1);
    projCapSpin->setValue(gCfg["project_cny_cap"].toDouble(20.0));
    projCapSpin->setFixedHeight(28);
    auto *dailyCapSpin = new QDoubleSpinBox(guardCard);
    dailyCapSpin->setPrefix("单日 ¥");
    dailyCapSpin->setRange(0.0, 500000.0);
    dailyCapSpin->setDecimals(1);
    dailyCapSpin->setValue(gCfg["daily_cny_cap"].toDouble(50.0));
    dailyCapSpin->setFixedHeight(28);
    auto *guardAction = new QComboBox(guardCard);
    guardAction->setFixedHeight(28);
    guardAction->addItem("超限时自动降级本机/私有免费算力", "downgrade_to_local");
    guardAction->addItem("超限时暂停并转人工审批门禁", "pause_for_approval");
    guardAction->setCurrentIndex(qMax(0, guardAction->findData(gCfg["action"].toString("downgrade_to_local"))));
    auto *saveGuardBtn = new QPushButton("保存红线策略", guardCard);
    saveGuardBtn->setProperty("chip", true);
    saveGuardBtn->setFixedHeight(28);
    guardRow->addWidget(guardCheck);
    guardRow->addWidget(projCapSpin);
    guardRow->addWidget(dailyCapSpin);
    guardRow->addWidget(guardAction, 1);
    guardRow->addWidget(saveGuardBtn);
    layout->addWidget(guardCard);

    // ---- Tabbed Detailed Ledger ----
    auto *tabs = new QTabWidget(&dialog);
    auto *table = new QTableWidget(&dialog);
    table->setObjectName("billingTable");
    table->setMinimumHeight(140);
    table->setColumnCount(9);
    table->setHorizontalHeaderLabels({"时间", "任务", "模型 / 线路", "计费与执行状态", "预估", "按用量计费",
                                      "已确认扣款", "已确认退款", "预留 / 释放"});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAlternatingRowColors(true);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setStretchLastSection(true);
    tabs->addTab(table, "用量与费用明细账单");

    auto *projectTable = new QTableWidget(&dialog);
    projectTable->setObjectName("projectUsageTable");
    projectTable->setColumnCount(6);
    projectTable->setHorizontalHeaderLabels({"项目名称", "镜头数", "图片 / 视频 / 音频", "总调用次数", "人民币费用 (¥)",
                                             "美元费用 (US$)"});
    projectTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    projectTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    projectTable->setAlternatingRowColors(true);
    projectTable->verticalHeader()->hide();
    projectTable->horizontalHeader()->setStretchLastSection(true);
    tabs->addTab(projectTable, "跨项目成本核算");
    layout->addWidget(tabs, 1);

    auto *footerRow = new QHBoxLayout;
    auto *note = new QLabel("本地/私有算力调用按零云端费用统计；在线 BYOK 按线路单价与真实回执实时核算。导出 CSV 可直接用 Excel / WPS 打开。", &dialog);
    note->setObjectName("caption");
    note->setWordWrap(true);
    auto *closeBtn = new QPushButton("关闭", &dialog);
    closeBtn->setFixedHeight(32);
    footerRow->addWidget(note, 1);
    footerRow->addWidget(closeBtn);
    layout->addLayout(footerRow);

    Object currentReport;
    auto render = [&] {
        const QString scopePid = scopePicker->currentData().toString();
        currentReport = UsageAnalytics::summarize(store_, scopePid);
        const auto sum = currentReport["summary"].toObject();
        const auto topo = currentReport["topology"].toObject();

        // Update 4 KPI Cards
        const int calls = sum["total_calls"].toInt();
        const int succ = sum["succeeded_calls"].toInt();
        const int fail = sum["failed_calls"].toInt();
        kpiCallsVal->setText(QString::number(calls));
        kpiCallsSub->setText(QString("成功 %1 · 失败 %2 · 成功率 %3%")
                                 .arg(succ)
                                 .arg(fail)
                                 .arg(calls > 0 ? qRound(100.0 * succ / calls) : 100));

        const double cny = sum["cost_cny"].toDouble();
        const double usd = sum["cost_usd"].toDouble();
        QString costHeadline = QString("¥%1").arg(cny, 0, 'f', 2);
        if (usd > 0.0001) costHeadline += QString("  /  $%1").arg(usd, 0, 'f', 3);
        kpiCostVal->setText(costHeadline);
        kpiCostSub->setText(QString("本机算力与缓存估算节省 ¥%1").arg(sum["estimated_saved_cny"].toDouble(), 0, 'f', 2));

        const qint64 tokTotal = qRound64(sum["input_tokens"].toDouble() + sum["output_tokens"].toDouble());
        kpiMediaVal->setText(tokTotal > 0 ? QString("%1 tok").arg(tokTotal)
                                          : QString("%1 产出").arg(sum["image_count"].toInt() + sum["video_count"].toInt() +
                                                                   sum["audio_count"].toInt()));
        kpiMediaSub->setText(QString("图 %1 · 视频 %2 · 音频 %3")
                                 .arg(sum["image_count"].toInt())
                                 .arg(sum["video_count"].toInt())
                                 .arg(sum["audio_count"].toInt()));

        kpiEffVal->setText(QString("%1 命中").arg(sum["cache_hits"].toInt()));
        kpiEffSub->setText(QString("工作流质检一次通过率 %1%")
                               .arg(qRound(sum["qc_first_pass_rate"].toDouble() * 100.0)));

        // Topology chart
        const int onCnt = topo["online"].toInt();
        const int locCnt = topo["local"].toInt();
        const int remCnt = topo["remote_server"].toInt();
        const int topoTotal = qMax(1, onCnt + locCnt + remCnt);
        topoBar->setCounts(onCnt, locCnt, remCnt);
        topoLegend->setText(QString("■ 在线 API %1 (%2%)   ■ 本机引擎 %3 (%4%)   ■ 私有服务器 %5 (%6%)")
                                .arg(onCnt)
                                .arg(qRound(100.0 * onCnt / topoTotal))
                                .arg(locCnt)
                                .arg(qRound(100.0 * locCnt / topoTotal))
                                .arg(remCnt)
                                .arg(qRound(100.0 * remCnt / topoTotal)));

        // Top providers
        QStringList topLines;
        const auto provs = currentReport["providers"].toArray();
        for (int i = 0; i < qMin(4, int(provs.size())); ++i) {
            const auto p = provs[i].toObject();
            topLines << QString("%1. %2 [%3] · %4 次 · 均耗时 %5ms · ¥%6")
                            .arg(i + 1)
                            .arg(p["name"].toString())
                            .arg(p["deployment"].toString())
                            .arg(p["calls"].toInt())
                            .arg(int(p["avg_latency_ms"].toDouble()))
                            .arg(p["cost_cny"].toDouble(), 0, 'f', 2);
        }
        provSummary->setText(topLines.isEmpty() ? "尚未产生模型调用，配置线路并启动工作流后自动统计。" : topLines.join('\n'));

        // Legacy + BYOK Billing summary & billingTable (keeps exact contract for existing tests!)
        const auto summary = Billing::summarize(project_, store_.jobs(project_["id"].toString()));
        QStringList amounts;
        const auto units = summary["totals"].toObject();
        for (const auto &unit : units.keys()) {
            const auto values = units[unit].toObject();
            if (values["metered"].isDouble())
                amounts << "按用量计费 " + Billing::amount(values["metered"], unit);
            if (values["metered_estimate"].isDouble())
                amounts << "用量估计 " + Billing::amount(values["metered_estimate"], unit);
            if (values["charged"].isDouble())
                amounts << "已确认扣费 " + Billing::amount(values["charged"], unit);
            if (values["refunded"].isDouble())
                amounts << "已确认退款 " + Billing::amount(values["refunded"], unit);
        }
        amounts << QString("待结算或核验 %1 项").arg(summary["pending"].toInt());
        if (summary["legacy"].toInt())
            amounts << QString("历史计费待核对 %1 项").arg(summary["legacy"].toInt());
        total->setText(amounts.join("   ·   "));

        const auto rows = summary["rows"].toArray();
        const auto wfLedger = currentReport["ledger"].toArray();
        Array extraWorkflowRows;
        for (const auto &entry : wfLedger) {
            if (entry.toObject()["source"].toString() == "workflow") extraWorkflowRows.append(entry);
        }

        if (rows.isEmpty() && extraWorkflowRows.isEmpty())
            total->setText("暂无费用回执 · 当前本地与工作流统计已就绪");

        table->setRowCount(rows.size() + extraWorkflowRows.size());
        for (int index = 0; index < rows.size(); ++index) {
            const auto row = rows[index].toObject();
            const auto unit = row["unit"].toString();
            const auto estimate = Billing::amount(row["estimated"], unit);
            const QStringList cells{QDateTime::fromSecsSinceEpoch(qint64(row["created"].toDouble()))
                                        .toLocalTime()
                                        .toString("MM-dd HH:mm"),
                                    row["task"].toString(),
                                    row["model"].toString(),
                                    stateLabel(row["state"].toString()),
                                    estimate,
                                    row["metered_estimate"].isDouble()
                                        ? Billing::amount(row["metered_estimate"], unit) + "（估计）"
                                        : Billing::amount(row["metered"], unit),
                                    Billing::amount(row["charged"], unit),
                                    Billing::amount(row["refunded"], unit),
                                    Billing::amount(row["reserved"], unit) + " / " +
                                        Billing::amount(row["released"], unit)};
            for (int column = 0; column < cells.size(); ++column)
                table->setItem(index, column, new QTableWidgetItem(cells[column]));
            QStringList details{row["credential_owner"].toString(), row["price_source"].toString(),
                                row["price_version"].toString()};
            if (row.contains("input_tokens") || row.contains("output_tokens"))
                details << QString("输入 %1 tokens\n输出 %2 tokens")
                               .arg(row["input_tokens"].isDouble()
                                        ? QString::number(row["input_tokens"].toDouble())
                                        : "待回执")
                               .arg(row["output_tokens"].isDouble()
                                        ? QString::number(row["output_tokens"].toDouble())
                                        : "待回执");
            details.removeAll(QString());
            table->item(index, 2)->setToolTip(details.isEmpty() ? "价格及用量待回执" : details.join('\n'));
        }
        for (int i = 0; i < extraWorkflowRows.size(); ++i) {
            const auto wfRow = extraWorkflowRows[i].toObject();
            const int rowIdx = rows.size() + i;
            const QString unit = wfRow["unit"].toString("CNY");
            const QString costStr = (unit == "USD" ? "US$" : "¥") + QString::number(wfRow["cost"].toDouble(), 'f', 4);
            const QStringList cells{QDateTime::fromSecsSinceEpoch(qint64(wfRow["created"].toDouble()))
                                        .toLocalTime()
                                        .toString("MM-dd HH:mm"),
                                    wfRow["task"].toString(),
                                    QString("%1 [%2]").arg(wfRow["model"].toString(), wfRow["deployment"].toString()),
                                    "工作流 · " + wfRow["status"].toString(),
                                    costStr,
                                    costStr,
                                    wfRow["deployment"].toString() == "online" ? costStr : "¥0（本机/私有）",
                                    "—",
                                    QString("%1 ms").arg(int(wfRow["latency_ms"].toDouble()))};
            for (int col = 0; col < cells.size(); ++col)
                table->setItem(rowIdx, col, new QTableWidgetItem(cells[col]));
        }
        table->resizeColumnsToContents();
        table->resizeRowsToContents();

        // Cross-project cost accounting table
        const auto projs = currentReport["projects"].toArray();
        projectTable->setRowCount(projs.size());
        for (int i = 0; i < projs.size(); ++i) {
            const auto p = projs[i].toObject();
            const QStringList cells{
                p["title"].toString(),
                QString::number(p["shots"].toInt()),
                QString("%1 / %2 / %3").arg(p["images"].toInt()).arg(p["videos"].toInt()).arg(p["audios"].toInt()),
                QString::number(p["calls"].toInt()),
                QString("¥%1").arg(p["cost_cny"].toDouble(), 0, 'f', 3),
                QString("US$%1").arg(p["cost_usd"].toDouble(), 0, 'f', 4)};
            for (int col = 0; col < cells.size(); ++col)
                projectTable->setItem(i, col, new QTableWidgetItem(cells[col]));
        }
        projectTable->resizeColumnsToContents();
    };

    connect(refreshBtn, &QPushButton::clicked, &dialog, render);
    connect(saveGuardBtn, &QPushButton::clicked, &dialog, [&] {
        UsageAnalytics::saveBudgetGuardrail(store_, Object{{"enabled", guardCheck->isChecked()},
                                                           {"project_cny_cap", projCapSpin->value()},
                                                           {"daily_cny_cap", dailyCapSpin->value()},
                                                           {"action", guardAction->currentData().toString()}});
        note->setText(guardCheck->isChecked()
                          ? QString("预算红线已生效：单项目 ¥%1 / 单日 ¥%2（%3）")
                                .arg(projCapSpin->value(), 0, 'f', 1)
                                .arg(dailyCapSpin->value(), 0, 'f', 1)
                                .arg(guardAction->currentText())
                          : QStringLiteral("已关闭预算红线限制。"));
    });
    connect(scopePicker, QOverload<int>::of(&QComboBox::currentIndexChanged), &dialog, render);
    connect(exportCsvBtn, &QPushButton::clicked, &dialog, [&] {
        const QString path =
            QFileDialog::getSaveFileName(&dialog, "导出用量与费用 CSV 报表", "fbwx-usage-cost-report.csv", "CSV (*.csv)");
        if (path.isEmpty()) return;
        writeBytes(path, UsageAnalytics::toCsv(currentReport).toUtf8());
        note->setText("已导出 CSV 报表：" + path);
    });
    connect(closeBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
    render();
    dialog.exec();
    return false;
}
