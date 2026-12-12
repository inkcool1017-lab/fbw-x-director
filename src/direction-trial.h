#pragma once
#include "store.h"

namespace DirectionTrial {
enum class Actor { UserInterface, UserChat, DelegatedTestOperator, DelegatedAutonomy };
// Native design/body fingerprint; no submission, quote, or network operation.
QString boundedInputBasis(Store &store, const Object &project, const QString &target);
bool delegationMessage(const QString &text);
// Only the native Window message receiver may consume a confirmation.
bool confirmationMessage(const QString &text);
bool canAuthorize(const Object &project, const Object &review);
Array targets(Store &store, const Object &project, const Object &review);
Object eligibility(Store &store, const Object &project, const Array &shotIds,
                   const QString &target = {}, const QString &jobId = {});
void bindGeneration(Store &store, Object &job);
QString evidenceBasis(const Object &review);
}
Array directionTrialTests(const QString &appRoot, const QString &skillRoot);
