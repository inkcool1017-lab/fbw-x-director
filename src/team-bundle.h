#pragma once

#include "store.h"

namespace TeamBundle {

// Zero-secret team bundle (.fbwx-team.json): providers (desensitized) + packs + workflows + QC policies.
Object exportBundle(Store &store, const QString &teamName, const QString &appRoot = {});
Object importBundle(Store &store, const Object &bundle, bool overwriteExisting = false);

// Deep recursive check guaranteeing zero leaked secrets/keys/cookies in any exported JSON payload.
bool containsSensitiveKeys(const QJsonValue &value);

// Lightweight studio review state machine: draft -> in_review -> changes_requested | approved.
Object setReviewStatus(Store &store, const QString &projectId, const QString &targetId, const QString &status,
                       const QString &reviewer, const QString &comment = {});
Object reviewRecords(const Store &store, const QString &projectId);
Object reviewSummary(const Store &store, const QString &projectId);

// Studio efficiency & quality dashboard metrics across workflows, hybrid compute topology, and reviews.
Object computeEfficiencyReport(Store &store, const QString &projectId = {});

Array runTests();

} // namespace TeamBundle
