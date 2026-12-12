#pragma once
#include "store.h"

namespace EditPlan {
bool enabled(const Object &project);
Object assemble(Store &store, const QString &project);
void requireComplete(Store &store, const Object &project);
double duration(const Object &project);
}
Array editPlanTests(const QString &ffmpeg);
