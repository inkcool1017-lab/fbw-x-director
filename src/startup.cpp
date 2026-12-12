#include "startup.h"
#include "license.h"
#include "local-production-grant.h"

StartupLogin::StartupLogin(Store &store, CloudSession &cloud, QWidget *parent)
    : QWidget(parent), store_(store), cloud_(cloud) {
    setObjectName("startupLogin");
    setStyleSheet(R"(
        QWidget#startupLogin { background:#15171D; color:#E8E7E3; border:1px solid #262A34; border-radius:14px; }
        QWidget#startupLogin QLabel { background:transparent; color:#A7AAB5; border:0; }
        QWidget#startupLogin QLabel#startupTitle { font-size:29px; font-weight:600; color:#EDECE8; }
        QWidget#startupLogin QLabel#startupPrompt { font-size:13px; color:#8F93A0; }
        QWidget#startupLogin QLineEdit { background:#171A21; border:1px solid #2A2E38; border-radius:8px;
            padding:10px 12px; font-size:14px; color:#EDECE8; min-height:22px; }
        QWidget#startupLogin QLineEdit:focus { border:1px solid #8C6BFF; }
        QWidget#startupLogin QPushButton { background:transparent; border:0; border-radius:8px;
            padding:8px 6px; color:#8F93A0; font-size:13px; min-height:20px; }
        QWidget#startupLogin QPushButton:hover { color:#EDECE8; }
        QWidget#startupLogin QPushButton:checked { color:#D9CEFF; border-bottom:2px solid #8C6BFF; border-radius:0; }
        QWidget#startupLogin QPushButton#startupSubmit { background:#8C6BFF; color:#FFFFFF; border-radius:9px;
            padding:12px 17px; min-height:24px; font-size:14px; font-weight:600; }
        QWidget#startupLogin QPushButton#startupSubmit:hover { background:#9F84FF; }
        QWidget#startupLogin QPushButton#startupSubmit:disabled { background:#3A2F63; color:#A7AAB5; }
        QWidget#startupLogin QPushButton#startupDeveloper { font-size:11px; color:#767A87; }
        QWidget#startupLogin QLabel#startupStatus { font-size:12px; color:#A7AAB5; }
    )");
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(32, 22, 32, 20);
    layout->setSpacing(8);
    auto title = new QLabel("进入导演台");
    title->setObjectName("startupTitle");
    layout->addWidget(title);
    auto prompt = new QLabel("使用授权码或账号进入导演台");
    prompt->setWordWrap(true);
    prompt->setObjectName("startupPrompt");
    layout->addWidget(prompt);
    auto tabs = new QHBoxLayout;
    auto group = new QButtonGroup(this);
    for (int index = 0; index < 2; ++index) {
        auto button = new QPushButton(index == 0 ? "授权码" : "账号登录");
        button->setCheckable(true);
        button->setChecked(index == 0);
        button->setObjectName(index == 0 ? "startupCodeTab" : "startupAccountTab");
        group->addButton(button, index);
        tabs->addWidget(button);
    }
    tabs->addStretch();
    auto support = new QPushButton("问题报告");
    support->setObjectName("startupSupportEntry");
    tabs->addWidget(support);
    connect(support, &QPushButton::clicked, this, &StartupLogin::supportRequested);
    auto updates = new QPushButton("检查更新");
    updates->setObjectName("startupUpdateEntry");
    tabs->addWidget(updates);
    connect(updates, &QPushButton::clicked, this, &StartupLogin::updateRequested);
    tabs->setSpacing(26);
    layout->addLayout(tabs);
    pages_ = new QStackedWidget;
    pages_->setObjectName("startupLoginPages");
    code_ = new QLineEdit;
    code_->setObjectName("startupLicenseCode");
    code_->setPlaceholderText("输入导演台发行的授权码");
    code_->setEchoMode(QLineEdit::Password);
    code_->setMaxLength(8192);
    code_->setAccessibleName("导演台授权码");
    auto licensePage = new QWidget;
    auto licenseLayout = new QVBoxLayout(licensePage);
    licenseLayout->setContentsMargins(0, 3, 0, 0);
    licenseLayout->addWidget(code_);
    auto grantFile = new QPushButton("选择本机制作授权文件");
    grantFile->setObjectName("startupProductionGrant");
    licenseLayout->addWidget(grantFile, 0, Qt::AlignLeft);
    connect(grantFile, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, "选择本机制作授权文件", {}, "本机制作授权 (*.fbwgrant)");
        if (path.isEmpty()) return;
        productionGrantPath_ = path;
        status_->setText("已选择制作授权文件，完成账号和授权码绑定后自动启用");
    });
    licenseLayout->addStretch();
    pages_->addWidget(licensePage);
    auto accountPage = new QWidget;
    auto accountLayout = new QVBoxLayout(accountPage);
    accountLayout->setContentsMargins(0, 3, 0, 0);
    accountLayout->setSpacing(5);
    user_ = new QLineEdit;
    user_->setObjectName("startupAccount");
    user_->setPlaceholderText("账号 / 邮箱");
    user_->setAccessibleName("FBW-X 账号");
    user_->setMaxLength(64);
    password_ = new QLineEdit;
    password_->setObjectName("startupPassword");
    password_->setPlaceholderText("密码");
    password_->setEchoMode(QLineEdit::Password);
    password_->setMaxLength(256);
    password_->setAccessibleName("账号密码");
    confirmation_ = new QLineEdit;
    confirmation_->setObjectName("startupPasswordConfirmation");
    confirmation_->setPlaceholderText("再次输入密码");
    confirmation_->setEchoMode(QLineEdit::Password);
    confirmation_->setMaxLength(256);
    confirmation_->setAccessibleName("确认注册密码");
    confirmation_->hide();
    registrationToggle_ = new QPushButton("注册账号");
    registrationToggle_->setObjectName("startupRegistrationToggle");
    registrationToggle_->setAccessibleName("注册账号或返回账号登录");
    accountLayout->addWidget(user_);
    accountLayout->addWidget(password_);
    accountLayout->addWidget(confirmation_);
    accountLayout->addWidget(registrationToggle_, 0, Qt::AlignLeft);
    pages_->addWidget(accountPage);
    pages_->setFixedHeight(156);
    layout->addWidget(pages_);
    status_ = new QLabel;
    status_->setObjectName("startupStatus");
    status_->setWordWrap(true);
    status_->setMinimumHeight(30);
    status_->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    layout->addWidget(status_);
    connect(status_, &QLabel::linkActivated, this, [this](const QString &action) {
        if (action != "retry-session" || busy_ || authenticated_) return;
        restoreAttempted_ = false;
        restoreSession();
    });
    submit_ = new QPushButton("验证并进入  ↗");
    submit_->setObjectName("startupSubmit");
    layout->addWidget(submit_);
    if (Access::developmentBuild()) {
        auto developer = new QPushButton("以开发版身份进入");
        developer->setObjectName("startupDeveloper");
        layout->addWidget(developer, 0, Qt::AlignRight);
        connect(developer, &QPushButton::clicked, this, [this] {
            if (!busy_ && !authenticated_) { authenticated_ = true; emit authenticated(); }
        });
    }
    connect(group, &QButtonGroup::idClicked, this, [this](int index) {
        setRegistrationMode(false);
        pages_->setCurrentIndex(index);
        status_->clear();
        submit_->setText(index == 0 ? "验证并绑定账号  ↗" : pendingLicense_.isEmpty() ? "登录并进入  ↗" : "登录并绑定  ↗");
        if (index == 1 && cloud_.signedIn()) status_->setText("已登录 · " + cloud_.account()["display_name"].toString());
        (index == 0 ? code_ : user_)->setFocus(Qt::OtherFocusReason);
    });
    connect(registrationToggle_, &QPushButton::clicked, this, [this] {
        if (!busy_ && !authenticated_) {
            setRegistrationMode(!registering_);
            user_->setFocus(Qt::OtherFocusReason);
        }
    });
    connect(&cloud_, &CloudSession::identityChanged, this, [this] {
        if (pages_->currentIndex() == 1 && !busy_ && user_->text().isEmpty() && password_->text().isEmpty() && cloud_.signedIn())
            status_->setText("已登录 · " + cloud_.account()["display_name"].toString());
    });
    connect(submit_, &QPushButton::clicked, this, &StartupLogin::submit);
    for (auto field : {code_, user_, password_, confirmation_}) connect(field, &QLineEdit::returnPressed, this, &StartupLogin::submit);
    const auto savedCode = store_.setting("desktop-license")["code"].toString();
    if (!savedCode.isEmpty()) {
        try {
            const auto identity = DirectorLicense::verify(savedCode);
            code_->setText(savedCode);
            if (store_.setting("desktop-license")["binding"].toObject().isEmpty()) pendingLicense_ = savedCode;
            status_->setText("欢迎回来，" + identity["display_name"].toString());
            submit_->setText("进入导演台  ↗");
        } catch (const Failure &) { status_->setText("请验证当前有效的授权码或账号"); }
    }
    opacity_ = new QGraphicsOpacityEffect(this);
    opacity_->setOpacity(0);
    setGraphicsEffect(opacity_);
    hide();
}
void StartupLogin::paintEvent(QPaintEvent *) {
    QStyleOption option;
    option.initFrom(this);
    QPainter painter(this);
    style()->drawPrimitive(QStyle::PE_Widget, &option, &painter, this);
}
void StartupLogin::setRegistrationMode(bool registering) {
    registering_ = registering;
    findChild<QLabel *>("startupPrompt")->setText(registering && pendingLicense_.isEmpty()
        ? "注册后可建立项目。首次使用在线制作时，请绑定随产品提供的授权码。"
        : "使用授权码或账号进入导演台");
    confirmation_->clear();
    confirmation_->setVisible(registering);
    user_->setPlaceholderText(registering ? "账号 / 邮箱（3–64 位）" : "账号 / 邮箱");
    password_->setPlaceholderText(registering ? "设置密码（至少 12 位）" : "密码");
    registrationToggle_->setText(registering ? "已有账号，返回登录" : "注册账号");
    if (auto developer = findChild<QPushButton *>("startupDeveloper")) developer->setVisible(!registering);
    findChild<QPushButton *>("startupAccountTab")->setText(registering ? "注册账号" : "账号登录");
    pages_->setFixedHeight(registering ? 208 : 156);
    const auto action = registering ? QString("注册") : QString("登录");
    submit_->setText(action + (pendingLicense_.isEmpty() ? "并进入  ↗" : "并绑定  ↗"));
    update();
}
void StartupLogin::setReveal(double opacity) {
    const bool arriving = opacity >= .999 && opacity_->opacity() < .999;
    opacity_->setOpacity(qBound(0., opacity, 1.));
    setVisible(opacity > .001);
    setEnabled(opacity >= .999 && !busy_);
    if (arriving && !busy_) (pages_->currentIndex() == 0 ? code_ : user_)->setFocus(Qt::OtherFocusReason);
    if (arriving && !restoreAttempted_) QTimer::singleShot(0, this, &StartupLogin::restoreSession);
}
void StartupLogin::restoreSession() {
    if (restoreAttempted_ || busy_ || authenticated_) return;
    restoreAttempted_ = true;
    const auto saved = store_.setting("canvas-session");
    if (saved["cookies"].toString().isEmpty()) return;
    busy_ = true;
    setEnabled(false);
    status_->setText("正在恢复账号会话…");
    verifySavedSession(saved["identity_epoch"].toString(), false);
}
void StartupLogin::verifySavedSession(const QString &epoch, bool retried) {
    const auto saved = store_.setting("canvas-session");
    if (saved["identity_epoch"] != epoch || saved["cookies"].toString().isEmpty()) {
        busy_ = false;
        setEnabled(true);
        status_->setText("账号会话已更新，请使用当前账号进入");
        return;
    }
    cloud_.refresh(this, [this, epoch, retried](QJsonValue, QString error, int httpStatus) {
        if (!retried && !error.isEmpty() && (httpStatus == 0 || httpStatus == 408 || httpStatus == 429 || httpStatus >= 500) &&
            store_.setting("canvas-session")["identity_epoch"] == epoch) {
            status_->setText("暂未收到账号回执，正在重新核对原会话…");
            QTimer::singleShot(750, this, [this, epoch] { verifySavedSession(epoch, true); });
            return;
        }
        busy_ = false;
        setEnabled(true);
        if (error.isEmpty() && cloud_.signedIn()) acceptAccount();
        else if (httpStatus == 401) status_->setText("账号会话已失效，请重新登录");
        else if (store_.setting("canvas-session")["cookies"].toString().isEmpty()) status_->setText("请使用当前账号进入");
        else status_->setText("暂时无法验证账号，已保留会话。<a href=\"retry-session\">重试会话</a>");
    });
}
void StartupLogin::acceptAccount() {
    if (authenticated_) return;
    if (pendingLicense_.isEmpty()) {
        enterAccount("登录成功");
        return;
    }
    busy_ = true;
    setEnabled(false);
    status_->setText("正在核对账号的授权状态…");
    cloud_.bindLicense(pendingLicense_, this, [this](QJsonValue, QString error, int status) {
        busy_ = false;
        setEnabled(true);
        if (error.isEmpty()) {
            pendingLicense_.clear();
            enterAccount("绑定成功");
        } else {
            if (status == 401) {
                pages_->setCurrentIndex(1);
                findChild<QPushButton *>("startupAccountTab")->setChecked(true);
            }
            status_->setText(error);
        }
    });
}
void StartupLogin::enterAccount(const QString &status) {
    const auto bundled = QDir(QCoreApplication::applicationDirPath()).filePath("local-config/first-run.fbwgrant");
    const auto requested = productionGrantPath_;
    const auto path = requested.isEmpty() ? bundled : requested;
    QString notification;
    if (!requested.isEmpty() || (QFileInfo::exists(bundled) && store_.setting("desktop-license")["binding"].isObject())) {
        try {
            LocalProductionGrant::activate(store_, path);
            notification = "本机制作授权已启用";
        } catch (const std::exception &error) {
            notification = "本机制作授权未启用 · " + Access::publicText(QString::fromUtf8(error.what()));
        }
    }
    authenticated_ = true;
    status_->setText(status);
    emit authenticated();
    if (!notification.isEmpty()) emit productionGrantChanged(notification);
}
void StartupLogin::submit() {
    if (busy_ || authenticated_ || !isEnabled()) return;
    if (pages_->currentIndex() == 0) {
        pendingLicense_.clear();
        try {
            const auto identity = DirectorLicense::verify(code_->text());
            pendingLicense_ = code_->text().trimmed();
            const auto previous = store_.setting("desktop-license");
            auto saved = Object{{"code", pendingLicense_}, {"identity", identity}};
            if (previous["code"] == pendingLicense_) saved["binding"] = previous["binding"];
            store_.setSetting("desktop-license", saved);
            if (cloud_.signedIn()) acceptAccount();
            else {
                setRegistrationMode(false);
                pages_->setCurrentIndex(1);
                findChild<QPushButton *>("startupAccountTab")->setChecked(true);
                submit_->setText("登录并绑定  ↗");
                status_->setText("授权码验证成功，请登录或注册账号完成首次绑定");
                user_->setFocus();
            }
        } catch (const Failure &error) { status_->setText(QString::fromUtf8(error.what())); }
        return;
    }
    if (!registering_ && cloud_.signedIn() && user_->text().trimmed().isEmpty() && password_->text().isEmpty()) {
        acceptAccount();
        return;
    }
    if (user_->text().trimmed().isEmpty() || password_->text().isEmpty()) {
        status_->setText("请填写账号和密码");
        return;
    }
    if (registering_ && password_->text() != confirmation_->text()) {
        status_->setText("两次输入的密码不一致，请核对");
        confirmation_->setFocus();
        return;
    }
    busy_ = true;
    setEnabled(false);
    status_->setText(registering_ ? "正在创建账号…" : "正在验证账号…");
    const auto registering = registering_;
    auto finished = [this, registering](QJsonValue, QString error, int status) {
        busy_ = false;
        setEnabled(true);
        password_->clear();
        confirmation_->clear();
        if (error.isEmpty() && cloud_.signedIn()) {
            if (registering) setRegistrationMode(false);
            acceptAccount();
        } else {
            if (registering && error.contains("账号已创建")) setRegistrationMode(false);
            if (registering && (status == 0 || status >= 500) && !error.contains("账号已创建"))
                error += " 可返回登录，使用相同账号和密码核对注册结果。";
            status_->setText(error.isEmpty() ? "账号验证尚未完成，请重试" : error);
        }
    };
    if (registering) cloud_.registerAccount(user_->text().trimmed(), password_->text(), this, std::move(finished));
    else cloud_.login(user_->text().trimmed(), password_->text(), this, std::move(finished));
}
