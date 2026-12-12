#include "window.h"
#include "production-overview.h"
#include "overview-deck.h"
#include <algorithm>

void Window::renderProductionOverview() {
    using namespace ProductionOverview;
    const auto projectId = project_["id"].toString();
    const auto latest = latestDirectorJob(refreshedJobs_, projectId);
    const auto owner = store_.setting("canvas-session")["account_id"].toString();
    Object draft;
    for (const auto &value : refreshedJobs_) {
        const auto job = value.toObject();
        const auto draftId = job["direction_active_draft"].toString();
        const auto author = job["protected_account_id"].toString();
        if (job["kind"] != "agent" || draftId.isEmpty() || (!author.isEmpty() && author != owner)) continue;
        const auto candidate = store_.directionDraft(projectId, draftId);
        if (candidate["status"] == "draft") {
            draft = candidate;
            break;
        }
    }
    const auto staged = draft["patch"].toObject();
    const auto rows = scenes(project_, store_.media(projectId));
    const QStringList phases{"导演设计", "文字分镜", "资产采用", "剪辑与声音"};
    const std::array<int, 4> destinations{1, 3, 2, 4};

    auto makeText = [](const QString &text, bool wrap = true) {
        auto label = new QLabel(text);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(wrap);
        return label;
    };
    auto top = new QHBoxLayout;
    auto state = latest["receipt_check"].toObject()["message"].toString();
    if (state.isEmpty()) {
        const QMap<QString, QString> statuses{{"queued", "导演任务排队中"}, {"running", "导演任务执行中"},
            {"unknown", "原导演任务待核对"}, {"failed", "上一导演任务已中断"}, {"cancelled", "上一导演任务已停止"},
            {"succeeded", "上一导演任务已结束"}};
        state = statuses.value(latest["status"].toString(), "尚无导演任务");
    }
    auto status = makeText(state);
    status->setStyleSheet("color:#8F93A0");
    top->addWidget(status, 1);
    top->addWidget(button("制作队列 ↗", [this] { showStage(5); }));
    contentLayout_->addLayout(top);

    if (draft["status"] == "draft") {
        auto summary = QString("暂存稿已有 %1 场、%2 个文字镜头")
            .arg(staged["scenes"].toArray().size()).arg(staged["shots"].toArray().size());
        if (draft["base_revision"] != project_["revision"]) summary += " · 项目已更新，提交前需核对";
        auto draftLabel = makeText(summary);
        draftLabel->setObjectName("overviewDraft");
        draftLabel->setStyleSheet("background:#262A34;color:#EDECE8;padding:10px 12px;border-radius:5px");
        contentLayout_->addWidget(draftLabel);
    }
    if (rows.isEmpty()) {
        contentLayout_->addWidget(makeText("正式项目还没有场次。可在导演对话继续设计，或打开导演设计查看剧本。"));
        contentLayout_->addWidget(button("打开导演设计 →", [this] { showStage(1); }), 0, Qt::AlignLeft);
        return;
    }

    auto filters = new QHBoxLayout;
    filters->addWidget(makeText(QString("正式项目 · %1 场").arg(rows.size()), false));
    filters->addStretch();
    auto attention = new QCheckBox("只看待办");
    attention->setChecked(overviewAttentionOnly_);
    filters->addWidget(attention);
    contentLayout_->addLayout(filters);

    auto matrix = new QTreeWidget;
    matrix->setObjectName("productionOverviewMatrix");
    matrix->setAccessibleName("按场次查看制作进度");
    matrix->setColumnCount(5);
    matrix->setHeaderLabels(QStringList{"场次"} + phases);
    matrix->setRootIsDecorated(false);
    matrix->setItemsExpandable(false);
    matrix->setUniformRowHeights(true);
    matrix->setAlternatingRowColors(true);
    matrix->setSelectionBehavior(QAbstractItemView::SelectItems);
    matrix->setTextElideMode(Qt::ElideRight);
    matrix->header()->setStretchLastSection(false);
    matrix->header()->setMinimumSectionSize(80);
    for (int column = 0; column < 5; ++column) matrix->header()->setSectionResizeMode(column, QHeaderView::Stretch);
    matrix->setStyleSheet("QTreeWidget {background:#1A1D25;alternate-background-color:#171A21;border:0;color:#E8E7E3}"
        "QTreeWidget::item {height:36px;padding:0 8px} QTreeWidget::item:selected {background:#241F38;color:#E8E7E3}"
        "QHeaderView::section {background:#262A34;color:#EDECE8;border:0;padding:9px 8px}");
    for (qsizetype index = 0; index < rows.size(); ++index) {
        const auto &row = rows[index];
        auto item = new QTreeWidgetItem(matrix);
        item->setData(0, Qt::UserRole, index);
        item->setText(0, row.title);
        item->setToolTip(0, row.title.toHtmlEscaped());
        for (int column = 1; column < 5; ++column) {
            const auto &phase = row.phases[column - 1];
            item->setText(column, phase.label);
            item->setToolTip(column, phase.detail.toHtmlEscaped());
            const auto color = phase.needsAttention ? "#865e36" : phase.label == "未记录绑定" ? "#696355" : "#EDECE8";
            item->setForeground(column, QColor(color));
        }
    }
    auto *deck = new SceneDeck([this](const Object &shot) { editObject("shots", shot); },
        [this, projectId](const QString &id, const QSize &size) {
            try {
                QImageReader reader(store_.mediaPath(id, projectId));
                const auto original = reader.size();
                if (original.isValid()) reader.setScaledSize(original.scaled(size, Qt::KeepAspectRatio));
                return reader.read();
            } catch (const Failure &) { return QImage{}; }
        });
    deck->setAccessibleName("场次镜头浏览");
    contentLayout_->addWidget(deck);
    contentLayout_->addWidget(matrix);

    auto inspector = new QWidget;
    auto detailLayout = new QVBoxLayout(inspector);
    detailLayout->setContentsMargins(0, 2, 0, 0);
    detailLayout->setSpacing(8);
    auto heading = makeText({});
    heading->setStyleSheet("font-weight:600;color:#E8E7E3");
    auto detail = makeText({});
    detail->setObjectName("productionOverviewDetail");
    detail->setStyleSheet("color:#8F93A0");
    auto open = button("打开阶段 →", [this, destinations] { showStage(destinations[overviewColumn_ - 1]); });
    detailLayout->addWidget(heading);
    detailLayout->addWidget(detail);
    detailLayout->addWidget(open, 0, Qt::AlignLeft);
    contentLayout_->addWidget(inspector);
    const auto shots = project_["shots"].toArray();
    auto select = [this, rows, phases, heading, detail, open, deck, shots](QTreeWidgetItem *item, int column) {
        if (!item) {
            deck->setScene(nullptr, shots);
            heading->setText("当前筛选下没有待办场次");
            detail->clear();
            open->hide();
            return;
        }
        const auto &row = rows.at(item->data(0, Qt::UserRole).toLongLong());
        deck->setScene(&row, shots);
        overviewScene_ = row.id;
        overviewColumn_ = qBound(1, column, 4);
        heading->setText(row.title + " · " + phases.at(overviewColumn_ - 1));
        detail->setText(row.phases[overviewColumn_ - 1].detail);
        open->setText("打开" + phases.at(overviewColumn_ - 1) + " →");
        open->show();
    };
    connect(matrix, &QTreeWidget::currentItemChanged, inspector, [matrix, select](QTreeWidgetItem *item) {
        select(item, matrix->currentColumn());
    });
    connect(matrix, &QTreeWidget::itemSelectionChanged, inspector, [matrix, select] {
        select(matrix->currentItem(), matrix->currentColumn());
    });
    connect(matrix, &QTreeWidget::itemDoubleClicked, inspector, [this, destinations](QTreeWidgetItem *, int column) {
        showStage(destinations[qBound(1, column, 4) - 1]);
    });
    auto filter = [this, rows, matrix, select](bool onlyAttention) {
        overviewAttentionOnly_ = onlyAttention;
        QTreeWidgetItem *first = nullptr, *selected = nullptr;
        int visibleRows = 0;
        for (int index = 0; index < matrix->topLevelItemCount(); ++index) {
            auto item = matrix->topLevelItem(index);
            const auto &row = rows.at(index);
            const bool visible = !onlyAttention || std::any_of(row.phases.begin(), row.phases.end(),
                [](const auto &phase) { return phase.needsAttention; });
            item->setHidden(!visible);
            if (!visible) continue;
            ++visibleRows;
            if (!first) first = item;
            if (row.id == overviewScene_) selected = item;
        }
        if (!selected) selected = first;
        matrix->setFixedHeight(matrix->header()->sizeHint().height() + 36 * qBound(1, visibleRows, 11) + 2);
        matrix->setCurrentItem(selected, overviewColumn_);
        select(selected, overviewColumn_);
    };
    connect(attention, &QCheckBox::toggled, inspector, filter);
    filter(overviewAttentionOnly_);
}
