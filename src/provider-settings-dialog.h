#pragma once

#include "local-provider.h"
#include <QtWidgets>

class ProviderSettingsDialog final : public QDialog {
    Q_OBJECT
  public:
    explicit ProviderSettingsDialog(Store &store, QWidget *parent = nullptr);

  private:
    Store &store_;
    Array providers_;
    QListWidget *list_ = nullptr;
    QLineEdit *id_ = nullptr;
    QLineEdit *name_ = nullptr;
    QComboBox *protocol_ = nullptr;
    QLineEdit *baseUrl_ = nullptr;
    QComboBox *model_ = nullptr;
    QComboBox *output_ = nullptr;
    QLineEdit *ratios_ = nullptr;
    QLineEdit *sizes_ = nullptr;
    QSpinBox *promptMax_ = nullptr;
    QSpinBox *maxReferences_ = nullptr;
    QLineEdit *key_ = nullptr;
    QPlainTextEdit *workflow_ = nullptr;
    QPlainTextEdit *bindings_ = nullptr;
    QLabel *status_ = nullptr;
    int current_ = -1;
    bool loading_ = false;

    void rebuild(const QString &select = {});
    void loadCurrent();
    void storeCurrent();
    void addProvider();
    void removeProvider();
    void saveAll();
};

