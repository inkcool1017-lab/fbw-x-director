#pragma once
#include "cloud.h"
#include <QtWidgets>
namespace CanvasCore {
Object fresh(const QString &name);
void validate(const Object &document);
Object operation(const Object &document, const QString &operation, const Object &args = {});
QByteArray renderLayout(Store &store, const QString &project, const Object &state, const QString &nodeId);
Object node(const Object &document, const QString &id);
Object add(Object document, const QString &type, const QPointF &position, const Object &data = {});
Object connect(Object document, const QString &source, const QString &target,
               const QString &role = "general");
Object remove(Object document, const QStringList &ids);
Object snapshot(const Object &document,const QString &id);
Object wanSnapshot(const Object &document, const QString &id);
Object saveWanPrompt(Object document, const QString &id, const QString &prompt, const QString &skillHash);
Object mergeState(const Object &base,const Object &local,const Object &remote);
QByteArray preserveMask(const QByteArray &generated,const QString &original,const QString &mask);
Object bind(Store &store, const QString &project, const QString &shot, const QString &media, bool storyboard);
} // namespace CanvasCore
class CanvasView;
class Engine;
class CanvasWorkspace : public QWidget {
    Q_OBJECT
  public:
    CanvasWorkspace(Store &store, Engine &engine, QWidget *parent = nullptr);
    ~CanvasWorkspace() override;
    void openProject(const QString &project, const QString &shot = {});
    Object document() const { return state_["document"].toObject(); }
    void setDocument(const Object &document);
    bool busy() const { return networkBusy_; }
    void runTests(const QString &directory, Array &checks);
  signals:
    void projectChanged();
    void accountRequested();
    void projectOpened(const QString &id);
    void queueRequested(const QString &type);

  private:
    Store &store_;
    Engine &engine_;
    QString project_, selected_, linkedShot_;
    Object state_;
    Object savedState_;
    bool conflict_=false;
    bool rebuilding_ = false, networkBusy_ = false, polling_ = false;
    CanvasView *view_;
    QGraphicsScene *scene_;
    QMap<QString, QGraphicsItem *> cards_;
    QUndoStack undo_;
    QTimer editTimer_, pollTimer_;
    QLabel *status_, *selectionTitle_, *preview_, *quote_;
    QLineEdit *name_;
    QPlainTextEdit *prompt_;
    QComboBox *model_, *size_, *format_, *mode_, *shots_, *role_;
    QDoubleSpinBox *seconds_;
    QListWidget *references_;
    QPushButton *generate_, *confirm_, *sync_, *request_;
    QCache<QString, QPixmap> thumbnails_{16384};
    Object pendingQuote_;
    QString pendingNode_, pendingSignature_;
    void commit(Object document, const QString &label);
    void persist();
    void rebuild(bool fit = false);
    void select(const QString &id);
    void editSelected();
    void updateModels();
    void updateModelOptions();
    void addNode(const QString &type);
    void connectSelected();
    void removeSelected();
    void importFiles(const QStringList &paths = {});
    void useProjectMedia();
    void importDocument();
    void exportDocument();
    void branch();
    void recipe();
    void contactSheet();
    void editLayout();
    void mask();
    void exportLayout();
    void adopt();
    void generate();
    void submit();
    void poll();
    void message(const QString &text, bool error = false);
    void safe(const std::function<void()> &action);
    QString localPath(const Object &node) const;
};
