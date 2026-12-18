#pragma once
#include "store.h"
#include <QProcess>
#include <QtWidgets>

class H3Workbench final : public QWidget {
    Q_OBJECT
  public:
    explicit H3Workbench(Store &store, QWidget *parent = nullptr);
    ~H3Workbench() override;

    static Object loadConfig(const Store &store);
    static void saveConfig(Store &store, const Object &config);
    static bool isAllowedOrigin(const QUrl &target, const QUrl &configured);

  signals:
    void backRequested();

  private:
    class View;
    Store &store_;
    View *view_ = nullptr;
    QWidget *placeholder_ = nullptr;
    QProcess *server_ = nullptr;
    QLabel *status_ = nullptr;
    QLabel *placeholderStatus_ = nullptr;
    QLabel *endpointLabel_ = nullptr;
    QUrl studioUrl_;
    QString root_;
    bool autoStart_ = true;

    void reloadConfig();
    void configureEndpoint();
    void ensureServer();
    void openView();
};
