#pragma once
#include "archive.h"
#include "agent-workbench.h"
#include "h3-workbench.h"
#include "workflow-studio.h"
#include "engine.h"
#include "canvas.h"
#include "updater.h"
#include <QtMultimedia>
#include <QtMultimediaWidgets>
#include <QtWidgets>

class Composer : public QPlainTextEdit {
    Q_OBJECT
  public:
    explicit Composer(QWidget *parent = nullptr);
  signals:
    void sendRequested();
    void filesAttached(const QStringList &files);

  protected:
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    bool canInsertFromMimeData(const QMimeData *source) const override;
    void insertFromMimeData(const QMimeData *source) override;

  private:
    QString idlePlaceholder_;
};

class ComposerActionButton final : public QPushButton {
  public:
    explicit ComposerActionButton(QWidget *parent = nullptr);
    void setStopping(bool stopping);

  protected:
    void paintEvent(QPaintEvent *event) override;

  private:
    bool stopping_ = false;
};

class Timeline : public QWidget {
    Q_OBJECT
  public:
    explicit Timeline(QWidget *parent = nullptr);
    void setProject(const Object &project);
    void setClock(double seconds);
    void setScale(double pixelsPerSecond);
  signals:
    void selected(const QString &clip, double clock);
    void seek(double seconds);
    void moved(const QString &clip, double seconds);

  protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;

  private:
    Object project_;
    double clock_ = 0, scale_ = 40, dragStart_ = 0, originalStart_ = 0;
    QString selected_, dragging_;
    QMap<QString, QRectF> rects_;
};

class Window : public QMainWindow {
    Q_OBJECT
  public:
    Window(QString dataRoot, QString appRoot, QString skillRoot);
    ~Window() override;
    Store &store() { return store_; }
    void loadProject(const QString &id, bool remember = true);
    void showStage(int index);
    void runSmokeTest(const QString &directory);
    void runPerformanceTest(const QString &report);
    void runCanvasTests(const QString &directory);
    void runQueueTests(const QString &directory);
    void runArchiveTests(const QString &directory);
    void startStartup();
    void startUpdateChecks();

  protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

  private:
    friend Array storyboardModeTests(const QString &, const QString &);
    friend Array directionTrialTests(const QString &, const QString &);
    friend Array projectBudgetTests(const QString &, const QString &);
    Store store_;
    Engine engine_;
    Rules rules_;
    CloudSession *cloud_ = nullptr;
    DesktopUpdater *updater_ = nullptr;
    bool updateRestartPending_ = false;
    QTimer updateAfterWork_;
    void scheduleUpdateRestart();
    bool updateWorkActive() const;
    void showUpdates();
    void showSupportReport();
    void sendPendingSupportReports();
    void restoreProjectSelection();
    void saveComposerDraft();
    QString draftScope_;
    QTimer draftTimer_;
    Q_SIGNAL void supportReportsChanged();
    QTimer supportReportRetry_;
    QString sendingSupportReport_;
    QSet<QString> restoredSupportScopes_;
    Array supportNetworkEvents_;
    CanvasWorkspace *canvas_ = nullptr;
    Object project_;
    QString dataRoot_, appRoot_, skillRoot_, pageSignature_, chatSignature_, selectedClip_, runningAgent_;
    int stage_ = 0;
    QString overviewScene_;
    int overviewColumn_ = 1;
    bool overviewAttentionOnly_ = false;
    int directionTab_ = 0;
    QString queueFilter_ = "video";
    QMap<QString, QSet<QString>> videoQueueSelection_;
    bool dirty_ = false, rendering_ = false;
    bool budgetCheck_ = false;
    Object directorConfig_;
    QString directorConfigIdentity_, confirmedDirectorLabel_;
    quint64 directorConfigRequest_ = 0;
    QSet<QString> budgetFailureNotified_;
    bool startupLocked_ = false;
    bool startupEntranceWired_ = false;
    double clock_ = 0;
    Array attachments_;
    Object composerReference_;
    QMap<QString, Object> referenceDrafts_;
    QMap<QString, QPair<QString, QStringList>> pendingAttachments_;
    QMap<QString, QPair<QString, QString>> chatHtmlCache_;
    QStringList chatChunkKeys_;
    QVector<int> chatChunkStarts_;
    QString refreshDataToken_;
    QString previewMediaId_, previewPath_, previewImageKey_;
    Object previewMedium_;
    Array refreshedJobs_;
    QMap<QString, QPair<QString, Array>> drafts_;
    QStackedWidget *root_ = nullptr;
    QWidget *windowButtons_ = nullptr;
    QPushButton *maximizeButton_ = nullptr;
    QLabel *statusToast_ = nullptr;
    void positionStatusToast();
    Archive *archive_ = nullptr;
    AgentWorkbench *agentWorkbench_ = nullptr;
    H3Workbench *h3Workbench_ = nullptr;
    WorkflowStudio *workflowStudio_ = nullptr;
    QString agentAccountEpoch_;
    void openAgentWorkbench();
    void openH3Workbench();
    void openWorkflowStudio();
    void openOnboardingWizard();
    QComboBox *projectPicker_ = nullptr, *modelPicker_ = nullptr;
    QPushButton *videoModelButton_ = nullptr;
    QPushButton *workspacePermissionButton_ = nullptr;
    QLabel *pageTitle_ = nullptr, *pageCode_ = nullptr, *saveState_ = nullptr, *connection_ = nullptr,
           *composerStatus_ = nullptr, *pageSub_ = nullptr;
    QPushButton *runChip_ = nullptr;
    QWidget *workspace_ = nullptr, *content_ = nullptr, *chatWelcome_ = nullptr, *attachmentBar_ = nullptr;
    QWidget *rail_ = nullptr;
    QVBoxLayout *railBody_ = nullptr;
    QPushButton *railToggle_ = nullptr;
    bool railVisible_ = true;
    void renderRail();
    QScrollArea *scroll_ = nullptr;
    QTextBrowser *messages_ = nullptr;
    Composer *composer_ = nullptr;
    ComposerActionButton *send_ = nullptr;
    QList<QPushButton *> nav_;
    QVBoxLayout *contentLayout_ = nullptr, *workAreaLayout_ = nullptr;
    QMap<QString, QWidget *> inputs_;
    QTimer refreshTimer_, playTimer_;
    QMap<QString, Object> pendingProductionContinuations_;
    QString productionContinuationIdentity_;
    bool productionCatalogRecoveryStarted_ = false;
    bool productionCatalogRecoveryFailed_ = false;
    bool productionConfirmationReadFailed_ = false;
    QMediaPlayer *player_ = nullptr;
    QAudioOutput *audioOutput_ = nullptr;
    QVideoWidget *video_ = nullptr;
    QLabel *image_ = nullptr, *playClock_ = nullptr, *subtitle_ = nullptr;
    QSlider *seek_ = nullptr;
    Timeline *timeline_ = nullptr;
    QElapsedTimer playElapsed_;
    double playStart_ = 0;
    QMap<QString, QMediaPlayer *> soundPlayers_;
    QMap<QString, QAudioOutput *> soundOutputs_;
    bool playing_ = false;
    void buildWorkspace();
    void buildWindowControls();
    void refreshProjects();
    void refresh(bool force = false);
    bool leaveEdits();
    void guard(const std::function<void()> &action);
    void error(const QString &message);
    void newProject();
    void deleteCurrentProject();
    void findProjectContent();
    void openProjectPalette();
    void revealProjectCard(const QString &kind, const QString &id);
    void savePatch(const Object &patch, const QString &note);
    void clearContent();
    void renderDirection();
    void refreshVideoModelControls();
    void renderAssets();
    void renderShots();
    void confirmDirectionTrial(const Object &review);
    void renderEdit();
    void renderJobs();
    void renderDelivery();
    void renderProductionOverview();
    void renderChat();
    void reconcileProductionConfirmations(const QString &project = {});
    void refreshProductionCatalog(const QString &project);
    void renderAttachments();
    void updateComposerAction();
    void referToDirector(const QString &kind, const Object &record);
    void settings();
    void account();
    void showProjectAccount(const QString &jobId);
    void renderCanvas();
    void openCanvas(const QString &shot = {});
    void history();
    bool billingDetails(const QString &requiredCurrency = {});
    void editObject(const QString &collection, const Object &object = {});
    void reviewMedia(const QString &id, bool playOnOpen = false);
    void saveDeliveredFile(const QString &id);
    void importMedia(bool attachment = false);
    bool legacyWorkspaceAvailable() const;
    void importLegacyWorkspaceFiles();
    void importFiles(const QStringList &files, bool attachment);
    void runAttachmentTests(const QString &directory, Array &checks);
    void runComposerTests(const QString &directory, Array &checks);
    void sendMessage();
    void authorizeMessage(const Object &pending);
    void refreshDirectorConfig(std::function<void(Object, QString)> done = {});
    void authorizeMessageBudget(const Object &pending, const QString &currency);
    void enqueueMessage(const Object &pending);
    void inspectClip(const QString &id);
    void syncPreview();
    void stopPlayback();
    void splitClip();
    void undo();
    void redo();
    QList<int> undoVersions_, redoVersions_;
    QWidget *field(const QString &key, const QString &label, const QJsonValue &value, bool multiline = false);
    QJsonValue value(const QString &key) const;
    QPushButton *button(const QString &text, const std::function<void()> &action, bool primary = false);
    QWidget *section(const QString &title);
};
int runSelfTests(const QString &appRoot, const QString &skillRoot, const QString &report);


