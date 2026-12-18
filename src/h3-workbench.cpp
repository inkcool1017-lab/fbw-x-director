#include "h3-workbench.h"
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QTcpSocket>
#include <QTimer>
#include <windows.h>
#include <wrl.h>
#include <WebView2.h>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {
constexpr int kDefaultStudioPort = 17860;
const QString kDefaultStudioUrl = QStringLiteral("http://127.0.0.1:17860/");

bool isLoopbackHost(const QString &host) {
    const auto lower = host.trimmed().toLower();
    return lower == "127.0.0.1" || lower == "localhost" || lower == "::1";
}

QUrl normalizeStudioUrl(QString raw) {
    raw = raw.trimmed();
    if (raw.isEmpty()) return QUrl(kDefaultStudioUrl);
    if (!raw.contains("://")) raw = QStringLiteral("http://") + raw;
    QUrl url(raw);
    if (!url.isValid() || (url.scheme() != "http" && url.scheme() != "https") || url.host().isEmpty() ||
        !url.userInfo().isEmpty()) {
        return QUrl(kDefaultStudioUrl);
    }
    if (url.path().isEmpty()) url.setPath("/");
    return url;
}

int effectivePort(const QUrl &url) {
    if (url.port() > 0) return url.port();
    return url.scheme() == "https" ? 443 : 80;
}

class WebView : public QWidget {
  public:
    explicit WebView(QWidget *parent) : QWidget(parent) {
        setAttribute(Qt::WA_NativeWindow);
        setFocusPolicy(Qt::StrongFocus);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    ~WebView() override {
        if (controller_) controller_->Close();
    }
    using Error = std::function<void(const QString &)>;
    void navigate(const QUrl &url) {
        current_ = url;
        if (browser_) browser_->Navigate(url.toString(QUrl::FullyEncoded).toStdWString().c_str());
    }
    void open(const QUrl &url, const QString &profile, Error error) {
        current_ = url;
        QPointer<WebView> self(this);
        auto ready = Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [self, error](HRESULT hr, ICoreWebView2Environment *environment) -> HRESULT {
                if (!self) return S_OK;
                if (FAILED(hr) || !environment) {
                    error("Microsoft Edge WebView2 运行时不可用。");
                    return S_OK;
                }
                auto created = Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                    [self, error](HRESULT result, ICoreWebView2Controller *controller) -> HRESULT {
                        if (!self) return S_OK;
                        if (FAILED(result) || !controller) {
                            error("H3 工作台视图创建失败。");
                            return S_OK;
                        }
                        self->controller_ = controller;
                        if (FAILED(controller->get_CoreWebView2(&self->browser_))) {
                            error("H3 工作台浏览器内核不可用。");
                            return S_OK;
                        }
                        auto *web = self->browser_.Get();
                        EventRegistrationToken token{};
                        web->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
                            [self](ICoreWebView2 *, ICoreWebView2NavigationStartingEventArgs *args) -> HRESULT {
                                LPWSTR raw = nullptr;
                                args->get_Uri(&raw);
                                const QUrl target(QString::fromWCharArray(raw));
                                CoTaskMemFree(raw);
                                if (!self || !H3Workbench::isAllowedOrigin(target, self->current_))
                                    args->put_Cancel(TRUE);
                                return S_OK;
                            }).Get(), &token);
                        web->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                            [](ICoreWebView2 *, ICoreWebView2NewWindowRequestedEventArgs *args) -> HRESULT {
                                args->put_Handled(TRUE);
                                BOOL user = FALSE;
                                args->get_IsUserInitiated(&user);
                                LPWSTR raw = nullptr;
                                args->get_Uri(&raw);
                                const QUrl target(QString::fromWCharArray(raw));
                                CoTaskMemFree(raw);
                                if (user && target.scheme() == "https" && target.userInfo().isEmpty())
                                    QDesktopServices::openUrl(target);
                                return S_OK;
                            }).Get(), &token);
                        self->updateBounds();
                        controller->put_IsVisible(TRUE);
                        if (FAILED(web->Navigate(self->current_.toString(QUrl::FullyEncoded).toStdWString().c_str()))) {
                            error("H3 工作台页面加载失败。");
                            return S_OK;
                        }
                        return S_OK;
                    });
                if (FAILED(environment->CreateCoreWebView2Controller(
                        reinterpret_cast<HWND>(self->winId()), created.Get()))) {
                    error("无法初始化 H3 工作台视图控制器。");
                }
                return S_OK;
            });
        if (FAILED(CreateCoreWebView2EnvironmentWithOptions(
                nullptr, QDir::toNativeSeparators(profile).toStdWString().c_str(), nullptr, ready.Get()))) {
            error("需要安装 Microsoft Edge WebView2 运行时。");
        }
    }

  protected:
    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        updateBounds();
    }
    void showEvent(QShowEvent *event) override {
        QWidget::showEvent(event);
        if (controller_) {
            updateBounds();
            controller_->put_IsVisible(TRUE);
        }
    }
    void hideEvent(QHideEvent *event) override {
        if (controller_) controller_->put_IsVisible(FALSE);
        QWidget::hideEvent(event);
    }

  private:
    void updateBounds() {
        if (!controller_) return;
        RECT bounds{};
        GetClientRect(reinterpret_cast<HWND>(winId()), &bounds);
        controller_->put_Bounds(bounds);
    }
    QUrl current_;
    ComPtr<ICoreWebView2Controller> controller_;
    ComPtr<ICoreWebView2> browser_;
};
} // namespace

class H3Workbench::View final : public WebView {
  public:
    using WebView::WebView;
};

Object H3Workbench::loadConfig(const Store &store) {
    const auto saved = store.setting("h3-workbench");
    const auto envUrl = qEnvironmentVariable("TELA_STUDIO_URL", kDefaultStudioUrl);
    QString defaultRoot = qEnvironmentVariable("TELA_STUDIO_ROOT");
    if (defaultRoot.isEmpty()) {
        if (QDir("D:/AI/tela").exists()) defaultRoot = "D:/AI/tela";
        else defaultRoot = QCoreApplication::applicationDirPath() + "/tela";
    }
    const auto url = normalizeStudioUrl(saved.value("studio_url").toString(envUrl));
    const auto root = saved.value("studio_root").toString(defaultRoot).trimmed();
    const bool autoStart = saved.contains("auto_start") ? saved.value("auto_start").toBool(true) : true;
    return {
        {"studio_url", url.toString(QUrl::FullyEncoded)},
        {"studio_root", root},
        {"auto_start", autoStart},
    };
}

void H3Workbench::saveConfig(Store &store, const Object &config) {
    const auto url = normalizeStudioUrl(config.value("studio_url").toString());
    store.setSetting("h3-workbench", {
        {"studio_url", url.toString(QUrl::FullyEncoded)},
        {"studio_root", config.value("studio_root").toString().trimmed()},
        {"auto_start", config.value("auto_start").toBool(true)},
    });
}

bool H3Workbench::isAllowedOrigin(const QUrl &target, const QUrl &configured) {
    if (!target.isValid() || !configured.isValid()) return false;
    if ((target.scheme() != "http" && target.scheme() != "https") || !target.userInfo().isEmpty()) return false;
    return target.scheme() == configured.scheme() &&
           target.host().compare(configured.host(), Qt::CaseInsensitive) == 0 &&
           effectivePort(target) == effectivePort(configured);
}

H3Workbench::H3Workbench(Store &store, QWidget *parent)
    : QWidget(parent), store_(store) {
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *bar = new QWidget;
    bar->setObjectName("h3WorkbenchBar");
    bar->setFixedHeight(56);
    bar->setStyleSheet("QWidget#h3WorkbenchBar { background:#0F1117; border-bottom:1px solid #1E2230; }");
    auto *barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(18, 10, 156, 10);
    barLayout->setSpacing(10);
    auto *back = new QPushButton("← 返回导演台");
    back->setProperty("chip", true);
    back->setFixedHeight(32);
    back->setCursor(Qt::PointingHandCursor);
    auto *title = new QLabel("H3 / Tela 创作工作台");
    title->setStyleSheet("font-family:'Segoe UI Variable Display','Microsoft YaHei UI';font-size:15px;font-weight:700;color:#FFFFFF;");
    endpointLabel_ = new QLabel;
    endpointLabel_->setStyleSheet("font-family:'Cascadia Mono','Consolas';color:#AEB4C7;font-size:11px;background:#141720;border:1px solid #262C3D;border-radius:6px;padding:4px 9px;");
    status_ = new QLabel("正在连接 H3 / Tela 服务...");
    status_->setStyleSheet("color:#A4A8B8;font-size:12px;font-weight:500;");
    auto *reconnect = new QPushButton("重新连接");
    reconnect->setProperty("chip", true);
    reconnect->setFixedHeight(32);
    reconnect->setCursor(Qt::PointingHandCursor);
    auto *config = new QPushButton("配置本地 / 服务器");
    config->setProperty("primary", true);
    config->setFixedHeight(32);
    config->setCursor(Qt::PointingHandCursor);

    barLayout->addWidget(back);
    barLayout->addWidget(title);
    barLayout->addWidget(endpointLabel_);
    barLayout->addStretch();
    barLayout->addWidget(status_);
    barLayout->addWidget(reconnect);
    barLayout->addWidget(config);
    layout->addWidget(bar);

    // ---- Empty/Offline Guidance Canvas (keeps top bar pinned at y=0 before WebView attaches) ----
    placeholder_ = new QWidget(this);
    placeholder_->setObjectName("h3Placeholder");
    placeholder_->setStyleSheet("QWidget#h3Placeholder { background:#0A0B0F; }");
    auto *phOuter = new QVBoxLayout(placeholder_);
    phOuter->setContentsMargins(32, 32, 32, 32);
    phOuter->addStretch(1);
    auto *card = new QFrame(placeholder_);
    card->setObjectName("panel");
    card->setMaximumWidth(560);
    auto *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(28, 24, 28, 24);
    cardLayout->setSpacing(12);
    auto *eyebrow = new QLabel("HYBRID STUDIO · TELA / H3 WORKBENCH", card);
    eyebrow->setObjectName("eyebrow");
    auto *phTitle = new QLabel("等待连接本机或远程 H3 / Tela Studio", card);
    phTitle->setObjectName("pageTitle");
    placeholderStatus_ = new QLabel(
        "可直接连接本机 Tela Studio（默认 http://127.0.0.1:17860/），或在「配置本地 / 服务器」中填写局域网/云端 GPU 节点地址。",
        card);
    placeholderStatus_->setObjectName("cardBody");
    placeholderStatus_->setWordWrap(true);
    auto *phActions = new QHBoxLayout;
    phActions->setSpacing(10);
    auto *phRetry = new QPushButton("重新检测并连接", card);
    phRetry->setProperty("primary", true);
    phRetry->setFixedHeight(34);
    auto *phCfg = new QPushButton("配置本机 / 服务器地址", card);
    phCfg->setFixedHeight(34);
    phActions->addWidget(phRetry);
    phActions->addWidget(phCfg);
    phActions->addStretch();
    cardLayout->addWidget(eyebrow);
    cardLayout->addWidget(phTitle);
    cardLayout->addWidget(placeholderStatus_);
    cardLayout->addSpacing(4);
    cardLayout->addLayout(phActions);
    phOuter->addWidget(card, 0, Qt::AlignHCenter);
    phOuter->addStretch(2);
    layout->addWidget(placeholder_, 1);

    connect(back, &QPushButton::clicked, this, &H3Workbench::backRequested);
    connect(reconnect, &QPushButton::clicked, this, [this] { ensureServer(); });
    connect(config, &QPushButton::clicked, this, &H3Workbench::configureEndpoint);
    connect(phRetry, &QPushButton::clicked, this, [this] { ensureServer(); });
    connect(phCfg, &QPushButton::clicked, this, &H3Workbench::configureEndpoint);

    reloadConfig();
    ensureServer();
}

H3Workbench::~H3Workbench() {
    if (server_ && server_->state() != QProcess::NotRunning) {
        server_->terminate();
        if (!server_->waitForFinished(3000)) server_->kill();
    }
}

void H3Workbench::reloadConfig() {
    const auto cfg = loadConfig(store_);
    studioUrl_ = normalizeStudioUrl(cfg.value("studio_url").toString());
    root_ = cfg.value("studio_root").toString();
    autoStart_ = cfg.value("auto_start").toBool(true);
    const QString mode = isLoopbackHost(studioUrl_.host()) ? "本机" : "远程服务器";
    endpointLabel_->setText(QString("%1 · %2").arg(mode, studioUrl_.toString(QUrl::RemoveFragment)));
}

void H3Workbench::configureEndpoint() {
    QDialog dialog(this);
    dialog.setWindowTitle("H3 / Tela 工作台接入设置");
    dialog.setMinimumWidth(520);
    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;
    auto *urlEdit = new QLineEdit(studioUrl_.toString(QUrl::RemoveFragment), &dialog);
    urlEdit->setPlaceholderText("本机 http://127.0.0.1:17860/ 或远程 http://192.168.1.100:17860/");
    auto *rootEdit = new QLineEdit(root_, &dialog);
    rootEdit->setPlaceholderText("本机 Tela 安装目录，例如 D:/AI/tela");
    auto *autoCheck = new QCheckBox("连接本机地址且未运行时自动拉起 Tela Studio", &dialog);
    autoCheck->setChecked(autoStart_);
    form->addRow("服务地址", urlEdit);
    form->addRow("本机目录", rootEdit);
    form->addRow("", autoCheck);
    layout->addLayout(form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) return;

    saveConfig(store_, {
        {"studio_url", urlEdit->text()},
        {"studio_root", rootEdit->text()},
        {"auto_start", autoCheck->isChecked()},
    });
    reloadConfig();
    ensureServer();
}

void H3Workbench::ensureServer() {
    const QString host = studioUrl_.host();
    const int port = effectivePort(studioUrl_);
    status_->setText(QString("正在探测 %1:%2 ...").arg(host).arg(port));
    auto *probe = new QTcpSocket(this);
    probe->connectToHost(host, quint16(port));
    connect(probe, &QTcpSocket::connected, this, [this, probe, host, port] {
        probe->deleteLater();
        status_->setText(QString("已连接 · %1:%2").arg(host).arg(port));
        openView();
    });
    connect(probe, &QTcpSocket::errorOccurred, this, [this, probe, host, port](QAbstractSocket::SocketError) {
        probe->deleteLater();
        if (!isLoopbackHost(host)) {
            status_->setText(QString("远程服务不可达：%1:%2（请检查服务器或点击配置）").arg(host).arg(port));
            return;
        }
        const QString bootstrap = QDir(root_).filePath("studio/bootstrap.ps1");
        if (!autoStart_ || !QFileInfo::exists(bootstrap)) {
            status_->setText("本机 Tela 未运行，请先启动或在「配置本地/服务器」中指定路径/远程地址");
            return;
        }
        status_->setText("正在启动本机 Tela Studio...");
        QDir().mkpath(QDir(root_).filePath("out"));
        auto *powershell = new QProcess(this);
        server_ = powershell;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("TELA_NO_BROWSER", "1");
        env.insert("TELA_PORT", QString::number(port > 0 ? port : kDefaultStudioPort));
        env.insert("PYTHONUTF8", "1");
        env.insert("PYTHONIOENCODING", "utf-8");
        powershell->setProcessEnvironment(env);
        powershell->setWorkingDirectory(root_);
        powershell->setStandardOutputFile(QDir(root_).filePath("out/h3-workbench-server.log"), QIODevice::Append);
        powershell->setStandardErrorFile(QDir(root_).filePath("out/h3-workbench-server.err.log"), QIODevice::Append);
        powershell->start("powershell.exe", {"-NoProfile", "-ExecutionPolicy", "Bypass", "-File", bootstrap});
        auto *timer = new QTimer(this);
        timer->setInterval(2000);
        auto elapsed = std::make_shared<int>(0);
        connect(timer, &QTimer::timeout, this, [this, timer, elapsed, host, port] {
            *elapsed += 2;
            auto *socket = new QTcpSocket(this);
            socket->connectToHost(host, quint16(port));
            connect(socket, &QTcpSocket::connected, this, [this, timer, socket, host, port] {
                socket->deleteLater();
                timer->stop();
                timer->deleteLater();
                status_->setText(QString("已连接 · %1:%2").arg(host).arg(port));
                openView();
            });
            connect(socket, &QTcpSocket::errorOccurred, this, [socket] { socket->deleteLater(); });
            if (*elapsed > 180) {
                timer->stop();
                timer->deleteLater();
                status_->setText("本机 Tela 启动超时，请查看 out/h3-workbench-server.err.log");
            }
        });
        timer->start();
    });
}

void H3Workbench::openView() {
    const QString profileDir = QDir(store_.root()).filePath("webview/h3-workbench");
    QDir().mkpath(profileDir);
    if (placeholder_) placeholder_->hide();
    if (view_) {
        view_->show();
        view_->navigate(studioUrl_);
        return;
    }
    view_ = new View(this);
    auto *layout = qobject_cast<QVBoxLayout *>(this->layout());
    if (layout) layout->addWidget(view_, 1);
    view_->open(studioUrl_, profileDir, [this](const QString &error) {
        status_->setText(error);
    });
}
