#pragma once

#include "store.h"

namespace PackRegistry {

// Validates fbwx-pack/1 manifest schema, capabilities, skills, and embedded workflows.
void validateManifest(const Object &manifest);

// Built-in official OS Packs: director (flagship), design, research-office.
Array builtinPacks();

// Loads all available Packs (built-in + appRoot/packs + store/packs + installed settings).
Array listPacks(const Store &store, const QString &appRoot = {});

// Installs a custom/team Pack from a manifest JSON object or directory containing pack.json.
Object installManifest(Store &store, const Object &manifest);
Object installFromDirectory(Store &store, const QString &directoryPath);

// Enables or disables a Pack in the current workspace.
bool setEnabled(Store &store, const QString &packId, bool enabled);
bool isEnabled(const Store &store, const QString &packId);

// Aggregates active skills and workflows across all enabled Packs.
Array activeSkills(const Store &store, const QString &appRoot = {});
Array activeWorkflows(const Store &store, const QString &appRoot = {});

// Exports a Pack manifest cleanly (zero secrets) for team/community distribution.
Object exportPack(const Store &store, const QString &packId, const QString &appRoot = {});

Array runTests();

} // namespace PackRegistry
