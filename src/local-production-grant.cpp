#include "local-production-grant.h"
#include "access.h"
#include "engine.h"
#include "license.h"
#include "local-director-media.h"
#include "local-director-turn.h"
#include "production-task.h"
#include <QtCore/QMessageAuthenticationCode>
#include <windows.h>
#include <bcrypt.h>

namespace LocalProductionGrant {
namespace {
constexpr auto settingKey = "local-production-grant";
const QByteArray marker("FBWX-LOCAL-PRODUCTION-1\n");
constexpr int saltSize = 32, nonceSize = 12, tagSize = 16, signatureSize = 64;
constexpr qsizetype maxBytes = 9 * 1024 * 1024;

void need(bool ok, const QString &message) { if (!ok) throw Failure(message); }
PUCHAR bytes(QByteArray &value) { return reinterpret_cast<PUCHAR>(value.data()); }
QString sha256(const QByteArray &value) {
    return QString::fromLatin1(QCryptographicHash::hash(value, QCryptographicHash::Sha256).toHex());
}
struct AesKey {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_KEY_HANDLE handle = nullptr;
    ~AesKey() {
        if (handle) BCryptDestroyKey(handle);
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    }
};

QByteArray random(int size) {
    QByteArray result(size, Qt::Uninitialized);
    need(BCryptGenRandom(nullptr, bytes(result), ULONG(result.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0,
         "无法准备本机制作授权文件");
    return result;
}

QByteArray transform(QByteArray input, const QByteArray &license, const QByteArray &salt, QByteArray nonce,
                     QByteArray &tag, bool encrypt) {
    auto pseudorandomKey = QMessageAuthenticationCode::hash(license, salt, QCryptographicHash::Sha256);
    auto key = QMessageAuthenticationCode::hash(QByteArray("FBWX production grant key v1") + char(1),
        pseudorandomKey, QCryptographicHash::Sha256);
    SecureZeroMemory(pseudorandomKey.data(), size_t(pseudorandomKey.size()));
    AesKey aes;
    const wchar_t mode[] = BCRYPT_CHAIN_MODE_GCM;
    const bool ready = BCryptOpenAlgorithmProvider(&aes.algorithm, BCRYPT_AES_ALGORITHM, nullptr, 0) >= 0 &&
        BCryptSetProperty(aes.algorithm, BCRYPT_CHAINING_MODE,
            reinterpret_cast<PUCHAR>(const_cast<wchar_t *>(mode)), sizeof(mode), 0) >= 0 &&
        BCryptGenerateSymmetricKey(aes.algorithm, &aes.handle, nullptr, 0, bytes(key), ULONG(key.size()), 0) >= 0;
    SecureZeroMemory(key.data(), size_t(key.size()));
    need(ready, "本机制作授权加密初始化失败");
    auto header = marker;
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO auth;
    BCRYPT_INIT_AUTH_MODE_INFO(auth);
    auth.pbNonce = bytes(nonce); auth.cbNonce = ULONG(nonce.size());
    auth.pbTag = bytes(tag); auth.cbTag = ULONG(tag.size());
    auth.pbAuthData = bytes(header); auth.cbAuthData = ULONG(header.size());
    QByteArray output(input.size(), Qt::Uninitialized);
    ULONG written = 0;
    const auto crypt = encrypt ? BCryptEncrypt : BCryptDecrypt;
    const auto status = crypt(aes.handle, bytes(input), ULONG(input.size()), &auth, nullptr, 0,
        bytes(output), ULONG(output.size()), &written, 0);
    if (encrypt) SecureZeroMemory(input.data(), size_t(input.size()));
    if (status < 0 || written != output.size()) {
        SecureZeroMemory(output.data(), size_t(output.size()));
        throw Failure("本机制作授权无法打开，请使用配套授权码");
    }
    return output;
}

QByteArray readBounded(const QString &path, qsizetype limit = maxBytes) {
    const QFileInfo file(path);
    need(file.isFile() && !file.isSymLink() && file.size() > 0 && file.size() <= limit, "本机制作授权文件不可用");
    QFile input(file.absoluteFilePath());
    need(input.open(QIODevice::ReadOnly), "无法读取本机制作授权文件");
    const auto data = input.read(limit + 1);
    need(data.size() > 0 && data.size() <= limit && input.atEnd(), "本机制作授权文件大小已变化");
    return data;
}

QString ownerFor(const Object &session, const Object &license) {
    const auto owner = session["account_id"].toString();
    const auto binding = license["binding"].toObject();
    const auto scope = binding["owner_scope"].toString();
    if (owner.isEmpty() || session["identity_epoch"].toString().isEmpty() ||
        binding["account_id"].toString().isEmpty() || binding["license_id"].toString().isEmpty() ||
        owner != (scope.isEmpty() ? binding["account_id"].toString() : scope)) return {};
    return owner;
}

Object profile(const Object &grant, const QString &owner) {
    const auto director = grant["director"].toObject();
    if (director["transport"] == "shared") {
        need(director["model"] == "claude-sonnet-5-5" && !director.contains("api_key") &&
             !director.contains("base_url"), "共享导演授权只能包含模型与账号");
        return {{"account_id", owner}, {"enabled", true}, {"model", director["model"]}, {"transport", "shared"}};
    }
    need(!director.contains("transport") || director["transport"] == "direct", "授权文件中的导演线路类型无效");
    const auto url = QUrl(director["base_url"].toString(), QUrl::StrictMode);
    const auto key = director["api_key"].toString();
    need(director["model"] == "claude-sonnet-5-5" && url.isValid() && url.scheme() == "https" &&
         !url.host().isEmpty() && url.userInfo().isEmpty() && !url.hasQuery() && !url.hasFragment() &&
         key.size() >= 12 && key.size() <= 4096 && !key.contains(QRegularExpression("[\\x00-\\x20\\x7f]")),
         "授权文件中的导演线路配置无效");
    return {{"account_id", owner}, {"enabled", true}, {"model", director["model"]},
        {"base_url", director["base_url"]}, {"api_key", key}};
}

Object unpack(const QByteArray &packed, const QByteArray &code) {
    const auto prefix = marker.size();
    need(packed.size() > prefix + saltSize + nonceSize + tagSize + signatureSize && packed.startsWith(marker) &&
         packed.size() <= maxBytes, "本机制作授权文件格式无效");
    const auto envelope = packed.chopped(signatureSize);
    DirectorLicense::verifyProductionGrant(envelope, packed.last(signatureSize));
    auto tag = envelope.mid(prefix + saltSize + nonceSize, tagSize);
    auto raw = transform(envelope.mid(prefix + saltSize + nonceSize + tagSize), code, envelope.mid(prefix, saltSize),
                         envelope.mid(prefix + saltSize, nonceSize), tag, false);
    const auto doc = QJsonDocument::fromJson(raw);
    SecureZeroMemory(raw.data(), size_t(raw.size()));
    need(doc.isObject(), "本机制作授权资料格式无效");
    return doc.object();
}
}

Object active(Store &store) {
    const auto stored = store.setting(settingKey);
    if (stored.isEmpty()) return {};
    const auto license = store.setting("desktop-license");
    const auto binding = license["binding"].toObject();
    const auto owner = ownerFor(store.setting("canvas-session"), license);
    if (owner.isEmpty() || stored["account_id"] != owner || binding["license_id"] != stored["license_id"] ||
        license["identity"].toObject()["id"] != stored["license_id"] ||
        stored["expires_at"].toInteger() <= nowSeconds()) return {};
    if (!Access::developmentBuild() && !Access::offlineTest() &&
        (stored["director"].toObject()["transport"] != "shared" || !stored["media"].toArray().isEmpty())) return {};
    return stored;
}

void activate(Store &store, const QString &path) {
    const auto session = store.setting("canvas-session"), license = store.setting("desktop-license");
    const auto owner = ownerFor(session, license);
    need(!owner.isEmpty(), "请先登录并完成发行授权码绑定");
    const auto code = license["code"].toString().trimmed();
    const auto identity = DirectorLicense::verify(code);
    need(license["binding"].toObject()["license_id"] == identity["id"], "授权码与当前账号绑定不匹配");
    const auto packed = readBounded(path);
    const auto id = sha256(packed);
    const auto previous = store.setting(settingKey);
    const auto current = active(store);
    const bool sameGrant = current["grant_id"] == id;
    if (sameGrant) {
        try {
            const auto director = current["director"].toObject();
            const auto expected = director["grant_pack_sha256"].toString();
            const auto filename = "grant-" + expected + ".pack";
            if (director["grant_pack"] == filename && QRegularExpression("^[a-f0-9]{64}$").match(expected).hasMatch()) {
                const auto target = QDir(store.root()).filePath("local-config/" + filename);
                if (sha256(readBounded(target, 8 * 1024 * 1024)) == expected) return;
            }
        } catch (const Failure &) { /* Recover the immutable rules from the original signed file. */ }
    }
    const auto grant = unpack(packed, code.toUtf8());
    need(grant["director"].toObject()["transport"] == "shared" && grant["media"].toArray().isEmpty(),
         "此授权文件已过期，请使用当前账号的共享制作服务");
    const auto issued = grant["issued_at"].toInteger(), expiry = grant["expires_at"].toInteger();
    const auto licenseExpiry = identity["expires_at"].toInteger();
    const auto now = QDateTime::currentMSecsSinceEpoch();
    need(grant["account_id"] == owner && grant["license_id"] == identity["id"] && issued > 0 &&
        issued <= now + 300000 && expiry > qMax(issued / 1000, now / 1000) &&
        (!licenseExpiry || expiry <= licenseExpiry), "本机制作授权不属于当前账号或已到期");
    need(sameGrant || previous["account_id"] != owner || previous["license_id"] != identity["id"] ||
         previous["issued_at"].toInteger() < issued, "本机已有更新的制作授权，请使用最新签发文件");
    auto director = profile(grant, owner);
    need(!grant.contains("media") || grant["media"].isArray(), "授权文件中的媒体配置格式无效");
    const auto models = grant["media"].toArray();
    if (!models.isEmpty()) LocalDirectorMedia::validateProfiles(models);
    const auto rules = grant["rules"].toObject();
    need(rules["format"] == "fbwx-local-director/1" && rules["owner"] == owner, "导演资料与授权账号不匹配");
    // Publish an immutable file before the transaction switches the account to the new grant.
    const auto sealedRules = Access::protect(json(rules));
    need(sealedRules.size() <= 8 * 1024 * 1024, "本机导演资料超过大小限制");
    const auto ruleDigest = sha256(sealedRules);
    const auto filename = "grant-" + ruleDigest + ".pack";
    const auto target = QDir(store.root()).filePath("local-config/" + filename);
    writeBytes(target, sealedRules);
    const auto installed = Rules::openLocalBundle(target, owner, ruleDigest);
    installed.read("P0A");
    director["grant_pack"] = filename;
    director["grant_pack_sha256"] = ruleDigest;
    const Object setting{{"account_id", owner}, {"license_id", identity["id"]}, {"grant_id", id},
        {"issued_at", issued}, {"expires_at", expiry}, {"director", director}, {"media", models}};
    need(store.compareSetSetting(settingKey, previous, setting, [&] {
        return store.setting("canvas-session") == session && store.setting("desktop-license") == license;
    }), "账号或本机制作授权已更新，请重试");
}

#if FBWX_DEVELOPER_BUILD
void issue(const QString &issuer, const QString &sealedInput, const QString &destination) {
    const auto sealed = readBounded(sealedInput);
    need(sealed.startsWith("FBWX-DPAPI-1\n"), "签发输入必须由本机 Windows 账号加密");
    auto raw = Access::unprotect(sealed);
    auto input = QJsonDocument::fromJson(raw).object();
    SecureZeroMemory(raw.data(), size_t(raw.size()));
    const auto code = input.take("license_code").toString().trimmed();
    const auto identity = DirectorLicense::verify(code);
    const auto owner = input["account_id"].toString();
    const auto expiry = input["expires_at"].toInteger();
    const auto licenseExpiry = identity["expires_at"].toInteger();
    need(!owner.isEmpty() && expiry > nowSeconds() && (!licenseExpiry || expiry <= licenseExpiry), "签发账号或有效期不符");
    const auto rules = input["rules"].toObject();
    need(rules["format"] == "fbwx-local-director/1" && rules["owner"] == owner && !rules["version"].toString().isEmpty() &&
        !rules["documents"].toObject()["SKILL.md"].toString().isEmpty(), "签发的导演资料、版本或账号不符");
    need(input["director"].toObject()["transport"] == "shared" && input["media"].toArray().isEmpty(),
         "普通用户授权文件只可签发共享服务权限");
    input["director"] = profile(input, owner);
    need(!input.contains("media") || input["media"].isArray(), "签发的媒体配置格式无效");
    const auto media = input.value("media").toArray();
    if (!media.isEmpty()) LocalDirectorMedia::validateProfiles(media);
    input["license_id"] = identity["id"];
    input["issued_at"] = QDateTime::currentMSecsSinceEpoch();
    const auto salt = random(saltSize), nonce = random(nonceSize);
    QByteArray tag(tagSize, Qt::Uninitialized);
    const auto cipher = transform(json(input), code.toUtf8(), salt, nonce, tag, true);
    const auto envelope = marker + salt + nonce + tag + cipher;
    need(envelope.size() + signatureSize <= maxBytes, "授权资料超过签发大小限制");
    writeBytes(destination, envelope + DirectorLicense::signProductionGrant(issuer, envelope));
}
#endif

Array tests() {
    Array results;
    const auto test = [&](const QString &label, const std::function<void()> &run) {
        try { run(); results.append(Object{{"name", label}, {"passed", true}}); }
        catch (const std::exception &error) {
            results.append(Object{{"name", label}, {"passed", false}, {"error", QString::fromUtf8(error.what())}});
        }
    };
    const auto denied = [](const std::function<void()> &run) {
        try { run(); } catch (const Failure &) { return true; }
        return false;
    };
    test("本机制作授权密文能打开，替换授权码或改动密文均失败", [&] {
        const auto salt = random(saltSize), nonce = random(nonceSize);
        QByteArray tag(tagSize, Qt::Uninitialized);
        const QByteArray plain("fixture:rules-and-private-configuration");
        auto encrypted = transform(plain, "fixture-license-A", salt, nonce, tag, true);
        need(encrypted != plain && transform(encrypted, "fixture-license-A", salt, nonce, tag, false) == plain,
             "授权加密和解密不一致");
        need(denied([&] { transform(encrypted, "fixture-license-B", salt, nonce, tag, false); }), "错误授权码解开了资料");
        encrypted[0] ^= 1;
        need(denied([&] { transform(encrypted, "fixture-license-A", salt, nonce, tag, false); }), "改动密文未被识别");
        need(denied([&] { unpack(marker + salt + nonce + tag + encrypted + QByteArray(signatureSize, 'x'), "fixture-license-A"); }),
             "客户端接受了未经发行签名的授权资料");
    });
    test("本机制作授权在换账号、退出或到期后不再生效", [&] {
        QTemporaryDir root;
        Store store(root.path());
        const Object session{{"account_id", "qa-owner"}, {"identity_epoch", "qa-session"}};
        const Object binding{{"account_id", "qa-server-id"}, {"owner_scope", "qa-owner"}, {"license_id", "qa-license"}};
        const Object license{{"binding", binding}, {"identity", Object{{"id", "qa-license"}}}};
        Object grant{{"account_id", "qa-owner"}, {"license_id", "qa-license"}, {"expires_at", qint64(nowSeconds()) + 7200}};
        store.setSetting("canvas-session", session);
        store.setSetting("desktop-license", license);
        store.setSetting(settingKey, grant);
        need(active(store) == grant, "匹配账号无法读取已经导入的授权");
        store.setSetting("canvas-session", {{"account_id", "different-owner"}, {"identity_epoch", "qa-session-2"}});
        need(active(store).isEmpty(), "另一账号能使用已有制作授权");
        store.setSetting("canvas-session", {{"identity_epoch", "signed-out"}});
        need(active(store).isEmpty(), "退出账号后还能获取制作授权");
        store.setSetting("canvas-session", session);
        grant["expires_at"] = qint64(nowSeconds()) - 1;
        store.setSetting(settingKey, grant);
        need(active(store).isEmpty(), "已到期的本机制作授权仍生效");
    });
    test("共享 Claude 授权仅装载账号绑定的本机技能，授权内容不需要模型凭据", [&] {
        QTemporaryDir root;
        Store store(root.path());
        const QString owner = "qa-shared-director";
        const Object definition{{"transport", "shared"}, {"model", "claude-sonnet-5-5"}};
        const auto verified = profile({{"director", definition}}, owner);
        auto invalid = definition;
        invalid["api_key"] = "fixture-should-not-be-distributed";
        need(denied([&] { profile({{"director", invalid}}, owner); }), "共享授权装入了供应商凭据");
        const Object documents{{"SKILL.md", "局部测试资料"}, {"references/local-integration-policy.md", "本机运行"},
            {"references/story_bible.md", "故事发生在雨后"}, {"references/emotion_curve.md", "观察实际动作"}};
        const auto rules = Access::protect(json(Object{{"format", "fbwx-local-director/1"},
            {"owner", owner}, {"version", "qa-shared-rules"}, {"documents", documents}}));
        const auto checksum = sha256(rules);
        const auto filename = "grant-" + checksum + ".pack";
        writeBytes(root.filePath("local-config/" + filename), rules);
        auto director = verified;
        director["grant_pack"] = filename;
        director["grant_pack_sha256"] = checksum;
        store.setSetting("canvas-session", {{"account_id", owner}, {"identity_epoch", "qa-authenticated"}});
        store.setSetting("desktop-license", {{"binding", Object{{"account_id", "qa-account"},
            {"owner_scope", owner}, {"license_id", "qa-license"}}}, {"identity", Object{{"id", "qa-license"}}}});
        store.setSetting(settingKey, {{"account_id", owner}, {"license_id", "qa-license"},
            {"expires_at", qint64(nowSeconds()) + 120}, {"director", director}});
        const auto configuration = LocalDirectorTurn::configuration(store);
        const auto context = LocalDirectorTurn::sharedRules(store, "P0A", {});
        const auto transfer = context["documents"].toArray();
        need(configuration["orchestration"] == "harness-shared-v1" && context["version"] == "qa-shared-rules" &&
             transfer.size() == documents.size(), "本机资料未进入共享执行线路");
        for (const auto &value : transfer) {
            const auto document = value.toObject();
            const auto content = document["content"].toString();
            need(documents[document["name"].toString()] == content && document["sha256"] == sha256(content.toUtf8()),
                "发往共享服务的本机资料与原文不一致");
        }
        store.setSetting("native-llm", {{"provider", "managed"}});
        writeBytes(root.filePath("runtime/harness/node.exe"), "runtime fixture");
        writeBytes(root.filePath("runtime/harness/node_modules/@deepseek-ai/dsh/lib/bin.js"), "runtime fixture");
        const auto project = store.create("共享本机导演入口测试").value("id").toString();
        Engine engine(root.path(), root.path(), {});
        const auto job = engine.startAgent(project,
            "请做一次只读验收，先读取当前项目再报告结果，不修改项目或生成媒体。",
            "Sonnet 5.5", {}, "harness-shared-v1");
        need(job.value("director_orchestration") == "harness-shared-v1" &&
             job.value("protected_account_id") == owner, "正式启动入口未沿用本机授权和账号");
        need(job.value("production_task").toObject().isEmpty(), "只读请求被标记为待提交制作任务");
        need(ProductionTask::authorizes("先只读核对剧本，然后生成角色资产。"), "只读检查屏蔽了随后明确要求的制作");
        need(denied([&] { engine.startAgent(project, "请读取当前项目", "Sonnet 5.5", {}, "harness-local-v1", true); }),
             "共享授权错误进入了本机直连线路");
        store.setSetting("canvas-session", {{"account_id", "different-owner"}, {"identity_epoch", "qa-other-login"}});
        need(denied([&] { LocalDirectorTurn::sharedRules(store, "P0A", {}); }), "其他账号读取到了本机导演资料");
    });
    return results;
}
}
