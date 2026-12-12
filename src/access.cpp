#include "access.h"
#include <windows.h>
#include <atomic>
namespace {
bool fullDeveloper = false;
std::atomic_int blockedTestNetwork{0}, externalTestFactories{0}, loopbackTestFactories{0};
}
bool Access::offlineTest() {
    const auto args = QCoreApplication::arguments();
    for (const auto &flag : {"--self-test", "--smoke-test", "--startup-test", "--normal-startup-test", "--updater-test", "--canvas-test", "--queue-test", "--archive-test", "--license-self-test"})
        if (args.contains(flag)) return true;
    return false;
}
void Access::checkTestNetwork(const QUrl &url) {
    if (!offlineTest()) return;
    const auto host = url.host().toLower();
    if (host != "127.0.0.1" && host != "::1" && host != "localhost") {
        ++blockedTestNetwork;
        throw Failure("离线自测禁止访问真实网络，已在网络请求工厂前阻断");
    }
}
void Access::recordTestNetworkFactory(const QUrl &url) {
    if (!offlineTest()) return;
    const auto host = url.host().toLower();
    if (host == "127.0.0.1" || host == "::1" || host == "localhost") ++loopbackTestFactories;
    else ++externalTestFactories;
}
Object Access::testNetworkAudit() {
    return {{"external_factory_starts", externalTestFactories.load()}, {"blocked_external_attempts", blockedTestNetwork.load()},
        {"loopback_factory_starts", loopbackTestFactories.load()}, {"policy", "test entry points block external requests before network factory"}};
}
bool Access::developmentBuild() {
#if FBWX_DEVELOPER_BUILD
    return true;
#else
    return false;
#endif
}
bool Access::developerTools() { return developmentBuild() || fullDeveloper; }
void Access::setServerCapabilities(const Object &response) {
    fullDeveloper =
        response["authenticated"].toBool() && response["capabilities"].toArray().contains("developer.full");
}
QByteArray Access::protect(const QByteArray &plain) {
    DATA_BLOB input{DWORD(plain.size()), reinterpret_cast<BYTE *>(const_cast<char *>(plain.constData()))},
        out{};
    if (!CryptProtectData(&input, L"FBW-X private storage", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &out))
        throw Failure("私有数据加密失败");
    QByteArray result("FBWX-DPAPI-1\n");
    result.append(reinterpret_cast<char *>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return result;
}
QByteArray Access::unprotect(const QByteArray &sealed) {
    if (!sealed.startsWith("FBWX-DPAPI-1\n"))
        return sealed; // legacy data migration
    const auto data = sealed.mid(13);
    DATA_BLOB input{DWORD(data.size()), reinterpret_cast<BYTE *>(const_cast<char *>(data.constData()))},
        out{};
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        throw Failure("私有数据无法解密，请使用保存时的 Windows 账户");
    QByteArray result(reinterpret_cast<char *>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return result;
}
QString Access::publicText(QString text) {
    text.replace(QRegularExpression("(?i)\\$?\\x6f\\x6d\\x6e\\x69[a-z0-9_-]*"), "通用导演系统");
    text.replace(QRegularExpression("https?://[^\\s<>\"'\\)]+", QRegularExpression::CaseInsensitiveOption),
                 "[服务地址已隐藏]");
    text.replace(QRegularExpression("[A-Za-z]:[\\\\/][^\\r\\n<>\"']+"), "[本机路径已隐藏]");
    return text;
}
QJsonValue Access::publicValue(const QJsonValue &v) {
    if (v.isString())
        return publicText(v.toString());
    if (v.isArray()) {
        Array out;
        for (auto item : v.toArray())
            out.append(publicValue(item));
        return out;
    }
    if (v.isObject()) {
        Object out;
        const QStringList privateKeys{"rules",
                                      "root",
                                      "api_key",
                                      "key",
                                      "token",
                                      "authorization",
                                      "base_url",
                                      "endpoint",
                                      "source_url",
                                      "wan_skill_sha256",
                                      "wan_prompt_basis",
                                      "provider_config",
                                      "credential_path", "credential", "canvas_provider", "provider_result", "service_diagnostic",
                                      "protected_rule_proof", "video_prompt_rule_proof", "wan_prompt_rule_proof",
                                      "model_rules_source_hashes", "source_hashes", "internal_tool_receipts",
                                      "rules_manifest", "protected_rules_package_hash", "model_rules_basis_hash", "model_rules_coverage"};
        const auto object = v.toObject();
        for (auto i = object.begin(); i != object.end(); ++i)
            if (!privateKeys.contains(i.key().toLower()))
                out.insert(i.key(), publicValue(i.value()));
        return out;
    }
    return v;
}
Object Access::publicJob(const Object &job) {
    Object result;
    for (const auto key : {"id", "kind", "status", "created", "updated", "events", "error"})
        if (job.contains(key))
            result[key] = publicValue(job[key]);
    auto source = job["result"].toObject();
    for (const auto key : {"summary", "media", "review", "attachment"})
        if (source.contains(key))
            result[key] = publicValue(source[key]);
    if (job.value("kind") == "generation" &&
        (job.value("payload").toObject().value("protected_media").isObject() || !job.value("protected_media_receipt").toObject().isEmpty())) {
        const auto receipt = job.value("protected_media_receipt").toObject();
        const auto provider = receipt.value("job").toObject();
        const auto state = provider.value("state").toString(provider.value("status").toString());
        QJsonValue providerComplete;
        if (state == "completed") providerComplete = true;
        else if (QStringList{"queued", "running", "preparing", "failed", "cancelled"}.contains(state)) providerComplete = false;
        auto downloads = job.value("protected_media_downloads").toObject();
        const auto legacy = job.value("protected_media_download").toObject();
        if (downloads.isEmpty() && !legacy.isEmpty()) downloads[legacy.value("media_id").toString("primary")] = legacy;
        const auto manifest = job.value("protected_media_results").toArray();
        QStringList expected;
        for (const auto &value : manifest) expected.append(value.toObject().value("media_id").toString());
        if (expected.isEmpty()) expected = downloads.keys();
        const auto shaValid = [](const QJsonValue &value) { return QRegularExpression("^[a-fA-F0-9]{64}$").match(value.toString()).hasMatch(); };
        bool allDownloaded = !expected.isEmpty(); bool allArchived = !expected.isEmpty();
        const auto retrieved = job.value("retrieved_media").toObject();
        for (const auto &id : expected) {
            const auto download = downloads.value(id).toObject();
            const bool complete = !id.isEmpty() && download.value("complete").toBool() && download.value("size").toInteger() > 0 && shaValid(download.value("sha256")) &&
                (!download.contains("bytes") || download.value("bytes").toInteger() == download.value("size").toInteger());
            allDownloaded &= complete;
            const auto archive = retrieved.value(id).toObject();
            allArchived &= !archive.value("media_id").toString().isEmpty() && shaValid(archive.value("source_sha256")) &&
                (!complete || archive.value("source_sha256") == download.value("sha256"));
        }
        const auto archivedMedia = source.value("media").toArray();
        bool resultArchived = !archivedMedia.isEmpty() && archivedMedia.size() >= qMax(qsizetype(1), expected.size());
        for (const auto &value : archivedMedia) resultArchived &= !value.toObject().value("id").toString().isEmpty();
        const bool archiveComplete = allArchived || resultArchived;
        const auto prepared = job.value("payload").toObject().value("protected_media").toObject();
        const auto originalKey = prepared.value("request_id").toString(job.value("protected_media_request").toObject().value("request_id").toString());
        const bool recoverable = !originalKey.isEmpty() && (job.value("submitted").toBool() || !provider.isEmpty() || allDownloaded);
        QString note;
        if (archiveComplete) note = "媒体已归档，实际声画与采用继续分别核验";
        else if (allDownloaded) note = "原片已生成并下载，归档待处理。可沿原任务恢复，保留原请求与费用回执";
        else if (providerComplete == true) note = "供应商已完成，结果待本机取回或核对";
        else if (recoverable) note = "原请求保留，可沿原任务核对供应商与交付状态";
        else note = "当前任务尚待实际受理与交付回执";
        Object delivery{{"provider_completed", providerComplete}, {"download_complete", expected.isEmpty() ? QJsonValue() : QJsonValue(allDownloaded)},
            {"archive_complete", archiveComplete}, {"original_request_recoverable", recoverable}, {"note", note}};
        result["delivery"] = delivery;
    }
    return result;
}
