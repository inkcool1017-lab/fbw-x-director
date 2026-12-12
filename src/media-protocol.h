#pragma once
#include <QtCore/QCryptographicHash>
#include <QtCore/QString>

// Recognize earlier on-disk protocol identifiers without publishing private route names.
namespace MediaProtocol {
inline QByteArray fingerprint(const QString &text) {
    return QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex();
}
inline QString canonical(const QString &value) {
    const auto key = fingerprint(value);
    if (key == "fb2b08427b1f6f035440b89ef14240111045ad5341318c1dbc31d875500a4a34") return QStringLiteral("gateway-image");
    if (key == "a6b05aa6859d86b68fd1cf52eeb08350a7a0a7cc04c6764aa58bda3161992393") return QStringLiteral("gateway-video");
    if (key == "1c0d67c97042bbe12ccd3def34e860e6dbd6ecff6d6ef2bc2dd6d0cdd22be525") return QStringLiteral("legacy-video");
    if (key == "1ed527f9687b79748c5297c7c94cb7d98f97a3ea8f85f3001b795f102ba610f7") return QStringLiteral("legacy-image");
    return value;
}
inline bool retired(const QString &id) {
    return id.startsWith("retired-") || fingerprint(id.section('-', 0, 0)) == "66f4068e63b8c53e5a3ee2178092043355052454d09fa424f564fd6910084685";
}
}
