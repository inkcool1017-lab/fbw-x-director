#pragma once
#include "store.h"

class Window;
Array videoSubmissionTests(const QString &appRoot, const QString &skillRoot);
// Preserves the scope and receipt of legacy video batches.
class VideoSubmission {
  public:
    static Object estimate(Store &store, const QString &project, const Array &targetIds);
    static Object propose(Store &store, const QString &project, const Array &targetIds,
                          const QString &description, const QString &originAgentJob = {}, bool newBatch = false);
    static Array proposals(Store &store, const QString &project);
    static bool confirmationMessage(const QString &text);
    static Array pendingForRun(Store &store, const QString &project, const QString &originJob);
    static void requireTarget(Store &store, const QString &project, const QString &target);
    // Read only: a current, genuinely confirmed batch with an unused slot for this target.
    static Object approvedTargetScope(Store &store, const QString &project, const QString &target);
    // Called before any upload/quote and again immediately before every submit.
    static void authorizeRequest(Store &store, const Object &job);
    // Root Engine may use this receipt validator before CAS-resuming the original agent.
    static bool continuationValid(Store &store, const QString &originJob, const Object &receipt);
  private:
    friend class Window;
    friend Array videoSubmissionTests(const QString &, const QString &);
    friend Array protectedMediaTests(const QString &, const QString &);
    friend Array protectedGenerationTests(const QString &, const QString &);
    friend Array directionTrialTests(const QString &, const QString &);
    static void markPresented(Store &store, const QString &project, const Array &proposals);
    static Array pendingPresented(Store &store, const QString &project);
    static Object consume(Store &store, const QString &project, const QString &text, const QString &messageId);
};
