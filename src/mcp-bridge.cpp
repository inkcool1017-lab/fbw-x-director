#include "mcp-bridge.h"

#include "access.h"
#include "engine.h"
#include "pack-registry.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

namespace McpBridge {
namespace {

constexpr auto serversSetting = "mcp-servers";

void need(bool cond, const QString &msg) {
    if (!cond) throw Failure(msg);
}

Object findServer(const Store &store, const QString &serverId) {
    for (const auto &v : listServers(store)) {
        const auto s = v.toObject();
        if (s["id"].toString() == serverId) return s;
    }
    return {};
}

Object readJsonRpcLine(QProcess &proc, int expectedId, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    QByteArray buffer;
    while (timer.elapsed() < timeoutMs) {
        if (proc.bytesAvailable() > 0 || proc.waitForReadyRead(qMax(50, int(timeoutMs - timer.elapsed())))) {
            buffer.append(proc.readAllStandardOutput());
            int nl = buffer.indexOf('\n');
            while (nl >= 0) {
                const QByteArray line = buffer.left(nl).trimmed();
                buffer.remove(0, nl + 1);
                if (!line.isEmpty()) {
                    const auto doc = QJsonDocument::fromJson(line);
                    if (doc.isObject()) {
                        const auto obj = doc.object();
                        if (obj["id"].toInt(-1) == expectedId) return obj;
                    }
                }
                nl = buffer.indexOf('\n');
            }
        }
        if (proc.state() == QProcess::NotRunning && proc.bytesAvailable() == 0) break;
    }
    const QString errOut = QString::fromUtf8(proc.readAllStandardError()).trimmed();
    throw Failure("MCP stdio 响应超时或进程提前退出" + (errOut.isEmpty() ? QString() : ("：" + errOut.left(200))));
}

Object runStdioRpcSequence(const Object &server, const QString &method, const Object &params, int timeoutMs) {
    const QString cmd = server["command"].toString().trimmed();
    need(!cmd.isEmpty(), "MCP stdio 服务缺少可执行命令 command");
    QStringList args;
    for (const auto &a : server["args"].toArray()) args.append(a.toString());

    QProcess proc;
    proc.setProcessChannelMode(QProcess::SeparateChannels);
    const QString cwd = server["cwd"].toString().trimmed();
    if (!cwd.isEmpty() && QDir(cwd).exists()) proc.setWorkingDirectory(cwd);
    proc.start(cmd, args);
    need(proc.waitForStarted(3000), "无法启动 MCP 进程：" + cmd);

    auto sendMsg = [&](const Object &msg) {
        proc.write(json(msg, false) + "\n");
        proc.waitForBytesWritten(2000);
    };

    // 1. JSON-RPC 2.0 MCP Handshake
    sendMsg(Object{{"jsonrpc", "2.0"},
                   {"id", 1},
                   {"method", "initialize"},
                   {"params", Object{{"protocolVersion", "2024-11-05"},
                                     {"capabilities", Object{}},
                                     {"clientInfo", Object{{"name", "FBW-X OS"}, {"version", "0.20.0"}}}}}});
    const auto initResp = readJsonRpcLine(proc, 1, timeoutMs);
    if (initResp.contains("error")) {
        proc.kill();
        proc.waitForFinished(1000);
        throw Failure("MCP initialize 失败：" + initResp["error"].toObject()["message"].toString());
    }
    sendMsg(Object{{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}, {"params", Object{}}});

    // 2. Actual Method Call (`tools/list` or `tools/call`)
    sendMsg(Object{{"jsonrpc", "2.0"}, {"id", 2}, {"method", method}, {"params", params}});
    const auto resp = readJsonRpcLine(proc, 2, timeoutMs);
    proc.closeWriteChannel();
    if (!proc.waitForFinished(1200)) {
        proc.kill();
        proc.waitForFinished(500);
    }
    if (resp.contains("error")) {
        throw Failure("MCP 调用失败：" + resp["error"].toObject()["message"].toString());
    }
    return resp["result"].toObject();
}

Object runHttpRpc(const Object &server, const QString &method, const Object &params) {
    const QUrl url(server["url"].toString().trimmed());
    need(url.isValid() && (url.scheme() == "http" || url.scheme() == "https"), "MCP HTTP 地址无效");
    const QString token = server["token"].toString().trimmed();
    const QByteArray body = json(Object{{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", params}}, false);
    const QByteArray raw = httpRequest(url, body, token.toUtf8(), {});
    const auto obj = QJsonDocument::fromJson(raw).object();
    if (obj.contains("error")) {
        throw Failure("MCP HTTP 调用失败：" + obj["error"].toObject()["message"].toString());
    }
    return obj["result"].toObject();
}

} // namespace

Array listServers(const Store &store) {
    return store.setting(serversSetting)["servers"].toArray();
}

Object saveServer(Store &store, Object server) {
    const QString id = server["id"].toString().trimmed();
    need(!id.isEmpty(), "MCP 服务缺少 id");
    const QString transport = server["transport"].toString("stdio").trimmed().toLower();
    need(transport == "stdio" || transport == "http", "MCP transport 必须为 stdio 或 http");
    server["transport"] = transport;
    if (server["name"].toString().trimmed().isEmpty()) server["name"] = id;
    if (!server.contains("enabled")) server["enabled"] = true;
    server["updated_at"] = nowSeconds();

    Array all = listServers(store);
    bool replaced = false;
    for (int i = 0; i < all.size(); ++i) {
        if (all[i].toObject()["id"].toString() == id) {
            all[i] = server;
            replaced = true;
            break;
        }
    }
    if (!replaced) all.append(server);
    store.setSetting(serversSetting, Object{{"schema", "fbwx-mcp/1"}, {"servers", all}});
    return server;
}

bool removeServer(Store &store, const QString &serverId) {
    Array all = listServers(store);
    Array next;
    bool removed = false;
    for (const auto &v : all) {
        if (v.toObject()["id"].toString() == serverId) removed = true;
        else next.append(v);
    }
    if (removed) store.setSetting(serversSetting, Object{{"schema", "fbwx-mcp/1"}, {"servers", next}});
    return removed;
}

Object discoverTools(Store &store, const QString &serverId, int timeoutMs) {
    const auto server = findServer(store, serverId);
    need(!server.isEmpty(), "未找到 MCP 服务：" + serverId);
    need(server["enabled"].toBool(true), "MCP 服务已停用：" + serverId);
    const QString transport = server["transport"].toString("stdio");
    const Object result = (transport == "http")
                              ? runHttpRpc(server, "tools/list", Object{})
                              : runStdioRpcSequence(server, "tools/list", Object{}, timeoutMs);
    return Object{{"server_id", serverId},
                  {"transport", transport},
                  {"tools", result["tools"].toArray()},
                  {"discovered_at", nowSeconds()}};
}

Object callTool(Store &store, const QString &serverId, const QString &toolName, const Object &arguments,
                const QString &packId, int timeoutMs) {
    const auto server = findServer(store, serverId);
    need(!server.isEmpty(), "未找到 MCP 服务：" + serverId);
    need(server["enabled"].toBool(true), "MCP 服务已停用：" + serverId);
    need(!toolName.trimmed().isEmpty(), "MCP 工具名称不能为空");

    // Enforce capability sandbox when invoked on behalf of a pack
    if (!packId.trimmed().isEmpty()) {
        const auto packs = PackRegistry::listPacks(store, {});
        for (const auto &pv : packs) {
            const auto p = pv.toObject();
            if (p["id"].toString() == packId) {
                const QString neededCap = server["transport"].toString() == "http" ? "network:http" : "workflow:run";
                const auto caps = p["capabilities"].toArray();
                const bool allowed = caps.contains(neededCap) || caps.contains("mcp:call") || caps.contains("all");
                need(allowed, QString("行业 Pack「%1」未获得 MCP 调用所需权限：%2").arg(packId, neededCap));
                break;
            }
        }
    }

    const Object params{{"name", toolName}, {"arguments", arguments}};
    const QString transport = server["transport"].toString("stdio");
    const Object result = (transport == "http")
                              ? runHttpRpc(server, "tools/call", params)
                              : runStdioRpcSequence(server, "tools/call", params, timeoutMs);
    return Object{{"server_id", serverId},
                  {"tool", toolName},
                  {"is_error", result["isError"].toBool(false)},
                  {"content", result["content"]},
                  {"result", result}};
}

Array runTests() {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        try {
            run();
            checks.append(Object{{"name", name}, {"passed", true}});
        } catch (const std::exception &failure) {
            checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(failure.what())}});
        }
    };
    auto needLocal = [](bool cond, const QString &msg) {
        if (!cond) throw Failure(msg);
    };

    test("原生 MCP JSON-RPC 2.0 工具总线支持服务注册与真实本地 stdio 握手、工具发现与调用", [&] {
        QTemporaryDir dir;
        Store store(dir.path());
        const QString pythonExe = QStandardPaths::findExecutable("python");
        needLocal(!pythonExe.isEmpty(), "测试环境未找到 python 解释器");

        const QString mockServerPath = QDir(dir.path()).filePath("mock_mcp.py");
        writeBytes(mockServerPath, R"(import sys, json
for line in sys.stdin:
    line = line.strip()
    if not line:
        continue
    req = json.loads(line)
    m = req.get("method", "")
    rid = req.get("id")
    if m == "initialize":
        resp = {"jsonrpc":"2.0","id":rid,"result":{"protocolVersion":"2024-11-05","capabilities":{"tools":{}},"serverInfo":{"name":"mock-mcp","version":"1.0"}}}
        sys.stdout.write(json.dumps(resp) + "\n")
        sys.stdout.flush()
    elif m == "tools/list":
        resp = {"jsonrpc":"2.0","id":rid,"result":{"tools":[{"name":"echo_shot","description":"Echo shot brief"}]}}
        sys.stdout.write(json.dumps(resp) + "\n")
        sys.stdout.flush()
    elif m == "tools/call":
        args = req.get("params",{}).get("arguments",{})
        resp = {"jsonrpc":"2.0","id":rid,"result":{"isError":False,"content":[{"type":"text","text":"MCP_OK:" + str(args.get("brief",""))}]}}
        sys.stdout.write(json.dumps(resp) + "\n")
        sys.stdout.flush()
)");

        saveServer(store, Object{{"id", "local-mock-mcp"},
                                 {"name", "本地回环测试 MCP"},
                                 {"transport", "stdio"},
                                 {"command", pythonExe},
                                 {"args", Array{"-u", mockServerPath}}});
        needLocal(listServers(store).size() == 1, "MCP 服务保存失败");

        const auto disc = discoverTools(store, "local-mock-mcp", 8000);
        const auto tools = disc["tools"].toArray();
        needLocal(tools.size() == 1 && tools.first().toObject()["name"].toString() == "echo_shot",
                  "MCP tools/list 发现失败");

        const auto callRes = callTool(store, "local-mock-mcp", "echo_shot", Object{{"brief", "雨夜信号"}}, {}, 8000);
        const QString text = callRes["content"].toArray().first().toObject()["text"].toString();
        needLocal(!callRes["is_error"].toBool() && text == "MCP_OK:雨夜信号", "MCP tools/call 返回异常：" + text);
        needLocal(removeServer(store, "local-mock-mcp") && listServers(store).isEmpty(), "删除 MCP 服务失败");
    });

    return checks;
}

} // namespace McpBridge
