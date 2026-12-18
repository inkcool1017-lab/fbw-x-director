#include "engine-discovery.h"

#include "access.h"
#include "h3-workbench.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#include <QtNetwork/QUdpSocket>

namespace EngineDiscovery {
namespace {

ProbeResponse defaultHttpProbe(const QUrl &url, int timeoutMs, const QString &bearerToken) {
    ProbeResponse out;
    if (!url.isValid() || (url.scheme() != "http" && url.scheme() != "https") || url.host().isEmpty()) {
        out.error = "无效的探测地址";
        return out;
    }
    QNetworkAccessManager manager;
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "FBW-X-OS/0.15");
    if (!bearerToken.trimmed().isEmpty()) {
        request.setRawHeader("Authorization", QByteArray("Bearer ") + bearerToken.trimmed().toUtf8());
    }
    QElapsedTimer clock;
    clock.start();
    auto *reply = manager.get(request);
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    bool timedOut = false;
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
        timedOut = true;
        reply->abort();
        loop.quit();
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timer.start(qBound(250, timeoutMs, 15000));
    loop.exec();
    out.latencyMs = double(clock.nsecsElapsed()) / 1e6;
    out.statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    out.body = reply->readAll();
    if (timedOut) {
        out.error = "连接超时";
    } else if (reply->error() != QNetworkReply::NoError && out.statusCode == 0) {
        out.error = reply->errorString();
    } else {
        out.reachable = (out.statusCode >= 200 && out.statusCode < 500);
        if (!out.reachable) out.error = QString("HTTP %1").arg(out.statusCode);
    }
    reply->deleteLater();
    return out;
}

Object defaultHardwareProbe() {
    Object hw;
    const QString appFfmpeg = QCoreApplication::applicationDirPath() + "/tools/ffmpeg.exe";
    const QString pathFfmpeg = QStandardPaths::findExecutable("ffmpeg");
    const QString ffmpegPath = QFileInfo::exists(appFfmpeg) ? appFfmpeg : pathFfmpeg;
    hw["ffmpeg_ready"] = !ffmpegPath.isEmpty();
    hw["ffmpeg_path"] = ffmpegPath;

    QString telaExe;
    const QString envRoot = qEnvironmentVariable("TELA_STUDIO_ROOT", "D:/AI/tela");
    if (QFileInfo::exists(QDir(envRoot).filePath("bin/tela.exe"))) telaExe = QDir(envRoot).filePath("bin/tela.exe");
    else if (!QStandardPaths::findExecutable("tela").isEmpty()) telaExe = QStandardPaths::findExecutable("tela");
    hw["tela_cli_ready"] = !telaExe.isEmpty();
    hw["tela_cli_path"] = telaExe;

    Array gpus;
    int maxTotalMb = 0;
    int maxFreeMb = 0;
    QProcess smi;
    smi.start("nvidia-smi", {"--query-gpu=name,memory.total,memory.free", "--format=csv,noheader,nounits"});
    if (smi.waitForFinished(1500) && smi.exitCode() == 0) {
        const auto lines = QString::fromUtf8(smi.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
        for (const auto &raw : lines) {
            const auto cols = raw.trimmed().split(',');
            if (cols.size() < 3) continue;
            const QString name = cols[0].trimmed();
            const int totalMb = cols[1].trimmed().toInt();
            const int freeMb = cols[2].trimmed().toInt();
            maxTotalMb = qMax(maxTotalMb, totalMb);
            maxFreeMb = qMax(maxFreeMb, freeMb);
            gpus.append(Object{{"name", name}, {"vram_total_mb", totalMb}, {"vram_free_mb", freeMb}});
        }
    }
    hw["gpus"] = gpus;
    hw["vram_total_mb"] = maxTotalMb;
    hw["vram_free_mb"] = maxFreeMb;
    return hw;
}

QStringList parseModelsFromResponse(const QString &kind, const QByteArray &body) {
    QStringList models;
    const auto doc = QJsonDocument::fromJson(body);
    if (!doc.isObject()) return models;
    const auto root = doc.object();
    if (kind == "ollama") {
        for (const auto &entry : root["models"].toArray()) {
            const auto name = entry.toObject()["name"].toString().trimmed();
            if (!name.isEmpty() && !models.contains(name)) models.append(name);
        }
    } else if (kind == "lmstudio" || kind == "strata" || kind == "openai_server") {
        for (const auto &entry : root["data"].toArray()) {
            const auto id = entry.toObject()["id"].toString().trimmed();
            if (!id.isEmpty() && !models.contains(id)) models.append(id);
        }
        if (models.isEmpty()) {
            for (const auto &entry : root["models"].toArray()) {
                const auto id = entry.toObject()["id"].toString(entry.toObject()["name"].toString()).trimmed();
                if (!id.isEmpty() && !models.contains(id)) models.append(id);
            }
        }
    } else if (kind == "comfyui") {
        for (const auto &entry : root["devices"].toArray()) {
            const auto name = entry.toObject()["name"].toString().trimmed();
            if (!name.isEmpty()) models.append(name);
        }
    } else if (kind == "fbwx-worker") {
        const auto engines = root["engines"].toObject();
        for (auto it = engines.begin(); it != engines.end(); ++it) {
            if (it.value().toBool()) models.append("worker:" + it.key());
        }
        if (models.isEmpty() && !root["node_name"].toString().isEmpty()) {
            models.append("worker:" + root["node_name"].toString());
        }
    }
    return models;
}

QString sanitizeHostId(const QString &host, int port) {
    QString slug = host.toLower();
    slug.replace(QRegularExpression("[^a-z0-9]+"), "-");
    slug.remove(QRegularExpression("^-+|-+$"));
    if (slug.isEmpty()) slug = "node";
    if (port > 0) slug += "-" + QString::number(port);
    return slug.left(32);
}

QString inferKindFromUrl(const QUrl &url) {
    const int port = url.port();
    if (port == 11434) return QStringLiteral("ollama");
    if (port == 1234) return QStringLiteral("lmstudio");
    if (port == 8188) return QStringLiteral("comfyui");
    if (port == 17860) return QStringLiteral("tela");
    if (port == 18900) return QStringLiteral("fbwx-worker");
    return QStringLiteral("openai_server");
}

QUrl joinProbeUrl(const QString &baseUrl, const QString &probePath) {
    QString clean = baseUrl.trimmed();
    while (clean.endsWith('/')) clean.chop(1);
    QString path = probePath;
    if (!path.startsWith('/')) path.prepend('/');
    if (clean.endsWith("/v1") && path.startsWith("/v1/")) path = path.mid(3);
    return QUrl(clean + path);
}

Object evaluateRecommendation(const Object &hardware, const Array &services) {
    int localReachable = 0;
    int remoteReachable = 0;
    bool hasLocalLlm = false;
    bool hasLocalMedia = false;
    for (const auto &entry : services) {
        const auto svc = entry.toObject();
        if (!svc["reachable"].toBool()) continue;
        if (svc["deployment"].toString() == "local") {
            ++localReachable;
            if (svc["output"].toString() == "chat") hasLocalLlm = true;
            else hasLocalMedia = true;
        } else {
            ++remoteReachable;
        }
    }
    const int vramMb = hardware["vram_total_mb"].toInt(0);
    QString topology = "online-byok";
    QString headline = "建议先接入在线模型（60 秒最快出片），后续随时扩展本地或私有服务器。";
    if (remoteReachable > 0 && localReachable > 0) {
        topology = "hybrid-cluster";
        headline = "已发现本机引擎与远程算力服务器：推荐「本地 + 服务器 + 在线」混合编排，效率与稳定性最高。";
    } else if (remoteReachable > 0) {
        topology = "remote-cluster";
        headline = "已发现可用远程/团队算力服务器：推荐直连团队算力节点并配置在线备用回退。";
    } else if (hasLocalLlm && hasLocalMedia) {
        topology = "hybrid-local-first";
        headline = "本机 LLM 与本地视觉引擎均已就绪：推荐「本地优先 + 在线高阶兜底」混合模式，兼顾零成本与高质量。";
    } else if (vramMb >= 10000 || localReachable > 0) {
        topology = "hybrid";
        headline = "检测到独立 GPU 或本机引擎：推荐在线导演 LLM 搭配本机 ComfyUI / Tela H3 渲染，大幅降低出片成本。";
    }
    return Object{{"topology", topology},
                  {"headline", headline},
                  {"local_reachable", localReachable},
                  {"remote_reachable", remoteReachable}};
}

} // namespace

QList<EndpointSpec> defaultLocalSpecs() {
    return {
        {"local-ollama", "Ollama 本机 LLM", "ollama", "ollama", "chat", "local", "http://127.0.0.1:11434",
         "/api/tags", {}},
        {"local-lmstudio", "LM Studio 本机 LLM", "lmstudio", "lmstudio", "chat", "local", "http://127.0.0.1:1234",
         "/v1/models", {}},
        {"local-strata", "Strata 本机加速 LLM", "strata", "openai-chat", "chat", "local", "http://127.0.0.1:8080/v1",
         "/models", {}},
        {"local-comfyui", "ComfyUI 本机工作流", "comfyui", "comfyui", "image", "local", "http://127.0.0.1:8188",
         "/system_stats", {}},
        {"local-tela-h3", "Tela H3 本机影音引擎", "tela", "tela", "video", "local", "http://127.0.0.1:17860",
         "/", {}},
        {"local-fbwx-worker", "FBW-X GPU 集群 Worker", "fbwx-worker", "openai-chat", "chat", "local",
         "http://127.0.0.1:18900", "/api/v1/metrics", {}},
    };
}

EndpointSpec remoteServerSpec(const QString &rawUrl, const QString &kindHint, const QString &bearerToken) {
    QString clean = rawUrl.trimmed();
    if (!clean.contains("://")) clean.prepend("http://");
    const QUrl url(clean);
    const QString kind = kindHint.trimmed().isEmpty() ? inferKindFromUrl(url) : kindHint.trimmed();
    const QString deployment = LocalProviders::inferDeployment(kind, clean);
    const QString slug = sanitizeHostId(url.host(), url.port());

    EndpointSpec spec;
    spec.kind = kind;
    spec.deployment = deployment;
    spec.baseUrl = clean;
    spec.bearerToken = bearerToken;
    if (kind == "ollama") {
        spec.id = "srv-ollama-" + slug;
        spec.name = "远程 Ollama · " + url.host();
        spec.protocol = "ollama";
        spec.output = "chat";
        spec.probePath = "/api/tags";
    } else if (kind == "lmstudio") {
        spec.id = "srv-lm-" + slug;
        spec.name = "远程 LM Studio · " + url.host();
        spec.protocol = "lmstudio";
        spec.output = "chat";
        spec.probePath = "/v1/models";
    } else if (kind == "comfyui") {
        spec.id = "srv-comfy-" + slug;
        spec.name = "远程 ComfyUI 算力机 · " + url.host();
        spec.protocol = "comfyui";
        spec.output = "image";
        spec.probePath = "/system_stats";
    } else if (kind == "tela") {
        spec.id = "srv-tela-" + slug;
        spec.name = "远程 Tela H3 渲染机 · " + url.host();
        spec.protocol = "tela";
        spec.output = "video";
        spec.probePath = "/";
    } else if (kind == "fbwx-worker") {
        spec.id = "srv-worker-" + slug;
        spec.name = "局域网 GPU 集群节点 · " + url.host();
        spec.protocol = "openai-chat";
        spec.output = "chat";
        spec.probePath = "/api/v1/metrics";
    } else {
        spec.id = "srv-llm-" + slug;
        spec.name = "私有/云端 LLM 网关 · " + url.host();
        spec.protocol = "openai-chat";
        spec.output = "chat";
        spec.probePath = "/v1/models";
    }
    return spec;
}

Array discoverLanWorkers(int timeoutMs, quint16 port, const QString &targetHost) {
    Array workers;
    const bool isLoopbackTarget = (targetHost == "127.0.0.1" || targetHost == "localhost" || targetHost == "::1");
    if (Access::offlineTest() && !isLoopbackTarget) {
        return workers;
    }

    QUdpSocket sock;
    const QHostAddress bindAddr = isLoopbackTarget ? QHostAddress::LocalHost : QHostAddress::AnyIPv4;
    if (!sock.bind(bindAddr, 0, QUdpSocket::ShareAddress)) {
        return workers;
    }

    const QHostAddress destAddr =
        targetHost.trimmed().isEmpty() ? QHostAddress::Broadcast : QHostAddress(targetHost.trimmed());
    QElapsedTimer clock;
    clock.start();
    sock.writeDatagram(QByteArrayLiteral("FBWX-DISCOVER-V1"), destAddr, port);

    QSet<QString> seen;
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&sock, &QUdpSocket::readyRead, &loop, [&] {
        while (sock.hasPendingDatagrams()) {
            QByteArray payload;
            payload.resize(int(sock.pendingDatagramSize()));
            QHostAddress sender;
            quint16 senderPort = 0;
            sock.readDatagram(payload.data(), payload.size(), &sender, &senderPort);
            const auto doc = QJsonDocument::fromJson(payload);
            if (!doc.isObject()) continue;
            const auto obj = doc.object();
            if (obj["schema"].toString() != "fbwx-worker-beacon/1") continue;
            const int httpPort = obj["port"].toInt(18900);
            QString ip = sender.toString();
            if (ip.startsWith("::ffff:")) ip = ip.mid(7);
            if (ip.isEmpty()) ip = "127.0.0.1";
            const QString key = QString("%1:%2").arg(ip).arg(httpPort);
            if (seen.contains(key)) continue;
            seen.insert(key);
            workers.append(Object{{"node_name", obj["node_name"].toString(key)},
                                  {"host", ip},
                                  {"port", httpPort},
                                  {"base_url", QString("http://%1:%2").arg(ip).arg(httpPort)},
                                  {"version", obj["version"].toString("0.25.0")},
                                  {"queue_depth", obj["queue_depth"].toInt(0)},
                                  {"gpu", obj["gpu"].toObject()},
                                  {"latency_ms", double(clock.nsecsElapsed()) / 1e6}});
        }
    });
    timer.start(qBound(80, timeoutMs, 3000));
    loop.exec();
    return workers;
}

Object scan(const QStringList &extraRemoteUrls, const ProbeTransport &transport, const HardwareProbe &hardwareProbe,
            int timeoutMs) {
    const auto probeFn = transport ? transport : ProbeTransport(defaultHttpProbe);
    const auto hwFn = hardwareProbe ? hardwareProbe : HardwareProbe(defaultHardwareProbe);

    QList<EndpointSpec> specs = defaultLocalSpecs();
    QSet<QString> seenUrls;
    for (const auto &s : specs) seenUrls.insert(s.baseUrl);
    for (const auto &raw : extraRemoteUrls) {
        if (raw.trimmed().isEmpty()) continue;
        const auto s = remoteServerSpec(raw);
        if (!seenUrls.contains(s.baseUrl)) {
            seenUrls.insert(s.baseUrl);
            specs.append(s);
        }
    }
    Array lanWorkers;
    if (!transport && !Access::offlineTest()) {
        lanWorkers = discoverLanWorkers(350);
        for (const auto &v : lanWorkers) {
            const auto w = v.toObject();
            const QString baseUrl = w["base_url"].toString();
            if (baseUrl.isEmpty() || seenUrls.contains(baseUrl)) continue;
            seenUrls.insert(baseUrl);
            auto spec = remoteServerSpec(baseUrl, "fbwx-worker");
            const QString nodeName = w["node_name"].toString();
            if (!nodeName.isEmpty()) spec.name = "LAN GPU 集群 · " + nodeName;
            specs.append(spec);
        }
    }

    const Object hardware = hwFn();
    Array services;
    for (const auto &spec : specs) {
        const QUrl probeUrl = joinProbeUrl(spec.baseUrl, spec.probePath);
        const auto response = probeFn(probeUrl, timeoutMs, spec.bearerToken);
        const QStringList models = response.reachable ? parseModelsFromResponse(spec.kind, response.body) : QStringList{};
        services.append(Object{{"id", spec.id},
                               {"name", spec.name},
                               {"kind", spec.kind},
                               {"protocol", spec.protocol},
                               {"output", spec.output},
                               {"deployment", spec.deployment},
                               {"base_url", spec.baseUrl},
                               {"probe_url", probeUrl.toString(QUrl::FullyEncoded)},
                               {"reachable", response.reachable},
                               {"status_code", response.statusCode},
                               {"latency_ms", response.latencyMs},
                               {"models", QJsonArray::fromStringList(models)},
                               {"default_model", models.isEmpty() ? QString() : models.first()},
                               {"error", response.error}});
    }

    return Object{{"schema", "fbwx-engine-discovery/1"},
                  {"scanned_at", nowSeconds()},
                  {"hardware", hardware},
                  {"services", services},
                  {"lan_workers", lanWorkers},
                  {"recommendation", evaluateRecommendation(hardware, services)}};
}

Object adoptDiscovered(Store &store, const Object &report, bool setDefaultDirector) {
    auto providers = LocalProviders::load(store);
    QMap<QString, int> indexById;
    for (int i = 0; i < providers.size(); ++i) indexById.insert(providers[i].toObject()["id"].toString(), i);

    int added = 0;
    int updated = 0;
    QString firstChatId;
    QString telaUrl;

    for (const auto &entry : report["services"].toArray()) {
        const auto svc = entry.toObject();
        if (!svc["reachable"].toBool()) continue;

        LocalProviders::Provider p;
        p.id = svc["id"].toString();
        p.name = svc["name"].toString();
        p.protocol = svc["protocol"].toString();
        p.baseUrl = svc["base_url"].toString();
        p.output = svc["output"].toString();
        p.deployment = svc["deployment"].toString("local");
        p.priority = p.deployment == "remote_server" ? 80 : 70;
        p.maxConcurrency = p.deployment == "remote_server" ? 2 : 1;
        p.modes = p.output == "chat" ? QStringList{"text"} : QStringList{"text", "image"};
        if (p.output == "image") {
            p.ratios = {"16:9", "9:16", "1:1"};
            p.sizes = {"1k", "2k"};
            p.maxReferences = 3;
        } else if (p.output == "video") {
            p.ratios = {"16:9", "9:16"};
            p.sizes = {"720p", "1080p"};
            p.maxReferences = 4;
        }
        p.tags = {p.deployment, svc["kind"].toString(), "auto-discovered"};
        const QString defaultModel = svc["default_model"].toString().trimmed();
        if (!defaultModel.isEmpty()) p.model = defaultModel;
        else if (p.protocol == "comfyui") p.model = "workflow";
        else if (p.protocol == "tela") p.model = "h3-15sigma";
        else p.model = "local-model";
        p.tools = (p.output == "chat");

        bool valid = false;
        const auto validated = LocalProviders::Provider::fromJson(p.toJson(), &valid);
        if (!valid) continue;

        if (indexById.contains(validated.id)) {
            providers[indexById[validated.id]] = validated.toJson();
            ++updated;
        } else {
            indexById.insert(validated.id, providers.size());
            providers.append(validated.toJson());
            ++added;
        }
        LocalProviders::recordTelemetry(store, validated.id, true, svc["latency_ms"].toDouble(1.0), {},
                                        svc["models"].toArray().size());
        if (validated.output == "chat" && firstChatId.isEmpty()) firstChatId = validated.id;
        if (validated.protocol == "tela" && telaUrl.isEmpty()) telaUrl = validated.baseUrl;
    }

    QString error;
    if (!LocalProviders::save(store, providers, &error)) throw Failure(error);

    if (setDefaultDirector && !firstChatId.isEmpty() &&
        store.setting("director-default-provider")["id"].toString().isEmpty()) {
        store.setSetting("director-default-provider", Object{{"id", firstChatId}});
    }
    if (!telaUrl.isEmpty()) {
        auto cfg = H3Workbench::loadConfig(store);
        cfg["studio_url"] = telaUrl;
        H3Workbench::saveConfig(store, cfg);
    }

    return Object{{"added", added},
                  {"updated", updated},
                  {"default_director", firstChatId},
                  {"tela_url", telaUrl}};
}

Object probeProvider(Store &store, const LocalProviders::Provider &provider, const ProbeTransport &transport,
                     int timeoutMs) {
    const auto probeFn = transport ? transport : ProbeTransport(defaultHttpProbe);
    QString kind = "openai_server";
    QString probePath = "/v1/models";
    if (provider.protocol == "ollama") {
        kind = "ollama";
        probePath = "/api/tags";
    } else if (provider.protocol == "lmstudio") {
        kind = "lmstudio";
        probePath = "/v1/models";
    } else if (provider.protocol == "comfyui") {
        kind = "comfyui";
        probePath = "/system_stats";
    } else if (provider.protocol == "tela" || provider.protocol == "local-http") {
        kind = "tela";
        probePath = "/";
    } else if (provider.protocol == "anthropic-messages") {
        kind = "openai_server";
        probePath = "/v1/models";
    } else if (provider.protocol == "json-media" || provider.protocol == "wan3" || provider.protocol == "seedance") {
        kind = "tela";
        probePath = "/";
    }
    const QUrl url = joinProbeUrl(provider.baseUrl, probePath);
    const QString apiKey = LocalProviders::key(store, provider.id);
    const auto resp = probeFn(url, timeoutMs, apiKey);
    const QStringList models = resp.reachable ? parseModelsFromResponse(kind, resp.body) : QStringList{};
    LocalProviders::recordTelemetry(store, provider.id, resp.reachable, resp.latencyMs, resp.error, models.size());
    return Object{{"reachable", resp.reachable},
                  {"status_code", resp.statusCode},
                  {"latency_ms", resp.latencyMs},
                  {"models", QJsonArray::fromStringList(models)},
                  {"error", resp.error},
                  {"telemetry", LocalProviders::telemetry(store, provider.id)}};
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
    auto need = [](bool condition, const QString &message) {
        if (!condition) throw Failure(message);
    };

    test("一键扫描自动识别本机 Ollama/Strata/ComfyUI/Tela 与远程服务器并给出混合拓扑建议", [&] {
        auto mockProbe = [](const QUrl &url, int, const QString &) -> ProbeResponse {
            const auto text = url.toString();
            if (text.contains("11434/api/tags")) {
                return {true, 200, 12.5, R"({"models":[{"name":"qwen2.5:14b"},{"name":"deepseek-r1:14b"}]})", {}};
            }
            if (text.contains("8080/v1/models") || text.contains("8080/models")) {
                return {true, 200, 8.2, R"({"data":[{"id":"strata-qwen3-32b"}]})", {}};
            }
            if (text.contains("17860")) {
                return {true, 200, 6.4, "<html>Tela Studio</html>", {}};
            }
            if (text.contains("192.168.1.99:8188/system_stats")) {
                return {true, 200, 24.0, R"({"devices":[{"name":"RTX 4090 24GB"}]})", {}};
            }
            return {false, 0, 100.0, {}, "connection refused"};
        };
        auto mockHw = []() -> Object {
            return {{"ffmpeg_ready", true}, {"tela_cli_ready", true}, {"vram_total_mb", 12288}, {"vram_free_mb", 10800}};
        };
        const auto report = scan({"http://192.168.1.99:8188"}, mockProbe, mockHw, 500);
        need(report["schema"].toString() == "fbwx-engine-discovery/1", "扫描报告 schema 错误");
        const auto rec = report["recommendation"].toObject();
        need(rec["topology"].toString() == "hybrid-cluster", "未识别本机+远程集群混合拓扑");
        need(rec["local_reachable"].toInt() == 3 && rec["remote_reachable"].toInt() == 1, "可达数量统计错误");

        QTemporaryDir dir;
        Store store(dir.path());
        const auto adopted = adoptDiscovered(store, report, true);
        need(adopted["added"].toInt() == 4, "一键纳管新增数量错误");
        need(!adopted["default_director"].toString().isEmpty(), "未自动设定默认导演线路");
        need(H3Workbench::loadConfig(store)["studio_url"].toString().contains("17860"), "未同步 Tela 工作台地址");
        const auto chain = LocalProviders::routeChain(store, "chat");
        need(chain.size() == 2, "纳管后的本地 chat 路由链不完整");
    });

    test("单线路探测同步写入健康遥测并可校验 H3Workbench 远程源白名单", [&] {
        QTemporaryDir dir;
        Store store(dir.path());
        LocalProviders::Provider p;
        p.id = "remote-gpu-llm";
        p.name = "云端 GPU LLM";
        p.protocol = "openai-chat";
        p.baseUrl = "https://gpu.studio.example/v1";
        p.model = "qwen3-coder";
        p.output = "chat";
        p.deployment = "remote_server";
        p.modes = {"text"};
        need(LocalProviders::save(store, Array{p.toJson()}), "保存远程线路失败");
        need(LocalProviders::setKey(store, p.id, "srv-token"), "写入远程 token 失败");

        QString seenAuth;
        auto mockProbe = [&](const QUrl &url, int, const QString &token) -> ProbeResponse {
            seenAuth = token;
            if (url.toString() == "https://gpu.studio.example/v1/models") {
                return {true, 200, 45.0, R"({"data":[{"id":"qwen3-coder"}]})", {}};
            }
            return {false, 404, 20.0, {}, "not found"};
        };
        const auto res = probeProvider(store, p, mockProbe, 500);
        need(res["reachable"].toBool(), "远程网关探测失败");
        need(seenAuth == "srv-token", "探测未携带已保存密钥");
        need(res["models"].toArray().size() == 1, "未解析模型列表");
        need(LocalProviders::telemetry(store, p.id)["state"].toString() == "healthy", "未写入健康遥测状态");

        // Verify H3Workbench origin safety for both local and configured remote server
        need(H3Workbench::isAllowedOrigin(QUrl("http://192.168.1.50:17860/api/run"),
                                          QUrl("http://192.168.1.50:17860/")),
             "同源远程 Tela 页面被误拦");
        need(!H3Workbench::isAllowedOrigin(QUrl("https://evil.example/"), QUrl("http://192.168.1.50:17860/")),
             "跨源页面未被拦截");
    });

    test("局域网 GPU 集群 UDP 零配置自动发现（Loopback 实测 + 离线广播隔离）", [&] {
        QUdpSocket responder;
        need(responder.bind(QHostAddress::LocalHost, 0), "无法绑定本地 UDP 模拟节点");
        const quint16 mockPort = responder.localPort();
        QObject::connect(&responder, &QUdpSocket::readyRead, &responder, [&] {
            while (responder.hasPendingDatagrams()) {
                QByteArray req;
                req.resize(int(responder.pendingDatagramSize()));
                QHostAddress from;
                quint16 fromPort = 0;
                responder.readDatagram(req.data(), req.size(), &from, &fromPort);
                if (req.startsWith("FBWX-DISCOVER")) {
                    const Object reply{
                        {"schema", "fbwx-worker-beacon/1"},
                        {"node_name", "studio-rtx4090-node-01"},
                        {"port", 18900},
                        {"version", "0.25.0"},
                        {"queue_depth", 1},
                        {"gpu", Object{{"available", true},
                                       {"gpus", Array{Object{{"name", "RTX 4090"}, {"vram_free_mb", 21500}}}}}}};
                    responder.writeDatagram(json(reply, false), from, fromPort);
                }
            }
        });
        const auto found = discoverLanWorkers(350, mockPort, "127.0.0.1");
        need(found.size() == 1, "UDP 零配置发现未收到本地模拟 Worker 响应");
        const auto node = found.first().toObject();
        need(node["node_name"].toString() == "studio-rtx4090-node-01", "发现节点名称不匹配");
        need(node["base_url"].toString() == "http://127.0.0.1:18900", "发现节点地址错误");
        need(node["gpu"].toObject()["available"].toBool(), "未透传 GPU 显存信息");
    });

    return checks;
}

} // namespace EngineDiscovery
