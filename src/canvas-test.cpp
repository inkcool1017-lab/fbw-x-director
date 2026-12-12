#include "window.h"
#include "canvas-providers.h"
#include "frame.h"
#include "local-production-grant.h"
#include "unified-agent.h"
#include "production-overview.h"
#include <windows.h>
Window::~Window() {
    delete agentWorkbench_;
    agentWorkbench_ = nullptr;
    delete canvas_;
    canvas_ = nullptr;
    delete cloud_;
    cloud_ = nullptr;
}

void Window::renderCanvas() {
    if (!canvas_) {
        canvas_ = new CanvasWorkspace(store_, engine_, this);
        workAreaLayout_->insertWidget(workAreaLayout_->indexOf(scroll_) + 1, canvas_, 1);
        connect(canvas_, &CanvasWorkspace::accountRequested, this, &Window::account);
        connect(canvas_, &CanvasWorkspace::queueRequested, this, [this](const QString &type) {
            queueFilter_ = type;
            showStage(5);
        });
        connect(canvas_, &CanvasWorkspace::projectChanged, this, [this] {
            project_ = store_.get(project_["id"].toString());
            refreshProjects();
        });
        connect(canvas_, &CanvasWorkspace::projectOpened, this, [this](const QString &pid) {
            loadProject(pid);
            showStage(7);
        });
    }
    canvas_->openProject(project_["id"].toString());
    canvas_->show();
}
void Window::openCanvas(const QString &shot) {
    showStage(7);
    canvas_->openProject(project_["id"].toString(), shot);
}
void Window::account() {
    QString pending;
    if (!project_.value("id").toString().isEmpty()) {
        const auto pid = project_.value("id").toString();
        const auto job = ProductionOverview::latestDirectorJob(store_.jobs(pid), pid);
        const auto owner = store_.setting("canvas-session").value("account_id").toString();
        if (!owner.isEmpty() && job.value("protected_account_id") == owner && UnifiedAgent::needsAccountCheck(job))
            pending = job.value("id").toString();
    }
    showProjectAccount(pending);
}
void Window::showProjectAccount(const QString &jobId) {
    QDialog dialog(this);
    dialog.setWindowTitle("FBW-X 账号");
    dialog.resize(440, 320);
    auto layout = new QVBoxLayout(&dialog);
    auto title = new QLabel(cloud_->signedIn() ? "已登录 · " + cloud_->account()["display_name"].toString()
                                               : "使用现有FBW-X 账号登录");
    title->setStyleSheet("font-size:20px;font-weight:600;");
    layout->addWidget(title);
    auto note =
        new QLabel("账号用于身份与开发权限验证。项目、画布与素材保存在本机，会话凭据由 Windows 加密保存。");
    note->setWordWrap(true);
    layout->addWidget(note);
    auto user = new QLineEdit;
    user->setPlaceholderText("账号 / 邮箱");
    user->setAccessibleName("FBW-X 账号");
    auto password = new QLineEdit;
    password->setEchoMode(QLineEdit::Password);
    password->setPlaceholderText("密码");
    password->setAccessibleName("画布密码");
    layout->addWidget(user);
    layout->addWidget(password);
    user->setVisible(!cloud_->signedIn());
    password->setVisible(!cloud_->signedIn());
    auto status = new QLabel;
    status->setWordWrap(true);
    layout->addWidget(status);
    auto login = new QPushButton(cloud_->signedIn() ? "刷新账号" : "登录");
    layout->addWidget(login);
    auto logout = new QPushButton("退出登录");
    logout->setVisible(cloud_->signedIn());
    if (cloud_->signedIn()) {
        auto licenseStatus = new QLabel("正在核对制作授权…");
        licenseStatus->setWordWrap(true);
        layout->addWidget(licenseStatus);
        auto code = new QLineEdit;
        code->setEchoMode(QLineEdit::Password);
        code->setPlaceholderText("输入随产品提供的制作授权码");
        code->setAccessibleName("在线制作授权码");
        layout->addWidget(code);
        auto bind = new QPushButton(jobId.isEmpty() ? "绑定制作授权" : "绑定并继续原任务");
        layout->addWidget(bind);
        auto resume = new QPushButton("继续原任务");
        resume->hide();
        layout->addWidget(resume);
        const auto scope = cloud_->accountScope();
        const auto continueTask = [this, &dialog, jobId, scope, status] {
            try {
                if (!jobId.isEmpty()) {
                    const auto job = store_.job(jobId);
                    if (scope.isEmpty() || cloud_->accountScope() != scope || job.value("protected_account_id") != scope ||
                        job.value("project") != project_.value("id") || !UnifiedAgent::needsAccountCheck(job)) {
                        status->setText("原任务或账号已变化，请返回项目查看最新进度。");
                        return;
                    }
                    engine_.resume(jobId, false, true);
                    dialog.accept();
                    refresh();
                }
            } catch (const std::exception &error) { status->setText(Access::publicText(QString::fromUtf8(error.what()))); }
        };
        connect(resume, &QPushButton::clicked, &dialog, continueTask);
        cloud_->request("GET", "/api/desktop/license", {}, &dialog,
            [=, this](QJsonValue value, QString error, int) {
                if (cloud_->accountScope() != scope || bind->property("used").toBool()) return;
                const auto result = value.toObject();
                if (!error.isEmpty()) { licenseStatus->setText("暂时无法核对制作授权 · " + error); return; }
                const bool bound = result.value("bound").toBool();
                licenseStatus->setText(bound ? "在线制作授权已绑定" : "此账号尚无有效的在线制作授权。已有授权码可在这里绑定。");
                resume->setVisible(bound && !jobId.isEmpty());
                code->setVisible(!bound); bind->setVisible(!bound);
            });
        connect(bind, &QPushButton::clicked, &dialog, [=, this, &dialog] {
            if (cloud_->accountScope() != scope) { status->setText("请重新打开当前账号。"); return; }
            bind->setProperty("used", true);
            bind->setEnabled(false);
            licenseStatus->setText("正在核对并绑定制作授权…");
            cloud_->bindLicense(code->text(), &dialog, [=](QJsonValue, QString error, int) {
                bind->setEnabled(true);
                if (!error.isEmpty()) { licenseStatus->setText(error); return; }
                code->clear();
                code->hide(); bind->hide();
                licenseStatus->setText("在线制作授权已绑定");
                resume->setVisible(!jobId.isEmpty());
                continueTask();
            });
        });
        auto grant = new QPushButton("导入本机制作授权");
        layout->addWidget(grant);
        connect(grant, &QPushButton::clicked, &dialog, [this, &dialog, status] {
            const auto path = QFileDialog::getOpenFileName(&dialog, "选择本机制作授权文件", {}, "本机制作授权 (*.fbwgrant)");
            if (path.isEmpty()) return;
            try {
                LocalProductionGrant::activate(store_, path);
                refreshDirectorConfig();
                status->setText("本机制作授权已启用");
            } catch (const std::exception &error) {
                status->setText(Access::publicText(QString::fromUtf8(error.what())));
            }
        });
    }
    layout->addWidget(logout);
    connect(login, &QPushButton::clicked, &dialog, [this, &dialog, user, password, login, status] {
        login->setEnabled(false);
        status->setText("正在验证账号…");
        auto done = [&dialog, login, status](QJsonValue, QString error, int) {
            login->setEnabled(true);
            if (error.isEmpty())
                dialog.accept();
            else
                status->setText(error);
        };
        if (cloud_->signedIn())
            cloud_->refresh(&dialog, done);
        else {
            cloud_->login(user->text(), password->text(), &dialog, done);
            password->clear();
        }
    });
    connect(logout, &QPushButton::clicked, &dialog, [this, &dialog] {
        cloud_->logout(&dialog, [&dialog](QJsonValue, QString, int) { dialog.accept(); });
    });
    dialog.exec();
}
void Window::runCanvasTests(const QString &directory) {
    QDir().mkpath(directory);
    Array checks;
    try {
        auto p = store_.create("手动画布 · 镜头制作验证");
        checks.append(Object{{"name", "底部状态栏隐藏且背景占满客户区"}, {"passed", statusBar()->isHidden()}});
        loadProject(p["id"].toString());
        root_->setCurrentWidget(workspace_);
        showStage(7);
        QApplication::processEvents();
        canvas_->runTests(directory, checks);
        auto greeting = store_.enqueue(p["id"].toString(), "agent", {{"text", "你好"}});
        greeting["status"] = "succeeded";
        greeting["result"] = Object{{"summary", "可以先导入剧本，或告诉我你想拍什么。"}};
        store_.putJob(greeting);
        const QSize beforeResize = size();
        resize(1040, 720);
        for (int stage = 0; stage <= 8; ++stage) {
            showStage(stage);
            QApplication::processEvents();
            QStringList clipped;
            for (const auto combo : workspace_->findChildren<QComboBox *>()) {
                if (!combo->isVisible() || combo->isEditable()) continue;
                QStyleOptionComboBox option;
                option.initFrom(combo);
                option.currentText = combo->currentText();
                option.frame = combo->hasFrame();
                const auto field = combo->style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, combo);
                if (field.height() < combo->fontMetrics().height())
                    clipped.append(combo->accessibleName().isEmpty() ? combo->currentText() : combo->accessibleName());
            }
            for (const auto field : workspace_->findChildren<QLineEdit *>()) {
                if (!field->isVisible()) continue;
                const auto margins = field->textMargins();
                QStyleOptionFrame option;
                option.initFrom(field);
                option.lineWidth = field->hasFrame() ? field->style()->pixelMetric(QStyle::PM_DefaultFrameWidth, &option, field) : 0;
                const auto rect = field->style()->subElementRect(QStyle::SE_LineEditContents, &option, field);
                if (rect.height() - margins.top() - margins.bottom() < field->fontMetrics().height())
                    clipped.append(field->accessibleName().isEmpty() ? field->placeholderText() : field->accessibleName());
            }
            const bool canvasFits = stage != 7 || (scroll_->isHidden() && canvas_->isVisible() &&
                canvas_->parentWidget()->rect().contains(canvas_->geometry()));
            const int overflow = stage == 7 ? 0 : qMax(0, content_->height() - scroll_->viewport()->height());
            const bool scrollReachesEnd = overflow == 0 || scroll_->verticalScrollBar()->maximum() >= overflow - 1;
            int previousBottom = 0;
            QStringList compressed;
            if (stage != 7) for (int index = 0; index < contentLayout_->count(); ++index) {
                const auto item = contentLayout_->itemAt(index);
                if (item->isEmpty()) continue;
                const auto bounds = item->geometry();
                if (bounds.top() < previousBottom || bounds.height() < item->minimumSize().height()) {
                    const auto widget = item->widget();
                    const auto title = widget ? widget->findChild<QLabel *>("sectionTitle") : nullptr;
                    compressed.append(title ? title->text() : QString::number(index + 1));
                }
                previousBottom = bounds.bottom() + 1;
            }
            const bool snapshot = grab().save(directory + QString("/workspace-page-%1.png").arg(stage));
            bool cleanBubbleEdge = true;
            if (stage == 0 && messages_) {
                const auto image = messages_->viewport()->grab().toImage();
                const QColor fill("#20232C"), background("#0F1014");
                QRect bubble;
                for (int y = 0; y < image.height() / 3; ++y)
                    for (int x = image.width() / 2; x < image.width(); ++x)
                        if (image.pixelColor(x, y) == fill) bubble |= QRect(x, y, 1, 1);
                const auto extra = QPoint(bubble.right() + 1, bubble.top() + 2);
                cleanBubbleEdge = bubble.width() > 20 && image.rect().contains(extra) && image.pixelColor(extra) == background;
            }
            checks.append(Object{{"name", "工作区文字与布局 " + pageCode_->text()},
                                 {"passed", stage_ == stage && clipped.isEmpty() && compressed.isEmpty() && canvasFits &&
                                      scrollReachesEnd && cleanBubbleEdge && snapshot},
                                 {"clipped", QJsonArray::fromStringList(clipped)}, {"canvas_fits", canvasFits},
                                 {"clean_bubble_edge", cleanBubbleEdge},
                                 {"compressed", QJsonArray::fromStringList(compressed)}, {"scroll_reaches_end", scrollReachesEnd}});
        }
        resize(beforeResize);
        showStage(7);
        QApplication::processEvents();
        if (auto view = canvas_->findChild<QGraphicsView *>("manualCanvasView")) {
            const auto before = view->transform();
            view->setTransform(QTransform::fromScale(.04, .04));
            const QPointF point(100, 100);
            QWheelEvent zoomIn(point, point, {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(view->viewport(), &zoomIn);
            const bool recovered = view->transform().m11() > .04;
            QWheelEvent upper(point, point, {}, {0, 12000}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(view->viewport(), &upper);
            const bool bounded = view->transform().m11() <= 2.50001;
            QWheelEvent lower(point, point, {}, {0, -12000}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(view->viewport(), &lower);
            checks.append(Object{{"name", "大画布适配后滚轮恢复缩放且上下界有效"},
                {"passed", recovered && bounded && view->transform().m11() >= .14999}});
            view->setTransform(before);
        }
        ClientFrame::runDialogTests(this, directory, checks);
        runAttachmentTests(directory, checks);
        runComposerTests(directory, checks);
        CloudSession::runProtocolTests(checks);
        CanvasProviders::tests(checks,engine_.appRoot());
        auto localModels=CanvasProviders::models(engine_.appRoot());
        bool modelPlans=true;
        for(auto v:localModels){auto m=v.toObject();try{
            const auto preset=m["presets"].toArray().first().toObject()["id"].toString();
            Object node{{"type",m["output"]},{"data",Object{{"preset",preset},{"seconds",m["seconds"].toArray().isEmpty()?QJsonValue(5):m["seconds"].toArray().first()}}}};
            auto plan=CanvasProviders::prepare(m,node,{},"A camera slowly moves through the sunlit room.");
            auto request=CanvasProviders::request(m,plan,{});modelPlans&=!request["body"].toObject().isEmpty();
        }catch(const std::exception &e){modelPlans=false;checks.append(Object{{"name",QString("工具请求编译 · ")+m["name"].toString()},{"passed",false},{"error",Access::publicText(QString::fromUtf8(e.what()))}});}}
        checks.append(Object{{"name","已迁入生成工具的本地参数与请求编译"},{"passed",modelPlans},{"models",localModels.size()}});
#if FBWX_DEVELOPER_BUILD
        {
            const auto pid = project_["id"].toString();
            auto project = store_.get(pid);
            auto assets = project["assets"].toArray();
            assets.append(Object{{"id", "MULTI_IMAGE_TEST"}, {"title", "多候选归档测试"},
                                 {"kind", "character"}, {"description", "本地合成媒体验证"},
                                 {"versions", Array{}}, {"adopted", ""}});
            store_.save(pid, project["revision"].toInt(), {{"assets", assets}}, "隔离测试资产");
            const auto encoded = QString::fromLatin1(readBytes(directory + "/reference.png").toBase64());
            Object plan{{"purpose", "asset"}, {"target_id", "MULTI_IMAGE_TEST"}, {"media_type", "image"}};
            auto job = store_.enqueue(pid, "generation", {{"plan", plan},
                {"canvas_provider", Object{{"protocol", "gateway-image"}, {"auth", "bearer"}, {"credential", "fixture-only"}}}});
            job["submitted"] = true;
            job["provider_result"] = Object{{"results", Array{Object{{"base64", encoded}}, Object{{"base64", encoded}}}}};
            store_.putJob(job);
            QEventLoop loop;
            QTimer poll, timeout;
            timeout.setSingleShot(true);
            connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
            connect(&poll, &QTimer::timeout, &loop, [&] {
                const auto status = store_.job(job["id"].toString())["status"].toString();
                if (status != "queued" && status != "running")
                    loop.quit();
            });
            poll.start(20);
            timeout.start(10000);
            loop.exec();
            const auto finished = store_.job(job["id"].toString());
            int versions = 0;
            for (auto value : store_.get(pid)["assets"].toArray())
                if (value.toObject()["id"] == "MULTI_IMAGE_TEST")
                    versions = value.toObject()["versions"].toArray().size();
            checks.append(Object{{"name", "同步返回多个图片时全部归档且不重新提交"},
                                 {"passed", finished["status"] == "succeeded" && versions == 2 &&
                                                finished["result"].toObject()["media"].toArray().size() == 2}});
        }
#endif
        {QImage source(2,1,QImage::Format_ARGB32),mask(2,1,QImage::Format_ARGB32),generated(2,1,QImage::Format_ARGB32);source.fill(Qt::red);generated.fill(Qt::blue);mask.fill(Qt::transparent);mask.setPixel(0,0,qRgba(0,0,0,255));source.save(directory+"/mask-source.png");mask.save(directory+"/mask.png");QByteArray bytes;QBuffer buffer(&bytes);buffer.open(QIODevice::WriteOnly);generated.save(&buffer,"PNG");auto result=QImage::fromData(CanvasCore::preserveMask(bytes,directory+"/mask-source.png",directory+"/mask.png"));checks.append(Object{{"name","局部重绘仅修改透明蒙版范围"},{"passed",result.pixelColor(0,0)==Qt::red&&result.pixelColor(1,0)==Qt::blue}});}
        auto buttons = findChild<QWidget *>("windowControls");
        checks.append(Object{{"name", "系统标题栏移除且窗口按钮与背景融合"},
                             {"passed", bool(windowFlags().testFlag(Qt::FramelessWindowHint) && buttons &&
                                             buttons->findChildren<QPushButton *>().size() == 3 &&
                                             buttons->geometry().right() < width())}});
        auto maximum = findChild<QPushButton *>("windowMaximize");
        maximum->click();
        QApplication::processEvents();
        bool maximized = isMaximized();
        maximum->click();
        QApplication::processEvents();
        checks.append(Object{{"name", "自绘窗口最大化与还原"}, {"passed", maximized && !isMaximized()}});
        findChild<QPushButton *>("windowMinimize")->click();QApplication::processEvents();
        bool minimized=isMinimized();showNormal();QApplication::processEvents();
        checks.append(Object{{"name","自绘窗口最小化与恢复"},{"passed",minimized&&!isMinimized()}});
        RECT bounds;GetWindowRect(reinterpret_cast<HWND>(winId()),&bounds);
        MSG msg{};msg.hwnd=reinterpret_cast<HWND>(winId());msg.message=WM_NCHITTEST;
        msg.lParam=MAKELPARAM(bounds.left+qRound(200*devicePixelRatioF()),bounds.top+qRound(18*devicePixelRatioF()));qintptr hit=0;
        bool drag=nativeEvent({},&msg,&hit)&&hit==HTCAPTION;
        msg.lParam=MAKELPARAM(bounds.left+1,bounds.top+1);bool resize=nativeEvent({},&msg,&hit)&&hit==HTTOPLEFT;
        checks.append(Object{{"name","背景拖动区域与边缘缩放命中检测"},{"passed",drag&&resize}});
        for(auto control:findChildren<QPushButton *>("developerTools"))checks.append(Object{{"name","开发菜单按已验证权限显示"},{"passed",control->isHidden()!=Access::developerTools()}});
        grab().save(directory + "/director-canvas.png");
    } catch (const std::exception &e) {
        checks.append(
            Object{{"name", "画布测试运行"}, {"passed", false}, {"error", QString::fromUtf8(e.what())}});
    }
    int failures = 0;
    for (auto v : checks)
        if (!v.toObject()["passed"].toBool())
            ++failures;
    writeBytes(directory + "/canvas-tests.json",
               json(Object{{"version", QCoreApplication::applicationVersion()},
                           {"device_pixel_ratio", devicePixelRatioF()},
                           {"checks", checks},
                           {"failures", failures}},
                    true));
    QCoreApplication::exit(failures ? 1 : 0);
}
