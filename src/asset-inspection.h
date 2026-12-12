#pragma once
#include "store.h"
namespace AssetReview {
Object parseObservation(const Object &observation);
Array recoverStored(Store &store, const QString &project, bool apply = false);
QString basis(const Object &project, const Object &asset);
Object state(const Object &project, const Object &asset, const Object &medium);
void requirePassed(const Store &store, const Object &project, const Object &asset, const Object &medium);
void requireForProduction(const Store &store, const Object &project, const Object &asset, const Object &medium,
                          bool automatic = false);
}
Array assetInspectionTests(const QString &appRoot, const QString &skillRoot);
