#pragma once
#include "store.h"
namespace DirectorLicense {
Object verify(const QString &code, qint64 at = 0);
void verifyProductionGrant(const QByteArray &envelope, const QByteArray &signature);
#if FBWX_DEVELOPER_BUILD
QString issue(const QString &issuerFile, const QString &name, int days = 0);
QByteArray signProductionGrant(const QString &issuerFile, const QByteArray &envelope);
void runTests(Array &checks);
Object testIssuer(const QString &issuerFile);
#endif
}
