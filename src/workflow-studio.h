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
    Object activeRun_;
    QString selectedNodeId_;
    QString activeArtifactPath_;

    QListWidget *templateList_ = nullptr;
    QLabel *templateDesc_ = nullptr;
    QLabel *templateMeta_ = nullptr;
    QPlainTextEdit *briefInput_ = nullptr;
    QComboBox *topologyPicker_ = nullptr;
    QComboBox *tierPicker_ = nullptr;

    QStackedWidget *dagStack_ = nullptr;
    WorkflowGraphView *graphView_ = nullptr;
    QListWidget *nodeList_ = nullptr;
    QPushButton *graphModeBtn_ = nullptr;
    QPushButton *listModeBtn_ = nullptr;
    QPushButton *fitGraphBtn_ = nullptr;

    // Right Inspector visual summary + JSON
    QLabel *inspTitle_ = nullptr;
    QLabel *inspBadges_ = nullptr;
    QProgressBar *hardQcBar_ = nullptr;
    QProgressBar *semQcBar_ = nullptr;
    QLabel *inspRouteMeta_ = nullptr;
    QLabel *inspPreview_ = nullptr;
    QPushButton *openOutputBtn_ = nullptr;
    QPlainTextEdit *nodeInspector_ = nullptr;

    QLabel *runMetrics_ = nullptr;
    QPushButton *runBtn_ = nullptr;
    QPushButton *approveBtn_ = nullptr;
    QPushButton *rerunBtn_ = nullptr;

    void reloadTemplates(const QString &selectId = {});
    void loadSelectedTemplate();
    void renderActiveRun();
    void rebuildDagVisuals(const Object &workflow, const Object &nodeStates, const Object &nodeOutputs);
    void selectNode(const QString &nodeId, bool syncList = true);
    void startSelectedWorkflow();
    void approveSelectedNode();
    void rerunSelectedNode();
    void exportSelectedTemplate();
    void importTemplate();
};
