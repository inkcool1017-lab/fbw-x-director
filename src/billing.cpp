#include "billing.h"
#include "window.h"
#include "access.h"
#include "project-budget.h"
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

bool Window::billingDetails(const QString &requiredCurrency) {
    Q_UNUSED(requiredCurrency);
    QDialog dialog(this);
    dialog.setObjectName("billingDialog");
    dialog.setWindowTitle("费用明细 · " + project_["title"].toString());
    const auto area = screen() ? screen()->availableGeometry() : QRect(0, 0, 1440, 940);
    dialog.resize(qMin(1060, area.width() - 32), qMin(780, area.height() - 40));
    if (Access::offlineTest()) dialog.setAttribute(Qt::WA_ShowWithoutActivating);
    auto layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(24, 24, 24, 20);
    if (cloud_) layout->addWidget(new ProjectBudgetPanel(*cloud_, project_.value("id").toString(), &dialog, {}, true));
    layout->addWidget(new QLabel("以下为本机已归档任务明细（非服务器全量，可能不含独立审查等记录）", &dialog));
    auto total = new QLabel;
    total->setObjectName("billingTotals");
    total->setWordWrap(true);
    layout->addWidget(total);
    auto table = new QTableWidget;
    table->setObjectName("billingTable");
    table->setMinimumHeight(80);
    table->setColumnCount(9);
    table->setHorizontalHeaderLabels({"时间", "任务", "模型", "计费状态", "预估", "按用量计费", "已确认扣款",
                                      "已确认退款", "预留 / 释放"});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAlternatingRowColors(false);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(table, 1);
    auto note = new QLabel("费用按 API "
                           "原币种记录。按用量计费依据供应商单价及真实用量计算，扣款与退款以供应商回执为准。"
                           "价格来源、Token 用量及预留情况可在模型提示中查看。");
    note->setWordWrap(true);
    layout->addWidget(note);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto refresh = buttons->addButton("刷新明细", QDialogButtonBox::ActionRole);
    buttons->button(QDialogButtonBox::Close)->setText("关闭");
    layout->addWidget(buttons);
    auto render = [&] {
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
        if (rows.isEmpty())
            total->setText("暂无费用回执");
        table->setRowCount(rows.size());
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
        table->resizeColumnsToContents();
        table->resizeRowsToContents();
    };
    connect(refresh, &QPushButton::clicked, &dialog, render);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    render();
    dialog.exec();
    return false;
}
