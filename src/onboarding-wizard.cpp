#include "onboarding-wizard.h"
#include "model-selection.h"

#include <QTemporaryDir>
#include <QUuid>

namespace {
QString deploymentLabel(const QString &dep) {
    if (dep == "local") return QStringLiteral("本机引擎");
    if (dep == "remote_server") return QStringLiteral("云端/私有服务器");
    return QStringLiteral("在线 API");
}
} // namespace

Array OnboardingWizard::starterTemplates() {
    return {
        Object{{"id", "film-trailer-15s"},
               {"category", "影视导演 · Director"},
               {"title", "15 秒赛博霓虹预告片（示例工程）"},
               {"summary", "预置 1 名主角资产、1 个核心场景与 3 镜电影级分镜，直接体验生图→质检→视频→合成全链路。"},
               {"badge", "推荐 · 60秒出片"}},
        Object{{"id", "design-product-batch"},
               {"category", "视觉设计 · Design"},
               {"title", "极简旗舰硬件主图批量工厂（示例工程）"},
               {"summary", "预置品牌视觉规范与多比例套图清单，适合电商主图、工业渲染与海报批量出图。"},
               {"badge", "批量提效"}},
        Object{{"id", "team-research-brief"},
               {"category", "通用办公/研究 · Agent OS"},
               {"title", "多模态行业趋势与产品策划简报（示例工程）"},
               {"summary", "演示用 FBW-X OS 底座进行非影视类项目拆解、配图生成与标准化交付。"},
               {"badge", "通用 OS"}},
    };
}

Object OnboardingWizard::createStarterProject(Store &store, const QString &templateId) {
    auto initProject = [&](const QString &title, const QString &source) {
        auto created = store.create(title, source);
        return ModelSelection::choose(store, created["id"].toString(), created["revision"].toInt(), "wan3", {},
                                      Object{{"actor", "user_interface"}});
    };
    if (templateId == "design-product-batch") {
        auto project = initProject("旗舰耳机 · 主图批量出图工厂", "极简工业风耳机商业视觉批量生成示例");
        auto bible = project["bible"].toObject();
        bible["logline"] = "为旗舰降噪耳机生成 3 组不同场景与画幅的商业级主图与海报。";
        bible["style_notes"] = "极简影棚布光，拉丝钛金属与哑光磨砂质感，柔和轮廓光，8K 商业摄影质感。";
        Object patch{
            {"bible", bible},
            {"assets", Array{
                Object{{"id", "asset_hero_product"},
                       {"kind", "prop"},
                       {"title", "钛灰头戴旗舰耳机"},
                       {"name", "钛灰头戴旗舰耳机"},
                       {"versions", Array{}},
                       {"description", "拉丝钛金属头梁、声学织物耳罩、极简无 Logo 线条，悬浮微距摄影。"}}}},
            {"shots", Array{
                Object{{"id", "shot_01"}, {"number", 1}, {"duration", 4.0},
                       {"title", "影棚暗调主视觉"},
                       {"visual", "钛灰旗舰耳机悬浮于深空灰渐变背景中央，45度侧逆光勾勒金属边缘，柔和地面倒影。"}},
                Object{{"id", "shot_02"}, {"number", 2}, {"duration", 4.0},
                       {"title", "温润桌面生活方式"},
                       {"visual", "耳机置于胡桃木桌面与亚麻笔记本旁，清晨斜射自然窗光，奶油焦外虚化。"}},
                Object{{"id", "shot_03"}, {"number", 3}, {"duration", 4.0},
                       {"title", "微距材质细节特写"},
                       {"visual", "超微距镜头聚焦金属转轴与细腻编织纹理，高级工业设计目录质感。"}}}}};
        return store.save(project["id"].toString(), project["revision"].toInt(), patch, "初始化设计批量模板");
    }
    if (templateId == "team-research-brief") {
        auto project = initProject("AI 视觉工作流趋势 · 多模态简报", "团队调研与方案汇报示例");
        auto bible = project["bible"].toObject();
        bible["logline"] = "整理本地算力 + 在线模型混合工作流对工作室效率的提升路径，并生成配套配图与汇报结构。";
        bible["style_notes"] = "清晰结构化、数据驱动、现代科技信息图美学。";
        Object patch{
            {"bible", bible},
            {"shots", Array{
                Object{{"id", "shot_01"}, {"number", 1}, {"duration", 5.0},
                       {"title", "封面：三模算力架构图景"},
                       {"visual", "现代极简科技风信息图封面，深蓝与紫光玻璃态卡片展示在线、本地与私有云协同。"}},
                Object{{"id", "shot_02"}, {"number", 2}, {"duration", 5.0},
                       {"title", "效率对比：传统串行 vs 工作流批产"},
                       {"visual", "干净双栏信息视觉，对比手动抽卡与自动质检流水线的交付节奏。"}}}}};
        return store.save(project["id"].toString(), project["revision"].toInt(), patch, "初始化通用研究简报模板");
    }

    // Default: film-trailer-15s
    auto project = initProject("雨夜信号 · 15秒预告片", "近未来雨夜都市科幻短片开箱示例");
    auto bible = project["bible"].toObject();
    bible["logline"] = "暴雨夜的霓虹天台，女情报员截获最后一段离线信号，在追兵抵达前跃入都市光海。";
    bible["style_notes"] = "电影宽银幕 2.39:1 质感，变形镜头冷青与琥珀霓虹对比，自然胶片颗粒，克制写实演技。";
    Object patch{
        {"bible", bible},
        {"assets", Array{
            Object{{"id", "asset_lead"},
                   {"kind", "character"},
                   {"title", "林岚（情报员）"},
                   {"name", "林岚（情报员）"},
                   {"versions", Array{}},
                   {"description", "28岁东亚女性，湿润黑短发，深炭色机能防水风衣，眼神冷静警觉，自然写实皮肤质感。"}},
            Object{{"id", "asset_rooftop"},
                   {"kind", "location"},
                   {"title", "雨夜高楼天台"},
                   {"name", "雨夜高楼天台"},
                   {"versions", Array{}},
                   {"description", "湿漉漉的混凝土天台，远处错落全息霓虹塔楼，雨滴在积水中溅起细密涟漪。"}}}},
        {"shots", Array{
            Object{{"id", "shot_01"}, {"number", 1}, {"duration", 5.0},
                   {"title", "镜1 · 霓虹雨夜大远景建立"},
                   {"visual", "无人机缓慢推近暴雨中的摩天楼天台，林岚立于边缘，远处青橙霓虹穿透雨雾。"}},
            Object{{"id", "shot_02"}, {"number", 2}, {"duration", 5.0},
                   {"title", "镜2 · 终端解码特写与微表情"},
                   {"visual", "手持中近景，林岚低头凝视腕部微光终端，雨珠滑落风衣领口，进度条跳至100%瞬间抬眸。"}},
            Object{{"id", "shot_03"}, {"number", 3}, {"duration", 5.0},
                   {"title", "镜3 · 探照灯扫过与纵身一跃"},
                   {"visual", "低机位跟拍，直升机强光束切开雨幕，林岚转身冲刺跃向对面霓虹天桥，雨幕慢动作飞溅。"}}}}};
    return store.save(project["id"].toString(), project["revision"].toInt(), patch, "初始化 15 秒电影预告片模板");
}

bool OnboardingWizard::shouldAutoShow(const Store &store) {
    return !store.setting("onboarding-state")["completed"].toBool(false);
}

void OnboardingWizard::markCompleted(Store &store) {
    store.setSetting("onboarding-state", Object{{"completed", true}, {"completed_at", nowSeconds()}});
}

OnboardingWizard::OnboardingWizard(Store &store, QWidget *parent)
    : QDialog(parent), store_(store), presets_(LocalProviders::presets()) {
    setWindowTitle("FBW-X OS · 60 秒快速上手向导");
    setMinimumSize(860, 600);
    setStyleSheet(R"(
        QDialog { background:#12141A; color:#EAE8E3; }
        QLabel { color:#C5C2BA; font-size:12px; }
        QLabel#title { color:#F7F5F0; font-size:20px; font-weight:700; }
        QLabel#banner { background:#1E2230; color:#DCD7FF; border:1px solid #3B3466; border-radius:8px; padding:10px 12px; }
        QLineEdit, QComboBox, QListWidget { background:#1A1D25; color:#F2F0EB; border:1px solid #2E3340; border-radius:7px; padding:6px 8px; }
        QListWidget::item { padding:8px; border-radius:5px; }
        QListWidget::item:selected { background:#2D2554; color:#FFFFFF; }
        QPushButton { background:#232734; color:#EDEAE4; border:1px solid #353B4B; border-radius:7px; padding:7px 14px; }
        QPushButton:hover { background:#2C3142; }
        QPushButton#primary { background:#7C5CFF; border-color:#7C5CFF; color:#FFFFFF; font-weight:600; }
        QPushButton#primary:hover { background:#8C6FFF; }
        QCheckBox { color:#D9D6CE; }
    )");

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(20, 18, 20, 18);
    root->setSpacing(12);

    auto *title = new QLabel("欢迎来到 FBW-X OS · 混合算力工作台", this);
    title->setObjectName("title");
    root->addWidget(title);

    stepHeader_ = new QLabel(this);
    stepHeader_->setStyleSheet("color:#9B96F0;font-size:13px;font-weight:600;");
    root->addWidget(stepHeader_);

    pages_ = new QStackedWidget(this);
    root->addWidget(pages_, 1);

    // ---- Page 1: Hardware & Hybrid Engine Auto-Discovery ----
    auto *p1 = new QWidget(this);
    auto *p1Layout = new QVBoxLayout(p1);
    p1Layout->setContentsMargins(0, 4, 0, 4);
    p1Layout->setSpacing(10);

    hwSummary_ = new QLabel("正在检测本机 GPU / FFmpeg / 本地引擎...", p1);
    hwSummary_->setWordWrap(true);
    p1Layout->addWidget(hwSummary_);

    recBanner_ = new QLabel("FBW-X 同时支持在线模型 API、本机免费引擎，以及团队/云端私有服务器协同工作。", p1);
    recBanner_->setObjectName("banner");
    recBanner_->setWordWrap(true);
    p1Layout->addWidget(recBanner_);

    auto *remoteRow = new QHBoxLayout;
    remoteUrlInput_ = new QLineEdit(p1);
    remoteUrlInput_->setPlaceholderText("可选：输入团队/云端服务器地址（逗号分隔），例如 http://192.168.1.100:8188, http://192.168.1.100:17860");
    auto *scanBtn = new QPushButton("一键扫描本机 & 服务器", p1);
    scanBtn->setObjectName("primary");
    remoteRow->addWidget(remoteUrlInput_, 1);
    remoteRow->addWidget(scanBtn);
    p1Layout->addLayout(remoteRow);

    discoveredList_ = new QListWidget(p1);
    p1Layout->addWidget(discoveredList_, 1);

    auto *adoptRow = new QHBoxLayout;
    discoverStatus_ = new QLabel("点击扫描即可自动发现 Ollama / LM Studio / Strata / ComfyUI / Tela H3 与远程算力节点。", p1);
    discoverStatus_->setWordWrap(true);
    auto *adoptBtn = new QPushButton("一键纳管全部绿灯引擎", p1);
    adoptRow->addWidget(discoverStatus_, 1);
    adoptRow->addWidget(adoptBtn);
    p1Layout->addLayout(adoptRow);
    pages_->addWidget(p1);

    // ---- Page 2: Quick Preset Connection (Online / Local / Remote Server) ----
    auto *p2 = new QWidget(this);
    auto *p2Layout = new QVBoxLayout(p2);
    p2Layout->setContentsMargins(0, 4, 0, 4);
    p2Layout->setSpacing(10);

    auto *p2Hint = new QLabel("从预设一键接入常用在线 API、本机引擎或私有服务器；密钥仅用 Windows DPAPI 加密存本机。", p2);
    p2Hint->setWordWrap(true);
    p2Layout->addWidget(p2Hint);

    auto *form = new QFormLayout;
    topologyFilter_ = new QComboBox(p2);
    topologyFilter_->addItem("全部拓扑（在线 + 本机 + 服务器）", "");
    topologyFilter_->addItem("在线模型 API（最快上手）", "online");
    topologyFilter_->addItem("本机模型与引擎（零 API 费）", "local");
    topologyFilter_->addItem("云端 / 团队私有服务器", "remote_server");
    presetCombo_ = new QComboBox(p2);
    quickUrl_ = new QLineEdit(p2);
    quickModel_ = new QLineEdit(p2);
    quickKey_ = new QLineEdit(p2);
    quickKey_->setEchoMode(QLineEdit::Password);
    quickKey_->setPlaceholderText("在线模型粘贴 API Key；本机免密引擎可留空");
    quickDefaultLlm_ = new QCheckBox("如果是对话/导演模型，设为默认导演主脑", p2);
    quickDefaultLlm_->setChecked(true);

    form->addRow("部署拓扑", topologyFilter_);
    form->addRow("开箱预设", presetCombo_);
    form->addRow("接口地址", quickUrl_);
    form->addRow("模型标识", quickModel_);
    form->addRow("API Key / Token", quickKey_);
    form->addRow("", quickDefaultLlm_);
    p2Layout->addLayout(form);

    auto *quickBtnRow = new QHBoxLayout;
    quickStatus_ = new QLabel("你也可以直接跳过此步，随时在顶栏「模型线路」中增改。", p2);
    quickStatus_->setWordWrap(true);
    auto *savePresetBtn = new QPushButton("保存并测通此线路", p2);
    savePresetBtn->setObjectName("primary");
    quickBtnRow->addWidget(quickStatus_, 1);
    quickBtnRow->addWidget(savePresetBtn);
    p2Layout->addLayout(quickBtnRow);
    p2Layout->addStretch();
    pages_->addWidget(p2);

    // ---- Page 3: Starter Industry Project Templates ----
    auto *p3 = new QWidget(this);
    auto *p3Layout = new QVBoxLayout(p3);
    p3Layout->setContentsMargins(0, 4, 0, 4);
    p3Layout->setSpacing(10);

    auto *p3Hint = new QLabel("选择一个开箱行业模板，立刻创建完整示例工程进入工作台（或选择不创建，直接进入空白档案页）：", p3);
    p3Hint->setWordWrap(true);
    p3Layout->addWidget(p3Hint);

    templateList_ = new QListWidget(p3);
    for (const auto &entry : starterTemplates()) {
        const auto tpl = entry.toObject();
        auto *item = new QListWidgetItem(
            QString("[%1] %2  ·  %3").arg(tpl["category"].toString(), tpl["title"].toString(), tpl["badge"].toString()),
            templateList_);
        item->setData(Qt::UserRole, tpl["id"].toString());
        item->setData(Qt::UserRole + 1, tpl["summary"].toString());
    }
    auto *skipItem = new QListWidgetItem("暂不创建示例工程，直接进入 FBW-X 主工作台", templateList_);
    skipItem->setData(Qt::UserRole, QString());
    skipItem->setData(Qt::UserRole + 1, "保留当前已有项目，直接开始工作。");
    templateList_->setCurrentRow(0);
    p3Layout->addWidget(templateList_, 1);

    templatePreview_ = new QLabel(p3);
    templatePreview_->setObjectName("banner");
    templatePreview_->setWordWrap(true);
    p3Layout->addWidget(templatePreview_);
    pages_->addWidget(p3);

    // ---- Bottom navigation ----
    auto *nav = new QHBoxLayout;
    auto *skipBtn = new QPushButton("稍后再配", this);
    backBtn_ = new QPushButton("上一步", this);
    nextBtn_ = new QPushButton("下一步", this);
    nextBtn_->setObjectName("primary");
    nav->addWidget(skipBtn);
    nav->addStretch();
    nav->addWidget(backBtn_);
    nav->addWidget(nextBtn_);
    root->addLayout(nav);

    connect(scanBtn, &QPushButton::clicked, this, &OnboardingWizard::runDiscovery);
    connect(adoptBtn, &QPushButton::clicked, this, &OnboardingWizard::adoptAllDiscovered);
    connect(topologyFilter_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &OnboardingWizard::refreshPresetCombo);
    connect(presetCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &OnboardingWizard::loadSelectedPreset);
    connect(savePresetBtn, &QPushButton::clicked, this, &OnboardingWizard::testAndSavePreset);
    connect(templateList_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < templateList_->count()) {
            templatePreview_->setText(templateList_->item(row)->data(Qt::UserRole + 1).toString());
        }
    });
    connect(skipBtn, &QPushButton::clicked, this, [this] {
        markCompleted(store_);
        reject();
    });
    connect(backBtn_, &QPushButton::clicked, this, [this] {
        if (pages_->currentIndex() > 0) pages_->setCurrentIndex(pages_->currentIndex() - 1);
        updateNavigation();
    });
    connect(nextBtn_, &QPushButton::clicked, this, [this] {
        if (pages_->currentIndex() < pages_->count() - 1) {
            pages_->setCurrentIndex(pages_->currentIndex() + 1);
            updateNavigation();
        } else {
            finishWizard();
        }
    });

    refreshPresetCombo();
    templatePreview_->setText(templateList_->item(0)->data(Qt::UserRole + 1).toString());
    updateNavigation();
    QTimer::singleShot(150, this, &OnboardingWizard::runDiscovery);
}

void OnboardingWizard::runDiscovery() {
    discoverStatus_->setText("正在扫描本机硬件与引擎端口...");
    QCoreApplication::processEvents();
    QStringList remotes;
    for (const auto &part : remoteUrlInput_->text().split(QRegularExpression("[,，\\s]+"), Qt::SkipEmptyParts)) {
        remotes.append(part.trimmed());
    }
    lastReport_ = EngineDiscovery::scan(remotes, {}, {}, 900);
    const auto hw = lastReport_["hardware"].toObject();
    QString gpuText = "未检测到独立 NVIDIA GPU（适合在线 BYOK 或连接团队 GPU 服务器）";
    const auto gpus = hw["gpus"].toArray();
    if (!gpus.isEmpty()) {
        const auto g = gpus.first().toObject();
        gpuText = QString("%1（总显存 %2 MB · 空闲 %3 MB）")
                      .arg(g["name"].toString())
                      .arg(g["vram_total_mb"].toInt())
                      .arg(g["vram_free_mb"].toInt());
    }
    hwSummary_->setText(QString("硬件体检 · GPU：%1  |  FFmpeg：%2  |  Tela CLI：%3")
                            .arg(gpuText, hw["ffmpeg_ready"].toBool() ? "已就绪" : "未找到",
                                 hw["tela_cli_ready"].toBool() ? "已就绪" : "未安装"));
    recBanner_->setText("智能拓扑建议：" + lastReport_["recommendation"].toObject()["headline"].toString());

    discoveredList_->clear();
    int reachableCount = 0;
    for (const auto &entry : lastReport_["services"].toArray()) {
        const auto svc = entry.toObject();
        const bool ok = svc["reachable"].toBool();
        if (ok) ++reachableCount;
        const QString badge = ok ? "● 在线" : "○ 未启动";
        const QString extra = ok ? QString("%1 ms · 模型 %2 个")
                                       .arg(int(svc["latency_ms"].toDouble()))
                                       .arg(svc["models"].toArray().size())
                                 : svc["error"].toString();
        auto *item = new QListWidgetItem(
            QString("%1  [%2] %3  (%4) — %5")
                .arg(badge, deploymentLabel(svc["deployment"].toString()), svc["name"].toString(),
                     svc["base_url"].toString(), extra),
            discoveredList_);
        item->setForeground(ok ? QColor("#7CE8A4") : QColor("#8D919F"));
    }
    discoverStatus_->setText(reachableCount > 0
                                 ? QString("发现 %1 个可用引擎！点击右侧「一键纳管」即可全部自动配置。").arg(reachableCount)
                                 : "暂未发现运行中的本机/远程引擎，可在下一步直接接入在线模型 API。");
}

void OnboardingWizard::adoptAllDiscovered() {
    if (lastReport_.isEmpty()) runDiscovery();
    try {
        const auto res = EngineDiscovery::adoptDiscovered(store_, lastReport_, true);
        discoverStatus_->setText(QString("已自动纳管：新增 %1 条、更新 %2 条线路（默认导演：%3）。")
                                     .arg(res["added"].toInt())
                                     .arg(res["updated"].toInt())
                                     .arg(res["default_director"].toString("保持原设置")));
    } catch (const std::exception &e) {
        discoverStatus_->setText(QString::fromUtf8(e.what()));
    }
}

void OnboardingWizard::refreshPresetCombo() {
    const QString filter = topologyFilter_->currentData().toString();
    presetCombo_->clear();
    for (int i = 0; i < presets_.size(); ++i) {
        const auto item = presets_[i].toObject();
        if (!filter.isEmpty() && item["deployment"].toString() != filter) continue;
        presetCombo_->addItem(
            QString("[%1] %2").arg(deploymentLabel(item["deployment"].toString()), item["name"].toString()), i);
    }
    loadSelectedPreset();
}

void OnboardingWizard::loadSelectedPreset() {
    if (presetCombo_->currentIndex() < 0) return;
    const int idx = presetCombo_->currentData().toInt();
    if (idx < 0 || idx >= presets_.size()) return;
    const auto item = presets_[idx].toObject();
    quickUrl_->setText(item["base_url"].toString());
    quickModel_->setText(item["model"].toString());
    quickKey_->clear();
    const auto p = LocalProviders::Provider::fromJson(item);
    quickKey_->setPlaceholderText(LocalProviders::requiresKey(p) ? "粘贴 API Key（DPAPI 加密存本机）"
                                                                 : "免密本机引擎可留空；远程带鉴权可填 Token");
    quickDefaultLlm_->setVisible(p.output == "chat");
}

void OnboardingWizard::testAndSavePreset() {
    if (presetCombo_->currentIndex() < 0) return;
    const int idx = presetCombo_->currentData().toInt();
    if (idx < 0 || idx >= presets_.size()) return;
    auto item = presets_[idx].toObject();
    item["base_url"] = quickUrl_->text().trimmed();
    item["model"] = quickModel_->text().trimmed();
    item["deployment"] = LocalProviders::inferDeployment(item["protocol"].toString(), item["base_url"].toString());
    bool ok = false;
    const auto provider = LocalProviders::Provider::fromJson(item, &ok);
    if (!ok) {
        quickStatus_->setText("地址或模型标识无效，请检查后重试。");
        return;
    }

    auto current = LocalProviders::load(store_);
    bool replaced = false;
    for (int i = 0; i < current.size(); ++i) {
        if (current[i].toObject()["id"].toString() == provider.id) {
            current[i] = provider.toJson();
            replaced = true;
            break;
        }
    }
    if (!replaced) current.append(provider.toJson());
    QString err;
    if (!LocalProviders::save(store_, current, &err)) {
        quickStatus_->setText(err);
        return;
    }
    if (!quickKey_->text().trimmed().isEmpty()) {
        if (!LocalProviders::setKey(store_, provider.id, quickKey_->text(), &err)) {
            quickStatus_->setText(err);
            return;
        }
    }
    if (provider.output == "chat" && quickDefaultLlm_->isChecked()) {
        store_.setSetting("director-default-provider", Object{{"id", provider.id}});
    }
    const auto probe = EngineDiscovery::probeProvider(store_, provider, {}, 2500);
    if (probe["reachable"].toBool()) {
        quickStatus_->setText(QString("已保存并测通 %1（%2 ms，发现 %3 个模型）。")
                                  .arg(provider.name)
                                  .arg(int(probe["latency_ms"].toDouble()))
                                  .arg(probe["models"].toArray().size()));
    } else {
        quickStatus_->setText(QString("线路已保存，连通性提示：%1（可稍后在模型线路中复测）。")
                                  .arg(probe["error"].toString("未响应")));
    }
}

void OnboardingWizard::updateNavigation() {
    const int idx = pages_->currentIndex();
    static const QStringList headers{
        "第 1 / 3 步 · 硬件体检与本机/服务器自动发现",
        "第 2 / 3 步 · 快速接入在线 / 本机 / 私有服务器模型",
        "第 3 / 3 步 · 选择行业开箱模板，立刻开始创作",
    };
    stepHeader_->setText(headers.value(idx));
    backBtn_->setEnabled(idx > 0);
    nextBtn_->setText(idx == pages_->count() - 1 ? "完成并进入工作台" : "下一步");
}

void OnboardingWizard::finishWizard() {
    const auto *item = templateList_->currentItem();
    const QString tplId = item ? item->data(Qt::UserRole).toString() : QString();
    if (!tplId.isEmpty()) {
        try {
            const auto project = createStarterProject(store_, tplId);
            createdProjectId_ = project["id"].toString();
        } catch (...) {
        }
    }
    markCompleted(store_);
    accept();
}

Array OnboardingWizard::runTests() {
    Array checks;
    auto test = [&](const QString &name, const std::function<void()> &run) {
        try {
            run();
            checks.append(Object{{"name", name}, {"passed", true}});
        } catch (const std::exception &failure) {
            checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(failure.what())}});
        }
    };
    auto need = [](bool condition, const QString &message) {
        if (!condition) throw Failure(message);
    };

    test("60秒上手向导提供三类行业开箱模板并可生成合法工程", [&] {
        QTemporaryDir dir;
        Store store(dir.path());
        need(shouldAutoShow(store), "首次启动未处于待引导状态");
        const auto templates = starterTemplates();
        need(templates.size() == 3, "开箱行业模板数量错误");
        for (const auto &entry : templates) {
            const QString id = entry.toObject()["id"].toString();
            const auto project = createStarterProject(store, id);
            need(!project["id"].toString().isEmpty(), "创建示例工程失败：" + id);
            need(!project["shots"].toArray().isEmpty(), "示例工程缺少预设镜头：" + id);
        }
        markCompleted(store);
        need(!shouldAutoShow(store), "完成向导后仍重复触发自动弹出");
    });

    return checks;
}
