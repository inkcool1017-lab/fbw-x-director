#include "window.h"
#include "local-director-media.h"
#include "local-director-turn.h"
#include "documents.h"
#include "canvas-providers.h"
#include "direction-review.h"
#include "direction-trial.h"
#include "direction-design.h"
#include "model-selection.h"
#include "asset-inspection.h"
#include <QResizeEvent>
#include <QSaveFile>
#include <algorithm>
#include <cmath>

namespace {
QString s(const Object &o, const char *key) { return o.value(key).toString(); }
Object findRecord(const Array &array, const QString &id) {
    for (const auto &v : array)
        if (s(v.toObject(), "id") == id)
            return v.toObject();
    return {};
}
QLabel *label(const QString &text, const QString &name = {}) {
    auto l = new QLabel(text);
    l->setWordWrap(true);
    l->setObjectName(name);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}
QString status(const QString &text) {
    return QMap<QString, QString>{{"queued", "等待执行"}, {"running", "执行中"},     {"succeeded", "完成"},
                                  {"failed", "失败"},     {"unknown", "结果待核对"}, {"cancelled", "已停止"},
                                  {"passed", "通过"},     {"unverified", "待核验"}}
        .value(text, text);
}
QString kind(const QString &text) {
    return QMap<QString, QString>{{"character", "角色"},    {"prop", "道具"},        {"location", "场景"},
                                  {"storyboard", "分镜图"}, {"footage", "生成原片"}, {"sound", "声音"}}
        .value(text, text);
}
double duration(const Object &p) {
    double result = 0;
    for (const auto &v : p["timeline"].toArray()) {
        auto c = v.toObject();
        result = qMax(result, c["start"].toDouble() + c["out"].toDouble() - c["in"].toDouble());
    }
    return result;
}
class OriginalImageView final : public QScrollArea {
  public:
    explicit OriginalImageView(QPixmap source) : source_(std::move(source)), image_(new QLabel) {
        setObjectName("originalAssetImageView");
        image_->setObjectName("originalAssetImage");
        setMinimumHeight(280);
        setAlignment(Qt::AlignCenter);
        setWidget(image_);
        setWidgetResizable(false);
        image_->setAlignment(Qt::AlignCenter);
        updateImage();
    }
    void setFit(bool fit) {
        fit_ = fit;
        updateImage();
    }
  protected:
    void resizeEvent(QResizeEvent *event) override {
        QScrollArea::resizeEvent(event);
        if (fit_) updateImage();
    }
  private:
    void updateImage() {
        if (source_.isNull()) {
            image_->setText("无法读取原图");
            image_->adjustSize();
            return;
        }
        const auto size = viewport()->size();
        const auto displayed = fit_ && !size.isEmpty() &&
            (source_.width() > size.width() || source_.height() > size.height())
            ? source_.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation) : source_;
        image_->setPixmap(displayed);
        image_->setFixedSize(displayed.deviceIndependentSize().toSize());
    }
    QPixmap source_;
    QLabel *image_;
    bool fit_ = true;
};
class FlowLayout : public QLayout {
  public:
    explicit FlowLayout(QWidget *parent) : QLayout(parent) {
        setContentsMargins(0, 0, 0, 0);
        setSpacing(8);
    }
    ~FlowLayout() override {
        while (auto item = takeAt(0))
            delete item;
    }
    void addItem(QLayoutItem *item) override { items_.append(item); }
    int count() const override { return int(items_.size()); }
    QLayoutItem *itemAt(int index) const override { return items_.value(index); }
    QLayoutItem *takeAt(int index) override {
        return index >= 0 && index < items_.size() ? items_.takeAt(index) : nullptr;
    }
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return arrange(QRect(0, 0, width, 0), false); }
    QSize minimumSize() const override {
        QSize size;
        for (auto item : items_)
            size = size.expandedTo(item->minimumSize());
        return size;
    }
    QSize sizeHint() const override { return minimumSize(); }
    void setGeometry(const QRect &rect) override {
        QLayout::setGeometry(rect);
        arrange(rect, true);
    }

  private:
    QList<QLayoutItem *> items_;
    int arrange(const QRect &rect, bool apply) const {
        int x = rect.x(), y = rect.y(), height = 0;
        for (auto item : items_) {
            auto size = item->sizeHint();
            if (x > rect.x() && x + size.width() > rect.right()) {
                x = rect.x();
                y += height + spacing();
                height = 0;
            }
            if (apply)
                item->setGeometry(QRect(QPoint(x, y), size));
            x += size.width() + spacing();
            height = qMax(height, size.height());
        }
        return y + height - rect.y();
    }
};
QWidget *row(const QList<QWidget *> &widgets) {
    auto w = new QWidget;
    auto l = new FlowLayout(w);
    for (auto widget : widgets)
        l->addWidget(widget);
    return w;
}
} // namespace

void Window::renderAssets() {
    contentLayout_->addWidget(
        row({button(
                 "＋ 资产设定", [this] { editObject("assets"); }, true),
             button("导入素材", [this] { importMedia(); }), button(Access::developerTools()?"图像服务设置":"FBW-X 账号", [this] { if(Access::developerTools())settings();else account(); })}));
    auto assets = project_["assets"].toArray();
    auto media = store_.media(s(project_, "id"));
    QSet<QString> assigned;
    auto cards = new QWidget;
    auto grid = new QGridLayout(cards);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(18);
    grid->setVerticalSpacing(18);
    for (int column = 0; column < 3; ++column) grid->setColumnStretch(column, 1);
    int count = 0;
    int columns = width() > 1500 ? 3 : 2;
    for (const auto &v : assets) {
        auto a = v.toObject();
        auto card = new QFrame;
        card->setObjectName("panel");
        card->setProperty("projectItemId", s(a, "id"));
        auto layout = new QVBoxLayout(card);
        layout->setContentsMargins(18, 18, 18, 18);
        layout->setSpacing(12);
        auto versions = a["versions"].toArray();
        for (const auto &version : versions)
            assigned.insert(version.toObject()["media_id"].toString());
        auto version = findRecord(versions, s(a, "adopted"));
        if (version.isEmpty() && !versions.isEmpty())
            version = versions.last().toObject();
        auto m = findRecord(media, s(version, "media_id"));
        QWidget *preview;
        if (m["kind"] == "image") {
            auto imageButton = button({}, [this, mediaId = s(m, "id")] { reviewMedia(mediaId); });
            imageButton->setObjectName("assetPreviewButton");
            imageButton->setAccessibleName("查看大图 · " + s(a, "title"));
            imageButton->setToolTip("查看大图");
            imageButton->setCursor(Qt::PointingHandCursor);
            imageButton->setStyleSheet("QPushButton{background:#262A34;border:1px solid transparent;border-radius:2px;padding:3px;}"
                                       "QPushButton:hover,QPushButton:focus{border-color:#8C6BFF;}");
            const QPixmap original(store_.mediaPath(s(m, "id"), s(project_, "id")));
            const auto thumb = original.scaled(460, 170, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            if (thumb.isNull()) imageButton->setText("查看原图");
            else { imageButton->setIcon(QIcon(thumb)); imageButton->setIconSize(thumb.size()); }
            preview = imageButton;
        } else {
            auto placeholder = label(m.isEmpty() ? "等待生成或导入参考图"
                                    : m["kind"] == "video" ? "▶  视频素材" : "♪  声音素材");
            placeholder->setAlignment(Qt::AlignCenter);
            placeholder->setStyleSheet("background:#262A34;border-radius:2px;");
            preview = placeholder;
        }
        preview->setMinimumHeight(150);
        preview->setMaximumHeight(180);
        layout->addWidget(preview);
        layout->addWidget(
            label(kind(s(a, "kind")) + QString("  /  %1 个版本").arg(versions.size()), "overline"));
        layout->addWidget(label(s(a, "title"), "sectionTitle"));
        auto description = label(s(a, "description").left(260), "muted");
        description->setMaximumHeight(75);
        layout->addWidget(description);
        auto adopted = new QComboBox;
        adopted->setAccessibleName(s(a, "title") + "定稿版本");
        adopted->addItem("选择定稿版本", "");
        for (const auto &v : versions) {
            auto item = v.toObject();
            adopted->addItem(item["label"].toString(s(item, "id")), s(item, "id"));
        }
        adopted->setCurrentIndex(adopted->findData(s(a, "adopted")));
        layout->addWidget(adopted);
        connect(adopted, &QComboBox::activated, this, [this, adopted, a] {
            guard([&] {
                Array next;
                for (const auto &v : project_["assets"].toArray()) {
                    auto item = v.toObject();
                    if (item["id"] == a["id"]) {
                        item["adopted"] = adopted->currentData().toString();
                        const auto version = findRecord(item["versions"].toArray(), item["adopted"].toString());
                        item["selection"] = Object{{"actor", "user_interface"}, {"media_id", version["media_id"]},
                            {"design_basis", AssetReview::basis(project_, item)}, {"at", nowSeconds()}};
                    }
                    next.append(item);
                }
                savePatch({{"assets", next}}, "选择资产定稿版本");
            });
        });
        layout->addWidget(
            row({button("编辑设定", [this, a] { editObject("assets", a); }),
                 button("带入对话", [this, a] { referToDirector("assets", a); }), button("生成候选", [this, a] {
                     engine_.enqueueGeneration(store_, s(project_, "id"), s(a, "id"), "asset");
                     showStage(5);
                 })}));
        layout->addWidget(row(
            {button("添加版本",
                    [this, a, media] {
                        QStringList names;
                        for (const auto &v : media)
                            names << v.toObject()["name"].toString();
                        bool ok = false;
                        auto selected =
                            QInputDialog::getItem(this, "追加资产版本", "选择真实媒体", names, 0, false, &ok);
                        if (!ok)
                            return;
                        auto index = names.indexOf(selected);
                        if (index < 0)
                            return;
                        auto assets = project_["assets"].toArray();
                        Array next;
                        for (const auto &v : assets) {
                            auto item = v.toObject();
                            if (item["id"] == a["id"]) {
                                auto versions = item["versions"].toArray();
                                versions.append(
                                    Object{{"id", uid("version")},
                                           {"label", QString("V%1 · ").arg(versions.size() + 1) + selected},
                                           {"media_id", media[index].toObject()["id"]}});
                                item["versions"] = versions;
                            }
                            next.append(item);
                        }
                        savePatch({{"assets", next}}, "追加资产版本");
                    }),
             button("版本对比", [this, a] {
                 QDialog d(this);
                 d.setWindowTitle(s(a, "title") + " · 版本对比");
                 d.resize(960, 600);
                 auto layout = new QVBoxLayout(&d);
                 auto scroll = new QScrollArea;
                 scroll->setWidgetResizable(true);
                 auto body = new QWidget;
                 auto grid = new QGridLayout(body);
                 int i = 0;
                 for (const auto &v : a["versions"].toArray()) {
                     auto version = v.toObject();
                     auto m = store_.medium(s(version, "media_id"), s(project_, "id"));
                     auto box = new QWidget;
                     auto l = new QVBoxLayout(box);
                     auto img = new QLabel;
                     QPixmap pixmap(store_.mediaPath(s(m, "id")));
                     if (!pixmap.isNull())
                         img->setPixmap(
                             pixmap.scaled(380, 220, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                     else
                         img->setText(m["name"].toString());
                     l->addWidget(img);
                     l->addWidget(label(version["label"].toString(), "sectionTitle"));
                     l->addWidget(button(m["kind"] == "image" ? "查看大图" : "播放与审查", [this, m] { reviewMedia(s(m, "id")); }));
                     grid->addWidget(box, i / 2, i % 2);
                     ++i;
                 }
                 scroll->setWidget(body);
                 layout->addWidget(scroll);
                 d.exec();
             })}));
        if (!m.isEmpty())
            layout->addWidget(button("播放与审查", [this, m] { reviewMedia(s(m, "id")); }));
        grid->addWidget(card, count / columns, count % columns);
        ++count;
    }
    contentLayout_->addWidget(cards);
    if (assets.isEmpty())
        contentLayout_->addWidget(label(
            "通过导演对话建立角色、场景和道具设定，生成或导入素材后可在这里比较版本并选择定稿。", "muted"));
    auto unfiled = section("待归档媒体");
    auto l = qobject_cast<QVBoxLayout *>(unfiled->layout());
    bool any = false;
    for (const auto &v : media) {
        auto m = v.toObject();
        if (assigned.contains(s(m, "id")))
            continue;
        any = true;
        l->addWidget(
            row({label(s(m, "name")), button("查看与审查", [this, m] { reviewMedia(s(m, "id")); })}));
    }
    if (!any)
        l->addWidget(label("暂无待归档媒体", "muted"));
}
void Window::confirmDirectionTrial(const Object &review) {
    QDialog dialog(this); dialog.setObjectName("directionTrialDialog"); dialog.setWindowTitle("试片验证");
    const auto area = screen()->availableGeometry(); dialog.resize(qMin(860, area.width() - 32), qMin(760, area.height() - 40));
    if (Access::offlineTest()) dialog.setAttribute(Qt::WA_ShowWithoutActivating);
    auto layout = new QVBoxLayout(&dialog); layout->setContentsMargins(24, 24, 24, 20);
    auto heading = label("当前导演设计已完成独立审查，以下项目仍待核对。", "overline"); layout->addWidget(heading);
    auto details = new QPlainTextEdit; details->setReadOnly(true); details->setFocusPolicy(Qt::NoFocus); details->setMaximumHeight(230);
    QStringList lines;
    for (const auto &value : review["issues"].toArray()) {
        const auto check = value.toObject();
        lines << check["observed"].toString() + "\n" + check["evidence"].toString() + "\n" + check["repair"].toString();
    }
    details->setPlainText(lines.join("\n\n")); layout->addWidget(details);
    auto explanation = label("确认将允许所选目标各创建一个新的视频生成任务，费用按实际用量逐笔记录。原任务可沿原请求恢复；新一轮生成需要重新确认。实际图像、运动、原速观看、听检与采用继续分别核验。", "muted");
    explanation->setWordWrap(true); layout->addWidget(explanation);
    auto targets = new QListWidget; targets->setObjectName("directionTrialTargets"); targets->setFocusPolicy(Qt::NoFocus);
    const auto offeredTargets = DirectionTrial::targets(store_, project_, review);
    for (const auto &value : offeredTargets) {
        const auto target = value.toObject(); auto item = new QListWidgetItem(target["label"].toString(), targets);
        item->setData(Qt::UserRole, target["target_id"]); item->setFlags(item->flags() | Qt::ItemIsUserCheckable); item->setCheckState(Qt::Unchecked);
    }
    layout->addWidget(targets, 1);
    auto reason = new QPlainTextEdit; reason->setObjectName("directionTrialReason"); reason->setMaximumHeight(80);
    reason->setPlaceholderText("记录已查看的待核项、本轮试片要验证的内容与允许范围"); layout->addWidget(reason);
    auto acknowledge = new QCheckBox("已查看待核项，确认所选范围进行一轮试片验证"); acknowledge->setObjectName("directionTrialAcknowledge"); layout->addWidget(acknowledge);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto save = buttons->button(QDialogButtonBox::Save); save->setText("确认试片"); save->setObjectName("directionTrialSave");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消"); layout->addWidget(buttons);
    auto update = [&] { bool selected = false; for (int i = 0; i < targets->count(); ++i) selected |= targets->item(i)->checkState() == Qt::Checked;
        save->setEnabled(selected && acknowledge->isChecked() && !reason->toPlainText().trimmed().isEmpty()); };
    connect(targets, &QListWidget::itemChanged, &dialog, update); connect(reason, &QPlainTextEdit::textChanged, &dialog, update);
    connect(acknowledge, &QCheckBox::toggled, &dialog, update); update();
    const auto confirmingSession = store_.setting("canvas-session");
    const auto revision = project_["revision"].toInt(); const auto pid = project_["id"].toString(); const auto actionId = uid("trial_action");
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(save, &QPushButton::clicked, &dialog, [&] { guard([&] {
        Array selected; for (int i = 0; i < targets->count(); ++i) if (targets->item(i)->checkState() == Qt::Checked) selected.append(QJsonValue::fromVariant(targets->item(i)->data(Qt::UserRole)));
        const auto session = store_.setting("canvas-session");
        if (session.value("account_id") != confirmingSession.value("account_id") || session.value("identity_epoch") != confirmingSession.value("identity_epoch")) throw Failure("账号状态已变化，请重新查看并确认试片范围");
        Array selectedScope;
        for (const auto &value : offeredTargets) if (selected.contains(value.toObject()["target_id"])) selectedScope.append(value);
        store_.recordDirectionTrial(pid, revision, review["id"].toString(), selected, reason->toPlainText(), actionId,
            DirectionTrial::Actor::UserInterface, digest(selectedScope), confirmingSession.value("account_id").toString(),
            confirmingSession.value("identity_epoch").toString());
        dialog.accept(); refresh(true);
    }); });
    dialog.exec();
}

void Window::renderShots() {
    if (store_.storyboardImagesPaused())
        contentLayout_->addWidget(label(store_.storyboardImagePolicy().value("message").toString(), "muted"));
    contentLayout_->addWidget(
        row({button(
                 "＋ 新增镜头", [this] { editObject("shots"); }, true),
             button("在对话中继续分镜", [this] {
                 showStage(0);
                 composer_->setPlainText(store_.storyboardImagesPaused()
                     ? "继续当前项目的 P4 完整文字分镜设计，按最新导演技能读取规则，并将完成的镜头保存到分镜板。当前应用已暂停分镜图设计与排产，核对人物、道具、场景资产、空间、动作与声音后继续。"
                     : "继续当前项目的 P4 分镜设计，按最新导演技能读取规则，并将完成的镜头保存到分镜板。");
                 composer_->setFocus();
             }),button("打开镜头画布", [this]{openCanvas();}), button("独立审查导演设计", [this] {
                 showStage(0);
                 composer_->setPlainText("调用 inspect_direction 按场次独立审查当前导演设计。逐镜核对观看与表演、共同时间和声音剪辑，按实际问题修复已有设计后重审，将具体证据保存到项目。");
                 composer_->setFocus();
             })}));
    for (const auto &value : DirectionReview::states(project_)) {
        const auto review = value.toObject();
        const auto pendingTitle = review["phase"] == "complete" ? QString("导演设计审查已结束，有待核项")
            : review["phase"] == "running" ? QString("导演设计审查进行中") : QString("导演设计待独立核对");
        auto panel = section(QMap<QString, QString>{{"passed", "导演设计已核对"}, {"failed", "导演设计需修复"},
            {"stale", "导演设计已更新，待重审"}}.value(review["status"].toString(), pendingTitle));
        auto layout = qobject_cast<QVBoxLayout *>(panel->layout());
        QStringList ids;
        for (const auto &id : review["shot_ids"].toArray()) ids.append(id.toString());
        layout->addWidget(label(ids.join(" · "), "overline"));
        layout->addWidget(label(review["evidence"].toString(), "muted"));
        for (const auto &issue : review["issues"].toArray()) {
            const auto item = issue.toObject();
            layout->addWidget(label(item["evidence"].toString() + "  " + item["repair"].toString(), "muted"));
        }
        if (review["status"] == "unverified" && review["phase"] == "complete") {
            auto trial = button("试片验证", [this, review] { confirmDirectionTrial(review); });
            trial->setObjectName("directionTrial-" + review["id"].toString());
            trial->setEnabled(DirectionTrial::canAuthorize(project_, review));
            if (!trial->isEnabled()) trial->setToolTip("当前审查需补齐完整依据，试片许可不能覆盖失败或不完整审查");
            layout->addWidget(trial);
        }
        contentLayout_->addWidget(panel);
    }
    for (const auto &v : project_["shots"].toArray()) {
        auto shot = v.toObject();
        auto card = section(s(shot, "id") + "   " + s(shot, "title"));
        card->setProperty("projectItemId", s(shot, "id"));
        auto layout = qobject_cast<QVBoxLayout *>(card->layout());
        auto line = new QHBoxLayout;
        auto image = new QLabel;
        image->setFixedSize(240, 135);
        image->setAlignment(Qt::AlignCenter);
        image->setStyleSheet("background:#1A1D25");
        if (!s(shot, "storyboard").isEmpty()) {
            QPixmap pixmap(store_.mediaPath(s(shot, "storyboard")));
            image->setPixmap(pixmap.scaled(image->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        } else
            image->setText(store_.storyboardImagesPaused() ? "文字分镜 · 制图暂停" : "待补几何分镜图");
        line->addWidget(image);
        auto text = new QVBoxLayout;
        text->addWidget(
            label(s(shot, "scene_id") + QString("  /  %1 秒").arg(shot["duration"].toDouble()), "overline"));
        text->addWidget(label(s(shot, "intent")));
        text->addWidget(label(s(shot, "action").left(240), "muted"));
        line->addLayout(text, 1);
        layout->addLayout(line);
        if (!s(shot, "storyboard").isEmpty()) {
            const auto audit = Store::storyboardReview(project_, shot, store_.medium(s(shot, "storyboard"), s(project_, "id")));
            if (audit.contains("id")) {
                const auto title = QMap<QString, QString>{{"passed", "分镜核验通过"}, {"failed", "分镜需返修"},
                    {"unverified", "分镜待核验"}, {"stale", "设计已更新，待重审"}}.value(audit["status"].toString(), "分镜待核验");
                layout->addWidget(label(title, "overline"));
                layout->addWidget(label(audit["repair"].toString().isEmpty() ? audit["evidence"].toString() : audit["repair"].toString(), "muted"));
            }
            if (Access::developerTools()) layout->addWidget(button("重审这张分镜", [this, shot] {
                engine_.enqueueStoryboardReview(store_, s(project_, "id"), s(shot, "id"), s(shot, "storyboard"));
                refresh(true);
            }));
        }
        auto moveUp = button("↑", [this, shot] {
            const auto patch = DirectionDesign::moveShotPatch(project_, s(shot, "id"), -1);
            if (!patch.isEmpty()) savePatch(patch, "上移摄影镜头");
        });
        moveUp->setObjectName("moveShotUp-" + s(shot, "id"));
        auto moveDown = button("↓", [this, shot] {
            const auto patch = DirectionDesign::moveShotPatch(project_, s(shot, "id"), 1);
            if (!patch.isEmpty()) savePatch(patch, "下移摄影镜头");
        });
        moveDown->setObjectName("moveShotDown-" + s(shot, "id"));
        auto generateStoryboard = button("生成几何分镜", [this, shot] {
            store_.requireStoryboardImageProduction();
            engine_.enqueueGeneration(store_, s(project_, "id"), s(shot, "id"), "storyboard");
            showStage(5);
        });
        generateStoryboard->setObjectName("generateStoryboard-" + s(shot, "id"));
        generateStoryboard->setEnabled(!store_.storyboardImagesPaused());
        if (store_.storyboardImagesPaused()) generateStoryboard->setToolTip(store_.storyboardImagePolicy().value("message").toString());
        layout->addWidget(row({button("编辑导演卡", [this, shot] { editObject("shots", shot); }),
                               button("带入对话", [this, shot] { referToDirector("shots", shot); }),button("在画布制作",[this,shot]{openCanvas(s(shot,"id"));}),
                               generateStoryboard,
                               button("编译与缺项",
                                      [this, shot] {
                                          auto plan = store_.compile(s(project_, "id"), s(shot, "id"));
                                          QDialog d(this);
                                          d.setWindowTitle("镜头输入计划 · " + s(shot, "id"));
                                          d.resize(850, 650);
                                          auto l = new QVBoxLayout(&d);
                                          auto edit = new QPlainTextEdit(QString::fromUtf8(json(plan, true)));
                                          edit->setReadOnly(true);
                                          l->addWidget(edit);
                                          d.exec();
                                      }),
                               moveUp, moveDown}));
        layout->addWidget(
            row({button("视频请求",
                        [this, shot] {
                            QDialog dialog(this);
                            dialog.setWindowTitle("视频请求 · " + s(shot, "id"));
                            dialog.resize(850, 680);
                            auto body = new QVBoxLayout(&dialog);
                            const auto selected = ModelSelection::state(project_);
                            const bool wan = selected["family"] == "wan3";
                            const QString promptKey = wan ? "wan_prompt" : "video_prompt";
                            const QString basisKey = wan ? "wan_prompt_basis" : "video_prompt_basis";
                            const auto compiled = store_.compile(s(project_, "id"), s(shot, "id"));
                            const bool current = selected["status"] == "selected" && !shot[promptKey].toString().isEmpty() &&
                                shot[basisKey] == compiled["basis"] && (wan || shot["video_prompt_selection_id"] == selected["selection_id"]);
                            auto edit = new QPlainTextEdit(shot[promptKey].toString());
                            body->addWidget(edit);
                            if (!current) {
                                edit->setReadOnly(true);
                                edit->setPlaceholderText(
                                    "在导演对话中按当前制作模型整理此镜头，完成后可在此查看与修改。");
                                body->addWidget(label("请按当前制作模型与设计，在导演对话中编译并保存有效请求。", "muted"));
                                auto prepare = new QPushButton("在导演对话中整理");
                                body->addWidget(prepare);
                                connect(prepare, &QPushButton::clicked, &dialog, [&] {
                                    dialog.accept();
                                    showStage(0);
                                    composer_->setPlainText(
                                        "使用通用导演系统中当前制作模型的规则，按已确认设计与有序素材职责整理镜头 " +
                                        s(shot, "id") + " 的视频生成请求，并保存到项目。");
                                    composer_->setFocus();
                                });
                            } else {
                                auto save = new QPushButton("保存请求修改");
                                body->addWidget(save);
                                connect(save, &QPushButton::clicked, &dialog, [&] {
                                    guard([&] {
                                        auto prompt = edit->toPlainText().trimmed();
                                        if (wan && (!prompt.startsWith("【核心任务】") ||
                                            !prompt.contains("【情节概要】")))
                                            throw Failure("请保留官方请求的核心结构");
                                        if (prompt.isEmpty()) throw Failure("视频请求不能为空");
                                        Array shots;
                                        for (const auto &v : project_["shots"].toArray()) {
                                            auto item = v.toObject();
                                            if (item["id"] == shot["id"])
                                                item[promptKey] = prompt;
                                            shots.append(item);
                                        }
                                        savePatch({{"shots", shots}}, "用户修改视频生成请求");
                                        dialog.accept();
                                    });
                                });
                            }
                            dialog.exec();
                        }),
                 button("生成视频", [this, shot] {
                     engine_.enqueueGeneration(store_, s(project_, "id"), s(shot, "id"), "video");
                     showStage(5);
                 })}));
    }
    if (project_["shots"].toArray().isEmpty())
        contentLayout_->addWidget(
            label("这里保存导演对话中建立的镜头、意图卡、执行卡与实际分镜图。", "muted"));
}
void Window::editObject(const QString &collection, const Object &initial) {
    QDialog dialog(this);
    dialog.setWindowTitle(initial.isEmpty() ? "新增阶段记录" : "编辑阶段成果");
    dialog.resize(820, 720);
    auto outer = new QVBoxLayout(&dialog);
    auto scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    auto body = new QWidget;
    auto layout = new QFormLayout(body);
    layout->setSpacing(14);
    layout->setContentsMargins(12, 12, 12, 12);
    QMap<QString, QWidget *> editors;
    Object object = initial;
    if (object.isEmpty()) {
        object["id"] = uid(collection == "shots"      ? "shot"
                           : collection == "assets"   ? "asset"
                           : collection == "scenes"   ? "scene"
                           : collection == "timeline" ? "clip"
                                                      : "fact");
        if (collection == "assets") {
            object["versions"] = Array{};
            object["adopted"] = "";
            object["kind"] = "character";
        }
        if (collection == "shots") {
            object["duration"] = 4;
            object["asset_ids"] = Array{};
        }
        if (collection == "timeline") {
            object["start"] = duration(project_);
            object["in"] = 0;
            object["out"] = 4;
            object["volume"] = 1;
            object["track"] = "video";
        }
        if (collection == "facts")
            object["kind"] = "proposal";
    }
    QList<QPair<QString, QString>> fields;
    if (collection == "shots")
        fields = {{"id", "镜头编号"},
                  {"title", "镜头标题"},
                  {"scene_id", "所属场次"},
                  {"duration", "摄影镜长 / 秒"},
                  {"intent", "意图卡 · 观看任务与切点"},
                  {"action", "执行卡 · 共同时间与动作"},
                  {"camera", "摄影、轴线与光色"},
                  {"sound", "台词、声音与归属"},
                  {"continuity", "连续性与原文依据"},
                  {"asset_ids", "完整主资产"},
                  {"storyboard", "实际几何分镜图"},
                  {"imageReview", "实际图文核验依据"}};
    if (collection == "assets")
        fields = {{"id", "资产编号"},
                  {"title", "资产名称"},
                  {"kind", "资产类型"},
                  {"shot_id", "原片所属镜号"},
                  {"description", "身份、结构、材质与状态"}};
    if (collection == "scenes")
        fields = {{"id", "场次编号"},
                  {"title", "场次标题"},
                  {"direction", "观众经历与人物任务"},
                  {"commonTime", "共同时间、对白与调度"},
                  {"axis", "空间、轴线与状态交接"},
                  {"sound", "声音连续性"}};
    if (collection == "facts")
        fields = {{"id", "记录编号"}, {"kind", "分类"}, {"text", "内容"}, {"quote", "原稿引用或确认依据"}};
    if (collection == "timeline")
        fields = {{"id", "片段编号"},          {"title", "片段标题"},        {"track", "轨道"},
                  {"media_id", "原始媒体"},    {"shot_id", "摄影镜号"},      {"start", "时间轴位置 / 秒"},
                  {"in", "原片入点 / 秒"},     {"out", "原片出点 / 秒"},     {"volume", "音量 0–1"},
                  {"fadeIn", "声音淡入 / 秒"}, {"fadeOut", "声音淡出 / 秒"}, {"text", "字幕内容"}};
    QStringList multiline = {"description", "direction", "commonTime", "axis",        "intent", "action",
                             "camera",      "sound",     "continuity", "imageReview", "quote",  "text"};
    for (const auto &pair : fields) {
        auto key = pair.first;
        QWidget *editor = nullptr;
        if (key == "asset_ids") {
            auto list = new QListWidget;
            list->setSelectionMode(QAbstractItemView::MultiSelection);
            for (const auto &v : project_["assets"].toArray()) {
                auto a = v.toObject();
                auto item = new QListWidgetItem(s(a, "title"), list);
                item->setData(Qt::UserRole, s(a, "id"));
                item->setSelected(object[key].toArray().contains(a["id"]));
            }
            list->setMaximumHeight(130);
            editor = list;
        } else if (key == "kind" || key == "track" || key == "scene_id" || key == "shot_id" ||
                   key == "storyboard" || key == "media_id") {
            auto combo = new QComboBox;
            combo->addItem("未指定", "");
            if (key == "kind") {
                auto kinds =
                    collection == "facts"
                        ? QStringList{"source_fact", "confirmed_decision", "proposal", "unknown"}
                        : QStringList{"character", "prop", "location", "storyboard", "footage", "sound"};
                for (const auto &k : kinds)
                    combo->addItem(QMap<QString, QString>{{"source_fact", "原稿事实"},
                                                          {"confirmed_decision", "已确认决定"},
                                                          {"proposal", "设计提案"},
                                                          {"unknown", "待定问题"}}
                                       .value(k, kind(k)),
                                   k);
            } else if (key == "track")
                for (const auto &k : QStringList{"video", "dialogue", "music", "effects", "subtitle"})
                    combo->addItem(QMap<QString, QString>{{"video", "画面"},
                                                          {"dialogue", "对白"},
                                                          {"music", "音乐"},
                                                          {"effects", "音效"},
                                                          {"subtitle", "字幕"}}
                                       .value(k),
                                   k);
            else if (key == "scene_id" || key == "shot_id")
                for (const auto &v : project_[key == "scene_id" ? "scenes" : "shots"].toArray()) {
                    auto item = v.toObject();
                    combo->addItem(s(item, "id") + " · " + s(item, "title"), s(item, "id"));
                }
            else
                for (const auto &v : store_.media(s(project_, "id"))) {
                    auto m = v.toObject();
                    if (key == "storyboard" && m["kind"] != "image")
                        continue;
                    combo->addItem(s(m, "name"), s(m, "id"));
                }
            combo->setCurrentIndex(qMax(0, combo->findData(object[key].toString())));
            editor = combo;
        } else if (multiline.contains(key)) {
            auto edit = new QPlainTextEdit(object[key].toString());
            edit->setMinimumHeight(90);
            edit->setTabChangesFocus(true);
            editor = edit;
        } else {
            auto edit =
                new QLineEdit(object[key].isDouble() ? QString::number(object[key].toDouble(), 'g', 12)
                                                     : object[key].toString());
            if (key == "id" && !initial.isEmpty())
                edit->setReadOnly(true);
            editor = edit;
        }
        editor->setAccessibleName(pair.second);
        editor->setObjectName("edit-" + key);
        editors[key] = editor;
        layout->addRow(pair.second, editor);
    }
    scroll->setWidget(body);
    outer->addWidget(scroll);
    auto controls = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    controls->button(QDialogButtonBox::Save)->setText("保存成果");
    controls->button(QDialogButtonBox::Cancel)->setText("取消");
    outer->addWidget(controls);
    connect(controls, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(controls, &QDialogButtonBox::accepted, &dialog, [&] {
        guard([&] {
            auto next = object;
            for (auto it = editors.begin(); it != editors.end(); ++it) {
                auto key = it.key();
                if (auto e = qobject_cast<QLineEdit *>(it.value())) {
                    if (QStringList{"duration", "start", "in", "out", "volume", "fadeIn", "fadeOut"}.contains(
                            key)) {
                        bool ok = false;
                        double value = e->text().isEmpty() ? 0 : e->text().toDouble(&ok);
                        if (e->text().isEmpty())
                            ok = true;
                        if (!ok)
                            throw Failure("数值格式不正确 · " + key);
                        next[key] = value;
                    } else
                        next[key] = e->text();
                } else if (auto e = qobject_cast<QPlainTextEdit *>(it.value()))
                    next[key] = e->toPlainText();
                else if (auto e = qobject_cast<QComboBox *>(it.value()))
                    next[key] = e->currentData().toString();
                else if (auto e = qobject_cast<QListWidget *>(it.value())) {
                    Array ids;
                    for (const auto &item : e->selectedItems())
                        ids.append(item->data(Qt::UserRole).toString());
                    next[key] = ids;
                }
            }
            Array items;
            bool replaced = false;
            for (const auto &v : project_[collection].toArray()) {
                if (v.toObject()["id"] == next["id"]) {
                    items.append(next);
                    replaced = true;
                } else
                    items.append(v);
            }
            if (!replaced)
                items.append(next);
            savePatch({{collection, items}}, "编辑阶段成果 · " + collection);
            dialog.accept();
        });
    });
    dialog.exec();
}
void Window::saveDeliveredFile(const QString &id) {
    const auto pid = s(project_, "id");
    const auto medium = store_.medium(id, pid);
    QFile source(store_.mediaPath(id, pid));
    const auto name = QFileInfo(s(medium, "name")).fileName();
    const auto path = QFileDialog::getSaveFileName(this, "另存文件", name);
    if (path.isEmpty() || QFileInfo(path) == QFileInfo(source.fileName())) return;
    QSaveFile target(path);
    if (!source.open(QIODevice::ReadOnly) || !target.open(QIODevice::WriteOnly))
        throw Failure("无法打开原件或写入所选位置");
    QByteArray chunk(256 * 1024, Qt::Uninitialized);
    while (true) {
        const auto count = source.read(chunk.data(), chunk.size());
        if (count == 0) break;
        if (count < 0 || target.write(chunk.constData(), count) != count)
            throw Failure("复制未完成，请检查文件和目标磁盘");
    }
    if (!target.commit()) throw Failure("无法保存副本，请检查目标文件是否被占用");
    statusBar()->showMessage("文件已保存", 4000);
}
void Window::reviewMedia(const QString &id, bool playOnOpen) {
    auto m = store_.medium(id, s(project_, "id"));
    const auto original = store_.localMediaPath(m);
    if (m["kind"] == "file") {
        QDialog dialog(this);
        dialog.setWindowTitle("文件详情");
        auto layout = new QVBoxLayout(&dialog);
        layout->addWidget(label(s(m, "name"), "sectionTitle"));
        layout->addWidget(label(QLocale().formattedDataSize(m["bytes"].toInteger()), "muted"));
        layout->addWidget(button("另存副本", [this, id] { saveDeliveredFile(id); }));
        dialog.exec();
        return;
    }
    if (m["kind"] == "document") {
        QDialog dialog(this);
        dialog.setWindowTitle(m["name"].toString());
        dialog.resize(820, 700);
        auto layout = new QVBoxLayout(&dialog);
        auto view = new QPlainTextEdit;
        view->setReadOnly(true);
        const auto source = store_.mediaPath(id, s(project_, "id"));
        auto document = Documents::read(source);
        view->setPlainText(document["readable"].toBool() ? document["text"].toString() : document["note"].toString());
        layout->addWidget(view);
        if (m["workspace_run"].isString()) {
            layout->addWidget(button("另存副本", [this, id] { saveDeliveredFile(id); }), 0, Qt::AlignRight);
        }
        dialog.exec();
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle("原始媒体 · " + s(m, "name"));
    const auto space = screen()->availableGeometry().size();
    dialog.resize(qMin(960, space.width() - 50), qMin(760, space.height() - 70));
    auto layout = new QVBoxLayout(&dialog);
    QMediaPlayer player;
    player.setObjectName("mediaReviewPlayer");
    player.setParent(&dialog);
    QAudioOutput output;
    player.setAudioOutput(&output);
    output.setVolume(1);
    if (m["kind"] == "image") {
        auto image = new OriginalImageView(QPixmap(original));
        layout->addWidget(image, 1);
        auto sizeControls = new QHBoxLayout;
        sizeControls->addWidget(button("适合窗口", [image] { image->setFit(true); }));
        auto actual = button("原始大小 · 100%", [image] { image->setFit(false); });
        actual->setObjectName("originalAssetImageSize");
        sizeControls->addWidget(actual);
        sizeControls->addStretch();
        layout->addLayout(sizeControls);
    } else {
        auto video = new QVideoWidget;
        video->setMinimumHeight(260);
        player.setVideoOutput(video);
        layout->addWidget(video);
        auto seek = new QSlider(Qt::Horizontal);
        seek->setObjectName("mediaReviewSeek");
        connect(&player, &QMediaPlayer::durationChanged, seek,
                [seek](qint64 d) { seek->setRange(0, int(d)); });
        connect(&player, &QMediaPlayer::positionChanged, seek, [seek](qint64 p) {
            QSignalBlocker blocker(seek);
            seek->setValue(int(p));
        });
        connect(seek, &QSlider::valueChanged, &player, &QMediaPlayer::setPosition);
        layout->addWidget(seek);
        auto controls = new QHBoxLayout;
        auto play = new QPushButton("播放");
        connect(&player, &QMediaPlayer::playbackStateChanged, play, [play](QMediaPlayer::PlaybackState state) {
            play->setText(state == QMediaPlayer::PlayingState ? "暂停" : "播放");
        });
        connect(play, &QPushButton::clicked, &dialog, [&] {
            if (player.playbackState() == QMediaPlayer::PlayingState)
                player.pause();
            else
                player.play();
        });
        controls->addWidget(play);
        auto time = new QLabel;
        connect(&player, &QMediaPlayer::positionChanged, time,
                [time](qint64 p) { time->setText(timecode(p / 1000.)); });
        controls->addWidget(time);
        layout->addLayout(controls);
        auto playbackError = label({}, "muted");
        playbackError->hide();
        layout->addWidget(playbackError);
        connect(&player, &QMediaPlayer::errorOccurred, playbackError, [playbackError] {
            playbackError->setText("系统播放器未能打开这份文件。可另存原文件，或展开制作审查检查解码。");
            playbackError->show();
        });
        player.setSource(QUrl::fromLocalFile(original));
        if (playOnOpen) player.play();
    }
    auto actions = new QHBoxLayout;
    QStringList metadata;
    if (m["width"].toInt() > 0 && m["height"].toInt() > 0)
        metadata << QString("%1 × %2").arg(m["width"].toInt()).arg(m["height"].toInt());
    if (m["duration"].toDouble() > 0) metadata << QString("%1 秒").arg(m["duration"].toDouble(), 0, 'f', 2);
    metadata << QLocale().formattedDataSize(QFileInfo(original).size());
    actions->addWidget(label(metadata.join("  ·  "), "muted"));
    actions->addStretch();
    auto download = button("另存原文件", [this, id] { saveDeliveredFile(id); });
    download->setObjectName("mediaSaveOriginal");
    actions->addWidget(download);
    auto reviewToggle = new QPushButton("制作审查");
    reviewToggle->setObjectName("mediaReviewToggle");
    reviewToggle->setCheckable(true);
    actions->addWidget(reviewToggle);
    layout->addLayout(actions);
    const auto reviewState = Store::reviewState(project_, m);
    const QMap<QString, QString> stateNames{{"passed", "通过"}, {"failed", "需返修"},
        {"unverified", "待核验"}, {"stale", "版本已变更"}};
    const QMap<QString, QString> dimensionNames{{"technical", "技术"}, {"visual", "画面与构图"},
        {"motion", "运动与接触"}, {"normal_speed", "原速"}, {"listening", "听检"}, {"adoption", "采用"}};
    QStringList summary;
    const auto dimensions = reviewState["dimensions"].toObject();
    for (const auto &dimension : {"technical", "visual", "motion", "normal_speed", "listening", "adoption"}) {
        if (!dimensions.contains(dimension)) continue;
        const auto status = dimensions[dimension].toObject()["status"].toString();
        summary.append(dimensionNames.value(dimension) + " · " + stateNames.value(status, "待核验"));
    }
    auto reviewSummary = label(summary.join("    "), "muted");
    reviewSummary->setObjectName("mediaReviewSummary");
    reviewSummary->setWordWrap(true);
    layout->addWidget(reviewSummary);
    auto form = new QFormLayout;
    auto kind = new QComboBox;
    kind->setObjectName("mediaReviewKind");
    for (const auto &pair : QList<QPair<QString, QString>>{{"technical", "技术检查"},
                                                           {"visual", "画面内容"},
                                                           {"motion", "运动与接触"},
                                                           {"normal_speed", "原速观看"},
                                                           {"listening", "实际听检"},
                                                           {"adoption", "采用确认"}})
        kind->addItem(pair.second, pair.first);
    auto state = new QComboBox;
    state->setObjectName("mediaReviewState");
    state->addItem("待核验", "unverified");
    state->addItem("通过", "passed");
    state->addItem("需返修", "failed");
    auto evidence = new QPlainTextEdit;
    evidence->setObjectName("mediaReviewEvidence");
    auto repair = new QPlainTextEdit;
    auto time = new QLineEdit;
    time->setObjectName("mediaReviewTimecode");
    time->setPlaceholderText("填写实际观察区间");
    auto method = new QComboBox;
    method->setObjectName("mediaReviewMethod");
    for (const auto &pair : QList<QPair<QString, QString>>{{"manual", "实际检查记录"},
        {"image_or_frame_samples", "图片或抽帧观察"}, {"continuous_frames", "连续帧检查"},
        {"normal_speed", "原速播放"}, {"listening", "实际试听"}})
        method->addItem(pair.second, pair.first);
    auto source = new QLineEdit(m["source_url"].toString());
    evidence->setMaximumHeight(90);
    repair->setMaximumHeight(75);
    form->addRow("审查维度", kind);
    form->addRow("结论", state);
    form->addRow("时码 / 区间", time);
    form->addRow("观察方式", method);
    form->addRow("实际观察依据", evidence);
    form->addRow("返修目标", repair);
    form->addRow("公网来源 URL", source);
    auto formPanel = new QWidget;
    formPanel->setLayout(form);
    auto formScroll = new QScrollArea;
    formScroll->setFrameShape(QFrame::NoFrame);
    formScroll->setWidgetResizable(true);
    formScroll->setMinimumHeight(180);
    formScroll->setMaximumHeight(360);
    formScroll->setWidget(formPanel);
    layout->addWidget(formScroll);
    formScroll->hide();
    connect(reviewToggle, &QPushButton::toggled, formScroll, &QWidget::setVisible);
    auto loadDimension = [&] {
        const auto dimension = kind->currentData().toString();
        const auto previous = Store::latestReview(project_, dimension, id);
        state->setCurrentIndex(qMax(0, state->findData(previous["status"].toString())));
        evidence->setPlainText(previous["evidence"].toString());
        repair->setPlainText(previous["repair"].toString());
        time->setText(previous["timecode"].toString());
        method->setCurrentIndex(qMax(0, method->findData(previous["method"].toString("manual"))));
        QString hint = "记录实际可见位置、结果与未观察范围";
        if (dimension == "visual") hint = "核对身份、有效画幅、脸手道具占比、视线遮挡及本镜职责";
        if (dimension == "motion") hint = "核对动作入点、身体侧别、接触顺序、受力、路径与状态接续";
        if (dimension == "listening") hint = "记录实际听到的台词、发声者、声音关系和音画同步";
        evidence->setPlaceholderText(hint);
    };
    connect(kind, &QComboBox::currentIndexChanged, &dialog, loadDimension);
    loadDimension();
    auto controls = new QHBoxLayout;
    auto inspect = button("解码与画幅检查", [this, id] {
        store_.enqueue(s(project_, "id"), "inspect", {{"media_id", id}});
        statusBar()->showMessage("已加入解码与画幅检查队列", 5000);
    });
    inspect->setObjectName("mediaReviewInspect");
    inspect->hide();
    connect(reviewToggle, &QPushButton::toggled, inspect, &QWidget::setVisible);
    controls->addWidget(inspect);
    auto save = new QPushButton("保存审查记录");
    save->setObjectName("mediaReviewSave");
    save->hide();
    connect(reviewToggle, &QPushButton::toggled, save, &QWidget::setVisible);
    controls->addWidget(save);
    layout->addLayout(controls);
    connect(save, &QPushButton::clicked, &dialog, [&] {
        guard([&] {
            auto reviews = project_["reviews"].toArray();
            reviews.append(Object{{"id", uid("review")},
                                  {"media_id", id},
                                  {"kind", kind->currentData().toString()},
                                  {"media_sha256", m["sha256"]},
                                  {"method", method->currentData().toString()},
                                  {"status", state->currentData().toString()},
                                  {"evidence", evidence->toPlainText()},
                                  {"repair", repair->toPlainText()},
                                  {"timecode", time->text()}});
            store_.setMediaSource(id, s(project_, "id"), source->text().trimmed());
            savePatch({{"reviews", reviews}}, "记录实际媒体审查");
            dialog.accept();
        });
    });
    dialog.exec();
    player.stop();
}
void Window::importMedia(bool attachment) {
    if (dirty_)
        throw Failure("请先保存当前表单");
    auto files = QFileDialog::getOpenFileNames(
        this, attachment ? "添加项目文件" : "导入真实素材", {},
        attachment
            ? "所有文件 (*)"
            : "媒体 (*.png *.jpg *.jpeg *.webp *.mp4 *.mov *.mkv *.webm *.mp3 *.wav *.m4a *.ogg *.flac)");
    importFiles(files, attachment);
}
void Window::importFiles(const QStringList &files, bool attachment) {
    if (files.isEmpty())
        return;
    if (project_.isEmpty())
        throw Failure("请先创建或打开项目，再添加附件");
    auto job = store_.enqueue(s(project_, "id"), "import-media",
                              {{"files", QJsonArray::fromStringList(files)}, {"attachment", attachment}});
    if (attachment) {
        auto id = s(job, "id"), pid = s(project_, "id");
        pendingAttachments_[id] = {pid, files};
        renderAttachments();
        auto timer = new QTimer(this);
        timer->setInterval(500);
        connect(timer, &QTimer::timeout, this, [this, timer, id, pid] {
            guard([&] {
                auto job = store_.job(id);
                if (job["status"] == "succeeded") {
                    const auto result = job["result"].toObject();
                    pendingAttachments_.remove(id);
                    if (pid == s(project_, "id")) {
                        for (const auto &v : result["media"].toArray())
                            attachments_.append(v.toObject()["id"]);
                        renderAttachments();
                    } else {
                        for (const auto &value : job["result"].toObject()["media"].toArray())
                            drafts_[pid].second.append(value.toObject()["id"]);
                    }
                    timer->stop();
                    timer->deleteLater();
                    QStringList errors;
                    for (auto error : result["errors"].toArray())
                        errors << error.toObject()["name"].toString() + " · " + error.toObject()["message"].toString();
                    statusBar()->showMessage(errors.isEmpty() ? "附件已就绪，可随消息发送" : errors.join("\n"), 12000);
                } else if (QStringList{"failed", "cancelled"}.contains(s(job, "status"))) {
                    pendingAttachments_.remove(id);
                    renderAttachments();
                    timer->stop();
                    timer->deleteLater();
                    statusBar()->showMessage(job["error"].toString(), 12000);
                }
            });
        });
        timer->start();
    }
    statusBar()->showMessage("附件正在后台读取…", 7000);
}
void Window::renderEdit() {
    contentLayout_->addWidget(
        row({button("＋ 画面 / 声音 / 字幕", [this] { editObject("timeline"); }),
             button("导入 SRT",
                    [this] {
                        auto file = QFileDialog::getOpenFileName(this, "导入 SRT 字幕", {}, "字幕 (*.srt)");
                        if (file.isEmpty())
                            return;
                        auto bytes = readBytes(file);
                        if (bytes.size() > 300000)
                            throw Failure("字幕文件需小于 300 KB");
                        auto text = QString::fromUtf8(bytes).replace("\r\n", "\n");
                        QRegularExpression pattern(
                            "(?:^|\\n)(?:\\d+\\n)?(\\d{2}):(\\d{2}):(\\d{2})[,.](\\d{3})\\s*-->\\s*(\\d{2}):("
                            "\\d{2}):(\\d{2})[,.](\\d{3})[^\\n]*\\n([\\s\\S]*?)(?=\\n\\n|$)");
                        auto matches = pattern.globalMatch(text);
                        auto timeline = project_["timeline"].toArray();
                        int count = 0;
                        while (matches.hasNext()) {
                            auto m = matches.next();
                            auto seconds = [&](int offset) {
                                return m.captured(offset).toDouble() * 3600 +
                                       m.captured(offset + 1).toDouble() * 60 +
                                       m.captured(offset + 2).toDouble() +
                                       m.captured(offset + 3).toDouble() / 1000;
                            };
                            double start = seconds(1), end = seconds(5);
                            if (end <= start)
                                throw Failure("字幕结束时间需晚于开始时间");
                            timeline.append(Object{{"id", uid("subtitle")},
                                                   {"title", "字幕"},
                                                   {"track", "subtitle"},
                                                   {"text", m.captured(9).trimmed()},
                                                   {"start", start},
                                                   {"in", 0},
                                                   {"out", end - start},
                                                   {"volume", 1}});
                            ++count;
                        }
                        if (!count)
                            throw Failure("未找到有效 SRT 字幕");
                        savePatch({{"timeline", timeline}}, "导入 SRT 字幕");
                    }),
             button("组接粗剪",
                    [this] {
                        store_.assembleCut(s(project_, "id"));
                        refresh(true);
                    }),
             button("撤销", [this] { undo(); }), button("重做", [this] { redo(); }),
             button(
                 "导出审看版",
                 [this] {
                     store_.enqueue(s(project_, "id"), "export", {{"snapshot", project_}, {"final", false}});
                     showStage(5);
                 },
                 true)}));
    auto viewer = new QWidget;
    viewer->setMinimumHeight(240);
    viewer->setMaximumHeight(410);
    viewer->setStyleSheet("background:#0F1014;border-radius:4px;");
    auto layers = new QStackedLayout(viewer);
    layers->setStackingMode(QStackedLayout::StackAll);
    video_ = new QVideoWidget;
    video_->setMinimumHeight(240);
    image_ = new QLabel;
    image_->setAlignment(Qt::AlignCenter);
    image_->setStyleSheet("background:#0F1014;color:#A7AAB5;");
    image_->setText("选择片段或移动播放头");
    subtitle_ = new QLabel;
    subtitle_->setAlignment(Qt::AlignHCenter | Qt::AlignBottom);
    subtitle_->setStyleSheet("background:transparent;color:white;font-size:21px;padding:20px;");
    subtitle_->setWordWrap(true);
    subtitle_->setAttribute(Qt::WA_TransparentForMouseEvents);
    layers->addWidget(video_);
    layers->addWidget(image_);
    layers->addWidget(subtitle_);
    contentLayout_->addWidget(viewer);
    if (!player_) {
        player_ = new QMediaPlayer(this);
        audioOutput_ = new QAudioOutput(this);
        player_->setAudioOutput(audioOutput_);
        connect(player_, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus state) {
            if (state == QMediaPlayer::LoadedMedia && stage_ == 4)
                syncPreview();
        });
        connect(player_, &QMediaPlayer::errorOccurred, this,
                [this](QMediaPlayer::Error, const QString &message) {
                    statusBar()->showMessage("媒体预览 · " + message, 10000);
                });
    }
    player_->setVideoOutput(video_);
    auto transport = new QHBoxLayout;
    transport->addWidget(button("播放 / 暂停", [this] {
        if (playing_)
            stopPlayback();
        else {
            if (clock_ >= duration(project_))
                clock_ = 0;
            playing_ = true;
            playStart_ = clock_;
            playElapsed_.start();
            playTimer_.setTimerType(Qt::PreciseTimer);
            playTimer_.start(qMax(7, qRound(1000 / qBound(60., screen()->refreshRate(), 144.))));
            syncPreview();
        }
    }));
    transport->addWidget(button("← 一帧", [this] {
        stopPlayback();
        clock_ = qMax(0., clock_ - 1. / project_["spec"].toObject()["fps"].toDouble(24));
        syncPreview();
    }));
    transport->addWidget(button("一帧 →", [this] {
        stopPlayback();
        clock_ = qMin(duration(project_), clock_ + 1. / project_["spec"].toObject()["fps"].toDouble(24));
        syncPreview();
    }));
    seek_ = new QSlider(Qt::Horizontal);
    seek_->setAccessibleName("时间轴播放头");
    seek_->setRange(0, qMax(1, int(duration(project_) * 1000)));
    transport->addWidget(seek_, 1);
    playClock_ = label("", "status");
    transport->addWidget(playClock_);
    contentLayout_->addLayout(transport);
    connect(seek_, &QSlider::valueChanged, this, [this](int position) {
        stopPlayback();
        clock_ = position / 1000.;
        syncPreview();
    });
    playTimer_.disconnect(this);
    connect(&playTimer_, &QTimer::timeout, this, [this] {
        clock_ = qMin(duration(project_), playStart_ + playElapsed_.elapsed() / 1000.);
        syncPreview();
        if (clock_ >= duration(project_))
            stopPlayback();
    });
    auto tools = new QHBoxLayout;
    tools->addWidget(button("在播放头分割", [this] { splitClip(); }));
    tools->addWidget(button("编辑选中片段", [this] {
        auto clip = findRecord(project_["timeline"].toArray(), selectedClip_);
        if (clip.isEmpty())
            throw Failure("先选择时间轴片段");
        editObject("timeline", clip);
    }));
    tools->addWidget(button("带入对话", [this] {
        const auto clip = findRecord(project_["timeline"].toArray(), selectedClip_);
        if (clip.isEmpty()) { statusBar()->showMessage("先在时间轴选中要讨论的片段。", 5000); return; }
        referToDirector("timeline", clip);
    }));
    tools->addWidget(button("移除选中片段", [this] {
        if (selectedClip_.isEmpty())
            throw Failure("先选择片段");
        Array clips;
        for (const auto &v : project_["timeline"].toArray())
            if (v.toObject()["id"] != selectedClip_)
                clips.append(v);
        savePatch({{"timeline", clips}}, "移除剪辑采用片段");
        selectedClip_.clear();
    }));
    tools->addStretch();
    tools->addWidget(label("时间轴缩放", "muted"));
    auto zoom = new QSlider(Qt::Horizontal);
    zoom->setRange(12, 120);
    zoom->setValue(40);
    zoom->setFixedWidth(120);
    tools->addWidget(zoom);
    contentLayout_->addLayout(tools);
    auto scroll = new QScrollArea;
    scroll->setWidgetResizable(false);
    scroll->setMinimumHeight(340);
    timeline_ = new Timeline;
    timeline_->setProject(project_);
    timeline_->resize(timeline_->minimumWidth(), 324);
    scroll->setWidget(timeline_);
    contentLayout_->addWidget(scroll);
    connect(zoom, &QSlider::valueChanged, timeline_, [this](int value) {
        timeline_->setScale(value);
        timeline_->resize(timeline_->minimumWidth(), 324);
    });
    connect(timeline_, &Timeline::selected, this, [this](const QString &id, double clock) {
        selectedClip_ = id;
        clock_ = clock;
        stopPlayback();
        syncPreview();
    });
    connect(timeline_, &Timeline::seek, this, [this](double clock) {
        clock_ = qMin(clock, duration(project_));
        stopPlayback();
        syncPreview();
    });
    connect(timeline_, &Timeline::moved, this, [this](const QString &id, double seconds) {
        guard([&] {
            auto clips = project_["timeline"].toArray();
            Array next;
            for (const auto &v : clips) {
                auto c = v.toObject();
                if (c["id"] == id)
                    c["start"] = seconds;
                next.append(c);
            }
            savePatch({{"timeline", next}}, "移动剪辑片段");
        });
    });
    syncPreview();
}
void Window::stopPlayback() {
    playing_ = false;
    playTimer_.stop();
    if (player_)
        player_->pause();
    for (auto player : soundPlayers_)
        player->pause();
}
void Window::syncPreview() {
    if (stage_ != 4 || !video_ || !player_)
        return;
    Object active;
    for (const auto &v : project_["timeline"].toArray()) {
        auto c = v.toObject();
        double start = c["start"].toDouble();
        if (c["track"] == "video" && clock_ >= start &&
            clock_ < start + c["out"].toDouble() - c["in"].toDouble()) {
            active = c;
            break;
        }
    }
    auto volume = [this](const Object &c) {
        double local = clock_ - c["start"].toDouble(), length = c["out"].toDouble() - c["in"].toDouble(),
               gain = c["volume"].toDouble(1), fadeIn = c["fadeIn"].toDouble(),
               fadeOut = c["fadeOut"].toDouble();
        if (fadeIn > 0)
            gain *= qBound(0., local / fadeIn, 1.);
        if (fadeOut > 0)
            gain *= qBound(0., (length - local) / fadeOut, 1.);
        return gain;
    };
    if (active.isEmpty()) {
        video_->hide();
        image_->show();
        image_->setPixmap({});
        image_->setText("选择片段或移动播放头");
        previewImageKey_.clear();
        player_->pause();
    } else {
        auto mid = s(active, "media_id");
        if (mid != previewMediaId_) {
            previewMedium_ = store_.medium(mid, s(project_, "id"));
            previewPath_ = store_.mediaPath(mid, s(project_, "id"));
            previewMediaId_ = mid;
            previewImageKey_.clear();
        }
        const auto &m = previewMedium_;
        const auto &path = previewPath_;
        if (m["kind"] == "image") {
            video_->hide();
            player_->pause();
            image_->show();
            int width = qMax(300, scroll_->viewport()->width() - 32);
            auto key = mid + "/" + QString::number(width);
            if (key != previewImageKey_) {
                QPixmap pixmap(path);
                image_->setPixmap(pixmap.scaled(width, 340, Qt::KeepAspectRatio, Qt::SmoothTransformation));
                previewImageKey_ = key;
            }
        } else {
            image_->hide();
            video_->show();
            auto url = QUrl::fromLocalFile(path);
            auto desired = qRound64((active["in"].toDouble() + clock_ - active["start"].toDouble()) * 1000);
            if (player_->source() != url) {
                player_->setSource(url);
                player_->setPosition(desired);
            } else if (std::abs(player_->position() - desired) > (playing_ ? 180 : 0))
                player_->setPosition(desired);
            audioOutput_->setVolume(volume(active));
            if (playing_)
                player_->play();
            else
                player_->pause();
        }
    }
    for (const auto &v : project_["timeline"].toArray()) {
        auto c = v.toObject();
        auto track = s(c, "track");
        if (!QStringList{"dialogue", "music", "effects"}.contains(track))
            continue;
        auto id = s(c, "id");
        bool active = clock_ >= c["start"].toDouble() &&
                      clock_ < c["start"].toDouble() + c["out"].toDouble() - c["in"].toDouble();
        auto player = soundPlayers_.value(id);
        if (active && !player) {
            player = new QMediaPlayer(this);
            auto output = new QAudioOutput(this);
            player->setAudioOutput(output);
            player->setSource(QUrl::fromLocalFile(store_.mediaPath(s(c, "media_id"))));
            soundPlayers_[id] = player;
            soundOutputs_[id] = output;
        }
        if (!player)
            continue;
        if (active) {
            auto desired = qRound64((c["in"].toDouble() + clock_ - c["start"].toDouble()) * 1000);
            if (std::abs(player->position() - desired) > 180)
                player->setPosition(desired);
            soundOutputs_[id]->setVolume(volume(c));
            if (playing_)
                player->play();
            else
                player->pause();
        } else
            player->pause();
    }
    QStringList subtitles;
    for (const auto &v : project_["timeline"].toArray()) {
        auto c = v.toObject();
        if (c["track"] == "subtitle" && clock_ >= c["start"].toDouble() &&
            clock_ < c["start"].toDouble() + c["out"].toDouble() - c["in"].toDouble())
            subtitles << s(c, "text");
    }
    subtitle_->setText(subtitles.join('\n'));
    if (seek_) {
        QSignalBlocker blocker(seek_);
        seek_->setValue(int(clock_ * 1000));
    }
    if (playClock_)
        playClock_->setText(timecode(clock_, project_["spec"].toObject()["fps"].toInt(24)) + " / " +
                            timecode(duration(project_), project_["spec"].toObject()["fps"].toInt(24)));
    if (timeline_)
        timeline_->setClock(clock_);
}
void Window::splitClip() {
    auto clips = project_["timeline"].toArray();
    auto c = findRecord(clips, selectedClip_);
    if (c.isEmpty())
        throw Failure("先选择片段");
    double delta = clock_ - c["start"].toDouble(), length = c["out"].toDouble() - c["in"].toDouble();
    if (delta <= 0 || delta >= length)
        throw Failure("播放头需在片段内部");
    auto first = c, second = c;
    first["out"] = c["in"].toDouble() + delta;
    second["id"] = uid("clip");
    second["start"] = clock_;
    second["in"] = first["out"];
    first["fadeOut"] = 0;
    second["fadeIn"] = 0;
    first["fadeIn"] = qMin(first["fadeIn"].toDouble(), delta);
    second["fadeOut"] = qMin(second["fadeOut"].toDouble(), length - delta);
    Array next;
    for (const auto &v : clips)
        if (v.toObject()["id"] == c["id"]) {
            next.append(first);
            next.append(second);
        } else
            next.append(v);
    savePatch({{"timeline", next}}, "在播放头分割片段");
}
void Window::inspectClip(const QString &id) {
    auto c = findRecord(project_["timeline"].toArray(), id);
    if (!c.isEmpty())
        editObject("timeline", c);
}
void Window::undo() {
    if (undoVersions_.isEmpty())
        throw Failure("本次会话没有可撤销的编辑");
    auto target = undoVersions_.takeLast();
    redoVersions_ << project_["revision"].toInt();
    project_ = store_.restore(s(project_, "id"), project_["revision"].toInt(), target);
    dirty_ = false;
    refresh(true);
}
void Window::redo() {
    if (redoVersions_.isEmpty())
        throw Failure("没有可重做的编辑");
    auto target = redoVersions_.takeLast();
    undoVersions_ << project_["revision"].toInt();
    project_ = store_.restore(s(project_, "id"), project_["revision"].toInt(), target);
    dirty_ = false;
    refresh(true);
}
void Window::renderDelivery() {
    double duration = 0;
    for (const auto &value : project_["timeline"].toArray())
        duration = qMax(duration, value.toObject()["out"].toDouble());
    if (duration <= 0) duration = project_["spec"].toObject()["targetDuration"].toDouble();
    auto summary = label(QString("成片 %1 秒 · %2 个镜头 · %3 个剪辑片段")
                             .arg(duration, 0, 'f', 2)
                             .arg(project_["shots"].toArray().size())
                             .arg(project_["timeline"].toArray().size()),
                         "muted");
    summary->setStyleSheet("color:#8F93A0;font-size:12px;");
    contentLayout_->addWidget(summary);
    QListWidget *files = nullptr;
    for (const auto &value : store_.media(s(project_, "id"))) {
        const auto file = value.toObject();
        if (s(file, "workspace_run").isEmpty()) continue;
        if (!files) {
            auto panel = section("对话交付的文件");
            files = new QListWidget(panel);
            files->setObjectName("directorDeliveredFiles");
            files->setAccessibleName("对话交付的文件");
            auto layout = qobject_cast<QVBoxLayout *>(panel->layout());
            layout->addWidget(files);
            auto openFile = [this, files] {
                if (auto item = files->currentItem()) reviewMedia(item->data(Qt::UserRole).toString());
            };
            connect(files, &QListWidget::itemActivated, this, [this, openFile](QListWidgetItem *) { guard(openFile); });
            layout->addWidget(row({button("预览文件", openFile), button("另存副本", [this, files] {
                if (auto item = files->currentItem()) saveDeliveredFile(item->data(Qt::UserRole).toString());
            })}));
        }
        auto item = new QListWidgetItem(s(file, "name"), files);
        item->setData(Qt::UserRole, s(file, "id"));
    }
    if (files) files->setCurrentRow(0);
    contentLayout_->addWidget(row(
        {button(
             "导出审看版",
             [this] {
                 store_.enqueue(s(project_, "id"), "export", {{"snapshot", project_}, {"final", false}});
                 showStage(5);
             },
             true),
         button("导出定剪",
                [this] {
                    store_.enqueue(s(project_, "id"), "export", {{"snapshot", project_}, {"final", true}});
                    showStage(5);
                }),
         button("导出便携工程",
                [this] {
                    auto file = QFileDialog::getSaveFileName(
                        this, "导出导演工程", s(project_, "title") + ".zip", "导演工程 (*.zip)");
                    if (file.isEmpty())
                        return;
                    store_.exportPackage(s(project_, "id"), file);
                    statusBar()->showMessage("便携工程已保存", 10000);
                }),
         button("导入工程", [this] {
             if (!leaveEdits())
                 return;
             auto file = QFileDialog::getOpenFileName(this, "导入便携工程", {}, "导演工程 (*.zip)");
             if (file.isEmpty())
                 return;
             auto p = store_.importPackage(file);
             loadProject(s(p, "id"));
             showStage(0);
         })}));
    auto review = section("整场与整片审阅");
    auto l = qobject_cast<QVBoxLayout *>(review->layout());
    l->addWidget(label(
        "审看导出可以随时执行。定剪依据当前项目版本的技术、画面、运动、原速、听检、采用及整场整片记录。",
        "muted"));
    l->addWidget(button("记录整场 / 整片审阅", [this] {
        QDialog dialog(this);
        dialog.setWindowTitle("实际审阅记录");
        auto outer = new QVBoxLayout(&dialog);
        auto form = new QFormLayout;
        auto scope = new QComboBox;
        scope->addItem("整片", "episode");
        for (const auto &v : project_["scenes"].toArray()) {
            auto scene = v.toObject();
            scope->addItem("场次 · " + s(scene, "title"), s(scene, "id"));
        }
        auto state = new QComboBox;
        state->addItem("待核验", "unverified");
        state->addItem("通过", "passed");
        state->addItem("需返修", "failed");
        auto evidence = new QPlainTextEdit;
        form->addRow("审查范围", scope);
        form->addRow("结论", state);
        form->addRow("实际观察与听检依据", evidence);
        outer->addLayout(form);
        auto controls = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
        outer->addWidget(controls);
        connect(controls, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        connect(controls, &QDialogButtonBox::accepted, &dialog, [&] {
            guard([&] {
                auto target = scope->currentData().toString();
                auto reviews = project_["reviews"].toArray();
                reviews.append(Object{{"id", uid("review")},
                                      {"kind", target == "episode" ? "episode" : "scene"},
                                      {"target", target == "episode" ? "" : target},
                                      {"status", state->currentData().toString()},
                                      {"evidence", evidence->toPlainText()}});
                savePatch({{"reviews", reviews}}, "记录实际整场 / 整片审阅");
                dialog.accept();
            });
        });
        dialog.resize(680, 420);
        dialog.exec();
    }));
    auto exports = section("已完成导出");
    auto el = qobject_cast<QVBoxLayout *>(exports->layout());
    for (const auto &v : store_.jobs(s(project_, "id"))) {
        auto j = v.toObject();
        if (j["kind"] != "export" || j["status"] != "succeeded")
            continue;
        auto result = j["result"].toObject();
        el->addWidget(
            button(s(result, "video") + "   ·   " + s(result, "directory") + "   ↗", [this, result] {
                auto directory = store_.root() + "/exports/" + s(result, "directory");
                QDesktopServices::openUrl(QUrl::fromLocalFile(directory));
            }));
    }
    auto manifest = section("当前项目");
    auto ml = qobject_cast<QVBoxLayout *>(manifest->layout());
    ml->addWidget(label(QString("%1 个场次  ·  %2 个资产  ·  %3 个镜头  ·  %4 个剪辑片段")
                            .arg(project_["scenes"].toArray().size())
                            .arg(project_["assets"].toArray().size())
                            .arg(project_["shots"].toArray().size())
                            .arg(project_["timeline"].toArray().size())));
    ml->addWidget(button("打开项目数据目录 ↗",
                         [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(store_.root())); }));
}
void Window::history() {
    if (project_.isEmpty())
        return;
    if (!leaveEdits())
        return;
    QDialog dialog(this);
    dialog.setWindowTitle("项目版本历史");
    dialog.resize(800, 570);
    auto outer = new QVBoxLayout(&dialog);
    auto list = new QListWidget;
    for (const auto &v : store_.history(s(project_, "id"))) {
        auto item = v.toObject();
        auto date = QDateTime::fromMSecsSinceEpoch(qRound64(item["created"].toDouble() * 1000))
                        .toString("MM-dd hh:mm");
        auto entry = new QListWidgetItem(QString("REV %1   %2   %3")
                                             .arg(item["revision"].toInt(), 3, 10, QChar('0'))
                                             .arg(date, s(item, "note")),
                                         list);
        entry->setData(Qt::UserRole, item["revision"].toInt());
    }
    outer->addWidget(list);
    auto restore = new QPushButton("恢复选中版本");
    outer->addWidget(restore);
    connect(restore, &QPushButton::clicked, &dialog, [&] {
        if (!list->currentItem())
            return;
        guard([&] {
            project_ = store_.restore(s(project_, "id"), project_["revision"].toInt(),
                                      list->currentItem()->data(Qt::UserRole).toInt());
            dirty_ = false;
            dialog.accept();
            refresh(true);
        });
    });
    dialog.exec();
}
void Window::settings() {
    if(!Access::developerTools()){statusBar()->showMessage("此功能仅向开发环境或具备完整开发权限的账号开放",8000);return;}
#if !FBWX_DEVELOPER_BUILD
    QDialog dialog(this);
    dialog.setWindowTitle("本机导演");
    dialog.setMinimumWidth(480);
    auto *layout = new QFormLayout(&dialog);
    const auto previous = store_.setting("local-director");
    const auto session = store_.setting("canvas-session");
    auto *endpoint = new QLineEdit(previous["account_id"] == session["account_id"] ? previous["base_url"].toString() : QString{});
    endpoint->setPlaceholderText("HTTPS 模型服务地址");
    auto *credential = new QLineEdit;
    credential->setEchoMode(QLineEdit::Password);
    credential->setPlaceholderText("留空使用本账号已保存凭据");
    auto *bundle = new QLineEdit;
    bundle->setReadOnly(true);
    bundle->setPlaceholderText("留空使用已安装的授权资料包");
    auto *browse = new QPushButton("浏览");
    auto *files = new QHBoxLayout;
    files->setContentsMargins(0, 0, 0, 0);
    files->addWidget(bundle, 1);
    files->addWidget(browse);
    layout->addRow("模型", new QLabel("Claude Sonnet 5.5"));
    layout->addRow("模型地址", endpoint);
    layout->addRow("模型凭据", credential);
    layout->addRow("本机资料包", files);
    auto *media = new QPushButton("导入加密媒体配置…");
    layout->addRow("本机媒体工具", media);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addRow(buttons);
    connect(browse, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getOpenFileName(&dialog, "选取本机授权资料包", {}, "导演资料包 (*.pack)");
        if (!path.isEmpty()) bundle->setText(path);
    });
    connect(media, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getOpenFileName(&dialog, "选取加密媒体配置", {}, "导演资料包 (*.pack)");
        if (path.isEmpty()) return;
        guard([&] {
            const QFileInfo file(path);
            if (!file.isFile() || file.size() > 1024 * 1024) throw Failure("本机媒体配置文件无效");
            const auto sealed = readBytes(path);
            if (!sealed.startsWith("FBWX-DPAPI-1\n")) throw Failure("本机媒体配置必须是加密包");
            const auto pack = QJsonDocument::fromJson(Access::unprotect(sealed)).object();
            if (pack["format"] != "fbwx-local-director-media/1" ||
                pack["owner"] != store_.setting("canvas-session")["account_id"])
                throw Failure("本机媒体配置与当前账号不匹配");
            LocalDirectorMedia::configure(store_, pack["models"].toArray());
            statusBar()->showMessage("本机媒体工具配置已保存", 6000);
        });
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        guard([&] {
            LocalDirectorTurn::configure(store_, bundle->text().trimmed(), endpoint->text().trimmed(), credential->text().trimmed());
            credential->clear();
            refreshDirectorConfig();
            dialog.accept();
            statusBar()->showMessage("本机导演配置已保存", 6000);
        });
    });
    dialog.exec();
    return;
#else
    QDialog dialog(this);
    dialog.setWindowTitle("模型与制作工具");
    dialog.resize(850, 740);
    auto outer = new QVBoxLayout(&dialog);
    auto tabs = new QTabWidget;
    outer->addWidget(tabs);
    QMap<QString, QWidget *> edits;
    auto addField = [&](QFormLayout *form, const QString &key, const QString &title, const QString &value,
                        bool password = false) {
        auto edit = new QLineEdit(value);
        edit->setObjectName("settings-" + key);
        edit->setAccessibleName(title);
        if (password) {
            edit->setEchoMode(QLineEdit::Password);
            edit->setPlaceholderText("留空使用已保存的加密凭据");
        }
        edits[key] = edit;
        form->addRow(title, edit);
        return edit;
    };
    auto addCheck = [&](QFormLayout *form, const QString &key, const QString &title, bool value) {
        auto check = new QCheckBox(title);
        check->setChecked(value);
        edits[key] = check;
        form->addRow(check);
        return check;
    };
    auto llm = store_.setting("native-llm"), image = store_.setting("image-api"),
         wan = store_.setting("wan-api");
    auto lm = new QWidget;
    auto lf = new QFormLayout(lm);
    lf->setContentsMargins(20, 24, 20, 24);
    lf->setSpacing(16);
    auto managedChoice = addCheck(lf, "llm-managed", "使用托管 Claude 导演与独立审查", llm.value("provider") == "managed");
    addField(lf, "llm-base", "API 域名", llm["base_url"].toString("https://api.deepseek.com"));
    addField(lf, "llm-model", "导演模型 ID", llm["model"].toString("deepseek-flash"));
    addField(lf, "llm-key", "API 密钥", {}, true);
    auto directorNotice = label({}, "muted");
    auto updateDirectorNotice = [&, directorNotice, managedChoice] {
        const bool managed = managedChoice->isChecked();
        directorNotice->setText(managed
            ? "主导演与独立审查使用登录账号的托管 Claude，费用按 USD 实际用量记录。原生 C++ 执行工具，本机媒体配置独立保存。"
            : "对话通过本机原生 C++ 执行器调用已保存的直连模型。导演规则按阶段从当前安装版本读取。");
        for (const auto &key : {"llm-base", "llm-model", "llm-key"}) edits[key]->setEnabled(!managed);
    };
    connect(managedChoice, &QCheckBox::toggled, &dialog, updateDirectorNotice);
    updateDirectorNotice();
    lf->addRow(directorNotice);
    lf->addRow(button("测试已保存的模型连接", [this] {
        if (Engine::managedDirector(store_)) refreshDirectorConfig([this](Object config, QString error) {
            statusBar()->showMessage(error.isEmpty() ? config["model_label"].toString() + " · 托管导演已连接 · " + config["currency"].toString() : error, 12000);
        });
        else engine_.testConnection("deepseek");
    }));
    tabs->addTab(lm, "导演模型");
    auto im = new QWidget;
    auto imf = new QFormLayout(im);
    imf->setContentsMargins(20, 24, 20, 24);
    imf->setSpacing(15);
    auto rolePicker = [&](const QString &purpose) {
        auto picker = new QComboBox;
        picker->setObjectName("settings-image-role-" + purpose);
        picker->addItem("使用手动接口或本地工作流", "");
        for (auto value : engine_.canvasModels(store_)) {
            const auto model = value.toObject();
            if (model["output"] != "image")
                continue;
            auto name = model["name"].toString();
            if (model["price_cny"].isDouble())
                name += QString(" · ¥%1/张").arg(model["price_cny"].toDouble(), 0, 'f', 2);
            picker->addItem(name, model["id"].toString());
        }
        const auto selected = CanvasProviders::imageModel(store_, engine_.appRoot(), purpose);
        picker->setCurrentIndex(qMax(0, picker->findData(selected["id"].toString())));
        picker->setMinimumContentsLength(20);
        return picker;
    };
    auto assetModel = rolePicker("asset");
    auto storyboardModel = rolePicker("storyboard");
    imf->addRow("资产模型", assetModel);
    imf->addRow("简笔分镜模型", storyboardModel);
    imf->addRow(label("资产负责身份、服装、材质与状态；简笔分镜负责机位、站位、视线和动作关系。", "muted"));
    addCheck(imf, "image-enabled", "启用手动图像 API", image["enabled"].toBool());
    addField(imf, "image-base", "API 域名", image["base_url"].toString());
    addField(imf, "image-model", "图像模型 ID", image["model"].toString());
    addField(imf, "image-generation", "文生图路径",
             image["generation_path"].toString("/v1/images/generations"));
    addField(imf, "image-edit", "参考生图路径", image["edit_path"].toString("/v1/images/edits"));
    addField(imf, "image-size", "尺寸", image["size"].toString("auto"));
    addField(imf, "image-quality", "质量", image["quality"].toString("auto"));
    addField(imf, "image-key", "API 密钥", {}, true);
    imf->addRow(label("支持同步 Images API、参考图编辑及本机候选版本归档。", "muted"));
    auto imageScroll = new QScrollArea;
    imageScroll->setWidgetResizable(true);
    imageScroll->setWidget(im);
    tabs->addTab(imageScroll, "图像生成");
    auto wa = new QWidget;
    auto wf = new QFormLayout(wa);
    wf->setContentsMargins(20, 24, 20, 24);
    wf->setSpacing(15);
    addCheck(wf, "wan-enabled", "启用 Wan3 视频 API", wan["enabled"].toBool());
    addField(wf, "wan-base", "API 域名", wan["base_url"].toString(""));
    addField(wf, "wan-model", "视频模型 ID", wan["model"].toString("wan3.0"));
    auto mode = new QComboBox;
    mode->addItem("参考生视频", "r2v");
    mode->addItem("首帧生视频", "i2v");
    mode->addItem("文生视频", "t2v");
    mode->setCurrentIndex(qMax(0, mode->findData(wan["mode"].toString("r2v"))));
    edits["wan-mode"] = mode;
    wf->addRow("生成模式", mode);
    auto resolution = new QComboBox;
    resolution->addItems({"480p", "720p", "1080p"});
    resolution->setCurrentText(wan["resolution"].toString("720p"));
    edits["wan-resolution"] = resolution;
    wf->addRow("分辨率", resolution);
    auto ratio = new QComboBox;
    ratio->addItems({"16:9", "9:16", "1:1", "4:3", "3:4", "adaptive"});
    ratio->setCurrentText(wan["aspect_ratio"].toString("16:9"));
    edits["wan-ratio"] = ratio;
    wf->addRow("画幅", ratio);
    addCheck(wf, "wan-audio", "生成声音", wan["generate_audio"].toBool(true));
    addField(wf, "wan-key", "API 密钥", {}, true);
    wf->addRow(label("生成请求先应用官方 wan3-pe 0.2.0。提交后保存远端任务号，再查询、下载并归档实际视频。",
                     "muted"));
    tabs->addTab(wa, "Wan3 视频");
    auto local = new QWidget;
    auto localLayout = new QVBoxLayout(local);
    localLayout->addWidget(label("本地 ComfyUI 工作流", "sectionTitle"));
    auto purpose = new QComboBox;
    purpose->addItem("视频", "video");
    purpose->addItem("主资产图", "asset");
    purpose->addItem("几何分镜", "storyboard");
    localLayout->addWidget(purpose);
    auto graph = new QPlainTextEdit;
    graph->setFont(QFont("Consolas", 10));
    localLayout->addWidget(graph);
    auto loadProfile = [&] {
        auto kind = purpose->currentData().toString();
        auto config = store_.setting(kind == "video" ? "generation" : "generation-" + kind);
        graph->setPlainText(QString::fromUtf8(
            json(config.isEmpty()
                     ? Object{{"base_url", "http://127.0.0.1:8188"},
                              {"workflow", Object{}},
                              {"bindings",
                               Object{{"prompt", Array{}}, {"duration", Array{}}, {"references", Array{}}}}}
                     : config,
                 true)));
    };
    loadProfile();
    connect(purpose, &QComboBox::activated, &dialog, [&] { loadProfile(); });
    localLayout->addWidget(button("保存当前用途工作流", [&] {
        auto doc = QJsonDocument::fromJson(graph->toPlainText().toUtf8());
        if (!doc.isObject())
            throw Failure("工作流配置需为 JSON 对象");
        auto config = doc.object();
        auto url = QUrl(config["base_url"].toString());
        if (url.scheme() != "http" || !QStringList{"127.0.0.1", "localhost"}.contains(url.host()) ||
            !url.userInfo().isEmpty() || config["workflow"].toObject().isEmpty())
            throw Failure("请填写本地 ComfyUI 地址、API 工作流和字段绑定");
        auto kind = purpose->currentData().toString();
        store_.setSetting(kind == "video" ? "generation" : "generation-" + kind, config);
        statusBar()->showMessage("本地工作流已保存", 8000);
    }));
    tabs->addTab(local, "本地工作流");
    auto rules = new QWidget;
    auto rl = new QVBoxLayout(rules);
    rl->addWidget(label("通用导演系统 " + rules_.version(), "sectionTitle"));
    rl->addWidget(label(rules_.root(), "muted"));
    auto ruleBrowser = new QPlainTextEdit;
    ruleBrowser->setReadOnly(true);
    ruleBrowser->setPlainText(Access::publicText(rules_.read("P0A",0,"SKILL.md")["content"].toString()));
    rl->addWidget(ruleBrowser);
    rl->addWidget(label("模型专项已整合到通用导演系统，按项目的制作模型在设计与执行阶段载入。", "muted"));
    tabs->addTab(rules, "导演技能");
    auto controls = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    controls->button(QDialogButtonBox::Save)->setText("保存设置");
    controls->button(QDialogButtonBox::Cancel)->setText("关闭");
    outer->addWidget(controls);
    connect(controls, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(controls, &QDialogButtonBox::accepted, &dialog, [&] {
        guard([&] {
            auto text = [&](const QString &key) {
                return qobject_cast<QLineEdit *>(edits[key])->text().trimmed();
            };
            auto checked = [&](const QString &key) {
                return qobject_cast<QCheckBox *>(edits[key])->isChecked();
            };
            auto domain = [&](const QString &value) {
                QUrl u(value);
                if (u.scheme() != "https" || u.host().isEmpty() || !u.userInfo().isEmpty() || u.hasQuery() ||
                    u.hasFragment() || (u.path() != "" && u.path() != "/"))
                    throw Failure("API 域名需为 HTTPS 地址，不含路径、密钥或查询参数");
                return value;
            };
            auto nextLlm = llm;
            nextLlm["base_url"] = domain(text("llm-base"));
            nextLlm["model"] = text("llm-model");
            nextLlm["provider"] = checked("llm-managed") ? "managed" : "direct";
            Object nextImage{
                {"enabled", checked("image-enabled")}, {"base_url", text("image-base")},
                {"model", text("image-model")},        {"generation_path", text("image-generation")},
                {"edit_path", text("image-edit")},     {"size", text("image-size")},
                {"quality", text("image-quality")}};
            if (checked("image-enabled")) {
                domain(text("image-base"));
                if (text("image-model").isEmpty())
                    throw Failure("请填写图像服务的模型 ID");
            }
            Object nextWan{{"enabled", checked("wan-enabled")},
                           {"base_url", domain(text("wan-base"))},
                           {"model", text("wan-model")},
                           {"mode", mode->currentData().toString()},
                           {"resolution", resolution->currentText()},
                           {"aspect_ratio", ratio->currentText()},
                           {"generate_audio", checked("wan-audio")}};
            for (const auto &kind : QStringList{"deepseek", "image", "wan"}) {
                auto key = text(kind == "deepseek" ? "llm-key" : kind + "-key");
                if (!key.isEmpty())
                    encryptCredential(appRoot_ + "/local-config/" + kind + ".dpapi", key.toUtf8());
            }
            store_.setSetting("native-llm", nextLlm);
            store_.setSetting("image-api", nextImage);
            store_.setSetting("image-routing", {{"asset", assetModel->currentData().toString()},
                                               {"storyboard", storyboardModel->currentData().toString()}});
            store_.setSetting("wan-api", nextWan);
            directorConfig_ = {};
            confirmedDirectorLabel_.clear();
            ++directorConfigRequest_;
            const bool managed = Engine::managedDirector(store_);
            modelPicker_->clear();
            modelPicker_->addItem(managed ? QString("导演未连接") : text("llm-model"));
            modelPicker_->lineEdit()->setReadOnly(managed);
            modelPicker_->setFocusPolicy(managed ? Qt::NoFocus : Qt::StrongFocus);
            if (managed && cloud_->signedIn()) refreshDirectorConfig();
            dialog.accept();
            statusBar()->showMessage("模型与工具设置已保存", 8000);
        });
    });
    dialog.exec();
#endif
}
