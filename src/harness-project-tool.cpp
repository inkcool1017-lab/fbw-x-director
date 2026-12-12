#include "harness-project-tool.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <iostream>

namespace {
QJsonObject projectSummary(const QJsonObject &snapshot) {
    const auto shots = snapshot["shots"].toArray();
    QHash<QString, int> counts;
    for (const auto &shot : shots) ++counts[shot.toObject()["scene_id"].toString()];
    QJsonArray scenes;
    for (const auto &value : snapshot["scenes"].toArray()) {
        const auto scene = value.toObject();
        const auto id = scene["id"].toString();
        if (id.isEmpty()) continue;
        scenes.append(QJsonObject{{"scene", scene["title"].toString().left(180)}, {"seconds", scene["duration"].toDouble()},
            {"shot_count", counts.value(id)}});
    }
    return {{"revision", snapshot["revision"]}, {"scene_count", scenes.size()}, {"shot_count", shots.size()}, {"scenes", scenes}};
}

QJsonObject tool() {
    return {{"name", "read_stage_summary"}, {"description", "读取当前只读项目快照的正式场次、总镜头数及各场镜头数量。"},
        {"inputSchema", QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}, {"additionalProperties", false}}},
        {"annotations", QJsonObject{{"readOnlyHint", true}, {"destructiveHint", false}, {"idempotentHint", true}, {"openWorldHint", false}}}};
}

QJsonObject submitTool() {
    return {{"name", "enqueue_confirmed_assets"}, {"description", "向原生制作队列提交本轮已确认的资产范围并返回任务回执。资产范围由原生宿主提供。"},
        {"inputSchema", QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}, {"additionalProperties", false}}},
        {"annotations", QJsonObject{{"readOnlyHint", false}, {"destructiveHint", false}, {"idempotentHint", true}, {"openWorldHint", false}}}};
}

}

int serveHarnessProject(const QString &snapshotPath, const std::function<QJsonObject()> &enqueueConfirmed) {
    QFile input(snapshotPath);
    if (!input.open(QIODevice::ReadOnly) || input.size() > 8 * 1024 * 1024) return 2;
    const auto snapshot = QJsonDocument::fromJson(input.readAll()).object();
    if (snapshot["id"].toString().isEmpty() || !snapshot["revision"].isDouble() ||
        !snapshot["shots"].isArray() || !snapshot["scenes"].isArray()) return 2;
    const auto summary = QString::fromUtf8(QJsonDocument(projectSummary(snapshot)).toJson(QJsonDocument::Compact));
    for (std::string line; std::getline(std::cin, line);) {
        if (line.size() > 1024 * 1024) return 2;
        const auto request = QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
        if (request["jsonrpc"] != "2.0" || !request.contains("id")) continue;
        const auto method = request["method"].toString();
        const auto params = request["params"].toObject();
        QJsonObject response{{"jsonrpc", "2.0"}, {"id", request["id"]}};
        if (method == "initialize") {
            response["result"] = QJsonObject{{"protocolVersion", "2025-06-18"},
                {"capabilities", QJsonObject{{"tools", QJsonObject{}}}},
                {"serverInfo", QJsonObject{{"name", "fbwx-project-review"}, {"version", "0.1.0"}}}};
        } else if (method == "tools/list") {
            QJsonArray tools{tool()};
            if (enqueueConfirmed) tools.append(submitTool());
            response["result"] = QJsonObject{{"tools", tools}};
        } else if (method == "tools/call" && params["name"] == "read_stage_summary" && params["arguments"].toObject().isEmpty()) {
            response["result"] = QJsonObject{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", summary}}}}};
        } else if (method == "tools/call" && enqueueConfirmed && params["name"] == "enqueue_confirmed_assets" && params["arguments"].toObject().isEmpty()) {
            const auto receipt = enqueueConfirmed();
            const auto message = receipt.isEmpty() ? QString("原生队列回执暂不可读，请核对原任务。") :
                QString::fromUtf8(QJsonDocument(receipt).toJson(QJsonDocument::Compact));
            response["result"] = QJsonObject{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", message}}}},
                {"isError", receipt.isEmpty() || !receipt["failures"].toArray().isEmpty()}};
        } else if (method == "ping") {
            response["result"] = QJsonObject{};
        } else {
            response["error"] = QJsonObject{{"code", -32601}, {"message", "Unsupported project tool request"}};
        }
        std::cout << QJsonDocument(response).toJson(QJsonDocument::Compact).constData() << std::endl;
    }
    return 0;
}
