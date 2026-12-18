#pragma once

#include "store.h"

namespace McpBridge {

// Persisted MCP server registry (supports both `stdio` local processes and `http` JSON-RPC 2.0 endpoints).
Array listServers(const Store &store);
Object saveServer(Store &store, Object server);
bool removeServer(Store &store, const QString &serverId);

// Discovers tools from a configured MCP server via JSON-RPC 2.0 (`initialize` -> `tools/list`).
Object discoverTools(Store &store, const QString &serverId, int timeoutMs = 8000);

// Invokes a tool on a configured MCP server via JSON-RPC 2.0 (`tools/call`), governed by PackRegistry capabilities.
Object callTool(Store &store, const QString &serverId, const QString &toolName, const Object &arguments = {},
                const QString &packId = {}, int timeoutMs = 15000);

Array runTests();

} // namespace McpBridge
