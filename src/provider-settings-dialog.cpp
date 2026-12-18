#include "provider-settings-dialog.h"
#include "engine-discovery.h"
#include "local-media-adapter.h"

#include <QFileDialog>
#include <QRegularExpression>
#include <QUuid>

namespace {
QStringList splitList(const QString &value) {
    QStringList result;
    for (const auto &entry : value.split(QRegularExpression("[,，\\s]+"), Qt::SkipEmptyParts))
        if (!result.contains(entry)) result.append(entry);
    return result;
}

QString deploymentBadge(const QString &deployment) {
    if (deployment == "local") return QStringLiteral("[本机]");
    if (deployment == "remote_server") return QStringLiteral("[服务器]");
    return QStringLiteral("[在线]");
}

QString healthBadge(const Object &stats) {
    const QString state = stats["state"].toString("unknown");
    const int latency = int(stats["ewma_latency_ms"].toDouble(0.0));
    if (state == "healthy") return latency > 0 ? QString("● 健康 · %1 ms").arg(latency) : QStringLiteral("● 健康");
    if (state == "degraded") return QStringLiteral("◐ 降级");
    if (state == "open") return QStringLiteral("✕ 熔断（自动切换备用）");
    return QStringLiteral("○ 未探测");
}
} // namespace

ProviderSettingsDialog::ProviderSettingsDialog(Store &store, QWidget *parent)
    : QDialog(parent), store_(store), presets_(LocalProviders::presets()) {
    setWindowTitle("混合算力与模型线路 · 在线 / 本机 / 私有服务器");
    setMinimumSize(1020, 660);
    setStyleSheet(R"(
        QDialog { background:#0E1016; color:#F2F1EC; }
        QLabel#status { color:#B9A6FF; font-weight:500; }
    )");

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(10);

    auto *topRow = new QHBoxLayout;
    auto *title = new QLabel("混合算力与模型线路", this);
    title->setStyleSheet("font-size:20px;font-weight:700;color:#F5F2EC;");
    auto *discoverBtn = new QPushButton("一键探测本机引擎", this);
    auto *exportBtn = new QPushButton("导出脱敏模板", this);
    auto *importBtn = new QPushButton("导入团队模板", this);
    topRow->addWidget(title);
    topRow->addStretch();
    topRow->addWidget(discoverBtn);
    topRow->addWidget(exportBtn);
    topRow->addWidget(importBtn);
    layout->addLayout(topRow);

    auto *hint = new QLabel(
        "统一管理在线 API、本机免费引擎与云端/局域网私有服务器。支持主备自动回退与熔断降级；私钥仅用 Windows DPAPI 加密存本机。",
        this);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    // One-click quick-add bar for the most common Online / Local / Remote Server engines
    auto *quickRow = new QHBoxLayout;
    quickRow->setSpacing(6);
    auto *quickCap = new QLabel("一键接入常用算力：", this);
    quickCap->setObjectName("fieldLabel");
    quickRow->addWidget(quickCap);
    for (const auto &pair : QList<QPair<QString, QString>>{
             {"+ DeepSeek", "deepseek"},
             {"+ 本机 Ollama", "ollama"},
             {"+ 本机 ComfyUI", "comfyui"},
             {"+ 本机 Tela H3", "tela"},
             {"+ 私有 GPU 服务器", "remote"}}) {
        auto *qbtn = new QPushButton(pair.first, this);
        qbtn->setProperty("chip", true);
        qbtn->setFixedHeight(28);
        connect(qbtn, &QPushButton::clicked, this, [this, keyword = pair.second] {
            for (int i = 0; i < presets_.size(); ++i) {
                const auto item = presets_[i].toObject();
                const QString hay = (item["id"].toString() + " " + item["name"].toString() + " " +
                                     item["protocol"].toString() + " " + item["deployment"].toString())
                                        .toLower();
                if (hay.contains(keyword)) {
                    presetPicker_->setCurrentIndex(i);
                    addFromPreset();
                    return;
                }
            }
            addFromPreset();
        });
        quickRow->addWidget(qbtn);
    }
    quickRow->addStretch();
    layout->addLayout(quickRow);

    auto *body = new QHBoxLayout;
    auto *left = new QVBoxLayout;
    left->setSpacing(8);

    auto *presetRow = new QHBoxLayout;
    presetPicker_ = new QComboBox(this);
    for (int i = 0; i < presets_.size(); ++i) {
        const auto item = presets_[i].toObject();
        presetPicker_->addItem(
            QString("%1 %2").arg(deploymentBadge(item["deployment"].toString()), item["name"].toString()), i);
    }
    auto *addPreset = new QPushButton("套用预设", this);
    presetRow->addWidget(presetPicker_, 1);
    presetRow->addWidget(addPreset);
    left->addLayout(presetRow);

    list_ = new QListWidget(this);
    list_->setMinimumWidth(290);
    left->addWidget(list_, 1);

    auto *buttons = new QHBoxLayout;
    auto *add = new QPushButton("空白新增", this);
    auto *remove = new QPushButton("删除线路", this);
    buttons->addWidget(add);
    buttons->addWidget(remove);
    left->addLayout(buttons);
    body->addLayout(left, 0);

    auto *rightScroll = new QScrollArea(this);
    rightScroll->setWidgetResizable(true);
    rightScroll->setFrameShape(QFrame::NoFrame);
    auto *rightWrap = new QWidget(rightScroll);
    auto *rightLayout = new QVBoxLayout(rightWrap);
    rightLayout->setContentsMargins(8, 0, 4, 0);
    rightLayout->setSpacing(8);

    auto *basicForm = new QFormLayout;
    name_ = new QLineEdit(rightWrap);
    deployment_ = new QComboBox(rightWrap);
    deployment_->addItem("在线 API (online)", "online");
    deployment_->addItem("本机引擎 (local)", "local");
    deployment_->addItem("云端/私有服务器 (remote_server)", "remote_server");
    protocol_ = new QComboBox(rightWrap);
    protocol_->addItems({"openai-chat", "anthropic-messages", "json-media", "openai-images", "kie-images", "wan3",
                         "seedance", "tela", "comfyui", "ollama", "lmstudio", "openai-tts", "json-audio", "ace-music",
                         "local-http"});
    output_ = new QComboBox(rightWrap);
    output_->addItems({"chat", "image", "video", "audio"});
    baseUrl_ = new QLineEdit(rightWrap);
    baseUrl_->setPlaceholderText("https://供应商地址 或 http://127.0.0.1:11434 或 http://团队服务器:8188");
    model_ = new QComboBox(rightWrap);
    model_->setEditable(true);
    model_->setInsertPolicy(QComboBox::NoInsert);
    model_->lineEdit()->setPlaceholderText("模型标识，或点“读取模型列表”");
    key_ = new QLineEdit(rightWrap);
    key_->setEchoMode(QLineEdit::Password);
    key_->setPlaceholderText("粘贴 API key（本机免密引擎可留空）");
    healthLabel_ = new QLabel("○ 未探测", rightWrap);
    healthLabel_->setStyleSheet("color:#8BE2A8;font-weight:600;");

    basicForm->addRow("名称", name_);
    basicForm->addRow("算力拓扑", deployment_);
    basicForm->addRow("协议", protocol_);
    basicForm->addRow("输出类型", output_);
    basicForm->addRow("接口地址", baseUrl_);
    basicForm->addRow("模型", model_);
    basicForm->addRow("API Key", key_);
    basicForm->addRow("健康遥测", healthLabel_);
    rightLayout->addLayout(basicForm);

    expertToggle_ = new QCheckBox("展开高级路由与工作流参数（优先级、主备回退、并发限流、ComfyUI 字段绑定）", rightWrap);
    rightLayout->addWidget(expertToggle_);

    expertPanel_ = new QWidget(rightWrap);
    auto *expertForm = new QFormLayout(expertPanel_);
    expertForm->setContentsMargins(0, 4, 0, 4);
    id_ = new QLineEdit(expertPanel_);
    id_->setPlaceholderText("小写字母、数字、连字符，例如 my-h3");
    priority_ = new QSpinBox(expertPanel_);
    priority_->setRange(0, 100);
    fallback_ = new QComboBox(expertPanel_);
    maxConcurrency_ = new QSpinBox(expertPanel_);
    maxConcurrency_->setRange(1, 32);
    tags_ = new QLineEdit(expertPanel_);
    tags_->setPlaceholderText("fast, quality, gpu-local, team-shared");
    ratios_ = new QLineEdit(expertPanel_);
    ratios_->setPlaceholderText("16:9, 9:16, 1:1");
    sizes_ = new QLineEdit(expertPanel_);
    sizes_->setPlaceholderText("1k, 2k, 4k");
    promptMax_ = new QSpinBox(expertPanel_);
    promptMax_->setRange(1, 20000);
    maxReferences_ = new QSpinBox(expertPanel_);
    maxReferences_->setRange(0, 16);
    workflow_ = new QPlainTextEdit(expertPanel_);
    workflow_->setPlaceholderText("粘贴 ComfyUI workflow JSON");
    workflow_->setMinimumHeight(80);
    bindings_ = new QPlainTextEdit(expertPanel_);
    bindings_->setPlaceholderText("{\"prompt\":\"6.inputs.text\",\"width\":\"5.inputs.width\"}");
    bindings_->setMinimumHeight(55);

    expertForm->addRow("线路标识", id_);
    expertForm->addRow("路由优先级", priority_);
    expertForm->addRow("故障备用线路", fallback_);
    expertForm->addRow("最大并发数", maxConcurrency_);
    expertForm->addRow("能力标签", tags_);
    expertForm->addRow("支持画幅", ratios_);
    expertForm->addRow("支持规格", sizes_);
    expertForm->addRow("Prompt 上限", promptMax_);
    expertForm->addRow("参考图上限", maxReferences_);
    expertForm->addRow("ComfyUI Workflow", workflow_);
    expertForm->addRow("字段绑定 JSON", bindings_);
    expertPanel_->setVisible(false);
    rightLayout->addWidget(expertPanel_);

    status_ = new QLabel(rightWrap);
    status_->setObjectName("status");
    status_->setWordWrap(true);
    rightLayout->addWidget(status_);
    rightLayout->addStretch();
    rightScroll->setWidget(rightWrap);
    body->addWidget(rightScroll, 1);
    layout->addLayout(body, 1);

    auto *bottom = new QHBoxLayout;
    auto *fetchModels = new QPushButton("读取模型列表", this);
    auto *autoBind = new QPushButton("自动绑定 ComfyUI", this);
    auto *defaultLlm = new QPushButton("设为默认导演", this);
    auto *test = new QPushButton("测试连接", this);
    auto *close = new QPushButton("关闭", this);
    auto *save = new QPushButton("保存线路", this);
    save->setObjectName("primary");
    bottom->addWidget(fetchModels);
    bottom->addWidget(autoBind);
    bottom->addWidget(defaultLlm);
    bottom->addStretch();
    bottom->addWidget(test);
    bottom->addWidget(close);
    bottom->addWidget(save);
    layout->addLayout(bottom);

    connect(expertToggle_, &QCheckBox::toggled, expertPanel_, &QWidget::setVisible);
    connect(discoverBtn, &QPushButton::clicked, this, &ProviderSettingsDialog::discoverLocalEngines);
    connect(exportBtn, &QPushButton::clicked, this, &ProviderSettingsDialog::exportTemplates);
    connect(importBtn, &QPushButton::clicked, this, &ProviderSettingsDialog::importTemplates);
    connect(addPreset, &QPushButton::clicked, this, &ProviderSettingsDialog::addFromPreset);
    connect(add, &QPushButton::clicked, this, &ProviderSettingsDialog::addProvider);
    connect(remove, &QPushButton::clicked, this, &ProviderSettingsDialog::removeProvider);
    connect(save, &QPushButton::clicked, this, &ProviderSettingsDialog::saveAll);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);

    connect(test, &QPushButton::clicked, this, [this] {
        storeCurrent();
        if (current_ < 0 || current_ >= providers_.size()) return;
        bool ok = false;
        const auto provider = LocalProviders::Provider::fromJson(providers_[current_].toObject(), &ok);
        if (!ok) {
            status_->setText("线路配置无效，请先填写合法的接口地址与模型标识。");
            return;
        }
        try {
            if (provider.protocol == "comfyui") {
                const auto st = LocalMedia::testComfy(provider);
                LocalProviders::recordTelemetry(store_, provider.id, true, 10.0, {}, st["devices"].toArray().size());
                const auto devices = st["devices"].toArray();
                status_->setText(devices.isEmpty() ? "ComfyUI 连接成功。"
                                                   : "ComfyUI 连接成功，设备：" + devices.first().toObject()["name"].toString());
            } else {
                const auto probe = EngineDiscovery::probeProvider(store_, provider, {}, 4000);
                if (probe["reachable"].toBool()) {
                    status_->setText(QString("连接成功 · %1 ms · 发现模型 %2 个。")
                                         .arg(int(probe["latency_ms"].toDouble()))
                                         .arg(probe["models"].toArray().size()));
                } else {
                    status_->setText("连接失败：" + probe["error"].toString());
                }
            }
            healthLabel_->setText(healthBadge(LocalProviders::telemetry(store_, provider.id)));
            rebuild(provider.id);
        } catch (const std::exception &error) {
            LocalProviders::recordTelemetry(store_, provider.id, false, 0.0, QString::fromUtf8(error.what()));
            healthLabel_->setText(healthBadge(LocalProviders::telemetry(store_, provider.id)));
            status_->setText(QString::fromUtf8(error.what()));
        }
    });

    connect(fetchModels, &QPushButton::clicked, this, [this] {
        storeCurrent();
        if (current_ < 0 || current_ >= providers_.size()) return;
        bool ok = false;
        const auto provider = LocalProviders::Provider::fromJson(providers_[current_].toObject(), &ok);
        if (!ok) {
            status_->setText("线路配置无效，先保存正确字段。");
            return;
        }
        try {
            Array models;
            if (provider.protocol == "comfyui") {
                models = LocalMedia::comfyModels(provider);
            } else {
                const auto probe = EngineDiscovery::probeProvider(store_, provider, {}, 4000);
                models = probe["models"].toArray();
                if (!probe["reachable"].toBool()) {
                    status_->setText("读取模型失败：" + probe["error"].toString());
                    return;
                }
            }
            const auto previous = model_->currentText();
            model_->clear();
            for (const auto &entry : models) model_->addItem(entry.toString());
            if (!previous.isEmpty()) model_->setEditText(previous);
            status_->setText(QString("读取到 %1 个模型。").arg(models.size()));
        } catch (const std::exception &error) {
            status_->setText(QString::fromUtf8(error.what()));
        }
    });

    connect(autoBind, &QPushButton::clicked, this, [this] {
        storeCurrent();
        if (current_ < 0 || current_ >= providers_.size()) return;
        bool ok = false;
        const auto provider = LocalProviders::Provider::fromJson(providers_[current_].toObject(), &ok);
        if (!ok || provider.protocol != "comfyui") {
            status_->setText("自动绑定只适用于 ComfyUI 线路。");
            return;
        }
        const auto workflow = QJsonDocument::fromJson(workflow_->toPlainText().toUtf8()).object();
        if (workflow.isEmpty()) {
            expertToggle_->setChecked(true);
            status_->setText("请先展开高级参数并粘贴 ComfyUI workflow JSON。");
            return;
        }
        const auto bindings = LocalMedia::autoBindWorkflow(workflow);
        if (bindings.isEmpty()) {
            status_->setText("没有识别到可绑定节点（需要 CLIPTextEncode / EmptyLatentImage / KSampler）。");
            return;
        }
        expertToggle_->setChecked(true);
        bindings_->setPlainText(QString::fromUtf8(json(bindings)));
        status_->setText(QString("自动绑定完成：%1 个字段，可手工微调后保存。").arg(bindings.size()));
    });

    connect(defaultLlm, &QPushButton::clicked, this, [this] {
        storeCurrent();
        if (current_ < 0 || current_ >= providers_.size()) return;
        const auto item = providers_[current_].toObject();
        const auto id = item["id"].toString();
        if (item["output"].toString() != "chat") {
            status_->setText("只有 chat 输出线路能作默认导演。");
            return;
        }
        store_.setSetting("director-default-provider", Object{{"id", id}});
        status_->setText("默认导演线路已设为 " + id + "。");
    });

    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (loading_) return;
        storeCurrent();
        current_ = row;
        loadCurrent();
    });

    providers_ = LocalProviders::load(store_);
    if (providers_.isEmpty()) {
        providers_ = LocalProviders::defaults();
        LocalProviders::save(store_, providers_);
    }
    rebuild();
}

void ProviderSettingsDialog::rebuild(const QString &select) {
    loading_ = true;
    list_->clear();
    for (const auto &entry : providers_) {
        const auto item = entry.toObject();
        const QString pid = item["id"].toString();
        const QString dep = item["deployment"].toString(
            LocalProviders::inferDeployment(item["protocol"].toString(), item["base_url"].toString()));
        const auto stats = LocalProviders::telemetry(store_, pid);
        const QString dot = stats["state"].toString() == "healthy"
                                ? "● "
                                : (stats["state"].toString() == "open" ? "✕ " : "○ ");
        auto *widget = new QListWidgetItem(
            QString("%1%2 %3").arg(dot, deploymentBadge(dep), item["name"].toString(pid)), list_);
        widget->setData(Qt::UserRole, pid);
        widget->setToolTip(QString("%1 · %2 · %3").arg(item["base_url"].toString(), item["output"].toString(),
                                                       healthBadge(stats)));
    }
    loading_ = false;
    int row = 0;
    if (!select.isEmpty()) {
        for (int index = 0; index < list_->count(); ++index)
            if (list_->item(index)->data(Qt::UserRole).toString() == select) row = index;
    }
    if (list_->count() > 0) list_->setCurrentRow(row);
    current_ = list_->currentRow();
    loadCurrent();
}

void ProviderSettingsDialog::refreshFallbackOptions(const QString &currentId, const QString &selectedFallback) {
    fallback_->clear();
    fallback_->addItem("无备用回退", QString());
    for (const auto &entry : providers_) {
        const auto item = entry.toObject();
        const QString id = item["id"].toString();
        if (id == currentId || id.isEmpty()) continue;
        fallback_->addItem(QString("%1 (%2)").arg(item["name"].toString(id), id), id);
    }
    const int idx = fallback_->findData(selectedFallback);
    fallback_->setCurrentIndex(idx >= 0 ? idx : 0);
}

void ProviderSettingsDialog::loadCurrent() {
    const bool has = current_ >= 0 && current_ < providers_.size();
    for (auto *field : {static_cast<QWidget *>(id_), static_cast<QWidget *>(name_), static_cast<QWidget *>(deployment_),
                        static_cast<QWidget *>(protocol_), static_cast<QWidget *>(baseUrl_),
                        static_cast<QWidget *>(model_), static_cast<QWidget *>(output_),
                        static_cast<QWidget *>(priority_), static_cast<QWidget *>(fallback_),
                        static_cast<QWidget *>(maxConcurrency_), static_cast<QWidget *>(tags_),
                        static_cast<QWidget *>(ratios_), static_cast<QWidget *>(sizes_),
                        static_cast<QWidget *>(promptMax_), static_cast<QWidget *>(maxReferences_),
                        static_cast<QWidget *>(key_)})
        field->setEnabled(has);
    if (!has) {
        key_->clear();
        workflow_->clear();
        bindings_->clear();
        healthLabel_->setText("○ 未探测");
        status_->setText("还没有线路，可点击左侧「套用预设」或「一键探测本机引擎」。");
        return;
    }
    bool ok = false;
    const auto provider = LocalProviders::Provider::fromJson(providers_[current_].toObject(), &ok);
    if (!ok) {
        status_->setText("当前线路配置无效，请重新填写。");
        return;
    }
    id_->setText(provider.id);
    name_->setText(provider.name);
    const int depIdx = deployment_->findData(provider.deployment);
    deployment_->setCurrentIndex(depIdx >= 0 ? depIdx : 0);
    protocol_->setCurrentText(provider.protocol);
    baseUrl_->setText(provider.baseUrl);
    model_->setEditText(provider.model);
    output_->setCurrentText(provider.output);
    priority_->setValue(provider.priority);
    refreshFallbackOptions(provider.id, provider.fallbackId);
    maxConcurrency_->setValue(provider.maxConcurrency);
    tags_->setText(provider.tags.join(", "));
    ratios_->setText(provider.ratios.join(", "));
    sizes_->setText(provider.sizes.join(", "));
    promptMax_->setValue(provider.promptMax);
    maxReferences_->setValue(provider.maxReferences);
    const auto savedKey = LocalProviders::key(store_, provider.id);
    key_->clear();
    workflow_->setPlainText(provider.workflow.isEmpty() ? QString() : QString::fromUtf8(json(provider.workflow)));
    bindings_->setPlainText(provider.bindings.isEmpty() ? QString() : QString::fromUtf8(json(provider.bindings)));
    key_->setPlaceholderText(savedKey.isEmpty()
                                 ? (LocalProviders::requiresKey(provider) ? "粘贴 API key" : "本机免密引擎可留空")
                                 : "已加密保存，留空保持不变");
    healthLabel_->setText(healthBadge(LocalProviders::telemetry(store_, provider.id)));
    status_->setText(savedKey.isEmpty()
                         ? (LocalProviders::requiresKey(provider) ? "尚未配置密钥。" : "免密线路，可直接测试或使用。")
                         : "密钥已通过 DPAPI 加密保存在本机。");
}

void ProviderSettingsDialog::storeCurrent() {
    if (current_ < 0 || current_ >= providers_.size()) return;
    auto item = providers_[current_].toObject();
    item["id"] = id_->text().trimmed();
    item["name"] = name_->text().trimmed();
    item["deployment"] = deployment_->currentData().toString();
    item["protocol"] = protocol_->currentText();
    item["base_url"] = baseUrl_->text().trimmed();
    item["model"] = model_->lineEdit() ? model_->lineEdit()->text().trimmed() : model_->currentText().trimmed();
    item["output"] = output_->currentText();
    item["priority"] = priority_->value();
    item["fallback_id"] = fallback_->currentData().toString();
    item["max_concurrency"] = maxConcurrency_->value();
    item["tags"] = QJsonArray::fromStringList(splitList(tags_->text()));
    item["modes"] = QJsonArray::fromStringList(item["output"].toString() == "chat" ? QStringList{"text"}
                                                                                   : QStringList{"text", "image"});
    item["ratios"] = QJsonArray::fromStringList(splitList(ratios_->text()));
    item["sizes"] = QJsonArray::fromStringList(splitList(sizes_->text()));
    item["prompt_max"] = promptMax_->value();
    item["max_references"] = maxReferences_->value();
    item["workflow"] = QJsonDocument::fromJson(workflow_->toPlainText().toUtf8()).object();
    item["bindings"] = QJsonDocument::fromJson(bindings_->toPlainText().toUtf8()).object();
    providers_[current_] = item;
}

void ProviderSettingsDialog::addProvider() {
    storeCurrent();
    const auto suffix = QUuid::createUuid().toString(QUuid::WithoutBraces).left(6);
    bool ok = true;
    const auto provider = LocalProviders::Provider::fromJson(LocalProviders::defaults().first().toObject(), &ok);
    auto item = provider.toJson();
    item["id"] = "custom-" + suffix;
    item["name"] = "自定义线路";
    item["base_url"] = "https://example.com";
    item["model"] = "model-id";
    providers_.append(item);
    rebuild(item["id"].toString());
    name_->setFocus();
    name_->selectAll();
}

void ProviderSettingsDialog::addFromPreset() {
    storeCurrent();
    const int idx = presetPicker_->currentData().toInt();
    if (idx < 0 || idx >= presets_.size()) return;
    auto item = presets_[idx].toObject();
    QString baseId = item["id"].toString();
    QString uniqueId = baseId;
    int counter = 2;
    auto exists = [&](const QString &candidate) {
        for (const auto &entry : providers_)
            if (entry.toObject()["id"].toString() == candidate) return true;
        return false;
    };
    while (exists(uniqueId)) uniqueId = QString("%1-%2").arg(baseId).arg(counter++);
    item["id"] = uniqueId;
    providers_.append(item);
    rebuild(uniqueId);
    status_->setText("已套用预设模板，请按需填入 API Key 或服务器地址后保存。");
}

void ProviderSettingsDialog::discoverLocalEngines() {
    status_->setText("正在探测本机 Ollama / LM Studio / Strata / ComfyUI / Tela H3 ...");
    QCoreApplication::processEvents();
    try {
        const auto report = EngineDiscovery::scan({}, {}, {}, 900);
        const auto adopted = EngineDiscovery::adoptDiscovered(store_, report, true);
        providers_ = LocalProviders::load(store_);
        rebuild();
        status_->setText(QString("探测完成：新增 %1 条、更新 %2 条本机引擎。%3")
                             .arg(adopted["added"].toInt())
                             .arg(adopted["updated"].toInt())
                             .arg(report["recommendation"].toObject()["headline"].toString()));
    } catch (const std::exception &e) {
        status_->setText("探测失败：" + QString::fromUtf8(e.what()));
    }
}

void ProviderSettingsDialog::exportTemplates() {
    storeCurrent();
    const QString path =
        QFileDialog::getSaveFileName(this, "导出脱敏线路模板（不含私钥）", "fbwx-providers.json", "JSON (*.json)");
    if (path.isEmpty()) return;
    const auto bundle = LocalProviders::exportShareableTemplates(store_, "FBW-X 团队线路模板");
    writeBytes(path, json(bundle, true));
    status_->setText("已导出脱敏线路模板（不包含任何 API Key）。");
}

void ProviderSettingsDialog::importTemplates() {
    const QString path =
        QFileDialog::getOpenFileName(this, "导入团队线路模板", QString(), "JSON (*.json)");
    if (path.isEmpty()) return;
    try {
        const auto bundle = readJson(path);
        QString err;
        const int count = LocalProviders::importTemplates(store_, bundle, false, &err);
        if (count < 0) {
            status_->setText(err);
            return;
        }
        providers_ = LocalProviders::load(store_);
        rebuild();
        status_->setText(QString("已导入 %1 条团队线路模板（已跳过重复 ID，不含他人私钥）。").arg(count));
    } catch (const std::exception &e) {
        status_->setText("导入失败：" + QString::fromUtf8(e.what()));
    }
}

void ProviderSettingsDialog::removeProvider() {
    if (current_ < 0 || current_ >= providers_.size()) return;
    const auto id = providers_[current_].toObject()["id"].toString();
    providers_.removeAt(current_);
    LocalProviders::remove(store_, id);
    current_ = -1;
    rebuild();
}

void ProviderSettingsDialog::saveAll() {
    storeCurrent();
    QString error;
    if (!LocalProviders::save(store_, providers_, &error)) {
        status_->setText(error);
        return;
    }
    bool savedKey = false;
    QString currentId;
    if (current_ >= 0 && current_ < providers_.size()) {
        currentId = providers_[current_].toObject()["id"].toString();
        if (!key_->text().trimmed().isEmpty()) {
            if (!LocalProviders::setKey(store_, currentId, key_->text(), &error)) {
                status_->setText(error);
                return;
            }
            savedKey = true;
            key_->clear();
        }
    }
    rebuild(currentId);
    status_->setText(savedKey ? "线路和密钥已加密保存到本机。" : "线路已保存到本机。");
}
