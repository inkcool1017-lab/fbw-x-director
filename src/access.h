#pragma once
#include "store.h"
namespace Access {
bool developmentBuild();
bool developerTools();
void setServerCapabilities(const Object &verifiedResponse);
QByteArray protect(const QByteArray &plain);
QByteArray unprotect(const QByteArray &sealed);
QString publicText(QString text);
QJsonValue publicValue(const QJsonValue &value);
Object publicJob(const Object &job);
void checkTestNetwork(const QUrl &url);
bool offlineTest();
void recordTestNetworkFactory(const QUrl &url);
Object testNetworkAudit();
} // namespace Access
