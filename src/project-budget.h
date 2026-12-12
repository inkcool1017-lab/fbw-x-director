#pragma once
#include "cloud.h"
#include <QtWidgets>

// Historical type/API names retained only for read-only billing compatibility.
namespace ProjectBudget {
constexpr qint64 MaximumMicros = 9007199254740991LL;
qint64 parseAmount(const QString &text);
QString decimalAmount(qint64 micros);
QString displayAmount(const QJsonValue &value, const QString &currency);
Object row(const Object &snapshot, const QString &currency);
Object validateRow(const Object &value, const QString &currency);
Object validateSnapshot(const Object &value, const QString &projectId);
Object validateDirectorConfig(const Object &value);
}

class ProjectBudgetPanel final : public QWidget {
  public:
    ProjectBudgetPanel(CloudSession &cloud, QString projectId, QWidget *parent = nullptr,
                       std::function<void(const Object &)> applied = {}, bool useCached = false,
                       const QString &initialCurrency = {});
    void refresh();
    Object snapshot() const { return snapshot_; }
  private:
    CloudSession &cloud_;
    QString projectId_, accountScope_;
    Object snapshot_;
    QTableWidget *table_;
    QPushButton *refresh_;
    QLabel *status_;
    bool busy_ = false;
    void render();
};
Array projectBudgetTests(const QString &appRoot, const QString &skillRoot);
