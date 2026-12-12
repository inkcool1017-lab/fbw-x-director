#pragma once
#include "store.h"

namespace ModelSelection {
QString family(const QString &value);
QString familyForRoute(const QString &route, const Array &models);
QString resolveRoute(const Object &project, const Array &models);
Object state(const Object &project);
Object choose(Store &store, const QString &project, int revision, const QString &family,
              const QString &route, const Object &evidence);
void requireDesign(const Object &project, const Object &patch);
bool needsDesign(const Object &project, const Object &patch);
void requireRoute(const Object &project, const QString &route, const Array &models);
}

Array modelSelectionTests(const QString &appRoot, const QString &skillRoot);
