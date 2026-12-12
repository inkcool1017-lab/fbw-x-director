#pragma once
#include "native-protected-http.h"

namespace AudioTranscription {
using Transport = std::function<ProtectedDirector::Response(const QByteArray &, const QString &,
    const QByteArray &, const Cancel &)>;
Object run(Store &store, Object &job, const QString &mediaId, const QString &ffmpeg,
    const Object &options = {}, const Cancel &cancel = {}, const Transport &transport = {});
}

Array audioTranscriptionTests(const QString &ffmpeg);
