#pragma once
#include "cloud.h"
#include <QtWidgets>

class StartupLogin final : public QWidget {
    Q_OBJECT
  public:
    StartupLogin(Store &store, CloudSession &cloud, QWidget *parent);
    void setReveal(double opacity);
  signals:
    void authenticated();
    void updateRequested();
    void supportRequested();
    void productionGrantChanged(const QString &message);
  protected:
    void paintEvent(QPaintEvent *event) override;
  private:
    Store &store_;
    CloudSession &cloud_;
    QStackedWidget *pages_;
    QLineEdit *code_, *user_, *password_, *confirmation_;
    QLabel *status_;
    QPushButton *submit_, *registrationToggle_;
    QGraphicsOpacityEffect *opacity_;
    bool busy_ = false;
    bool restoreAttempted_ = false, authenticated_ = false;
    bool registering_ = false;
    QString pendingLicense_;
    QString productionGrantPath_;
    void submit();
    void acceptAccount();
    void enterAccount(const QString &status);
    void restoreSession();
    void verifySavedSession(const QString &epoch, bool retried);
    void setRegistrationMode(bool registering);
};
