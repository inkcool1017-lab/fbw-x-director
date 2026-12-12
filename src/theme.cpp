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
    QFont font("Resource Han Rounded CN");
    font.setPixelSize(pixelSize);
    font.setWeight(QFont::Weight(weight));
    font.setStyleStrategy(QFont::StyleStrategy(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
    font.setHintingPreference(QFont::PreferNoHinting);
    return font;
}

QFont monoFont(int pixelSize, int weight) {
    QFont font("Consolas");
    font.setPixelSize(pixelSize);
    font.setWeight(QFont::Weight(weight));
    font.setStyleStrategy(QFont::StyleStrategy(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
    return font;
}

QString styleSheet() {
    return QStringLiteral(R"(
* { outline: none; }
QWidget { color: #EDECE8; font-family: 'Resource Han Rounded CN'; font-size: 13px; }
QMainWindow, QDialog, QWidget#workspace, QWidget#archiveRoot, QWidget#settingsPage { background: #0F1014; }
QWidget#sidePanel { background: #12141A; border-right: 1px solid #21242D; }
QWidget#topBar { background: #12141A; border-bottom: 1px solid #21242D; }
QWidget#contentHost { background: #0F1014; }

QLabel { background: transparent; }
QLabel#brand { font-family: 'Bahnschrift'; font-size: 20px; font-weight: 600; letter-spacing: 1.2px; color: #EDECE8; }
QLabel#overline { color: #767A87; font-size: 11px; letter-spacing: 1px; }
QLabel#pageTitle { color: #EDECE8; font-size: 24px; font-weight: 600; }
QLabel#sectionTitle { color: #EDECE8; font-size: 15px; font-weight: 600; }
QLabel#muted { color: #A7AAB5; font-size: 12px; }
QLabel#hero { color: #F4F3EF; font-size: 30px; font-weight: 600; }
QLabel#fieldLabel { color: #A7AAB5; font-size: 12px; }
QLabel#status { color: #767A87; font-size: 11px; }
QLabel#caption { color: #767A87; font-size: 11px; }
QLabel#eyebrow { color: #A48BFF; font-size: 11px; font-weight: 600; letter-spacing: 1.4px; }
QLabel#meta { color: #767A87; font-size: 11px; }
QLabel#emptyTitle { color: #EDECE8; font-size: 16px; font-weight: 600; }
QLabel#cardTitle { color: #EDECE8; font-size: 14px; font-weight: 600; }
QLabel#cardBody { color: #A7AAB5; font-size: 12px; }
QLabel#mono { font-family: 'Consolas'; font-size: 11px; color: #9BA0AD; }

QPushButton { background: transparent; color: #EDECE8; border: 1px solid #2E323D; border-radius: 8px;
    padding: 7px 13px; min-height: 18px; }
QPushButton:hover { background: #232732; border-color: #3B4150; }
QPushButton:pressed { background: #1B1E26; }
QPushButton:disabled { color: #5E6270; border-color: #23262E; }
QPushButton:focus { border-color: #8C6BFF; }
QPushButton[primary="true"] { background: #8C6BFF; border-color: #8C6BFF; color: #FFFFFF; font-weight: 600; }
QPushButton[primary="true"]:hover { background: #9F84FF; border-color: #9F84FF; }
QPushButton[primary="true"]:pressed { background: #7455E6; }
QPushButton[primary="true"]:disabled { background: #2A2540; border-color: #3A3450; color: #6F7380; }
QPushButton[ghost="true"] { border-color: transparent; color: #A7AAB5; }
QPushButton[ghost="true"]:hover { background: #232732; color: #EDECE8; }
QPushButton[chip="true"] { border-radius: 14px; padding: 4px 11px; font-size: 12px; color: #A7AAB5;
    background: #191C24; border-color: #272B35; min-height: 14px; }
QPushButton[chip="true"]:hover { color: #EDECE8; border-color: #3B4150; background: #22262F; }
QPushButton[chip="true"]:checked { color: #D9CEFF; border-color: #6F55D8; background: #251F3C; }
QPushButton[danger="true"] { color: #FF8B90; border-color: #4A2A30; }
QPushButton[danger="true"]:hover { background: #2A1A1F; border-color: #6B353D; }
QPushButton[iconOnly="true"] { padding: 5px; min-height: 0; border-radius: 8px; }
QPushButton[nav="true"] { border: 0; border-radius: 8px; text-align: left; padding: 9px 12px; color: #A7AAB5; }
QPushButton[nav="true"]:hover { background: #1C1F27; color: #EDECE8; }
QPushButton[nav="true"]:checked { background: #221D38; color: #D9CEFF; font-weight: 600; }

QLineEdit, QPlainTextEdit, QTextEdit, QComboBox, QSpinBox, QDoubleSpinBox, QDateEdit, QTimeEdit {
    background: #171A21; color: #EDECE8; border: 1px solid #2A2E39; border-radius: 8px; padding: 7px 10px;
    selection-background-color: #3A2F63; selection-color: #FFFFFF; }
QLineEdit:focus, QPlainTextEdit:focus, QTextEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus {
    border-color: #8C6BFF; }
QLineEdit:disabled, QPlainTextEdit:disabled, QComboBox:disabled { color: #5E6270; }
QLineEdit#searchField { background: #171A21; border: 1px solid #262A34; border-radius: 15px; padding: 6px 12px; }
QComboBox::drop-down { border: 0; width: 22px; }
QComboBox QAbstractItemView { background: #1A1D25; color: #EDECE8; border: 1px solid #333846;
    selection-background-color: #2E2749; selection-color: #FFFFFF; outline: 0; }

QPlainTextEdit#composerInput { background: transparent; border: 0; padding: 4px 2px; font-size: 14px;
    selection-background-color: #3A2F63; }
QPlainTextEdit#composerInput:focus { border: 0; }

QScrollArea { background: transparent; border: 0; }
QScrollBar:vertical { background: transparent; width: 8px; margin: 2px 0; }
QScrollBar::handle:vertical { background: #343947; min-height: 32px; border-radius: 4px; }
QScrollBar::handle:vertical:hover { background: #454B5C; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
QScrollBar:horizontal { height: 8px; background: transparent; margin: 0 2px; }
QScrollBar::handle:horizontal { background: #343947; min-width: 32px; border-radius: 4px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }
QAbstractScrollArea::corner { background: transparent; border: 0; }

QFrame#panel { background: #1A1D25; border: 1px solid #262A34; border-radius: 12px; }
QFrame#card { background: #1A1D25; border: 1px solid #262A34; border-radius: 12px; }
QFrame#card:hover { border-color: #383E4D; }
QFrame#composer { background: #1B1E27; border: 1px solid #303543; border-radius: 16px; }
QFrame#composer:focus-within { border-color: #6F55D8; }
QFrame#divider { background: #262A34; border: 0; max-height: 1px; }

QTextBrowser, QTextEdit { background: transparent; border: 0; font-size: 14px; color: #E8E7E3; }

QDialog { background: #131519; }
QDialog QLabel { color: #EDECE8; }

QTabWidget::pane { border: 0; background: transparent; }
QTabBar::tab { background: transparent; color: #8F93A0; padding: 8px 14px; border: 0;
    border-bottom: 2px solid transparent; margin-right: 4px; }
QTabBar::tab:selected { color: #EDECE8; border-bottom-color: #8C6BFF; }
QTabBar::tab:hover { color: #D6D5D1; }

QTableWidget, QTreeWidget, QTableView, QTreeView { background: #14171D; alternate-background-color: #171A21;
    border: 1px solid #262A34; border-radius: 10px; color: #E5E4E0; gridline-color: #23262F;
    selection-background-color: #2E2749; selection-color: #FFFFFF; }
QTableWidget::item, QTreeWidget::item { padding: 6px; border: 0; }
QTableWidget::item:selected, QTreeWidget::item:selected { background: #2E2749; color: #FFFFFF; }
QHeaderView::section { background: #191C23; color: #8F93A0; border: 0; border-bottom: 1px solid #262A34;
    padding: 8px; font-size: 11px; letter-spacing: 0.4px; }
QTableCornerButton::section { background: #191C23; border: 0; }

QListWidget, QListView { background: #14171D; border: 1px solid #262A34; border-radius: 10px; }
QListWidget::item { padding: 9px 10px; border-radius: 6px; color: #E5E4E0; }
QListWidget::item:hover { background: #1D2029; }
QListWidget::item:selected { background: #2E2749; color: #FFFFFF; }

QMenu { background: #1B1E27; color: #E8E7E3; border: 1px solid #303543; border-radius: 10px; padding: 6px; }
QMenu::item { padding: 7px 26px 7px 14px; border-radius: 6px; }
QMenu::item:selected { background: #2A2344; color: #FFFFFF; }
QMenu::separator { height: 1px; background: #2A2E38; margin: 6px 8px; }

QToolTip { background: #23262F; color: #E8E7E3; border: 1px solid #3A404E; border-radius: 6px; padding: 6px 9px; }

QCheckBox, QRadioButton { color: #C9C8C4; spacing: 8px; }
QCheckBox::indicator, QRadioButton::indicator { width: 15px; height: 15px; border: 1px solid #3A404E;
    border-radius: 4px; background: #171A21; }
QRadioButton::indicator { border-radius: 8px; }
QCheckBox::indicator:checked, QRadioButton::indicator:checked { background: #8C6BFF; border-color: #8C6BFF; }
QCheckBox::indicator:hover, QRadioButton::indicator:hover { border-color: #8C6BFF; }

QSlider::groove:horizontal { height: 4px; background: #2A2E38; border-radius: 2px; }
QSlider::sub-page:horizontal { background: #8C6BFF; border-radius: 2px; }
QSlider::handle:horizontal { width: 12px; height: 12px; margin: -5px 0; border-radius: 6px; background: #E8E7E3; }
QSlider::handle:horizontal:hover { background: #FFFFFF; }

QProgressBar { background: #22262F; border: 0; border-radius: 4px; height: 8px; text-align: center;
    color: #A7AAB5; font-size: 11px; }
QProgressBar::chunk { background: #8C6BFF; border-radius: 4px; }

QSplitter::handle { background: #22252D; }
QSplitter::handle:hover { background: #8C6BFF; }
QGroupBox { border: 1px solid #262A34; border-radius: 10px; margin-top: 14px; padding-top: 10px; }
QGroupBox::title { subcontrol-origin: margin; left: 12px; padding: 0 4px; color: #A7AAB5; }

QWidget#statusToast { background: #23262F; color: #E8E7E3; border: 1px solid #3A404E; border-radius: 8px;
    padding: 8px 14px; font-size: 12px; }

QFrame#archiveGlass { background: #15171D; border: 1px solid #262A34; border-radius: 12px; }
QFrame#archiveInspector { background: #171A21; border: 1px solid #262A34; border-radius: 12px; }
QFrame#recordPane { background: #15171D; border: 1px solid #262A34; border-radius: 12px; }
)");
}

QString chatDocumentCss() {
    return QStringLiteral(
        "body{color:#E8E7E3;font-family:'Resource Han Rounded CN';font-size:14px;}"
        "p{line-height:1.68;margin-top:6px;margin-bottom:10px;}"
        "a{color:#B7A4FF;text-decoration:none;}"
        "pre{white-space:pre-wrap;background:#181B22;padding:10px;border:1px solid #2A2E38;}"
        "code{font-family:Consolas;color:#D6CDFF;background:#1C1F27;}"
        "h3{font-size:15px;font-weight:600;color:#F2F1ED;margin-top:16px;margin-bottom:8px;}"
        "table{border-collapse:collapse;}td,th{padding:6px;border-bottom:1px solid #262A34;}"
        "hr{color:#262A34;background:#262A34;height:1px;border:0;}");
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
