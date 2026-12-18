#pragma once

#include "store.h"
#include "workflow-engine.h"
#include <QtWidgets>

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

    QListWidget *templateList_ = nullptr;
    QLabel *templateDesc_ = nullptr;
    QPlainTextEdit *briefInput_ = nullptr;
    QComboBox *topologyPicker_ = nullptr;
    QListWidget *nodeList_ = nullptr;
    QPlainTextEdit *nodeInspector_ = nullptr;
    QLabel *runMetrics_ = nullptr;
    QPushButton *runBtn_ = nullptr;
    QPushButton *approveBtn_ = nullptr;
    QPushButton *rerunBtn_ = nullptr;

    void reloadTemplates(const QString &selectId = {});
    void loadSelectedTemplate();
    void renderActiveRun();
    void startSelectedWorkflow();
    void approveSelectedNode();
    void rerunSelectedNode();
    void exportSelectedTemplate();
    void importTemplate();
};
