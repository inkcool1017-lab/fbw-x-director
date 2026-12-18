#include "theme.h"

#include <QApplication>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>
#include <QtMath>

namespace Theme {

QFont uiFont(int pixelSize, int weight) {
    QFont font;
    font.setFamilies({"Segoe UI Variable Text", "Microsoft YaHei UI", "Segoe UI"});
    font.setPixelSize(pixelSize);
    font.setWeight(QFont::Weight(weight == QFont::Normal ? QFont::Medium : weight));
    font.setStyleStrategy(QFont::PreferAntialias);
    font.setHintingPreference(QFont::PreferDefaultHinting);
    return font;
}

QFont displayFont(int pixelSize, int weight) {
    QFont font;
    font.setFamilies({"Segoe UI Variable Display", "Bahnschrift", "Microsoft YaHei UI"});
    font.setPixelSize(pixelSize);
    font.setWeight(QFont::Weight(weight));
    font.setStyleStrategy(QFont::PreferAntialias);
    font.setHintingPreference(QFont::PreferDefaultHinting);
    return font;
}

QFont monoFont(int pixelSize, int weight) {
    QFont font;
    font.setFamilies({"Cascadia Mono", "Consolas", "Courier New"});
    font.setPixelSize(pixelSize);
    font.setWeight(QFont::Weight(weight == QFont::Normal ? QFont::Medium : weight));
    font.setStyleStrategy(QFont::PreferAntialias);
    return font;
}

QString styleSheet() {
    return QStringLiteral(R"(
* { outline: none; }
QWidget { color: #F5F4F0; font-family: 'Segoe UI Variable Text', 'Microsoft YaHei UI', 'Segoe UI'; font-size: 13px; font-weight: 500; }
QMainWindow, QDialog, QWidget#workspace, QWidget#archiveRoot, QWidget#settingsPage { background: #0A0B0F; }
QWidget#sidePanel, QWidget#workspaceSide { background: #0F1117; border-right: 1px solid #1E2230; }
QWidget#topBar, QWidget#workspaceHeader { background: #0F1117; border-bottom: 1px solid #1E2230; }
QWidget#contentHost, QWidget#workspaceRoom { background: #0A0B0F; }
QWidget#railPanel { background: #0F1117; border-left: 1px solid #1E2230; }
QWidget#workspaceHeading { background: #0A0B0F; border-bottom: 1px solid #1A1E2A; }

QLabel { background: transparent; }
QLabel#brand, QLabel#workspaceBrand { font-family: 'Segoe UI Variable Display', 'Bahnschrift', 'Microsoft YaHei UI'; font-size: 17px; font-weight: 700; letter-spacing: 0.8px; color: #FFFFFF; }
QLabel#workspaceBrandDescription { color: #959BB0; font-size: 10px; font-weight: 600; letter-spacing: 0.8px; }
QLabel#overline { color: #8B91A6; font-size: 11px; font-weight: 700; letter-spacing: 1.1px; }
QLabel#pageTitle { font-family: 'Segoe UI Variable Display', 'Microsoft YaHei UI'; color: #FFFFFF; font-size: 22px; font-weight: 700; }
QLabel#sectionTitle { color: #F5F4F0; font-size: 15px; font-weight: 700; }
QLabel#muted { color: #B8BCCB; font-size: 12px; font-weight: 500; }
QLabel#hero { font-family: 'Segoe UI Variable Display', 'Microsoft YaHei UI'; color: #FFFFFF; font-size: 28px; font-weight: 700; }
QLabel#fieldLabel { color: #C2C6D4; font-size: 12px; font-weight: 600; }
QLabel#status { color: #959BB0; font-size: 12px; font-weight: 500; }
QLabel#caption { color: #959BB0; font-size: 12px; font-weight: 500; }
QLabel#eyebrow { color: #B7A4FF; font-size: 11px; font-weight: 700; letter-spacing: 1.2px; }
QLabel#meta { color: #959BB0; font-size: 11px; font-weight: 500; }
QLabel#emptyTitle { color: #F5F4F0; font-size: 16px; font-weight: 700; }
QLabel#cardTitle { color: #F5F4F0; font-size: 14px; font-weight: 700; }
QLabel#cardBody { color: #C2C6D4; font-size: 13px; font-weight: 500; }
QLabel#mono { font-family: 'Cascadia Mono', 'Consolas'; font-size: 11px; font-weight: 500; color: #AEB4C7; }

QPushButton { background: #161A25; color: #F2F1EC; border: 1px solid #2A3042; border-radius: 8px;
    padding: 6px 13px; min-height: 18px; font-weight: 600; }
QPushButton:hover { background: #202536; border-color: #3E4761; color: #FFFFFF; }
QPushButton:pressed { background: #12151E; }
QPushButton:disabled { color: #63687A; border-color: #1E2230; background: #101218; }
QPushButton:focus { border-color: #8B6DFF; }
QPushButton[primary="true"], QPushButton#primary { background: qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #9B80FF,stop:1 #6E4EF2);
    border: 1px solid #A48CFF; color: #FFFFFF; font-weight: 700; }
QPushButton[primary="true"]:hover, QPushButton#primary:hover { background: qlineargradient(x1:0,y1:0,x2:1,y2:1,stop:0 #AA92FF,stop:1 #7D60F8);
    border-color: #B8A3FF; }
QPushButton[primary="true"]:pressed, QPushButton#primary:pressed { background: #6445E5; }
QPushButton[primary="true"]:disabled, QPushButton#primary:disabled { background: #231F36; border-color: #302B48; color: #7C8296; }
QPushButton[ghost="true"] { background: transparent; border-color: transparent; color: #B8BCCB; font-weight: 600; }
QPushButton[ghost="true"]:hover { background: rgba(255,255,255,0.07); color: #FFFFFF; }
QPushButton[chip="true"] { border-radius: 8px; padding: 4px 12px; font-size: 12px; font-weight: 600; color: #CFD3E2;
    background: #161A25; border: 1px solid #292F41; min-height: 14px; }
QPushButton[chip="true"]:hover { color: #FFFFFF; border-color: #414B66; background: #202536; }
QPushButton[chip="true"]:checked { color: #EAE3FF; border-color: #8B6DFF; background: rgba(139,109,255,0.20); }
QPushButton[danger="true"] { background: transparent; color: #FF8E98; border-color: #542B35; font-weight: 600; }
QPushButton[danger="true"]:hover { background: rgba(255,107,120,0.14); border-color: #853E4B; }
QPushButton[iconOnly="true"] { background: transparent; border: 1px solid transparent; padding: 5px; min-height: 0; border-radius: 8px; }
QPushButton[iconOnly="true"]:hover { background: #1C202E; border-color: #2E354A; }
QPushButton[nav="true"] { background: transparent; border: 1px solid transparent; border-left: 3px solid transparent; border-radius: 8px; text-align: left;
    padding: 7px 11px; color: #B8BCCB; font-size: 13px; font-weight: 600; }
QPushButton[nav="true"]:hover { background: rgba(255,255,255,0.06); color: #FFFFFF; }
QPushButton[nav="true"]:checked { background: rgba(139,109,255,0.16); border: 1px solid rgba(139,109,255,0.34); border-left: 3px solid #9B80FF;
    color: #FFFFFF; font-weight: 700; }

QLineEdit, QPlainTextEdit, QTextEdit, QComboBox, QSpinBox, QDoubleSpinBox, QDateEdit, QTimeEdit {
    background: #13161F; color: #F2F1EC; border: 1px solid #242938; border-radius: 8px; padding: 6px 10px;
    selection-background-color: #3A2E69; selection-color: #FFFFFF; }
QLineEdit:hover, QPlainTextEdit:hover, QComboBox:hover, QSpinBox:hover { border-color: #333A4F; }
QLineEdit:focus, QPlainTextEdit:focus, QTextEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus {
    border-color: #8B6DFF; background: #161A25; }
QLineEdit:disabled, QPlainTextEdit:disabled, QComboBox:disabled { color: #545968; background: #101218; }
QLineEdit#searchField { background: #13161F; border: 1px solid #232836; border-radius: 9px; padding: 6px 12px; }
QComboBox::drop-down { border: 0; width: 22px; }
QComboBox QAbstractItemView { background: #161923; color: #F2F1EC; border: 1px solid #2F364B;
    border-radius: 8px; padding: 4px; selection-background-color: #2C2452; selection-color: #FFFFFF; outline: 0; }

QPlainTextEdit#composerInput { background: transparent; border: 0; padding: 4px 2px; font-size: 14px;
    selection-background-color: #3A2E69; }
QPlainTextEdit#composerInput:focus { border: 0; background: transparent; }

QScrollArea { background: transparent; border: 0; }
QScrollBar:vertical { background: transparent; width: 7px; margin: 2px 1px; }
QScrollBar::handle:vertical { background: #2B3040; min-height: 36px; border-radius: 3px; }
QScrollBar::handle:vertical:hover { background: #41485F; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
QScrollBar:horizontal { height: 7px; background: transparent; margin: 1px 2px; }
QScrollBar::handle:horizontal { background: #2B3040; min-width: 36px; border-radius: 3px; }
QScrollBar::handle:horizontal:hover { background: #41485F; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }
QAbstractScrollArea::corner { background: transparent; border: 0; }

QFrame#panel, QFrame#card, QFrame#videoModelSelection { background: #141720; border: 1px solid #222736; border-radius: 12px; }
QFrame#panel:hover, QFrame#card:hover, QFrame#videoModelSelection:hover { border-color: #31384D; }
QFrame#railCard { background: #141720; border: 1px solid #1F2433; border-radius: 10px; }
QFrame#railCard:hover { border-color: #2E354A; }
QFrame#composer { background: #151822; border: 1px solid #2B3144; border-radius: 15px; }
QFrame#composer:focus-within { border-color: #8B6DFF; background: #171B26; }
QFrame#divider { background: #1E222F; border: 0; max-height: 1px; }

QTextBrowser, QTextEdit { background: transparent; border: 0; font-size: 14px; color: #ECEBE6; }

QDialog { background: #0E1016; }
QDialog QLabel { color: #E8E7E2; }

QTabWidget::pane { border: 1px solid #1F2433; border-radius: 10px; background: #12151E; padding: 6px; }
QTabBar::tab { background: transparent; color: #8A8FA3; padding: 8px 16px; border: 0;
    border-bottom: 2px solid transparent; margin-right: 4px; font-weight: 500; }
QTabBar::tab:selected { color: #F5F4F0; border-bottom-color: #8B6DFF; font-weight: 600; }
QTabBar::tab:hover { color: #DCDCE3; }

QTableWidget, QTreeWidget, QTableView, QTreeView { background: #12151E; alternate-background-color: #151923;
    border: 1px solid #222736; border-radius: 10px; color: #EAE9E4; gridline-color: #1D212D;
    selection-background-color: #282147; selection-color: #FFFFFF; }
QTableWidget::item, QTreeWidget::item { padding: 7px 8px; border: 0; }
QTableWidget::item:selected, QTreeWidget::item:selected { background: #282147; color: #FFFFFF; }
QHeaderView::section { background: #161923; color: #8A8FA3; border: 0; border-bottom: 1px solid #222736;
    padding: 8px 10px; font-size: 11px; font-weight: 600; letter-spacing: 0.4px; }
QTableCornerButton::section { background: #161923; border: 0; }

QListWidget, QListView { background: #12151E; border: 1px solid #222736; border-radius: 10px; padding: 4px; }
QListWidget::item { padding: 8px 10px; border-radius: 7px; color: #E8E7E2; margin-bottom: 2px; }
QListWidget::item:hover { background: #1B1F2C; }
QListWidget::item:selected { background: rgba(139,109,255,0.20); border: 1px solid rgba(139,109,255,0.38); color: #FFFFFF; }

QMenu { background: #161924; color: #ECEBE6; border: 1px solid #2C3245; border-radius: 10px; padding: 6px; }
QMenu::item { padding: 7px 26px 7px 14px; border-radius: 6px; }
QMenu::item:selected { background: #282147; color: #FFFFFF; }
QMenu::separator { height: 1px; background: #232836; margin: 6px 8px; }

QToolTip { background: #1B1F2C; color: #F2F1EC; border: 1px solid #353D54; border-radius: 7px; padding: 6px 10px; font-size: 12px; }

QCheckBox, QRadioButton { color: #C9CCD6; spacing: 8px; }
QCheckBox::indicator, QRadioButton::indicator { width: 15px; height: 15px; border: 1px solid #373F55;
    border-radius: 4px; background: #13161F; }
QRadioButton::indicator { border-radius: 8px; }
QCheckBox::indicator:checked, QRadioButton::indicator:checked { background: #8B6DFF; border-color: #9A80FF; }
QCheckBox::indicator:hover, QRadioButton::indicator:hover { border-color: #8B6DFF; }

QSlider::groove:horizontal { height: 4px; background: #242938; border-radius: 2px; }
QSlider::sub-page:horizontal { background: #8B6DFF; border-radius: 2px; }
QSlider::handle:horizontal { width: 12px; height: 12px; margin: -4px 0; border-radius: 6px; background: #F2F1EC; }
QSlider::handle:horizontal:hover { background: #FFFFFF; }

QProgressBar { background: #1C202B; border: 0; border-radius: 4px; height: 7px; text-align: center;
    color: #A4A8B8; font-size: 11px; }
QProgressBar::chunk { background: qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #7455F2,stop:1 #A990FF); border-radius: 4px; }

QSplitter::handle { background: #1C202B; width: 2px; }
QSplitter::handle:hover { background: #8B6DFF; }
QGroupBox { border: 1px solid #222736; border-radius: 10px; margin-top: 14px; padding-top: 10px; }
QGroupBox::title { subcontrol-origin: margin; left: 12px; padding: 0 6px; color: #A4A8B8; font-weight: 600; }

QWidget#statusToast { background: #1B1F2E; color: #F2F1EC; border: 1px solid #3B425B; border-radius: 9px;
    padding: 9px 15px; font-size: 12px; font-weight: 500; }

QFrame#archiveGlass { background: rgba(14,16,23,225); border: 1px solid rgba(255,255,255,0.10); border-radius: 12px; }
QFrame#archiveInspector { background: rgba(16,19,27,236); border: 1px solid rgba(155,128,255,0.28); border-radius: 14px; }
QFrame#recordPane { background: #13161F; border: 1px solid #242938; border-radius: 12px; }
)");
}

QString chatDocumentCss() {
    return QStringLiteral(
        "body{color:#F2F1EC;font-family:'Segoe UI Variable Text','Microsoft YaHei UI','Segoe UI';font-size:14px;font-weight:500;}"
        "p{line-height:1.65;margin-top:8px;margin-bottom:12px;}"
        "a{color:#C4B5FF;text-decoration:none;font-weight:600;}"
        "pre{white-space:pre-wrap;background:#141720;padding:10px 12px;border:1px solid #262B3A;border-radius:8px;}"
        "code{font-family:'Cascadia Mono',Consolas;color:#DCD2FF;}"
        "h2,h3{font-size:16px;font-weight:700;color:#FFFFFF;}"
        "th{border-bottom:1px solid #2A2E38;}"
        "td{border-bottom:1px solid #262A34;}"
        "hr{color:#262A34;background:#262A34;}");
}

void install(QApplication &app) {
    QPalette palette;
    palette.setColor(QPalette::Window, canvas);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Base, surface);
    palette.setColor(QPalette::AlternateBase, surfaceRaised);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::Button, surfaceRaised);
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::BrightText, danger);
    palette.setColor(QPalette::PlaceholderText, QColor("#6F7380"));
    palette.setColor(QPalette::Highlight, accent);
    palette.setColor(QPalette::HighlightedText, QColor("#FFFFFF"));
    palette.setColor(QPalette::Link, accentText);
    palette.setColor(QPalette::LinkVisited, QColor("#C9BDFF"));
    palette.setColor(QPalette::ToolTipBase, QColor("#23262F"));
    palette.setColor(QPalette::ToolTipText, text);
    palette.setColor(QPalette::Mid, borderStrong);
    palette.setColor(QPalette::Dark, QColor("#0A0B0E"));
    palette.setColor(QPalette::Light, borderStrong);
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor("#5E6270"));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor("#5E6270"));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor("#5E6270"));
    app.setPalette(palette);
    app.setStyleSheet(styleSheet());
}

void drawIcon(QPainter &painter, const QRectF &box, const QString &name, const QColor &color,
              qreal stroke) {
    const qreal scale = qMin(box.width(), box.height()) / 24.0;
    const QPointF origin = box.topLeft() +
                           QPointF((box.width() - 24 * scale) / 2, (box.height() - 24 * scale) / 2);
    auto pt = [&](qreal x, qreal y) { return origin + QPointF(x * scale, y * scale); };
    auto rect = [&](qreal x, qreal y, qreal w, qreal h) {
        return QRectF(pt(x, y), QSizeF(w * scale, h * scale));
    };
    QPen pen(color, stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    const QString key = name.toLower();

    if (key == "home") {
        painter.drawPolyline(QPolygonF{pt(3, 11), pt(12, 3.5), pt(21, 11)});
        painter.drawPolyline(QPolygonF{pt(5.5, 9.5), pt(5.5, 20.5), pt(18.5, 20.5), pt(18.5, 9.5)});
        painter.drawPolyline(QPolygonF{pt(10, 20.5), pt(10, 14.5), pt(14, 14.5), pt(14, 20.5)});
    } else if (key == "chat") {
        painter.drawRoundedRect(rect(3, 4.5, 18, 13.5), 3.4 * scale, 3.4 * scale);
        painter.drawPolyline(QPolygonF{pt(8, 18), pt(8, 21.5), pt(12, 18)});
        painter.drawLine(pt(7.5, 9.5), pt(16.5, 9.5));
        painter.drawLine(pt(7.5, 13), pt(13.5, 13));
    } else if (key == "overview" || key == "grid") {
        painter.drawRoundedRect(rect(3.5, 3.5, 7, 7), 1.6 * scale, 1.6 * scale);
        painter.drawRoundedRect(rect(13.5, 3.5, 7, 7), 1.6 * scale, 1.6 * scale);
        painter.drawRoundedRect(rect(3.5, 13.5, 7, 7), 1.6 * scale, 1.6 * scale);
        painter.drawRoundedRect(rect(13.5, 13.5, 7, 7), 1.6 * scale, 1.6 * scale);
    } else if (key == "design" || key == "layers") {
        painter.drawPolyline(QPolygonF{pt(12, 3.5), pt(21, 8), pt(12, 12.5), pt(3, 8), pt(12, 3.5)});
        painter.drawPolyline(QPolygonF{pt(3, 12.5), pt(12, 17), pt(21, 12.5)});
        painter.drawPolyline(QPolygonF{pt(3, 16.8), pt(12, 21.3), pt(21, 16.8)});
    } else if (key == "storyboard" || key == "film") {
        painter.drawRoundedRect(rect(3, 5, 18, 14), 2.4 * scale, 2.4 * scale);
        painter.drawLine(pt(7.5, 5), pt(7.5, 19));
        painter.drawLine(pt(16.5, 5), pt(16.5, 19));
        painter.drawLine(pt(10.5, 9.5), pt(13.5, 12));
        painter.drawLine(pt(13.5, 12), pt(10.5, 14.5));
    } else if (key == "assets" || key == "image") {
        painter.drawRoundedRect(rect(3, 4.5, 18, 15), 3 * scale, 3 * scale);
        painter.drawEllipse(pt(9, 10), 1.8 * scale, 1.8 * scale);
        painter.drawPolyline(QPolygonF{pt(5.5, 17.5), pt(10.5, 12.5), pt(14, 16), pt(16.5, 13.5),
                                       pt(19, 16.5)});
    } else if (key == "edit" || key == "timeline") {
        painter.drawLine(pt(3.5, 8), pt(20.5, 8));
        painter.drawLine(pt(3.5, 16), pt(20.5, 16));
        painter.drawRoundedRect(rect(5, 5.8, 5, 4.4), 1.2 * scale, 1.2 * scale);
        painter.drawRoundedRect(rect(12, 13.8, 7, 4.4), 1.2 * scale, 1.2 * scale);
    } else if (key == "canvas" || key == "nodes") {
        painter.drawRoundedRect(rect(3.5, 4, 6.5, 6.5), 1.6 * scale, 1.6 * scale);
        painter.drawRoundedRect(rect(14, 13.5, 6.5, 6.5), 1.6 * scale, 1.6 * scale);
        painter.drawRoundedRect(rect(4.5, 14.5, 5, 5), 1.4 * scale, 1.4 * scale);
        painter.drawLine(pt(10, 7), pt(17, 7));
        painter.drawLine(pt(17, 7), pt(17, 13.5));
        painter.drawLine(pt(9.5, 17), pt(14, 17));
    } else if (key == "queue" || key == "list") {
        for (int i = 0; i < 3; ++i) {
            painter.drawEllipse(pt(5, 6 + i * 6), 1 * scale, 1 * scale);
            painter.drawLine(pt(9, 6 + i * 6), pt(20, 6 + i * 6));
        }
    } else if (key == "delivery" || key == "download") {
        painter.drawLine(pt(12, 3.5), pt(12, 14.5));
        painter.drawPolyline(QPolygonF{pt(7.5, 10), pt(12, 14.5), pt(16.5, 10)});
        painter.drawPolyline(QPolygonF{pt(4, 15.5), pt(4, 20.5), pt(20, 20.5), pt(20, 15.5)});
    } else if (key == "wallet" || key == "billing") {
        painter.drawRoundedRect(rect(3, 5.5, 18, 13), 2.8 * scale, 2.8 * scale);
        painter.drawLine(pt(3, 9.5), pt(21, 9.5));
        painter.drawEllipse(pt(17, 14), 1.2 * scale, 1.2 * scale);
    } else if (key == "settings" || key == "gear") {
        painter.drawEllipse(pt(12, 12), 3.2 * scale, 3.2 * scale);
        for (int i = 0; i < 8; ++i) {
            const qreal a = i * M_PI / 4;
            painter.drawLine(pt(12 + 5.6 * qCos(a), 12 + 5.6 * qSin(a)),
                             pt(12 + 7.4 * qCos(a), 12 + 7.4 * qSin(a)));
        }
        painter.drawEllipse(pt(12, 12), 7.8 * scale, 7.8 * scale);
    } else if (key == "search") {
        painter.drawEllipse(pt(10.5, 10.5), 6 * scale, 6 * scale);
        painter.drawLine(pt(15, 15), pt(20.5, 20.5));
    } else if (key == "plus") {
        painter.drawLine(pt(12, 4.5), pt(12, 19.5));
        painter.drawLine(pt(4.5, 12), pt(19.5, 12));
    } else if (key == "send") {
        painter.drawLine(pt(12, 19), pt(12, 4.5));
        painter.drawPolyline(QPolygonF{pt(6, 10.5), pt(12, 4.5), pt(18, 10.5)});
    } else if (key == "stop") {
        painter.drawRoundedRect(rect(7, 7, 10, 10), 1.6 * scale, 1.6 * scale);
        painter.setBrush(color);
        painter.drawRoundedRect(rect(7, 7, 10, 10), 1.6 * scale, 1.6 * scale);
    } else if (key == "play") {
        QPainterPath path;
        path.moveTo(pt(8.5, 5.5));
        path.lineTo(pt(19, 12));
        path.lineTo(pt(8.5, 18.5));
        path.closeSubpath();
        painter.setBrush(color);
        painter.drawPath(path);
    } else if (key == "pause") {
        painter.drawLine(pt(9, 6), pt(9, 18));
        painter.drawLine(pt(15, 6), pt(15, 18));
    } else if (key == "chevron-down") {
        painter.drawPolyline(QPolygonF{pt(6, 9.5), pt(12, 15), pt(18, 9.5)});
    } else if (key == "chevron-right") {
        painter.drawPolyline(QPolygonF{pt(9.5, 6), pt(15, 12), pt(9.5, 18)});
    } else if (key == "chevron-left") {
        painter.drawPolyline(QPolygonF{pt(14.5, 6), pt(9, 12), pt(14.5, 18)});
    } else if (key == "check") {
        painter.drawPolyline(QPolygonF{pt(5, 12.5), pt(10, 17.5), pt(19, 6.5)});
    } else if (key == "clock") {
        painter.drawEllipse(pt(12, 12), 8 * scale, 8 * scale);
        painter.drawPolyline(QPolygonF{pt(12, 7.5), pt(12, 12), pt(15.5, 14)});
    } else if (key == "alert") {
        painter.drawPolyline(QPolygonF{pt(12, 4), pt(21, 20), pt(3, 20), pt(12, 4)});
        painter.drawLine(pt(12, 9.5), pt(12, 14.5));
        painter.drawPoint(pt(12, 17.4));
    } else if (key == "refresh" || key == "retry") {
        painter.drawArc(rect(4, 4, 16, 16), 40 * 16, 280 * 16);
        painter.drawPolyline(QPolygonF{pt(17.5, 4.5), pt(19.5, 8.5), pt(15.3, 9.2)});
    } else if (key == "close") {
        painter.drawLine(pt(6, 6), pt(18, 18));
        painter.drawLine(pt(18, 6), pt(6, 18));
    } else if (key == "more") {
        painter.setBrush(color);
        for (int i = 0; i < 3; ++i) painter.drawEllipse(pt(6 + i * 6, 12), 1.4 * scale, 1.4 * scale);
    } else if (key == "sparkle") {
        QPainterPath path;
        path.moveTo(pt(12, 3));
        path.cubicTo(pt(13.4, 8.6), pt(15.4, 10.6), pt(21, 12));
        path.cubicTo(pt(15.4, 13.4), pt(13.4, 15.4), pt(12, 21));
        path.cubicTo(pt(10.6, 15.4), pt(8.6, 13.4), pt(3, 12));
        path.cubicTo(pt(8.6, 10.6), pt(10.6, 8.6), pt(12, 3));
        painter.drawPath(path);
    } else if (key == "external") {
        painter.drawPolyline(QPolygonF{pt(14, 4.5), pt(19.5, 4.5), pt(19.5, 10)});
        painter.drawLine(pt(19.5, 4.5), pt(11, 13));
        painter.drawPolyline(QPolygonF{pt(17, 14), pt(17, 19.5), pt(4.5, 19.5), pt(4.5, 7), pt(10, 7)});
    } else if (key == "folder") {
        painter.drawPolyline(QPolygonF{pt(3.5, 7), pt(3.5, 19), pt(20.5, 19), pt(20.5, 8.5), pt(11, 8.5),
                                       pt(9, 6), pt(3.5, 6)});
    } else if (key == "lock") {
        painter.drawRoundedRect(rect(5.5, 10.5, 13, 9.5), 2 * scale, 2 * scale);
        painter.drawArc(rect(8, 4.5, 8, 10), 0, 180 * 16);
    } else if (key == "user") {
        painter.drawEllipse(pt(12, 8), 4 * scale, 4 * scale);
        painter.drawArc(rect(4.5, 13, 15, 13), 0, 180 * 16);
    } else if (key == "video") {
        painter.drawRoundedRect(rect(3, 6, 13, 12), 2 * scale, 2 * scale);
        painter.drawPolyline(QPolygonF{pt(16.5, 10), pt(21, 7.5), pt(21, 16.5), pt(16.5, 14)});
    } else if (key == "audio") {
        painter.drawLine(pt(4, 9), pt(4, 15));
        painter.drawLine(pt(8, 6), pt(8, 18));
        painter.drawLine(pt(12, 9.5), pt(12, 14.5));
        painter.drawLine(pt(16, 5), pt(16, 19));
        painter.drawLine(pt(20, 8), pt(20, 16));
    } else if (key == "doc") {
        painter.drawPolyline(QPolygonF{pt(6, 3), pt(14, 3), pt(19, 8), pt(19, 21), pt(6, 21), pt(6, 3)});
        painter.drawPolyline(QPolygonF{pt(14, 3), pt(14, 8), pt(19, 8)});
        painter.drawLine(pt(9, 12.5), pt(16, 12.5));
        painter.drawLine(pt(9, 16.5), pt(14, 16.5));
    } else if (key == "copy") {
        painter.drawRoundedRect(rect(8, 8, 12, 12), 2 * scale, 2 * scale);
        painter.drawPolyline(QPolygonF{pt(16, 8), pt(16, 4), pt(4, 4), pt(4, 16), pt(8, 16)});
    } else if (key == "info") {
        painter.drawEllipse(pt(12, 12), 8.2 * scale, 8.2 * scale);
        painter.drawLine(pt(12, 11), pt(12, 16.5));
    } else if (key == "workflow") {
        painter.drawRoundedRect(rect(3, 4.5, 6, 5), 1.4 * scale, 1.4 * scale);
        painter.drawRoundedRect(rect(15, 4.5, 6, 5), 1.4 * scale, 1.4 * scale);
        painter.drawRoundedRect(rect(9, 14.5, 6, 5), 1.4 * scale, 1.4 * scale);
        painter.drawLine(pt(9, 7), pt(15, 7));
        painter.drawLine(pt(12, 7), pt(12, 14.5));
    } else if (key == "cpu" || key == "compute") {
        painter.drawRoundedRect(rect(6.5, 6.5, 11, 11), 2 * scale, 2 * scale);
        painter.drawRoundedRect(rect(9.5, 9.5, 5, 5), 1 * scale, 1 * scale);
        for (const qreal pos : {9.0, 15.0}) {
            painter.drawLine(pt(pos, 3.5), pt(pos, 6.5));
            painter.drawLine(pt(pos, 17.5), pt(pos, 20.5));
            painter.drawLine(pt(3.5, pos), pt(6.5, pos));
            painter.drawLine(pt(17.5, pos), pt(20.5, pos));
        }
    } else if (key == "team" || key == "pack") {
        painter.drawPolyline(QPolygonF{pt(12, 3.5), pt(20, 7.8), pt(12, 12), pt(4, 7.8), pt(12, 3.5)});
        painter.drawPolyline(QPolygonF{pt(4, 7.8), pt(4, 16.2), pt(12, 20.5), pt(20, 16.2), pt(20, 7.8)});
        painter.drawLine(pt(12, 12), pt(12, 20.5));
    } else if (key == "flag") {
        painter.drawLine(pt(5.5, 4), pt(5.5, 20.5));
        painter.drawPolyline(QPolygonF{pt(5.5, 5), pt(18.5, 5), pt(15.5, 9.5), pt(18.5, 14), pt(5.5, 14)});
        painter.drawPoint(pt(12, 7.6));
    } else if (key == "flag") {
        painter.drawLine(pt(6, 3.5), pt(6, 20.5));
        painter.drawPolyline(QPolygonF{pt(6, 4.5), pt(18.5, 4.5), pt(15, 9), pt(18.5, 13.5), pt(6, 13.5)});
    } else {
        painter.drawEllipse(pt(12, 12), 6 * scale, 6 * scale);
    }
    painter.restore();
}

QIcon icon(const QString &name, const QColor &color, int size) {
    const qreal ratio = 2.0;
    QPixmap pixmap(QSize(size, size) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    drawIcon(painter, QRectF(0, 0, size, size), name, color, 1.6);
    painter.end();
    return QIcon(pixmap);
}

} // namespace Theme
