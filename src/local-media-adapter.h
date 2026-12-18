#pragma once

#include "local-provider.h"
#include "native-protected-http.h"

namespace LocalMedia {
using Transport = std::function<ProtectedDirector::Response(
    const QByteArray &method, const QUrl &url, const QByteArray &body, const ProtectedDirector::Headers &headers)>;

struct Result {
    QString providerId;
    QString model;
    QString size;
    QString ratio;
    QString encoding; // url / base64
    QString value;
    QByteArray bytes;
    QString mime;
    Object receipt;
};

Result image(Store &store, const LocalProviders::Provider &provider, const QString &prompt,
             const QString &preset, const QString &outputFormat = QStringLiteral("jpeg"),
             const Transport &transport = {});
Object run(Store &store, Object &job, const Cancel &cancel, const Progress &progress, const Transport &transport = {});
Object testLocalLlm(const LocalProviders::Provider &provider, const Transport &transport = {});
Object testComfy(const LocalProviders::Provider &provider, const Transport &transport = {});
Array comfyModels(const LocalProviders::Provider &provider, const Transport &transport = {});
Object autoBindWorkflow(const Object &workflow);
Result video(Store &store, const LocalProviders::Provider &provider, const QString &prompt,
             const QString &preset, const Array &referenceMedia, const QString &resumeTaskId,
             const Transport &transport = {});
Result telaVideo(Store &store, const LocalProviders::Provider &provider, const QString &prompt,
                 const QString &preset, const Array &referenceMedia, const QString &resumeTaskId,
                 const Transport &transport = {});
Result audio(Store &store, const LocalProviders::Provider &provider, const QString &prompt,
             const QString &voice = {}, double durationSeconds = 0.0, const Transport &transport = {});
QString submitComfy(const LocalProviders::Provider &provider, const Object &workflow, const Transport &transport = {});
Object bindComfyWorkflow(const Object &workflow, const Object &bindings, const Object &values);
Result comfyuiImage(Store &store, const LocalProviders::Provider &provider, const QString &prompt,
                    const QString &preset, const Object &workflow, const Object &bindings,
                    const Transport &transport = {});
Array comfyOutputFiles(const Object &history);
Array runTests();

} // namespace LocalMedia
