#include "window.h"
#include "local-provider.h"

void Window::startStartup() {
    cloud_->enterLocalMode();
    LocalProviders::ensureDefaults(store_);
    static bool connected = false;
    if (!connected) {
        connected = true;
        connect(archive_, &Archive::entranceFinished, this, [this] {
            startupLocked_ = false;
            guard([this] { restoreProjectSelection(); });
            archive_->setFocus(Qt::OtherFocusReason);
        });
    }
    startupLocked_ = true;
    root_->setCurrentWidget(archive_);
    archive_->beginEntrance();
    archive_->enterHome();
}

