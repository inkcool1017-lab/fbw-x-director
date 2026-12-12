#pragma once
#include <QtCore>
#include <QtSql>
#include <stdexcept>
#include <functional>

using Object = QJsonObject;
using Array = QJsonArray;
namespace DirectionTrial { enum class Actor; }
enum class StoryboardModeActor { UserInterface, DelegatedTestOperator };
Array storyboardModeTests(const QString &appRoot, const QString &skillRoot);

class Failure : public std::runtime_error {
  public:
    explicit Failure(const QString &message) : std::runtime_error(message.toUtf8().constData()) {}
};
class FileWriteFailure final : public Failure {
  public:
    explicit FileWriteFailure(Object details)
        : Failure(QString("无法完整保存本地文件 · 阶段%1 · Qt错误%2")
              .arg(details.value("stage").toString())
              .arg(details.value("qt_error").isDouble() ? QString::number(details.value("qt_error").toInt()) : QString("未提供"))),
          diagnostic(std::move(details)) {}
    const Object diagnostic;
};
QString uid(const QString &prefix);
QByteArray json(const QJsonValue &value, bool pretty = false);
QString digest(const QJsonValue &value);
Object readJson(const QString &path);
void writeBytes(const QString &path, const QByteArray &bytes);
QByteArray readBytes(const QString &path);
QByteArray decryptCredential(const QString &path);
void encryptCredential(const QString &path, const QByteArray &secret);
double nowSeconds();
QString timecode(double seconds, int fps = 24);

class Store {
  public:
    explicit Store(QString directory, QString connection = {});
    ~Store();
    QString root() const { return directory_; }
    Array projects() const;
    Object get(const QString &id) const;
    Object getRevision(const QString &id, int revision) const;
    static bool canRebaseDirection(const Object &before, const Object &current);
    static bool canRebaseShotPrompt(const Object &before, const Object &current, const QString &shotId);
    Object create(const QString &title, const QString &source = {});
    void deleteProject(const QString &id);
    Object save(const QString &id, int revision, const Object &patch, const QString &note,
                bool agent = false, const QString &draftKey = {}, int draftRevision = -1);
    Object directionDraft(const QString &project, const QString &draftId) const;
    Object stageDirection(const QString &project, const QString &draftId, int projectRevision,
                          int draftRevision, const Object &patch, const Object &expectedCounts,
                          double expectedDuration, const QString &note);
    Object commitDirection(const QString &project, const QString &draftId, int draftRevision);
    void validate(const Object &project) const;
    Array history(const QString &id) const;
    bool timelineOnlyAutoAssembled(const QString &id, const Array &current) const;
    Object restore(const QString &id, int currentRevision, int targetRevision);
    Array media(const QString &project) const;
    Object medium(const QString &id, const QString &project = {}) const;
    QString mediaPath(const QString &id, const QString &project = {}) const;
    QString localMediaPath(const Object &storedMedium) const;
    Object addImageCandidate(const QString &project, Object &asset, const QString &mediaId,
                             const QString &expectedSha256 = {}) const;
    Object ingest(const QString &project, const QString &file, const Object &metadata);
    static bool canPreviewFile(const QString &file);
    void setMediaSource(const QString &id, const QString &project, const QString &url);
    Object compile(const QString &project, const QString &shot) const;
    bool storyboardImagesPaused() const;
    Object storyboardImagePolicy() const;
    void setStoryboardImagesPaused(bool paused, const QString &reason);
    void requireStoryboardImageProduction() const;
    Object storyboardInputState(const Object &project) const;
    Object setStoryboardMode(const QString &project, int revision, const QString &mode,
                             const QString &reason, StoryboardModeActor actor);
    Object assembleCut(const QString &project);
    Object recordDirectionTrial(const QString &project, int revision, const QString &reviewId, const Array &targets,
                                const QString &reason, const QString &actionId, DirectionTrial::Actor actor,
                                const QString &expectedScopeBasis = {}, const QString &expectedOwner = {},
                                const QString &expectedIdentityEpoch = {}, const QString &autonomyOriginJob = {});
    Object requestDirectionTrialConfirmation(const QString &project, int revision, const QString &reviewId,
                                             const Array &targets, const QString &originAgentJob);
    Array directionTrialConfirmations(const QString &project) const;
    Object claimDirectionTrial(const QString &project, const QString &jobId);
    Object enqueue(const QString &project, const QString &kind, const Object &payload,
                   const QString &originAgentJob = {});
    Array jobs(const QString &project = {}) const;
    Array recentReportJobs(const QString &project) const;
    Array queuedJobs() const;
    QString changeToken() const;
    Object job(const QString &id) const;
    void putJob(const Object &job);
    bool compareSetJob(const Object &expected, const Object &replacement, const std::function<bool()> &validate = {});
    void recoverJobs();
    Object setting(const QString &name) const;
    QMap<QString, Object> settingsWithPrefix(const QString &prefix) const;
    void setSetting(const QString &name, const Object &value);
    bool compareSetSetting(const QString &name, const Object &expected, const Object &replacement, const std::function<bool()> &validate = {});
    Object canvas(const QString &project) const;
    Object saveCanvas(const QString &project, int revision, Object document);
    void protectPrivateStorage();
    QString exportPackage(const QString &project, const QString &file) const;
    Object importPackage(const QString &file);
    static Object freshProject(const QString &title, const QString &source = {});
    static QString contextHash(const Object &project);
    static Object latestReview(const Object &project, const QString &kind,
                               const QString &media = {}, const QString &target = {});
    static Object reviewState(const Object &project, const Object &media);
    static QString storyboardBasis(const Object &project, const Object &shot);
    static Object storyboardReview(const Object &project, const Object &shot, const Object &media);
    void requireStoryboardReviews(const Object &project, const Array &shotIds, bool automatic = false) const;
    void requireAssetReviews(const Object &project, const Array &shotIds, bool automatic = false) const;
    void requireAutomaticProduction(const Object &project, const QString &target, const QString &purpose,
                                    const Array &shotIds = {}) const;

  private:
    friend class Window;
    friend Array directionTrialTests(const QString &, const QString &);
    Object consumeDirectionTrialConfirmation(const QString &project, const QString &text, const QString &messageId);
    void markDirectionTrialConfirmationsPresented(const QString &project, const Array &challenges);
    Array pendingPresentedDirectionTrials(const QString &project);
    Object pendingDirectionTrialChat_, pendingDirectionTrialCommit_;
    void validateDirectionTrialCommit(const Object &project);
    QString directory_, connection_;
    QSqlDatabase db_;
    Object pendingStoryboardModeDecision_;
    QSqlQuery query(const QString &sql, const QVariantList &values = {}) const;
};

class Rules {
  public:
    explicit Rules(QString root);
    static Rules openLocalBundle(const QString &path, const QString &accountId, const QString &sealedDigest = {});
    QString root() const { return root_; }
    QString version() const;
    Object read(const QString &stage, int offset = 0, const QString &document = {},
                const QString &model = {}) const;
    QString wanSkill() const;

  private:
    Rules(QString root, Object bundle);
    QString root_;
    Object bundle_;
    bool localBundle_ = false;
};

