#include "workflow-studio.h"

#include <QFileDialog>

namespace {
QString nodeStatusBadge(const QString &status) {
    if (status == "cached") return QStringLiteral("⚡ 缓存命中");
    if (status == "passed") return QStringLiteral("● 已通过");
    if (status == "approved") return QStringLiteral("✓ 已批准");
    if (status == "waiting_approval") return QStringLiteral("⏸ 待审批");
    if (status == "needs_review") return QStringLiteral("⚠ 需复核");
    if (status == "failed") return QStringLiteral("✕ 失败");
    if (status == "blocked") return QStringLiteral("⊘ 上游阻塞");
    return QStringLiteral("○ 待执行");
}
} // namespace

WorkflowStudio::WorkflowStudio(Store &store, QWidget *parent)
    : QWidget(parent), store_(store) {
    setStyleSheet(R"(
        QWidget#workflowStudio { background:#0A0B0F; color:#F5F4F0; }
        QWidget#workflowStudioBar { background:#0F1117; border-bottom:1px solid #1E2230; }
    )");
    setObjectName("workflowStudio");

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ---- Unified 56px Top Chrome Bar (156px right reserve for frameless windowControls) ----
    auto *headerBar = new QWidget(this);
    headerBar->setObjectName("workflowStudioBar");
    headerBar->setFixedHeight(56);
    auto *bar = new QHBoxLayout(headerBar);
    bar->setContentsMargins(18, 10, 156, 10);
    bar->setSpacing(10);

    auto *back = new QPushButton("← 返回导演台", headerBar);
    back->setObjectName("workflowBackBtn");
    back->setProperty("chip", true);
    back->setFixedHeight(32);
    back->setCursor(Qt::PointingHandCursor);

    auto *title = new QLabel("FBW-X 工作流编排台", headerBar);
    title->setStyleSheet("font-family:'Segoe UI Variable Display','Microsoft YaHei UI';font-size:15px;font-weight:700;color:#FFFFFF;");
    auto *badge = new QLabel("增量缓存 · 质检自愈 · 三模混合算力", headerBar);
    badge->setStyleSheet("color:#B7A4FF;font-size:11px;font-weight:600;background:rgba(139,109,255,0.14);border:1px solid rgba(139,109,255,0.30);border-radius:6px;padding:3px 9px;");

    auto *importBtn = new QPushButton("导入工作流 JSON", headerBar);
    importBtn->setObjectName("workflowImportBtn");
    importBtn->setProperty("chip", true);
    importBtn->setFixedHeight(32);
    importBtn->setCursor(Qt::PointingHandCursor);

    auto *exportBtn = new QPushButton("导出当前模板", headerBar);
    exportBtn->setObjectName("workflowExportBtn");
    exportBtn->setProperty("chip", true);
    exportBtn->setFixedHeight(32);
    exportBtn->setCursor(Qt::PointingHandCursor);

    bar->addWidget(back);
    bar->addWidget(title);
    bar->addWidget(badge);
    bar->addStretch();
    bar->addWidget(importBtn);
    bar->addWidget(exportBtn);
    root->addWidget(headerBar);

    auto *bodyWrap = new QWidget(this);
    auto *bodyLayout = new QVBoxLayout(bodyWrap);
    bodyLayout->setContentsMargins(16, 14, 16, 16);
    bodyLayout->setSpacing(12);

    auto *splitter = new QSplitter(Qt::Horizontal, bodyWrap);
    splitter->setHandleWidth(8);

    // ---- Left: Template Catalog Card ----
    auto *leftPanel = new QFrame(splitter);
    leftPanel->setObjectName("panel");
    leftPanel->setMinimumWidth(300);
    auto *leftLayout = new QVBoxLayout(leftPanel);
    leftLayout->setContentsMargins(14, 14, 14, 14);
    leftLayout->setSpacing(10);
    auto *leftHeading = new QLabel("行业 SOP 工作流模板", leftPanel);
    leftHeading->setObjectName("sectionTitle");
    leftLayout->addWidget(leftHeading);
    templateList_ = new QListWidget(leftPanel);
    templateList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    templateList_->setTextElideMode(Qt::ElideRight);
    leftLayout->addWidget(templateList_, 1);
    templateDesc_ = new QLabel(leftPanel);
    templateDesc_->setWordWrap(true);
    templateDesc_->setStyleSheet("background:#11141D;border:1px solid #222736;padding:10px 12px;border-radius:8px;color:#CFCBF5;font-size:12px;line-height:1.5;");
    leftLayout->addWidget(templateDesc_);

    // ---- Center: Run Controls + DAG Nodes Card ----
    auto *centerPanel = new QFrame(splitter);
    centerPanel->setObjectName("panel");
    auto *centerLayout = new QVBoxLayout(centerPanel);
    centerLayout->setContentsMargins(16, 14, 16, 14);
    centerLayout->setSpacing(10);

    auto *briefRow = new QHBoxLayout;
    auto *briefHeading = new QLabel("任务输入 / 剧本简报", centerPanel);
    briefHeading->setObjectName("sectionTitle");
    briefRow->addWidget(briefHeading);
    briefRow->addStretch();
    auto *topoLabel = new QLabel("优先算力拓扑", centerPanel);
    topoLabel->setObjectName("fieldLabel");
    briefRow->addWidget(topoLabel);
    topologyPicker_ = new QComboBox(centerPanel);
    topologyPicker_->setFixedHeight(32);
    topologyPicker_->addItem("自动混合路由（推荐）", "");
    topologyPicker_->addItem("优先在线模型 API", "online");
    topologyPicker_->addItem("优先本机免费引擎", "local");
    topologyPicker_->addItem("优先云端/私有服务器", "remote_server");
    briefRow->addWidget(topologyPicker_);
    centerLayout->addLayout(briefRow);

    briefInput_ = new QPlainTextEdit(centerPanel);
    briefInput_->setPlaceholderText("输入本次创作或批量任务需求（例如：雨夜霓虹科幻预告片 / 旗舰耳机主图套图 / 行业趋势研报）");
    briefInput_->setMaximumHeight(82);
    centerLayout->addWidget(briefInput_);

    auto *actionRow = new QHBoxLayout;
    actionRow->setSpacing(8);
    runBtn_ = new QPushButton("一键启动工作流", centerPanel);
    runBtn_->setObjectName("primary");
    runBtn_->setProperty("primary", true);
    runBtn_->setFixedHeight(34);
    runBtn_->setCursor(Qt::PointingHandCursor);
    approveBtn_ = new QPushButton("批准当前审核门禁", centerPanel);
    approveBtn_->setFixedHeight(34);
    approveBtn_->setCursor(Qt::PointingHandCursor);
    rerunBtn_ = new QPushButton("单点重跑选中节点（跳过缓存）", centerPanel);
    rerunBtn_->setFixedHeight(34);
    rerunBtn_->setCursor(Qt::PointingHandCursor);
    actionRow->addWidget(runBtn_);
    actionRow->addWidget(approveBtn_);
    actionRow->addWidget(rerunBtn_);
    actionRow->addStretch();
    centerLayout->addLayout(actionRow);

    runMetrics_ = new QLabel("选择左侧模板并点击「一键启动工作流」即可运行。", centerPanel);
    runMetrics_->setStyleSheet("color:#B7A4FF;font-size:12px;font-weight:600;padding:2px 2px;");
    centerLayout->addWidget(runMetrics_);

    nodeList_ = new QListWidget(centerPanel);
    centerLayout->addWidget(nodeList_, 1);

    // ---- Right: Node Execution & QC Inspector Card ----
    auto *rightPanel = new QFrame(splitter);
    rightPanel->setObjectName("panel");
    auto *rightLayout = new QVBoxLayout(rightPanel);
    rightLayout->setContentsMargins(14, 14, 14, 14);
    rightLayout->setSpacing(10);
    auto *rightHeading = new QLabel("节点产出 / 质检评分 / 回退链详情", rightPanel);
    rightHeading->setObjectName("sectionTitle");
    rightLayout->addWidget(rightHeading);
    nodeInspector_ = new QPlainTextEdit(rightPanel);
    nodeInspector_->setReadOnly(true);
    nodeInspector_->setStyleSheet(
        "QPlainTextEdit { background:#0E1118; border:1px solid #222736; border-radius:8px; padding:10px;"
        "font-family:'Cascadia Mono','Consolas','Microsoft YaHei UI'; font-size:12px; color:#DCDCE6; }");
    rightLayout->addWidget(nodeInspector_, 1);

    splitter->setStretchFactor(0, 2);
    splitter->setStretchFactor(1, 3);
    splitter->setStretchFactor(2, 2);
    splitter->setSizes({330, 620, 440});
    bodyLayout->addWidget(splitter, 1);
    root->addWidget(bodyWrap, 1);

    connect(back, &QPushButton::clicked, this, &WorkflowStudio::backRequested);
    connect(templateList_, &QListWidget::currentRowChanged, this, [this](int) { loadSelectedTemplate(); });
    connect(runBtn_, &QPushButton::clicked, this, &WorkflowStudio::startSelectedWorkflow);
    connect(approveBtn_, &QPushButton::clicked, this, &WorkflowStudio::approveSelectedNode);
    connect(rerunBtn_, &QPushButton::clicked, this, &WorkflowStudio::rerunSelectedNode);
    connect(exportBtn, &QPushButton::clicked, this, &WorkflowStudio::exportSelectedTemplate);
    connect(importBtn, &QPushButton::clicked, this, &WorkflowStudio::importTemplate);
    connect(nodeList_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || row >= nodeList_->count()) return;
        const QString nid = nodeList_->item(row)->data(Qt::UserRole).toString();
        const auto runState = activeRun_["node_states"].toObject().value(nid);
        const auto runOutput = activeRun_["node_outputs"].toObject().value(nid);
        Object nodeSpec;
        const int tplRow = templateList_->currentRow();
        const auto wf = !activeRun_.isEmpty()
                            ? activeRun_["workflow"].toObject()
                            : (tplRow >= 0 && tplRow < templates_.size() ? templates_[tplRow].toObject() : Object{});
        for (const auto &entry : wf["nodes"].toArray()) {
            if (entry.toObject()["id"].toString() == nid) {
                nodeSpec = entry.toObject();
                break;
            }
        }
        if (runState.isUndefined() || runState.isNull()) {
            const Object detail{{"node_id", nid},
                                {"status", "pending（待执行，点击「一键启动工作流」后产出实时质检与回退链）"},
                                {"definition", nodeSpec}};
            nodeInspector_->setPlainText(QString::fromUtf8(json(detail, true)));
        } else {
            const Object detail{{"node_id", nid},
                                {"definition", nodeSpec},
                                {"state", runState},
                                {"output", runOutput}};
            nodeInspector_->setPlainText(QString::fromUtf8(json(detail, true)));
        }
    });

    reloadTemplates();
}

void WorkflowStudio::setProjectId(const QString &projectId) {
    projectId_ = projectId;
    const auto runs = WorkflowEngine::listRuns(store_, projectId_);
    if (!runs.isEmpty()) {
        activeRun_ = runs.first().toObject();
        renderActiveRun();
    }
}

void WorkflowStudio::reloadTemplates(const QString &selectId) {
    templates_ = WorkflowEngine::listTemplates(store_);
    templateList_->clear();
    int targetRow = 0;
    for (int i = 0; i < templates_.size(); ++i) {
        const auto wf = templates_[i].toObject();
        const QString id = wf["id"].toString();
        auto *item = new QListWidgetItem(
            QString("[%1] %2").arg(wf["pack"].toString("core"), wf["name"].toString(id)), templateList_);
        item->setData(Qt::UserRole, id);
        if (!selectId.isEmpty() && id == selectId) targetRow = i;
    }
    if (templateList_->count() > 0) templateList_->setCurrentRow(targetRow);
    loadSelectedTemplate();
}

void WorkflowStudio::loadSelectedTemplate() {
    const int row = templateList_->currentRow();
    if (row < 0 || row >= templates_.size()) return;
    const auto wf = templates_[row].toObject();
    templateDesc_->setText(wf["description"].toString());
    if (activeRun_.isEmpty() || activeRun_["workflow_id"] != wf["id"]) {
        nodeList_->clear();
        for (const auto &entry : wf["nodes"].toArray()) {
            const auto n = entry.toObject();
            auto *item = new QListWidgetItem(
                QString("○ 待执行  |  %1  (%2)").arg(n["title"].toString(), n["type"].toString()), nodeList_);
            item->setData(Qt::UserRole, n["id"].toString());
        }
        nodeInspector_->setPlainText(QString::fromUtf8(json(wf, true)));
        runMetrics_->setText(QString("模板就绪 · 共 %1 个 DAG 节点").arg(wf["nodes"].toArray().size()));
    }
}

void WorkflowStudio::renderActiveRun() {
    if (activeRun_.isEmpty()) return;
    const auto wf = activeRun_["workflow"].toObject();
    const auto states = activeRun_["node_states"].toObject();
    const auto metrics = activeRun_["metrics"].toObject();
    runMetrics_->setText(QString("运行 %1 · 状态：%2 · 通过 %3/%4 · 缓存命中 %5 · 待审批 %6 · 需复核/失败 %7")
                             .arg(activeRun_["id"].toString().left(10), activeRun_["status"].toString())
                             .arg(metrics["passed_nodes"].toInt())
                             .arg(metrics["total_nodes"].toInt())
                             .arg(metrics["cache_hits"].toInt())
                             .arg(metrics["waiting_nodes"].toInt())
                             .arg(metrics["failed_nodes"].toInt()));

    nodeList_->clear();
    for (const auto &entry : wf["nodes"].toArray()) {
        const auto n = entry.toObject();
        const QString nid = n["id"].toString();
        const auto st = states[nid].toObject();
        const QString status = st["status"].toString("pending");
        const QString provider = st["provider_id"].toString();
        const QString dep = st["deployment"].toString();
        const double score = st["qc_score"].toDouble(1.0);
        const QString extra = provider.isEmpty()
                                  ? st["error"].toString(st["message"].toString())
                                  : QString("%1 [%2] · QC %3 · %4 ms")
                                        .arg(provider, dep)
                                        .arg(score, 0, 'f', 2)
                                        .arg(int(st["latency_ms"].toDouble()));
        auto *item = new QListWidgetItem(
            QString("%1  |  %2  —  %3").arg(nodeStatusBadge(status), n["title"].toString(), extra), nodeList_);
        item->setData(Qt::UserRole, nid);
    }
    if (nodeList_->count() > 0) nodeList_->setCurrentRow(0);
}

void WorkflowStudio::startSelectedWorkflow() {
    const int row = templateList_->currentRow();
    if (row < 0 || row >= templates_.size()) return;
    const auto wf = templates_[row].toObject();
    const QString brief = briefInput_->toPlainText().trimmed().isEmpty()
                              ? QStringLiteral("默认示例创作简报")
                              : briefInput_->toPlainText().trimmed();
    try {
        activeRun_ = WorkflowEngine::startRun(store_, projectId_.isEmpty() ? QStringLiteral("default") : projectId_, wf,
                                              Object{{"brief", brief}}, topologyPicker_->currentData().toString());
        renderActiveRun();
    } catch (const std::exception &e) {
        runMetrics_->setText("启动失败：" + QString::fromUtf8(e.what()));
    }
}

void WorkflowStudio::approveSelectedNode() {
    if (activeRun_.isEmpty() || !nodeList_->currentItem()) return;
    const QString nid = nodeList_->currentItem()->data(Qt::UserRole).toString();
    try {
        activeRun_ = WorkflowEngine::approveGate(store_, activeRun_["id"].toString(), nid, "工作台人工确认通过");
        renderActiveRun();
    } catch (const std::exception &e) {
        runMetrics_->setText("审批提示：" + QString::fromUtf8(e.what()));
    }
}

void WorkflowStudio::rerunSelectedNode() {
    if (activeRun_.isEmpty() || !nodeList_->currentItem()) return;
    const QString nid = nodeList_->currentItem()->data(Qt::UserRole).toString();
    try {
        activeRun_ = WorkflowEngine::rerunNode(store_, activeRun_["id"].toString(), nid, true);
        renderActiveRun();
    } catch (const std::exception &e) {
        runMetrics_->setText("单点重跑失败：" + QString::fromUtf8(e.what()));
    }
}

void WorkflowStudio::exportSelectedTemplate() {
    const int row = templateList_->currentRow();
    if (row < 0 || row >= templates_.size()) return;
    const auto wf = templates_[row].toObject();
    const QString path = QFileDialog::getSaveFileName(this, "导出工作流模板", wf["id"].toString() + ".json", "JSON (*.json)");
    if (path.isEmpty()) return;
    writeBytes(path, json(wf, true));
    runMetrics_->setText("已导出工作流模板：" + path);
}

void WorkflowStudio::importTemplate() {
    const QString path = QFileDialog::getOpenFileName(this, "导入工作流模板 JSON", QString(), "JSON (*.json)");
    if (path.isEmpty()) return;
    try {
        const auto wf = readJson(path);
        WorkflowEngine::saveTemplate(store_, wf);
        reloadTemplates(wf["id"].toString());
        runMetrics_->setText("已导入工作流模板：" + wf["name"].toString());
    } catch (const std::exception &e) {
        runMetrics_->setText("导入失败：" + QString::fromUtf8(e.what()));
    }
}
