#pragma once

#include "store.h"
#include <QtWidgets>

class TeamCenterDialog final : public QDialog {
    Q_OBJECT
  public:
    TeamCenterDialog(Store &store, QString appRoot, QString projectId = {}, QWidget *parent = nullptr);

  private:
    Store &store_;
    QString appRoot_;
    QString projectId_;

    // Tab 1: Industry Packs
    QListWidget *packList_ = nullptr;
    QLabel *packDetail_ = nullptr;

    // Tab 2: Cross-Project Style DNA Memory Bank
    QLineEdit *memSearch_ = nullptr;
    QComboBox *memCategory_ = nullptr;
    QListWidget *memList_ = nullptr;
    QLabel *memPreview_ = nullptr;
    QLabel *memStatus_ = nullptr;

    // Tab 3: Native MCP Tool Bus
    QListWidget *mcpList_ = nullptr;
    QLabel *mcpToolsView_ = nullptr;
    QLabel *mcpStatus_ = nullptr;

    // Tab 4: Studio Team Sync
    QLineEdit *teamNameEdit_ = nullptr;
    QLabel *bundleStatus_ = nullptr;

    // Tab 5: Visual Efficiency & Quality KPI Dashboard
    QLabel *kpiCacheVal_ = nullptr;
    QLabel *kpiQcVal_ = nullptr;
    QLabel *kpiLocalVal_ = nullptr;
    QLabel *kpiSavedVal_ = nullptr;
    QLabel *metricsSummary_ = nullptr;

    void reloadPacks();
    void toggleSelectedPack();
    void installPackDir();
    void exportSelectedPack();

    void reloadMemories();
    void addMemoryDialog();
    void copySelectedMemory();
    void deleteSelectedMemory();

    void reloadMcpServers();
    void addMcpServerDialog();
    void discoverSelectedMcp();
    void deleteSelectedMcp();

    void exportTeamBundle();
    void importTeamBundle();
    void refreshMetrics();
};
