#include "license.h"
#include "license-public-key.h"
#include "access.h"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>

namespace {
void need(bool valid, const QString &message) {
    if (!valid) throw Failure(message);
}
struct Algorithm {
    BCRYPT_ALG_HANDLE handle = nullptr;
    Algorithm() { need(BCryptOpenAlgorithmProvider(&handle, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) >= 0, "授权校验初始化失败"); }
    ~Algorithm() { if (handle) BCryptCloseAlgorithmProvider(handle, 0); }
};
struct SigningKey {
    BCRYPT_KEY_HANDLE handle = nullptr;
    ~SigningKey() { if (handle) BCryptDestroyKey(handle); }
};
QByteArray decode(const QString &value) {
    need(QRegularExpression("^[A-Za-z0-9_-]+$").match(value).hasMatch(), "授权码格式无效");
    const auto decoded = QByteArray::fromBase64Encoding(value.toLatin1(), QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
    need(bool(decoded), "授权码格式无效");
    return decoded.decoded;
}
QString encode(const QByteArray &value) {
    return QString::fromLatin1(value.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}
void verifySignature(const QByteArray &payload, const QByteArray &signature) {
    need(signature.size() == 64, "发行签名格式无效");
    Algorithm algorithm;
    SigningKey key;
    auto publicKey = QByteArray::fromHex(LicensePublicKeyHex);
    need(BCryptImportKeyPair(algorithm.handle, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key.handle,
        reinterpret_cast<PUCHAR>(publicKey.data()), ULONG(publicKey.size()), 0) >= 0, "授权验签公钥不可用");
    auto hash = QCryptographicHash::hash(payload, QCryptographicHash::Sha256);
    need(BCryptVerifySignature(key.handle, nullptr, reinterpret_cast<PUCHAR>(hash.data()), ULONG(hash.size()),
        reinterpret_cast<PUCHAR>(const_cast<char *>(signature.constData())), ULONG(signature.size()), 0) >= 0,
        "发行签名无效，请核对授权文件");
}
}

void DirectorLicense::verifyProductionGrant(const QByteArray &envelope, const QByteArray &signature) {
    verifySignature(QByteArray("FBWX:production-grant:v1\0", 25) + envelope, signature);
}

Object DirectorLicense::verify(const QString &input, qint64 at) {
    const auto code = input.trimmed();
    need(code.size() >= 80 && code.size() <= 8192, "请输入有效的导演台授权码");
    const auto parts = code.split('.');
    need(parts.size() == 3 && parts[0] == "FBWX1", "授权码格式无效");
    const auto payload = decode(parts[1]), signature = decode(parts[2]);
    need(payload.size() <= 4096 && signature.size() == 64, "授权码格式无效");
    verifySignature(payload, signature);
    QJsonParseError error;
    const auto value = QJsonDocument::fromJson(payload, &error).object();
    need(error.error == QJsonParseError::NoError && value["schema"] == "fbwx-director-license/1" &&
        !value["id"].toString().isEmpty() && !value["display_name"].toString().trimmed().isEmpty() &&
        value["display_name"].toString().size() <= 80 && value["issued_at"].isDouble() && value["expires_at"].isDouble(),
        "授权码内容无效");
    const auto now = at > 0 ? at : QDateTime::currentSecsSinceEpoch();
    const auto issued = value["issued_at"].toInteger(), expires = value["expires_at"].toInteger();
    need(issued > 0 && issued <= now + 300 && expires >= 0 && (expires == 0 || expires > issued), "授权码时间信息无效");
    need(expires == 0 || now < expires, "授权码已到期，请更新授权码或使用账号登录");
    return {{"valid", true}, {"id", value["id"]}, {"display_name", Access::publicText(value["display_name"].toString())}, {"expires_at", expires}};
}

#if FBWX_DEVELOPER_BUILD
static QByteArray sign(const QString &issuerFile, const QByteArray &payload) {
    Algorithm algorithm;
    SigningKey key;
    auto privateKey = Access::unprotect(readBytes(issuerFile));
    need(privateKey.size() <= 512, "发行私钥格式无效");
    const auto imported = BCryptImportKeyPair(algorithm.handle, nullptr, BCRYPT_ECCPRIVATE_BLOB, &key.handle,
        reinterpret_cast<PUCHAR>(privateKey.data()), ULONG(privateKey.size()), 0);
    SecureZeroMemory(privateKey.data(), SIZE_T(privateKey.size()));
    need(imported >= 0, "发行私钥无法读取");
    auto hash = QCryptographicHash::hash(payload, QCryptographicHash::Sha256);
    QByteArray signature(64, Qt::Uninitialized);
    ULONG written = 0;
    need(BCryptSignHash(key.handle, nullptr, reinterpret_cast<PUCHAR>(hash.data()), ULONG(hash.size()),
        reinterpret_cast<PUCHAR>(signature.data()), ULONG(signature.size()), &written, 0) >= 0 && written == 64,
        "授权码签发失败");
    return signature;
}
QByteArray DirectorLicense::signProductionGrant(const QString &issuerFile, const QByteArray &envelope) {
    const auto signature = sign(issuerFile, QByteArray("FBWX:production-grant:v1\0", 25) + envelope);
    verifyProductionGrant(envelope, signature);
    return signature;
}
QString DirectorLicense::issue(const QString &issuerFile, const QString &name, int days) {
    need(!name.trimmed().isEmpty() && name.trimmed().size() <= 80 && days >= 0 && days <= 36500, "请填写授权对象与有效期");
    const auto now = QDateTime::currentSecsSinceEpoch();
    const auto payload = json(Object{{"schema", "fbwx-director-license/1"}, {"id", uid("license")},
        {"display_name", name.trimmed()}, {"issued_at", now}, {"expires_at", days ? now + qint64(days) * 86400 : 0}});
    const auto code = "FBWX1." + encode(payload) + "." + encode(sign(issuerFile, payload));
    verify(code);
    return code;
}
void DirectorLicense::runTests(Array &checks) {
    auto test = [&](const QString &name, bool passed) { checks.append(Object{{"name", name}, {"passed", passed}}); };
    auto rejected = [&](const QString &code) {
        try { verify(code); return false; } catch (const Failure &) { return true; }
    };
    test("空白及普通服务密钥不能作为发行授权码", rejected("") && rejected(QString("x").repeated(180)));
    test("伪造签名与不完整授权码被拒绝", rejected("FBWX1.e30." + encode(QByteArray(64, 'x'))) && rejected("FBWX1.e30."));
}
Object DirectorLicense::testIssuer(const QString &issuerFile) {
    Array checks;
    runTests(checks);
    auto test = [&](const QString &name, bool passed) { checks.append(Object{{"name", name}, {"passed", passed}}); };
    const auto code = issue(issuerFile, "授权链路隔离核验", 1);
    const auto identity = verify(code);
    test("发行码由内置公钥验签并读取授权对象", identity["valid"].toBool() && identity["display_name"] == "授权链路隔离核验");
    const auto pieces = code.split('.');
    auto payload = decode(pieces[1]);
    payload[0] = payload[0] == '{' ? '[' : '{';
    bool tamperRejected = false;
    try { verify(pieces[0] + "." + encode(payload) + "." + pieces[2]); } catch (const Failure &) { tamperRejected = true; }
    test("修改授权内容后签名校验失败", tamperRejected);
    bool expired = false;
    try { verify(code, identity["expires_at"].toInteger() + 1); } catch (const Failure &) { expired = true; }
    test("到期授权不能继续进入", expired);
    test("永久授权由签发时的有效期选择确定", verify(issue(issuerFile, "永久授权隔离核验"))["expires_at"].toInteger(-1) == 0);
    return {{"passed", std::all_of(checks.begin(), checks.end(), [](const QJsonValue &value) { return value.toObject()["passed"].toBool(); })}, {"checks", checks}};
}
#endif
