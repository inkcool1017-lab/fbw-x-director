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

    QListWidget *packList_ = nullptr;
    QLabel *packDetail_ = nullptr;
    QLineEdit *teamNameEdit_ = nullptr;
    QLabel *bundleStatus_ = nullptr;
    QPlainTextEdit *metricsView_ = nullptr;

    void reloadPacks();
    void toggleSelectedPack();
    void installPackDir();
    void exportSelectedPack();
    void exportTeamBundle();
    void importTeamBundle();
    void refreshMetrics();
};
