#include "provider-settings-dialog.h"
#include "local-media-adapter.h"

#include <QRegularExpression>
#include <QUuid>

namespace {
QStringList splitList(const QString &value) {
    QStringList result;
    for (const auto &entry : value.split(QRegularExpression("[,，\\s]+"), Qt::SkipEmptyParts))
        if (!result.contains(entry)) result.append(entry);
    return result;
}
QString joinList(const QJsonValue &value) {
    QStringList result;
    for (const auto &entry : value.toArray()) result.append(entry.toString());
    return result.join(", ");
}
} // namespace

ProviderSettingsDialog::ProviderSettingsDialog(Store &store, QWidget *parent)
    : QDialog(parent), store_(store) {
    setWindowTitle("模型线路 · BYOK");
    setMinimumSize(860, 560);
    setStyleSheet(R"(
        QDialog { background:#14161C; color:#E8E6E1; }
        QLabel { color:#B9B5AE; font-size:12px; }
        QLineEdit, QComboBox, QSpinBox { background:#1B1E26; color:#F2F0EB; border:1px solid #30343F;
            border-radius:6px; padding:6px 8px; min-height:22px; }
        QListWidget { background:#101217; color:#E8E6E1; border:1px solid #2A2E38; border-radius:8px; }
        QListWidget::item { padding:8px; }
        QListWidget::item:selected { background:#2B2350; color:#FFFFFF; }
        QPushButton { background:#232733; color:#EDEAE4; border:1px solid #343947; border-radius:6px; padding:7px 12px; }
        QPushButton:hover { background:#2C3040; }
        QPushButton#primary { background:#7C5CFF; border-color:#7C5CFF; color:#FFFFFF; }
        QLabel#status { color:#A9A4F5; }
    )");
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 18, 18, 18);
    auto title = new QLabel("模型线路", this);
    title->setStyleSheet("font-size:20px;font-weight:700;color:#F5F2EC;");
    layout->addWidget(title);
    auto hint = new QLabel("线路和密钥只保存在本机。密钥使用 Windows DPAPI 加密，不进入项目、日志和导出包。", this);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto body = new QHBoxLayout;
    auto left = new QVBoxLayout;
    list_ = new QListWidget(this);
    left->addWidget(list_, 1);
    auto buttons = new QHBoxLayout;
    auto add = new QPushButton("新增线路", this);
    auto remove = new QPushButton("删除线路", this);
    buttons->addWidget(add);
    buttons->addWidget(remove);
    left->addLayout(buttons);
    body->addLayout(left, 0);

    auto form = new QFormLayout;
    id_ = new QLineEdit(this);
    id_->setPlaceholderText("小写字母、数字、连字符，例如 my-h3");
    name_ = new QLineEdit(this);
    protocol_ = new QComboBox(this);
    protocol_->addItems({"json-media", "openai-images", "kie-images", "openai-chat", "anthropic-messages", "local-http", "comfyui", "ollama", "lmstudio", "wan3", "seedance"});
    baseUrl_ = new QLineEdit(this);
    baseUrl_->setPlaceholderText("https://供应商地址");
    model_ = new QComboBox(this);
    model_->setEditable(true);
    model_->setInsertPolicy(QComboBox::NoInsert);
    model_->lineEdit()->setPlaceholderText("模型标识，或点“读取模型列表”");
    output_ = new QComboBox(this);
    output_->addItems({"image", "video", "chat"});
    ratios_ = new QLineEdit(this);
    ratios_->setPlaceholderText("16:9, 9:16, 1:1");
    sizes_ = new QLineEdit(this);
    sizes_->setPlaceholderText("1k, 2k, 4k");
    promptMax_ = new QSpinBox(this);
    promptMax_->setRange(1, 20000);
    maxReferences_ = new QSpinBox(this);
    maxReferences_->setRange(0, 16);
    workflow_ = new QPlainTextEdit(this);
    workflow_->setPlaceholderText("粘贴 ComfyUI workflow JSON");
    workflow_->setMinimumHeight(90);
    bindings_ = new QPlainTextEdit(this);
    bindings_->setPlaceholderText("{\"prompt\":\"6.inputs.text\",\"width\":\"5.inputs.width\"}");
    bindings_->setMinimumHeight(60);
    key_ = new QLineEdit(this);
    key_->setEchoMode(QLineEdit::Password);
    key_->setPlaceholderText("粘贴 API key");
    status_ = new QLabel(this);
    status_->setObjectName("status");
    status_->setWordWrap(true);
    form->addRow("线路标识", id_);
    form->addRow("名称", name_);
    form->addRow("协议", protocol_);
    form->addRow("接口地址", baseUrl_);
    form->addRow("模型", model_);
    form->addRow("输出", output_);
    form->addRow("画幅", ratios_);
    form->addRow("规格", sizes_);
    form->addRow("prompt 上限", promptMax_);
    form->addRow("参考图上限", maxReferences_);
    form->addRow("workflow", workflow_);
    form->addRow("字段绑定", bindings_);
    form->addRow("API key", key_);
    form->addRow("", status_);
    body->addLayout(form, 1);
    layout->addLayout(body, 1);

    auto bottom = new QHBoxLayout;
    bottom->addStretch();
    auto fetchModels = new QPushButton("读取模型列表", this);
    auto autoBind = new QPushButton("自动绑定字段", this);
    auto defaultLlm = new QPushButton("设为默认导演", this);
    auto close = new QPushButton("关闭", this);
    auto test = new QPushButton("测试连接", this);
    auto save = new QPushButton("保存线路", this);
    save->setObjectName("primary");
    bottom->addWidget(fetchModels);
    bottom->addWidget(autoBind);
    bottom->addWidget(defaultLlm);
    bottom->addWidget(test);
    bottom->addWidget(close);
    bottom->addWidget(save);
    layout->addLayout(bottom);

    connect(test, &QPushButton::clicked, this, [this] {
        storeCurrent();
        if (current_ < 0 || current_ >= providers_.size()) return;
        bool ok = false;
        const auto provider = LocalProviders::Provider::fromJson(providers_[current_].toObject(), &ok);
        if (!ok) { status_->setText("线路配置无效，先保存正确字段。"); return; }
        if (provider.protocol != "comfyui" && provider.protocol != "ollama" && provider.protocol != "lmstudio" && provider.protocol != "openai-chat") { status_->setText("当前版本仅支持 ComfyUI 或本地 LLM 连接测试。"); return; }
        try {
            if (provider.protocol == "comfyui") {
                const auto status = LocalMedia::testComfy(provider);
                const auto devices = status["devices"].toArray();
                status_->setText(devices.isEmpty() ? "ComfyUI 连接成功。" : "ComfyUI 连接成功，设备：" + devices.first().toObject()["name"].toString());
            } else {
                const auto info = LocalMedia::testLocalLlm(provider);
                status_->setText("本地 LLM 连接成功，模型数：" + QString::number(info["models"].toArray().size()));
            }
        } catch (const std::exception &error) {
            status_->setText(QString::fromUtf8(error.what()));
        }
    });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    connect(save, &QPushButton::clicked, this, &ProviderSettingsDialog::saveAll);
    connect(add, &QPushButton::clicked, this, &ProviderSettingsDialog::addProvider);
    connect(remove, &QPushButton::clicked, this, &ProviderSettingsDialog::removeProvider);
    connect(fetchModels, &QPushButton::clicked, this, [this] {
        storeCurrent();
        if (current_ < 0 || current_ >= providers_.size()) return;
        bool ok = false;
        const auto provider = LocalProviders::Provider::fromJson(providers_[current_].toObject(), &ok);
        if (!ok) { status_->setText("线路配置无效，先保存正确字段。"); return; }
        try {
            Array models;
            if (provider.protocol == "comfyui") models = LocalMedia::comfyModels(provider);
            else if (provider.protocol == "ollama" || provider.protocol == "lmstudio" || provider.protocol == "openai-chat")
                models = LocalMedia::testLocalLlm(provider)["models"].toArray();
            else { status_->setText("该协议没有模型发现接口。"); return; }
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
        if (!ok) { status_->setText("线路配置无效，先保存正确字段。"); return; }
        if (provider.protocol != "comfyui") { status_->setText("自动绑定只适用于 ComfyUI 线路。"); return; }
        const auto workflow = QJsonDocument::fromJson(workflow_->toPlainText().toUtf8()).object();
        if (workflow.isEmpty()) { status_->setText("先粘贴 ComfyUI workflow JSON。"); return; }
        const auto bindings = LocalMedia::autoBindWorkflow(workflow);
        if (bindings.isEmpty()) {
            status_->setText("没有识别到可绑定节点（需要 CLIPTextEncode / EmptyLatentImage / KSampler）。");
            return;
        }
        bindings_->setPlainText(QString::fromUtf8(json(bindings)));
        status_->setText(QString("自动绑定完成：%1 个字段，可手工微调后保存。").arg(bindings.size()));
    });
    connect(defaultLlm, &QPushButton::clicked, this, [this] {
        storeCurrent();
        if (current_ < 0 || current_ >= providers_.size()) return;
        const auto item = providers_[current_].toObject();
        const auto id = item["id"].toString();
        if (item["output"].toString() != "chat") { status_->setText("只有 chat 输出线路能作默认导演。"); return; }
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
        auto widget = new QListWidgetItem(item["name"].toString(item["id"].toString()), list_);
        widget->setData(Qt::UserRole, item["id"].toString());
        widget->setToolTip(item["base_url"].toString());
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

void ProviderSettingsDialog::loadCurrent() {
    const bool has = current_ >= 0 && current_ < providers_.size();
    for (auto field : {static_cast<QWidget *>(id_), static_cast<QWidget *>(name_), static_cast<QWidget *>(protocol_),
                       static_cast<QWidget *>(baseUrl_), static_cast<QWidget *>(model_), static_cast<QWidget *>(output_),
                       static_cast<QWidget *>(ratios_), static_cast<QWidget *>(sizes_), static_cast<QWidget *>(promptMax_),
                       static_cast<QWidget *>(maxReferences_), static_cast<QWidget *>(key_)})
        field->setEnabled(has);
    if (!has) {
        key_->clear();
        workflow_->clear();
        bindings_->clear();
        status_->setText("还没有线路，点“新增线路”开始配置。");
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
    protocol_->setCurrentText(provider.protocol);
    baseUrl_->setText(provider.baseUrl);
    model_->setEditText(provider.model);
    output_->setCurrentText(provider.output);
    ratios_->setText(provider.ratios.join(", "));
    sizes_->setText(provider.sizes.join(", "));
    promptMax_->setValue(provider.promptMax);
    maxReferences_->setValue(provider.maxReferences);
    const auto savedKey = LocalProviders::key(store_, provider.id);
    key_->clear();
    workflow_->setPlainText(QString::fromUtf8(json(provider.workflow)));
    bindings_->setPlainText(QString::fromUtf8(json(provider.bindings)));
    key_->setPlaceholderText(savedKey.isEmpty() ? "粘贴 API key" : "已保存，留空保持不变");
    status_->setText(savedKey.isEmpty() ? "尚未配置密钥。" : "密钥已加密保存在本机。");
}

void ProviderSettingsDialog::storeCurrent() {
    if (current_ < 0 || current_ >= providers_.size()) return;
    auto item = providers_[current_].toObject();
    item["id"] = id_->text().trimmed();
    item["name"] = name_->text().trimmed();
    item["protocol"] = protocol_->currentText();
    item["base_url"] = baseUrl_->text().trimmed();
    item["model"] = model_->lineEdit() ? model_->lineEdit()->text().trimmed() : model_->currentText().trimmed();
    item["output"] = output_->currentText();
    item["modes"] = QJsonArray::fromStringList(QStringList{"text", "image"});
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
    if (current_ >= 0 && current_ < providers_.size() && !key_->text().trimmed().isEmpty()) {
        const auto id = providers_[current_].toObject()["id"].toString();
        if (!LocalProviders::setKey(store_, id, key_->text(), &error)) {
            status_->setText(error);
            return;
        }
        savedKey = true;
        key_->clear();
        workflow_->clear();
        bindings_->clear();
    }
    status_->setText(savedKey ? "线路和密钥已保存到本机。" : "线路已保存到本机。");
}






