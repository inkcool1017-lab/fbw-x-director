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
    Array presets_;
    QListWidget *list_ = nullptr;
    QComboBox *presetPicker_ = nullptr;
    QLineEdit *id_ = nullptr;
    QLineEdit *name_ = nullptr;
    QComboBox *deployment_ = nullptr;
    QComboBox *protocol_ = nullptr;
    QLineEdit *baseUrl_ = nullptr;
    QComboBox *model_ = nullptr;
    QComboBox *output_ = nullptr;
    QSpinBox *priority_ = nullptr;
    QComboBox *fallback_ = nullptr;
    QSpinBox *maxConcurrency_ = nullptr;
    QLineEdit *tags_ = nullptr;
    QLineEdit *ratios_ = nullptr;
    QLineEdit *sizes_ = nullptr;
    QSpinBox *promptMax_ = nullptr;
    QSpinBox *maxReferences_ = nullptr;
    QLineEdit *key_ = nullptr;
    QPlainTextEdit *workflow_ = nullptr;
    QPlainTextEdit *bindings_ = nullptr;
    QCheckBox *expertToggle_ = nullptr;
    QWidget *expertPanel_ = nullptr;
    QLabel *healthLabel_ = nullptr;
    QLabel *status_ = nullptr;
    int current_ = -1;
    bool loading_ = false;

    void rebuild(const QString &select = {});
    void refreshFallbackOptions(const QString &currentId, const QString &selectedFallback);
    void loadCurrent();
    void storeCurrent();
    void addProvider();
    void addFromPreset();
    void discoverLocalEngines();
    void exportTemplates();
    void importTemplates();
    void removeProvider();
    void saveAll();
};
