#include "cloud.h"
#include "local-director-turn.h"
#include "access.h"
#include "license.h"
#include "project-budget.h"
#include <algorithm>
namespace {
constexpr int readRetryDelayMs = 250;
constexpr int directorConfigFirstAttemptMs = 8000;
constexpr qint64 maximumResponseBytes = 8 * 1024 * 1024;
class AccountRequest final : public QObject {
  public:
    using QObject::QObject;
    QNetworkRequest request;
    QByteArray method, body;
    Object session;
    QDeadlineTimer deadline;
    QPointer<QObject> context;
    CloudSession::Done done;
    std::function<void()> attempt;
    bool retried = false;
};
QString requestError(QNetworkReply *reply, const QJsonValue &value, int status) {
    const auto serverError = value.toObject().value("error").toString();
    if (!serverError.trimmed().isEmpty()) return Access::publicText(serverError);
    if (reply->property("accountResponseTooLarge").toBool()) return "服务响应超过大小限制";
    if (reply->property("accountDeadlineExpired").toBool()) return "服务请求超时，请重试";
    if (status == 401) return "请登录 FBW-X 账号";
    if (status == 403) return "服务拒绝了当前请求（HTTP 403）";
    if (status == 429) return "服务请求过于频繁，请稍后重试（HTTP 429）";
    if (status >= 500) return QString("服务暂时不可用，请稍后重试（HTTP %1）").arg(status);
    if (status >= 400) return QString("服务请求未通过校验（HTTP %1）").arg(status);
    if (status >= 300) return QString("账号服务重定向已被阻止（HTTP %1）").arg(status);
    switch (reply->error()) {
    case QNetworkReply::TimeoutError: return "服务请求超时，请重试";
    case QNetworkReply::HostNotFoundError: return "无法解析服务地址，请检查网络连接";
    case QNetworkReply::ConnectionRefusedError: return "无法连接服务，请稍后重试";
    case QNetworkReply::RemoteHostClosedError: return "服务连接意外中断，请重试";
    case QNetworkReply::SslHandshakeFailedError: return "安全连接未能建立，请检查网络后重试";
    case QNetworkReply::ProxyConnectionRefusedError:
    case QNetworkReply::ProxyConnectionClosedError:
    case QNetworkReply::ProxyNotFoundError:
    case QNetworkReply::ProxyTimeoutError:
    case QNetworkReply::ProxyAuthenticationRequiredError: return "代理连接失败，请检查代理连接";
    default: return "服务连接未完成，请检查网络后重试";
    }
}
class SessionCookies : public QNetworkCookieJar {
  public:
    using QNetworkCookieJar::QNetworkCookieJar;
    QByteArray serialize() const {
        QByteArray bytes;
        for (const auto &c : allCookies())
            bytes += c.toRawForm() + "\n";
        return bytes;
    }
    void restore(const QByteArray &bytes) {
        QList<QNetworkCookie> list;
        for (const auto &line : bytes.split('\n'))
            list.append(QNetworkCookie::parseCookies(line));
        setAllCookies(list);
    }
    void clear() { setAllCookies({}); }
};
} // namespace
CloudSession::CloudSession(Store &store, QObject *parent)
    : QObject(parent), store_(store), origin_(QStringLiteral(FBWX_CLOUD_ORIGIN)) {
    auto jar = new SessionCookies(&network_);
    network_.setCookieJar(jar);
    auto saved = store_.setting("canvas-session");
    if (saved.value("identity_epoch").toString().isEmpty()) {
        auto migrated = saved;
        migrated["identity_epoch"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
        store_.compareSetSetting("canvas-session", saved, migrated);
        saved = store_.setting("canvas-session");
    }
    identityToken_ = saved.value("identity_epoch").toString();
    if (identityToken_.isEmpty()) throw Failure("账号会话迁移未完成，请重试");
    jar->restore(QByteArray::fromBase64(saved.value("cookies").toString().toLatin1()));
    if (!saved.value("cookies").toString().isEmpty())
        QTimer::singleShot(0, this, [this] { refresh(this, [](QJsonValue, QString, int) {}); });
}
CloudSession::~CloudSession() {
    for (auto reply : network_.findChildren<QNetworkReply *>()) {
        reply->disconnect(this);
        reply->abort();
    }
}
void CloudSession::enterLocalMode() {
    account_ = Object{{"id", "local"}, {"user_id", "local"}, {"draft_scope", "local"},
                      {"display_name", "本地用户"}, {"local_mode", true}};
    const auto saved = store_.setting("canvas-session");
    auto updated = saved;
    updated["account_id"] = "local";
    updated["draft_scope"] = "local";
    updated["local_mode"] = true;
    updated["cookies"] = QString();
    if (auto jar = static_cast<SessionCookies *>(network_.cookieJar())) jar->clear();
    store_.compareSetSetting("canvas-session", saved, updated);
    emit identityChanged();
}
QNetworkRequest CloudSession::makeRequest(const QString &path) {
    if (!path.startsWith("/api/") || path.contains("..") || path.contains('\\') || path.contains('?') ||
        path.contains('#'))
        throw Failure("服务请求路径无效");
    QNetworkRequest request(origin_.resolved(QUrl(path)));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setRawHeader("Origin", origin_.toString(QUrl::RemovePath | QUrl::StripTrailingSlash).toUtf8());
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(180000);
    if (path.startsWith("/api/auth/") || path == "/api/account" || path == "/api/desktop/capabilities" ||
        path == "/api/desktop/license" || path == "/api/desktop/director/config" ||
        path == "/api/desktop/support/reports" || path.endsWith("/budget"))
        request.setTransferTimeout(20000);
    return request;
}
QNetworkReply *CloudSession::streamAgentMessage(const QByteArray &body, const QByteArray &requestId) {
    synchronizeIdentity();
    if (!signedIn()) throw Failure("请先登录工作区");
    auto request = makeRequest("/api/desktop/agent/messages");
    Access::checkTestNetwork(request.url());
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("Accept", "text/event-stream");
    request.setRawHeader("X-FBW-Request-Id", requestId);
    auto reply = network_.post(request, body);
    reply->setReadBufferSize(256 * 1024);
    return reply;
}
void CloudSession::persistCookies(const Object &expected) {
    const auto current = expected.isEmpty() ? store_.setting("canvas-session") : expected;
    if (current["identity_epoch"] != identityToken_) return;
    auto updated = current;
    updated["cookies"] = QString::fromLatin1(static_cast<SessionCookies *>(network_.cookieJar())->serialize().toBase64());
    store_.compareSetSetting("canvas-session", current, updated);
}
void CloudSession::finish(QNetworkReply *reply, QObject *context, Done done, int attemptTimeoutMs) {
    QPointer<QObject> alive(context);
    const auto path = reply->request().url().path();
    emit transportEvent(path, "requested", 0);
    connect(reply, &QNetworkReply::encrypted, this, [this, path] { emit transportEvent(path, "encrypted", 0); });
    connect(reply, &QNetworkReply::socketStartedConnecting, this, [this, path] { emit transportEvent(path, "connecting", 0); });
    connect(reply, &QNetworkReply::errorOccurred, this, [this, path](QNetworkReply::NetworkError error) {
        emit transportEvent(path, "network_error", int(error));
    });
    const auto timeout = attemptTimeoutMs > 0 ? attemptTimeoutMs : reply->request().transferTimeout();
    QTimer::singleShot(timeout, reply, [this, reply, path] {
        if (!reply->isFinished()) {
            emit transportEvent(path, "deadline", 0);
            reply->setProperty("accountDeadlineExpired", true);
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 current, qint64) {
        if (current > maximumResponseBytes) {
            reply->setProperty("accountResponseTooLarge", true);
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, alive, done, path] {
        emit transportEvent(path, "finished", reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt());
        if (reply->property("identityEpoch").toULongLong() != identityEpoch_ ||
            store_.setting("canvas-session")["identity_epoch"] != identityToken_) {
            reply->deleteLater();
            if (alive) done({}, "账号会话已变化，请重试", 409);
            return;
        }
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        auto bytes = reply->readAll();
        if (bytes.size() > maximumResponseBytes) reply->setProperty("accountResponseTooLarge", true);
        const bool oversized = reply->property("accountResponseTooLarge").toBool();
        auto document = oversized ? QJsonDocument() : QJsonDocument::fromJson(bytes);
        QJsonValue value = document.isArray() ? QJsonValue(document.array()) : QJsonValue(document.object());
        QString error;
        if (oversized || reply->property("accountDeadlineExpired").toBool() ||
            status < 200 || status >= 300 || reply->error() != QNetworkReply::NoError)
            error = requestError(reply, value, status);
        else if (document.isNull() && reply->operation() != QNetworkAccessManager::HeadOperation)
            error = "账号服务返回了无效数据";
        if (status == 401) {
            static_cast<SessionCookies *>(network_.cookieJar())->clear();
            changeIdentity();
        }
        if (!reply->property("skipCookiePersistence").toBool())
            persistCookies(reply->property("sessionSnapshot").toJsonObject());
        reply->deleteLater();
        if (alive)
            done(value, error, status);
    });
}
void CloudSession::request(const QByteArray &method, const QString &path, const QJsonValue &body,
                           QObject *context, Done done) {
    synchronizeIdentity();
    const auto snapshot = store_.setting("canvas-session");
    if (snapshot["identity_epoch"] != identityToken_) {
        if (context) done({}, "账号会话已变化，请重试", 409);
        return;
    }
    const auto request = makeRequest(path);
    auto pending = new AccountRequest(this);
    pending->request = request;
    pending->method = method;
    pending->session = snapshot;
    pending->deadline = QDeadlineTimer(pending->request.transferTimeout());
    pending->context = context;
    pending->done = std::move(done);
    if (method != "GET" && method != "HEAD") {
        pending->request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        pending->body = body.isUndefined() || body.isNull() ? QByteArray() : json(body);
    }
    if (context) connect(context, &QObject::destroyed, pending, &QObject::deleteLater);
    auto complete = [pending](QJsonValue value, QString error, int status) {
        auto done = std::move(pending->done);
        const bool alive = !pending->context.isNull();
        pending->deleteLater();
        if (alive && done) done(value, error, status);
    };
    const bool directorConfig = method == "GET" && path == "/api/desktop/director/config";
    pending->attempt = [this, pending, complete, directorConfig] {
        if (!pending->context) { pending->deleteLater(); return; }
        const auto current = store_.setting("canvas-session");
        const auto sameIdentity = [&](const Object &saved) {
            return saved["identity_epoch"] == pending->session["identity_epoch"] &&
                (pending->session["account_id"].toString().isEmpty() || saved["account_id"] == pending->session["account_id"]);
        };
        if (!sameIdentity(current)) { complete({}, "账号会话已变化，请重试", 409); return; }
        if (pending->deadline.hasExpired()) { complete({}, "服务请求超时，请重试", 0); return; }
        auto request = pending->request;
        const auto remaining = int(pending->deadline.remainingTime());
        request.setTransferTimeout(remaining);
        const auto attemptTimeout = directorConfig && !pending->retried ? qMin(remaining, directorConfigFirstAttemptMs) : 0;
        try { Access::checkTestNetwork(request.url()); }
        catch (const Failure &error) { complete({}, QString::fromUtf8(error.what()), 0); return; }
        Access::recordTestNetworkFactory(request.url());
        static_cast<SessionCookies *>(network_.cookieJar())->restore(QByteArray::fromBase64(current["cookies"].toString().toLatin1()));
        QNetworkReply *reply;
        if (pending->method == "GET") reply = network_.get(request);
        else if (pending->method == "HEAD") reply = network_.head(request);
        else reply = network_.sendCustomRequest(request, pending->method, pending->body);
        reply->setProperty("identityEpoch", QVariant::fromValue<qulonglong>(identityEpoch_));
        reply->setProperty("sessionSnapshot", current);
        finish(reply, pending, [this, pending, complete, directorConfig, reply = QPointer<QNetworkReply>(reply)](QJsonValue value, QString error, int status) {
            if (!pending->context) { pending->deleteLater(); return; }
            const auto current = store_.setting("canvas-session");
            if (status != 401 && (current["identity_epoch"] != pending->session["identity_epoch"] ||
                (!pending->session["account_id"].toString().isEmpty() && current["account_id"] != pending->session["account_id"]))) {
                complete({}, "账号会话已变化，请重试", 409); return;
            }
            const bool transientNetwork = reply && status == 0 && QList<QNetworkReply::NetworkError>{
                QNetworkReply::RemoteHostClosedError, QNetworkReply::TimeoutError,
                QNetworkReply::TemporaryNetworkFailureError}.contains(reply->error());
            const bool transientStatus = status == 502 || status == 503 || status == 504;
            const bool attemptTimedOut = reply && reply->property("accountDeadlineExpired").toBool();
            if (pending->method == "GET" && !pending->retried && !error.isEmpty() &&
                (transientNetwork || transientStatus || (directorConfig && attemptTimedOut && !status)) &&
                pending->deadline.remainingTime() > readRetryDelayMs && reply &&
                reply->error() != QNetworkReply::SslHandshakeFailedError &&
                !reply->property("accountResponseTooLarge").toBool() && (!attemptTimedOut || directorConfig)) {
                pending->retried = true;
                QTimer::singleShot(readRetryDelayMs, pending, [pending] { pending->attempt(); });
                return;
            }
            complete(value, error, status);
        }, attemptTimeout);
    };
    pending->attempt();
}
void CloudSession::synchronizeIdentity() {
    const auto saved = store_.setting("canvas-session");
    if (saved["identity_epoch"] == identityToken_) return;
    ++identityEpoch_;
    identityToken_ = saved["identity_epoch"].toString();
    static_cast<SessionCookies *>(network_.cookieJar())->restore(QByteArray::fromBase64(saved["cookies"].toString().toLatin1()));
    for (auto reply : network_.findChildren<QNetworkReply *>())
        if (!reply->isFinished()) reply->abort();
    account_ = {};
    models_ = {};
    projectBudgetCache_.clear();
    Access::setServerCapabilities({});
    emit identityChanged();
}
void CloudSession::changeIdentity() {
    ++identityEpoch_;
    identityToken_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
    store_.setSetting("canvas-session", {{"identity_epoch", identityToken_}});
    for (auto reply : network_.findChildren<QNetworkReply *>())
        if (!reply->isFinished()) reply->abort();
    account_ = {};
    models_ = {};
    projectBudgetCache_.clear();
    store_.setSetting("desktop-media-catalog", {});
    Access::setServerCapabilities({});
    emit identityChanged();
}
void CloudSession::login(const QString &user, const QString &password, QObject *context, Done done) {
    authenticate("/api/auth/login", {{"username", user}, {"password", password}}, context, std::move(done));
}
void CloudSession::registerAccount(const QString &user, const QString &password, QObject *context, Done done) {
    const auto username = user.trimmed().toLower();
    if (!QRegularExpression("^[a-z0-9][a-z0-9_.@+-]{2,63}$").match(username).hasMatch()) {
        if (context) done({}, "账号须为 3–64 个英文字母、数字或邮箱字符", 400);
        return;
    }
    if (password.size() < 12 || password.size() > 256) {
        if (context) done({}, "密码须为 12–256 个字符", 400);
        return;
    }
    authenticate("/api/auth/register", {{"username", username}, {"password", password}}, context, std::move(done));
}
void CloudSession::authenticate(const QString &path, const Object &credentials, QObject *context, Done done) {
    changeIdentity();
    static_cast<SessionCookies *>(network_.cookieJar())->clear();
    persistCookies();
    request("POST", path, credentials, context,
            [this, context, done, path](QJsonValue v, QString e, int s) {
                if (!e.isEmpty()) {
                    if (path == "/api/auth/login" && s == 0 && e.contains("超时"))
                        e = "登录请求超时，请重试";
                    done(v, e, s);
                    return;
                }
                if (path == "/api/auth/register") {
                    if (!v.toObject()["ok"].toBool()) {
                        done({}, "注册回执尚未核实，请返回登录并使用相同账号核对", 502);
                        return;
                    }
                    refresh(context, [done](QJsonValue value, QString error, int status) {
                        if (!error.isEmpty()) error = "账号已创建，登录状态尚未恢复。请返回登录，使用相同账号和密码核对。" + error;
                        done(value, error, status);
                    });
                } else refresh(context, [done](QJsonValue value, QString error, int status) {
                    if (status == 0 && error.contains("超时")) error = "登录已送达，读取账号会话超时，请重试";
                    done(value, error, status);
                });
            });
}
void CloudSession::logout(QObject *context, Done done) {
    const auto oldCookies = QByteArray::fromBase64(store_.setting("canvas-session")["cookies"].toString().toLatin1());
    changeIdentity();
    static_cast<SessionCookies *>(network_.cookieJar())->restore(oldCookies);
    const auto epoch = identityEpoch_;
    auto request = makeRequest("/api/auth/logout");
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    auto reply = network_.post(request, json(Object{}));
    reply->setProperty("identityEpoch", QVariant::fromValue<qulonglong>(identityEpoch_));
    reply->setProperty("sessionSnapshot", store_.setting("canvas-session"));
    reply->setProperty("skipCookiePersistence", true);
    finish(reply, context, [this, done, epoch](QJsonValue v, QString e, int s) {
        if (epoch != identityEpoch_) { done({}, "账号会话已变化，请重试", 409); return; }
        static_cast<SessionCookies *>(network_.cookieJar())->clear();
        persistCookies();
        account_ = {};
        models_ = {};
        Access::setServerCapabilities({});
        emit identityChanged();
        done(v, e, s);
    });
}
void CloudSession::bindLicense(const QString &code, QObject *context, Done done) {
    Object identity;
    try { identity = DirectorLicense::verify(code); }
    catch (const Failure &error) { done({}, QString::fromUtf8(error.what()), 400); return; }
    const auto scope = accountScope();
    if (!signedIn() || scope.isEmpty()) { done({}, "请先登录需要绑定的账号", 401); return; }
    const auto matches = [this, scope, identity](const QJsonValue &value) {
        const auto result = value.toObject();
        const auto license = result.value("license").toObject();
        const auto owner = account_.value("draft_scope").toString();
        return accountScope() == scope && !result.value("account_id").toString().isEmpty() &&
            (owner.isEmpty() ? result.value("account_id") == scope : result.value("draft_scope") == owner) &&
            result.value("bound").toBool() && license.value("id") == identity.value("id") &&
            license.value("expires_at") == identity.value("expires_at") &&
            Access::publicText(license.value("display_name").toString()) == identity.value("display_name");
    };
    const auto finish = [this, code, identity, matches, done](QJsonValue value, QString error, int http) {
        if (error.isEmpty() && !matches(value)) error = "授权绑定回执尚未完整，请重新核对";
        if (error.isEmpty()) {
            const auto reply = value.toObject();
            try {
                store_.setSetting("desktop-license", {{"code", code.trimmed()}, {"identity", identity},
                    {"binding", Object{{"account_id", reply["account_id"]}, {"owner_scope", account_.value("draft_scope")},
                        {"license_id", identity["id"]}, {"expires_at", identity["expires_at"]}}}});
            } catch (const std::exception &) {
                error = "授权已绑定，本机暂时无法保存。请检查磁盘空间后重试。";
            }
        }
        done(value, error, http);
    };
    request("GET", "/api/desktop/license", {}, context, [this, code, context, matches, finish](QJsonValue value, QString error, int http) {
        if (!error.isEmpty() || matches(value)) {
            finish(value, error.isEmpty() ? QString{} : "读取授权状态失败 · " + error, http);
            return;
        }
        request("POST", "/api/desktop/license/bind", Object{{"code", code.trimmed()}}, context,
            [this, context, matches, finish](QJsonValue reply, QString problem, int status) {
                if (problem.isEmpty() || (status != 0 && status < 500)) {
                    finish(reply, problem.isEmpty() ? QString{} : "授权绑定失败 · " + problem, status);
                    return;
                }
                request("GET", "/api/desktop/license", {}, context, [matches, finish](QJsonValue saved, QString error, int lookup) {
                    if (error.isEmpty() && matches(saved)) finish(saved, {}, lookup);
                    else finish(saved, "账号已登录，暂无法确认授权绑定结果，请重试。", lookup);
                });
            });
    });
}
namespace {
QString budgetPath(const QString &project) {
    if (!QRegularExpression("^[A-Za-z0-9_-]{1,100}$").match(project).hasMatch()) throw Failure("项目费用记录编号无效");
    return "/api/desktop/projects/" + project + "/budget";
}
}
Object CloudSession::pendingProjectBudget(const QString &project, const QString &currency) const {
    Q_UNUSED(project); Q_UNUSED(currency);
    // Historical settings are retained on disk, but retired cap writes are never resumed.
    return {};
}
QString CloudSession::budgetCacheKey(const QString &project) const {
    return identityToken_ + "/" + store_.setting("canvas-session").value("account_id").toString() + "/" + project;
}
Object CloudSession::cachedProjectBudgets(const QString &project) const {
    if (store_.setting("canvas-session").value("identity_epoch") != identityToken_) return {};
    return projectBudgetCache_.value(budgetCacheKey(project));
}
void CloudSession::invalidateProjectBudget(const QString &project) { projectBudgetCache_.remove(budgetCacheKey(project)); }
void CloudSession::projectBudgets(const QString &project, QObject *context, Done done) {
    synchronizeIdentity();
    if (store_.setting("canvas-session").value("account_id").toString().isEmpty()) { if (context) done({}, "请登录后读取项目费用", 401); return; }
    const auto cacheKey = budgetCacheKey(project);
    request("GET", budgetPath(project), {}, context, [this, project, done, cacheKey](QJsonValue value, QString error, int status) {
        if (error.isEmpty()) try {
            if (budgetCacheKey(project) != cacheKey) throw Failure("账号状态已变化，请重新读取项目费用");
            value = ProjectBudget::validateSnapshot(value.toObject(), project); projectBudgetCache_[cacheKey] = value.toObject();
        }
        catch (const Failure &failure) { error = QString::fromUtf8(failure.what()); }
        done(value, error, status);
    });
}
void CloudSession::setProjectBudget(const QString &project, const Object &change, QObject *context, Done done) {
    Q_UNUSED(project); Q_UNUSED(change);
    // Compatibility tombstone: no POST, no pending write/replay, no change to historical data.
    if (context) done(Object{{"code", "PROJECT_BUDGET_RETIRED"}}, "项目费用按实际使用记录。", 410);
}
void CloudSession::refresh(QObject *context, Done done) {
    synchronizeIdentity();
    const auto epoch = identityEpoch_;
    request("GET", "/api/account", {}, context,
            [this, context, done, epoch](QJsonValue v, QString e, int s) {
                if (!e.isEmpty()) {
                    done(v, e, s);
                    return;
                }
                if (epoch != identityEpoch_) { done({}, "账号会话已变化，请重试", 409); return; }
                auto root = v.toObject();
                account_ = root.contains("account")?root["account"].toObject():root;
                const auto accountId = accountScope();
                if (accountId.isEmpty()) {
                    account_ = {};
                    done({}, "账号服务返回的身份信息不完整", 502);
                    return;
                }
                const auto saved = store_.setting("canvas-session");
                auto verified = saved;
                verified["account_id"] = accountId;
                if (saved["identity_epoch"] != identityToken_ || !store_.compareSetSetting("canvas-session", saved, verified)) {
                    account_ = {};
                    done({}, "账号会话已变化，请重试", 409);
                    return;
                }
                models_ = {};
                Access::setServerCapabilities({});
                emit identityChanged();
                // This capability is distinct from commerce administration and is never inferred from local
                // settings.
                request("GET", "/api/desktop/capabilities", {}, this,
                        [this, epoch](QJsonValue value, QString error, int) {
                            if (epoch != identityEpoch_) return;
                            Access::setServerCapabilities(error.isEmpty() ? value.toObject() : Object{});
                            emit identityChanged();
                        });
                if (!LocalDirectorTurn::selected(store_)) request("GET", "/api/desktop/media/catalog", {}, this,
                        [this, epoch](QJsonValue value, QString error, int) {
                            if (epoch != identityEpoch_) return;
                            const auto result = value.toObject();
                            if (!error.isEmpty() || !result["models"].isArray()) return;
                            models_ = result["models"].toArray();
                            store_.setSetting("desktop-media-catalog", {{"models", models_}, {"at", nowSeconds()},
                                {"identity_epoch", identityToken_}});
                            emit identityChanged();
                        });
                done(v, {}, s);
            });
}
void CloudSession::runProtocolTests(Array &checks) {
    QTemporaryDir temporary;
    Store data(temporary.path());
    CloudSession session(data);
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost)) {
        checks.append(Object{{"name", "云端契约测试服务"}, {"passed", false}});
        return;
    }
    session.origin_ = QUrl(QString("http://127.0.0.1:%1").arg(server.serverPort()));
    bool authenticated = false, originCorrect = false, receivedPassword = false;
    bool registrationRefreshFailure = false;
    int registrationRequests = 0;
    bool delayCapabilities = false, delayLogout = false;
    int redirectHits = 0, capabilityRequests = 0;
    int probeStatus = 200, probeRequests = 0;
    QByteArray probeMethod, probeBody;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        while (auto socket = server.nextPendingConnection()) {
            auto buffer = std::make_shared<QByteArray>();
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket, buffer] {
                *buffer += socket->readAll();
                int split = buffer->indexOf("\r\n\r\n");
                if (split < 0)
                    return;
                auto headers = buffer->left(split);
                auto match =
                    QRegularExpression("content-length: (\\d+)", QRegularExpression::CaseInsensitiveOption)
                        .match(QString::fromLatin1(headers));
                int length = match.hasMatch() ? match.captured(1).toInt() : 0;
                if (buffer->size() < split + 4 + length)
                    return;
                auto path = headers.split(' ').value(1);
                auto input = QJsonDocument::fromJson(buffer->mid(split + 4, length)).object();
                int status = 200;
                QJsonValue body = Object{};
                QByteArray extra;
                originCorrect |= headers.toLower().contains("origin: " + session.origin_.toString().toUtf8());
                if (path == "/api/fixture-stall") return;
                if (path == "/api/fixture-probe") {
                    ++probeRequests;
                    probeMethod = headers.split(' ').value(0);
                    probeBody = buffer->mid(split + 4, length);
                    status = probeStatus;
                    body = Object{{"ok", true}};
                } else if (path == "/api/auth/login") {
                    receivedPassword = input["password"] == "fixture-password-only";
                    authenticated = receivedPassword;
                    extra = "Set-Cookie: fixture-session=local-only; Path=/; HttpOnly\r\n";
                    body = Object{{"ok", true}};
                } else if (path == "/api/auth/register") {
                    ++registrationRequests;
                    if (input["username"] == "existing-fixture") {
                        status = 409;
                        body = Object{{"error", "该账号无法注册，请使用其他账号或登录"}};
                    } else {
                        authenticated = input["password"] == "fixture-registration-password" &&
                            (input["username"] == "new-fixture" || input["username"] == "refresh-fixture");
                        extra = "Set-Cookie: fixture-session=local-only; Path=/; HttpOnly\r\n";
                        body = Object{{"ok", authenticated}};
                    }
                } else if (path == "/api/account") {
                    if (registrationRefreshFailure) {
                        status = 503;
                        body = Object{{"error", "隔离账号刷新暂不可用"}};
                    } else if (!authenticated || !headers.contains("fixture-session=local-only")) {
                        status = 401;
                        body = Object{{"error", "请登录"}};
                    } else
                        body = Object{
                            {"account", Object{{"id", "fixture-account"}, {"display_name", "契约验证账号"}}},
                            {"providers",
                             Object{{"models",
                                     Array{Object{{"id", "fixture-image"},
                                                  {"name", "测试图像"},
                                                  {"output", "image"},
                                                  {"presets", Array{Object{{"id", "wide"},
                                                                           {"label", "横屏"},
                                                                           {"size", "1280x720"},
                                                                           {"aspect_ratio", "16:9"}}}}}}}}}};
                } else if (path == "/api/desktop/capabilities") {
                    ++capabilityRequests;
                    body = Object{{"authenticated", authenticated},
                                  {"admin", true},
                                  {"capabilities", delayCapabilities ? Array{"developer.full"} : Array{}}};
                } else if (path == "/api/desktop/media/catalog")
                    body = Object{{"models", Array{Object{{"id", "fixture-image"},
                                                          {"name", "公开图像模型"},
                                                          {"output", "image"}}}}};
                else if (path == "/api/auth/logout") {
                    authenticated = false;
                    body = Object{{"ok", true}};
                } else if (path == "/api/redirect") {
                    ++redirectHits;
                    status = 302;
                    extra = "Location: https://untrusted.invalid/api/capture\r\n";
                } else {
                    status = 409;
                    body = Object{{"error", "画布已有更新"}};
                }
                auto bytes = json(body);
                const auto response = "HTTP/1.1 " + QByteArray::number(status) +
                                      " Test\r\nContent-Type: application/json\r\n" + extra +
                                      "Content-Length: " + QByteArray::number(bytes.size()) +
                                      "\r\nConnection: close\r\n\r\n" + bytes;
                auto send = [socket = QPointer<QTcpSocket>(socket), response] {
                    if (socket) {
                        socket->write(response);
                        socket->disconnectFromHost();
                    }
                };
                if ((path == "/api/desktop/capabilities" && delayCapabilities) ||
                    (path == "/api/auth/logout" && delayLogout))
                    QTimer::singleShot(160, socket, send);
                else
                    send();
            });
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        }
    });
    auto await = [&](const std::function<void(Done)> &invoke) {
        auto result = std::make_shared<Object>();
        QEventLoop loop;
        auto called = std::make_shared<bool>(false);
        QTimer timeout;
        timeout.setSingleShot(true);
        QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
        invoke([result, called, waiting = QPointer<QEventLoop>(&loop)](QJsonValue value, QString error, int status) {
            *result = {{"value", value}, {"error", error}, {"status", status}};
            *called = true;
            if (waiting) waiting->quit();
        });
        timeout.start(5000);
        if (!*called)
            loop.exec();
        return *result;
    };
    auto test = [&](QString name, bool ok) { checks.append(Object{{"name", name}, {"passed", ok}}); };
    {
        class FinishedLargeReply final : public QNetworkReply {
            QByteArray body_ = QByteArray(maximumResponseBytes + 1, ' ');
            qint64 offset_ = 0;
          public:
            explicit FinishedLargeReply(const QNetworkRequest &request, QObject *parent) : QNetworkReply(parent) {
                setRequest(request); setUrl(request.url()); setOperation(QNetworkAccessManager::GetOperation);
                setAttribute(QNetworkRequest::HttpStatusCodeAttribute, 200);
                open(QIODevice::ReadOnly); setFinished(true);
                QTimer::singleShot(0, this, [this] { emit downloadProgress(body_.size(), body_.size()); emit finished(); });
            }
            void abort() override {}
            qint64 bytesAvailable() const override { return body_.size() - offset_ + QNetworkReply::bytesAvailable(); }
          protected:
            qint64 readData(char *target, qint64 maximum) override {
                const auto count = qMin(maximum, body_.size() - offset_);
                if (count <= 0) return -1;
                std::copy_n(body_.constData() + offset_, count, target); offset_ += count;
                return count;
            }
        };
        const auto oversized = await([&](Done done) {
            auto reply = new FinishedLargeReply(session.makeRequest("/api/fixture-complete-oversized"), &session);
            reply->setProperty("identityEpoch", QVariant::fromValue<qulonglong>(session.identityEpoch_));
            reply->setProperty("sessionSnapshot", data.setting("canvas-session"));
            session.finish(reply, &session, done);
        });
        test("已完成HTTP200超大响应在abort无效时仍明确拒绝且不解析", oversized["status"] == 200 &&
            oversized["error"].toString().contains("大小限制") && oversized["value"].toObject().isEmpty());
    }
    test("空登录记录初始化有效身份代次", !session.identityToken_.isEmpty() &&
        data.setting("canvas-session")["identity_epoch"] == session.identityToken_);
    {
        QTemporaryDir legacyDirectory;
        Store legacyData(legacyDirectory.path());
        const auto encryptedCookie = QString::fromLatin1(QByteArray("fixture-session=local-only; Path=/\n").toBase64());
        legacyData.setSetting("canvas-session", {{"cookies", encryptedCookie}});
        CloudSession migrated(legacyData);
        test("旧版仅有加密Cookie的记录可迁移且保留凭据", !migrated.identityToken_.isEmpty() &&
            legacyData.setting("canvas-session")["identity_epoch"] == migrated.identityToken_ &&
            legacyData.setting("canvas-session")["cookies"] == encryptedCookie);
    }
    auto denied = await([&](Done done) { session.refresh(&session, done); });
    test("未登录账号读取受拒绝", denied["status"] == 401 && !session.signedIn());
    const auto beforeInvalidRegistration = session.identityToken_;
    const auto invalidRegistration = await([&](Done done) { session.registerAccount("错误账号", "fixture-registration-password", &session, done); });
    const auto shortRegistrationPassword = await([&](Done done) { session.registerAccount("new-fixture", "short", &session, done); });
    test("注册参数按账号服务规范验证且不派发请求或切换身份", invalidRegistration["status"] == 400 &&
        shortRegistrationPassword["status"] == 400 && registrationRequests == 0 && session.identityToken_ == beforeInvalidRegistration);
    const auto registered = await([&](Done done) { session.registerAccount("  NEW-FIXTURE  ", "fixture-registration-password", &session, done); });
    test("注册复用真实会话刷新并获得普通账号", registered["status"] == 200 && session.signedIn() &&
        registrationRequests == 1 && session.account()["id"] == "fixture-account" &&
        Access::developerTools() == Access::developmentBuild());
    const auto duplicate = await([&](Done done) { session.registerAccount("existing-fixture", "fixture-registration-password", &session, done); });
    test("重复注册保留服务端错误且不自动再派发", duplicate["status"] == 409 &&
        duplicate["error"].toString().contains("登录") && registrationRequests == 2 && !session.signedIn());
    registrationRefreshFailure = true;
    const auto refreshFailed = await([&](Done done) { session.registerAccount("refresh-fixture", "fixture-registration-password", &session, done); });
    test("注册成功后刷新失败指向登录恢复且保留原注册次数", refreshFailed["status"] == 503 &&
        refreshFailed["error"].toString().contains("账号已创建") && registrationRequests == 3 && !session.signedIn());
    registrationRefreshFailure = false;
    auto login = await([&](Done done) { session.login("fixture", "fixture-password-only", &session, done); });
    test("原生账号登录及来源校验",
         login["status"] == 200 && session.signedIn() && originCorrect && receivedPassword);
    {
        const auto get = await([&](Done done) { session.request("GET", "/api/fixture-probe", Object{{"ignored", true}}, &session, done); });
        const bool getBodyEmpty = probeMethod == "GET" && probeBody.isEmpty();
        const auto head = await([&](Done done) { session.request("HEAD", "/api/fixture-probe", Object{{"ignored", true}}, &session, done); });
        test("账号GET和HEAD按原生方法发送空正文且HEAD允许空回执", get["status"] == 200 &&
            get["error"].toString().isEmpty() && getBodyEmpty && head["status"] == 200 &&
            head["error"].toString().isEmpty() && probeMethod == "HEAD" && probeBody.isEmpty());
        probeStatus = 503;
        const auto beforePost = probeRequests;
        const auto post = await([&](Done done) { session.request("POST", "/api/fixture-probe", Object{{"write", true}}, &session, done); });
        test("临时HTTP失败不会自动重放账号写请求且提示真实状态", probeRequests == beforePost + 1 &&
            probeMethod == "POST" && QJsonDocument::fromJson(probeBody).object()["write"] == true &&
            post["status"] == 503 && post["error"].toString().contains("HTTP 503"));
        probeStatus = 403;
        const auto beforeDenied = probeRequests;
        const auto denied = await([&](Done done) { session.request("GET", "/api/fixture-probe", {}, &session, done); });
        test("账号读取403直接返回且保留会话", denied["status"] == 403 && probeRequests == beforeDenied + 1 && session.signedIn());
        probeStatus = 503;
        const auto original = data.setting("canvas-session");
        const auto beforeOwnerChange = probeRequests;
        const auto changedOwner = await([&](Done done) {
            session.request("GET", "/api/fixture-probe", {}, &session, done);
            QTimer::singleShot(50, &session, [&] {
                auto changed = data.setting("canvas-session"); changed["account_id"] = "other-fixture-owner";
                data.setSetting("canvas-session", changed);
            });
        });
        data.setSetting("canvas-session", original);
        test("GET重试前同代次换账号中止原请求", changedOwner["status"] == 409 && probeRequests == beforeOwnerChange + 1);
        auto context = new QObject;
        bool destroyedContextCalled = false;
        const auto beforeDestroy = probeRequests;
        session.request("GET", "/api/fixture-probe", {}, context,
            [&](QJsonValue, QString, int) { destroyedContextCalled = true; });
        QTimer::singleShot(50, context, &QObject::deleteLater);
        QEventLoop wait;
        QTimer::singleShot(400, &wait, &QEventLoop::quit); wait.exec();
        test("请求上下文销毁后停止GET重试与回调", probeRequests == beforeDestroy + 1 && !destroyedContextCalled);
        probeStatus = 200;
    }
    auto bytes = readBytes(data.root() + "/production.sqlite3");
    test("会话与密码不以明文落盘", !bytes.contains("fixture-session") &&
                                       !bytes.contains("fixture-password-only") &&
                                       data.setting("canvas-session").contains("cookies"));
    auto renewedIdentity = data.setting("canvas-session");
    renewedIdentity["identity_epoch"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
    data.setSetting("canvas-session", renewedIdentity);
    const auto immediateRefresh = await([&](Done done) { session.refresh(&session, done); });
    test("持久会话变化后立即刷新采用当前身份",
         immediateRefresh["status"] == 200 && session.signedIn() &&
             data.setting("canvas-session")["account_id"] == "fixture-account");
    auto conflict =
        await([&](Done done) { session.request("PUT", "/api/fixture-conflict", Object{}, &session, done); });
    test("服务端错误状态不会被当成成功",
         conflict["status"] == 409 && !conflict["error"].toString().isEmpty());
    auto redirect = await([&](Done done) { session.request("GET", "/api/redirect", {}, &session, done); });
    test("禁止跨域重定向携带账号会话", redirect["status"] == 302 && redirectHits == 1);
    auto logout = await([&](Done done) { session.logout(&session, done); });
    test("退出账号立即撤销本机会话与开发权限",
         logout["status"] == 200 && !session.signedIn() &&
             data.setting("canvas-session")["cookies"].toString().isEmpty() &&
             Access::developerTools() == Access::developmentBuild());
    auto pump = [](int milliseconds) {
        QEventLoop loop;
        QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
        loop.exec();
    };
    delayCapabilities = true;
    const auto beforeCapabilities = capabilityRequests;
    await([&](Done done) { session.login("fixture", "fixture-password-only", &session, done); });
    for (int index = 0; index < 30 && capabilityRequests == beforeCapabilities; ++index)
        pump(2);
    await([&](Done done) { session.logout(&session, done); });
    pump(200);
    test("退出后迟回的账号权限和模型不会恢复", capabilityRequests > beforeCapabilities &&
                                                   !session.signedIn() && session.models().isEmpty() &&
                                                   Access::developerTools() == Access::developmentBuild() &&
                                                   data.setting("desktop-media-catalog").isEmpty());
    delayCapabilities = false;
    await([&](Done done) { session.login("fixture", "fixture-password-only", &session, done); });
    delayLogout = true;
    bool oldLogoutReturned = false;
    int oldLogoutStatus = 0;
    session.logout(&session, [&](QJsonValue, QString, int status) {
        oldLogoutReturned = true;
        oldLogoutStatus = status;
    });
    test("退出请求未返回前后台已无法读取旧会话",
         !session.signedIn() && data.setting("canvas-session")["cookies"].toString().isEmpty());
    pump(20);
    const auto renewed =
        await([&](Done done) { session.login("fixture", "fixture-password-only", &session, done); });
    pump(200);
    test("旧退出响应不会清除新登录会话", renewed["status"] == 200 && oldLogoutReturned &&
                                             oldLogoutStatus == 409 && session.signedIn() &&
                                             !data.setting("canvas-session")["cookies"].toString().isEmpty());
    delayLogout = false;
    {
        CloudSession restored(data);
        restored.origin_ = session.origin_;
        const auto result = await([&](Done done) { restored.refresh(&restored, done); });
        test("加密会话可由新实例真实恢复账号",
             result["status"] == 200 && restored.signedIn() && restored.account()["id"] == "fixture-account");
        authenticated = false;
        const auto expired = await([&](Done done) { restored.refresh(&restored, done); });
        pump(200);
        test("过期会话清除持久化凭据及迟回权限",
             expired["status"] == 401 && !restored.signedIn() && restored.models().isEmpty() &&
                 data.setting("canvas-session")["cookies"].toString().isEmpty() &&
                 Access::developerTools() == Access::developmentBuild());
        session.synchronizeIdentity();
        test("后台会话失效同步撤销前台账号和模型",
             !session.signedIn() && session.models().isEmpty() &&
                 Access::developerTools() == Access::developmentBuild());
    }
    QElapsedTimer stalledTimer;
    stalledTimer.start();
    const auto stalled = await([&](Done done) {
        auto request = session.makeRequest("/api/fixture-stall");
        request.setTransferTimeout(80);
        auto reply = session.network_.get(request);
        reply->setProperty("identityEpoch", QVariant::fromValue<qulonglong>(session.identityEpoch_));
        reply->setProperty("sessionSnapshot", data.setting("canvas-session"));
        session.finish(reply, &session, done);
    });
    test("账号网络无响应时在墙钟截止内完成错误回调",
         stalled["status"] == 0 && !stalled["error"].toString().isEmpty() && stalledTimer.elapsed() < 1500);
}

