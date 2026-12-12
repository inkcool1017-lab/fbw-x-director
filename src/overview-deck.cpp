#include "overview-deck.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace {
QLabel *plain(const QString &text, const char *name) {
    auto *label = new QLabel(text);
    label->setObjectName(QString::fromLatin1(name));
    label->setTextFormat(Qt::PlainText);
    return label;
}
}

namespace ProductionOverview {
SceneDeck::SceneDeck(EditShot editShot, ReadImage readImage, QWidget *parent)
    : QWidget(parent), editShot_(std::move(editShot)), readImage_(std::move(readImage)),
      title_(plain({}, "sceneDeckTitle")), summary_(plain({}, "sceneDeckSummary")), filmstrip_(new QScrollArea) {
    setObjectName("sceneDeck");
    setAttribute(Qt::WA_StyledBackground);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setStyleSheet(R"(
        QWidget#sceneDeck { background:#171A21; border:1px solid #2A2E38; border-radius:13px; }
        QLabel#sceneDeckTitle { color:#EDECE8; font-size:26px; font-weight:600; }
        QLabel#sceneDeckSummary { color:#8F93A0; font-size:13px; }
        QLabel#shotDeckNotes { color:#8F93A0; font-size:13px; }
        QLabel#shotDeckTitle { color:#EDECE8; font-size:14px; font-weight:600; }
        QLabel#shotDeckDuration { color:#8F93A0; font-size:12px; }
        QWidget#shotDeckRack { background:#171A21; }
        QWidget#shotDeckCard { background:#1E2129; border-radius:8px; border:1px solid #2A2E38; }
        QPushButton#shotDeckEdit { color:#E8E7E3; padding:6px 9px; text-align:left; border:1px solid #2A2E38; border-radius:5px; }
        QPushButton#shotDeckEdit:hover, QPushButton#shotDeckEdit:focus { background:#241F38; border-color:#8C6BFF; outline:0; }
        QScrollArea { background:transparent; border:0; }
        QScrollBar:horizontal { background:#171A21; height:6px; }
        QScrollBar::handle:horizontal { background:#8C6BFF; border-radius:3px; min-width:28px; }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width:0; }
    )");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 16, 20, 12);
    layout->setSpacing(10);
    auto *heading = new QHBoxLayout;
    title_->setWordWrap(true);
    heading->addWidget(title_, 1);
    heading->addWidget(summary_, 0, Qt::AlignVCenter);
    layout->addLayout(heading);
    filmstrip_->setAccessibleName("当前场次文字镜头");
    filmstrip_->setWidgetResizable(true);
    filmstrip_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    filmstrip_->setFrameShape(QFrame::NoFrame);
    filmstrip_->viewport()->setAutoFillBackground(false);
    layout->addWidget(filmstrip_);
}

void SceneDeck::setScene(const Scene *scene, const Array &shots) {
    Array visible;
    if (scene) for (const auto &value : shots) {
        if (value.toObject()["scene_id"].toString() == scene->id) visible.append(value);
    }
    const Object key{{"scene", scene ? scene->id : QString{}},
        {"title", scene ? scene->title : QString{}}, {"shots", visible}};
    if (key == sceneKey_) return;
    sceneKey_ = key;
    title_->setText(scene ? scene->title : "当前筛选没有场次");
    summary_->setText(scene ? QString("%1 个镜头").arg(visible.size()) : QString{});
    auto *rack = new QWidget;
    rack->setObjectName("shotDeckRack");
    auto *cards = new QHBoxLayout(rack);
    cards->setContentsMargins(0, 0, 0, 2);
    cards->setSpacing(10);
    if (visible.isEmpty()) {
        cards->addWidget(plain(scene ? "本场尚未建立文字分镜" : "可取消「只看待办」查看全部场次", "shotDeckNotes"));
        filmstrip_->setFixedHeight(38);
    } else {
        filmstrip_->setFixedHeight(180);
        for (const auto &value : visible) {
            const auto shot = value.toObject();
            auto *card = new QWidget;
            card->setObjectName("shotDeckCard");
            card->setAttribute(Qt::WA_StyledBackground);
            card->setFixedWidth(186);
            auto *body = new QVBoxLayout(card);
            body->setContentsMargins(11, 9, 11, 9);
            body->setSpacing(5);
            auto *thumbnail = plain({}, "shotDeckNotes");
            thumbnail->setFixedHeight(66);
            const auto imageId = shot["storyboard"].toString();
            const auto image = !imageId.isEmpty() && readImage_ ? readImage_(imageId, QSize(158, 66)) : QImage{};
            if (!image.isNull()) {
                thumbnail->setAlignment(Qt::AlignCenter);
                thumbnail->setPixmap(QPixmap::fromImage(image));
            } else {
                auto note = shot["intent"].toString().simplified();
                if (note.isEmpty()) note = shot["action"].toString().simplified();
                thumbnail->setText(note.size() > 38 ? note.left(38) + "…" : note);
                thumbnail->setToolTip(note.toHtmlEscaped());
                thumbnail->setWordWrap(true);
                thumbnail->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
            }
            body->addWidget(thumbnail);
            auto title = shot["title"].toString().simplified();
            if (title.isEmpty()) title = "未命名镜头";
            auto *shotTitle = plain(title.size() > 12 ? title.left(12) + "…" : title, "shotDeckTitle");
            shotTitle->setToolTip(title.toHtmlEscaped());
            shotTitle->setMinimumWidth(0);
            body->addWidget(shotTitle);
            const auto seconds = shot["duration"].toDouble();
            body->addWidget(plain(seconds > 0 ? QString("%1 秒").arg(seconds, 0, 'g', 4) : "时长待定", "shotDeckDuration"));
            auto *edit = new QPushButton("编辑导演卡  ↗");
            edit->setObjectName("shotDeckEdit");
            edit->setAccessibleName("编辑镜头：" + title);
            edit->setEnabled(bool(editShot_));
            connect(edit, &QPushButton::clicked, this, [this, shot] { if (editShot_) editShot_(shot); });
            body->addWidget(edit);
            cards->addWidget(card);
        }
    }
    cards->addStretch();
    filmstrip_->setWidget(rack);
}
}
