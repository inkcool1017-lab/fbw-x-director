#include "local-provider.h"

#include "access.h"
#include <QJsonArray>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUrl>
#include <QtNetwork/QNetworkRequest>
#include <algorithm>
#include <cmath>

namespace LocalProviders {
namespace {
constexpr auto providersSetting = "local-providers";
constexpr auto keysSetting = "local-provider-keys";
constexpr auto telemetrySetting = "local-provider-telemetry";
constexpr int circuitFailureThreshold = 3;
constexpr double circuitCooldownSeconds = 60.0;

const QStringList protocols{
    "openai-chat", "anthropic-messages", "openai-images", "json-media", "kie-images", "local-http",
    "comfyui", "ollama", "lmstudio", "wan3", "seedance", "tela", "openai-tts", "json-audio", "ace-music"};
const QStringList outputs{"image", "video", "chat", "audio"};
const QStringList deployments{"online", "local", "remote_server"};

QString cleanText(const QString &value, int maximum) {
    return Access::publicText(value.trimmed()).left(maximum);
}

bool validId(const QString &value) {
    static const QRegularExpression pattern("^[a-z0-9][a-z0-9-]{0,47}$");
    return pattern.match(value).hasMatch();
}

QString jsonText(const QJsonValue &value) { return QString::fromUtf8(json(value)); }

QStringList cleanList(const QJsonValue &value, const QStringList &allowed = {}) {
    QStringList result;
    for (const auto &entry : value.toArray()) {
        const auto item = entry.toString().trimmed();
        if (item.isEmpty() || item.size() > 64 || result.contains(item)) continue;
        if (!allowed.isEmpty() && !allowed.contains(item)) continue;
        result.append(item);
    }
    return result;
}

bool isLoopbackHost(const QString &host) {
    const auto lower = host.trimmed().toLower();
    return lower == "127.0.0.1" || lower == "localhost" || lower == "::1";
}

bool isPrivateNetworkHost(const QString &host) {
    const auto lower = host.trimmed().toLower();
    if (lower.startsWith("10.") || lower.startsWith("192.168.") || lower.endsWith(".local") || lower.endsWith(".lan") ||
        lower.endsWith(".internal")) {
        return true;
    }
    if (lower.startsWith("172.")) {
        const auto parts = lower.split('.');
        if (parts.size() >= 2) {
            bool ok = false;
            const int second = parts[1].toInt(&ok);
            if (ok && second >= 16 && second <= 31) return true;
        }
    }
    return false;
}

int defaultConcurrencyFor(const QString &deployment) {
    if (deployment == "local") return 1;
    if (deployment == "remote_server") return 2;
    return 4;
}

bool providerConfigured(Store &store, const Provider &item) {
    if (!item.enabled) return false;
    return !requiresKey(item) || !key(store, item.id).isEmpty();
}

bool matchesTags(const Provider &item, const QStringList &requiredTags) {
    for (const auto &tag : requiredTags) {
        if (!item.tags.contains(tag, Qt::CaseInsensitive)) return false;
    }
    return true;
}

int circuitPenalty(const Object &stats, double now) {
    const QString state = stats["state"].toString("unknown");
    const int consecutive = stats["consecutive_failures"].toInt(0);
    const double lastChecked = stats["last_checked_at"].toDouble(0.0);
    if (state == "open" || consecutive >= circuitFailureThreshold) {
        if (now > 0.0 && lastChecked > 0.0 && (now - lastChecked) >= circuitCooldownSeconds)
            return 1; // half-open probe candidate
        return 3;     // open circuit breaker
    }
    if (state == "degraded") return 2;
    if (state == "healthy") return 0;
    return 1; // unknown
}

double routeScore(const Provider &item, const Object &stats, const QString &preferredDeployment, double now) {
    const int healthRank = circuitPenalty(stats, now);
    const double successes = qMax(0.0, stats["success_count"].toDouble(0.0));
    const double failures = qMax(0.0, stats["failure_count"].toDouble(0.0));
    const double reliability = (successes + 1.0) / (successes + failures + 2.0);
    const double ewmaMs = stats["ewma_latency_ms"].toDouble(0.0);
    const double latencyPenalty = ewmaMs > 0.0 ? qMin(25.0, ewmaMs / 400.0) : 0.0;
    const double deploymentBonus = (!preferredDeployment.isEmpty() && item.deployment == preferredDeployment) ? 18.0 : 0.0;
    const double healthScore = (3 - healthRank) * 40.0;
    return healthScore + double(item.priority) + reliability * 25.0 + deploymentBonus - latencyPenalty;
}
} // namespace

bool requiresKey(const Provider &provider) {
    static const QStringList keyless{"comfyui", "ollama", "lmstudio", "tela", "local-http", "ace-music"};
    return !keyless.contains(provider.protocol);
}

QString inferDeployment(const QString &protocol, const QString &baseUrl) {
    const QUrl url(baseUrl.trimmed());
    const QString host = url.host();
    if (isLoopbackHost(host)) return QStringLiteral("local");
    if (isPrivateNetworkHost(host)) return QStringLiteral("remote_server");
    if (protocol == "comfyui" || protocol == "ollama" || protocol == "lmstudio" || protocol == "tela" ||
        protocol == "local-http") {
        return host.isEmpty() ? QStringLiteral("local") : QStringLiteral("remote_server");
    }
    return QStringLiteral("online");
}

Object Provider::toJson(bool includeKey, const QString &key) const {
    const QString resolvedDeployment = deployments.contains(deployment) ? deployment : inferDeployment(protocol, baseUrl);
    Object result{{"id", id},
                  {"name", name},
                  {"protocol", protocol},
                  {"base_url", baseUrl},
                  {"model", model},
                  {"output", output},
                  {"auth", auth},
                  {"deployment", resolvedDeployment},
                  {"priority", qBound(0, priority, 100)},
                  {"max_concurrency", qBound(1, maxConcurrency, 32)},
                  {"enabled", enabled},
                  {"modes", QJsonArray::fromStringList(modes)},
                  {"ratios", QJsonArray::fromStringList(ratios)},
                  {"sizes", QJsonArray::fromStringList(sizes)},
                  {"prompt_max", promptMax},
                  {"max_references", maxReferences},
                  {"pricing", Object{{"currency", currency}, {"per_request_micros", double(priceMicros)}}},
                  {"tools", tools}};
    if (!fallbackId.isEmpty()) result["fallback_id"] = fallbackId;
    if (vramMb > 0) result["vram_mb"] = vramMb;
    if (!tags.isEmpty()) result["tags"] = QJsonArray::fromStringList(tags);
    if (!workflow.isEmpty()) result["workflow"] = workflow;
    if (!bindings.isEmpty()) result["bindings"] = bindings;
    if (includeKey) result["api_key"] = key;
    return result;
}

Provider Provider::fromJson(const Object &value, bool *ok) {
    Provider result;
    result.id = value["id"].toString().trimmed();
    result.name = cleanText(value["name"].toString(), 64);
    result.protocol = value["protocol"].toString().trimmed();
    result.baseUrl = value["base_url"].toString().trimmed();
    result.model = value["model"].toString().trimmed();
    result.output = value["output"].toString().trimmed();
    result.auth = value["auth"].toString().trimmed().isEmpty() ? QStringLiteral("bearer") : value["auth"].toString();
    const QString rawDeployment = value["deployment"].toString().trimmed();
    result.deployment = deployments.contains(rawDeployment) ? rawDeployment : inferDeployment(result.protocol, result.baseUrl);
    result.priority = qBound(0, value["priority"].toInt(50), 100);
    const QString rawFallback = value["fallback_id"].toString().trimmed();
    result.fallbackId = (validId(rawFallback) && rawFallback != result.id) ? rawFallback : QString();
    result.maxConcurrency = qBound(1, value["max_concurrency"].toInt(defaultConcurrencyFor(result.deployment)), 32);
    result.vramMb = qBound(0, value["vram_mb"].toInt(0), 196608);
    result.tags = cleanList(value["tags"]);
    result.enabled = value.contains("enabled") ? value["enabled"].toBool(true) : true;
    result.modes = cleanList(value["modes"]);
    result.ratios = cleanList(value["ratios"]);
    result.sizes = cleanList(value["sizes"]);
    result.promptMax = qBound(1, value["prompt_max"].toInt(900), 20000);
    result.maxReferences = qBound(0, value["max_references"].toInt(0), 16);
    const auto pricing = value["pricing"].toObject();
    result.priceMicros = qMax<qint64>(0, qint64(pricing["per_request_micros"].toDouble(0)));
    result.currency = pricing["currency"].toString("CNY").left(8).toUpper();
    result.tools = value["tools"].toBool(result.output == "chat");
    result.workflow = value["workflow"].toObject();
    result.bindings = value["bindings"].toObject();

    const QUrl url(result.baseUrl);
    const bool urlOk = url.isValid() && (url.scheme() == "https" || url.scheme() == "http") &&
                       !url.host().isEmpty() && url.userInfo().isEmpty() && url.query().isEmpty() &&
                       url.fragment().isEmpty();
    const bool okValue = validId(result.id) && !result.name.isEmpty() && protocols.contains(result.protocol) &&
                         urlOk && !result.model.isEmpty() && outputs.contains(result.output) &&
                         (result.auth == "bearer" || result.auth == "x-api-key") && !result.modes.isEmpty();
    if (!okValue) result = {};
    if (ok) *ok = okValue;
    return result;
}

Array defaults() {
    Provider h3;
    h3.id = "zzdh-h3";
    h3.name = "MiniMax H3 Image · ZZDH";
    h3.protocol = "json-media";
    h3.baseUrl = "https://www.zizidonghua.com";
    h3.model = "minimax-h3-image";
    h3.output = "image";
    h3.deployment = "online";
    h3.priority = 70;
    h3.maxConcurrency = 4;
    h3.tags = {"quality", "h3"};
    h3.modes = {"text", "image"};
    h3.ratios = {"1:1", "16:9", "9:16", "4:3", "3:4", "3:2"};
    h3.sizes = {"1k", "2k", "4k"};
    h3.promptMax = 900;
    h3.maxReferences = 3;
    h3.priceMicros = 50000;
    return {h3.toJson()};
}

Array presets() {
    auto make = [](const QString &id, const QString &name, const QString &protocol, const QString &baseUrl,
                   const QString &model, const QString &output, const QString &deployment, int priority,
                   int maxConcurrency, const QStringList &tags, const QStringList &modes,
                   const QStringList &ratios = {}, const QStringList &sizes = {}, int promptMax = 4000,
                   int maxRefs = 0, const QString &auth = "bearer") {
        Provider p;
        p.id = id;
        p.name = name;
        p.protocol = protocol;
        p.baseUrl = baseUrl;
        p.model = model;
        p.output = output;
        p.auth = auth;
        p.deployment = deployment;
        p.priority = priority;
        p.maxConcurrency = maxConcurrency;
        p.tags = tags;
        p.modes = modes;
        p.ratios = ratios;
        p.sizes = sizes;
        p.promptMax = promptMax;
        p.maxReferences = maxRefs;
        p.tools = (output == "chat");
        return p.toJson();
    };

    return {
        // ---- Online APIs ----
        make("online-deepseek", "DeepSeek 导演 LLM（在线）", "openai-chat", "https://api.deepseek.com/v1",
             "deepseek-chat", "chat", "online", 80, 4, {"online", "reasoning", "budget"}, {"text"}),
        make("online-openai", "OpenAI 兼容 LLM（在线）", "openai-chat", "https://api.openai.com/v1", "gpt-4o",
             "chat", "online", 85, 4, {"online", "quality"}, {"text", "image"}),
        make("online-anthropic", "Anthropic Claude（在线）", "anthropic-messages", "https://api.anthropic.com",
             "claude-sonnet-4-20250514", "chat", "online", 90, 4, {"online", "quality"}, {"text", "image"}, {}, {},
             8000, 0, "x-api-key"),
        make("zzdh-h3", "MiniMax H3 Image · ZZDH（在线）", "json-media", "https://www.zizidonghua.com",
             "minimax-h3-image", "image", "online", 75, 4, {"online", "quality", "h3"}, {"text", "image"},
             {"16:9", "9:16", "1:1", "4:3", "3:4"}, {"1k", "2k", "4k"}, 900, 3),
        make("online-wan3", "Wan3 视频生成（在线）", "wan3", "https://api.example.com", "wan-2.6", "video", "online",
             75, 2, {"online", "video"}, {"text", "image"}, {"16:9", "9:16"}, {"720p", "1080p"}, 2000, 2),
        make("online-seedance", "Seedance 视频生成（在线）", "seedance", "https://api.example.com", "seedance-1.5",
             "video", "online", 75, 2, {"online", "video"}, {"text", "image"}, {"16:9", "9:16"}, {"720p", "1080p"},
             2000, 2),
        make("online-tts", "OpenAI 兼容配音 TTS（在线）", "openai-tts", "https://api.openai.com/v1", "gpt-4o-mini-tts",
             "audio", "online", 70, 4, {"online", "audio", "tts"}, {"text"}, {}, {}, 4096, 0),

        // ---- Local Engines ----
        make("local-ollama", "Ollama 本机 LLM（免费离线）", "ollama", "http://127.0.0.1:11434", "qwen2.5:14b",
             "chat", "local", 65, 1, {"local", "offline", "free"}, {"text"}),
        make("local-lmstudio", "LM Studio 本机 LLM", "lmstudio", "http://127.0.0.1:1234", "local-model", "chat",
             "local", 65, 1, {"local", "offline", "free"}, {"text"}),
        make("local-strata", "Strata 本机加速 LLM（:8080）", "openai-chat", "http://127.0.0.1:8080/v1",
             "local-strata", "chat", "local", 75, 1, {"local", "offline", "fast"}, {"text", "image"}),
        make("local-comfyui", "ComfyUI 本机工作流（:8188）", "comfyui", "http://127.0.0.1:8188", "workflow", "image",
             "local", 70, 1, {"local", "gpu-local", "workflow"}, {"text", "image"}, {"16:9", "9:16", "1:1"},
             {"1k", "2k"}, 4000, 3),
        make("local-tela-h3", "Tela H3 本机影音引擎（:17860）", "tela", "http://127.0.0.1:17860", "h3-15sigma",
             "video", "local", 80, 1, {"local", "gpu-local", "h3", "video", "audio"}, {"text", "image"},
             {"16:9", "9:16"}, {"720p", "1080p"}, 4000, 4),

        // ---- Remote / Private Cloud Server Deployment ----
        make("server-llm-gateway", "团队/云端私有 LLM 网关", "openai-chat", "http://192.168.1.100:8080/v1",
             "team-default-llm", "chat", "remote_server", 82, 6, {"team-shared", "private-cloud"}, {"text", "image"}),
        make("server-comfyui-node", "团队共享 ComfyUI 算力服务器", "comfyui", "http://192.168.1.100:8188", "workflow",
             "image", "remote_server", 78, 2, {"team-shared", "gpu-cluster"}, {"text", "image"},
             {"16:9", "9:16", "1:1"}, {"1k", "2k"}, 4000, 3),
        make("server-tela-node", "团队/云端 Tela H3 渲染服务器", "tela", "http://192.168.1.100:17860", "h3-15sigma",
             "video", "remote_server", 85, 2, {"team-shared", "gpu-cluster", "h3"}, {"text", "image"},
             {"16:9", "9:16"}, {"720p", "1080p"}, 4000, 4),
    };
}

void ensureDefaults(Store &store) {
    if (load(store).isEmpty()) save(store, defaults());
}

Array load(Store &store) {
    const auto stored = store.setting(providersSetting)["providers"].toArray();
    Array result;
    for (const auto &entry : stored) {
        bool ok = false;
        const auto item = Provider::fromJson(entry.toObject(), &ok);
        if (ok) result.append(item.toJson());
    }
    return result;
}

bool save(Store &store, const Array &providers, QString *error) {
    Array clean;
    QStringList ids;
    for (const auto &entry : providers) {
        bool ok = false;
        const auto item = Provider::fromJson(entry.toObject(), &ok);
        if (!ok) {
            if (error) *error = "线路配置不完整或协议、地址无效";
            return false;
        }
        if (ids.contains(item.id)) {
            if (error) *error = "线路标识重复";
            return false;
        }
        ids.append(item.id);
        clean.append(item.toJson());
    }
    store.setSetting(providersSetting, Object{{"providers", clean}});
    return true;
}

QString key(Store &store, const QString &providerId) {
    const auto sealedObject = store.setting(keysSetting);
    const auto encoded = sealedObject[providerId].toString();
    if (encoded.isEmpty()) return {};
    const auto sealed = QByteArray::fromBase64(encoded.toLatin1());
    return QString::fromUtf8(Access::unprotect(sealed));
}

bool setKey(Store &store, const QString &providerId, const QString &value, QString *error) {
    if (!validId(providerId) || value.trimmed().isEmpty() || value.size() > 4096) {
        if (error) *error = "密钥为空或线路标识无效";
        return false;
    }
    auto keys = store.setting(keysSetting);
    keys[providerId] = QString::fromLatin1(Access::protect(value.trimmed().toUtf8()).toBase64());
    store.setSetting(keysSetting, keys);
    return true;
}

bool remove(Store &store, const QString &providerId, QString *error) {
    auto providers = load(store);
    Array kept;
    bool found = false;
    for (const auto &entry : providers) {
        if (entry.toObject()["id"].toString() == providerId) {
            found = true;
            continue;
        }
        kept.append(entry);
    }
    if (!found) {
        if (error) *error = "线路不存在";
        return false;
    }
    if (!save(store, kept, error)) return false;
    auto keys = store.setting(keysSetting);
    keys.remove(providerId);
    store.setSetting(keysSetting, keys);
    clearTelemetry(store, providerId);
    return true;
}

QString clampPrompt(const Provider &provider, const QString &prompt) {
    const auto maximum = qBound(1, provider.promptMax, 20000);
    auto result = prompt.trimmed();
    if (result.size() <= maximum) return result;
    result = result.left(maximum);
    if (!result.isEmpty() && result.back().isHighSurrogate()) result.chop(1);
    return result;
}

Object catalog(Store &store) {
    Array models;
    for (const auto &entry : load(store)) {
        auto item = entry.toObject();
        const auto value = Provider::fromJson(item, nullptr);
        const auto hasKey = !key(store, value.id).isEmpty();
        item["configured"] = value.enabled && (hasKey || !requiresKey(value));
        item["api_key"] = QString();
        item["health"] = telemetry(store, value.id);
        models.append(item);
    }
    return Object{{"schema", "fbwx-local-providers/2"}, {"models", models}};
}

Object llmProfile(Store &store) {
    const auto preferred = store.setting("director-default-provider")["id"].toString();
    const auto chain = routeChain(store, "chat", preferred);
    for (const auto &item : chain) {
        const auto apiKey = key(store, item.id);
        const auto api =
            item.protocol == "anthropic-messages"
                ? QStringLiteral("anthropic-messages")
                : ((item.protocol == "openai-chat" || item.protocol == "ollama" || item.protocol == "lmstudio" ||
                    item.protocol == "local-http")
                       ? QStringLiteral("openai-completions")
                       : QString());
        if (api.isEmpty()) continue;
        // Keyless local engines (e.g. Ollama / LM Studio / local Strata) pass a non-empty placeholder token
        // only when needed by OpenAI SDK clients while preserving actual DPAPI keys when configured.
        const bool keylessLocal = !requiresKey(item) || (item.deployment == "local" && item.protocol == "openai-chat");
        if (apiKey.isEmpty() && !keylessLocal) continue;
        return Object{{"api", api},
                      {"base_url", item.baseUrl},
                      {"model", item.model},
                      {"api_key", apiKey.isEmpty() ? QStringLiteral("local-no-key") : apiKey},
                      {"name", item.name},
                      {"provider_id", item.id},
                      {"deployment", item.deployment},
                      {"fallback_id", item.fallbackId},
                      {"tools", item.tools}};
    }
    return {};
}

Array localCatalog(Store &store) {
    Array result;
    for (const auto &entry : load(store)) {
        const auto item = LocalProviders::Provider::fromJson(entry.toObject());
        if (item.id.isEmpty() || !item.enabled) continue;
        if (requiresKey(item) && LocalProviders::key(store, item.id).isEmpty()) continue;
        Array presetsList;
        for (const auto &ratio : item.ratios)
            for (const auto &size : item.sizes)
                presetsList.append(Object{{"id", size + "-" + QString(ratio).replace(':', '_')},
                                          {"size", size},
                                          {"aspect_ratio", ratio},
                                          {"label", size + " · " + ratio}});
        if (presetsList.isEmpty())
            presetsList.append(Object{{"id", "default"}, {"size", ""}, {"aspect_ratio", ""}, {"label", item.name}});
        result.append(Object{{"id", "local:" + item.id},
                             {"name", item.name},
                             {"output", item.output},
                             {"deployment", item.deployment},
                             {"priority", item.priority},
                             {"fallback_id", item.fallbackId},
                             {"max_concurrency", item.maxConcurrency},
                             {"family", "local"},
                             {"model_family", "local"},
                             {"default_for", Array{"asset", "storyboard"}},
                             {"presets", presetsList},
                             {"formats", Array{"provider"}},
                             {"seconds", Array{}},
                             {"max_references", item.maxReferences},
                             {"capabilities", Object{{"modes", QJsonArray::fromStringList(item.modes)}}},
                             {"price", Object{{"currency", item.currency}, {"credits", 0}}},
                             {"health", telemetry(store, item.id)},
                             {"configured", true}});
    }
    return result;
}

Provider provider(Store &store, const QString &providerId, bool *ok) {
    for (const auto &entry : load(store)) {
        bool parsed = false;
        const auto item = Provider::fromJson(entry.toObject(), &parsed);
        if (parsed && item.id == providerId) {
            if (ok) *ok = true;
            return item;
        }
    }
    if (ok) *ok = false;
    return {};
}

Object telemetry(Store &store, const QString &providerId) {
    const auto all = store.setting(telemetrySetting);
    const auto entry = all[providerId].toObject();
    if (entry.isEmpty()) {
        return Object{{"state", "unknown"},
                      {"success_count", 0},
                      {"failure_count", 0},
                      {"consecutive_failures", 0},
                      {"ewma_latency_ms", 0.0},
                      {"last_latency_ms", 0.0},
                      {"last_checked_at", 0.0}};
    }
    return entry;
}

void recordTelemetry(Store &store, const QString &providerId, bool success, double latencyMs, const QString &error,
                     int modelsCount) {
    if (!validId(providerId)) return;
    auto all = store.setting(telemetrySetting);
    auto entry = all[providerId].toObject();
    const int prevSuccess = entry["success_count"].toInt(0);
    const int prevFailure = entry["failure_count"].toInt(0);
    const int prevConsecutive = entry["consecutive_failures"].toInt(0);
    const double prevEwma = entry["ewma_latency_ms"].toDouble(0.0);
    const double clampedLatency = qMax(0.0, latencyMs);
    const double nextEwma = (prevEwma <= 0.0) ? clampedLatency : (0.3 * clampedLatency + 0.7 * prevEwma);

    if (success) {
        entry["success_count"] = prevSuccess + 1;
        entry["consecutive_failures"] = 0;
        entry["state"] = "healthy";
        entry["last_error"] = QString();
    } else {
        const int nextConsecutive = prevConsecutive + 1;
        entry["failure_count"] = prevFailure + 1;
        entry["consecutive_failures"] = nextConsecutive;
        entry["state"] = nextConsecutive >= circuitFailureThreshold ? "open" : "degraded";
        entry["last_error"] = cleanText(error, 200);
    }
    entry["last_latency_ms"] = clampedLatency;
    entry["ewma_latency_ms"] = nextEwma;
    entry["last_checked_at"] = nowSeconds();
    if (modelsCount >= 0) entry["models_count"] = modelsCount;
    all[providerId] = entry;
    store.setSetting(telemetrySetting, all);
}

void clearTelemetry(Store &store, const QString &providerId) {
    if (providerId.isEmpty()) {
        store.setSetting(telemetrySetting, Object{});
        return;
    }
    auto all = store.setting(telemetrySetting);
    all.remove(providerId);
    store.setSetting(telemetrySetting, all);
}

QList<Provider> routeChain(Store &store, const QString &output, const QString &preferredId,
                           const QStringList &requiredTags, const QString &preferredDeployment, double nowEpoch) {
    const double now = nowEpoch >= 0.0 ? nowEpoch : nowSeconds();
    QMap<QString, Provider> byId;
    QList<Provider> candidates;
    for (const auto &entry : load(store)) {
        bool ok = false;
        const auto item = Provider::fromJson(entry.toObject(), &ok);
        if (!ok || item.output != output || !item.enabled) continue;
        const bool keylessLocalChat = (item.output == "chat" && item.deployment == "local" && item.protocol == "openai-chat");
        if (!providerConfigured(store, item) && !keylessLocalChat) continue;
        byId.insert(item.id, item);
        if (matchesTags(item, requiredTags)) candidates.append(item);
    }

    QList<Provider> ordered;
    QSet<QString> visited;

    // 1. Follow explicit preferredId -> fallbackId chain safely (cycle-guarded).
    QString cursor = preferredId.trimmed();
    while (!cursor.isEmpty() && !visited.contains(cursor) && byId.contains(cursor)) {
        visited.insert(cursor);
        const auto &item = byId[cursor];
        if (matchesTags(item, requiredTags)) ordered.append(item);
        cursor = item.fallbackId;
    }

    // 2. Append remaining matching providers sorted by adaptive score (health + priority + reliability + latency).
    QList<Provider> rest;
    for (const auto &item : candidates) {
        if (!visited.contains(item.id)) rest.append(item);
    }
    std::stable_sort(rest.begin(), rest.end(), [&](const Provider &a, const Provider &b) {
        const double sa = routeScore(a, telemetry(store, a.id), preferredDeployment, now);
        const double sb = routeScore(b, telemetry(store, b.id), preferredDeployment, now);
        if (std::abs(sa - sb) > 1e-6) return sa > sb;
        return a.id < b.id;
    });
    for (const auto &item : rest) ordered.append(item);
    return ordered;
}

Object exportShareableTemplates(Store &store, const QString &bundleName) {
    Array templates;
    for (const auto &entry : load(store)) {
        bool ok = false;
        const auto item = Provider::fromJson(entry.toObject(), &ok);
        if (!ok) continue;
        auto clean = item.toJson(false);
        clean.remove("api_key");
        templates.append(clean);
    }
    return Object{{"schema", "fbwx-provider-templates/1"},
                  {"name", cleanText(bundleName.isEmpty() ? QStringLiteral("FBW-X 线路模板包") : bundleName, 64)},
                  {"exported_at", nowSeconds()},
                  {"secrets_included", false},
                  {"providers", templates}};
}

int importTemplates(Store &store, const Object &bundle, bool overwriteExisting, QString *error) {
    if (bundle["schema"].toString() != "fbwx-provider-templates/1") {
        if (error) *error = "无效的线路模板包格式";
        return -1;
    }
    auto current = load(store);
    QMap<QString, int> indexById;
    for (int i = 0; i < current.size(); ++i) indexById.insert(current[i].toObject()["id"].toString(), i);

    int imported = 0;
    for (const auto &entry : bundle["providers"].toArray()) {
        auto raw = entry.toObject();
        raw.remove("api_key"); // enforce zero-secret import hygiene
        bool ok = false;
        const auto item = Provider::fromJson(raw, &ok);
        if (!ok) continue;
        if (indexById.contains(item.id)) {
            if (!overwriteExisting) continue;
            current[indexById[item.id]] = item.toJson(false);
            ++imported;
        } else {
            indexById.insert(item.id, current.size());
            current.append(item.toJson(false));
            ++imported;
        }
    }
    if (!save(store, current, error)) return -1;
    return imported;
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
    QTemporaryDir directory;
    Store store(directory.path());
    const auto seed = defaults();
    need(save(store, seed), "默认线路保存失败");
    test("默认线路包含 ZZDH H3 且带能力上限", [&] {
        const auto loaded = load(store);
        need(loaded.size() == 1, "默认线路数量错误");
        const auto item = Provider::fromJson(loaded.first().toObject());
        need(item.id == "zzdh-h3" && item.protocol == "json-media", "默认线路协议错误");
        need(item.promptMax == 900 && item.maxReferences == 3, "默认线路能力上限错误");
        need(item.baseUrl == "https://www.zizidonghua.com", "默认线路地址错误");
        need(item.deployment == "online", "默认线路部署拓扑错误");
    });
    test("线路保存与重载保持能力字段", [&] {
        auto items = load(store);
        auto item = items.first().toObject();
        item["name"] = "本地 H3";
        items[0] = item;
        need(save(store, items), "线路更新失败");
        const auto loaded = Provider::fromJson(load(store).first().toObject());
        need(loaded.name == "本地 H3", "线路名称未保存");
    });
    test("llmProfile 优先默认导演线路，未设默认时回落首个可用线路", [&] {
        auto items = load(store);
        auto chatA = Provider::fromJson(seed.first().toObject()).toJson();
        chatA["id"] = "llm-a";
        chatA["name"] = "LLM A";
        chatA["protocol"] = "openai-chat";
        chatA["base_url"] = "https://llm-a.invalid/v1";
        chatA["model"] = "model-a";
        chatA["output"] = "chat";
        chatA["modes"] = QJsonArray::fromStringList(QStringList{"text"});
        auto chatB = chatA;
        chatB["id"] = "llm-b";
        chatB["name"] = "LLM B";
        chatB["model"] = "model-b";
        items.append(chatA);
        items.append(chatB);
        need(save(store, items), "保存 chat 线路失败");
        need(setKey(store, "llm-a", "key-a"), "写入 A 密钥失败");
        need(setKey(store, "llm-b", "key-b"), "写入 B 密钥失败");
        need(llmProfile(store)["provider_id"].toString() == "llm-a", "默认 llmProfile 不是首个可用线路");
        need(llmProfile(store)["tools"].isBool(), "llmProfile 未携带工具能力标记");
        store.setSetting("director-default-provider", Object{{"id", "llm-b"}});
        need(llmProfile(store)["provider_id"].toString() == "llm-b", "llmProfile 未跟随默认导演线路");
        store.setSetting("director-default-provider", Object{{"id", "missing"}});
        need(llmProfile(store)["provider_id"].toString() == "llm-a", "默认线路缺失时未回落");
        store.setSetting("director-default-provider", Object{});
        need(save(store, seed), "恢复默认线路失败");
    });
    test("无效协议与带查询地址被拒绝", [&] {
        auto item = Provider::fromJson(seed.first().toObject()).toJson();
        bool ok = true;
        item["protocol"] = "ftp";
        Provider::fromJson(item, &ok);
        need(!ok, "无效协议被接受");
        ok = true;
        item = Provider::fromJson(seed.first().toObject()).toJson();
        item["base_url"] = "https://example.com/?token=1";
        Provider::fromJson(item, &ok);
        need(!ok, "带查询地址被接受");
    });
    test("密钥以 DPAPI 密封且不进入目录", [&] {
        need(setKey(store, "zzdh-h3", "tp-secret-value"), "密钥保存失败");
        const auto sealed = store.setting(keysSetting)["zzdh-h3"].toString();
        need(!sealed.contains("tp-secret-value"), "密钥以明文落库");
        need(key(store, "zzdh-h3") == "tp-secret-value", "密钥读取失败");
        const auto publicCatalog = jsonText(catalog(store));
        need(!publicCatalog.contains("tp-secret-value"), "密钥进入模型目录");
        need(catalog(store)["models"].toArray().first().toObject()["configured"].toBool(), "已配置线路未标记");
    });
    test("prompt 按线路上限截断并保留字符边界", [&] {
        const auto item = Provider::fromJson(seed.first().toObject());
        const auto clamped = clampPrompt(item, QString(2000, QChar(0x4e2d)));
        need(clamped.size() == 900, "prompt 未按上限截断");
        const auto emoji = QString("a") + QString::fromUcs4(U"\U0001F600") + QString(2000, 'b');
        need(!clampPrompt(item, emoji).back().isHighSurrogate(), "截断破坏代理对");
    });
    test("三模算力拓扑推断与全套开箱预设均合法", [&] {
        need(inferDeployment("ollama", "http://127.0.0.1:11434") == "local", "本机回环未判为 local");
        need(inferDeployment("comfyui", "http://192.168.1.50:8188") == "remote_server", "内网节点未判为 remote_server");
        need(inferDeployment("openai-chat", "https://api.deepseek.com/v1") == "online", "公网 API 未判为 online");
        const auto allPresets = presets();
        need(allPresets.size() >= 12, "开箱预设数量不足");
        bool hasOnline = false, hasLocal = false, hasRemote = false;
        for (const auto &entry : allPresets) {
            bool ok = false;
            const auto p = Provider::fromJson(entry.toObject(), &ok);
            need(ok, "开箱预设存在非法条目：" + entry.toObject()["id"].toString());
            hasOnline |= (p.deployment == "online");
            hasLocal |= (p.deployment == "local");
            hasRemote |= (p.deployment == "remote_server");
        }
        need(hasOnline && hasLocal && hasRemote, "预设未完整覆盖在线/本机/远程服务器三模拓扑");
    });
    test("免密钥本机 LLM 与主备循环保护路由正常工作", [&] {
        QTemporaryDir isolated;
        Store s(isolated.path());
        Provider localOllama;
        localOllama.id = "local-ollama";
        localOllama.name = "本机 Ollama";
        localOllama.protocol = "ollama";
        localOllama.baseUrl = "http://127.0.0.1:11434";
        localOllama.model = "qwen2.5:14b";
        localOllama.output = "chat";
        localOllama.deployment = "local";
        localOllama.priority = 60;
        localOllama.fallbackId = "remote-gw";
        localOllama.modes = {"text"};

        Provider remoteGw = localOllama;
        remoteGw.id = "remote-gw";
        remoteGw.name = "团队算力网关";
        remoteGw.protocol = "openai-chat";
        remoteGw.baseUrl = "http://192.168.1.100:8080/v1";
        remoteGw.deployment = "remote_server";
        remoteGw.priority = 80;
        remoteGw.fallbackId = "local-ollama"; // intentional cycle to test cycle guard

        need(save(s, Array{localOllama.toJson(), remoteGw.toJson()}), "保存混合线路失败");
        need(setKey(s, "remote-gw", "team-token"), "写入远程密钥失败");
        const auto prof = llmProfile(s);
        need(!prof.isEmpty(), "免密钥本机与远程线路未产出 llmProfile");
        const auto chain = routeChain(s, "chat", "local-ollama");
        need(chain.size() == 2 && chain[0].id == "local-ollama" && chain[1].id == "remote-gw",
             "主备回退链未正确展开或未防护循环");
    });
    test("自适应遥测与熔断器自动降级故障线路并按冷却恢复", [&] {
        QTemporaryDir isolated;
        Store s(isolated.path());
        Provider fast;
        fast.id = "node-fast";
        fast.name = "高优节点";
        fast.protocol = "ollama";
        fast.baseUrl = "http://127.0.0.1:11434";
        fast.model = "m1";
        fast.output = "chat";
        fast.deployment = "local";
        fast.priority = 90;
        fast.modes = {"text"};

        Provider steady = fast;
        steady.id = "node-steady";
        steady.name = "稳定节点";
        steady.priority = 70;

        need(save(s, Array{fast.toJson(), steady.toJson()}), "保存遥测测试线路失败");
        recordTelemetry(s, "node-steady", true, 120.0, {}, 3);
        recordTelemetry(s, "node-fast", false, 5000.0, "timeout");
        recordTelemetry(s, "node-fast", false, 5000.0, "timeout");
        recordTelemetry(s, "node-fast", false, 5000.0, "timeout");
        need(telemetry(s, "node-fast")["state"].toString() == "open", "连续三次失败未触发熔断");
        const auto chainOpen = routeChain(s, "chat");
        need(chainOpen.size() == 2 && chainOpen.first().id == "node-steady", "熔断线路未被降级到健康线路之后");
        const double afterCooldown = telemetry(s, "node-fast")["last_checked_at"].toDouble() + circuitCooldownSeconds + 5.0;
        recordTelemetry(s, "node-fast", true, 80.0);
        const auto chainRecovered = routeChain(s, "chat", {}, {}, {}, afterCooldown);
        need(chainRecovered.first().id == "node-fast", "恢复健康后的高优线路未重新优先");
    });
    test("团队线路模板导出严格脱敏且导入不污染私钥", [&] {
        need(setKey(store, "zzdh-h3", "ultra-secret-token-999"), "设置测试密钥失败");
        const auto exported = exportShareableTemplates(store, "工作室标准线路");
        need(!jsonText(exported).contains("ultra-secret-token-999"), "导出模板包泄露了私钥");
        need(exported["secrets_included"].toBool() == false, "未标记无私钥");
        QTemporaryDir teammateDir;
        Store teammate(teammateDir.path());
        const int imported = importTemplates(teammate, exported);
        need(imported == 1 && load(teammate).size() == 1, "导入团队线路模板失败");
        need(key(teammate, "zzdh-h3").isEmpty(), "导入后不应包含他人密钥");
    });
    test("删除线路同时移除密钥", [&] {
        need(remove(store, "zzdh-h3"), "线路删除失败");
        need(key(store, "zzdh-h3").isEmpty(), "密钥未随线路删除");
        need(load(store).isEmpty(), "线路未删除");
        need(save(store, seed), "默认线路恢复失败");
    });
    return checks;
}

} // namespace LocalProviders
