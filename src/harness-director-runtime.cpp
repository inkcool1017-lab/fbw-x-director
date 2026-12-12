#include "harness-director-runtime.h"
#include "access.h"
#include "harness-sdk.h"

#include <QUuid>

namespace {
constexpr int waitMs = 20000;
QString token() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
void require(bool condition, const QString &message) { if (!condition) throw Failure(message); }
}

QString HarnessDirectorRuntime::installation(const QString &appRoot) {
    if (Access::offlineTest()) {
        const auto fixture = qEnvironmentVariable("FBWX_OFFLINE_HARNESS_RUNTIME");
        if (!fixture.isEmpty()) return fixture;
    }
    return QDir(appRoot).filePath("runtime/harness");
}

bool HarnessDirectorRuntime::available(const QString &appRoot) { return HarnessSdk::available(installation(appRoot)); }

HarnessDirectorRuntime::HarnessDirectorRuntime(const QString &installation, const QString &runId, const Cancel &cancel, const Object &llm)
    : cancel_(cancel) {
    require(home_.isValid(), "无法建立隔离的导演运行目录");
    const QDir home(home_.path());
    const auto bridge = home.filePath("harness-bridge.cjs");
    const auto profile = home.filePath("profile.json");
    writeBytes(bridge, readBytes(":/director-runtime/harness-bridge.cjs"));
    Object provider;
    if (llm.isEmpty()) {
        require(Access::offlineTest(), "导演模型未配置：请先在模型线路里配置本地 LLM 线路");
        provider = Object{{"api", "anthropic-messages"}, {"baseURL", "https://fbwx-bridge.invalid"},
            {"apiKeyEnv", "FBWX_DIRECTOR_BRIDGE_KEY"}, {"models", Array{Object{{"id", "claude-sonnet-5-5"},
                {"contextWindow", 256000}, {"maxTokens", 8192}, {"input", Array{"text"}}}}}};
    } else {
        qputenv("FBWX_DIRECTOR_USER_KEY", llm["api_key"].toString().toUtf8());
        provider = Object{{"api", llm["api"].toString()}, {"baseURL", llm["base_url"].toString()},
            {"apiKeyEnv", "FBWX_DIRECTOR_USER_KEY"}, {"models", Array{Object{{"id", llm["model"].toString()},
                {"contextWindow", 256000}, {"maxTokens", 8192}, {"input", Array{"text"}}}}}};
    }
    const Object mcp{{"id", "fbwx-native-director"}, {"name", "@deepseek-ai/dsh-mcp-client"},
        {"config", Object{{"serverName", "fbwx"}, {"transport", "stdio"},
            {"command", HarnessSdk::executable(installation)},
            {"args", Array{bridge, "--fbwx-native-tools", home_.path()}},
            {"env", Object{{"ELECTRON_RUN_AS_NODE", "1"}}},
            {"startupTimeoutMs", 10000}, {"failOnStartupError", true}}}};
    writeBytes(profile, json(Array{Object{{"id", "llm-pi-ai"}, {"config", Object{{"providers", Object{{"fbwx-sonnet", provider}}}}}},
        Object{{"insert", Array{mcp}}}}));
    pool_.setMaxThreadCount(1);
    worker_ = QtConcurrent::run(&pool_, [this, installation, profile, bridge, runId] {
        HarnessSdk sdk(installation, home_.path(), profile, {}, bridge);
        sdk.initialize(home_.path());
        const auto session = QUuid::createUuidV5(QUuid("{94bde088-2883-41e1-82ab-dee40a745870}"), runId).toString(QUuid::WithoutBraces);
        sdk.run(session, "继续当前已登记的导演任务，按原生回执执行。", {}, [this](const Object &notice) {
            const auto type = notice["params"].toObject()["event"].toObject()["type"].toString();
            if (type.isEmpty()) return;
            QMutexLocker lock(&stateMutex_);
            lastEvent_ = type.left(64);
        },
            [this] { return stop_.load() || (cancel_ && cancel_->load()); });
        completed_.store(true);
        sdk.shutdown();
    });
}

HarnessDirectorRuntime::~HarnessDirectorRuntime() {
    stop_.store(true);
    pool_.waitForDone();
}

void HarnessDirectorRuntime::checkRunning(const QString &operation) {
    if (cancel_ && cancel_->load()) throw Failure("已停止导演任务");
    if (!worker_.isFinished()) return;
    Object diagnostic{{"code", "HARNESS_LOCAL_WAIT"}, {"waiting_for", operation}, {"confirmed_tools", toolCount_}};
    try { worker_.waitForFinished(); }
    catch (const std::exception &error) {
        diagnostic["runtime_error"] = Access::publicText(QString::fromUtf8(error.what())).left(200);
    }
    catch (...) {}
    throw ServiceFailure("Harness 本地连接已断开，已保留原任务", 503, true, diagnostic);
}

QString HarnessDirectorRuntime::awaitRequest(const QString &kind, const QString &expectedToken) {
    const QDir home(home_.path());
    static const QRegularExpression requestName("^[a-f0-9-]{36}\\.request$");
    QElapsedTimer elapsed;
    elapsed.start();
    while (elapsed.elapsed() < waitMs) {
        checkRunning(kind);
        for (const auto &item : home.entryInfoList({"*.request"}, QDir::Files | QDir::NoSymLinks)) {
            if (!requestName.match(item.fileName()).hasMatch() || item.size() > 4096) continue;
            QFile file(item.absoluteFilePath());
            if (!file.open(QIODevice::ReadOnly)) continue;
            const auto body = QJsonDocument::fromJson(file.read(4097)).object();
            file.close();
            const auto id = item.completeBaseName();
            if (body["kind"] != kind || (!expectedToken.isEmpty() && body["token"] != expectedToken)) continue;
            if (!QFile::remove(item.absoluteFilePath())) continue;
            return id;
        }
        QThread::msleep(25);
    }
    const QMutexLocker lock(&stateMutex_);
    throw ServiceFailure("Harness 未发出原任务的下一步请求，已保留原回执", 503, true,
        {{"code", "HARNESS_LOCAL_WAIT"}, {"waiting_for", kind}, {"runtime_event", lastEvent_}, {"confirmed_tools", toolCount_}});
}

void HarnessDirectorRuntime::reply(const QString &id, const Object &payload) {
    require(!id.isEmpty(), "缺少可核对的 Harness 请求");
    writeBytes(QDir(home_.path()).filePath(id + ".response"), json(payload));
}

void HarnessDirectorRuntime::offerTokens(const Array &tokens) {
    reply(turnRequest_, {{"tokens", tokens}});
    turnRequest_.clear();
}

void HarnessDirectorRuntime::awaitTurn() {
    if (!turnRequest_.isEmpty()) {
        const auto continuation = token();
        offerTokens(Array{continuation});
        reply(awaitRequest("tool", continuation), {{"ok", true}, {"state", "continue"}});
    }
    turnRequest_ = awaitRequest("turn");
}

void HarnessDirectorRuntime::offerTools(const Array &calls) {
    for (const auto &entry : calls) {
        const auto id = entry.toObject()["id"].toString();
        require(!id.isEmpty() && !tokens_.contains(id), "导演服务返回了无效工具编号");
        tokens_.insert(id, token());
    }
}

void HarnessDirectorRuntime::awaitTool(const QString &callId) {
    const auto issued = tokens_.take(callId);
    require(!issued.isEmpty(), "Harness 工具不在当前服务回执内");
    // Serve one native operation at a time. The SDK can dispatch multiple tools
    // in a different order from the original provider batch.
    if (turnRequest_.isEmpty()) turnRequest_ = awaitRequest("turn");
    offerTokens(Array{issued});
    toolRequest_ = awaitRequest("tool", issued);
}

void HarnessDirectorRuntime::completeTool(const Object &receipt) {
    Object summary{{"ok", receipt.value("status") != "deferred" && !receipt.contains("error") && receipt["failures"].toArray().isEmpty()}};
    for (const auto field : {"status", "revision", "id"}) if (receipt.contains(field)) summary[field] = receipt[field];
    reply(toolRequest_, summary);
    toolRequest_.clear();
    ++toolCount_;
}

Object HarnessDirectorRuntime::finish(Object result) {
    if (turnRequest_.isEmpty()) {
        try { turnRequest_ = awaitRequest("turn"); }
        catch (const ServiceFailure &failure) {
            if (failure.diagnostic.value("code") != "HARNESS_LOCAL_WAIT") throw;
            result["harness_completion"] = "unverified";
            result["harness_completion_error"] = Access::publicText(QString::fromUtf8(failure.what()));
            result["harness_tools"] = toolCount_;
            return result;
        }
    }
    const auto text = result["summary"].toString().trimmed();
    reply(turnRequest_, {{"text", text.isEmpty() ? QString("已保存本轮导演工作。") : text}});
    QElapsedTimer elapsed;
    elapsed.start();
    while (!completed_.load() && !worker_.isFinished() && elapsed.elapsed() < waitMs &&
           (!cancel_ || !cancel_->load())) QThread::msleep(25);
    if (!completed_.load()) {
        result["harness_completion"] = "unverified";
        if (worker_.isFinished()) try { worker_.waitForFinished(); }
        catch (const std::exception &error) {
            result["harness_completion_error"] = Access::publicText(QString::fromUtf8(error.what()));
        }
        catch (...) {}
    }
    result["harness_tools"] = toolCount_;
    return result;
}

