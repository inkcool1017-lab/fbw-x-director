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

Array defaults();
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
Array runTests();

} // namespace LocalProviders





