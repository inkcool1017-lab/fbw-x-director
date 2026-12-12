#pragma once

#include "production-overview.h"
#include <QImage>
#include <QWidget>

class QLabel;
class QScrollArea;

namespace ProductionOverview {
class SceneDeck final : public QWidget {
public:
    using EditShot = std::function<void(const Object &)>;
    using ReadImage = std::function<QImage(const QString &, const QSize &)>;

    SceneDeck(EditShot editShot, ReadImage readImage, QWidget *parent = nullptr);
    void setScene(const Scene *scene, const Array &shots);

private:
    EditShot editShot_;
    ReadImage readImage_;
    QLabel *title_;
    QLabel *summary_;
    QScrollArea *filmstrip_;
    Object sceneKey_;
};
}
