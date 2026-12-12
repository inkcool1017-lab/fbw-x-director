#pragma once

#include "engine.h"

namespace LocalDirectorTurn {
using Wire = std::function<QByteArray(const QUrl &, const QByteArray &)>;
using Summary = std::function<void(const QString &)>;
bool selected(Store &store);
Object configuration(Store &store);
void configure(Store &store, const QString &bundlePath, const QString &baseUrl, const QString &credential);
Rules openRules(Store &store);
Object sharedRules(Store &store, const QString &stage, const QString &family);
bool availableTool(const QString &name);
Object run(Store &store, const Object &request, const Cancel &cancel, const Wire &wire = {}, const Summary &summary = {});
Object receipt(Store &store, const Object &request);
bool canResumeUndispatched(Store &store, const Object &request);
}
