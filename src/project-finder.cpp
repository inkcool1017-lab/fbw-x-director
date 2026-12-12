#include "window.h"
#include "access.h"
#include <algorithm>

namespace {
QString recordText(const Object &record, const char *field) {
    return record.value(field).toVariant().toString();
}
QString searchable(QString text) {
    return text.normalized(QString::NormalizationForm_KC).toCaseFolded().simplified();
}
}

void Window::revealProjectCard(const QString &kind, const QString &id) {
    const auto projectId = recordText(project_, "id");
    if (id.isEmpty()) return;
    int page = 0;
    if (kind == "jobs") {
        if (store_.job(id)["project"] != projectId) return;
        page = 5;
        queueFilter_ = "all";
    } else if (kind == "shots") page = 3;
    else if (kind == "assets") page = 2;
    else return;
    showStage(page);
    if (stage_ != page) return;
    for (auto card : content_->findChildren<QFrame *>("panel")) {
        const auto key = kind == "jobs" ? "queue_job_id" : "projectItemId";
        if (!card->isVisibleTo(content_) || card->property(key).toString() != id) continue;
        card->setProperty("focusedQueueTask", true);
        card->style()->unpolish(card);
        card->style()->polish(card);
        card->setFocusPolicy(Qt::StrongFocus);
        card->setFocus(Qt::OtherFocusReason);
        QTimer::singleShot(0, card, [this, card] {
            if (card->isVisibleTo(content_))
                scroll_->ensureVisible(0, card->mapTo(content_, QPoint(0, 0)).y(), 0, 12);
        });
        return;
    }
    statusBar()->showMessage("项目内容已更新，可重新查找这一项", 5000);
}

void Window::findProjectContent() {
    if (startupLocked_ || project_.isEmpty()) return;
    const auto projectId = recordText(project_, "id");
    const auto project = store_.get(projectId);
    QDialog dialog(this);
    dialog.setWindowTitle("查找项目内容");
    dialog.resize(qMin(780, screen()->availableGeometry().width() - 50), 520);
    auto layout = new QVBoxLayout(&dialog);
    auto search = new QLineEdit;
    search->setObjectName("projectFinderQuery");
    search->setAccessibleName("搜索当前项目");
    search->setPlaceholderText("搜索镜号、场次、名称、文件或任务号");
    layout->addWidget(search);
    auto list = new QTreeWidget;
    list->setObjectName("projectFinderResults");
    list->setAccessibleName("项目内容");
    list->setRootIsDecorated(false);
    list->setUniformRowHeights(true);
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list->setHeaderLabels({"类型", "名称", "位置或编号"});
    list->setColumnWidth(0, 80);
    list->setColumnWidth(1, 290);
    layout->addWidget(list, 1);
    auto status = new QLabel;
    status->setAccessibleName("查找结果");
    auto buttons = new QHBoxLayout;
    buttons->addWidget(status, 1);
    auto reference = new QPushButton("带入导演对话");
    reference->setObjectName("projectFinderDiscuss");
    reference->setToolTip("按住 Ctrl 或 Shift 可选中多个镜头");
    auto open = new QPushButton("打开");
    open->setObjectName("projectFinderOpen");
    buttons->addWidget(reference);
    buttons->addWidget(open);
    layout->addLayout(buttons);
    enum { Kind = Qt::UserRole, Id, Search };
    const auto add = [&](const QString &kind, const QString &type, const QString &name, const QString &id,
                         const QString &where, const QString &more = {}) {
        if (id.isEmpty()) return;
        const auto title = Access::publicText(name).simplified();
        auto item = new QTreeWidgetItem(list, {type, title.isEmpty() ? id : title, where});
        item->setData(0, Kind, kind);
        item->setData(0, Id, id);
        item->setData(0, Search, searchable(type + " " + title + " " + where + " " + id + " " + more));
        item->setToolTip(1, title);
    };
    QHash<QString, QString> sceneNames;
    for (const auto &v : project["scenes"].toArray()) {
        const auto row = v.toObject();
        sceneNames[recordText(row, "id")] = recordText(row, "title");
        add("scenes", "场次", recordText(row, "title"), recordText(row, "id"), recordText(row, "id"), recordText(row, "episode_id"));
    }
    for (const auto &v : project["shots"].toArray()) {
        const auto row = v.toObject();
        const auto scene = recordText(row, "scene_id"), id = recordText(row, "id");
        add("shots", "镜头", recordText(row, "title"), id, scene + "  /  " + id,
            sceneNames.value(scene) + " " + recordText(row, "episode_id") + " " + recordText(row, "action"));
    }
    for (const auto &v : project["assets"].toArray()) {
        const auto row = v.toObject();
        add("assets", "资产", recordText(row, "title"), recordText(row, "id"), recordText(row, "id"), recordText(row, "name"));
    }
    for (const auto &v : project["timeline"].toArray()) {
        const auto row = v.toObject();
        add("timeline", "剪辑", row["title"].toString(row["text"].toString(row["shot_id"].toString())),
            recordText(row, "id"), recordText(row, "id"), recordText(row, "track"));
    }
    for (const auto &v : store_.media(projectId)) {
        const auto row = v.toObject();
        add("media", "文件", recordText(row, "name"), recordText(row, "id"), recordText(row, "id"));
    }
    for (const auto &v : store_.jobs(projectId)) {
        const auto row = v.toObject(), payload = row["payload"].toObject(), plan = payload["plan"].toObject();
        const auto item = plan["target_context"].toObject()["item"].toObject();
        const auto title = item["title"].toString(payload["text"].toString(plan["target_id"].toString()));
        add("jobs", "任务", title, recordText(row, "id"), recordText(row, "id"),
            recordText(plan, "target_id") + " " + recordText(row, "origin_agent_job"));
    }
    const auto update = [&] {
        const auto rows = list->selectedItems();
        bool discuss = !rows.isEmpty();
        for (const auto row : rows) {
            const auto kind = row->data(0, Kind).toString();
            discuss &= rows.size() > 1 ? kind == "shots" : QStringList{"shots", "assets", "timeline", "media"}.contains(kind);
        }
        reference->setEnabled(discuss);
        open->setEnabled(rows.size() == 1);
        reference->setText(rows.size() > 1 ? QString("将 %1 个镜头带入对话").arg(rows.size()) : "带入导演对话");
    };
    connect(list, &QTreeWidget::itemSelectionChanged, &dialog, update);
    const auto filter = [&](const QString &query) {
        const auto terms = searchable(query).split(' ', Qt::SkipEmptyParts);
        QTreeWidgetItem *first = nullptr;
        int hits = 0;
        QSignalBlocker blocker(list);
        list->clearSelection();
        for (int i = 0; i < list->topLevelItemCount(); ++i) {
            auto item = list->topLevelItem(i);
            const auto haystack = item->data(0, Search).toString();
            const bool matches = std::all_of(terms.begin(), terms.end(), [&](const QString &term) { return haystack.contains(term); });
            item->setHidden(!matches);
            if (matches) { if (!first) first = item; ++hits; }
        }
        list->setCurrentItem(first);
        if (first) first->setSelected(true);
        status->setText(hits ? QString("%1 项").arg(hits) : "没有匹配内容");
        update();
    };
    connect(search, &QLineEdit::textChanged, &dialog, filter);
    connect(search, &QLineEdit::returnPressed, open, &QPushButton::click);
    connect(list, &QTreeWidget::itemActivated, &dialog, [&](QTreeWidgetItem *, int) { if (open->isEnabled()) dialog.accept(); });
    connect(open, &QPushButton::clicked, &dialog, &QDialog::accept);
    bool discuss = false;
    connect(reference, &QPushButton::clicked, &dialog, [&] { discuss = true; dialog.accept(); });
    open->setDefault(true);
    reference->setAutoDefault(false);
    filter({});
    search->setFocus();
    if (dialog.exec() != QDialog::Accepted || recordText(project_, "id") != projectId) return;
    const auto rows = list->selectedItems();
    if (rows.isEmpty()) return;
    const auto kind = rows.first()->data(0, Kind).toString(), id = rows.first()->data(0, Id).toString();
    if (!discuss && (kind == "jobs" || kind == "shots" || kind == "assets")) { revealProjectCard(kind, id); return; }
    if (!discuss && kind == "media") { reviewMedia(id); return; }
    const auto live = store_.get(projectId);
    if (discuss && rows.size() > 1) {
        QStringList ids;
        QSet<QString> selected;
        for (const auto row : rows) selected.insert(row->data(0, Id).toString());
        for (const auto &v : live["shots"].toArray())
            if (selected.contains(recordText(v.toObject(), "id"))) ids << recordText(v.toObject(), "id");
        if (ids.size() != selected.size()) throw Failure("所选镜头已更新，请重新选择");
        showStage(0);
        if (stage_ != 0) return;
        const QString scope = "所选镜头：" + ids.join("、");
        if (!composer_->toPlainText().contains(scope)) composer_->appendPlainText(scope);
        composer_->setFocus();
        return;
    }
    Object record;
    if (kind == "media") record = store_.medium(id, projectId);
    else for (const auto &v : live[kind].toArray()) if (v.toObject()["id"] == id) { record = v.toObject(); break; }
    if (record.isEmpty()) throw Failure("所选内容已更新，请重新查找");
    if (discuss) referToDirector(kind, record);
    else if (leaveEdits()) editObject(kind, record);
}

void Window::openProjectPalette() {
    if (startupLocked_ || project_.isEmpty()) return;
    const auto projectId = recordText(project_, "id");
    const auto project = store_.get(projectId);
    QDialog dialog(this);
    dialog.setObjectName("projectPalette");
    dialog.setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    dialog.setModal(true);
    dialog.setFixedSize(720, 480);
    dialog.setStyleSheet("QDialog#projectPalette { background:#15171D; border:1px solid #303543; border-radius:14px; }"
                         "QLineEdit#projectPaletteQuery { background:#171A21; border:1px solid #8C6BFF; border-radius:8px;"
                         " padding:9px 11px; font-size:14px; }"
                         "QListWidget#projectPaletteResults { border:0; background:#12141A; border-radius:8px; }"
                         "QListWidget#projectPaletteResults::item { padding:8px 10px; border-radius:6px; color:#D9D8D4; }"
                         "QListWidget#projectPaletteResults::item:selected { background:#2E2749; color:#FFFFFF; }");
    auto layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(14, 14, 14, 12);
    layout->setSpacing(8);
    auto query = new QLineEdit;
    query->setObjectName("projectPaletteQuery");
    query->setPlaceholderText("输入镜号、场次、素材名或任务号…");
    query->setAccessibleName("全项目搜索");
    layout->addWidget(query);
    auto list = new QListWidget;
    list->setObjectName("projectPaletteResults");
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setUniformItemSizes(false);
    layout->addWidget(list, 1);
    auto hint = new QLabel("↑↓ 选择 · Enter 打开 · Esc 关闭");
    hint->setObjectName("status");
    hint->setStyleSheet("color:#6F7380;font-size:11px;");
    layout->addWidget(hint);

    enum { Kind = Qt::UserRole, Id, Search };
    const auto add = [&](const QString &kind, const QString &type, const QString &name,
                         const QString &id, const QString &where, const QString &more = {}) {
        if (id.isEmpty()) return;
        const auto title = Access::publicText(name).simplified();
        auto item = new QListWidgetItem(list);
        item->setText(type + "   " + (title.isEmpty() ? id : title) + (where.isEmpty() ? QString()
                                                                                        : "   ·   " + where));
        item->setData(Kind, kind);
        item->setData(Id, id);
        item->setData(Search, searchable(type + " " + title + " " + where + " " + id + " " + more));
        item->setSizeHint(QSize(0, 38));
    };
    for (const auto &value : store_.projects()) {
        const auto row = value.toObject();
        if (recordText(row, "id") == projectId) continue;
        add("project", "作品", recordText(row, "title"), recordText(row, "id"), "切换作品");
    }
    QHash<QString, QString> sceneNames;
    for (const auto &value : project["scenes"].toArray()) {
        const auto row = value.toObject();
        sceneNames[recordText(row, "id")] = recordText(row, "title");
        add("scenes", "场次", recordText(row, "title"), recordText(row, "id"), recordText(row, "id"),
            recordText(row, "episode_id"));
    }
    for (const auto &value : project["shots"].toArray()) {
        const auto row = value.toObject();
        const auto scene = recordText(row, "scene_id");
        add("shots", "镜头", recordText(row, "title"), recordText(row, "id"),
            scene + " / " + recordText(row, "id"),
            sceneNames.value(scene) + " " + recordText(row, "action") + " " + recordText(row, "episode_id"));
    }
    for (const auto &value : project["assets"].toArray()) {
        const auto row = value.toObject();
        add("assets", "资产", recordText(row, "title"), recordText(row, "id"), recordText(row, "id"),
            recordText(row, "name"));
    }
    for (const auto &value : store_.media(projectId)) {
        const auto row = value.toObject();
        add("media", "文件", recordText(row, "name"), recordText(row, "id"), recordText(row, "kind"));
    }
    for (const auto &value : store_.jobs(projectId)) {
        const auto row = value.toObject();
        const auto plan = row["payload"].toObject()["plan"].toObject();
        const auto item = plan["target_context"].toObject()["item"].toObject();
        add("jobs", "任务", item["title"].toString(plan["target_id"].toString("任务")),
            recordText(row, "id"), recordText(row, "kind"),
            recordText(plan, "target_id"));
    }

    const auto activate = [&] {
        auto item = list->currentItem();
        if (!item || item->isHidden()) return false;
        const auto kind = item->data(Kind).toString();
        const auto id = item->data(Id).toString();
        dialog.accept();
        if (kind == "project") {
            if (leaveEdits()) loadProject(id);
        } else if (kind == "media") {
            reviewMedia(id, true);
        } else if (kind == "scenes") {
            showStage(8);
        } else {
            revealProjectCard(kind, id);
        }
        return true;
    };
    const auto filter = [&](const QString &text) {
        const auto terms = searchable(text).split(' ', Qt::SkipEmptyParts);
        QListWidgetItem *first = nullptr;
        int hits = 0;
        QSignalBlocker blocker(list);
        for (int index = 0; index < list->count(); ++index) {
            auto item = list->item(index);
            const auto haystack = item->data(Search).toString();
            const bool matches = std::all_of(terms.begin(), terms.end(), [&](const QString &term) {
                return haystack.contains(term);
            });
            item->setHidden(!matches);
            if (matches && !first) first = item;
            if (matches) ++hits;
        }
        list->setCurrentItem(first);
        hint->setText(hits ? QString("%1 项 · ↑↓ 选择 · Enter 打开 · Esc 关闭").arg(hits)
                           : "没有匹配内容 · Esc 关闭");
    };
    connect(query, &QLineEdit::textChanged, &dialog, filter);
    connect(query, &QLineEdit::returnPressed, &dialog, [&] { activate(); });
    connect(list, &QListWidget::itemActivated, &dialog, [&](QListWidgetItem *) { activate(); });
    class KeyFilter final : public QObject {
      public:
        std::function<bool(int)> key;
        bool eventFilter(QObject *object, QEvent *event) override {
            if (event->type() != QEvent::KeyPress) return QObject::eventFilter(object, event);
            return key(static_cast<QKeyEvent *>(event)->key());
        }
    };
    auto keyFilter = new KeyFilter;
    keyFilter->key = [&](int key) {
        if (key == Qt::Key_Escape) { dialog.reject(); return true; }
        if (key == Qt::Key_Down || key == Qt::Key_Up) {
            int index = list->currentRow();
            const int step = key == Qt::Key_Down ? 1 : -1;
            for (index += step; index >= 0 && index < list->count(); index += step)
                if (!list->item(index)->isHidden()) { list->setCurrentRow(index); break; }
            return true;
        }
        return false;
    };
    query->installEventFilter(keyFilter);
    filter({});
    query->setFocus();
    dialog.move(mapToGlobal(rect().center()) - QPoint(dialog.width() / 2, dialog.height() / 2));
    dialog.exec();
    delete keyFilter;
}

