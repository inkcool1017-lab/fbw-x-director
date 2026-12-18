#pragma once

#include "store.h"

namespace LocalProviders {

struct Provider {
    QString id;
    QString name;
    QString protocol;
    QString baseUrl;
    QString model;
    QString output{QStringLiteral("image")};
    QString auth{QStringLiteral("bearer")};
    QString deployment{QStringLiteral("online")}; // online | local | remote_server
    int priority = 50;
    QString fallbackId;
    int maxConcurrency = 4;
    int vramMb = 0;
    QStringList tags;
    bool enabled = true;
    QStringList modes;
    QStringList ratios;
    QStringList sizes;
    int promptMax = 900;
    int maxReferences = 0;
    qint64 priceMicros = 0;
    QString currency{QStringLiteral("CNY")};
    bool tools = false;
    Object workflow;
    Object bindings;

    Object toJson(bool includeKey = false, const QString &key = {}) const;
    static Provider fromJson(const Object &value, bool *ok = nullptr);
};

bool requiresKey(const Provider &provider);
QString inferDeployment(const QString &protocol, const QString &baseUrl);
Array defaults();
Array presets();
void ensureDefaults(Store &store);
Array load(Store &store);
bool save(Store &store, const Array &providers, QString *error = nullptr);
QString key(Store &store, const QString &providerId);
bool setKey(Store &store, const QString &providerId, const QString &key, QString *error = nullptr);
bool remove(Store &store, const QString &providerId, QString *error = nullptr);
QString clampPrompt(const Provider &provider, const QString &prompt);
Object catalog(Store &store);
Array localCatalog(Store &store);
Object llmProfile(Store &store);
Provider provider(Store &store, const QString &providerId, bool *ok = nullptr);

// Adaptive telemetry & hybrid compute routing (online / local / remote_server)
Object telemetry(Store &store, const QString &providerId);
void recordTelemetry(Store &store, const QString &providerId, bool success, double latencyMs,
                     const QString &error = {}, int modelsCount = -1);
void clearTelemetry(Store &store, const QString &providerId = {});
QList<Provider> routeChain(Store &store, const QString &output, const QString &preferredId = {},
                           const QStringList &requiredTags = {}, const QString &preferredDeployment = {},
                           double nowEpoch = -1.0);

// Zero-secret template export/import for studios & teams
Object exportShareableTemplates(Store &store, const QString &bundleName = {});
int importTemplates(Store &store, const Object &bundle, bool overwriteExisting = false, QString *error = nullptr);

Array runTests();

} // namespace LocalProviders
