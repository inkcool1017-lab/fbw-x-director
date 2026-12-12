#pragma once
#include "store.h"
namespace ProtectedGeneration {
inline QString canonicalMediaSuffix(const QString &file) {
    const auto mime = QMimeDatabase().mimeTypeForFile(file, QMimeDatabase::MatchContent);
    auto suffix = mime.preferredSuffix();
    if (suffix == "jpe") suffix = "jpg";
    if (QStringList{"video/quicktime", "video/mp4", "video/x-m4v", "video/x-quicktime"}.contains(mime.name())) {
        QFile source(file);
        if (!source.open(QIODevice::ReadOnly)) throw Failure("无法读取实际媒体容器");
        const auto header = source.read(4096);
        bool mp4 = false;
        if (header.size() >= 16 && header.mid(4, 4) == "ftyp") {
            const quint32 size = qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(header.constData()));
            if (size >= 16 && size <= quint32(header.size()) && (size - 16) % 4 == 0) {
                const QList<QByteArray> mp4Brands{"isom", "iso2", "iso3", "iso4", "iso5", "iso6", "avc1", "mp41", "mp42", "M4V ", "MSNV", "dash"};
                const auto major = header.mid(8, 4);
                mp4 = mp4Brands.contains(major);
                if (major != "qt  ")
                    for (quint32 offset = 16; offset + 4 <= size; offset += 4) mp4 |= mp4Brands.contains(header.mid(offset, 4));
            }
        }
        if (mp4) return "mp4";
        if (suffix == "qt" && mime.name() == "video/quicktime") return "mov";
    }
    return suffix;
}
Object imageRoute(const Array &models, const Object &plan);
bool supportsVideoSpec(const Object &model, const Object &spec);
Object bindVideoRoute(Object &plan, const Object &project, const Array &models);
}
