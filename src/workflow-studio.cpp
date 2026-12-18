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
        QWidget#workflowStudio { background:#12141A; color:#EAE8E3; }
        QLabel { color:#C5C2BA; font-size:12px; }
        QListWidget, QPlainTextEdit, QComboBox { background:#191C24; color:#F2F0EB; border:1px solid #2D3240; border-radius:7px; padding:6px; }
        QListWidget::item { padding:8px; border-radius:5px; }
        QListWidget::item:selected { background:#2D2554; color:#FFFFFF; }
        QPushButton { background:#232734; color:#EDEAE4; border:1px solid #353B4B; border-radius:6px; padding:6px 12px; }
        QPushButton:hover { background:#2C3142; }
        QPushButton#primary { background:#7C5CFF; border-color:#7C5CFF; color:#FFFFFF; font-weight:600; }
    )");
    setObjectName("workflowStudio");

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 12, 16, 14);
    root->setSpacing(10);

    auto *bar = new QHBoxLayout;
    auto *back = new QPushButton("返回导演台", this);
    auto *title = new QLabel("FBW-X 工作流编排台 · 增量缓存 / 质检自愈 / 三模混合算力", this);
    title->setStyleSheet("font-size:16px;font-weight:700;color:#F5F3EE;");
    auto *importBtn = new QPushButton("导入工作流 JSON", this);
    auto *exportBtn = new QPushButton("导出当前模板", this);
    bar->addWidget(back);
    bar->addSpacing(10);
    bar->addWidget(title);
    bar->addStretch();
    bar->addWidget(importBtn);
    bar->addWidget(exportBtn);
    root->addLayout(bar);

    auto *splitter = new QSplitter(Qt::Horizontal, this);

    // ---- Left: Template Catalog ----
    auto *leftPanel = new QWidget(splitter);
    auto *leftLayout = new QVBoxLayout(leftPanel);
    leftLayout->setContentsMargins(0, 0, 6, 0);
    leftLayout->addWidget(new QLabel("行业 SOP 工作流模板", leftPanel));
    templateList_ = new QListWidget(leftPanel);
    leftLayout->addWidget(templateList_, 1);
    templateDesc_ = new QLabel(leftPanel);
    templateDesc_->setWordWrap(true);
    templateDesc_->setStyleSheet("background:#1A1D26;padding:8px;border-radius:6px;color:#CFCBF5;");
    leftLayout->addWidget(templateDesc_);

    // ---- Center: Run Controls + DAG Nodes ----
    auto *centerPanel = new QWidget(splitter);
    auto *centerLayout = new QVBoxLayout(centerPanel);
    centerLayout->setContentsMargins(6, 0, 6, 0);
    centerLayout->setSpacing(8);

    auto *briefRow = new QHBoxLayout;
    briefRow->addWidget(new QLabel("任务输入 / 剧本简报", centerPanel));
    briefRow->addStretch();
    briefRow->addWidget(new QLabel("优先算力拓扑：", centerPanel));
    topologyPicker_ = new QComboBox(centerPanel);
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
    runBtn_ = new QPushButton("一键启动工作流", centerPanel);
    runBtn_->setObjectName("primary");
    approveBtn_ = new QPushButton("批准当前审核门禁", centerPanel);
    rerunBtn_ = new QPushButton("单点重跑选中节点（跳过缓存）", centerPanel);
    actionRow->addWidget(runBtn_);
    actionRow->addWidget(approveBtn_);
    actionRow->addWidget(rerunBtn_);
    actionRow->addStretch();
    centerLayout->addLayout(actionRow);

    runMetrics_ = new QLabel("选择左侧模板并点击「一键启动工作流」即可运行。", centerPanel);
    runMetrics_->setStyleSheet("color:#9B96F0;font-weight:600;");
    centerLayout->addWidget(runMetrics_);

    nodeList_ = new QListWidget(centerPanel);
    centerLayout->addWidget(nodeList_, 1);

    // ---- Right: Node Execution & QC Inspector ----
    auto *rightPanel = new QWidget(splitter);
    auto *rightLayout = new QVBoxLayout(rightPanel);
    rightLayout->setContentsMargins(6, 0, 0, 0);
    rightLayout->addWidget(new QLabel("节点产出 / 质检评分 / 回退链详情", rightPanel));
    nodeInspector_ = new QPlainTextEdit(rightPanel);
    nodeInspector_->setReadOnly(true);
    rightLayout->addWidget(nodeInspector_, 1);

    splitter->setStretchFactor(0, 2);
    splitter->setStretchFactor(1, 3);
    splitter->setStretchFactor(2, 2);
    root->addWidget(splitter, 1);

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
        const Object detail{{"node_id", nid},
                            {"state", activeRun_["node_states"].toObject()[nid]},
                            {"output", activeRun_["node_outputs"].toObject()[nid]}};
        nodeInspector_->setPlainText(QString::fromUtf8(json(detail, true)));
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
