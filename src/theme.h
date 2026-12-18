#pragma once

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QString>

class QApplication;
class QPainter;
class QRectF;

// Central Obsidian Studio design tokens for FBW-X OS.
// 4-tier velvet obsidian elevation ladder, restrained electric iris accent, crisp neo-grotesque typography.
namespace Theme {

inline const QColor canvas("#0A0B0F");
inline const QColor chrome("#0F1117");
inline const QColor surface("#13161F");
inline const QColor surfaceRaised("#181C27");
inline const QColor card("#141720");
inline const QColor cardHover("#1B1F2C");
inline const QColor border("#1E222F");
inline const QColor borderSubtle("#242938");
inline const QColor borderStrong("#363E54");

inline const QColor text("#F2F1EC");
inline const QColor textSecondary("#A4A8B8");
inline const QColor textMuted("#6B7082");

inline const QColor accent("#8B6DFF");
inline const QColor accentHover("#A086FF");
inline const QColor accentPressed("#704FEF");
inline const QColor accentSoft("#201B36");
inline const QColor accentText("#CFC3FF");

inline const QColor success("#3AD29F");
inline const QColor warning("#F5B84F");
inline const QColor danger("#FF6B78");
inline const QColor info("#63B3FF");

inline const QColor selection("#282147");

constexpr int radiusSmall = 7;
constexpr int radius = 11;
constexpr int radiusLarge = 15;

QString styleSheet();
QString chatDocumentCss();

void install(QApplication &app);
QFont uiFont(int pixelSize, int weight = QFont::Normal);
QFont displayFont(int pixelSize, int weight = QFont::DemiBold);
QFont monoFont(int pixelSize, int weight = QFont::Normal);

// Stroked 24x24 icon geometry, scaled into `box`.
void drawIcon(QPainter &painter, const QRectF &box, const QString &name, const QColor &color,
              qreal stroke = 1.65);
QIcon icon(const QString &name, const QColor &color = QColor("#F2F1EC"), int size = 20);

} // namespace Theme
