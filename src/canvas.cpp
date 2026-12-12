#include "canvas.h"
#include "engine.h"
#include "model-selection.h"
#include <QtConcurrent>
#include <QSvgRenderer>
#include <cmath>
namespace {
QString str(const Object &o, const char *key) { return o[key].toString(); }
QString typeName(const QString &type) {
    return type == "image"    ? "图像生成"
           : type == "video"  ? "视频镜头"
           : type == "asset"  ? "参考素材"
           : type == "layout" ? "分镜版式"
                              : "创作提示";
}
QString newMediaId() { return QUuid::createUuid().toString(QUuid::Id128); }
class CanvasCard : public QGraphicsItem {
  public:
    Object node;
    QPixmap preview;
    CanvasCard(Object value, QPixmap image) : node(std::move(value)), preview(std::move(image)) {
        setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges);
        setCacheMode(DeviceCoordinateCache);
        setPos(node["x"].toDouble(), node["y"].toDouble());
        setData(0, node["id"].toString());
        setZValue(1);
    }
    QRectF boundingRect() const override { return {-7, -3, 294, 228}; }
    void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override {
        p->setRenderHint(QPainter::Antialiasing);
        auto data = node["data"].toObject();
        p->setPen(QPen(isSelected() ? QColor("#8C6BFF") : QColor("#2E323D"), isSelected() ? 2 : 1));
        p->setBrush(QColor("#1E2129"));
        p->drawRoundedRect(QRectF(0, 0, 280, 220), 5, 5);
        p->setPen(QColor("#A7AAB5"));
        QFont f("Resource Han Rounded CN");
        f.setPixelSize(10);
        f.setStyleStrategy(QFont::StyleStrategy(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
        p->setFont(f);
        p->drawText(QRectF(16, 13, 248, 18), Qt::AlignLeft, typeName(str(node, "type")) + "  /  FBW–X");
        f.setPixelSize(15);
        f.setWeight(QFont::DemiBold);
        p->setFont(f);
        p->setPen(QColor("#E8E7E3"));
        p->drawText(QRectF(16, 39, 248, 24), Qt::AlignLeft,
                    QFontMetrics(f).elidedText(str(data, "name"), Qt::ElideRight, 246));
        QRectF area(12, 76, 256, 112);
        p->setPen(Qt::NoPen);
        p->setBrush(QColor("#262A34"));
        p->drawRect(area);
        if (!preview.isNull()) {
            auto size = preview.size().scaled(area.size().toSize(), Qt::KeepAspectRatio);
            QRectF target(QPointF(), size);
            target.moveCenter(area.center());
            p->drawPixmap(target, preview, preview.rect());
        } else {
            f.setPixelSize(12);
            f.setWeight(QFont::Normal);
            p->setFont(f);
            p->setPen(QColor("#A7AAB5"));
            p->drawText(
                area.adjusted(10, 8, -10, -8), Qt::TextWordWrap | Qt::AlignTop,
                str(data, "text").isEmpty()
                    ? (node["type"] == "asset" ? "导入素材后在此预览" : "选择节点，在右侧完善创作内容")
                    : str(data, "text").left(100));
        }
        f.setPixelSize(10);
        f.setWeight(QFont::Normal);
        p->setFont(f);
        p->setPen(QColor("#8F93A0"));
        QString state = data["generation_state"].toString();
        QString note = state == "completed" ? "已完成 · 待选择"
                       : state == "running" ? "生成中"
                       : state == "queued"  ? "已排队"
                       : state == "error"   ? "生成未完成"
                                            : "可编辑";
        p->drawText(QRectF(16, 196, 248, 18), note);
        p->setPen(QPen(QColor("#8F93A0"), 1.3));
        p->setBrush(QColor("#1E2129"));
        p->drawEllipse(QPointF(0, 111), 5, 5);
        p->drawEllipse(QPointF(280, 111), 5, 5);
    }
};
class Change : public QUndoCommand {
    Object before_, after_;
    std::function<void(Object)> apply_;

  public:
    Change(Object before, Object after, QString name, std::function<void(Object)> apply)
        : QUndoCommand(name), before_(before), after_(after), apply_(std::move(apply)) {}
    void undo() override { apply_(before_); }
    void redo() override { apply_(after_); }
};
Object replaceMedia(Object doc, const QString &before, const Object &after) {
    std::function<QJsonValue(QJsonValue)> replace = [&](QJsonValue v) -> QJsonValue {
        if (v.isObject()) {
            auto o = v.toObject();
            if (o["id"] == before && o.contains("mime"))
                return after;
            for (auto i = o.begin(); i != o.end(); ++i)
                i.value() = replace(i.value());
            return o;
        }
        if (v.isArray()) {
            Array a;
            for (auto x : v.toArray())
                a.append(replace(x));
            return a;
        }
        if (v.isString() && v.toString() == before)
            return after["id"];
        return v;
    };
    return replace(doc).toObject();
}
} // namespace
class CanvasView : public QGraphicsView {
  public:
    std::function<void()> moved, changed;
    std::function<void(QString, QString)> linked;
    std::function<void(QStringList)> files;
    QString wireFrom;
    QPoint lastPan;
    bool panning = false;
    Object positions;
    explicit CanvasView(QGraphicsScene *scene, QWidget *parent) : QGraphicsView(scene, parent) {
        setObjectName("manualCanvasView");
        setAccessibleName("镜头画布");
        setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
        setViewportUpdateMode(BoundingRectViewportUpdate);
        setOptimizationFlag(DontSavePainterState, false);
        setDragMode(RubberBandDrag);
        setTransformationAnchor(AnchorUnderMouse);
        setAcceptDrops(true);
        setMinimumSize(360, 350);
        setFrameShape(QFrame::NoFrame);
        setBackgroundBrush(QColor("#121419"));
    }
    void fit() {
        auto r = scene()->itemsBoundingRect();
        if (!r.isEmpty()) {
            fitInView(r.adjusted(-60, -60, 60, 60), Qt::KeepAspectRatio);
            if (transform().m11() > 1.15)
                resetTransform();
        } else
            resetTransform();
    }

  protected:
    void drawBackground(QPainter *p, const QRectF &r) override {
        QGraphicsView::drawBackground(p, r);
        double grid = transform().m11() < .35 ? 100 : 25;
        p->setPen(QPen(QColor("#262A34"), 0));
        for (double x = std::floor(r.left() / grid) * grid; x < r.right(); x += grid)
            for (double y = std::floor(r.top() / grid) * grid; y < r.bottom(); y += grid)
                p->drawPoint(QPointF(x, y));
    }
    void wheelEvent(QWheelEvent *e) override {
        double factor = std::pow(1.0015, e->angleDelta().y());
        const double current = transform().m11();
        const double next = qBound(.15, current * factor, 2.5);
        if ((factor > 1 && next > current) || (factor < 1 && next < current))
            scale(next / current, next / current);
        e->accept();
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::MiddleButton ||
            (e->button() == Qt::LeftButton && e->modifiers().testFlag(Qt::AltModifier))) {
            panning = true;
            lastPan = e->pos();
            setCursor(Qt::ClosedHandCursor);
            e->accept();
            return;
        }
        if (e->button() == Qt::LeftButton) {
            auto card = dynamic_cast<CanvasCard *>(itemAt(e->pos()));
            if (card && card->mapFromScene(mapToScene(e->pos())).x() > 267) {
                wireFrom = str(card->node, "id");
                setCursor(Qt::CrossCursor);
                e->accept();
                return;
            }
        }
        positions = {};
        for (auto item : scene()->items())
            if (auto c = dynamic_cast<CanvasCard *>(item))
                positions[str(c->node, "id")] = Array{c->pos().x(), c->pos().y()};
        QGraphicsView::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (panning) {
            auto d = e->pos() - lastPan;
            horizontalScrollBar()->setValue(horizontalScrollBar()->value() - d.x());
            verticalScrollBar()->setValue(verticalScrollBar()->value() - d.y());
            lastPan = e->pos();
            return;
        }
        QGraphicsView::mouseMoveEvent(e);
        if (e->buttons().testFlag(Qt::LeftButton) && changed)
            changed();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (panning) {
            panning = false;
            unsetCursor();
            return;
        }
        if (!wireFrom.isEmpty()) {
            auto from = wireFrom;
            wireFrom.clear();
            unsetCursor();
            auto card = dynamic_cast<CanvasCard *>(itemAt(e->pos()));
            if (card && linked)
                linked(from, str(card->node, "id"));
            return;
        }
        QGraphicsView::mouseReleaseEvent(e);
        bool difference = false;
        for (auto item : scene()->items())
            if (auto c = dynamic_cast<CanvasCard *>(item)) {
                auto pos = positions[str(c->node, "id")].toArray();
                if (pos.size() == 2 && QPointF(pos[0].toDouble(), pos[1].toDouble()) != c->pos())
                    difference = true;
            }
        if (difference && moved)
            moved();
    }
    void dragEnterEvent(QDragEnterEvent *e) override {
        if (e->mimeData()->hasUrls())
            e->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent *e) override { e->acceptProposedAction(); }
    void dropEvent(QDropEvent *e) override {
        QStringList paths;
        for (auto url : e->mimeData()->urls())
            if (url.isLocalFile())
                paths << url.toLocalFile();
        if (files)
            files(paths);
        e->acceptProposedAction();
    }
};
CanvasWorkspace::CanvasWorkspace(Store &store, Engine &engine, QWidget *parent)
    : QWidget(parent), store_(store), engine_(engine) {
    setObjectName("canvasWorkspace");
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    undo_.setUndoLimit(40);
    auto outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(10);
    auto bar = new QToolBar;
    bar->setMovable(false);
    bar->setStyleSheet("QToolBar{border:0;spacing:5px;}QPushButton{padding:7px 10px;font-size:12px;}");
    auto tool = [&](QString text, std::function<void()> fn) {
        auto b = new QPushButton(text);
        connect(b, &QPushButton::clicked, this, [this, fn] { safe(fn); });
        bar->addWidget(b);
        return b;
    };
    auto add = tool("＋ 添加", [] {});
    auto menu = new QMenu(add);
    for (auto type : {"prompt", "asset", "image", "video", "layout"})
        menu->addAction(typeName(type), this, [this, type] {
            safe([&] {
                if (QString(type) == "asset")
                    importFiles();
                else
                    addNode(type);
            });
        });
    add->setMenu(menu);
    tool("连接", [this] { connectSelected(); });
    tool("分支", [this] { branch(); });
    tool("撤销", [this] { undo_.undo(); });
    tool("重做", [this] { undo_.redo(); });
    tool("适合画布", [this] { view_->fit(); });
    auto more = tool("更多", [] {});
    auto actions = new QMenu(more);
    actions->addAction("删除选中节点", this, [this] { safe([&] { removeSelected(); }); });
    actions->addAction("图像编辑配方", this, [this] { safe([&] { recipe(); }); });
    actions->addAction("导入局部重绘蒙版", this, [this] { safe([&] { mask(); }); });
    actions->addAction("拼图 / 分镜排版", this, [this] { safe([&] { contactSheet(); }); });
    actions->addAction("编辑版式", this, [this] { safe([&] { editLayout(); }); });
    actions->addAction("导出版式 PNG", this, [this] { safe([&] { exportLayout(); }); });
    actions->addSeparator();
    actions->addAction("导入画布文件", this, [this] { safe([&] { importDocument(); }); });
    actions->addAction("导出画布文件", this, [this] { safe([&] { exportDocument(); }); });
    actions->addAction("保存为模板", this, [this] {
        safe([&] {
            auto r = CanvasCore::operation(document(), "template_capture", {{"name", document()["name"]}});
            auto file = QFileDialog::getSaveFileName(this, "保存模板", {}, "画布模板 (*.json)");
            if (!file.isEmpty())
                writeBytes(file, json(r, true));
        });
    });
    more->setMenu(actions);
    auto spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bar->addWidget(spacer);
    tool("项目素材", [this] { useProjectMedia(); });
    sync_ = tool("保存画布", [this] {
        editTimer_.stop();
        editSelected();
        persist();
    });
    outer->addWidget(bar);
    auto splitter = new QSplitter;
    splitter->setChildrenCollapsible(false);
    scene_ = new QGraphicsScene(this);
    scene_->setItemIndexMethod(QGraphicsScene::BspTreeIndex);
    view_ = new CanvasView(scene_, this);
    splitter->addWidget(view_);
    auto inspect = new QScrollArea;
    inspect->setObjectName("canvasInspector");
    inspect->setWidgetResizable(true);
    inspect->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    inspect->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    auto aside = new QWidget;
    aside->setMinimumWidth(260);
    aside->setMaximumWidth(340);
    auto asideLayout = new QVBoxLayout(aside);
    asideLayout->setContentsMargins(0, 0, 0, 0);
    asideLayout->setSpacing(6);
    asideLayout->addWidget(inspect, 1);
    auto panel = new QWidget;
    auto form = new QVBoxLayout(panel);
    form->setContentsMargins(16, 16, 12, 16);
    form->setSpacing(9);
    selectionTitle_ = new QLabel("选择节点");
    selectionTitle_->setStyleSheet("font-size:17px;font-weight:600;color:#E8E7E3;");
    form->addWidget(selectionTitle_);
    preview_ = new QLabel;
    preview_->setFixedHeight(116);
    preview_->setAlignment(Qt::AlignCenter);
    preview_->setStyleSheet("background:#1A1D25;color:#A7AAB5;");
    form->addWidget(preview_);
    name_ = new QLineEdit;
    name_->setPlaceholderText("节点名称");
    name_->setAccessibleName("画布节点名称");
    form->addWidget(name_);
    prompt_ = new QPlainTextEdit;
    prompt_->setPlaceholderText("镜头动作、构图、光线与需要保留的内容…");
    prompt_->setMinimumHeight(105);
    prompt_->setMaximumHeight(180);
    prompt_->setAccessibleName("画布创作提示");
    form->addWidget(prompt_);
    request_ = new QPushButton("查看完整请求");
    request_->setObjectName("canvasPromptRequest");
    connect(request_, &QPushButton::clicked, this, [this] {
        QDialog dialog(this);
        dialog.setWindowTitle(name_->text() + " · 生成请求");
        dialog.resize(860, 720);
        auto layout = new QVBoxLayout(&dialog);
        auto editor = new QPlainTextEdit(prompt_->toPlainText());
        editor->setReadOnly(true);
        editor->setObjectName("canvasPromptRequestText");
        layout->addWidget(editor);
        auto close = new QPushButton("关闭");
        connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
        layout->addWidget(close, 0, Qt::AlignRight);
        dialog.exec();
    });
    form->addWidget(request_);
    auto addCombo = [&](QString label) {
        form->addWidget(new QLabel(label));
        auto c = new QComboBox;
        c->setAccessibleName(label);
        c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        c->setMinimumContentsLength(12);
        form->addWidget(c);
        return c;
    };
    model_ = addCombo("生成模型");
    size_ = addCombo("画幅与尺寸");
    size_->addItem("沿用工具规格", "");
    mode_ = addCombo("生成方式");
    mode_->addItem("自动识别参考", "auto");
    mode_->addItem("纯文字生成", "text");
    mode_->addItem("图像驱动", "image");
    mode_->addItem("多参考生成", "reference");
    format_ = addCombo("输出格式");
    format_->addItems({"provider", "png", "jpeg", "mp4"});
    auto duration = new QHBoxLayout;
    duration->addWidget(new QLabel("时长 / 秒"));
    seconds_ = new QDoubleSpinBox;
    seconds_->setRange(1, 120);
    seconds_->setDecimals(0);
    seconds_->setValue(5);
    duration->addWidget(seconds_);
    form->addLayout(duration);
    references_ = new QListWidget;
    references_->setMaximumHeight(85);
    references_->setAccessibleName("参考关系");
    form->addWidget(new QLabel("输入与参考关系"));
    form->addWidget(references_);
    role_ = addCombo("连线参考用途");
    for (auto pair : QList<QPair<QString, QString>>{{"通用参考", "general"},
                                                    {"角色身份", "subject"},
                                                    {"构图", "composition"},
                                                    {"风格", "style"},
                                                    {"首帧", "first_frame"},
                                                    {"尾帧", "last_frame"},
                                                    {"光线", "lighting"}})
        role_->addItem(pair.first, pair.second);
    auto unlink = new QPushButton("移除选中连线");
    form->addWidget(unlink);
    connect(unlink, &QPushButton::clicked, this, [this] {
        safe([&] {
            auto item = references_->currentItem();
            if (!item)
                return;
            auto doc = document();
            auto edges = doc["edges"].toArray();
            edges.removeAt(item->data(Qt::UserRole).toInt());
            doc["edges"] = edges;
            commit(doc, "移除参考连线");
        });
    });
    generate_ = new QPushButton("检查并准备生成");
    generate_->setProperty("primary", true);
    form->addSpacing(8);
    form->addWidget(generate_);
    connect(generate_, &QPushButton::clicked, this, [this] { safe([&] { generate(); }); });
    quote_ = new QLabel;
    quote_->setWordWrap(true);
    form->addWidget(quote_);
    confirm_ = new QPushButton("确认生成");
    confirm_->hide();
    form->addWidget(confirm_);
    connect(confirm_, &QPushButton::clicked, this, [this] { safe([&] { submit(); }); });
    auto queue = new QPushButton("查看制作队列");
    queue->setObjectName("canvasOpenQueue");
    connect(queue, &QPushButton::clicked, this, [this] {
        const auto type = CanvasCore::node(document(), selected_)["type"].toString();
        emit queueRequested(type == "image" || type == "video" ? type : "all");
    });
    form->addWidget(queue);
    form->addWidget(new QLabel("回写到导演镜头"));
    shots_ = new QComboBox;
    shots_->setMinimumHeight(30);
    shots_->setAccessibleName("回写到导演镜头");
    form->addWidget(shots_);
    auto adopt = new QPushButton("将选中结果加入镜头");
    form->addWidget(adopt);
    connect(adopt, &QPushButton::clicked, this, [this] { safe([&] { this->adopt(); }); });
    form->addStretch();
    inspect->setWidget(panel);
    splitter->addWidget(aside);
    splitter->setStretchFactor(0, 1);
    splitter->setSizes({760, 280});
    outer->addWidget(splitter, 1);
    status_ = new QLabel("拖动节点整理画布 · 滚轮缩放 · 中键平移 · 从右侧圆点拖到目标节点连接");
    status_->setWordWrap(true);
    status_->setStyleSheet("color:#A7AAB5;font-size:11px;");
    outer->addWidget(status_);
    editTimer_.setSingleShot(true);
    editTimer_.setInterval(450);
    connect(&editTimer_, &QTimer::timeout, this, [this] { safe([&] { editSelected(); }); });
    auto changed = [this] {
        if (!rebuilding_ && !selected_.isEmpty())
            editTimer_.start();
    };
    connect(name_, &QLineEdit::textEdited, this, changed);
    connect(prompt_, &QPlainTextEdit::textChanged, this, changed);
    for (auto c : {model_, size_, mode_, format_})
        connect(c, &QComboBox::currentTextChanged, this, changed);
    connect(seconds_, &QDoubleSpinBox::valueChanged, this, changed);
    connect(model_, &QComboBox::currentIndexChanged, this, [this] {
        if (!rebuilding_)
            updateModelOptions();
    });
    connect(scene_, &QGraphicsScene::selectionChanged, this, [this] {
        if (rebuilding_)
            return;
        safe([&] {
            if (editTimer_.isActive()) {
                editTimer_.stop();
                editSelected();
            }
            auto items = scene_->selectedItems();
            select(items.isEmpty() ? QString() : items.first()->data(0).toString());
        });
    });
    view_->moved = [this] {
        safe([&] {
            auto doc = document();
            auto nodes = doc["nodes"].toArray();
            for (int i = 0; i < nodes.size(); ++i) {
                auto n = nodes[i].toObject();
                if (auto item = cards_.value(str(n, "id"))) {
                    n["x"] = item->pos().x();
                    n["y"] = item->pos().y();
                    nodes[i] = n;
                }
            }
            doc["nodes"] = nodes;
            commit(doc, "移动节点");
        });
    };
    view_->changed = [this] {
        for (auto item : scene_->items())
            if (item->data(1) == "edge") {
                auto edge = item->data(2).toJsonObject();
                auto a = cards_.value(str(edge, "source")), b = cards_.value(str(edge, "target"));
                if (a && b) {
                    auto start = a->pos() + QPointF(280, 111), end = b->pos() + QPointF(0, 111);
                    QPainterPath path(start);
                    path.cubicTo(start + QPointF(90, 0), end - QPointF(90, 0), end);
                    static_cast<QGraphicsPathItem *>(item)->setPath(path);
                }
            }
    };
    view_->linked = [this](QString a, QString b) {
        safe([&] {
            commit(CanvasCore::connect(document(), a, b, role_->currentData().toString()), "连接节点");
        });
    };
    view_->files = [this](QStringList paths) { safe([&] { importFiles(paths); }); };
    connect(&engine_, &Engine::changed, this, [this](const QString &pid) {
        if (pid == project_)
            poll();
    });
    pollTimer_.setInterval(5000);
    connect(&pollTimer_, &QTimer::timeout, this, [this] { safe([&] { poll(); }); });
    pollTimer_.start();
    auto shortcut = new QShortcut(QKeySequence::Delete, view_);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(shortcut, &QShortcut::activated, this, [this] { safe([&] { removeSelected(); }); });
}
void CanvasWorkspace::safe(const std::function<void()> &fn) {
    try {
        fn();
    } catch (const std::exception &e) {
        message(Access::publicText(QString::fromUtf8(e.what())), true);
    }
}
CanvasWorkspace::~CanvasWorkspace() {
    editTimer_.stop();
    pollTimer_.stop();
    scene_->disconnect(this);
    engine_.disconnect(this);
}
void CanvasWorkspace::updateModelOptions() {
    bool prior = rebuilding_;
    rebuilding_ = true;
    auto data = CanvasCore::node(document(), selected_)["data"].toObject();
    Object model;
    for (auto v : engine_.canvasModels(store_))
        if (v.toObject()["id"].toString() == model_->currentData().toString())
            model = v.toObject();
    const auto availability = model["availability_reason"].toString(model["unavailable_reason"].toString());
    model_->setToolTip(Access::publicText(availability));
    size_->clear();
    for (auto v : model["presets"].toArray()) {
        auto p = v.toObject();
        size_->addItem(p["label"].toString(p["size"].toString() + " · " + p["aspect_ratio"].toString()),
                       p["id"].toString());
    }
    if (!size_->count())
        size_->addItem(model.isEmpty() ? "沿用工具规格" : "模型默认规格", "");
    int preset = size_->findData(data["preset"].toString());
    if (preset < 0) {
        const auto previous = QRegularExpression("(\\d+)[_:](\\d+)$").match(data["preset"].toString());
        if (previous.hasMatch()) {
            const auto ratio = previous.captured(1) + ":" + previous.captured(2);
            for (const auto &value : model["presets"].toArray()) {
                const auto candidate = value.toObject();
                if (candidate["aspect_ratio"] == ratio || candidate["id"] == ratio) {
                    preset = size_->findData(candidate["id"].toString());
                    break;
                }
            }
        }
    }
    if (preset >= 0)
        size_->setCurrentIndex(preset);
    format_->clear();
    for (auto v : model["formats"].toArray())
        format_->addItem(v.toString() == "provider" ? "模型默认格式" : v.toString().toUpper(), v.toString());
    if (!format_->count())
        format_->addItem("模型默认格式", "provider");
    int format = format_->findData(data["output_format"].toString());
    if (format >= 0)
        format_->setCurrentIndex(format);
    QStringList allowed;
    for (auto s : model["seconds"].toArray())
        allowed << QString::number(s.toInt());
    seconds_->setToolTip(allowed.isEmpty() ? "时长按所选工具的规格检查"
                                           : "支持时长：" + allowed.join(" / ") + " 秒");
    rebuilding_ = prior;
}
void CanvasWorkspace::message(const QString &text, bool error) {
    status_->setStyleSheet(error ? "color:#FF6B72;font-size:11px;" : "color:#A7AAB5;font-size:11px;");
    status_->setText(text);
}
void CanvasWorkspace::openProject(const QString &pid, const QString &shot) {
    if (networkBusy_ && pid != project_)
        throw Failure("当前画布正在导入素材，请稍候切换项目");
    if (editTimer_.isActive()) {
        editTimer_.stop();
        editSelected();
    }
    bool different = pid != project_;
    project_ = pid;
    auto p = store_.get(pid);
    if (different) {
        state_ = store_.canvas(pid);
        if (state_.isEmpty())
            state_ = {{"revision", 0},
                      {"document", CanvasCore::fresh(str(p, "title"))},
                      {"local_media", Object{}},
                      {"shot_bindings", Object{}}};
        undo_.clear();
        savedState_ = state_;
        conflict_ = false;
        selected_.clear();
    }
    shots_->clear();
    shots_->addItem("选择目标镜头", "");
    for (auto v : p["shots"].toArray()) {
        auto s = v.toObject();
        shots_->addItem(str(s, "id") + " · " + str(s, "title"), s["id"].toString());
    }
    linkedShot_ = shot;
    if (!shot.isEmpty())
        shots_->setCurrentIndex(shots_->findData(shot));
    if (!shot.isEmpty()) {
        QString match;
        auto bindings = state_["shot_bindings"].toObject();
        for (auto i = bindings.begin(); i != bindings.end(); ++i)
            if (i.value() == shot) {
                match = i.key();
                break;
            }
        if (match.isEmpty()) {
            Object source;
            for (auto v : p["shots"].toArray())
                if (v.toObject()["id"] == shot)
                    source = v.toObject();
            if (!source.isEmpty()) {
                auto doc = CanvasCore::add(document(), "video",
                                           QPointF(document()["nodes"].toArray().size() * 330, 80),
                                           {{"name", str(source, "title")},
                                            {"text", str(source, "intent") + "\n" + str(source, "action") +
                                                         "\n" + str(source, "camera")},
                                            {"seconds", source["duration"]},
                                            {"output_format", "mp4"},
                                            {"generation_mode", "text"}});
                match = doc["nodes"].toArray().last().toObject()["id"].toString();
                bindings[match] = shot;
                state_["shot_bindings"] = bindings;
                commit(doc, "从导演分镜建立镜头节点");
            }
        }
        selected_ = match;
    }
    rebuild(different || !shot.isEmpty());
}
void CanvasWorkspace::persist() {
    try {
        state_ = store_.saveCanvas(project_, state_["revision"].toInt(), state_);
    } catch (const Failure &) {
        auto remote = store_.canvas(project_);
        if (remote.isEmpty() || remote["revision"] == state_["revision"])
            throw;
        try {
            auto merged = CanvasCore::mergeState(savedState_, state_, remote);
            state_ = store_.saveCanvas(project_, remote["revision"].toInt(), merged);
        } catch (...) {
            conflict_ = true;
            writeBytes(store_.root() + "/work/" + project_ + "-canvas-draft.json", json(state_, true));
            throw;
        }
    }
    savedState_ = state_;
    conflict_ = false;
    message("画布已保存到本机 · REV " + QString::number(state_["revision"].toInt()));
}
void CanvasWorkspace::setDocument(const Object &doc) { commit(doc, "编辑画布"); }
void CanvasWorkspace::commit(Object doc, const QString &label) {
    CanvasCore::validate(doc);
    if (document() == doc)
        return;
    auto before = document();
    undo_.push(new Change(before, doc, label, [this](Object value) {
        safe([&] {
            auto previous = state_;
            state_["document"] = value;
            try {
                persist();
            } catch (...) {
                if (!conflict_)
                    state_ = previous;
                throw;
            }
            rebuild();
        });
    }));
    pendingQuote_ = {};
    confirm_->hide();
}
QString CanvasWorkspace::localPath(const Object &n) const {
    auto id = n["data"].toObject()["media"].toObject()["id"].toString();
    auto local = state_["local_media"].toObject()[id].toString();
    if (local.isEmpty())
        return {};
    try {
        return store_.mediaPath(local, project_);
    } catch (...) {
        return {};
    }
}
void CanvasWorkspace::rebuild(bool fit) {
    rebuilding_ = true;
    scene_->clear();
    cards_.clear();
    auto doc = document();
    for (auto v : doc["nodes"].toArray()) {
        auto n = v.toObject();
        QPixmap image;
        auto path = localPath(n);
        if (!path.isEmpty()) {
            if (auto cached = thumbnails_.object(path))
                image = *cached;
            else {
                QImageReader reader(path);
                reader.setAutoTransform(true);
                reader.setScaledSize(reader.size().scaled(512, 256, Qt::KeepAspectRatio));
                auto decoded = reader.read();
                if (!decoded.isNull()) {
                    image = QPixmap::fromImage(decoded);
                    thumbnails_.insert(path, new QPixmap(image),
                                       qMax(1, int(image.width() * image.height() * 4 / 1024)));
                }
            }
        }
        auto card = new CanvasCard(n, image);
        scene_->addItem(card);
        cards_[str(n, "id")] = card;
        if (str(n, "id") == selected_)
            card->setSelected(true);
    }
    for (auto v : doc["edges"].toArray()) {
        auto e = v.toObject();
        auto a = cards_.value(str(e, "source")), b = cards_.value(str(e, "target"));
        if (!a || !b)
            continue;
        auto path = new QGraphicsPathItem;
        path->setPen(QPen(QColor("#3A404E"), 1.7));
        path->setData(1, "edge");
        path->setData(2, e);
        scene_->addItem(path);
    }
    if (view_->changed)
        view_->changed();
    scene_->setSceneRect(scene_->itemsBoundingRect().adjusted(-1000, -600, 1000, 600));
    rebuilding_ = false;
    select(selected_);
    if (fit)
        view_->fit();
}
void CanvasWorkspace::select(const QString &id) {
    if (id != selected_) {
        pendingQuote_ = {};
        pendingNode_.clear();
        quote_->clear();
        confirm_->hide();
    }
    rebuilding_ = true;
    selected_ = id;
    auto n = CanvasCore::node(document(), id), d = n["data"].toObject();
    selectionTitle_->setText(n.isEmpty() ? "选择节点" : typeName(str(n, "type")));
    name_->setText(str(d, "name"));
    prompt_->setPlainText(str(d, "text"));
    request_->setVisible(n["type"] == "video" && !d["text"].toString().isEmpty());
    name_->setEnabled(!n.isEmpty());
    prompt_->setEnabled(!n.isEmpty());
    auto path = localPath(n);
    auto cached = thumbnails_.object(path);
    preview_->clear();
    if (cached)
        preview_->setPixmap(cached->scaled(248, 116, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    else
        preview_->setText(n["type"] == "video" ? "视频生成后可加入镜头候选" : "素材预览");
    size_->setCurrentText(d["preset"].toString(d["size"].toString("16:9")));
    seconds_->setValue(d["seconds"].toDouble(5));
    format_->setCurrentText(d["output_format"].toString("provider"));
    mode_->setCurrentIndex(qMax(0, mode_->findData(d["generation_mode"].toString("auto"))));
    references_->clear();
    int index = 0;
    for (auto v : document()["edges"].toArray()) {
        auto e = v.toObject();
        if (e["target"] == id) {
            auto from = CanvasCore::node(document(), str(e, "source"));
            auto item = new QListWidgetItem(from["data"].toObject()["name"].toString() + " · " +
                                                (e["reference_roles"].toArray().isEmpty()
                                                     ? QString("general")
                                                     : e["reference_roles"].toArray().first().toString()),
                                            references_);
            item->setData(Qt::UserRole, index);
        }
        ++index;
    }
    updateModels();
    generate_->setEnabled(n["type"] == "image" || n["type"] == "video");
    auto bound = state_["shot_bindings"].toObject()[id].toString();
    if (!bound.isEmpty())
        shots_->setCurrentIndex(shots_->findData(bound));
    rebuilding_ = false;
}
void CanvasWorkspace::updateModels() {
    bool prior = rebuilding_;
    rebuilding_ = true;
    auto n = CanvasCore::node(document(), selected_), d = n["data"].toObject();
    model_->clear();
    for (auto v : engine_.canvasModels(store_)) {
        auto m = v.toObject();
        if (m["output"] == n["type"])
            model_->addItem(m["name"].toString(), m["id"].toString());
    }
    int current = model_->findData(d["provider_model"].toString());
    if (current >= 0)
        model_->setCurrentIndex(current);
    else if (!d["provider_model"].toString().isEmpty()) {
        model_->addItem("原模型 · 请选择本机工具", d["provider_model"].toString());
        model_->setCurrentIndex(model_->count() - 1);
    }
    if (!model_->count())
        model_->addItem("尚未配置生成工具", "");
    updateModelOptions();
    rebuilding_ = prior;
}
void CanvasWorkspace::editSelected() {
    if (rebuilding_ || selected_.isEmpty())
        return;
    auto doc = document();
    const auto previous = CanvasCore::node(doc, selected_)["data"].toObject();
    auto nodes = doc["nodes"].toArray();
    for (int i = 0; i < nodes.size(); ++i) {
        auto n = nodes[i].toObject();
        if (n["id"] != selected_)
            continue;
        auto d = n["data"].toObject();
        d["name"] = name_->text();
        d["text"] = prompt_->toPlainText();
        if (n["type"] == "image" || n["type"] == "video") {
            d["provider_model"] = model_->currentData().toString();
            d["preset"] = size_->currentData().toString();
            d["output_format"] = format_->currentData().toString();
            d["generation_mode"] = mode_->currentData().toString();
            if (n["type"] == "video")
                d["seconds"] = int(seconds_->value());
        }
        n["data"] = d;
        nodes[i] = n;
    }
    doc["nodes"] = nodes;
    const auto text = prompt_->toPlainText();
    if (text != previous["text"].toString() && !previous["wan_skill_sha256"].toString().isEmpty() &&
        text.startsWith("【核心任务】") && text.contains("【情节概要】"))
        doc = CanvasCore::saveWanPrompt(doc, selected_, text, previous["wan_skill_sha256"].toString());
    commit(doc, "编辑创作参数");
}
void CanvasWorkspace::addNode(const QString &type) {
    auto doc = CanvasCore::add(document(), type, view_->mapToScene(view_->viewport()->rect().center()), {});
    selected_ = doc["nodes"].toArray().last().toObject()["id"].toString();
    commit(doc, "添加" + typeName(type));
}
void CanvasWorkspace::connectSelected() {
    auto items = scene_->selectedItems();
    if (items.size() != 2)
        throw Failure("按 Ctrl 选择两个节点，或从源节点右侧圆点拖到目标节点");
    auto a = items[0], b = items[1];
    if (a->pos().x() > b->pos().x())
        std::swap(a, b);
    commit(CanvasCore::connect(document(), a->data(0).toString(), b->data(0).toString(),
                               role_->currentData().toString()),
           "连接节点");
}
void CanvasWorkspace::removeSelected() {
    QStringList ids;
    for (auto item : scene_->selectedItems())
        ids << item->data(0).toString();
    if (ids.isEmpty())
        return;
    commit(CanvasCore::remove(document(), ids), "删除节点");
}
void CanvasWorkspace::branch() {
    if (selected_.isEmpty())
        throw Failure("先选择要建立分支的节点");
    auto result = CanvasCore::operation(document(), "branch", {{"id", selected_}});
    commit(result["doc"].toObject(), "建立创作分支");
}
void CanvasWorkspace::importFiles(const QStringList &given) {
    auto paths = given;
    if (paths.isEmpty())
        paths = QFileDialog::getOpenFileNames(this, "导入参考素材", {},
                                              "媒体 (*.png *.jpg *.jpeg *.webp *.mp4 *.mov *.wav *.mp3)");
    if (paths.isEmpty())
        return;
    if (paths.size() > 32)
        throw Failure("一次最多导入 32 份素材");
    if (networkBusy_)
        throw Failure("画布正在读取素材，请稍后导入");
    auto pid = project_;
    auto root = store_.root();
    auto ffmpeg = QCoreApplication::applicationDirPath() + "/tools/ffmpeg.exe";
    networkBusy_ = true;
    message("正在读取素材信息…");
    auto watcher = new QFutureWatcher<QPair<Array, QString>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, pid] {
        auto result = watcher->result();
        watcher->deleteLater();
        networkBusy_ = false;
        if (pid != project_)
            return;
        safe([&] {
            auto doc = document();
            auto map = state_["local_media"].toObject();
            int i = 0;
            for (auto v : result.first) {
                auto m = v.toObject();
                auto alias = newMediaId();
                map[alias] = m["id"];
                auto media = m;
                media["id"] = alias;
                media.remove("file");
                media.remove("source_url");
                doc = CanvasCore::add(doc, "asset", QPointF(i++ * 320, 60),
                                      {{"name", m["name"].toString("参考素材")}, {"media", media}});
            }
            state_["local_media"] = map;
            commit(doc, "导入参考素材");
            view_->fit();
            if (!result.second.isEmpty())
                message(result.second, true);
        });
    });
    watcher->setFuture(QtConcurrent::run([root, pid, paths, ffmpeg] {
        Array imported;
        QString error;
        try {
            Store data(root);
            for (const auto &path : paths) {
                QImageReader reader(path);
                reader.setAutoTransform(true);
                Object meta;
                if (reader.canRead()) {
                    auto size = reader.size();
                    if (size.width() * qint64(size.height()) > 80000000)
                        throw Failure("参考图片超过 8000 万像素");
                    meta = {{"kind", "image"},
                            {"mime", QMimeDatabase().mimeTypeForFile(path).name()},
                            {"width", size.width()},
                            {"height", size.height()},
                            {"name", QFileInfo(path).fileName()}};
                } else
                    meta = probeMedia(path, ffmpeg);
                imported.append(data.ingest(pid, path, meta));
            }
        } catch (const std::exception &e) {
            error = Access::publicText(QString::fromUtf8(e.what()));
        }
        return qMakePair(imported, error);
    }));
}
void CanvasWorkspace::importDocument() {
    auto file = QFileDialog::getOpenFileName(this, "导入画布", {}, "画布文档 (*.json *.fbwcanvas)");
    if (file.isEmpty())
        return;
    auto bytes = readBytes(file);
    if (bytes.size() > 4 * 1024 * 1024)
        throw Failure("画布文件过大");
    auto input = QJsonDocument::fromJson(bytes).object();
    auto doc = input.contains("document") ? input["document"].toObject() : input;
    CanvasCore::validate(doc);
    if (!document()["nodes"].toArray().isEmpty()) {
        auto project = store_.create(doc["name"].toString("导入的画布"));
        project_ = str(project, "id");
        state_ = {{"revision", 0}, {"document", CanvasCore::fresh(str(project, "title"))}};
        undo_.clear();
        emit projectOpened(project_);
    }
    state_.remove("cloud_id");
    state_.remove("cloud_fingerprint");
    state_["local_media"] = Object{};
    commit(doc, "导入网站画布");
    rebuild(true);
    message("画布节点与参数已导入。使用本机素材库关联参考，便携导演工程包可完整携带素材。");
}
void CanvasWorkspace::exportDocument() {
    auto file = QFileDialog::getSaveFileName(this, "导出画布", {}, "画布文档 (*.fbwcanvas)");
    if (file.isEmpty())
        return;
    editSelected();
    writeBytes(file, json(Access::publicValue(document()), true));
    message("画布结构已导出；本机素材随导演工程包一起保存");
}
void CanvasWorkspace::recipe() {
    auto source = CanvasCore::node(document(), selected_);
    if (source["data"].toObject()["media"].toObject()["kind"] != "image")
        throw Failure("先选择一张已导入或已完成的图片");
    bool ok = false;
    auto kind = QInputDialog::getItem(this, "图像编辑", "处理方式",
                                      {"视角调整", "重新打光", "人像修饰", "更换背景"}, 0, false, &ok);
    if (!ok)
        return;
    Object options;
    QString recipe = kind == "视角调整"   ? "view"
                     : kind == "重新打光" ? "lighting"
                     : kind == "人像修饰" ? "portrait"
                                          : "background";
    if (recipe == "lighting")
        options = {{"direction", "left"}, {"color", "#ffffff"}, {"intensity", 1}, {"rim", false}};
    if (recipe == "portrait")
        options = {{"strength", "light"}, {"mood", "original"}};
    if (recipe == "view")
        options = {{"yaw", 30}, {"pitch", 0}, {"shot", "medium"}};
    if (recipe == "background") {
        auto text = QInputDialog::getMultiLineText(this, "更换背景", "背景要求", {}, &ok);
        if (!ok)
            return;
        options["background"] = text;
    }
    QString model;
    for (auto v : engine_.canvasModels(store_))
        if (v.toObject()["output"] == "image") {
            model = v.toObject()["id"].toString();
            break;
        }
    auto r = CanvasCore::operation(document(), "recipe",
                                   {{"source", selected_},
                                    {"node_id", uid("n")},
                                    {"recipe", recipe},
                                    {"options", options},
                                    {"model", Object{{"id", model}}},
                                    {"preset", ""}});
    commit(r["doc"].toObject(), "创建图像编辑分支");
}
void CanvasWorkspace::contactSheet() {
    Array ids;
    for (auto item : scene_->selectedItems()) {
        auto n = CanvasCore::node(document(), item->data(0).toString());
        if (n["data"].toObject()["media"].toObject()["kind"] == "image")
            ids.append(n["id"]);
    }
    auto r = CanvasCore::operation(document(), "contact_sheet",
                                   {{"nodes", ids},
                                    {"width", 1920},
                                    {"height", 1080},
                                    {"columns", 2},
                                    {"margin", 40},
                                    {"gap", 24},
                                    {"labels", true},
                                    {"fit", "contain"}});
    commit(r["doc"].toObject(), "建立分镜排版");
    view_->fit();
}
void CanvasWorkspace::editLayout() {
    auto n = CanvasCore::node(document(), selected_);
    if (n["type"] != "layout")
        throw Failure("先选择版式节点");
    QDialog dialog(this);
    dialog.setWindowTitle("分镜版式");
    auto form = new QFormLayout(&dialog);
    QSpinBox width, height;
    width.setRange(64, 8192);
    height.setRange(64, 8192);
    auto layout = n["data"].toObject()["layout"].toObject();
    width.setValue(layout["width"].toInt());
    height.setValue(layout["height"].toInt());
    QLineEdit title;
    title.setPlaceholderText("为版式添加标题");
    form->addRow("宽度", &width);
    form->addRow("高度", &height);
    form->addRow("标题", &title);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;
    layout["width"] = width.value();
    layout["height"] = height.value();
    if (!title.text().isEmpty()) {
        auto objects = layout["objects"].toArray();
        objects.append(Object{{"id", uid("text")},
                              {"type", "text"},
                              {"x", 40},
                              {"y", 20},
                              {"width", width.value() - 80},
                              {"height", 80},
                              {"text", title.text()},
                              {"font_size", 36},
                              {"color", "#E8E7E3"}});
        layout["objects"] = objects;
    }
    auto doc = document();
    auto nodes = doc["nodes"].toArray();
    for (int i = 0; i < nodes.size(); ++i)
        if (nodes[i].toObject()["id"] == selected_) {
            auto item = nodes[i].toObject(), data = item["data"].toObject();
            data["layout"] = layout;
            item["data"] = data;
            nodes[i] = item;
        }
    doc["nodes"] = nodes;
    commit(doc, "编辑分镜版式");
}
void CanvasWorkspace::mask() {
    auto n = CanvasCore::node(document(), selected_);
    if (n["type"] != "image")
        throw Failure("选择图像生成节点，再导入与参考图同尺寸的 PNG 蒙版");
    auto file = QFileDialog::getOpenFileName(this, "导入局部重绘蒙版", {}, "蒙版 (*.png)");
    if (file.isEmpty())
        return;
    QImageReader reader(file);
    if (!reader.canRead())
        throw Failure("蒙版无法读取");
    auto s = reader.size();
    if (s.width() * qint64(s.height()) > 8000000)
        throw Failure("局部重绘最多 800 万像素");
    auto m = store_.ingest(
        project_, file,
        {{"kind", "image"}, {"mime", "image/png"}, {"width", s.width()}, {"height", s.height()}});
    auto id = newMediaId();
    auto map = state_["local_media"].toObject();
    map[id] = m["id"];
    state_["local_media"] = map;
    m["id"] = id;
    m.remove("file");
    auto doc = document();
    auto nodes = doc["nodes"].toArray();
    for (int i = 0; i < nodes.size(); ++i)
        if (nodes[i].toObject()["id"] == selected_) {
            auto item = nodes[i].toObject(), data = item["data"].toObject();
            data["edit_mask"] = m;
            data["preserve_outside_mask"] = true;
            item["data"] = data;
            nodes[i] = item;
        }
    doc["nodes"] = nodes;
    commit(doc, "导入重绘蒙版");
}
void CanvasWorkspace::exportLayout() {
    const auto bytes = CanvasCore::renderLayout(store_, project_, state_, selected_);
    auto file = QFileDialog::getSaveFileName(this, "导出版式", {}, "图片 (*.png)");
    if (file.isEmpty())
        return;
    writeBytes(file, bytes);
    message("版式图片已导出");
}
void CanvasWorkspace::adopt() {
    auto n = CanvasCore::node(document(), selected_);
    auto media = n["data"].toObject()["media"].toObject();
    auto mid = state_["local_media"].toObject()[media["id"].toString()].toString();
    if (mid.isEmpty())
        throw Failure("请选择已下载到本机的图片或视频结果");
    auto shot = shots_->currentData().toString();
    CanvasCore::bind(store_, project_, shot, mid, media["kind"] == "image");
    auto bindings = state_["shot_bindings"].toObject();
    bindings[selected_] = shot;
    state_["shot_bindings"] = bindings;
    persist();
    emit projectChanged();
    message(media["kind"] == "image" ? "已回写分镜图，等待图文核验"
                                     : "已加入镜头原片候选，可在资产管理中审阅与采用");
}
void CanvasWorkspace::useProjectMedia() {
    QDialog dialog(this);
    dialog.setWindowTitle("项目素材 · 添加到画布");
    dialog.resize(480, 420);
    auto layout = new QVBoxLayout(&dialog);
    auto list = new QListWidget;
    auto media = store_.media(project_);
    for (auto v : media) {
        auto m = v.toObject();
        auto item = new QListWidgetItem(m["name"].toString() + " · " + m["kind"].toString(), list);
        item->setData(Qt::UserRole, m["id"].toString());
        item->setCheckState(Qt::Unchecked);
    }
    layout->addWidget(list);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;
    auto doc = document(), map = state_["local_media"].toObject();
    int offset = 0;
    for (int i = 0; i < list->count(); ++i) {
        auto item = list->item(i);
        if (item->checkState() != Qt::Checked)
            continue;
        auto m = store_.medium(item->data(Qt::UserRole).toString(), project_);
        auto alias = newMediaId();
        map[alias] = m["id"];
        m["id"] = alias;
        m.remove("file");
        m.remove("source_url");
        doc = CanvasCore::add(
            doc, "asset", view_->mapToScene(view_->viewport()->rect().center()) + QPointF(offset++ * 300, 0),
            {{"name", m["name"]}, {"media", m}});
    }
    state_["local_media"] = map;
    commit(doc, "从项目素材库添加参考");
    view_->fit();
}
void CanvasWorkspace::generate() {
    editTimer_.stop();
    editSelected();
    pendingQuote_ = engine_.prepareCanvas(store_, project_, selected_);
    pendingNode_ = selected_;
    pendingSignature_ = digest(CanvasCore::snapshot(document(), pendingNode_));
    quote_->setText(QString("%1 · %2 份参考\n与导演 Agent 共用本机制作队列%3")
                        .arg(pendingQuote_["model_label"].toString())
                        .arg(pendingQuote_["references"].toArray().size())
                        .arg(pendingQuote_["media_type"] == "video"
                                 ? QString(" · %1 秒").arg(pendingQuote_["duration"].toInt())
                                 : QString()));
    if (pendingQuote_["estimated_cost_cny"].isDouble())
        quote_->setText(quote_->text() + QString("\n预计 ¥%1 / %2").arg(pendingQuote_["estimated_cost_cny"].toDouble(), 0, 'f', 2)
            .arg(pendingQuote_["media_type"] == "video" ? "段" : "张"));
    confirm_->setText("加入制作队列");
    confirm_->show();
    message("生成输入已准备。云端模型按已配置服务计费，本地工作流使用本机资源。");
}
void CanvasWorkspace::submit() {
    if (pendingQuote_.isEmpty() || pendingSignature_ != digest(CanvasCore::snapshot(document(), pendingNode_)))
        throw Failure("创作内容已变化，请重新检查生成输入");
    auto job = engine_.enqueueCanvas(store_, project_, pendingNode_);
    const auto type = pendingQuote_["media_type"].toString();
    pendingQuote_ = {};
    confirm_->hide();
    message("已加入导演台制作队列。结果将自动保存到本机画布与素材库。");
    emit projectChanged();
    emit queueRequested(type);
}
void CanvasWorkspace::poll() {
    if (project_.isEmpty() || networkBusy_ || editTimer_.isActive() || conflict_)
        return;
    auto fresh = store_.canvas(project_);
    if (!fresh.isEmpty() && fresh["revision"] != state_["revision"]) {
        state_ = fresh;
        savedState_ = state_;
        undo_.clear();
        rebuild();
        message("已同步导演 Agent 的本机画布更新");
    }
    for (auto v : store_.jobs(project_)) {
        auto j = v.toObject(), plan = j["payload"].toObject()["plan"].toObject();
        if (!plan["canvas"].toBool())
            continue;
        if (j["status"] == "running" || j["status"] == "queued")
            message("镜头正在制作 · 可在制作队列中查看、停止或恢复查询");
    }
}
void CanvasWorkspace::runTests(const QString &directory, Array &checks) {
    auto test = [&](QString name, std::function<void()> fn) {
        try {
            fn();
            checks.append(Object{{"name", name}, {"passed", true}});
        } catch (const std::exception &e) {
            checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(e.what())}});
        }
    };
    auto need = [](bool ok) {
        if (!ok)
            throw Failure("验证失败");
    };
    auto reject = [&](std::function<void()> fn) {
        bool rejected = false;
        try {
            fn();
        } catch (...) {
            rejected = true;
        }
        need(rejected);
    };
    auto base = CanvasCore::fresh("原生镜头画布验证");
    base = CanvasCore::add(
        base, "prompt", {80, 100},
        {{"name", "雨夜 · 回头"}, {"text", "夜雨中停下脚步，转头看向门口。保留人物身份与空间方向。"}});
    base = CanvasCore::add(base, "image", {430, 100},
                           {{"name", "镜头首帧"}, {"text", "中近景，侧逆光，雨水沿衣领滑落。"}});
    auto first = base["nodes"].toArray()[0].toObject()["id"].toString(),
         second = base["nodes"].toArray()[1].toObject()["id"].toString();
    base = CanvasCore::connect(base, first, second);
    setDocument(base);
    test("网站画布格式往返及本机保存", [&] {
        need(store_.canvas(project_)["document"] == base);
        CanvasCore::validate(base);
    });
    test("画布下拉文字完整且生成操作可随属性表单滚动到达", [&] {
        select(second);
        const auto inspector = findChild<QScrollArea *>("canvasInspector");
        need(inspector && inspector->widget()->isAncestorOf(generate_) &&
             inspector->widget()->isAncestorOf(shots_));
        QApplication::processEvents();
        for (const auto combo : {model_, size_, mode_, format_, role_, shots_}) {
            if (combo->isHidden()) continue;
            QStyleOptionComboBox option;
            option.initFrom(combo);
            option.currentText = combo->currentText();
            option.frame = combo->hasFrame();
            const auto field = combo->style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, combo);
            if (field.height() < combo->fontMetrics().height())
                throw Failure(combo->accessibleName() + "：下拉文字高度不足");
        }
        inspector->ensureWidgetVisible(format_, 0, 12);
        QApplication::processEvents();
        need(grab().save(directory + "/canvas-fields.png"));
        inspector->ensureWidgetVisible(generate_, 0, 8);
        const QRect button(generate_->mapTo(inspector->viewport(), QPoint()), generate_->size());
        need(inspector->viewport()->rect().contains(button));
    });
    test("切换节点清除上一节点的待确认生成", [&] {
        select(second);
        pendingQuote_ = {{"media_type", "image"}};
        pendingNode_ = second;
        confirm_->show();
        select(first);
        need(pendingQuote_.isEmpty() && pendingNode_.isEmpty() && confirm_->isHidden());
    });
    test("循环引用拒绝", [&] { reject([&] { CanvasCore::connect(base, second, first); }); });
    test("缺失节点和重复连线拒绝", [&] {
        reject([&] { CanvasCore::connect(base, "missing", first); });
        reject([&] { CanvasCore::connect(base, first, second); });
    });
    test("节点分支沿用网站原生核心", [&] {
        auto branch = CanvasCore::operation(base, "branch", {{"id", second}})["doc"].toObject();
        need(branch["nodes"].toArray().size() == 3);
        need(branch["edges"].toArray().size() == 2);
    });
    test("撤销重做保持持久化一致", [&] {
        auto next = CanvasCore::add(base, "video", {780, 100});
        commit(next, "test");
        undo_.undo();
        need(document() == base);
        undo_.redo();
        need(document() == next);
        undo_.undo();
    });
    test("画布版本冲突拒绝覆盖", [&] {
        reject([&] { store_.saveCanvas(project_, 1, state_); });
        need(store_.canvas(project_)["document"] == document());
    });
    test("删除节点同步移除引用", [&] {
        auto next = CanvasCore::remove(base, {first});
        need(next["nodes"].toArray().size() == 1 && next["edges"].toArray().isEmpty());
    });
    test("镜头回写与便携工程恢复画布素材", [&] {
        auto p = store_.get(project_);
        p = ModelSelection::choose(store_, project_, p["revision"].toInt(), "wan3", {}, {{"actor", "user_interface"}});
        p = store_.save(project_, p["revision"].toInt(),
                        {{"scenes", Array{Object{{"id", "SC01"}, {"title", "室内"}}}},
                         {"shots", Array{Object{{"id", "S01"},
                                                {"title", "回头"},
                                                {"scene_id", "SC01"},
                                                {"duration", 5},
                                                {"intent", "观察反应"},
                                                {"action", "回头"},
                                                {"camera", "中近景"},
                                                {"asset_ids", Array{}}}}}},
                        "画布回写验证");
        QImage image(320, 180, QImage::Format_RGB32);
        image.fill(QColor("#232733"));
        auto file = directory + "/reference.png";
        need(image.save(file));
        auto media = store_.ingest(
            project_, file, {{"kind", "image"}, {"mime", "image/png"}, {"width", 320}, {"height", 180}});
        auto after = CanvasCore::bind(store_, project_, "S01", media["id"].toString(), true);
        need(after["shots"].toArray().first().toObject()["storyboard"] == media["id"]);
        reject([&] { CanvasCore::bind(store_, project_, "missing", media["id"].toString(), true); });
        auto alias = newMediaId();
        auto display = media;
        display["id"] = alias;
        auto doc = CanvasCore::add(base, "asset", {80, 420}, {{"name", "参考图"}, {"media", display}});
        state_["local_media"] = Object{{alias, media["id"]}};
        setDocument(doc);
        auto package = store_.exportPackage(project_, directory + "/canvas-project.fbwx");
        auto restored = store_.importPackage(package);
        auto imported = store_.canvas(restored["id"].toString());
        need(imported["document"].toObject()["nodes"].toArray().size() == 3);
        auto importedMedia = imported["local_media"].toObject()[alias].toString();
        need(importedMedia != media["id"].toString());
        need(QFileInfo::exists(store_.mediaPath(importedMedia, restored["id"].toString())));
        need(!imported.contains("cloud_id"));
        setDocument(base);
    });
    test("图像编辑与分镜拼图使用同一原生核心", [&] {
        auto mediaId = newMediaId();
        Object medium{{"id", mediaId}, {"kind", "image"}, {"mime", "image/png"}};
        auto doc = CanvasCore::add(base, "asset", {50, 400}, {{"media", medium}, {"name", "参考一"}});
        auto one = doc["nodes"].toArray().last().toObject()["id"].toString();
        doc = CanvasCore::add(doc, "asset", {380, 400}, {{"media", medium}, {"name", "参考二"}});
        auto two = doc["nodes"].toArray().last().toObject()["id"].toString();
        for (auto recipe : {"view", "lighting", "portrait", "background"}) {
            Object options =
                QString(recipe) == "view" ? Object{{"yaw", 30}, {"pitch", 0}, {"shot", "medium"}}
                : QString(recipe) == "lighting"
                    ? Object{{"direction", "left"}, {"color", "#ffffff"}, {"intensity", 1}, {"rim", false}}
                : QString(recipe) == "portrait" ? Object{{"strength", "light"}, {"mood", "original"}}
                                                : Object{{"background", "夜色中的走廊"}};
            auto result = CanvasCore::operation(doc, "recipe",
                                                {{"source", one},
                                                 {"node_id", uid("n")},
                                                 {"recipe", recipe},
                                                 {"options", options},
                                                 {"model", Object{{"id", "fixture-image"}}}});
            need(result["doc"].toObject()["nodes"].toArray().size() == 5);
        }
        auto sheet = CanvasCore::operation(doc, "contact_sheet",
                                           {{"nodes", Array{one, two}},
                                            {"width", 1920},
                                            {"height", 1080},
                                            {"columns", 2},
                                            {"margin", 40},
                                            {"gap", 20},
                                            {"labels", true},
                                            {"fit", "contain"}})["doc"]
                         .toObject();
        need(sheet["nodes"].toArray().last().toObject()["type"] == "layout");
    });
    test("加密存储往返与破坏检测", [&] {
        auto plain = QByteArray("private-test-config");
        auto sealed = Access::protect(plain);
        need(!sealed.contains(plain));
        need(Access::unprotect(sealed) == plain);
        sealed[sealed.size() - 3] ^= 8;
        reject([&] { Access::unprotect(sealed); });
    });
    test("菜单权限默认关闭且不继承普通管理身份", [&] {
        Access::setServerCapabilities({{"authenticated", true}, {"admin", true}});
        need(Access::developerTools() == Access::developmentBuild());
        Access::setServerCapabilities({});
    });
    test("任务记录采用可公开字段", [&] {
        auto publicJob = Access::publicJob({{"payload", Object{{"secret", "private"}}},
                                            {"rules", Object{{"content", "private"}}},
                                            {"error", "https://internal.invalid/token"}});
        need(!json(publicJob).contains("private") && !json(publicJob).contains("internal.invalid"));
        auto legacy=QString::fromLatin1(QByteArray::fromHex("6f6d6e69"));
        need(!Access::publicText(legacy+"-director").contains(legacy,Qt::CaseInsensitive));
    });
    test("产品版本", [&] { need(QRegularExpression("^\\d+\\.\\d+\\.\\d+$").match(QCoreApplication::applicationVersion()).hasMatch()); });
    test("长名称与参数不会撑出检查栏", [&] {
        select(second);
        name_->setText(QString(80, QChar(0x753B)));
        editSelected();
        need(name_->width() < 340 && model_->width() < 340 && view_->viewport()->width() > 300);
    });
    test("画布缩放不改变节点数据", [&] {
        auto before = document();
        view_->scale(.5, .5);
        view_->fit();
        need(document() == before);
    });
    test("Agent 与手动修改合并且同字段冲突拒绝覆盖", [&] {
        Object original{{"revision", 1}, {"document", base}};
        auto local = original, remote = original;
        auto localDoc = base;
        auto nodes = localDoc["nodes"].toArray();
        auto n = nodes[0].toObject(), d = n["data"].toObject();
        d["text"] = "用户修改的提示";
        n["data"] = d;
        nodes[0] = n;
        localDoc["nodes"] = nodes;
        local["document"] = localDoc;
        remote["document"] = CanvasCore::add(base, "asset", {800, 40}, {{"name", "Agent 生成结果"}});
        remote["revision"] = 2;
        auto merged = CanvasCore::mergeState(original, local, remote);
        need(merged["document"].toObject()["nodes"].toArray().size() == 3);
        need(CanvasCore::node(merged["document"].toObject(), first)["data"].toObject()["text"] ==
             "用户修改的提示");
        auto other = local;
        auto conflictDoc = localDoc;
        auto conflictNodes = conflictDoc["nodes"].toArray();
        d["text"] = "Agent 同时修改";
        n["data"] = d;
        conflictNodes[0] = n;
        conflictDoc["nodes"] = conflictNodes;
        other["document"] = conflictDoc;
        reject([&] { CanvasCore::mergeState(original, local, other); });
    });
#if FBWX_DEVELOPER_BUILD
    test("本机画布经共用制作队列取得媒体并回写节点", [&] {
        QTcpServer server;
        need(server.listen(QHostAddress::LocalHost));
        QImage output(320, 180, QImage::Format_RGB32);
        output.fill(QColor("#2A2E38"));
        QByteArray png;
        QBuffer encoded(&png);
        encoded.open(QIODevice::WriteOnly);
        need(output.save(&encoded, "PNG"));
        QString external;
        int submissions = 0;
        QString submittedPrompt;
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            while (auto socket = server.nextPendingConnection()) {
                auto buffer = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [&, socket, buffer] {
                    *buffer += socket->readAll();
                    int split = buffer->indexOf("\r\n\r\n");
                    if (split < 0)
                        return;
                    auto header = buffer->left(split);
                    auto match = QRegularExpression("content-length: (\\d+)",
                                                    QRegularExpression::CaseInsensitiveOption)
                                     .match(QString::fromLatin1(header));
                    int size = match.hasMatch() ? match.captured(1).toInt() : 0;
                    if (buffer->size() < split + 4 + size)
                        return;
                    auto path = header.split(' ').value(1);
                    QByteArray body, type = "application/json";
                    if (path == "/prompt") {
                        ++submissions;
                        auto request = QJsonDocument::fromJson(buffer->mid(split + 4, size)).object();
                        external = request["prompt_id"].toString();
                        submittedPrompt = request["prompt"]
                                              .toObject()["1"]
                                              .toObject()["inputs"]
                                              .toObject()["text"]
                                              .toString();
                        body = json(Object{{"prompt_id", external}});
                    } else if (path.startsWith("/history/"))
                        body = json(Object{
                            {external,
                             Object{
                                 {"status", Object{{"completed", true}}},
                                 {"outputs",
                                  Object{{"9", Object{{"images", Array{Object{{"filename", "fixture.png"},
                                                                              {"subfolder", ""},
                                                                              {"type", "output"}}}}}}}}}}});
                    else if (path.startsWith("/view")) {
                        body = png;
                        type = "image/png";
                    } else
                        body = "{}";
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: " + type + "\r\nContent-Length: " +
                                  QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        auto previous = store_.setting("generation-asset");
        store_.setSetting(
            "generation-asset",
            {{"base_url", QString("http://127.0.0.1:%1").arg(server.serverPort())},
             {"workflow", Object{{"1", Object{{"class_type", "Fixture"}, {"inputs", Object{{"text", ""}}}}}}},
             {"bindings", Object{{"prompt", Array{"1", "text"}}, {"references", Array{}}}}});
        auto doc = base;
        auto nodes = doc["nodes"].toArray();
        auto node = nodes[1].toObject(), data = node["data"].toObject();
        data["provider_model"] = "comfy-image";
        data["generation_mode"] = "auto";
        node["data"] = data;
        nodes[1] = node;
        doc["nodes"] = nodes;
        setDocument(doc);
        auto plan = engine_.prepareCanvas(store_, project_, second);
        need(plan["references"].toArray().isEmpty() && plan["prompt"].toString().contains("夜雨"));
        auto job = engine_.enqueueCanvas(store_, project_, second);
        reject([&] { engine_.enqueueCanvas(store_, project_, second); });
        QEventLoop loop;
        QTimer poll, timeout;
        timeout.setSingleShot(true);
        connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
        connect(&poll, &QTimer::timeout, &loop, [&] {
            auto live = store_.job(job["id"].toString());
            if (!QStringList{"queued", "running"}.contains(live["status"].toString()))
                loop.quit();
        });
        poll.start(25);
        timeout.start(10000);
        loop.exec();
        poll.stop();
        auto finished = store_.job(job["id"].toString());
        store_.setSetting("generation-asset", previous);
        need(finished["status"] == "succeeded" && submissions == 1 && submittedPrompt.contains("中近景"));
        auto state = store_.canvas(project_);
        bool found = false;
        for (auto value : state["document"].toObject()["nodes"].toArray()) {
            auto result = value.toObject()["data"].toObject();
            if (result["director_job"] == job["id"]) {
                found = true;
                auto mediaId =
                    state["local_media"].toObject()[result["media"].toObject()["id"].toString()].toString();
                need(QFileInfo::exists(store_.mediaPath(mediaId, project_)));
            }
        }
        need(found);
        state_ = state;
        savedState_ = state_;
        setDocument(base);
    });
#endif
    // Populate a sizeable graph with real geometry; timings include the synchronous native scene
    // construction.
    auto large = CanvasCore::fresh("200 节点响应测试");
    Array nodes;
    for (int i = 0; i < 200; ++i)
        nodes.append(Object{{"id", QString("n_%1").arg(i)},
                            {"type", i % 3 ? "image" : "prompt"},
                            {"x", (i % 20) * 320},
                            {"y", (i / 20) * 260},
                            {"data", Object{{"name", QString("镜头 %1").arg(i + 1)},
                                            {"text", "角色停下脚步，观察门口的变化。"}}}});
    large["nodes"] = nodes;
    QElapsedTimer timer;
    timer.start();
    setDocument(large);
    auto elapsed = timer.elapsed();
    checks.append(
        Object{{"name", "200 节点原生画布建立"}, {"passed", elapsed < 1500}, {"elapsed_ms", elapsed}});
    view_->fit();
    QApplication::processEvents();
    grab().save(directory + "/canvas-200.png");
    setDocument(base);
    rebuild(true);
    QApplication::processEvents();
    grab().save(directory + "/canvas-workspace.png");
    test("项目素材入口使用统一弹窗且关闭时保留画布", [&] {
        const auto before = document();
        bool unified = false;
        QTimer::singleShot(0, this, [&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            auto close = dialog->findChild<QPushButton *>("dialogClose");
            unified = dialog->windowFlags().testFlag(Qt::FramelessWindowHint) && close &&
                      dialog->layout()->contentsMargins().top() >= 40;
            dialog->grab().save(directory + "/project-materials-dialog.png");
            if (close)
                close->click();
            else
                dialog->reject();
        });
        useProjectMedia();
        need(unified && document() == before);
    });
    test("视频完整请求可完整查看且关闭后保留正文", [&] {
        const QString text = "【核心任务】\n" + QString("完整视频请求。\n").repeated(300) + "【情节概要】\n末尾请求校验。";
        auto doc = CanvasCore::add(base, "video", {780, 100},
            {{"name", "完整请求验证"}, {"text", text}, {"provider_model", "sd25-15s"},
             {"preset", "720p-9_16"}, {"seconds", 15}});
        const auto id = doc["nodes"].toArray().last().toObject()["id"].toString();
        setDocument(doc);
        select(id);
        need(request_->isVisible());
        bool complete = false;
        QTimer::singleShot(0, this, [&] {
            auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            auto editor = dialog->findChild<QPlainTextEdit *>("canvasPromptRequestText");
            complete = editor && editor->toPlainText() == text && editor->isReadOnly() &&
                dialog->windowFlags().testFlag(Qt::FramelessWindowHint);
            dialog->grab().save(directory + "/complete-video-request.png");
            dialog->accept();
        });
        request_->click();
        need(complete && CanvasCore::node(document(), id)["data"].toObject()["text"] == text);
        setDocument(base);
    });
}
