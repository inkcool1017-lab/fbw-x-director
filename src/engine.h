#pragma once
#include "store.h"
#include <QtConcurrent>
#include <QtNetwork>
#include <atomic>
#include <functional>
#include <memory>

using Cancel = std::shared_ptr<std::atomic_bool>;
using Progress = std::function<void(const QString &)>;
class ServiceFailure : public Failure {
  public:
    ServiceFailure(const QString &message, int status, bool uncertain, Object diagnostic = {})
        : Failure(message), status(status), uncertain(uncertain), diagnostic(std::move(diagnostic)) {}
    int status;
    bool uncertain;
    Object diagnostic;
};
Object probeMedia(const QString &file, const QString &ffmpeg, const Cancel &cancel = {});
Object sampleMedia(const QString &file, const QString &ffmpeg, const QString &directory,
                   const Object &options = {}, const Cancel &cancel = {});
Object exportFilm(Store &store, const Object &project, const QString &ffmpeg, bool final,
                  const Cancel &cancel, const Progress &progress);
bool isVideoGeneration(const Object &job);
namespace ProtectedDirector { struct Response; }

class Engine : public QObject {
    Q_OBJECT
  public:
    Engine(QString dataRoot, QString appRoot, QString skillRoot, QObject *parent = nullptr);
    ~Engine() override;
    QString appRoot() const { return appRoot_; }
    QString ffmpeg() const;
    QString credentialPath(const QString &kind) const;
    static bool managedDirector(const Store &store, const Object &job = {});
    // KIE 图像线路已停用（密钥与模型权限无效），客户端不再选择或接受该线路。
    static bool retiredImageRoute(const Object &model);
    static void assembleRoughCut(Store &store, const QString &projectId);
    Object callTool(Store &store, const QString &project, const QString &name, const Object &args,
                    Object &job, const Cancel &cancel = {});
    Object startAgent(const QString &project, const QString &text, const QString &model,
                      const Array &attachments, const QString &orchestration = {},
                      bool allowFollowup = false, const Object &reference = {}, bool workspaceDocuments = false,
                      bool unifiedWorkspace = false);
    void resolveWorkspacePermission(const QString &project, const QString &jobId, const QString &approvalId, bool approved);
    Object enqueueGeneration(Store &store, const QString &project, const QString &target,
                             const QString &purpose, bool automatic = false, const QString &originAgentJob = {});
    Object prepareCanvas(Store &store,const QString &project,const QString &node) const;
    Object prepareCanvasForQueue(Store &store, const QString &project, const QString &node, bool manual);
    Object enqueueCanvas(Store &store, const QString &project, const QString &node, bool manual = true,
                         const QString &originAgentJob = {});
    Object enqueueCanvasBatch(Store &store, const QString &project, const QStringList &nodes, bool manual = true,
                              const QString &originAgentJob = {});
    Object retryGeneration(const QString &job);
    Array repairAssetFraming(Store &store, const QString &project, bool apply = false);
    Object enqueueStoryboardReview(Store &store, const QString &project, const QString &shot,
                                   const QString &media, const QString &basis = {}, const QString &criteria = {},
                                   const Object &directorJob = {});
    Object executeDirectorActions(const Object &request);
    Object directorTools() const { return toolDefinitions(); }
    Object inspectDirection(Store &store, const QString &project, const Array &shots,
                            const Cancel &cancel = {}, const QString &parentJob = {});
    Object inspectProductionInput(Store &store, const QString &project, const QString &target,
                                  const Cancel &cancel = {}, const QString &parentJob = {}, const Object &plan = {});
    Object resumeDirectionReview(Store &store, const QString &project, const Cancel &cancel = {});
    Object planDirection(Store &store, const QString &project, const Object &arguments,
                         const Cancel &cancel = {}, const QString &parentJob = {});
    Array canvasModels(Store &store) const;
    void cancel(const QString &job);
    void resume(const QString &job, bool verifyReceiptOnly = false, bool continueAfterVerification = false);
    // Native user-confirmation continuation; preserves the original run and grant, never creates a new one.
    bool continueAfterDirectionTrial(const QString &originJobId, const Object &receipt);
    bool continueAfterVideoProposal(const QString &originJobId, const Object &receipt);
    Object reconcileProductionConfirmations(const QString &project);
    void testConnection(const QString &kind);
    bool active() const { return !active_.isEmpty(); }
    void limitToProject(const QString &project) { schedulingProject_ = project; }
    void limitToJob(const QString &job) { schedulingJobs_ = {job}; }
  signals:
    void changed(const QString &project);
    void connectionResult(const QString &kind, bool success, const QString &message,
                          const QStringList &models);

  private:
    friend Array storyboardModeTests(const QString &, const QString &);
    friend Array imageInspectionTests(const QString &, const QString &);
    friend Array directionTrialTests(const QString &, const QString &);
    friend Array videoSubmissionTests(const QString &, const QString &);
    friend Array projectBudgetTests(const QString &, const QString &);
    friend int runSelfTests(const QString &, const QString &, const QString &);
    friend Array directionReviewTests(const QString &, const QString &);
    friend Array directionDesignTests(const QString &, const QString &);
    friend Array modelSelectionTests(const QString &, const QString &);
    friend Array protectedDirectorTests(const QString &, const QString &);
    friend Array protectedGenerationTests(const QString &, const QString &);
    friend Array assetInspectionTests(const QString &, const QString &);
    friend Array filmReviewTests(const QString &, const QString &);
    friend Array productionInputReviewTests(const QString &, const QString &);
    QString dataRoot_, appRoot_, skillRoot_, schedulingProject_;
    QSet<QString> schedulingJobs_;
    QTimer timer_;
    QMap<QString, Cancel> active_;
    std::atomic_bool closing_{false};
    QMap<QString, int> activeKinds_;
    QList<QFuture<void>> futures_;
    std::unique_ptr<Store> schedulingStore_;
    void schedule();
    bool reconcileDeliveryAfterMedia(Store &store, const Array &jobs);
    void execute(const QString &id, const Cancel &cancel);
    static bool hasWaitingFollowup(Store &store, const Object &job);
    static Object undoDirectorEdit(Store &store, const Object &job);
#if FBWX_DEVELOPER_BUILD
    static QString agentInstructions();
#endif
    Object runAgent(Store &store, Object &job, const Cancel &cancel, const Progress &progress);
    Object runProtectedAgent(Store &store, Object &job, const Cancel &cancel, const Progress &progress);
    Object runProtectedAgentOnce(Store &store, Object &job, const Cancel &cancel, const Progress &progress,
                                 QSet<QString> &acknowledgedTools, bool useHarness);
    void verifyDirectorReceipt(Store &store, Object &job, const Cancel &cancel);
    Object generate(Store &store, Object &job, const Cancel &cancel, const Progress &progress);
    Object prepareGeneration(Store &store, const QString &project, const QString &target, const QString &purpose);
    Object attachGenerationResults(Store &store, Object &job, const Object &plan, const Array &files,
                                   bool selectSingleStoryboard = true);
    Array ingestProtectedCandidates(Store &store, Object &job, const Object &plan, const Array &items, const Cancel &cancel);
    Object enqueueProtectedGeneration(Store &store, const QString &project, const QString &target,
                                      const QString &purpose, bool automatic = false, const QString &originAgentJob = {});
    static bool failedGenerationCandidate(Store &store, const QString &project, const Object &job,
                                           const QString &target, const QString &purpose);
    Object generateProtected(Store &store, Object &job, const Cancel &cancel, const Progress &progress);

    Object toolDefinitions(bool workspaceDocuments = false) const;
    QByteArray wanCredential(const Store &store) const;
    static QString agentResponseError(const QMap<int, Object> &calls, const QString &finishReason, bool complete);
    static QUrl wanDownloadUrl(const Object &result);
    Object inspectAsset(Store &store, const QString &project, const Object &args, Object &job, const Cancel &cancel);
    Object inspectImage(Store &store, const QString &project, const Object &args, Object &job,
                        const Cancel &cancel);
    Object reviewStoryboard(Store &store, Object &job, const Cancel &cancel);
    Array canvasShotIds(Store &store, const QString &project, const QString &node) const;
    std::function<QByteArray(const Object &)> visionTransport_;
    std::function<QByteArray(const Object &)> agentTransport_;
    std::function<QByteArray(const Object &)> directionTransport_;
    std::function<Object(const Object &)> protectedTransport_;
    std::function<ProtectedDirector::Response(const QByteArray &, const QString &, const QByteArray &,
        const QMap<QByteArray, QByteArray> &)> protectedMediaTransport_;
    Object requireDirectionReview(Store &store, const QString &project, const Array &shots,
                                  const Cancel &cancel = {}, const QString &target = {}, const QString &jobId = {});
    Object requireProductionInputReview(Store &store, const QString &project, const Object &plan,
                                       Object &job, const Cancel &cancel = {});
    Object requireCachedProductionInputReview(Store &store, const Object &plan);
    Object reviewDirectionLocked(Store &store, const QString &project, const Array &shots,
                                 const Cancel &cancel, const QString &parentJob, bool explicitRequest = false, bool resumeOnly = false);
    Object sampleMedium(Store &store, const QString &project, const QString &media,
                        const Object &options, const Cancel &cancel);
    Object reviewFilm(Store &store, Object &job, const Cancel &cancel, const Progress &progress);
};

QByteArray httpRequest(const QUrl &url, const QByteArray &body, const QByteArray &credential,
                       const Cancel &cancel, const std::function<void(const QByteArray &)> &chunks = {},
                       const QByteArray &contentType = "application/json", int timeoutMs = 180000,
                       const QByteArray &idempotency = {});
