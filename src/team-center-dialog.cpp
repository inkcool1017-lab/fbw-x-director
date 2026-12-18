#include "team-center-dialog.h"

#include "pack-registry.h"
#include "team-bundle.h"
#include <QFileDialog>

TeamCenterDialog::TeamCenterDialog(Store &store, QString appRoot, QString projectId, QWidget *parent)
    : QDialog(parent), store_(store), appRoot_(std::move(appRoot)), projectId_(std::move(projectId)) {
    setWindowTitle("FBW-X OS · 行业 Pack 与工作室团队中心");
    setMinimumSize(860, 580);
    setStyleSheet(R"(
        QDialog { background:#12141A; color:#EAE8E3; }
        QLabel { color:#C5C2BA; font-size:12px; }
        QTabWidget::pane { border:1px solid #2A2E3B; border-radius:8px; background:#161922; }
        QTabBar::tab { background:#1D202B; color:#B7B4AC; padding:8px 16px; border-top-left-radius:6px; border-top-right-radius:6px; margin-right:4px; }
        QTabBar::tab:selected { background:#2D2554; color:#FFFFFF; font-weight:600; }
        QListWidget, QPlainTextEdit, QLineEdit { background:#1A1D26; color:#F2F0EB; border:1px solid #2E3342; border-radius:6px; padding:6px; }
        QListWidget::item { padding:8px; }
        QListWidget::item:selected { background:#2D2554; color:#FFFFFF; }
        QPushButton { background:#232734; color:#EDEAE4; border:1px solid #353B4B; border-radius:6px; padding:7px 13px; }
        QPushButton:hover { background:#2C3142; }
        QPushButton#primary { background:#7C5CFF; border-color:#7C5CFF; color:#FFFFFF; font-weight:600; }
    )");

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(10);

    auto *title = new QLabel("行业 Pack 插件生态 · 团队标准配置包 · 效能质量看板", this);
    title->setStyleSheet("font-size:18px;font-weight:700;color:#F6F4EF;");
    root->addWidget(title);

    auto *tabs = new QTabWidget(this);
    root->addWidget(tabs, 1);

    // ---- Tab 1: Industry Packs ----
    auto *packTab = new QWidget(tabs);
    auto *packLayout = new QVBoxLayout(packTab);
    packList_ = new QListWidget(packTab);
    packDetail_ = new QLabel(packTab);
    packDetail_->setWordWrap(true);
    packDetail_->setStyleSheet("background:#1B1F2A;padding:10px;border-radius:6px;color:#DCD8FF;");
    auto *packBtns = new QHBoxLayout;
    auto *toggleBtn = new QPushButton("启用 / 停用选中 Pack", packTab);
    auto *installBtn = new QPushButton("从目录安装行业 Pack", packTab);
    installBtn->setObjectName("primary");
    auto *exportPackBtn = new QPushButton("导出 Pack 清单", packTab);
    packBtns->addWidget(toggleBtn);
    packBtns->addWidget(installBtn);
    packBtns->addWidget(exportPackBtn);
    packBtns->addStretch();
    packLayout->addWidget(packList_, 1);
    packLayout->addWidget(packDetail_);
    packLayout->addLayout(packBtns);
    tabs->addTab(packTab, "行业 Pack 与技能");

    // ---- Tab 2: Team Bundle (.fbwx-team.json) ----
    auto *teamTab = new QWidget(tabs);
    auto *teamLayout = new QVBoxLayout(teamTab);
    auto *teamHint = new QLabel(
        "一键打包工作室/公司的公共模型线路（强制零私钥脱敏）、私有算力服务器清单、自定义行业 Pack 与 SOP 工作流。\n"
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
    exportTeamBtn->setObjectName("primary");
    auto *importTeamBtn = new QPushButton("导入团队标准包", teamTab);
    teamBtns->addWidget(exportTeamBtn);
    teamBtns->addWidget(importTeamBtn);
    teamBtns->addStretch();
    teamLayout->addLayout(teamBtns);
    bundleStatus_ = new QLabel("安全保障：导出过程强制执行递归敏感键脱敏，绝不包含任何 API Key、Cookie 或 DPAPI 密文。", teamTab);
    bundleStatus_->setWordWrap(true);
    bundleStatus_->setStyleSheet("color:#8CE3AA;");
    teamLayout->addWidget(bundleStatus_);
    teamLayout->addStretch();
    tabs->addTab(teamTab, "工作室团队配置同步");

    // ---- Tab 3: Efficiency & Quality Dashboard ----
    auto *dashTab = new QWidget(tabs);
    auto *dashLayout = new QVBoxLayout(dashTab);
    auto *dashBar = new QHBoxLayout;
    dashBar->addWidget(new QLabel("实时汇总工作流增量缓存命中率、质检一次通过率、在线/本地/服务器算力分布与审片进度：", dashTab));
    dashBar->addStretch();
    auto *refreshBtn = new QPushButton("刷新看板", dashTab);
    dashBar->addWidget(refreshBtn);
    dashLayout->addLayout(dashBar);
    metricsView_ = new QPlainTextEdit(dashTab);
    metricsView_->setReadOnly(true);
    dashLayout->addWidget(metricsView_, 1);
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
    connect(exportTeamBtn, &QPushButton::clicked, this, &TeamCenterDialog::exportTeamBundle);
    connect(importTeamBtn, &QPushButton::clicked, this, &TeamCenterDialog::importTeamBundle);
    connect(refreshBtn, &QPushButton::clicked, this, &TeamCenterDialog::refreshMetrics);
    connect(packList_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || row >= packList_->count()) return;
        packDetail_->setText(packList_->item(row)->data(Qt::UserRole + 1).toString());
    });

    reloadPacks();
    refreshMetrics();
}

void TeamCenterDialog::reloadPacks() {
    packList_->clear();
    const auto packs = PackRegistry::listPacks(store_, appRoot_);
    for (const auto &entry : packs) {
        const auto p = entry.toObject();
        const bool enabled = p["enabled"].toBool(true);
        auto *item = new QListWidgetItem(
            QString("%1  [%2] %3 (v%4) · 技能 %5 个 · 工作流 %6 个")
                .arg(enabled ? "● 已启用" : "○ 已停用", p["id"].toString(), p["name"].toString(),
                     p["version"].toString())
                .arg(p["skills"].toArray().size())
                .arg(p["workflows"].toArray().size()),
            packList_);
        item->setData(Qt::UserRole, p["id"].toString());
        item->setData(Qt::UserRole + 1, p["description"].toString());
        item->setData(Qt::UserRole + 2, enabled);
    }
    if (packList_->count() > 0) packList_->setCurrentRow(0);
}

void TeamCenterDialog::toggleSelectedPack() {
    auto *item = packList_->currentItem();
    if (!item) return;
    const QString id = item->data(Qt::UserRole).toString();
    const bool enabled = item->data(Qt::UserRole + 2).toBool();
    PackRegistry::setEnabled(store_, id, !enabled);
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
        const auto pack = PackRegistry::exportPack(store_, id, appRoot_);
        writeBytes(path, json(pack, true));
        packDetail_->setText("已导出 Pack 清单：" + path);
    } catch (const std::exception &e) {
        packDetail_->setText("导出失败：" + QString::fromUtf8(e.what()));
    }
}

void TeamCenterDialog::exportTeamBundle() {
    const QString path =
        QFileDialog::getSaveFileName(this, "导出脱敏团队配置包", "studio.fbwx-team.json", "JSON (*.json)");
    if (path.isEmpty()) return;
    try {
        const auto bundle = TeamBundle::exportBundle(store_, teamNameEdit_->text(), appRoot_);
        writeBytes(path, json(bundle, true));
        bundleStatus_->setText("已成功导出脱敏团队包：" + path + "（已通过零私钥安全校验）");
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
    const auto report = TeamBundle::computeEfficiencyReport(store_, projectId_);
    metricsView_->setPlainText(QString::fromUtf8(json(report, true)));
}
