#pragma once
#include "engine.h"
namespace UnifiedAgent {
using Wire = std::function<QByteArray(const Object &, const QString &)>;
using StartupProbe = std::function<void(const QString &, int)>;
bool hasPendingModel(const Object &job);
bool needsAccountCheck(const Object &job);
bool hasPendingStart(const Object &job);
Object run(Store &store, Object &job, const QString &appRoot, const Cancel &cancel, const Progress &progress,
           const Wire &wire = {}, const StartupProbe &startupProbe = {});
int testProject(const QString &appRoot, const QString &report);
}
