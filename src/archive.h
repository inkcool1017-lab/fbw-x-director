#pragma once
#include "store.h"
#include <QtWidgets>
#include <QOpenGLWidget>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLBuffer>
#include <memory>
class Companion;

// Advance on completed GPU frames so high-refresh displays do not inherit the
// generic 16 ms widget-animation timer. No timer runs while the scene is idle.
class FrameMotion : public QVariantAnimation {
  public:
    void start() {
        QVariantAnimation::stop();
        active_ = true;
        clock_.start();
        setCurrentTime(0);
    }
    void stop() {
        active_ = false;
        QVariantAnimation::stop();
    }
    QAbstractAnimation::State state() const { return active_ ? Running : Stopped; }
    void advance() {
        if (!active_)
            return;
        int time = qMin(duration(), int(clock_.elapsed()));
        setCurrentTime(time);
        if (time >= duration())
            active_ = false;
    }

  private:
    bool active_ = false;
    QElapsedTimer clock_;
};

class Archive : public QOpenGLWidget, protected QOpenGLFunctions {
    Q_OBJECT
  public:
    explicit Archive(Store &store, QWidget *parent = nullptr);
    ~Archive() override;
    void setProjects(const Array &projects, const Object &current);
    void setConnection(const QString &text);
    void beginEntrance();
    void enterHome();
    bool entranceLocked() const;
    QRect loginPanelRect() const;
    friend class Window;
    friend Array companionTests(Archive &, const QString &);
    QVector<double> profileBuildMs, profilePaintTimes;
    quint64 paintedFrames = 0;
    bool profiling = false;
    QElapsedTimer profileClock;
  signals:
    void openProject(const QString &id);
    void projectChosen(const QString &id);
    void stageRequested(int stage);
    void importScript();
    void newProject();
    void settings();
    void loginReveal(const QRect &rectangle, double opacity);
    void entranceFinished();

  protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

  private:
    struct Plate {
        QPolygonF top, base, hit;
        double depth;
        int category, slot;
    };
    Store &store_;
    QHBoxLayout *toolsLayout_ = nullptr;
    QFrame *recentPanel_ = nullptr;
    QVBoxLayout *recentList_ = nullptr;
    QList<QWidget *> recentCards_;
    void rebuildRecentProjects();
    Array projects_;
    Array jobs_;
    Object current_;
    QList<Plate> plates_;
    QVector<Object> records(int category) const;
    int category_ = 1;
    QVector<int> selected_ = {0, 0, 0, 0};
    double cameraBank_ = 1, cameraSlot_ = 0;
    bool detailOpen_ = false;
    struct Vertex {
        float x, y, r, g, b, a, u, v;
    };
    QVector<Vertex> vertices_;
    QVector<Vertex> entranceVertices_;
    int homeVertexCount_ = 0;
    QVector<QVector<Object>> groups_;
    std::unique_ptr<QOpenGLShaderProgram> program_;
    QOpenGLBuffer buffer_{QOpenGLBuffer::VertexBuffer};
    bool geometryDirty_ = true;
    QImage labelAtlas_;
    QMap<QPair<int, int>, QRectF> labelCells_;
    unsigned int labelTexture_ = 0;
    int labelBucket_ = -1;
    bool labelsDirty_ = true, textureDirty_ = true;
    QString labelsSignature_;
    double startBank_ = 1, startSlot_ = 0, endBank_ = 1, endSlot_ = 0;
    bool pressed_ = false, dragging_ = false;
    int wheelUnits_ = 0;
    QPointF pressPoint_;
    double dragBank_ = 0, dragSlot_ = 0;
    QString renderer_;
    void cleanupGL();
    FrameMotion motion_;
    enum class EntranceStage { Ready, Login, Entering };
    EntranceStage entranceStage_ = EntranceStage::Ready;
    FrameMotion entranceMotion_;
    QTimer entranceDeadline_;
    double entranceProgress_ = 1;
    double entranceLoginOpacity_ = 0;
    QMap<QWidget *, QPoint> entrancePositions_;
    void applyEntranceProgress(double progress);
    void applyEntranceControls();
    double entranceBrand() const;
    QList<QWidget *> entranceControls() const;
    QFrame *tools_, *navigation_, *inspector_, *detail_;
    QWidget *rail_;
    QHBoxLayout *railLayout_;
    QLabel *overline_, *fileNumber_, *fileMeta_, *connection_;
    Companion *companion_ = nullptr;
    void layoutCompanion();
    QPushButton *left_, *right_, *read_, *close_, *chat_, *progress_;
    QList<QPushButton *> categoryButtons_;
    QPushButton *makeButton(const QString &text, QWidget *parent, const std::function<void()> &action);
    void layoutControls();
    void refreshRecords();
    void renderBackground();
    void rebuildLabels();
    void moveCamera(int category, int index, bool animate = true);
    void select(int index, bool animate = true);
    void changeCategory(int category);
    void showRecord();
    void closeRecord();
    void showIndex();
    void showReference();
};
