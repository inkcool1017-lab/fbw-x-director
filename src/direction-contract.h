#pragma once
#include "store.h"

namespace DirectionContract {
class MissingAsset final : public Failure {
  public:
    MissingAsset(const QString &shot, const QString &field, const QString &missing, const QSet<QString> &available);
    Object repair;
};
Object mergeShot(const Object &previous, const Object &incoming);
Object normalizePatch(const Object &project, const Object &patch, bool strict = true);
Object projectView(const Object &project);
Object withoutSourceBindings(const Object &bible);
Array issues(const Object &design, const QString &purpose = {});
Array nextActions(const Object &design, const QString &purpose = {});
}
