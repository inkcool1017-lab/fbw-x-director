#pragma once
#include "store.h"

namespace DirectionDesign {
Object projectInput(Store &store, const QString &project);
Object proposal(const Object &input, const Object &response);
Object stagePatch(Store &store, const QString &project, const QString &plan, const Object &draft,
                  const Object &request = {});
QStringList productionIssues(const Object &project, bool complete = true);
double plannedDuration(const Object &project);
Array orderedShots(const Object &project, bool complete = true);
Object shotRanges(const Object &project);
Object moveShotPatch(const Object &project, const QString &shotId, int step);
} // namespace DirectionDesign
Array directionDesignTests(const QString &appRoot, const QString &skillRoot);
