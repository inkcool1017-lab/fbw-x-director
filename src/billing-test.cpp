#include "billing.h"
#include <functional>

Array billingTests() {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        try {
            run();
            checks.append(Object{{"name", name}, {"passed", true}});
        } catch (const Failure &error) {
            checks.append(
                Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}});
        }
    };
    auto need = [](bool passed, const QString &message) {
        if (!passed)
            throw Failure(message);
    };
    const Object project{{"id", "film"}};
    auto job = [](const Array &receipts) {
        return Object{{"id", "job"},
                      {"project", "film"},
                      {"kind", "agent"},
                      {"created", 1000},
                      {"service_usage", receipts}};
    };
    auto receipt = [](int seq, Object bill) {
        bill["usage"] = Object{{"prompt_tokens", 20}, {"completion_tokens", 10}};
        return Object{{"run_id", "run"},        {"seq", seq},
                      {"role", "main"},         {"model_label", "导演模型"},
                      {"usage", bill["usage"]}, {"billing", bill}};
    };
    const Object paid{{"schema", "desktop-api-cost/1"},
                      {"currency", "CNY"},
                      {"ledger_ref", "ledger"},
                      {"scope", "turn"},
                      {"actual_charge_micros", 8000000},
                      {"usage_cost_micros", 8000000},
                      {"refund_amount_micros", QJsonValue()},
                      {"state", "metered"},
                      {"settlement", "provider_confirmed"},
                      {"updated", 2}};
    test("独立设计与两阶段核证费用按实际角色命名并保留待对账", [&] {
        Array entries; int seq = 0;
        for (const auto &role : {"direction_design", "direction_review_claims", "direction_review_verification", "film_review"}) {
            auto bill = paid; bill["ledger_ref"] = role; bill["actual_charge_micros"] = QJsonValue::Null; bill["settlement"] = "pending_reconciliation";
            auto entry = receipt(seq++, bill); entry["role"] = role; entries.append(entry);
        }
        const auto result = Billing::summarize(project, Array{job(entries)}); QSet<QString> labels;
        for (const auto &row : result["rows"].toArray()) { labels.insert(row.toObject()["task"].toString()); need(row.toObject()["charged"].isNull() || !row.toObject().contains("charged"), "未知现金被造值"); }
        need(labels == QSet<QString>{"独立导演设计", "导演设计审查", "导演证据核证", "成片语义审查"} && result["rows"].toArray().size() == 4,
            "新独立角色费用被混称Main或重复");
    });
    test("费用完整累计Main设计和双核证且忽略模型自然语言少报", [&] {
        Array entries;
        auto appendRole = [&](const QString &role, int count, qint64 total) {
            for (int index = 0; index < count; ++index) {
                auto bill = paid;
                bill["ledger_ref"] = role + "-" + QString::number(index);
                bill["usage_cost_micros"] = double(total / count + (index < total % count ? 1 : 0));
                bill["actual_charge_micros"] = QJsonValue::Null;
                bill["settlement"] = "pending_reconciliation";
                auto entry = receipt(index, bill); entry["role"] = role; entry["run_id"] = role;
                entries.append(entry);
            }
        };
        appendRole("main", 50, 1837339);
        appendRole("direction_design", 2, 324349);
        appendRole("direction_review_claims", 2, 365061);
        appendRole("direction_review_verification", 2, 365062);
        auto task = job(entries); task["result"] = Object{{"summary", "本轮费用约1.055元"}};
        const auto summary = Billing::summarize(project, Array{task});
        const auto total = summary["totals"].toObject()["CNY"].toObject();
        need(summary["rows"].toArray().size() == 56 && total["metered"].toDouble() == 2891811 &&
                 !total.contains("charged") && Billing::amount(total["metered"], "CNY") == "¥2.891811",
             "遗漏Main账单、依赖自然语言小计或将未核现金视为零");
        for (const auto &row : summary["rows"].toArray())
            need(!row.toObject()["charged"].isDouble(), "未核实际扣款被造值");
    });
    test("费用按真实账本去重并累计独立轮次用量", [&] {
        auto second = paid;
        second["ledger_ref"] = "ledger-second";
        const auto summary =
            Billing::summarize(project, Array{job(Array{receipt(0, paid), receipt(1, second)})});
        need(summary["rows"].toArray().size() == 2 &&
                 summary["totals"].toObject()["CNY"].toObject()["charged"].toDouble() == 16000000,
             "独立轮次账单未分别核算");
        double input = 0;
        for (const auto &row : summary["rows"].toArray())
            input += row.toObject()["input_tokens"].toDouble();
        need(input == 40, "独立轮次用量未正确累计");
    });
    test("费用恢复和任务顶层重复回执均不重复累计", [&] {
        auto original = job(Array{receipt(0, paid)});
        original["billing"] = receipt(0, paid)["billing"];
        const auto summary = Billing::summarize(project, Array{original, original});
        need(summary["rows"].toArray().size() == 1 &&
                 summary["totals"].toObject()["CNY"].toObject()["charged"].toDouble() == 8000000 &&
                 summary["rows"].toArray()[0].toObject()["input_tokens"].toDouble() == 20,
             "恢复回执重复累计");
    });
    test("费用预留释放与实际退款独立核算", [&] {
        auto released = paid;
        released["actual_charge_micros"] = 0;
        released["usage_cost_micros"] = 0;
        released["released_amount_micros"] = 12000000;
        released["settlement"] = "not_dispatched";
        released["state"] = "released";
        const auto summary = Billing::summarize(project, Array{job(Array{receipt(0, released)})});
        const auto total = summary["totals"].toObject()["CNY"].toObject();
        need(total["charged"].toDouble() == 0 && total["released"].toDouble() == 12000000 &&
                 !total.contains("refunded") && summary["pending"].toInt() == 0,
             "预留释放与退款混淆");
    });
    test("费用按用量计费仍保留实际扣款待对账", [&] {
        auto measured = paid;
        measured["settlement"] = "pending_reconciliation";
        const auto summary = Billing::summarize(project, Array{job(Array{receipt(0, measured)})});
        const auto total = summary["totals"].toObject()["CNY"].toObject();
        need(total["metered"].toDouble() == 8000000 && !total.contains("charged") &&
                 summary["pending"].toInt() == 1,
             "用量计费被冒充已核对扣款");
    });
    test("费用仅有报价时不会产生实际扣款或用量计费", [&] {
        const Object quote{{"schema", "desktop-api-cost/1"},
                           {"currency", "CNY"},
                           {"ledger_ref", "quote"},
                           {"estimated_amount_micros", 9090000},
                           {"reserved_amount_micros", 9090000},
                           {"state", "reserved"}};
        auto pending = job(Array{receipt(0, quote)});
        pending["payload"] = Object{{"plan", Object{{"credential", "private-sentinel"}}}};
        const auto summary = Billing::summarize(project, Array{pending});
        const auto total = summary["totals"].toObject()["CNY"].toObject();
        need(!total.contains("charged") && !total.contains("metered") &&
                 total["reserved"].toDouble() == 9090000,
             "报价被显示为已执行费用");
        need(!json(summary).contains("private-sentinel"), "费用查看包含无关私有输入");
    });
    test("费用人民币和美元原币分别汇总", [&] {
        auto dollars = paid;
        dollars["currency"] = "USD";
        dollars["ledger_ref"] = "usd";
        dollars["actual_charge_micros"] = 50000;
        const auto totals =
            Billing::summarize(project, Array{job(Array{receipt(0, paid), receipt(1, dollars)})})["totals"]
                .toObject();
        need(totals["CNY"].toObject()["charged"].toDouble() == 8000000 &&
                 totals["USD"].toObject()["charged"].toDouble() == 50000,
             "不同币种被混合或换算");
        need(Billing::amount(50000, "USD") == "US$0.05" && Billing::amount(9090000, "CNY") == "¥9.09",
             "微金额显示不准确");
    });
    test("费用取最新服务回执且保留报价版本来源", [&] {
        auto earlier = paid;
        earlier["actual_charge_micros"] = QJsonValue();
        earlier["updated"] = 1;
        earlier["state"] = "reserved";
        earlier["settlement"] = "pending_reconciliation";
        auto latest = paid;
        latest["price_source"] = Object{{"label", "供应商实时单价"}, {"version", "fixture-price-v2"}};
        const auto summary =
            Billing::summarize(project, Array{job(Array{receipt(1, latest), receipt(0, earlier)})});
        need(summary["totals"].toObject()["CNY"].toObject()["charged"].toDouble() == 8000000 &&
                 summary["rows"].toArray()[0].toObject()["price_version"] == "fixture-price-v2",
             "旧报价覆盖实际回执");
    });
    test("费用拒绝负数小数微金额及其他项目", [&] {
        auto invalid = paid;
        invalid["actual_charge_micros"] = -8;
        invalid["usage_cost_micros"] = .5;
        auto other = job(Array{receipt(0, paid)});
        other["project"] = "other";
        const auto summary = Billing::summarize(project, Array{job(Array{receipt(0, invalid)}), other});
        need(summary["rows"].toArray().size() == 1 &&
                 !summary["totals"].toObject()["CNY"].toObject().contains("charged") &&
                 !summary["totals"].toObject()["CNY"].toObject().contains("metered"),
             "无效金额或其他项目混入费用");
    });
    test("历史积分记录保留来源且不转换或汇总为API货币", [&] {
        const Object old{{"unit", "credits"}, {"charged_credits", 900}, {"ledger_ref", "old"}};
        const auto summary = Billing::summarize(project, Array{job(Array{receipt(0, old)})});
        need(summary["totals"].toObject().isEmpty() && summary["legacy"].toInt() == 1 &&
                 summary["rows"].toArray()[0].toObject()["state"] == "legacy",
             "旧积分被转换成真实API货币");
    });
    test("费用汇总保持原始任务数据字节一致", [&] {
        const Array inputs{job(Array{receipt(0, paid)})};
        const auto before = digest(inputs);
        Billing::summarize(project, inputs);
        need(digest(inputs) == before, "费用查看修改了任务");
    });
    test("费用较新回执修正用量且不受数组顺序影响", [&] {
        auto partial = receipt(0, paid);
        auto earlier = paid;
        earlier["updated"] = 1;
        partial["billing"] = earlier;
        partial["usage"] = Object{{"prompt_tokens", 10}};
        auto complete = receipt(0, paid);
        complete["usage"] = Object{{"prompt_tokens", 20}, {"completion_tokens", 5}};
        for (const auto &entries : QList<Array>{{partial, complete}, {complete, partial}}) {
            const auto row = Billing::summarize(project, Array{job(entries)})["rows"].toArray()[0].toObject();
            need(row["input_tokens"].toDouble() == 20 && row["output_tokens"].toDouble() == 5,
                 "用量仍停留在首次局部回执");
        }
    });
    test("媒体用量缺少tokens时不显示虚构零消耗", [&] {
        auto media = paid;
        media["usage"] = Object{{"reference_uploads", 5}};
        const auto row = Billing::summarize(project, Array{job(Array{Object{{"billing", media}}})})["rows"]
                             .toArray()[0]
                             .toObject();
        need(!row.contains("input_tokens") && !row.contains("output_tokens"), "媒体用量被显示为零tokens");
    });
    test("未核费率的用量估计独立列示并随真实核价更新", [&] {
        auto estimated = paid;
        estimated["usage_cost_estimate"] = true;
        estimated["settlement"] = "pending_reconciliation";
        const auto summary = Billing::summarize(project, Array{job(Array{receipt(0, estimated)})});
        const auto total = summary["totals"].toObject()["CNY"].toObject();
        need(total["metered_estimate"].toDouble() == 8000000 && !total.contains("metered") &&
                 !total.contains("charged"),
             "刊例估计混入已核实的用量费用");
        auto confirmed = paid;
        confirmed["updated"] = 3;
        const auto updated =
            Billing::summarize(project,
                               Array{job(Array{receipt(0, estimated), receipt(0, confirmed)})})["totals"]
                .toObject()["CNY"]
                .toObject();
        need(updated["metered"].toDouble() == 8000000 && !updated.contains("metered_estimate"),
             "核价后仍累加旧估计");
    });
    return checks;
}
