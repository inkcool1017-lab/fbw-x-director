#include "agent-workbench.h"
#include "cloud.h"
#include <QtWidgets>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTcpServer>
#include <QUrlQuery>
#include <windows.h>
#include <wrl.h>
#include <WebView2.h>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {
constexpr int maxBody = 5 * 1024 * 1024;
QString uuid() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
int preferredWorkspacePort(const QString &fileName, int previousPort) {
    int port = previousPort;
    if (port < 0) {
        QFile file(fileName);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 8) return 0;
        bool valid = false;
        port = file.readAll().trimmed().toInt(&valid);
        if (!valid) return 0;
    }
    if (port < 1024 || port > 65535) return 0;
    QTcpServer probe;
    return probe.listen(QHostAddress::LocalHost, quint16(port)) ? port : 0;
}
void rememberWorkspacePort(const QString &fileName, int port) {
    QSaveFile file(fileName);
    if (!file.open(QIODevice::WriteOnly)) return;
    const QByteArray value = QByteArray::number(port);
    if (file.write(value) == value.size()) file.commit();
}
bool sameOrigin(const QUrl &a, const QUrl &b) {
    return a.scheme() == "http" && a.host() == "127.0.0.1" && a.userInfo().isEmpty() &&
           a.port() > 0 && a.port() == b.port() && b.host() == a.host() && b.scheme() == a.scheme();
}
class EmbeddedView final : public QWidget {
public:
    using Error = std::function<void(const QString &)>;
    explicit EmbeddedView(QWidget *parent) : QWidget(parent) {
        setAttribute(Qt::WA_NativeWindow);
        setFocusPolicy(Qt::StrongFocus);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    ~EmbeddedView() override { if (controller_) controller_->Close(); }
    std::function<void(const QString &)> productAction;
    void openModels() {
        if (browser_) browser_->ExecuteScript(L"window.dispatchEvent(new CustomEvent('fbwx:open',{detail:{page:'models'}}))",nullptr);
    }
    bool reconnect(const QUrl &url) {
        currentUrl_ = url;
        return !browser_ || SUCCEEDED(browser_->Navigate(url.toString(QUrl::FullyEncoded).toStdWString().c_str()));
    }
    void open(const QUrl &url, const QString &profile, Error error) {
        currentUrl_ = url;
        QPointer<EmbeddedView> self(this);
        const auto ready = Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [self, error](HRESULT hr, ICoreWebView2Environment *environment) -> HRESULT {
                if (!self) return S_OK;
                if (FAILED(hr) || !environment) { error("无法初始化 Microsoft Edge WebView2 运行时。"); return S_OK; }
                const auto created = Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                    [self, error](HRESULT result, ICoreWebView2Controller *controller) -> HRESULT {
                        if (!self) return S_OK;
                        if (FAILED(result) || !controller) {
                            error(QString("工作区视图启动失败（%1）。").arg(quint32(result),8,16,QLatin1Char('0')));
                            return S_OK;
                        }
                        self->controller_ = controller;
                        if (FAILED(controller->get_CoreWebView2(&self->browser_))) { error("工作区视图不可用。"); return S_OK; }
                        auto *web = self->browser_.Get();
                        EventRegistrationToken token{};
                        if (Access::offlineTest() && qApp->arguments().contains("--agent-surface")) {
                            auto probe = new QTimer(self);
                            probe->setInterval(300);
                            QObject::connect(probe, &QTimer::timeout, self, [self, probe] {
                                if (!self || !self->browser_) return;
                                self->browser_->ExecuteScript(
                                    LR"JS((()=>{
                                        if(!document.querySelector('textarea,[contenteditable=true]') || !document.querySelector('.fbw-home')) return false;
                                        if(!document.querySelector('dialog[open]')) {window.dispatchEvent(new CustomEvent('fbwx:open',{detail:{page:'settings'}}));return false;}
                                        const settings=document.querySelector('dialog[open]');
                                        return settings.textContent.includes('管理 FBW-X 账号') && settings.textContent.includes('任务模型偏好') && Boolean(window.chrome?.webview);
                                    })())JS",
                                    Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                                    [self, probe](HRESULT result, LPCWSTR value) -> HRESULT {
                                        if (self && SUCCEEDED(result) && QString::fromWCharArray(value) == "true") {
                                            self->setProperty("surfaceVerified", true);
                                            probe->stop();
                                        }
                                        return S_OK;
                                    }).Get());
                            });
                            probe->start();
                        }
                        web->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
                            [self](ICoreWebView2 *, ICoreWebView2NavigationStartingEventArgs *args) -> HRESULT {
                                LPWSTR raw = nullptr;
                                args->get_Uri(&raw);
                                const QUrl target(QString::fromWCharArray(raw));
                                CoTaskMemFree(raw);
                                if (!self || !sameOrigin(target, self->currentUrl_)) args->put_Cancel(TRUE);
                                return S_OK;
                            }).Get(), &token);
                        web->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                            [](ICoreWebView2 *, ICoreWebView2NewWindowRequestedEventArgs *args) -> HRESULT {
                                args->put_Handled(TRUE);
                                BOOL user = FALSE; args->get_IsUserInitiated(&user);
                                LPWSTR raw = nullptr; args->get_Uri(&raw);
                                const QUrl target(QString::fromWCharArray(raw)); CoTaskMemFree(raw);
                                if (user && target.scheme() == "https" && target.userInfo().isEmpty())
                                    QDesktopServices::openUrl(target);
                                return S_OK;
                            }).Get(), &token);
                        web->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                            [self](ICoreWebView2 *,ICoreWebView2WebMessageReceivedEventArgs *args)->HRESULT {
                                LPWSTR origin=nullptr, raw=nullptr;
                                if (FAILED(args->get_Source(&origin))) return S_OK;
                                const QUrl from(QString::fromWCharArray(origin)); CoTaskMemFree(origin);
                                if (!self || !sameOrigin(from,self->currentUrl_) || from.path()!="/" || FAILED(args->TryGetWebMessageAsString(&raw))) return S_OK;
                                const QString action=QString::fromWCharArray(raw); CoTaskMemFree(raw);
                                if ((action=="account" || action=="director" || action=="theme-dark" || action=="theme-light") && self->productAction)
                                    QTimer::singleShot(0,self,[self,action]{if(self && self->productAction) self->productAction(action);});
                                return S_OK;
                            }).Get(), &token);
                        web->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
                            [self, error](ICoreWebView2 *, ICoreWebView2NavigationCompletedEventArgs *args) -> HRESULT {
                                BOOL ok = FALSE; args->get_IsSuccess(&ok);
                                COREWEBVIEW2_WEB_ERROR_STATUS status{};
                                args->get_WebErrorStatus(&status);
                                if (!ok && self && status!=COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED)
                                    error("工作区页面加载失败，请重新打开。");
                                return S_OK;
                            }).Get(), &token);
                        self->updateBounds();
                        controller->put_IsVisible(self->isVisible());
                        if (!self->reconnect(self->currentUrl_))
                            error("工作区页面无法打开。");
                        return S_OK;
                    });
                if (FAILED(environment->CreateCoreWebView2Controller(reinterpret_cast<HWND>(self->winId()), created.Get())))
                    error("工作区视图无法创建。");
                return S_OK;
            });
        if (FAILED(CreateCoreWebView2EnvironmentWithOptions(nullptr, QDir::toNativeSeparators(profile).toStdWString().c_str(), nullptr, ready.Get())))
            error("工作区需要 Microsoft Edge WebView2 运行时。");
    }
protected:
    void resizeEvent(QResizeEvent *e) override { QWidget::resizeEvent(e); updateBounds(); }
    void showEvent(QShowEvent *e) override { QWidget::showEvent(e); if (controller_) { updateBounds(); controller_->put_IsVisible(TRUE); } }
    void hideEvent(QHideEvent *e) override { if (controller_) controller_->put_IsVisible(FALSE); QWidget::hideEvent(e); }
    void focusInEvent(QFocusEvent *e) override {
        QWidget::focusInEvent(e);
        if (controller_) controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }
private:
    QUrl currentUrl_;
    void updateBounds() {
        if (!controller_) return;
        RECT bounds{}; GetClientRect(reinterpret_cast<HWND>(winId()), &bounds);
        controller_->put_Bounds(bounds);
    }
    ComPtr<ICoreWebView2Controller> controller_;
    ComPtr<ICoreWebView2> browser_;
};
}

struct AgentWorkbench::State {
    AgentWorkbench &widget;
    CloudSession &cloud;
    QString installation, dataRoot, owner;
    QVBoxLayout *layout;
    QLabel *message;
    QPushButton *retry;
    EmbeddedView *view = nullptr;
    QObject *run = nullptr;
    QProcess *host = nullptr;
    HANDLE job = nullptr;
    int inFlight = 0;
    int recoveryAttempts = 0;
    std::function<void(const QString &)> productAction;

    void stop(bool keepView = false) {
        if (host) host->disconnect();
        if (view && !keepView) { delete view; view = nullptr; }
        if (job) { CloseHandle(job); job = nullptr; }
        if (host) {
            if (host->state() != QProcess::NotRunning) { host->kill(); host->waitForFinished(1500); }
            host = nullptr;
        }
        delete run; run = nullptr;
        inFlight = 0;
    }
    void failure(const QString &text) {
        message->setText(text); message->show(); retry->show();
        if (view) view->hide();
    }
    void accept(QLocalSocket *socket) {
        socket->setReadBufferSize(maxBody + 256);
        auto buffer = std::make_shared<QByteArray>();
        QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        auto timer = new QTimer(socket);
        timer->setSingleShot(true);
        QObject::connect(timer, &QTimer::timeout, socket, &QLocalSocket::abort);
        timer->start(15000);
        const auto read = [this, socket, timer, buffer] {
            if (socket->property("submitted").toBool()) return;
            *buffer += socket->readAll();
            const int split = int(buffer->indexOf('\n'));
            if (split < 0) { if (buffer->size() > 160) socket->abort(); return; }
            const auto header = QJsonDocument::fromJson(buffer->left(split)).object();
            const int size = header["size"].toInt(-1);
            const auto id = header["id"].toString();
            if (split > 160 || QUuid(id).isNull() || size < 2 || size > maxBody || buffer->size() > split + size + 1) {
                socket->abort(); return;
            }
            if (buffer->size() != split + size + 1) return;
            socket->setProperty("submitted", true); timer->stop();
            if (cloud.accountScope() != owner) { socket->write("401\n{}"); socket->disconnectFromServer(); return; }
            QNetworkReply *response = nullptr;
            try {
                if (cloud.isLocalMode()) throw Failure("本地模式不提供共享代理服务，导演对话走模型线路");
                response = cloud.streamAgentMessage(buffer->mid(split + 1), id.toLatin1());
            }
            catch (...) { socket->write("503\n{}"); socket->disconnectFromServer(); return; }
            buffer->clear(); ++inFlight;
            QObject::connect(response, &QObject::destroyed, run, [this] { --inFlight; });
            QObject::connect(socket, &QObject::destroyed, response, [response] {
                if (!response->isFinished()) response->abort();
                response->deleteLater();
            });
            const auto pump = [socket, response] {
                if (socket->state() != QLocalSocket::ConnectedState) return;
                int code = response->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (!code && !response->isFinished()) return;
                if (!socket->property("hasStatus").toBool()) {
                    if (!code) code = 503;
                    const bool stream = response->header(QNetworkRequest::ContentTypeHeader).toString().startsWith("text/event-stream");
                    if (code == 200 && !stream) code = 502;
                    socket->write(QByteArray::number(code) + '\n'); socket->setProperty("hasStatus", true);
                    socket->setProperty("stream", code == 200);
                }
                if (socket->property("stream").toBool()) {
                    while (socket->bytesToWrite() < 262144 && response->bytesAvailable() > 0)
                        socket->write(response->read(65536));
                } else {
                    response->readAll();
                    if (response->isFinished() && !socket->property("sentError").toBool()) {
                        socket->setProperty("sentError", true);
                        socket->write(R"({"type":"error","error":{"type":"api_error","message":"共享 Claude 服务未完成本次请求，请检查账户与服务状态。"}})");
                    }
                }
                if (response->isFinished() && !response->bytesAvailable()) socket->disconnectFromServer();
            };
            QObject::connect(response, &QNetworkReply::readyRead, socket, pump);
            QObject::connect(response, &QNetworkReply::finished, socket, pump);
            QObject::connect(socket, &QLocalSocket::bytesWritten, response, pump);
            pump();
        };
        QObject::connect(socket, &QLocalSocket::readyRead, socket, read);
        read();
    }

    void start(int previousPort = -1, bool recovering = false) {
        stop(recovering);
        if (!recovering) recoveryAttempts = 0;
        if (owner.isEmpty()) { failure("登录后即可打开个人工作区。"); return; }
        const QString scope = QString::fromLatin1(QCryptographicHash::hash(owner.toUtf8(), QCryptographicHash::Sha256).toHex());
        const QDir home(QDir(dataRoot).filePath("agent/" + scope));
        const QString portFile = home.filePath("workspace-port");
        const int requestedPort = preferredWorkspacePort(portFile, previousPort);
        const QDir runtime(installation);
        const QString node = runtime.absoluteFilePath("node.exe");
        const QString cli = runtime.absoluteFilePath("node_modules/@deepseek-ai/dsh/lib/bin.js");
        if (!QFileInfo::exists(node) || !QFileInfo::exists(cli)) { failure("此安装缺少通用 Agent 运行组件，请修复安装。"); return; }
        message->setText(recovering ? "正在恢复工作区和会话记录…" : "正在打开工作区…"); message->show(); retry->hide();
        run = new QObject(&widget);
        auto pipe = new QLocalServer(run);
        pipe->setSocketOptions(QLocalServer::UserAccessOption);
        if (!home.mkpath("workspace") || !home.mkpath("skills") || !pipe->listen("fbwx-agent-" + uuid())) {
            failure("无法建立账号工作区，请检查本机数据目录。"); return;
        }
        QObject::connect(pipe, &QLocalServer::newConnection, run, [this, pipe] {
            while (auto *socket = pipe->nextPendingConnection()) accept(socket);
        });
        const QString preload = home.filePath("agent-model.cjs");
        const QString config = home.filePath("agent-profile.json");
        const QString uiEntry = QUrl::fromLocalFile(home.filePath("agent-ui/index.mjs")).toString(QUrl::FullyEncoded);
        const Object model{{"id","claude-sonnet-5-5"}, {"input",Array{"text","image"}}, {"maxTokens",8192}, {"contextWindow",200000}};
        const Object provider{{"api","anthropic-messages"}, {"baseURL","https://fbwx-agent.invalid"}, {"apiKeyEnv","FBWX_AGENT_TRANSPORT"}, {"models",Array{model}}};
        Array profile{
            Object{{"id","llm-pi-ai"},{"config",Object{{"providers",Object{{"fbwx-claude",provider}}}}}},
            Object{{"id","agent-default-model"},{"config",Object{{"provider","fbwx-claude"},{"model","claude-sonnet-5-5"}}}},
            Object{{"insert",Array{Object{{"id","fbwx-workbench"},{"name",uiEntry}}}}},
            Object{{"id","session-query-sqlite"},{"config",Object{{"path",home.filePath("session-search.sqlite")},{"openAt","first-search"}}}}
        };
        for (const auto &entry : QJsonDocument::fromJson(readBytes(":/director-runtime/agent-ui/profile.json")).array()) profile.append(entry);
        try {
            if (!home.mkpath("agent-ui")) throw Failure("工作区组件目录不可用");
            if (!home.mkpath("skills/skills/fbwx-delivery")) throw Failure("本地技能目录不可用");
            const QString deliverySkill=home.filePath("skills/skills/fbwx-delivery/SKILL.md");
            QFile installedSkill(deliverySkill);
            bool updateSkill = !installedSkill.exists();
            if (!updateSkill && installedSkill.size() == 1040 && installedSkill.open(QIODevice::ReadOnly)) {
                // The unchanged delivery skill shipped in 0.12.3. Preserve any personal edits.
                updateSkill = QCryptographicHash::hash(installedSkill.readAll(), QCryptographicHash::Sha256).toHex() ==
                    "90057dcdfc82978989db3c2a83b65092dd4c61ec15deb30866c80695420ac18e";
                installedSkill.close();
            }
            if (updateSkill)
                writeBytes(deliverySkill,readBytes(":/director-runtime/agent-ui/skills/fbwx-delivery/SKILL.md"));
            if (!home.mkpath("skills/skills/fbwx-uncensored")) throw Failure("本机技能目录不可用");
            writeBytes(home.filePath("skills/skills/fbwx-uncensored/SKILL.md"),readBytes(":/director-runtime/agent-ui/skills/fbwx-uncensored/SKILL.md"));
            for (const QString file : {"package.json","index.mjs","client.js","model-catalog.json","workspace.mjs","workspace.css","deliveries.mjs"}) {
                const QString name = "agent-ui/" + file;
                writeBytes(home.filePath(name), readBytes(":/director-runtime/" + name));
            }
            writeBytes(preload, readBytes(":/director-runtime/agent-model.cjs"));
            writeBytes(config, json(profile));
        }
        catch (...) { failure("无法写入工作区运行配置。"); return; }
        auto process = host = new QProcess(run);
        QProcessEnvironment env;
        const auto system = QProcessEnvironment::systemEnvironment();
        for (auto name : {"SystemRoot","WINDIR","SystemDrive","ProgramData","ProgramFiles","ProgramFiles(x86)","USERNAME",
                          "USERPROFILE","APPDATA","LOCALAPPDATA","TEMP","TMP","ComSpec","PATH","PATHEXT","LANG"})
            if (system.contains(name)) env.insert(name, system.value(name));
        env.insert("DSH_HOME", home.absolutePath()); env.insert("DSH_AGENTS_HOME", home.filePath("skills"));
        env.insert("FBW_AGENT_PIPE", pipe->fullServerName()); env.insert("FBWX_AGENT_TRANSPORT","native-account-channel");
        process->setProcessEnvironment(env);
        process->setWorkingDirectory(home.filePath("workspace"));
        process->setStandardErrorFile(QProcess::nullDevice());
        job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
        limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limit, sizeof(limit))) {
            failure("工作区进程管理器未启动。"); return;
        }
        QObject::connect(process, &QProcess::started, run, [this, process] {
            HANDLE child = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(process->processId()));
            const bool assigned = child && AssignProcessToJobObject(job, child);
            if (child) CloseHandle(child);
            if (!assigned) { process->kill(); failure("无法管理工作区进程，请重新打开。"); }
        });
        QObject::connect(process, &QProcess::readyReadStandardOutput, run, [this, process, home, portFile] {
            while (process->canReadLine()) {
                auto line = process->readLine().trimmed();
                if (process->property("workspacePort").isValid() || !line.startsWith("dsh web: ")) continue;
                const auto url = QUrl::fromEncoded(line.mid(9), QUrl::StrictMode);
                if (!sameOrigin(url, url) || url.path() != "/" || QUrlQuery(url).queryItemValue("token").isEmpty()) continue;
                process->setProperty("workspacePort",url.port());
                rememberWorkspacePort(portFile,url.port());
                QTimer::singleShot(90000,run,[this] { if(host && host->state()==QProcess::Running) recoveryAttempts=0; });
                message->hide(); retry->hide();
                if (view) {
                    view->show();
                    if (!view->reconnect(url)) failure("工作区页面恢复失败，可以重新打开。");
                    continue;
                }
                view = new EmbeddedView(&widget);
                view->productAction=productAction;
                layout->addWidget(view, 1); view->show();
                view->open(url, home.filePath("browser"), [this](const QString &text) { failure(text); });
            }
        });
        QObject::connect(process, &QProcess::errorOccurred, run, [this](QProcess::ProcessError error) {
            if(error==QProcess::FailedToStart) failure("工作区运行组件启动失败，可以重新打开。");
        });
        QObject::connect(process, &QProcess::finished, run, [this,process] {
            if(recoveryAttempts>=3) {
                failure("工作区连续退出，会话已保存在本机。可以重新打开工作区。"); return;
            }
            const int port=process->property("workspacePort").toInt();
            if(view) view->hide();
            message->setText("工作区进程已退出，正在恢复原会话…"); message->show(); retry->hide();
            const int delay=400*(1<<recoveryAttempts++);
            QTimer::singleShot(delay,run,[this,port] { start(port,true); });
        });
        QTimer::singleShot(60000, run, [this,process] { if (!process->property("workspacePort").isValid() && process->state()==QProcess::Running) failure("工作区启动超时，可以重新打开。"); });
        process->start(node, {"--expose-internals","--require",preload,cli,"--profile","web","--patch",config,
                              "--no-open","--host","127.0.0.1","--port",QString::number(requestedPort)});
    }
};

AgentWorkbench::AgentWorkbench(const QString &installation, const QString &dataRoot, CloudSession &cloud,
                               const std::function<void()> &director, const std::function<void()> &account, QWidget *parent)
    : QWidget(parent), state_(new State{*this, cloud, installation, dataRoot, {}, new QVBoxLayout(this),
                                        new QLabel(this), new QPushButton("重新打开工作区", this)}) {
    setObjectName("agentWorkbench");
    auto &state = *state_;
    state.layout->setContentsMargins(0,0,0,0); state.layout->setSpacing(0);
    auto header = new QFrame(this); header->setObjectName("workspaceHeader");
    header->setFixedHeight(56);
    auto bar = new QHBoxLayout(header); bar->setContentsMargins(18,10,156,10);
    auto brand = new QLabel("FBW–X",header); brand->setObjectName("workspaceBrand"); bar->addWidget(brand);
    bar->addSpacing(12); bar->addWidget(new QLabel("Agent 工作区",header)); bar->addStretch();
    auto models = new QPushButton("模型库",header); bar->addWidget(models);
    connect(models,&QPushButton::clicked,this,[this] {
        if (state_->view) state_->view->openModels();
        else state_->message->setText("工作区就绪后可选择任务模型。");
    });
    const auto setAppearance=[header](bool dark) {
        header->setStyleSheet(dark?QStringLiteral(
            "QFrame#workspaceHeader {background:#0F1117;border:0;border-bottom:1px solid #1E2230;}"
            "QLabel {background:transparent;color:#F5F4F0;} QFrame#workspaceHeader QPushButton {color:#CFD3E2;background:#161A25;border:1px solid #292F41;border-radius:8px;padding:5px 12px;}"
            "QFrame#workspaceHeader QPushButton:hover {background:#202536;color:#FFFFFF;} QFrame#workspaceHeader QPushButton:focus {border-color:#8B6DFF;}"):QString());
    };
    setAppearance(true);
    state.productAction=[director,account,setAppearance](const QString &action){
        if (action=="account") account();
        else if (action=="director") director();
        else setAppearance(action=="theme-dark");
    };
    auto film = new QPushButton("导演台",header); film->setObjectName("agentDirectorEntry"); bar->addWidget(film);
    auto identity = new QPushButton("账号",header); bar->addWidget(identity);
    connect(film,&QPushButton::clicked,this,director); connect(identity,&QPushButton::clicked,this,account);
    state.layout->addWidget(header); state.message->setAlignment(Qt::AlignCenter);
    state.layout->addWidget(state.message,1); state.layout->addWidget(state.retry,0,Qt::AlignHCenter);
    state.retry->hide(); connect(state.retry,&QPushButton::clicked,this,[this] { state_->start(); });
}
AgentWorkbench::~AgentWorkbench() { state_->stop(); }
void AgentWorkbench::activate(const QString &owner) {
    if (!owner.isEmpty() && state_->owner == owner && state_->host && state_->host->state() != QProcess::NotRunning) return;
    state_->owner = owner; state_->start();
}
void AgentWorkbench::reset() { state_->stop(); state_->owner.clear(); }
bool AgentWorkbench::modelBusy() const { return state_->inFlight > 0; }
bool AgentWorkbench::hostRunning() const { return state_->host && state_->host->state() == QProcess::Running; }
