#pragma once
#include "access.h"
#include <QtNetwork>
#include <functional>
class CloudSession : public QObject {
    Q_OBJECT
  public:
    using Done = std::function<void(QJsonValue, QString, int)>;
    explicit CloudSession(Store &store, QObject *parent = nullptr);
    ~CloudSession() override;
    bool signedIn() const { return !account_.isEmpty(); }
    Object account() const { return account_; }
    void enterLocalMode();
    bool isLocalMode() const { return account_.value("local_mode").toBool(); }
    QString accountScope() const {
        return account_.value("draft_scope").toString(account_.value("id").toString(account_.value("user_id").toString()));
    }
    Array models() const { return models_; }
    void login(const QString &user, const QString &password, QObject *context, Done done);
    void registerAccount(const QString &user, const QString &password, QObject *context, Done done);
    void logout(QObject *context, Done done);
    void refresh(QObject *context, Done done);
    void bindLicense(const QString &code, QObject *context, Done done);
    void synchronizeIdentity();
    void projectBudgets(const QString &projectId, QObject *context, Done done);
    void setProjectBudget(const QString &projectId, const Object &request, QObject *context, Done done);
    Object pendingProjectBudget(const QString &projectId, const QString &currency) const;
    Object cachedProjectBudgets(const QString &projectId) const;
    void invalidateProjectBudget(const QString &projectId);
    void request(const QByteArray &method, const QString &path, const QJsonValue &body, QObject *context,
                 Done done);
    QNetworkReply *streamAgentMessage(const QByteArray &body, const QByteArray &requestId);
    static void runProtocolTests(Array &checks);
    static QUrl serviceOrigin() { return QUrl(QStringLiteral(FBWX_CLOUD_ORIGIN)); }
  signals:
    void identityChanged();
    void transportEvent(const QString &path, const QString &event, int status);

  private:
    friend class Window;
    friend Array projectBudgetTests(const QString &, const QString &);
    Store &store_;
    QNetworkAccessManager network_;
    Object account_;
    Array models_;
    QMap<QString, Object> projectBudgetCache_;
    QUrl origin_;
    quint64 identityEpoch_ = 0;
    QString identityToken_;
    QString budgetCacheKey(const QString &projectId) const;
    void changeIdentity();
    void authenticate(const QString &path, const Object &credentials, QObject *context, Done done);
    void finish(QNetworkReply *reply, QObject *context, Done done, int attemptTimeoutMs = 0);
    QNetworkRequest makeRequest(const QString &path);
    void persistCookies(const Object &expected = {});
};
