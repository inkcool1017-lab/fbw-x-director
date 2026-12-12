#include "harness-sdk.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcessEnvironment>
#include <stdexcept>

namespace {
void require(bool passed, const QString &reason) {
    if (!passed) throw std::runtime_error(reason.toStdString());
}
constexpr int rpcTimeoutMs = 20000;
constexpr int turnTimeoutMs = 180000;
constexpr int directorSessionTimeoutMs = 60 * 60 * 1000;
constexpr int maximumFrameBytes = 1024 * 1024;
constexpr auto modelId = "claude-sonnet-5-5";
constexpr auto cliEntry = "node_modules/@deepseek-ai/dsh/lib/bin.js";
}

QString HarnessSdk::executable(const QString &installation) {
    const QDir directory(installation);
    return directory.absoluteFilePath(QFileInfo(directory.filePath(cliEntry)).isFile() ? "node.exe" : "DeepSeek Harness.exe");
}

bool HarnessSdk::available(const QString &installation) {
    const QDir directory(installation);
    return QFileInfo(executable(installation)).isFile() &&
        (QFileInfo(directory.filePath(cliEntry)).isFile() || QFileInfo(directory.filePath("resources/app.asar")).isFile());
}

HarnessSdk::HarnessSdk(const QString &installDirectory, const QString &isolatedHome, const QString &profilePatch,
                       const QString &offlineFixture, const QString &directorBridge, const QString &workspaceMode) {
    const QDir installation(installDirectory);
    const bool standalone = QFileInfo(installation.filePath(cliEntry)).isFile();
    const auto script = installation.absoluteFilePath(standalone ? cliEntry :
        "resources/app.asar/dsh/node_modules/@deepseek-ai/dsh-desktop-host/lib/cli.js");
    require(available(installDirectory),
            "DeepSeek Harness desktop runtime files are missing.");
    require(QDir(isolatedHome).exists(), "The isolated Harness home does not exist.");
    const auto inherited = QProcessEnvironment::systemEnvironment();
    QProcessEnvironment environment;
    for (const auto *key : {"SystemRoot", "SystemDrive", "WINDIR", "ComSpec", "Path", "PATHEXT",
                            "USERNAME", "USERPROFILE", "PROGRAMDATA", "ProgramFiles"}) {
        if (inherited.contains(key)) environment.insert(key, inherited.value(key));
    }
    for (const auto *key : {"DSH_HOME", "APPDATA", "LOCALAPPDATA", "TEMP", "TMP"})
        environment.insert(key, QDir::toNativeSeparators(isolatedHome));
    if (!standalone) environment.insert("ELECTRON_RUN_AS_NODE", "1");
    environment.insert("DSH_PERMISSION_MODE", "read-only");
    QStringList arguments;
    require(offlineFixture.isEmpty() || directorBridge.isEmpty(), "Conflicting Harness launch modes.");
    if (!offlineFixture.isEmpty()) {
        require(QCoreApplication::arguments().contains("--self-test") && QFileInfo(offlineFixture).isFile(),
                "Harness provider fixtures require an offline self-test.");
        environment.insert("FBWX_FIXTURE_API_KEY", "offline-fixture");
        arguments = {"--require", offlineFixture};
    }
    if (!directorBridge.isEmpty()) {
        const QFileInfo bridge(directorBridge);
        require(bridge.isFile() && bridge.absolutePath() == QDir(isolatedHome).absolutePath(), "Invalid native director bridge.");
        environment.insert("FBWX_DIRECTOR_BRIDGE_KEY", "local-transport-only");
        environment.insert("DSH_AGENTS_HOME", QDir::toNativeSeparators(isolatedHome));
        require(workspaceMode.isEmpty() || workspaceMode == "read-only" || workspaceMode == "workspace-write",
                "Invalid project permission mode.");
        environment.insert("DSH_PERMISSION_MODE", workspaceMode.isEmpty() ? "workspace-write" : workspaceMode);
        arguments = {"--require", directorBridge};
    }
    process_.setProcessEnvironment(environment);
    process_.setWorkingDirectory(isolatedHome);
    process_.setProgram(executable(installDirectory));
    arguments.append({"--expose-internals", script, "--profile", "sdk", "--patch", profilePatch});
    process_.setArguments(arguments);
    process_.start();
    if (!process_.waitForStarted(rpcTimeoutMs))
        throw TransportFailure(process_.error() == QProcess::Timedout ? FailureKind::Timeout : FailureKind::Start,
                               "The project runtime process failed to start.");
}

HarnessSdk::~HarnessSdk() { stopProcess(); }

void HarnessSdk::stopProcess() {
    if (process_.state() == QProcess::NotRunning) return;
    process_.closeWriteChannel();
    if (process_.waitForFinished(1500)) return;
    process_.kill();
    process_.waitForFinished(1500);
}

void HarnessSdk::write(const QJsonObject &frame) {
    const auto line = QJsonDocument(frame).toJson(QJsonDocument::Compact) + '\n';
    require(process_.write(line) == line.size(), "Unable to write to the Harness SDK pipe.");
}

QJsonObject HarnessSdk::request(const QString &method, const QJsonObject &params, const Notification &notify,
                                const Cancelled &cancelled, int timeoutMs) {
    if (cancelled && cancelled()) throw std::runtime_error("Harness turn cancelled before dispatch.");
    const int id = ++nextId_;
    QJsonObject outgoing{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}};
    if (!params.isEmpty()) outgoing["params"] = params;
    write(outgoing);
    QElapsedTimer timeout;
    timeout.start();
    while (timeout.elapsed() < timeoutMs) {
        if (cancelled && cancelled()) {
            stopProcess();
            throw std::runtime_error("Harness turn cancelled; use the original request to check its result.");
        }
        buffer_ += process_.readAllStandardOutput();
        process_.readAllStandardError();
        require(buffer_.size() <= maximumFrameBytes, "The Harness SDK exceeded the bounded response buffer.");
        qsizetype end = -1;
        while ((end = buffer_.indexOf('\n')) != -1) {
            const auto message = QJsonDocument::fromJson(buffer_.left(end)).object();
            buffer_.remove(0, end + 1);
            require(message.value("jsonrpc") == "2.0", "Unexpected output from the Harness SDK pipe.");
            if (!message.value("method").toString().isEmpty()) {
                if (!message.contains("id")) {
                    if (notify && (message["method"] == "session.event" || message["method"] == "session.status") &&
                        message["params"].toObject()["sessionId"] == params["sessionId"])
                        notify(message);
                    continue;
                }
                QJsonObject response{{"jsonrpc", "2.0"}, {"id", message["id"]}};
                if (message["method"] == "approval/request") response["result"] = QJsonObject{{"outcome", "rejected"}};
                else if (message["method"] == "user-question/ask") response["result"] = QJsonObject{{"cancelled", true}};
                else response["error"] = QJsonObject{{"code", -32601}, {"message", "Unsupported host request"}};
                write(response);
                continue;
            }
            if (message["id"].toInt(-1) != id) continue;
            if (message.contains("error")) {
                const auto code = message["error"].toObject()["code"].toInt();
                require(false, QString("Harness SDK %1 returned error %2.").arg(method).arg(code));
            }
            require(message["result"].isObject(), "Unexpected Harness SDK result.");
            return message["result"].toObject();
        }
        if (process_.state() == QProcess::NotRunning) break;
        process_.waitForReadyRead(100);
    }
    throw TransportFailure(process_.state() == QProcess::NotRunning ? FailureKind::Disconnected : FailureKind::Timeout,
                           QString("Harness SDK did not complete %1.").arg(method));
}

QJsonObject HarnessSdk::initialize(const QString &cwd, const Cancelled &cancelled, int timeoutMs) {
    auto result = request("initialize", {{"cwd", QDir::toNativeSeparators(cwd)},
        {"provider", "fbwx-sonnet"}, {"model", modelId}, {"approvalRequests", true},
        {"capabilities", QJsonObject{{"userQuestions", true}}}}, {}, cancelled, timeoutMs);
    const auto server = result["serverInfo"].toObject();
    require(server["name"] == "deepseek-harness-sdk-runtime" && server["version"] == "0.0.1",
            "Unexpected Harness SDK identity or protocol revision.");
    return server;
}

void HarnessSdk::setDirectory(const QString &sessionId, const QString &cwd, const Cancelled &cancelled, int timeoutMs) {
    const auto result = request("session/working-directory/set", {{"sessionId", sessionId}, {"path", QDir::toNativeSeparators(cwd)}},
                                {}, cancelled, timeoutMs);
    const auto confirmed = QDir::cleanPath(QDir::fromNativeSeparators(result["cwd"].toString()));
    if (confirmed == QDir::cleanPath(cwd)) return;
    const auto canonical = QDir::isAbsolutePath(confirmed) ? QDir(confirmed).canonicalPath() : QString{};
    if (!canonical.isEmpty() && canonical == QDir(cwd).canonicalPath()) return;
    throw TransportFailure(FailureKind::Directory, "Harness did not confirm the session directory.");
}

QString HarnessSdk::directory(const QString &sessionId) {
    const auto result = request("session/working-directory/get", {{"sessionId", sessionId}});
    return QDir::cleanPath(QDir::fromNativeSeparators(result["cwd"].toString()));
}

void HarnessSdk::resume(const QString &sessionId) {
    request("session/resume", {{"sessionId", sessionId}});
}

QString HarnessSdk::prompt(const QString &sessionId, const QString &text, const Notification &notify,
                           const Cancelled &cancelled) {
    require(!sessionId.isEmpty() && !text.trimmed().isEmpty(), "The Harness prompt or session is empty.");
    const auto receipt = request("session/prompt", {{"sessionId", sessionId}, {"timeZone", "Asia/Shanghai"},
        {"contentBlocks", QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}}}}, notify, cancelled);
    const auto messageId = receipt["messageId"].toString();
    require(!messageId.isEmpty(), "The Harness prompt has no identifiable receipt.");
    return messageId;
}

void HarnessSdk::wait(const QString &sessionId, const Notification &notify, const Cancelled &cancelled) {
    // The production bridge keeps a single SDK turn open across multiple provider and native tool rounds.
    const bool directorSession = process_.processEnvironment().contains("FBWX_DIRECTOR_BRIDGE_KEY");
    request("session/wait", {{"sessionId", sessionId}}, notify, cancelled, directorSession ? directorSessionTimeoutMs : turnTimeoutMs);
}

QJsonObject HarnessSdk::run(const QString &sessionId, const QString &text,
                           const std::function<void(const QString &)> &acknowledged,
                           const Notification &notify, const Cancelled &cancelled) {
    QList<QJsonObject> early;
    QString messageId, answer;
    int currentTurn = -1, ownedTurn = -1;
    bool completed = false;
    const auto receive = [&](const QJsonObject &event) {
        const auto type = event["type"].toString();
        const auto data = event["data"].toObject();
        if (type == "turn/start") currentTurn = data["turn"].toInt(-1);
        if (type == "user/message" && data["id"] == messageId) ownedTurn = currentTurn;
        if (ownedTurn < 0 || data["turn"].toInt(-1) != ownedTurn) return;
        if (type == "assistant/message") {
            QString part;
            const auto message = data["message"].toObject();
            const auto source = message["source"].toObject();
            require(source["kind"] == "model" && source["model"] == modelId, "Harness reply came from an unexpected model.");
            const auto blocks = message["content"].toArray();
            for (const auto &entry : blocks) {
                const auto block = entry.toObject();
                if (block["type"] == "text") part += block["text"].toString();
            }
            if (!part.isEmpty()) answer = part;
        } else if (type == "turn/end") completed = data["reason"].toObject()["kind"] == "completed";
    };
    const auto transportEvent = [&](const QJsonObject &notification) {
        const auto event = notification["params"].toObject()["event"].toObject();
        const auto type = event["type"].toString();
        if (type == "turn/start" || type == "user/message" || type == "assistant/message" || type == "turn/end") {
            if (messageId.isEmpty()) {
                require(early.size() < 32, "Harness sent too many turn events before acknowledging the prompt.");
                early.append(event);
            } else receive(event);
        }
        if (notify) notify(notification);
    };
    messageId = prompt(sessionId, text, transportEvent, cancelled);
    if (acknowledged) acknowledged(messageId);
    for (const auto &event : early) receive(event);
    if (cancelled && cancelled()) {
        stopProcess();
        throw std::runtime_error("Harness turn cancelled after acknowledgement; check the original request.");
    }
    wait(sessionId, transportEvent, cancelled);
    require(completed && !answer.trimmed().isEmpty(), "Harness did not complete the acknowledged turn with an assistant reply.");
    return {{"session_id", sessionId}, {"message_id", messageId}, {"text", answer}};
}

void HarnessSdk::shutdown() {
    request("shutdown");
    require(process_.waitForFinished(5000) || process_.state() == QProcess::NotRunning,
            "The Harness SDK did not shut down.");
    require(process_.exitStatus() == QProcess::NormalExit && process_.exitCode() == 0,
            "The Harness SDK terminated abnormally.");
}
