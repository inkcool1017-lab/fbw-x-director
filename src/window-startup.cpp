#include "window.h"
#include "local-provider.h"

namespace {
bool localOnlyStartup() {
    const auto arguments = QCoreApplication::arguments();
    return !arguments.contains("--startup-test") && !arguments.contains("--normal-startup-test") &&
           !arguments.contains("--license-fixture") && !Access::offlineTest();
}
} // namespace

void Window::startStartup() {
    if (localOnlyStartup()) {
        cloud_->enterLocalMode();
        LocalProviders::ensureDefaults(store_);
        if (!startupLogin_) {
            connect(archive_, &Archive::entranceFinished, this, [this] {
                startupLocked_ = false;
                if (startupLogin_) startupLogin_->hide();
                guard([this] { restoreProjectSelection(); });
                archive_->setFocus(Qt::OtherFocusReason);
            });
        }
        startupLocked_ = true;
        root_->setCurrentWidget(archive_);
        archive_->beginEntrance();
        archive_->enterHome();
        return;
    }
    if (!startupLogin_) {
        startupLogin_ = new StartupLogin(store_, *cloud_, archive_);
        connect(startupLogin_, &StartupLogin::supportRequested, this, &Window::showSupportReport);
        connect(startupLogin_, &StartupLogin::updateRequested, this, &Window::showUpdates);
        connect(archive_, &Archive::loginReveal, startupLogin_, [this](const QRect &rectangle, double opacity) {
            startupLogin_->setGeometry(rectangle);
            startupLogin_->setReveal(opacity);
            startupLogin_->raise();
        });
        connect(startupLogin_, &StartupLogin::authenticated, archive_, &Archive::enterHome);
        connect(startupLogin_, &StartupLogin::productionGrantChanged, this, [this](const QString &message) {
            refreshDirectorConfig();
            statusBar()->showMessage(message, 8000);
        });
        connect(archive_, &Archive::entranceFinished, this, [this] {
            startupLocked_ = false;
            startupLogin_->hide();
            guard([this] { restoreProjectSelection(); });
            archive_->setFocus(Qt::OtherFocusReason);
        });
    }
    startupLocked_ = true;
    root_->setCurrentWidget(archive_);
    archive_->beginEntrance();
}


