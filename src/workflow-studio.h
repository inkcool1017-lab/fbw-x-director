#pragma once

#include "store.h"
#include "workflow-engine.h"
#include <QtWidgets>

class WorkflowGraphView;

class WorkflowStudio final : public QWidget {
    Q_OBJECT
  public:
    explicit WorkflowStudio(Store &store, QWidget *parent = nullptr);
    void setProjectId(const QString &projectId);

  signals:
    void backRequested();

  private:
    Store &store_;
    QString projectId_;
    Array templates_;
    Object editableWorkflow_;
    Object activeRun_;
    QString selectedNodeId_;
    QString activeArtifactPath_;
    QString activeMp4Path_;
    WorkflowEngine::CancelFlag cancelFlag_;
    bool isRunning_ = false;

    QListWidget *templateList_ = nullptr;
    QLabel *templateDesc_ = nullptr;
    QLabel *templateMeta_ = nullptr;
    QLineEdit *aiPromptInput_ = nullptr;
    QPushButton *aiCompileBtn_ = nullptr;
    QPlainTextEdit *briefInput_ = nullptr;
    QComboBox *topologyPicker_ = nullptr;
    QComboBox *tierPicker_ = nullptr;

    QStackedWidget *dagStack_ = nullptr;
    WorkflowGraphView *graphView_ = nullptr;
    QListWidget *nodeList_ = nullptr;
    QPushButton *graphModeBtn_ = nullptr;
    QPushButton *listModeBtn_ = nullptr;
    QPushButton *fitGraphBtn_ = nullptr;

    // Right Inspector Tabs: Overview + Visual Node Editor + JSON
    QTabWidget *inspectorTabs_ = nullptr;
    QLabel *inspTitle_ = nullptr;
    QLabel *inspBadges_ = nullptr;
    QProgressBar *hardQcBar_ = nullptr;
    QProgressBar *semQcBar_ = nullptr;
    QLabel *inspRouteMeta_ = nullptr;
    QLabel *inspPreview_ = nullptr;
    QPushButton *preferGoodBtn_ = nullptr;
    QPushButton *preferBadBtn_ = nullptr;
    QPushButton *playMp4Btn_ = nullptr;
    QPushButton *openOutputBtn_ = nullptr;
    QPlainTextEdit *nodeInspector_ = nullptr;

    // Visual Node Editor controls
    QLineEdit *editTitle_ = nullptr;
    QComboBox *editType_ = nullptr;
    QComboBox *editDeploy_ = nullptr;
    QDoubleSpinBox *editMinQc_ = nullptr;
    QCheckBox *editCache_ = nullptr;
    QLineEdit *editDeps_ = nullptr;
    QPlainTextEdit *editPrompt_ = nullptr;

    QLabel *runMetrics_ = nullptr;
    QPushButton *runBtn_ = nullptr;
    QPushButton *stopBtn_ = nullptr;
    QPushButton *approveBtn_ = nullptr;
    QPushButton *rerunBtn_ = nullptr;
    QPushButton *timecodePatchBtn_ = nullptr;

    void reloadTemplates(const QString &selectId = {});
    void loadSelectedTemplate();
    void renderActiveRun();
    void rebuildDagVisuals(const Object &workflow, const Object &nodeStates, const Object &nodeOutputs);
    void selectNode(const QString &nodeId, bool syncList = true);
    void applyNodeEdits();
    void addNewNode();
    void deleteSelectedNode();
    void saveAsCustomTemplate();
    void insertStyleDna();
    void compileAiWorkflow();
    void patchByTimecode();
    void recordNodePreference(bool accepted);
    void setRunningState(bool running);
    void startSelectedWorkflow();
    void approveSelectedNode();
    void rerunSelectedNode();
    void exportSelectedTemplate();
    void importTemplate();
};
