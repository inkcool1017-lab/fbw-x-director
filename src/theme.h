#pragma once

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QString>

class QApplication;
class QPainter;
class QRectF;

// Central design tokens for the FBW-X workbench.
// One dark surface family, one restrained purple accent, three text tiers.
namespace Theme {

inline const QColor canvas("#0F1014");
inline const QColor surface("#15171D");
inline const QColor surfaceRaised("#1A1D25");
inline const QColor card("#1E2129");
inline const QColor cardHover("#252935");
inline const QColor border("#282C36");
inline const QColor borderStrong("#3A404E");

inline const QColor text("#EDECE8");
inline const QColor textSecondary("#A7AAB5");
inline const QColor textMuted("#767A87");

inline const QColor accent("#8C6BFF");
inline const QColor accentHover("#9F84FF");
inline const QColor accentPressed("#7455E6");
inline const QColor accentSoft("#262039");
inline const QColor accentText("#C6B7FF");

inline const QColor success("#46D39A");
inline const QColor warning("#F0B65A");
inline const QColor danger("#FF6B72");
inline const QColor info("#66B2FF");

inline const QColor selection("#2E2749");

constexpr int radiusSmall = 6;
constexpr int radius = 10;
constexpr int radiusLarge = 14;

QString styleSheet();
QString chatDocumentCss();

void install(QApplication &app);
QFont uiFont(int pixelSize, int weight = QFont::Normal);
QFont monoFont(int pixelSize, int weight = QFont::Normal);

// Stroked 24x24 icon geometry, scaled into `box`.
void drawIcon(QPainter &painter, const QRectF &box, const QString &name, const QColor &color,
              qreal stroke = 1.7);
QIcon icon(const QString &name, const QColor &color = QColor("#EDECE8"), int size = 20);

} // namespace Theme
