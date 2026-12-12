#pragma once
#include "store.h"

namespace LocalProductionGrant {
Object active(Store &store);
void activate(Store &store, const QString &path);
Array tests();
#if FBWX_DEVELOPER_BUILD
void issue(const QString &issuer, const QString &sealedInput, const QString &destination);
#endif
}
