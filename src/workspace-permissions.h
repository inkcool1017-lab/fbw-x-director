#pragma once
#include "store.h"

namespace WorkspacePermissions {
inline constexpr auto saveTool = "save_workspace_document";
inline constexpr auto exportTool = "copy_workspace_document";
inline constexpr auto capability = "workspace_document_tools";
inline constexpr auto capabilityVersion = "v1";

inline bool enabledForJob(const Object &job) {
    const auto route = job.value("director_orchestration");
    return route == "harness-local-v1" ||
        ((route == "harness-v1" || route == "harness-shared-v1") &&
         job.value(capability) == capabilityVersion);
}

QString mode(const Object &settings);
QString label(const QString &mode);
Object settings(Store &store, const QString &project);
void configure(Store &store, const QString &project, const QString &mode, const QString &directory);
Object prepare(Store &store, const QString &project, const Object &arguments);
Object copy(Store &store, const QString &project, const Object &arguments, const Object &prepared);
}
