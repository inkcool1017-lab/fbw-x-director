#pragma once
#include "engine.h"
#include "native-protected-http.h"

namespace ProtectedDirector {
Object turn(Store &store, const Object &request, const Cancel &cancel, const ThinkingUpdate &update = {});
Object poll(Store &store, const Object &request, const QString &path, const Cancel &cancel, int timeoutMs = 180000,
            bool explicitLookup = false);
Object turnResponse(const Object &request, const Response &response);
void applyProof(Object &job, const Object &response, const Object &project,
                const QString &runId, const QString &role);
bool rulesReady(const Object &job, const Object &selection);
void mergeUsage(Object &job, const Array &receipts);
void mergeRecoveredReview(Store &store, const QString &project, const QString &parentJob, const Object &review);
Object pendingCommitFailure(const Array &actions);
Object registerAssetWorkScope(Store &store, Object &job, const Object &scope);
Object assetWorkScopeState(Store &store, const Object &job);
Object assetWorkScopeGuide();
Object scopedAssetGeneration(Store &store, const Object &job, const QString &target);
void requireAssetWorkCandidate(Store &store, const Object &job, const QString &asset,
                               const QString &media, bool adopting = false);
void trackAssetReview(Object &job, const Object &project, const Object &review);
void trackAssetReadback(Object &job, const Object &project);
void trackAssetChoice(Object &job, const QString &asset, const QString &version);
void requireUnchangedAssetChoice(const Object &job, const Object &asset, const QString &version);
Object pendingAssetSelection(Store &store, const Object &job);
bool continueAssetSelection(Store &store, Object &job, QString &summary, const Cancel &cancel = {});
Object assetCompletionResult(Store &store, const Object &job, Object result);
void trackDirectionStage(Object &job, const Object &draft);
Object pendingDirectionStage(Store &store, const Object &job);
bool continueDirectionStage(Store &store, Object &job);
Object review(Store &store, const QString &runId, const QString &role, const Object &input,
              const Cancel &cancel, const std::function<Object(const Object &)> &transport = {});
}

Array protectedDirectorTests(const QString &appRoot, const QString &skillRoot);
