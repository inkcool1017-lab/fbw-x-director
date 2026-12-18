#pragma once

#include "engine-discovery.h"
#include "local-provider.h"
#include <QtWidgets>

class OnboardingWizard final : public QDialog {
    Q_OBJECT
  public:
    explicit OnboardingWizard(Store &store, QWidget *parent = nullptr);
    QString createdProjectId() const { return createdProjectId_; }

    static Array starterTemplates();
    static Object createStarterProject(Store &store, const QString &templateId);
    static bool shouldAutoShow(const Store &store);
    static void markCompleted(Store &store);
    static Array runTests();

  private:
    Store &store_;
    QStackedWidget *pages_ = nullptr;
    QLabel *stepHeader_ = nullptr;
    QLabel *hwSummary_ = nullptr;
    QLabel *recBanner_ = nullptr;
    QListWidget *discoveredList_ = nullptr;
    QLineEdit *remoteUrlInput_ = nullptr;
    QLabel *discoverStatus_ = nullptr;
    Object lastReport_;

    QComboBox *topologyFilter_ = nullptr;
    QComboBox *presetCombo_ = nullptr;
    QLineEdit *quickUrl_ = nullptr;
    QLineEdit *quickModel_ = nullptr;
    QLineEdit *quickKey_ = nullptr;
    QCheckBox *quickDefaultLlm_ = nullptr;
    QLabel *quickStatus_ = nullptr;
    Array presets_;

    QListWidget *templateList_ = nullptr;
    QLabel *templatePreview_ = nullptr;
    QPushButton *backBtn_ = nullptr;
    QPushButton *nextBtn_ = nullptr;
    QString createdProjectId_;

    void runDiscovery();
    void adoptAllDiscovered();
    void refreshPresetCombo();
    void loadSelectedPreset();
    void testAndSavePreset();
    void updateNavigation();
    void finishWizard();
};
