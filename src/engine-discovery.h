#pragma once

#include "local-provider.h"
#include "native-protected-http.h"
#include <functional>

namespace EngineDiscovery {

struct ProbeResponse {
    bool reachable = false;
    int statusCode = 0;
    double latencyMs = 0.0;
    QByteArray body;
    QString error;
};

using ProbeTransport = std::function<ProbeResponse(const QUrl &url, int timeoutMs, const QString &bearerToken)>;
using HardwareProbe = std::function<Object()>;

struct EndpointSpec {
    QString id;
    QString name;
    QString kind;       // ollama | lmstudio | strata | comfyui | tela | openai_server
    QString protocol;   // ollama | lmstudio | openai-chat | comfyui | tela
    QString output;     // chat | image | video
    QString deployment; // local | remote_server
    QString baseUrl;
    QString probePath;
    QString bearerToken;
};

QList<EndpointSpec> defaultLocalSpecs();
EndpointSpec remoteServerSpec(const QString &baseUrl, const QString &kind = {}, const QString &bearerToken = {});

// Zero-config UDP broadcast discovery for LAN FBW-X Studio GPU Workers (port 18901).
// Returns empty list automatically in offline self-test mode unless targetHost is loopback.
Array discoverLanWorkers(int timeoutMs = 450, quint16 port = 18901, const QString &targetHost = {});

// Scans local GPU/toolchain + local engines + LAN GPU workers + optional remote/cloud server URLs.
Object scan(const QStringList &extraRemoteUrls = {}, const ProbeTransport &transport = {},
            const HardwareProbe &hardwareProbe = {}, int timeoutMs = 1500);

// Imports all reachable engines from a scan report into LocalProviders with optimal defaults.
Object adoptDiscovered(Store &store, const Object &report, bool setDefaultDirector = true);

// Probes a single provider endpoint and records adaptive telemetry into Store.
Object probeProvider(Store &store, const LocalProviders::Provider &provider, const ProbeTransport &transport = {},
                     int timeoutMs = 4000);

Array runTests();

} // namespace EngineDiscovery
