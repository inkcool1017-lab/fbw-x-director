#pragma once
#include "store.h"

namespace DirectionReview {
QString protocol();
Object input(const Object &project, const Array &shotIds);
Object requirements(const Object &input);
Object reviewContext(Store &store, const QString &project, const Array &shots, const QString &parentJob = {});
Object state(const Object &project, const Array &shotIds);
Object snapshot(const Object &project, const Array &shotIds);
Array states(const Object &project);
Object verdict(const Object &input, const Object &response);
Object verifiedClaims(const Object &design, const Object &claims, const Object &verification);
Object recoverStored(Store &store, const QString &project, const QString &receiptFile, bool apply = false);
}
Array directionRecoveryTests();
Array directionReviewTests(const QString &appRoot, const QString &skillRoot);
