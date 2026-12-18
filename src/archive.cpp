#include "access.h"
#include "archive.h"
#include "companion.h"
#include <QtMultimedia>
#include <QtMultimediaWidgets>
#include <algorithm>
#include <cmath>
#include <QOpenGLPaintDevice>

namespace {
const QStringList categories = {"剧本", "分镜", "素材", "制作队列"};
const QList<int> workspaceStages = {1, 3, 2, 5};
QFont type(int size, int weight = 600, bool mono = false) {
    QFont font;
    if (mono) {
        font.setFamilies({"Cascadia Mono", "Consolas", "Courier New"});
    } else {
        font.setFamilies({"Segoe UI Variable Text", "Microsoft YaHei UI", "Segoe UI"});
    }
    font.setPixelSize(size);
    font.setWeight(QFont::Weight(weight));
    font.setStyleStrategy(QFont::PreferAntialias);
    font.setHintingPreference(QFont::PreferDefaultHinting);
    return font;
}
QFont displayType(int size, int weight = 700) {
    QFont font;
    font.setFamilies({"Segoe UI Variable Display", "Bahnschrift", "Microsoft YaHei UI"});
    font.setPixelSize(size);
    font.setWeight(QFont::Weight(weight));
    font.setStyleStrategy(QFont::PreferAntialias);
    return font;
}
QString text(const Object &value, const char *key) { return value[key].toString(); }
QLabel *copy(const QString &text, QWidget *parent, int size = 17, int weight = 600) {
    auto label = new QLabel(text, parent);
    label->setFont(type(size, weight));
    label->setStyleSheet(QString("font-size:%1px;font-weight:%2;").arg(size).arg(weight));
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}
} // namespace

Archive::Archive(Store &store, QWidget *parent) : QOpenGLWidget(parent), store_(store) {
    QSurfaceFormat format;
    format.setVersion(2, 0);
    format.setSamples(4);
    format.setSwapInterval(1);
    setFormat(format);
    entranceDeadline_.setSingleShot(true);
    entranceDeadline_.setTimerType(Qt::PreciseTimer);
    connect(&entranceDeadline_, &QTimer::timeout, this, [this] {
        // A covered window or a remote desktop may stop presenting OpenGL frames after login.
        if (entranceStage_ == EntranceStage::Entering) {
            entranceMotion_.stop();
            applyEntranceProgress(1.);
        }
    });
    connect(this, &QOpenGLWidget::frameSwapped, this, [this] {
        if ((motion_.state() == QAbstractAnimation::Running || entranceMotion_.state() == QAbstractAnimation::Running) && isVisible())
            QTimer::singleShot(0, this, [this] {
                motion_.advance();
                entranceMotion_.advance();
                update();
            });
    });
    connect(&entranceMotion_, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        applyEntranceProgress(value.toDouble());
    });
    setObjectName("archiveRoot");
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(800, 620);
    setStyleSheet(R"(
        QWidget#archiveRoot { color:#F5F4F0; font-family:'Segoe UI Variable Text','Microsoft YaHei UI','Segoe UI'; font-weight:500; }
        QWidget#archiveRoot QLabel { background:transparent; color:#F5F4F0; }
        QWidget#archiveRoot QFrame#archiveGlass { background:rgba(13,15,22,232); border:1px solid rgba(255,255,255,0.13); border-radius:12px; }
        QWidget#archiveRoot QPushButton { background:transparent; color:#E8EAF2; border:0; border-bottom:2px solid transparent; border-radius:7px; font-size:13px; font-weight:600; padding:7px 12px; min-height:24px; }
        QWidget#archiveRoot QPushButton:hover { background:rgba(139,109,255,0.18); color:#FFFFFF; }
        QWidget#archiveRoot QPushButton:checked { color:#FFFFFF; border-bottom-color:#9B80FF; background:rgba(139,109,255,0.12); }
        QWidget#archiveRoot QPushButton:focus { outline:0; }
        QWidget#archiveRoot QPushButton#archiveSide, QWidget#archiveRoot QPushButton#archiveAction { background:rgba(15,18,26,232); border:1px solid rgba(255,255,255,0.12); border-radius:10px; color:#EAE9E4; }
        QWidget#archiveRoot QPushButton#archiveSide:hover, QWidget#archiveRoot QPushButton#archiveAction:hover { background:rgba(28,24,48,240); border-color:rgba(155,128,255,0.45); color:#FFFFFF; }
        QWidget#archiveRoot QPushButton#archiveActionPrimary { background:qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #9B80FF,stop:1 #6E4EF2); border:1px solid rgba(200,184,255,0.45); border-radius:10px; color:#FFFFFF; font-size:14px; font-weight:600; padding:8px 16px; }
        QWidget#archiveRoot QPushButton#archiveActionPrimary:hover { background:qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #AC94FF,stop:1 #7D60F8); }
        QWidget#archiveRoot QPushButton#archiveSide { font-size:14px; font-weight:600; padding:9px 16px; }
        QWidget#archiveRoot QFrame#archiveInspector { background:rgba(15,18,26,238); border:1px solid rgba(155,128,255,0.28); border-radius:14px; }
        QWidget#archiveRoot QFrame#recordPane { background:#13161F; border:1px solid #242938; border-radius:10px; }
        QWidget#archiveRoot QPlainTextEdit, QWidget#archiveRoot QTextBrowser { background:transparent; color:#ECEBE6; border:0; font-size:14px; padding:14px; }
        QWidget#archiveRoot QFrame#archiveRecentPanel { background:rgba(13,15,22,232); border:1px solid rgba(255,255,255,0.10); border-radius:12px; }
        QWidget#archiveRoot QLabel#archiveRecentHeader { color:#A993FF; font-size:11px; font-weight:700; letter-spacing:1.2px; background:transparent; }
        QWidget#archiveRoot QPushButton#archiveRecentCard { background:rgba(22,25,36,232); border:1px solid rgba(255,255,255,0.08); border-radius:9px; text-align:left; }
        QWidget#archiveRoot QPushButton#archiveRecentCard:hover { border-color:rgba(155,128,255,0.55); background:rgba(34,29,58,242); }
        QWidget#archiveRoot QPushButton#archiveRecentCard QLabel { background:transparent; }
    )");
    tools_ = new QFrame(this);
    tools_->setObjectName("archiveGlass");
    auto tools = new QHBoxLayout(tools_);
    toolsLayout_ = tools;
    tools->setContentsMargins(6, 6, 6, 6);
    tools->setSpacing(2);
    auto entry = makeButton("开始创作", tools_, [this] {
        if (current_.isEmpty())
            emit newProject();
        else
            emit openProject(text(current_, "id"));
    });
    entry->setObjectName("directorProjectEntry");
    entry->setStyleSheet("border-right:1px solid #2A2E38;");
    tools->addWidget(entry);
    tools->addWidget(makeButton("⌕ 档案索引", tools_, [this] { showIndex(); }));
    tools->addWidget(makeButton("参考分析", tools_, [this] { showReference(); }));
    auto developer=makeButton("模型设置", tools_, [this] { emit settings(); });
    developer->setObjectName("developerTools");developer->setVisible(Access::developerTools());tools->addWidget(developer);
    recentPanel_ = new QFrame(this);
    recentPanel_->setObjectName("archiveRecentPanel");
    recentPanel_->setAttribute(Qt::WA_TransparentForMouseEvents, false);
    auto recentOuter = new QVBoxLayout(recentPanel_);
    recentOuter->setContentsMargins(14, 12, 14, 14);
    recentOuter->setSpacing(8);
    auto recentHeader = new QLabel("最近作品", recentPanel_);
    recentHeader->setObjectName("archiveRecentHeader");
    recentOuter->addWidget(recentHeader);
    recentList_ = new QVBoxLayout;
    recentList_->setSpacing(7);
    recentOuter->addLayout(recentList_);
    recentOuter->addStretch();
    recentPanel_->hide();
    left_ = makeButton({}, this, [this] { changeCategory(category_ - 1); });
    right_ = makeButton({}, this, [this] { changeCategory(category_ + 1); });
    left_->setObjectName("archiveSide");
    right_->setObjectName("archiveSide");
    inspector_ = new QFrame(this);
    inspector_->setObjectName("archiveInspector");
    auto inspector = new QVBoxLayout(inspector_);
    inspector->setContentsMargins(28, 22, 28, 20);
    inspector->setSpacing(8);
    overline_ = copy({}, inspector_, 12, 600);
    overline_->setStyleSheet("color:#A993FF;font-size:11px;font-weight:700;letter-spacing:1.2px;");
    inspector->addWidget(overline_);
    fileNumber_ = copy({}, inspector_, 26, 700);
    fileNumber_->setObjectName("archiveFileNumber");
    inspector->addWidget(fileNumber_);
    fileMeta_ = copy({}, inspector_, 14, 500);
    fileMeta_->setTextFormat(Qt::RichText);
    fileMeta_->setStyleSheet("border-top:1px solid rgba(255,255,255,0.11);padding-top:12px;padding-right:92px;font-size:14px;font-weight:500;color:#D6D9E4;");
    fileMeta_->installEventFilter(this);
    inspector_->installEventFilter(this);
    inspector->addWidget(fileMeta_);
    companion_ = new Companion(this);
    read_ = makeButton({}, inspector_, [this] {
        if (records(category_).isEmpty()) {
            if (category_ == 0)
                emit importScript();
            else
                emit stageRequested(workspaceStages[category_]);
        } else
            showRecord();
    });
    read_->setStyleSheet("text-align:left;padding-left:0;");
    read_->setObjectName("archiveRead");
    inspector->addWidget(read_, 0, Qt::AlignLeft);
    inspector_->setMouseTracking(true);
    for (auto control : inspector_->findChildren<QWidget *>()) control->setMouseTracking(true);
    navigation_ = new QFrame(this);
    navigation_->setObjectName("archiveGlass");
    auto navigation = new QVBoxLayout(navigation_);
    navigation->setContentsMargins(12, 6, 12, 6);
    navigation->setSpacing(5);
    rail_ = new QWidget(navigation_);
    railLayout_ = new QHBoxLayout(rail_);
    railLayout_->setContentsMargins(0, 0, 0, 0);
    railLayout_->setSpacing(5);
    navigation->addWidget(rail_);
    auto category = new QHBoxLayout;
    category->setSpacing(8);
    for (int i = 0; i < categories.size(); ++i) {
        auto button = makeButton(categories[i], navigation_, [this, i] { changeCategory(i); });
        button->setCheckable(true);
        button->setObjectName("archiveCategory" + QString::number(i));
        categoryButtons_ << button;
        category->addWidget(button);
        button->show();
    }
    navigation->addLayout(category);
    chat_ = makeButton("进入导演对话", this, [this] { emit stageRequested(0); });
    progress_ = makeButton("制作进度", this, [this] { emit stageRequested(5); });
    chat_->setObjectName("archiveActionPrimary");
    progress_->setObjectName("archiveAction");
    connection_ = copy("导演未连接", this, 12);
    connection_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    close_ = makeButton("← 返回档案", this, [this] { closeRecord(); });
    close_->setObjectName("archiveAction");
    close_->setAccessibleName("返回档案列表");
    close_->hide();
    detail_ = new QFrame(this);
    detail_->hide();
    auto layout = new QHBoxLayout(detail_);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(28);
    motion_.setDuration(420);
    motion_.setStartValue(0.);
    motion_.setEndValue(1.);
    motion_.setEasingCurve(QEasingCurve::OutCubic);
    connect(&motion_, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        const double progress = value.toDouble();
        cameraBank_ = startBank_ + (endBank_ - startBank_) * progress;
        cameraSlot_ = startSlot_ + (endSlot_ - startSlot_) * progress;
        renderBackground();
        update();
    });
    refreshRecords();
}
QPushButton *Archive::makeButton(const QString &text, QWidget *parent, const std::function<void()> &action) {
    auto button = new QPushButton(text, parent);
    button->setCursor(Qt::PointingHandCursor);
    connect(button, &QPushButton::clicked, this, action);
    return button;
}
void Archive::setProjects(const Array &projects, const Object &current) {
    const bool changedProject = current_["id"] != current["id"];
    QStringList selectedIds;
    for (int category = 0; category < groups_.size(); ++category) {
        const auto &group = groups_[category];
        selectedIds.append(group.isEmpty() ? QString() : group[qBound(0, selected_[category], int(group.size()) - 1)]["id"].toString());
    }
    projects_ = projects;
    current_ = current;
    if (auto start = tools_->findChild<QPushButton *>("directorProjectEntry")) {
        const auto title = text(current, "title").simplified();
        start->setText(current.isEmpty() ? "开始创作"
                                         : "继续《" + (title.size() > 14 ? title.left(14) + "…" : title) + "》");
        start->setToolTip(current.isEmpty() ? "创建第一个项目" : "继续上次作品：" + title);
        start->setAccessibleDescription(start->toolTip());
    }
    rebuildRecentProjects();
    jobs_ = current.isEmpty() ? Array{} : store_.jobs(text(current, "id"));
    groups_.clear();
    for (int i = 0; i < 4; ++i)
        groups_ << records(i);
    for (int category = 0; category < groups_.size(); ++category) {
        if (changedProject) selected_[category] = 0;
        else if (!selectedIds.value(category).isEmpty()) {
            for (int index = 0; index < groups_[category].size(); ++index)
                if (groups_[category][index]["id"] == selectedIds[category]) selected_[category] = index;
        }
        selected_[category] = qBound(0, selected_[category], qMax(0, int(groups_[category].size()) - 1));
    }
    Array labels;
    for (const auto &group : groups_) for (const auto &item : group) labels.append(item["label"]);
    const auto signature = digest(labels);
    if (signature != labelsSignature_) {
        labelsSignature_ = signature;
        labelsDirty_ = true;
    }
    if (changedProject) {
        motion_.stop();
        cameraBank_ = category_;
        cameraSlot_ = selected_[category_];
        closeRecord();
    } else if (motion_.state() != QAbstractAnimation::Running)
        cameraSlot_ = selected_[category_];
    refreshRecords();
}

void Archive::rebuildRecentProjects() {
    if (!recentList_)
        return;
    for (auto *card : recentCards_) {
        recentList_->removeWidget(card);
        card->deleteLater();
    }
    recentCards_.clear();
    if (projects_.isEmpty()) {
        recentPanel_->hide();
        return;
    }
    const auto currentId = text(current_, "id");
    const auto titleOf = [](const Object &value) {
        auto title = text(value, "title").simplified();
        return title.isEmpty() ? QString("未命名作品") : title;
    };
    int shown = 0;
    for (const auto &value : projects_) {
        if (shown >= 4)
            break;
        const auto project = value.toObject();
        const auto id = text(project, "id");
        if (id.isEmpty())
            continue;
        const auto title = titleOf(project);
        const bool current = id == currentId;
        auto card = new QPushButton(recentPanel_);
        card->setObjectName("archiveRecentCard");
        card->setCursor(Qt::PointingHandCursor);
        card->setMinimumHeight(58);
        auto cardLayout = new QVBoxLayout(card);
        cardLayout->setContentsMargins(12, 8, 12, 8);
        cardLayout->setSpacing(2);
        auto name = new QLabel(card);
        name->setWordWrap(false);
        name->setStyleSheet(QString("font-size:13px;font-weight:700;color:%1;background:transparent;").arg(current ? "#EDECE8" : "#D6D4CF"));
        name->setTextInteractionFlags(Qt::NoTextInteraction);
        const int labelWidth = qBound(232, qRound(width() * .21), 320) - 48;
        name->setText(name->fontMetrics().elidedText((current ? "继续 · " : "") + title, Qt::ElideRight, qMax(90, labelWidth)));
        auto meta = new QLabel(QString("REV %1  ·  %2")
                                   .arg(project["revision"].toInt())
                                   .arg(current ? "上次打开" : "最近编辑"), card);
        meta->setStyleSheet("font-size:10px;color:#8F93A0;background:transparent;");
        meta->setTextInteractionFlags(Qt::NoTextInteraction);
        cardLayout->addWidget(name);
        cardLayout->addWidget(meta);
        card->setToolTip(title);
        card->setAccessibleName((current ? "继续作品：" : "打开最近作品：") + title);
        connect(card, &QPushButton::clicked, this, [this, id] { emit openProject(id); });
        recentList_->addWidget(card);
        recentCards_ << card;
        ++shown;
    }
    recentPanel_->adjustSize();
    recentPanel_->setVisible(shown > 0 && width() >= 980);
    layoutControls();
}
void Archive::setConnection(const QString &text) { connection_->setText(text); }
QVector<Object> Archive::records(int category) const {
    QVector<Object> result;
    if (current_.isEmpty())
        return result;
    if (category == 0) {
        auto source = text(current_, "source");
        if (!source.isEmpty())
            result << Object{{"id", "DOC"},
                             {"title", "项目剧本"},
                             {"meta", "原稿 · UTF-8"},
                             {"desc", "当前项目使用的剧本原文"},
                             {"text", source}};
    } else if (category == 1) {
        for (const auto &value : current_["shots"].toArray()) {
            auto shot = value.toObject();
            result << Object{
                {"id", shot["id"]},
                {"title", shot["title"]},
                {"meta", QString("%1s · %2").arg(shot["duration"].toDouble()).arg(text(shot, "scene_id"))},
                {"desc", shot["intent"]},
                {"media_id", shot["storyboard"]},
                {"fields", Object{{"共同时间与动作", shot["action"]},
                                  {"摄影", shot["camera"]},
                                  {"声音", shot["sound"]},
                                  {"接续", shot["continuity"]}}}};
        }
    } else if (category == 2) {
        for (const auto &value : current_["assets"].toArray()) {
            auto asset = value.toObject();
            auto versions = asset["versions"].toArray();
            Object version = versions.isEmpty() ? Object{} : versions.last().toObject();
            for (const auto &item : versions)
                if (item.toObject()["id"] == asset["adopted"])
                    version = item.toObject();
            result << Object{{"id", asset["id"]},
                             {"title", asset["title"]},
                             {"desc", QMap<QString, QString>{{"character", "角色资产"}, {"prop", "道具资产"},
                                 {"location", "场景资产"}, {"sound", "声音资产"}}.value(asset["kind"].toString(), "项目资产")},
                             {"text", asset["description"]},
                             {"meta", QString("%1 个版本 · %2")
                                          .arg(versions.size())
                                          .arg(text(asset, "adopted").isEmpty() ? "待定稿" : "已选择定稿")},
                             {"media_id", version["media_id"]},
                             {"fields", Object{{"视觉设定", asset["description"]}, {"版本", version["label"]}}}};
        }
    } else {
        QList<Object> ordered;
        for (const auto &value : jobs_) ordered.append(value.toObject());
        std::stable_sort(ordered.begin(), ordered.end(), [](const Object &a, const Object &b) {
            return a["created"].toDouble() > b["created"].toDouble();
        });
        for (const auto &job : ordered) {
            if (job["kind"] == "agent")
                continue;
            const auto payload = job["payload"].toObject();
            const auto plan = payload["plan"].toObject();
            QString title = QMap<QString, QString>{{"generation", "媒体生成"},
                                                   {"export", "成片导出"},
                                                   {"inspect", "媒体检查"},
                                                   {"import-media", "素材导入"}}
                                .value(text(job, "kind"), "制作任务");
            if (job["kind"] == "generation")
                title = QMap<QString, QString>{{"asset", "资产生图"},
                                               {"storyboard", "分镜生图"},
                                               {"video", "镜头视频"}}
                            .value(plan["purpose"].toString(text(payload, "purpose")), title);
            if (plan["media_type"] == "video") title = "镜头视频";
            else if (plan["media_type"] == "image" && plan["canvas"].toBool()) title = "画布生图";
            auto target = plan["target_id"].toString(text(payload, "target"));
            if (target.isEmpty())
                target = text(payload, "shot_id");
            for (const auto &value : current_["assets"].toArray()) {
                const auto asset = value.toObject();
                if (asset["id"] == target) { target = asset["title"].toString(); break; }
            }
            if (target.startsWith("video_")) target = target.mid(6);
            if (!target.isEmpty())
                title += " · " + target;
            auto status = QMap<QString, QString>{{"queued", "等待执行"},  {"running", "执行中"},
                                                 {"succeeded", "已完成"}, {"failed", "失败"},
                                                 {"cancelled", "已停止"}, {"unknown", "结果待核对"}}
                              .value(text(job, "status"), "待核对");
            auto description = text(job, "error");
            if (description.isEmpty())
                description = job["result"].toObject()["summary"].toString();
            if (description.isEmpty())
                description = "查看制作任务的阶段记录与已保存结果。";
            description = Access::publicText(description);
            auto number = QString("%1").arg(result.size() + 1, 2, 10, QChar('0'));
            result << Object{
                {"id", job["id"]},
                {"title", title},
                {"label", title + "　" + status},
                {"number", number},
                {"meta", status},
                {"desc", description},
                {"text", title + "\n\n" + status + "\n\n" + description},
                {"fields",
                 Object{{"创建时间", QDateTime::fromSecsSinceEpoch(qint64(job["created"].toDouble()))
                                         .toString("yyyy-MM-dd hh:mm")}}}};
        }
    }
    for (int index = 0; index < result.size(); ++index) {
        auto &item = result[index];
        if (item["number"].toString().isEmpty()) item["number"] = QString("%1").arg(index + 1, 2, 10, QChar('0'));
        if (item["label"].toString().isEmpty())
            item["label"] = (category == 1 ? item["id"].toString() : item["number"].toString()) + "　" + item["title"].toString();
    }
    return result;
}
void Archive::refreshRecords() {
    auto items = groups_.value(category_);
    selected_[category_] = qBound(0, selected_[category_], qMax(0, int(items.size()) - 1));
    for (int i = 0; i < categoryButtons_.size(); ++i)
        categoryButtons_[i]->setChecked(i == category_);
    left_->setVisible(category_ > 0 && !detailOpen_);
    right_->setVisible(category_ < 3 && !detailOpen_);
    left_->setText(category_ > 0 ? "←　" + categories[category_ - 1] : QString());
    right_->setText(category_ < 3 ? categories[category_ + 1] + "　→" : QString());
    while (auto item = railLayout_->takeAt(0)) {
        if (auto widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    if (!items.isEmpty()) {
        auto previous = makeButton("↑", rail_, [this] { select(selected_[category_] - 1); });
        previous->setFixedWidth(46);
        previous->setEnabled(items.size() > 1);
        railLayout_->addWidget(previous);
        previous->show();
        int first = qMax(0, selected_[category_] - 2), last = qMin(int(items.size()), first + 5);
        first = qMax(0, last - 5);
        for (int i = first; i < last; ++i) {
            auto button = makeButton(text(items[i], "number"), rail_,
                                     [this, i] { select(i); });
            button->setCheckable(true);
            button->setChecked(i == selected_[category_]);
            button->setToolTip(text(items[i], "title"));
            button->setFixedWidth(46);
            railLayout_->addWidget(button);
            button->show();
        }
        auto next = makeButton("↓", rail_, [this] { select(selected_[category_] + 1); });
        next->setFixedWidth(46);
        next->setEnabled(items.size() > 1);
        railLayout_->addWidget(next);
        next->show();
    }
    rail_->setVisible(!items.isEmpty());
    overline_->setText(items.isEmpty() ? "项目档案" : "项目档案　/　" + categories[category_]);
    if (items.isEmpty()) {
        fileNumber_->setText(category_ == 0 ? "导入项目剧本" : "暂无" + categories[category_]);
        fileMeta_->setText(category_ == 0 ? "导入后从剧本解析开始。"
                                          : "在工作区完成对应阶段后，已保存的成果会显示在这里。");
        read_->setText(category_ == 0 ? "导入 TXT / Markdown　 →" : "进入对应工作区　 →");
    } else {
        auto item = items[selected_[category_]];
        fileNumber_->setText(category_ == 3 ? "制作任务 " + text(item, "number") : "FILE NUMBER " + text(item, "number"));
        fileNumber_->setToolTip({});
        fileMeta_->setText("<b>" + text(item, "title").toHtmlEscaped() +
                           "</b>　<span style='color:#8F93A0;font-size:14px'>" +
                           text(item, "meta").toHtmlEscaped() + "</span>");
        read_->setText((category_ == 1   ? "查看分镜"
                        : category_ == 3 ? "查看制作阶段"
                                         : "打开档案") +
                       QString("　 →"));
    }
    if (detailOpen_) {
        if (items.isEmpty())
            closeRecord();
        else
            showRecord();
    }
    layoutControls();
    renderBackground();
    update();
}
void Archive::layoutControls() {
    const int edge = qBound(23, qRound(width() * .032), 64), top = height() <= 760 ? 24 : 32;
    const bool compact = width() < 1000;
    tools_->adjustSize();
    // Always keep top-right tool bar clear below the 32px frameless windowControls strip
    // and aligned flush with the right grid margin at every window width.
    const int toolsTop = 42;
    tools_->move(qMax(edge, width() - edge - tools_->width()), toolsTop);
    if (recentPanel_) {
        recentPanel_->adjustSize();
        const int panelWidth = qBound(232, qRound(width() * .21), 320);
        recentPanel_->setFixedWidth(panelWidth);
        recentPanel_->adjustSize();
        recentPanel_->move(edge, qMax(96, qRound(height() * .40)));
        recentPanel_->setVisible(!projects_.isEmpty() && width() >= 980);
    }
    navigation_->ensurePolished();
    for (auto button : navigation_->findChildren<QPushButton *>()) {
        button->ensurePolished();
        button->setMinimumHeight(button->sizeHint().height());
    }
    railLayout_->invalidate();
    railLayout_->activate();
    rail_->setFixedHeight(railLayout_->sizeHint().height());
    navigation_->layout()->invalidate();
    navigation_->layout()->activate();
    navigation_->resize(navigation_->layout()->sizeHint());
    chat_->resize(chat_->sizeHint().expandedTo(QSize(100, 44)));
    progress_->resize(progress_->sizeHint().expandedTo(QSize(100, 44)));
    const int bottom = height() - (height() <= 760 ? 18 : 24);
    progress_->move(width() - edge - progress_->width(), bottom - 28 - progress_->height());
    chat_->move(progress_->x() - 8 - chat_->width(), progress_->y());
    connection_->setGeometry(width() - edge - 270, bottom - 20, 270, 20);
    navigation_->move((width() - navigation_->width()) / 2,
        compact ? chat_->y() - 14 - navigation_->height() : bottom - navigation_->height());
    const int footerTop = qMin(navigation_->y(), chat_->y());
    auto inspectorLayout = qobject_cast<QVBoxLayout *>(inspector_->layout());
    const bool shortWindow = height() <= 760;
    inspectorLayout->setContentsMargins(shortWindow ? 16 : 30, shortWindow ? 12 : 22,
        shortWindow ? 16 : 30, shortWindow ? 12 : 18);
    inspectorLayout->setSpacing(shortWindow ? 6 : 8);
    fileNumber_->setStyleSheet(QString("font-size:%1px;font-weight:800;padding-right:92px;").arg(shortWindow ? 24 : 32));
    const int x = qRound(width() * (width() <= 1200 ? .43 : .50));
    inspector_->setFixedWidth(qMin(730, width() - x - edge));
    inspectorLayout->activate();
    inspector_->adjustSize();
    inspector_->move(x, qMax(top + 115, qMin(qRound(height() * .40), footerTop - inspector_->height() - 16)));
    left_->resize(left_->sizeHint().expandedTo(QSize(110, 48)));
    right_->resize(right_->sizeHint().expandedTo(QSize(110, 48)));
    const int sideTop = qMax(tools_->geometry().bottom() + 14,
                             qMin(qRound(height() * .29), inspector_->y() - qMax(left_->height(), right_->height()) - 14));
    left_->move(edge, sideTop);
    right_->move(width() - edge - right_->width(), sideTop);
    close_->resize(close_->sizeHint().expandedTo(QSize(150, 44)));
    close_->move(edge, top + 105);
    const int detailTop = close_->geometry().bottom() + 18;
    detail_->setGeometry(edge, detailTop, width() - edge * 2, qMax(150, height() - detailTop - edge));
    if (entranceLocked()) {
        for (auto control : entranceControls()) entrancePositions_[control] = control->pos();
        applyEntranceControls();
        emit loginReveal(loginPanelRect(), entranceLoginOpacity_);
    }
    layoutCompanion();
}
void Archive::layoutCompanion() {
    if (!companion_) return;
    const bool visible = isVisible() && !entranceLocked() && !detailOpen_ && inspector_->isVisible();
    companion_->setSceneActive(visible);
    companion_->setVisible(visible);
    if (!visible) return;
    const QPoint line = fileMeta_->mapTo(this, QPoint());
    companion_->placeOnLine(QPointF(line.x() + fileMeta_->width() - 43, line.y() + .5), width() < 1000 ? 94 : 106);
    companion_->raise();
}
void Archive::showEvent(QShowEvent *event) {
    QOpenGLWidget::showEvent(event);
    layoutCompanion();
}
void Archive::hideEvent(QHideEvent *event) {
    companion_->setSceneActive(false);
    QOpenGLWidget::hideEvent(event);
}
bool Archive::eventFilter(QObject *object, QEvent *event) {
    if (companion_ && (object == fileMeta_ || object == inspector_) &&
        (event->type() == QEvent::Move || event->type() == QEvent::Resize || event->type() == QEvent::Show || event->type() == QEvent::Hide))
        layoutCompanion();
    return QOpenGLWidget::eventFilter(object, event);
}
void Archive::resizeEvent(QResizeEvent *event) {
    QOpenGLWidget::resizeEvent(event);
    layoutControls();
    if (entranceStage_ == EntranceStage::Entering) {
        entranceStage_ = EntranceStage::Login;
        renderBackground();
        entranceVertices_ = vertices_;
        entranceStage_ = EntranceStage::Entering;
    }
    renderBackground();
}

void Archive::rebuildLabels() {
    const int bucket = int(std::floor(cameraSlot_ / 48.)) * 48;
    if (!labelsDirty_ && labelBucket_ == bucket)
        return;
    labelBucket_ = bucket;
    labelsDirty_ = false;
    const int first = qMax(0, bucket - 48), last = bucket + 96;
    QList<QPair<int, int>> entries;
    for (int category = 0; category < groups_.size(); ++category)
        for (int slot = first; slot < qMin(last, int(groups_[category].size())); ++slot)
            entries.append({category, slot});
    const int columns = qMax(1, qMin(8, int(entries.size()))), rows = qMax(1, (int(entries.size()) + columns - 1) / columns);
    labelAtlas_ = QImage(columns * 512, rows * 48, QImage::Format_RGBA8888);
    labelAtlas_.fill(Qt::transparent);
    QPainter painter(&labelAtlas_);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setFont(type(28, 600));
    painter.setPen(QColor("#A7AAB5"));
    labelCells_.clear();
    for (int index = 0; index < entries.size(); ++index) {
        const auto key = entries[index];
        const QRect cell(index % columns * 512, index / columns * 48, 512, 48);
        const auto title = groups_[key.first][key.second]["label"].toString();
        painter.drawText(cell.adjusted(14, 0, -14, 0), Qt::AlignLeft | Qt::AlignVCenter,
            painter.fontMetrics().elidedText(title, Qt::ElideRight, 484));
        labelCells_[key] = QRectF((cell.x() + .5) / labelAtlas_.width(), (cell.y() + .5) / labelAtlas_.height(),
            (cell.width() - 1.) / labelAtlas_.width(), (cell.height() - 1.) / labelAtlas_.height());
    }
    textureDirty_ = true;
}

void Archive::renderBackground() {
    QElapsedTimer measured;
    measured.start();
    if (size().isEmpty())
        return;
    vertices_.clear();
    auto vertex = [&](QPointF point, QColor color) {
        return Vertex{float(point.x()),      float(point.y()),     float(color.redF()),
                      float(color.greenF()), float(color.blueF()), float(color.alphaF()), -1, -1};
    };
    auto quad = [&](const QPolygonF &points, const QList<QColor> &colors) {
        for (int index : {0, 1, 2, 0, 2, 3})
            vertices_.append(vertex(points[index], colors[index]));
    };
    auto solid = [&](const QPolygonF &points, QColor color) { quad(points, {color, color, color, color}); };
    if (entranceStage_ == EntranceStage::Login) {
        solid({{0, 0}, {double(width()), 0}, {double(width()), double(height())}, {0, double(height())}}, QColor("#0E1015"));
        plates_.clear();
        homeVertexCount_ = vertices_.size();
        geometryDirty_ = true;
        return;
    }
    rebuildLabels();
    quad({{0, 0}, {double(width()), 0}, {double(width()), double(height())}, {0, double(height())}},
         {QColor("#0F1014"), QColor("#262A34"), QColor("#2A2E38"), QColor("#262A34")});
    const double scale = qMax(width() / 1320., height() / 780.);
    auto project = [&](double u, double v, double z) {
        double lens = 1. / qBound(.74, 1. + (u * .56 - v) / 4800., 1.33);
        return QPointF(width() * .485 + lens * scale * (u * .98 + v * .58),
                       height() * .455 + lens * scale * (-u * .39 + v * .40 - z));
    };
    plates_.clear();
    const auto &groups = groups_;
    int lastSlot = 40;
    for (const auto &group : groups)
        lastSlot = qMax(lastSlot, int(group.size()) + 32);
    for (int worldBank = -4; worldBank < 8; ++worldBank) {
        double bank = worldBank - cameraBank_, u = bank * 310 - 233;
        for (int slot = -32; slot <= lastSlot; ++slot) {
            double v = (slot - cameraSlot_) * 48 + bank * 17;
            bool picked = worldBank == category_ && slot == selected_[category_];
            double distance = std::abs(bank);
            double amplitude = distance < 1 ? 87 - 34 * distance : 53 - 34 * qMin(1., distance - 1);
            double wave = (slot - cameraSlot_ + .8 + bank * .76) / 6.7;
            double plateHeight = 77 + std::exp(-wave * wave) * amplitude + (picked ? 24 : 0);
            QPolygonF top{project(u, v, plateHeight), project(u + 287, v, plateHeight),
                          project(u + 287, v + 30, plateHeight), project(u, v + 30, plateHeight)};
            QPolygonF base{project(u, v, 0), project(u + 287, v, 0), project(u + 287, v + 30, 0),
                           project(u, v + 30, 0)};
            QPolygonF hit{top[0], top[1], top[2], base[2], base[3], base[0]};
            if (!hit.boundingRect().intersects(rect()))
                continue;
            plates_ << Plate{top, base, hit, v - u * .56, worldBank, slot};
        }
    }
    std::sort(plates_.begin(), plates_.end(),
              [](const Plate &a, const Plate &b) { return a.depth < b.depth; });
    for (const auto &plate : plates_) {
        const auto &a = plate.top;
        const auto &b = plate.base;
        auto m3 = a[3] + (b[3] - a[3]) * .52, m2 = a[2] + (b[2] - a[2]) * .52;
        quad({a[2], a[3], m3, m2},
             {QColor("#2A2E38"), QColor("#2A2E38"), QColor("#8C6BFF"), QColor("#8C6BFF")});
        quad({m2, m3, b[3], b[2]},
             {QColor("#8C6BFF"), QColor("#8C6BFF"), QColor("#8C6BFF"), QColor("#8C6BFF")});
        quad({a[0], a[3], b[3], b[0]},
             {QColor("#2A2E38"), QColor("#2A2E38"), QColor("#8C6BFF"), QColor("#8C6BFF")});
        quad(a, {QColor("#1A1D25"), QColor("#232733"), QColor("#2B3040"), QColor("#1A1D25")});
        for (int n = 0; n < 4; ++n) {
            auto p = a[n], q = a[(n + 1) % 4], d = q - p;
            double length = std::hypot(d.x(), d.y());
            QPointF normal(-d.y() / length * .3, d.x() / length * .3);
            solid({p + normal, q + normal, q - normal, p - normal}, QColor(140, 107, 255, 90));
        }
        const auto cell = labelCells_.constFind({plate.category, plate.slot});
        if (cell != labelCells_.cend()) {
            const auto uv = cell.value();
            const QList<QPointF> coordinates{uv.topLeft(), uv.topRight(), uv.bottomRight(), uv.bottomLeft()};
            for (int index : {0, 1, 2, 0, 2, 3}) {
                const auto point = a[index], texel = coordinates[index];
                vertices_.append(Vertex{float(point.x()), float(point.y()), 1, 1, 1, 1, float(texel.x()), float(texel.y())});
            }
        }
    }
    homeVertexCount_ = vertices_.size();
    if (entranceStage_ == EntranceStage::Entering) vertices_ += entranceVertices_;
    geometryDirty_ = true;
    if (profiling)
        profileBuildMs.append(measured.nsecsElapsed() / 1e6);
}
Archive::~Archive() { cleanupGL(); }
void Archive::cleanupGL() {
    if (!context())
        return;
    disconnect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &Archive::cleanupGL);
    makeCurrent();
    buffer_.destroy();
    if (labelTexture_) glDeleteTextures(1, &labelTexture_);
    labelTexture_ = 0;
    program_.reset();
    doneCurrent();
}
void Archive::initializeGL() {
    initializeOpenGLFunctions();
    renderer_ = QString::fromLatin1(reinterpret_cast<const char *>(glGetString(GL_RENDERER)));
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &Archive::cleanupGL, Qt::DirectConnection);
    program_ = std::make_unique<QOpenGLShaderProgram>();
    const char *vertexSource = R"(
        attribute highp vec2 position;
        attribute lowp vec4 color;
        attribute highp vec2 textureCoordinate;
        uniform highp vec2 viewport;
        varying lowp vec4 tint;
        varying highp float y;
        varying highp vec2 uv;
        void main(){ gl_Position=vec4(position.x/viewport.x*2.0-1.0,1.0-position.y/viewport.y*2.0,0.0,1.0); tint=color; y=position.y/viewport.y; uv=textureCoordinate; }
    )";
    const char *fragmentSource = R"(
        varying lowp vec4 tint;
        varying highp float y;
        varying highp vec2 uv;
        uniform sampler2D labels;
        uniform lowp float sceneOpacity;
        uniform lowp float sceneVeil;
        void main(){
            float veil = y < .18 ? mix(225.0/255.0,128.0/255.0,y/.18) : y < .42 ? mix(128.0/255.0,0.0,(y-.18)/.24) : y < .72 ? 0.0 : mix(0.0,41.0/255.0,(y-.72)/.28);
            vec4 surface = uv.x >= 0.0 ? texture2D(labels,uv) : tint;
            gl_FragColor=vec4(mix(surface.rgb,vec3(238.0,233.0,227.0)/255.0,veil*sceneVeil),surface.a*sceneOpacity);
        }
    )";
    bool ok = program_->addShaderFromSourceCode(QOpenGLShader::Vertex, vertexSource) &&
              program_->addShaderFromSourceCode(QOpenGLShader::Fragment, fragmentSource) && program_->link();
    if (!ok)
        throw Failure("档案 GPU 渲染初始化失败：" + program_->log());
    buffer_.create();
    glGenTextures(1, &labelTexture_);
    textureDirty_ = true;
    geometryDirty_ = true;
}
void Archive::paintGL() {
    ++paintedFrames;
    if (profiling && (motion_.state() == QAbstractAnimation::Running || entranceMotion_.state() == QAbstractAnimation::Running))
        profilePaintTimes.append(profileClock.nsecsElapsed() / 1e6);
    if (vertices_.isEmpty())
        renderBackground();
    QOpenGLPaintDevice paintDevice(size() * devicePixelRatioF());
    paintDevice.setDevicePixelRatio(devicePixelRatioF());
    QPainter painter(&paintDevice);
    painter.beginNativePainting();
    glViewport(0, 0, qRound(width() * devicePixelRatioF()), qRound(height() * devicePixelRatioF()));
    glClearColor(.058f, .062f, .078f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    program_->bind();
    program_->setUniformValue("viewport", QVector2D(width(), height()));
    program_->setUniformValue("labels", 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, labelTexture_);
    if (textureDirty_ && !labelAtlas_.isNull()) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, labelAtlas_.width(), labelAtlas_.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, labelAtlas_.constBits());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        textureDirty_ = false;
    }
    buffer_.bind();
    if (geometryDirty_) {
        buffer_.allocate(vertices_.constData(), int(vertices_.size() * sizeof(Vertex)));
        geometryDirty_ = false;
    }
    int pos = program_->attributeLocation("position"), color = program_->attributeLocation("color"), uv = program_->attributeLocation("textureCoordinate");
    program_->enableAttributeArray(pos);
    program_->setAttributeBuffer(pos, GL_FLOAT, 0, 2, sizeof(Vertex));
    program_->enableAttributeArray(color);
    program_->setAttributeBuffer(color, GL_FLOAT, 2 * sizeof(float), 4, sizeof(Vertex));
    program_->enableAttributeArray(uv);
    program_->setAttributeBuffer(uv, GL_FLOAT, 6 * sizeof(float), 2, sizeof(Vertex));
    program_->setUniformValue("sceneOpacity", 1.f);
    program_->setUniformValue("sceneVeil", entranceStage_ == EntranceStage::Login ? 0.f : 1.f);
    glDrawArrays(GL_TRIANGLES, 0, homeVertexCount_);
    if (vertices_.size() > homeVertexCount_) {
        program_->setUniformValue("sceneOpacity", float(entranceLoginOpacity_));
        program_->setUniformValue("sceneVeil", 0.f);
        glDrawArrays(GL_TRIANGLES, homeVertexCount_, GLsizei(vertices_.size() - homeVertexCount_));
    }
    program_->disableAttributeArray(pos);
    program_->disableAttributeArray(color);
    program_->disableAttributeArray(uv);
    glBindTexture(GL_TEXTURE_2D, 0);
    buffer_.release();
    program_->release();
    painter.endNativePainting();
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    painter.setOpacity(entranceBrand());
    if (detailOpen_)
        painter.fillRect(rect(), QColor(10, 11, 15, 200));
    int edge = qBound(24, qRound(width() * .032), 64), top = height() <= 760 ? 22 : 30;
    const auto drawShadowText = [&](const QPointF &pos, const QString &str, const QColor &fg) {
        painter.setPen(QColor(8, 10, 16, 155));
        painter.drawText(pos + QPointF(0, 1.5), str);
        painter.setPen(fg);
        painter.drawText(pos, str);
    };
    painter.setFont(displayType(qBound(28, qRound(width() * .031), 46), 700));
    drawShadowText(QPointF(edge, top + 38), "FBW–X", QColor("#F6F5F0"));
    painter.setFont(displayType(qBound(13, qRound(width() * .0135), 19), 600));
    drawShadowText(QPointF(edge, top + 60), "AGENT OS · DIRECTOR", QColor("#D2C5FF"));
    painter.setFont(type(12, 500, true));
    if (!entranceLocked() || entranceStage_ == EntranceStage::Entering)
        drawShadowText(QPointF(edge, top + 82), text(current_, "title"), QColor("#D5D7E0"));
    if (entranceStage_ == EntranceStage::Login) return;
    if (detailOpen_) return;
    auto items = groups_.value(category_);
    int bottom = height() - (height() <= 760 ? 18 : 24);
    painter.setFont(type(12, 600));
    drawShadowText(QPointF(edge, bottom - 56), "档案选择", QColor("#A4A8B8"));
    painter.setFont(displayType(44, 600));
    drawShadowText(QPointF(edge, bottom - 8),
                   QString("%1").arg(items.isEmpty() ? 0 : selected_[category_] + 1, 2, 10, QChar('0')),
                   QColor("#F5F4F0"));
    painter.setFont(type(13, 500, true));
    drawShadowText(QPointF(edge + 64, bottom - 11), QString("/ %1").arg(items.size(), 2, 10, QChar('0')),
                   QColor("#9EA3B5"));
}
void Archive::moveCamera(int category, int index, bool animate) {
    if (category < 0 || category >= groups_.size()) return;
    motion_.stop();
    category_ = category;
    const int count = groups_[category].size();
    selected_[category] = count ? (index % count + count) % count : 0;
    startBank_ = cameraBank_;
    startSlot_ = cameraSlot_;
    endBank_ = category;
    endSlot_ = selected_[category];
    refreshRecords();
    if (animate && (std::abs(startBank_ - endBank_) > .001 || std::abs(startSlot_ - endSlot_) > .001))
        motion_.start();
    else {
        cameraBank_ = endBank_;
        cameraSlot_ = endSlot_;
        renderBackground();
    }
    update();
}
void Archive::select(int index, bool animate) {
    if (!groups_.value(category_).isEmpty()) moveCamera(category_, index, animate);
}
void Archive::changeCategory(int category) {
    if (category < 0 || category >= groups_.size()) return;
    closeRecord();
    moveCamera(category, selected_[category]);
}
void Archive::showRecord() {
    auto items = records(category_);
    if (items.isEmpty())
        return;
    auto record = items[selected_[category_]];
    detailOpen_ = true;
    layoutCompanion();
    motion_.stop();
    cameraBank_ = category_;
    cameraSlot_ = selected_[category_];
    renderBackground();
    navigation_->hide();
    chat_->hide();
    progress_->hide();
    connection_->hide();
    inspector_->hide();
    left_->hide();
    right_->hide();
    close_->show();
    while (auto item = detail_->layout()->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    auto preview = new QFrame(detail_);
    preview->setObjectName("recordPane");
    auto previewLayout = new QVBoxLayout(preview);
    previewLayout->addWidget(copy(text(record, "number") + "　 /　" + categories[category_], preview, 19, 700));
    auto mid = text(record, "media_id");
    QString path;
    if (!mid.isEmpty()) {
        try {
            path = store_.mediaPath(mid, text(current_, "id"));
        } catch (const std::exception &) {
        }
    }
    QImage image(path);
    if (!image.isNull()) {
        auto picture = new QLabel(preview);
        picture->setAlignment(Qt::AlignCenter);
        picture->setPixmap(QPixmap::fromImage(image).scaled(
            QSize(qMax(300, width() / 2 - 100), qMax(160, detail_->height() - 80)), Qt::KeepAspectRatio,
            Qt::SmoothTransformation));
        previewLayout->addWidget(picture, 1);
        previewLayout->addWidget(makeButton("查看原图 ↗", preview, [this, image] {
            QDialog dialog(this);
            dialog.setWindowTitle("原图");
            dialog.resize(1000, 750);
            auto layout = new QVBoxLayout(&dialog);
            auto scroll = new QScrollArea;
            auto label = new QLabel;
            label->setPixmap(QPixmap::fromImage(image));
            scroll->setWidget(label);
            layout->addWidget(scroll);
            dialog.exec();
        }));
    } else {
        auto document = new QPlainTextEdit(preview);
        document->setReadOnly(true);
        document->setPlainText(text(record, "text").isEmpty() ? text(record, "desc") : text(record, "text"));
        previewLayout->addWidget(document, 1);
    }
    auto infoScroll = new QScrollArea(detail_);
    infoScroll->setWidgetResizable(true);
    infoScroll->setFrameShape(QFrame::NoFrame);
    auto info = new QFrame;
    info->setObjectName("recordPane");
    auto infoLayout = new QVBoxLayout(info);
    infoLayout->setContentsMargins(26, 24, 26, 24);
    infoLayout->setSpacing(16);
    infoLayout->addWidget(copy(text(record, "number") + "　·　" + text(record, "meta"), info, 14));
    infoLayout->addWidget(copy(text(record, "title"), info, 30, 800));
    infoLayout->addWidget(copy(text(record, "desc"), info));
    auto fields = new QTextBrowser(info);
    fields->setMinimumWidth(0);
    QString html;
    auto values = record["fields"].toObject();
    for (auto it = values.begin(); it != values.end(); ++it)
        html += "<p><b>" + it.key().toHtmlEscaped() + "</b></p><p>" +
                it.value().toString().toHtmlEscaped().replace("\n", "<br>") + "</p>";
    fields->setHtml(html);
    infoLayout->addWidget(fields, 1);
    infoLayout->addWidget(
        makeButton("在工作区修改 ↗", info, [this] { emit stageRequested(workspaceStages[category_]); }));
    detail_->layout()->addWidget(preview);
    infoScroll->setWidget(info);
    detail_->layout()->addWidget(infoScroll);
    auto layout = qobject_cast<QHBoxLayout *>(detail_->layout());
    layout->setStretch(0, 135);
    layout->setStretch(1, 95);
    detail_->show();
    layoutControls();
    update();
}
void Archive::closeRecord() {
    detailOpen_ = false;
    detail_->hide();
    close_->hide();
    inspector_->show();
    navigation_->show();
    chat_->show();
    progress_->show();
    connection_->show();
    left_->setVisible(category_ > 0);
    right_->setVisible(category_ < 3);
    layoutCompanion();
    update();
}
void Archive::showIndex() {
    QDialog dialog(this);
    dialog.setWindowTitle("档案索引");
    dialog.resize(860, 640);
    auto layout = new QVBoxLayout(&dialog);
    auto tools = new QHBoxLayout;
    auto project = new QComboBox;
    for (const auto &value : projects_) {
        auto item = value.toObject();
        project->addItem(text(item, "title"), text(item, "id"));
    }
    project->setCurrentIndex(project->findData(text(current_, "id")));
    tools->addWidget(project, 1);
    auto create = new QPushButton("新建项目");
    tools->addWidget(create);
    auto import = new QPushButton("导入剧本");
    tools->addWidget(import);
    layout->addLayout(tools);
    auto search = new QLineEdit;
    search->setPlaceholderText("搜索当前项目的剧本、分镜、素材和任务");
    layout->addWidget(search);
    auto list = new QTreeWidget;
    list->setHeaderLabels({"档案", "名称", "分类", "状态"});
    list->setRootIsDecorated(false);
    layout->addWidget(list, 1);
    auto fill = [&] {
        list->clear();
        for (int category = 0; category < 4; ++category) {
            auto items = records(category);
            for (int i = 0; i < items.size(); ++i) {
                auto item = items[i];
                QString title = text(item, "id") + text(item, "title") + text(item, "meta");
                if (!title.contains(search->text(), Qt::CaseInsensitive))
                    continue;
                auto row = new QTreeWidgetItem(
                    list, {category == 1 ? text(item, "id") : text(item, "number"), text(item, "title"), categories[category], text(item, "meta")});
                row->setData(0, Qt::UserRole, category);
                row->setData(1, Qt::UserRole, i);
            }
        }
        list->resizeColumnToContents(0);
        list->resizeColumnToContents(1);
    };
    fill();
    connect(search, &QLineEdit::textChanged, &dialog, [&] { fill(); });
    connect(project, &QComboBox::activated, &dialog, [&](int index) {
        emit projectChosen(project->itemData(index).toString());
        fill();
    });
    connect(create, &QPushButton::clicked, &dialog, [&] {
        dialog.accept();
        emit newProject();
    });
    connect(import, &QPushButton::clicked, &dialog, [&] {
        emit importScript();
        fill();
    });
    connect(list, &QTreeWidget::itemActivated, &dialog, [&](QTreeWidgetItem *row, int) {
        int category = row->data(0, Qt::UserRole).toInt(), index = row->data(1, Qt::UserRole).toInt();
        dialog.accept();
        changeCategory(category);
        select(index, false);
        showRecord();
    });
    dialog.exec();
}
void Archive::showReference() {
    QDialog dialog(this);
    dialog.setWindowTitle("参考分析");
    dialog.resize(1100, 780);
    auto layout = new QVBoxLayout(&dialog);
    auto tabs = new QTabWidget;
    layout->addWidget(tabs);
    auto root = QCoreApplication::applicationDirPath() + "/reference";
    Object data;
    try {
        data = readJson(root + "/analysis.json");
    } catch (const std::exception &) {
    }
    for (auto it = data.begin(); it != data.end(); ++it) {
        auto section = it.value().toObject();
        auto scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        auto page = new QWidget;
        auto content = new QVBoxLayout(page);
        content->addWidget(copy(section["name"].toString(it.key()), page, 26, 800));
        content->addWidget(copy(section["desc"].toString(), page));
        for (const auto &value : section["events"].toArray()) {
            auto event = value.toObject();
            content->addWidget(copy(text(event, "title"), page, 19, 700));
            content->addWidget(copy(text(event, "note"), page));
            auto frames = new QGridLayout;
            int frameIndex = 0;
            int columns = qMax(1, (dialog.width() - 80) / 180);
            for (const auto &frame : event["frames"].toArray()) {
                QString path = root + "/" + it.key() + "-" + QString::number(frame.toInt()) + ".webp";
                QPixmap image(path);
                if (image.isNull())
                    continue;
                auto button = new QPushButton;
                button->setIcon(QIcon(image));
                button->setIconSize(QSize(144, 81));
                button->setToolTip("f" + QString::number(frame.toInt()));
                frames->addWidget(button, frameIndex / columns, frameIndex % columns);
                ++frameIndex;
                connect(button, &QPushButton::clicked, &dialog, [&, image] {
                    QDialog preview(&dialog);
                    preview.resize(1080, 680);
                    auto l = new QVBoxLayout(&preview);
                    auto label = new QLabel;
                    label->setPixmap(image.scaled(1040, 620, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                    label->setAlignment(Qt::AlignCenter);
                    l->addWidget(label);
                    preview.exec();
                });
            }
            content->addLayout(frames);
        }
        content->addStretch();
        scroll->setWidget(page);
        tabs->addTab(scroll, section["name"].toString(it.key()));
    }
    auto videoPage = new QWidget;
    auto videoLayout = new QVBoxLayout(videoPage);
    auto load = new QPushButton("加载参考视频");
    load->setObjectName("loadReferenceVideo");
    videoLayout->addWidget(load, 0, Qt::AlignLeft);
    auto video = new QVideoWidget;
    video->setMinimumHeight(260);
    videoLayout->addWidget(video, 1);
    QMediaPlayer player;
    QAudioOutput audio;
    player.setVideoOutput(video);
    player.setAudioOutput(&audio);
    auto seek = new QSlider(Qt::Horizontal);
    videoLayout->addWidget(seek);
    auto controls = new QHBoxLayout;
    auto previous = new QPushButton("← 上一帧");
    auto play = new QPushButton("播放");
    auto next = new QPushButton("下一帧 →");
    auto clock = copy("00:00:00:00", videoPage, 14);
    controls->addWidget(previous);
    controls->addWidget(play);
    controls->addWidget(next);
    controls->addStretch();
    controls->addWidget(clock);
    videoLayout->addLayout(controls);
    double fps = 30;
    connect(load, &QPushButton::clicked, &dialog, [&] {
        auto file =
            QFileDialog::getOpenFileName(&dialog, "加载参考视频", {}, "视频 (*.mp4 *.mov *.mkv *.webm)");
        if (!file.isEmpty()) {
            player.setSource(QUrl::fromLocalFile(file));
            load->setText(QFileInfo(file).fileName());
        }
    });
    connect(&player, &QMediaPlayer::metaDataChanged, &dialog, [&] {
        auto rate = player.metaData().value(QMediaMetaData::VideoFrameRate).toDouble();
        if (rate > 0)
            fps = rate;
    });
    connect(&player, &QMediaPlayer::durationChanged, &dialog,
            [&](qint64 duration) { seek->setRange(0, int(qMin(duration, qint64(INT_MAX)))); });
    connect(&player, &QMediaPlayer::positionChanged, &dialog, [&](qint64 position) {
        if (!seek->isSliderDown())
            seek->setValue(int(position));
        clock->setText(timecode(position / 1000., qMax(1, qRound(fps))));
    });
    connect(seek, &QSlider::sliderMoved, &dialog, [&](int position) { player.setPosition(position); });
    connect(play, &QPushButton::clicked, &dialog, [&] {
        if (player.playbackState() == QMediaPlayer::PlayingState)
            player.pause();
        else
            player.play();
    });
    connect(&player, &QMediaPlayer::playbackStateChanged, &dialog, [&](QMediaPlayer::PlaybackState state) {
        play->setText(state == QMediaPlayer::PlayingState ? "暂停" : "播放");
    });
    connect(previous, &QPushButton::clicked, &dialog, [&] {
        player.pause();
        player.setPosition(qMax(qint64(0), player.position() - qRound64(1000 / fps)));
    });
    connect(next, &QPushButton::clicked, &dialog, [&] {
        player.pause();
        player.setPosition(qMin(player.duration(), player.position() + qRound64(1000 / fps)));
    });
    connect(&player, &QMediaPlayer::errorOccurred, &dialog,
            [&](QMediaPlayer::Error, const QString &message) { clock->setText(message); });
    tabs->addTab(videoPage, "视频查看");
    dialog.exec();
    player.stop();
}
void Archive::mousePressEvent(QMouseEvent *event) {
    if (entranceLocked()) { event->ignore(); return; }
    if (detailOpen_ || (event->button() != Qt::LeftButton && event->button() != Qt::MiddleButton)) return;
    pressed_ = true;
    dragging_ = false;
    pressPoint_ = event->position();
    dragBank_ = cameraBank_;
    dragSlot_ = cameraSlot_;
    event->accept();
}
void Archive::mouseReleaseEvent(QMouseEvent *event) {
    if (!pressed_) return;
    pressed_ = false;
    if (dragging_) {
        dragging_ = false;
        const int category = qBound(0, qRound(cameraBank_), 3);
        const int index = qBound(0, qRound(cameraSlot_), qMax(0, int(groups_[category].size()) - 1));
        moveCamera(category, index);
        setCursor(Qt::ArrowCursor);
        return;
    }
    if (event->button() != Qt::LeftButton) return;
    for (auto it = plates_.crbegin(); it != plates_.crend(); ++it) {
        if (!it->hit.containsPoint(event->position(), Qt::OddEvenFill))
            continue;
        if (it->category >= 0 && it->category < groups_.size() && it->slot >= 0 &&
            it->slot < groups_[it->category].size()) {
            if (it->category == category_ && it->slot == selected_[category_])
                showRecord();
            else
                moveCamera(it->category, it->slot);
        }
        break;
    }
}
void Archive::mouseMoveEvent(QMouseEvent *event) {
    if (pressed_ && !detailOpen_) {
        const auto delta = event->position() - pressPoint_;
        if (!dragging_ && delta.manhattanLength() >= QApplication::startDragDistance()) {
            dragging_ = true;
            motion_.stop();
        }
        if (dragging_) {
            const double scale = qMax(width() / 1320., height() / 780.);
            const double a = -313.66 * scale, b = -27.84 * scale, c = 114.1 * scale, d = -19.2 * scale;
            const double determinant = a * d - b * c;
            int count = 0;
            for (const auto &group : groups_) count = qMax(count, int(group.size()));
            cameraBank_ = qBound(-.35, dragBank_ + (delta.x() * d - delta.y() * b) / determinant, 3.35);
            cameraSlot_ = qBound(0., dragSlot_ + (a * delta.y() - c * delta.x()) / determinant, double(qMax(0, count - 1)));
            renderBackground();
            update();
            setCursor(Qt::ClosedHandCursor);
            return;
        }
    }
    bool hit = false;
    for (auto it = plates_.crbegin(); it != plates_.crend(); ++it) {
        if (!it->hit.containsPoint(event->position(), Qt::OddEvenFill))
            continue;
        hit =
            it->category >= 0 && it->category < groups_.size() && it->slot >= 0 && it->slot < groups_[it->category].size();
        break;
    }
    setCursor(hit ? Qt::PointingHandCursor : Qt::ArrowCursor);
}
void Archive::keyPressEvent(QKeyEvent *event) {
    if (entranceLocked()) { event->ignore(); return; }
    if (event->key() == Qt::Key_Left)
        changeCategory((category_ + 3) % 4);
    else if (event->key() == Qt::Key_Right)
        changeCategory((category_ + 1) % 4);
    else if (event->key() == Qt::Key_Up)
        select(selected_[category_] - 1);
    else if (event->key() == Qt::Key_Down)
        select(selected_[category_] + 1);
    else if (event->key() == Qt::Key_Escape)
        closeRecord();
    else if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
        showRecord();
    else
        QWidget::keyPressEvent(event);
}
void Archive::wheelEvent(QWheelEvent *event) {
    if (entranceLocked()) { event->ignore(); return; }
    const int delta = event->angleDelta().y() ? event->angleDelta().y() : event->pixelDelta().y() * 3;
    if (!delta) { event->ignore(); return; }
    wheelUnits_ += delta;
    const int steps = -wheelUnits_ / 120;
    wheelUnits_ %= 120;
    if (steps) select(selected_[category_] + steps);
    event->accept();
}
