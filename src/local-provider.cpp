#include "local-provider.h"

#include "access.h"
#include <QJsonArray>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUrl>
#include <QtNetwork/QNetworkRequest>

namespace LocalProviders {
namespace {
constexpr auto providersSetting = "local-providers";
constexpr auto keysSetting = "local-provider-keys";
const QStringList protocols{
    "openai-chat", "anthropic-messages", "openai-images", "json-media", "kie-images", "local-http", "comfyui", "ollama", "lmstudio", "wan3", "seedance"};
const QStringList outputs{"image", "video", "chat"};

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
} // namespace

Object Provider::toJson(bool includeKey, const QString &key) const {
    Object result{{"id", id}, {"name", name}, {"protocol", protocol}, {"base_url", baseUrl},
                  {"model", model}, {"output", output}, {"auth", auth}, {"modes", QJsonArray::fromStringList(modes)},
                  {"ratios", QJsonArray::fromStringList(ratios)}, {"sizes", QJsonArray::fromStringList(sizes)},
                  {"prompt_max", promptMax}, {"max_references", maxReferences},
                  {"pricing", Object{{"currency", currency}, {"per_request_micros", double(priceMicros)}}},
                  {"tools", tools}};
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
        !url.host().isEmpty() && url.userInfo().isEmpty() && url.query().isEmpty() && url.fragment().isEmpty();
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
    h3.modes = {"text", "image"};
    h3.ratios = {"1:1", "16:9", "9:16", "4:3", "3:4", "3:2"};
    h3.sizes = {"1k", "2k", "4k"};
    h3.promptMax = 900;
    h3.maxReferences = 3;
    h3.priceMicros = 50000;
    return {h3.toJson()};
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
        item["configured"] = hasKey || value.protocol == "comfyui";
        item["api_key"] = QString();
        models.append(item);
    }
    return Object{{"schema", "fbwx-local-providers/1"}, {"models", models}};
}

Object llmProfile(Store &store) {
    const auto preferred = store.setting("director-default-provider")["id"].toString();
    Object fallback;
    for (const auto &entry : load(store)) {
        bool ok = false;
        const auto item = Provider::fromJson(entry.toObject(), &ok);
        if (!ok || item.output != "chat") continue;
        const auto apiKey = key(store, item.id);
        if (apiKey.isEmpty()) continue;
        const auto api = item.protocol == "anthropic-messages" ? "anthropic-messages" :
            (item.protocol == "openai-chat" || item.protocol == "ollama" || item.protocol == "lmstudio" ? "openai-completions" : QString());
        if (api.isEmpty()) continue;
        const Object profile{{"api", api}, {"base_url", item.baseUrl}, {"model", item.model},
                      {"api_key", apiKey}, {"name", item.name}, {"provider_id", item.id},
                      {"tools", item.tools}};
        if (item.id == preferred) return profile;
        if (fallback.isEmpty()) fallback = profile;
    }
    return fallback;
}
Array localCatalog(Store &store) {
    Array result;
    for (const auto &entry : load(store)) {
        const auto item = LocalProviders::Provider::fromJson(entry.toObject());
        if (item.id.isEmpty()) continue;
        if (item.protocol != "comfyui" && LocalProviders::key(store, item.id).isEmpty()) continue;
        Array presets;
        for (const auto &ratio : item.ratios)
            for (const auto &size : item.sizes)
                presets.append(Object{{"id", size + "-" + QString(ratio).replace(':', '_')},
                    {"size", size}, {"aspect_ratio", ratio}, {"label", size + " · " + ratio}});
        if (presets.isEmpty())
            presets.append(Object{{"id", "default"}, {"size", ""}, {"aspect_ratio", ""}, {"label", item.name}});
        result.append(Object{{"id", "local:" + item.id}, {"name", item.name}, {"output", item.output},
            {"family", "local"}, {"model_family", "local"}, {"default_for", Array{"asset", "storyboard"}},
            {"presets", presets}, {"formats", Array{"provider"}}, {"seconds", Array{}},
            {"max_references", item.maxReferences},
            {"capabilities", Object{{"modes", QJsonArray::fromStringList(item.modes)}}},
            {"price", Object{{"currency", item.currency}, {"credits", 0}}}, {"configured", true}});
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
    auto need = [](bool condition, const QString &message) { if (!condition) throw Failure(message); };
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
        chatA["id"] = "llm-a"; chatA["name"] = "LLM A"; chatA["protocol"] = "openai-chat";
        chatA["base_url"] = "https://llm-a.invalid/v1"; chatA["model"] = "model-a";
        chatA["output"] = "chat"; chatA["modes"] = QJsonArray::fromStringList(QStringList{"text"});
        auto chatB = chatA;
        chatB["id"] = "llm-b"; chatB["name"] = "LLM B"; chatB["model"] = "model-b";
        items.append(chatA); items.append(chatB);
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
    test("删除线路同时移除密钥", [&] {
        need(remove(store, "zzdh-h3"), "线路删除失败");
        need(key(store, "zzdh-h3").isEmpty(), "密钥未随线路删除");
        need(load(store).isEmpty(), "线路未删除");
        need(save(store, seed), "默认线路恢复失败");
    });
    return checks;
}

} // namespace LocalProviders










