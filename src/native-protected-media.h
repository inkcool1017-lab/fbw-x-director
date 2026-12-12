#pragma once
#include "native-protected-http.h"

namespace ProtectedMedia {
using Transport = std::function<ProtectedDirector::Response(const QByteArray &, const QString &,
    const QByteArray &, const ProtectedDirector::Headers &)>;
Array cachedCatalog(Store &store);
Array catalog(Store &store, const Cancel &cancel = {}, const Transport &transport = {});
Object prepare(const QString &project, const Object &plan, const QString &modelId, int transportVersion = 2);
bool hasFinalFailure(const Object &job);
QString failureMessage(const Object &job);
Object archivedResult(Store &store, Object &job, const Cancel &cancel = {});
void recordLocalDelivery(Store &store, Object &job, const Object &result, const Cancel &cancel = {});
void acknowledge(Store &store, Object &job, const Cancel &cancel = {}, const Transport &transport = {});
Object run(Store &store, Object &job, const Cancel &cancel, const Progress &progress,
           const Transport &transport = {}, const std::function<void()> &beforeSubmit = {});
Object cancel(Store &store, Object &job, const Cancel &cancel = {}, const Transport &transport = {});
}
Array protectedGenerationTests(const QString &appRoot, const QString &skillRoot);
Array protectedMediaTests(const QString &appRoot, const QString &skillRoot);
