#include "team-center-dialog.h"

#include "mcp-bridge.h"
#include "memory-bank.h"
#include "pack-registry.h"
#include "team-bundle.h"
#include "usage-analytics.h"
#include <QClipboard>
#include <QFileDialog>
#include <QGuiApplication>

TeamCenterDialog::TeamCenterDialog(Store &store, QString appRoot, QString projectId, QWidget *parent)
    : QDialog(parent), store_(store), appRoot_(std::move(appRoot)), projectId_(std::move(projectId)) {
    MemoryBank::ensureSeeds(store_);
    setObjectName("teamCenterDialog");
    setWindowTitle("FBW-X OS · 生态、记忆与工作室团队中心");
    setMinimumSize(980, 660);
    setStyleSheet(R"(
        QDialog { background:#0E1016; color:#F5F4F0; }
    )");

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(20, 16, 20, 16);
    root->setSpacing(12);

    auto *headRow = new QHBoxLayout;
    auto *titleBox = new QVBoxLayout;
    titleBox->setSpacing(2);
    auto *title = new QLabel("FBW-X OS 生态、记忆与团队中心", this);
    title->setObjectName("pageTitle");
    auto *sub = new QLabel("统一管理行业 Pack 沙箱、跨项目风格 DNA 记忆库、原生 MCP 工具总线、零私钥团队包与效能看板", this);
    sub->setObjectName("caption");
    titleBox->addWidget(title);
    titleBox->addWidget(sub);
    headRow->addLayout(titleBox);
    headRow->addStretch();
    root->addLayout(headRow);

    auto *tabs = new QTabWidget(this);
    tabs->setObjectName("teamCenterTabs");
    root->addWidget(tabs, 1);

    // ---- Tab 1: Industry Packs ----
    auto *packTab = new QWidget(tabs);
    auto *packLayout = new QVBoxLayout(packTab);
    packLayout->setContentsMargins(12, 12, 12, 12);
    packLayout->setSpacing(10);
    packList_ = new QListWidget(packTab);
    packDetail_ = new QLabel(packTab);
    packDetail_->setWordWrap(true);
    packDetail_->setStyleSheet("background:#151824;border:1px solid #242938;padding:12px;border-radius:9px;color:#DFD8FF;");
    auto *packBtns = new QHBoxLayout;
    auto *toggleBtn = new QPushButton("启用 / 停用选中 Pack", packTab);
    auto *installBtn = new QPushButton("从目录安装行业 Pack", packTab);
    installBtn->setProperty("primary", true);
    auto *exportPackBtn = new QPushButton("导出 Pack 清单", packTab);
    packBtns->addWidget(toggleBtn);
    packBtns->addWidget(installBtn);
    packBtns->addWidget(exportPackBtn);
    packBtns->addStretch();
    packLayout->addWidget(packList_, 1);
    packLayout->addWidget(packDetail_);
    packLayout->addLayout(packBtns);
    tabs->addTab(packTab, "行业 Pack 与沙箱");

    // ---- Tab 2: Cross-Project Style DNA Memory Bank ----
    auto *memTab = new QWidget(tabs);
    auto *memLayout = new QVBoxLayout(memTab);
    memLayout->setContentsMargins(12, 12, 12, 12);
    memLayout->setSpacing(10);

    auto *memSearchRow = new QHBoxLayout;
    memSearch_ = new QLineEdit(memTab);
    memSearch_->setObjectName("memorySearchInput");
    memSearch_->setPlaceholderText("搜索工作室风格 DNA、高分 Prompt、角色锚点或运镜配方...");
    memCategory_ = new QComboBox(memTab);
    memCategory_->addItem("全部分类", "");
    memCategory_->addItem("风格 DNA (style_dna)", "style_dna");
    memCategory_->addItem("提示词配方 (prompt_recipe)", "prompt_recipe");
    memCategory_->addItem("角色锚点 (character_anchor)", "character_anchor");
    memCategory_->addItem("运镜公式 (camera_formula)", "camera_formula");
    auto *addMemBtn = new QPushButton("＋ 新建配方", memTab);
    addMemBtn->setProperty("primary", true);
    memSearchRow->addWidget(memSearch_, 1);
    memSearchRow->addWidget(memCategory_);
    memSearchRow->addWidget(addMemBtn);
    memLayout->addLayout(memSearchRow);

    memList_ = new QListWidget(memTab);
    memList_->setObjectName("memoryBankList");
    memLayout->addWidget(memList_, 1);

    memPreview_ = new QLabel("选择上方任意配方查看完整提示词、视觉规范与推荐算力线路。", memTab);
    memPreview_->setWordWrap(true);
    memPreview_->setStyleSheet("background:#151824;border:1px solid #242938;padding:12px;border-radius:9px;color:#E8E7E2;font-size:12px;");
    memLayout->addWidget(memPreview_);

    auto *memBtns = new QHBoxLayout;
    auto *copyMemBtn = new QPushButton("复制配方提示词", memTab);
    copyMemBtn->setProperty("chip", true);
    auto *delMemBtn = new QPushButton("删除配方", memTab);
    delMemBtn->setProperty("danger", true);
    memStatus_ = new QLabel("工作流高分产出（QC ≥ 0.85）将自动去重沉淀到此记忆库，可在 2D 工作流中一键插入。", memTab);
    memStatus_->setObjectName("caption");
    memBtns->addWidget(copyMemBtn);
    memBtns->addWidget(delMemBtn);
    memBtns->addSpacing(8);
    memBtns->addWidget(memStatus_, 1);
    memLayout->addLayout(memBtns);
    tabs->addTab(memTab, "风格 DNA 记忆库");

    // ---- Tab 3: Native MCP Tool Bus ----
    auto *mcpTab = new QWidget(tabs);
    auto *mcpLayout = new QVBoxLayout(mcpTab);
    mcpLayout->setContentsMargins(12, 12, 12, 12);
    mcpLayout->setSpacing(10);

    auto *mcpHint = new QLabel(
        "原生支持 JSON-RPC 2.0 MCP 工具服务（本地 stdio 进程 & 远程 HTTP 节点）。接入后可直接在 2D 工作流编排台的「mcp_tool」节点中调用。",
        mcpTab);
    mcpHint->setWordWrap(true);
    mcpHint->setObjectName("caption");
    mcpLayout->addWidget(mcpHint);

    mcpList_ = new QListWidget(mcpTab);
    mcpList_->setObjectName("mcpServerList");
    mcpLayout->addWidget(mcpList_, 1);

    mcpToolsView_ = new QLabel("选中 MCP 服务并点击「探测可用工具」，即可握手列出工具清单。", mcpTab);
    mcpToolsView_->setWordWrap(true);
    mcpToolsView_->setStyleSheet("background:#151824;border:1px solid #242938;padding:12px;border-radius:9px;color:#C4B5FF;font-family:'Cascadia Mono','Microsoft YaHei UI';font-size:12px;");
    mcpLayout->addWidget(mcpToolsView_);

    auto *mcpBtns = new QHBoxLayout;
    auto *addMcpBtn = new QPushButton("＋ 添加 MCP 服务", mcpTab);
    addMcpBtn->setProperty("primary", true);
    auto *probeMcpBtn = new QPushButton("探测可用工具", mcpTab);
    probeMcpBtn->setProperty("chip", true);
    auto *delMcpBtn = new QPushButton("移除服务", mcpTab);
    delMcpBtn->setProperty("danger", true);
    mcpStatus_ = new QLabel("", mcpTab);
    mcpStatus_->setObjectName("caption");
    mcpBtns->addWidget(addMcpBtn);
    mcpBtns->addWidget(probeMcpBtn);
    mcpBtns->addWidget(delMcpBtn);
    mcpBtns->addSpacing(8);
    mcpBtns->addWidget(mcpStatus_, 1);
    mcpLayout->addLayout(mcpBtns);
    tabs->addTab(mcpTab, "MCP 工具总线");

    // ---- Tab 4: Team Bundle (.fbwx-team.json) ----
    auto *teamTab = new QWidget(tabs);
    auto *teamLayout = new QVBoxLayout(teamTab);
    teamLayout->setContentsMargins(12, 12, 12, 12);
    teamLayout->setSpacing(12);
    auto *teamHint = new QLabel(
        "一键打包工作室/公司的公共模型线路（强制零私钥脱敏）、私有 GPU Worker 集群清单、行业 Pack 与自定义 SOP 工作流。\n"
        "新成员安装 FBW-X 后导入此包，3 分钟即可与全员保持相同的算力拓扑、工作流标准与质检门槛。",
        teamTab);
    teamHint->setWordWrap(true);
    teamLayout->addWidget(teamHint);
    auto *teamForm = new QFormLayout;
    teamNameEdit_ = new QLineEdit("FBW-X 工作室标准套件", teamTab);
    teamForm->addRow("团队套件名称", teamNameEdit_);
    teamLayout->addLayout(teamForm);
    auto *teamBtns = new QHBoxLayout;
    auto *exportTeamBtn = new QPushButton("一键导出脱敏团队包 (.fbwx-team.json)", teamTab);
    exportTeamBtn->setProperty("primary", true);
    auto *importTeamBtn = new QPushButton("导入团队标准包", teamTab);
    teamBtns->addWidget(exportTeamBtn);
    teamBtns->addWidget(importTeamBtn);
    teamBtns->addStretch();
    teamLayout->addLayout(teamBtns);
    bundleStatus_ = new QLabel("🛡 安全保障：导出过程强制执行递归敏感键脱敏，绝不包含任何 API Key、Cookie 或 DPAPI 密文。", teamTab);
    bundleStatus_->setWordWrap(true);
    bundleStatus_->setStyleSheet("color:#4CD99A;font-weight:600;");
    teamLayout->addWidget(bundleStatus_);
    teamLayout->addStretch();
    tabs->addTab(teamTab, "工作室团队同步");

    // ---- Tab 5: Visual Efficiency & Quality KPI Dashboard ----
    auto *dashTab = new QWidget(tabs);
    auto *dashLayout = new QVBoxLayout(dashTab);
    dashLayout->setContentsMargins(12, 12, 12, 12);
    dashLayout->setSpacing(12);

    auto *dashBar = new QHBoxLayout;
    dashBar->addWidget(new QLabel("实时汇总工作流增量缓存命中率、双层质检一次通过率、本地/私有算力占比与累计节省：", dashTab));
    dashBar->addStretch();
    auto *refreshBtn = new QPushButton("刷新看板", dashTab);
    refreshBtn->setProperty("chip", true);
    dashBar->addWidget(refreshBtn);
    dashLayout->addLayout(dashBar);

    auto *kpiRow = new QHBoxLayout;
    kpiRow->setSpacing(10);
    auto makeKpi = [&](const QString &cap, const QString &colorHex, QLabel *&outVal) {
        auto *card = new QFrame(dashTab);
        card->setObjectName("panel");
        auto *box = new QVBoxLayout(card);
        box->setContentsMargins(16, 14, 16, 14);
        box->setSpacing(6);
        auto *lbl = new QLabel(cap, card);
        lbl->setObjectName("overline");
        outVal = new QLabel("0%", card);
        outVal->setStyleSheet(QString("font-family:'Segoe UI Variable Display','Cascadia Mono';font-size:24px;font-weight:700;color:%1;").arg(colorHex));
        box->addWidget(lbl);
        box->addWidget(outVal);
        kpiRow->addWidget(card, 1);
    };
    makeKpi("增量缓存命中率", "#3AD29F", kpiCacheVal_);
    makeKpi("质检一次通过率", "#B7A4FF", kpiQcVal_);
    makeKpi("本地/私有算力占比", "#63B3FF", kpiLocalVal_);
    makeKpi("估算累计节省费用", "#F0B65A", kpiSavedVal_);
    dashLayout->addLayout(kpiRow);

    metricsSummary_ = new QLabel(dashTab);
    metricsSummary_->setWordWrap(true);
    metricsSummary_->setStyleSheet("background:#141720;border:1px solid #222736;border-radius:10px;padding:14px;color:#CFD3E2;font-size:13px;");
    dashLayout->addWidget(metricsSummary_);
    dashLayout->addStretch();
    tabs->addTab(dashTab, "效能与质量看板");

    auto *footer = new QHBoxLayout;
    footer->addStretch();
    auto *closeBtn = new QPushButton("关闭", this);
    footer->addWidget(closeBtn);
    root->addLayout(footer);

    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    connect(toggleBtn, &QPushButton::clicked, this, &TeamCenterDialog::toggleSelectedPack);
    connect(installBtn, &QPushButton::clicked, this, &TeamCenterDialog::installPackDir);
    connect(exportPackBtn, &QPushButton::clicked, this, &TeamCenterDialog::exportSelectedPack);
    connect(memSearch_, &QLineEdit::textChanged, this, [this] { reloadMemories(); });
    connect(memCategory_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] { reloadMemories(); });
    connect(addMemBtn, &QPushButton::clicked, this, &TeamCenterDialog::addMemoryDialog);
    connect(copyMemBtn, &QPushButton::clicked, this, &TeamCenterDialog::copySelectedMemory);
    connect(delMemBtn, &QPushButton::clicked, this, &TeamCenterDialog::deleteSelectedMemory);
    connect(addMcpBtn, &QPushButton::clicked, this, &TeamCenterDialog::addMcpServerDialog);
    connect(probeMcpBtn, &QPushButton::clicked, this, &TeamCenterDialog::discoverSelectedMcp);
    connect(delMcpBtn, &QPushButton::clicked, this, &TeamCenterDialog::deleteSelectedMcp);
    connect(exportTeamBtn, &QPushButton::clicked, this, &TeamCenterDialog::exportTeamBundle);
    connect(importTeamBtn, &QPushButton::clicked, this, &TeamCenterDialog::importTeamBundle);
    connect(refreshBtn, &QPushButton::clicked, this, &TeamCenterDialog::refreshMetrics);
    connect(packList_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || row >= packList_->count()) return;
        packDetail_->setText(packList_->item(row)->data(Qt::UserRole + 1).toString());
    });
    connect(memList_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || row >= memList_->count()) return;
        memPreview_->setText(memList_->item(row)->data(Qt::UserRole + 2).toString());
    });

    reloadPacks();
    reloadMemories();
    reloadMcpServers();
    refreshMetrics();
}

void TeamCenterDialog::reloadPacks() {
    packList_->clear();
    const auto packs = PackRegistry::listPacks(store_, appRoot_);
    for (const auto &entry : packs) {
        const auto p = entry.toObject();
        const bool enabled = p["enabled"].toBool(true);
        QStringList caps;
        for (const auto &c : p["capabilities"].toArray()) caps.append(c.toString());
        auto *item = new QListWidgetItem(
            QString("%1  [%2] %3 (v%4) · 技能 %5 · 工作流 %6")
                .arg(enabled ? "● 已启用" : "○ 已停用", p["id"].toString(), p["name"].toString(),
                     p["version"].toString())
                .arg(p["skills"].toArray().size())
                .arg(p["workflows"].toArray().size()),
            packList_);
        item->setData(Qt::UserRole, p["id"].toString());
        item->setData(Qt::UserRole + 1,
                      p["description"].toString() + "\n沙箱授权能力：" + (caps.isEmpty() ? "只读" : caps.join(" · ")));
        item->setData(Qt::UserRole + 2, enabled);
    }
    if (packList_->count() > 0) packList_->setCurrentRow(0);
}

void TeamCenterDialog::toggleSelectedPack() {
    auto *item = packList_->currentItem();
    if (!item) return;
    PackRegistry::setEnabled(store_, item->data(Qt::UserRole).toString(), !item->data(Qt::UserRole + 2).toBool());
    reloadPacks();
}

void TeamCenterDialog::installPackDir() {
    const QString dir = QFileDialog::getExistingDirectory(this, "选择包含 pack.json 的行业 Pack 目录");
    if (dir.isEmpty()) return;
    try {
        const auto p = PackRegistry::installFromDirectory(store_, dir);
        reloadPacks();
        packDetail_->setText("已成功安装行业 Pack：" + p["name"].toString());
    } catch (const std::exception &e) {
        packDetail_->setText("安装失败：" + QString::fromUtf8(e.what()));
    }
}

void TeamCenterDialog::exportSelectedPack() {
    auto *item = packList_->currentItem();
    if (!item) return;
    const QString id = item->data(Qt::UserRole).toString();
    const QString path = QFileDialog::getSaveFileName(this, "导出 Pack 清单", id + ".fbwx-pack.json", "JSON (*.json)");
    if (path.isEmpty()) return;
    try {
        writeBytes(path, json(PackRegistry::exportPack(store_, id, appRoot_), true));
        packDetail_->setText("已导出 Pack 清单：" + path);
    } catch (const std::exception &e) {
        packDetail_->setText("导出失败：" + QString::fromUtf8(e.what()));
    }
}

void TeamCenterDialog::reloadMemories() {
    memList_->clear();
    const auto items = MemoryBank::search(store_, memSearch_->text(), memCategory_->currentData().toString(), 40);
    for (const auto &v : items) {
        const auto m = v.toObject();
        auto *item = new QListWidgetItem(
            QString("[%1 · QC %2 · 复用 %3次]  %4")
                .arg(m["category"].toString("style_dna"))
                .arg(m["qc_score"].toDouble(0.9), 0, 'f', 2)
                .arg(m["use_count"].toInt())
                .arg(m["title"].toString()),
            memList_);
        item->setData(Qt::UserRole, m["id"].toString());
        item->setData(Qt::UserRole + 1, m["prompt"].toString());
        item->setData(Qt::UserRole + 2,
                      QString("配方标题：%1\n推荐线路：%2 [%3]\n视觉说明：%4\nPrompt：%5")
                          .arg(m["title"].toString(),
                               m["recommended_provider"].toString("auto"),
                               m["recommended_deployment"].toString("auto"),
                               m["style_notes"].toString(),
                               m["prompt"].toString()));
    }
    if (memList_->count() > 0) memList_->setCurrentRow(0);
    else memPreview_->setText("未找到匹配的风格 DNA 配方，可点击右上角「＋ 新建配方」沉淀团队经验。");
}

void TeamCenterDialog::addMemoryDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle("新建工作室风格 DNA / 提示词配方");
    dlg.setMinimumWidth(520);
    auto *lay = new QVBoxLayout(&dlg);
    auto *form = new QFormLayout;
    auto *titleEdit = new QLineEdit(&dlg);
    titleEdit->setPlaceholderText("例如：日系胶片逆光人像 / 商业化妆品微距棚拍");
    auto *catBox = new QComboBox(&dlg);
    catBox->addItems({"style_dna", "prompt_recipe", "character_anchor", "camera_formula"});
    auto *notesEdit = new QLineEdit(&dlg);
    notesEdit->setPlaceholderText("镜头语言、布光要点与避坑说明");
    auto *promptEdit = new QPlainTextEdit(&dlg);
    promptEdit->setPlaceholderText("输入可直接复用的高分 Prompt 配方...");
    promptEdit->setMinimumHeight(90);
    form->addRow("配方名称", titleEdit);
    form->addRow("分类", catBox);
    form->addRow("风格说明", notesEdit);
    form->addRow("Prompt", promptEdit);
    lay->addLayout(form);
    auto *btns = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dlg);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(btns);
    if (dlg.exec() != QDialog::Accepted) return;
    try {
        MemoryBank::save(store_, Object{{"title", titleEdit->text().trimmed()},
                                        {"category", catBox->currentText()},
                                        {"style_notes", notesEdit->text().trimmed()},
                                        {"prompt", promptEdit->toPlainText().trimmed()},
                                        {"qc_score", 0.92}});
        reloadMemories();
        memStatus_->setText("已保存到跨项目风格 DNA 记忆库。");
    } catch (const std::exception &e) {
        memStatus_->setText("保存失败：" + QString::fromUtf8(e.what()));
    }
}

void TeamCenterDialog::copySelectedMemory() {
    auto *item = memList_->currentItem();
    if (!item) return;
    if (auto *cb = QGuiApplication::clipboard()) cb->setText(item->data(Qt::UserRole + 1).toString());
    MemoryBank::markUsed(store_, item->data(Qt::UserRole).toString());
    reloadMemories();
    memStatus_->setText("已复制配方提示词到剪贴板并记录复用次数。");
}

void TeamCenterDialog::deleteSelectedMemory() {
    auto *item = memList_->currentItem();
    if (!item) return;
    MemoryBank::remove(store_, item->data(Qt::UserRole).toString());
    reloadMemories();
}

void TeamCenterDialog::reloadMcpServers() {
    mcpList_->clear();
    for (const auto &v : McpBridge::listServers(store_)) {
        const auto s = v.toObject();
        const QString endpoint = s["transport"].toString() == "http" ? s["url"].toString() : s["command"].toString();
        auto *item = new QListWidgetItem(
            QString("%1  [%2] %3  —  %4")
                .arg(s["enabled"].toBool(true) ? "● 已启用" : "○ 已停用",
                     s["transport"].toString("stdio").toUpper(),
                     s["name"].toString(),
                     endpoint),
            mcpList_);
        item->setData(Qt::UserRole, s["id"].toString());
    }
    if (mcpList_->count() > 0) mcpList_->setCurrentRow(0);
}

void TeamCenterDialog::addMcpServerDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle("接入原生 MCP 工具服务");
    dlg.setMinimumWidth(520);
    auto *lay = new QVBoxLayout(&dlg);
    auto *form = new QFormLayout;
    auto *idEdit = new QLineEdit(&dlg);
    idEdit->setPlaceholderText("例如：studio-fs-mcp 或 feishu-mcp");
    auto *nameEdit = new QLineEdit(&dlg);
    nameEdit->setPlaceholderText("服务显示名称");
    auto *transBox = new QComboBox(&dlg);
    transBox->addItems({"stdio", "http"});
    auto *cmdEdit = new QLineEdit(&dlg);
    cmdEdit->setPlaceholderText("stdio 命令（如 python / npx）或 HTTP 地址（如 http://127.0.0.1:9000/mcp）");
    auto *argsEdit = new QLineEdit(&dlg);
    argsEdit->setPlaceholderText("stdio 参数（空格分隔，例如 -u my_mcp_server.py）");
    form->addRow("服务 ID", idEdit);
    form->addRow("显示名称", nameEdit);
    form->addRow("传输协议", transBox);
    form->addRow("命令 / URL", cmdEdit);
    form->addRow("启动参数", argsEdit);
    lay->addLayout(form);
    auto *btns = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dlg);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(btns);
    if (dlg.exec() != QDialog::Accepted) return;
    try {
        Object srv{{"id", idEdit->text().trimmed()},
                   {"name", nameEdit->text().trimmed()},
                   {"transport", transBox->currentText()}};
        if (transBox->currentText() == "http") {
            srv["url"] = cmdEdit->text().trimmed();
        } else {
            srv["command"] = cmdEdit->text().trimmed();
            Array a;
            for (const auto &tok : argsEdit->text().split(' ', Qt::SkipEmptyParts)) a.append(tok);
            srv["args"] = a;
        }
        McpBridge::saveServer(store_, srv);
        reloadMcpServers();
        mcpStatus_->setText("已保存 MCP 工具服务：" + srv["id"].toString());
    } catch (const std::exception &e) {
        mcpStatus_->setText("保存失败：" + QString::fromUtf8(e.what()));
    }
}

void TeamCenterDialog::discoverSelectedMcp() {
    auto *item = mcpList_->currentItem();
    if (!item) return;
    const QString sid = item->data(Qt::UserRole).toString();
    try {
        const auto res = McpBridge::discoverTools(store_, sid);
        const auto tools = res["tools"].toArray();
        QStringList lines;
        for (const auto &tv : tools) {
            const auto t = tv.toObject();
            lines << QString("• %1 — %2").arg(t["name"].toString(), t["description"].toString());
        }
        mcpToolsView_->setText(lines.isEmpty() ? "握手成功，但该服务未暴露工具。" : lines.join('\n'));
        mcpStatus_->setText(QString("探测成功：共发现 %1 个工具。").arg(tools.size()));
    } catch (const std::exception &e) {
        mcpToolsView_->setText("探测失败：" + QString::fromUtf8(e.what()));
    }
}

void TeamCenterDialog::deleteSelectedMcp() {
    auto *item = mcpList_->currentItem();
    if (!item) return;
    McpBridge::removeServer(store_, item->data(Qt::UserRole).toString());
    reloadMcpServers();
}

void TeamCenterDialog::exportTeamBundle() {
    const QString path =
        QFileDialog::getSaveFileName(this, "导出脱敏团队配置包", "studio.fbwx-team.json", "JSON (*.json)");
    if (path.isEmpty()) return;
    try {
        const auto bundle = TeamBundle::exportBundle(store_, teamNameEdit_->text(), appRoot_);
        writeBytes(path, json(bundle, true));
        bundleStatus_->setText("🛡 已成功导出脱敏团队包：" + path + "（已通过零私钥安全校验）");
    } catch (const std::exception &e) {
        bundleStatus_->setText("导出失败：" + QString::fromUtf8(e.what()));
    }
}

void TeamCenterDialog::importTeamBundle() {
    const QString path = QFileDialog::getOpenFileName(this, "导入团队标准配置包", QString(), "JSON (*.json)");
    if (path.isEmpty()) return;
    try {
        const auto bundle = readJson(path);
        const auto res = TeamBundle::importBundle(store_, bundle, false);
        reloadPacks();
        refreshMetrics();
        bundleStatus_->setText(QString("导入成功（%1）：线路 +%2，行业 Pack +%3，工作流 +%4。")
                                   .arg(res["team_name"].toString())
                                   .arg(res["providers_imported"].toInt())
                                   .arg(res["packs_imported"].toInt())
                                   .arg(res["workflows_imported"].toInt()));
    } catch (const std::exception &e) {
        bundleStatus_->setText("导入失败：" + QString::fromUtf8(e.what()));
    }
}

void TeamCenterDialog::refreshMetrics() {
    const auto eff = TeamBundle::computeEfficiencyReport(store_, projectId_);
    const auto usage = UsageAnalytics::summarize(store_, projectId_);
    const auto sum = usage["summary"].toObject();
    const auto topo = usage["topology"].toObject();
    const int totalCalls = qMax(1, topo["online"].toInt() + topo["local"].toInt() + topo["remote_server"].toInt());
    const int freeCalls = topo["local"].toInt() + topo["remote_server"].toInt();

    kpiCacheVal_->setText(QString("%1%").arg(qRound(eff["cache_hit_rate"].toDouble() * 100.0)));
    kpiQcVal_->setText(QString("%1%").arg(qRound(sum["qc_first_pass_rate"].toDouble(1.0) * 100.0)));
    kpiLocalVal_->setText(QString("%1%").arg(qRound(100.0 * freeCalls / totalCalls)));
    kpiSavedVal_->setText(QString("¥%1").arg(sum["estimated_saved_cny"].toDouble(), 0, 'f', 2));

    metricsSummary_->setText(
        QString("工作流累计运行：%1 次  ·  节点总执行：%2 次  ·  缓存复用：%3 次\n"
                "三模算力分布：在线 API %4 次  ·  本机引擎 %5 次  ·  私有服务器 %6 次\n"
                "工作室风格 DNA 记忆库：%7 条高分配方  ·  已接入 MCP 服务：%8 个")
            .arg(eff["workflow_runs"].toInt())
            .arg(eff["total_nodes_executed"].toInt())
            .arg(eff["cache_hits"].toInt())
            .arg(topo["online"].toInt())
            .arg(topo["local"].toInt())
            .arg(topo["remote_server"].toInt())
            .arg(MemoryBank::list(store_).size())
            .arg(McpBridge::listServers(store_).size()));
}
