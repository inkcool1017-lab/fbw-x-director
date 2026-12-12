#include "native-protected-http.h"
#include "cloud.h"
#include "access.h"

namespace {
constexpr qint64 maximumBytes = 8 * 1024 * 1024;
constexpr int requestDeadlineMs = 180000;
constexpr int readOnlyRetryDelayMs = 250;
void need(bool condition, const QString &message) {
    if (!condition) throw Failure(message);
}
void stopped(const Cancel &cancel) {
    need(!cancel || !cancel->load(), "任务已停止，原请求编号已保留");
}
Object networkDiagnostic(const QByteArray &method, const QString &path, int error, int status) {
    QString phase = "account_request";
    if (path == "/api/desktop/director/turn") phase = "director_submit";
    else if (path.startsWith("/api/desktop/director/turn/")) phase = "director_poll";
    return {{"network_error_code", error}, {"http_status", status},
        {"method", QString::fromLatin1(method)}, {"request_phase", phase}};
}
class SessionCookies final : public QNetworkCookieJar {
public:
    using QNetworkCookieJar::QNetworkCookieJar;
    QByteArray serialize() const {
        QByteArray result;
        for (const auto &cookie : allCookies()) result += cookie.toRawForm() + '\n';
        return result;
    }
};
void settleSession(Store &store, const Object &saved, const QByteArray &cookies, int status) {
    const auto identity = saved["identity_epoch"].toString();
    if (identity.isEmpty() || store.setting("canvas-session")["identity_epoch"] != identity)
        throw ServiceFailure("账号会话已变化，请回到原账号沿原请求编号恢复", 409, false);
    if (status == 401) {
        const Object expired{{"identity_epoch", QUuid::createUuid().toString(QUuid::WithoutBraces)}};
        for (;;) {
            const auto current = store.setting("canvas-session");
            if (current["identity_epoch"] != identity) break;
            if (!store.compareSetSetting("canvas-session", current, expired)) continue;
            const auto catalog = store.setting("desktop-media-catalog");
            if (catalog["identity_epoch"] == identity)
                store.compareSetSetting("desktop-media-catalog", catalog, {});
            break;
        }
        return;
    }
    auto replacement = saved;
    replacement["cookies"] = QString::fromLatin1(cookies.toBase64());
    store.compareSetSetting("canvas-session", saved, replacement);
}
ProtectedDirector::Response readOnlyGetRetry(Store &store, const QByteArray &method, const Object &saved,
        const Cancel &cancel, const std::function<ProtectedDirector::Response(int)> &attempt,
        const std::function<qint64()> &elapsed, const std::function<void(int)> &pause, int timeoutMs = requestDeadlineMs) {
    if (method != "GET") return attempt(qMax(1, timeoutMs - int(elapsed())));
    try { return attempt(qMax(1, timeoutMs - int(elapsed()))); }
    catch (const ServiceFailure &failure) {
        const auto code = failure.diagnostic["network_error_code"].toInt(-1);
        const bool transient = QList<int>{QNetworkReply::RemoteHostClosedError, QNetworkReply::TimeoutError,
            QNetworkReply::SslHandshakeFailedError}.contains(code);
        stopped(cancel);
        if (failure.diagnostic["method"] != "GET" || !transient ||
            !(failure.status == 0 || (failure.status >= 200 && failure.status < 300)) ||
            elapsed() + readOnlyRetryDelayMs >= timeoutMs) throw;
        const auto sameIdentity = [&] {
            const auto current = store.setting("canvas-session");
            if (current["identity_epoch"] != saved["identity_epoch"] || current["account_id"] != saved["account_id"])
                throw ServiceFailure("账号会话已变化，请回到原账号沿原请求编号恢复", 409, false);
        };
        sameIdentity();
        pause(readOnlyRetryDelayMs);
        stopped(cancel); sameIdentity();
        if (elapsed() >= timeoutMs) throw;
        return attempt(timeoutMs - int(elapsed()));
    }
}
bool abortExpiredRead(QNetworkReply *reply, const QByteArray &method, qint64 elapsed, int timeoutMs) {
    if (method != "GET" || elapsed < timeoutMs || reply->isFinished()) return false;
    reply->abort();
    return true;
}

void applyRequestHeaders(QNetworkRequest &request, const QByteArray &method, const QString &decodedPath,
                         const ProtectedDirector::Headers &headers, bool transfer, bool temporaryChunk) {
    const bool directorPoll = method == "GET" &&
        QRegularExpression("^/api/desktop/director/turn/[A-Za-z0-9_-]{1,160}$").match(decodedPath).hasMatch();
    for (auto it = headers.begin(); it != headers.end(); ++it) {
        const auto name = it.key().toLower();
        const auto &value = it.value();
        const bool directorStatus = name == "x-fbw-director-status" && directorPoll && value == "1";
        const bool binaryType = name == "content-type" && (transfer || temporaryChunk) && method == "POST" &&
            value == "application/octet-stream" && !decodedPath.endsWith("/finish");
        const bool agentId = name == "x-fbw-request-id" && method == "POST" &&
            decodedPath == "/api/desktop/agent/messages" && !QUuid(QString::fromLatin1(value)).isNull();
        need((QList<QByteArray>{"range", "if-match", "if-range", "accept"}.contains(name) || binaryType || directorStatus || agentId) &&
             !value.contains('\r') && !value.contains('\n'), "账号服务请求标头无效");
        request.setRawHeader(it.key(), value);
    }
}
class DirectorProgressStream {
  public:
    bool append(const QByteArray &chunk, const ProtectedDirector::ThinkingUpdate &update) {
        pending_ += chunk;
        while (const auto end = pending_.indexOf('\n') + 1) {
            if (status_ != 0 || ++frames_ > 13) return false;
            const auto line = pending_.left(end - 1);
            pending_.remove(0, end);
            QJsonParseError error;
            const auto document = QJsonDocument::fromJson(line, &error);
            if (error.error != QJsonParseError::NoError || !document.isObject()) return false;
            const auto frame = document.object();
            if (frame["type"] == "summary" && frame["text"].isString() && frame["text"].toString().size() <= 12000) {
                try { if (update) update(frame["text"].toString()); }
                catch (...) { /* Presentation must not disrupt receipt transport. */ }
            } else if (frame["type"] == "result" && frame["body"].isObject()) {
                const auto status = frame["status"].toInt(-1);
                if (status < 200 || status > 599 || (status >= 300 && status < 400)) return false;
                status_ = status;
                body_ = json(frame["body"]);
            } else return false;
        }
        return status_ == 0 || pending_.isEmpty();
    }
    bool complete() const { return status_ != 0 && pending_.isEmpty(); }
    int status() const { return status_; }
    QByteArray body() const { return body_; }
  private:
    QByteArray pending_, body_;
    int status_ = 0, frames_ = 0;
};
}

static ProtectedDirector::Response requestOnce(Store &store, const QByteArray &method,
        const QString &path, const QByteArray &body, const Cancel &cancel, const ProtectedDirector::Headers &headers,
        const Object &saved, int timeoutMs, const ProtectedDirector::ThinkingUpdate &thinkingUpdate) {
    QElapsedTimer deadline; deadline.start();
    stopped(cancel);
    const auto origin = CloudSession::serviceOrigin();
    need(origin.scheme() == "https" && !origin.host().isEmpty() && origin.userInfo().isEmpty() &&
         !origin.hasQuery() && !origin.hasFragment(), "账号服务地址无效");
    const QUrl relative(path, QUrl::StrictMode);
    const auto decodedPath = relative.path(QUrl::FullyDecoded);
    const bool transfer = QRegularExpression("^/api/transfer/[a-f0-9]{32}/[a-f0-9]{32}/(?:[0-9]+|finish)$").match(decodedPath).hasMatch();
    const bool temporaryChunk = QRegularExpression("^/api/desktop/media/v2/reference/[a-f0-9]{32}/chunks/[0-9]+$").match(decodedPath).hasMatch();
    need(relative.isValid() && relative.isRelative() && (path.startsWith("/api/desktop/") || transfer) &&
         !path.startsWith("//") && !relative.hasQuery() && !relative.hasFragment() &&
         !decodedPath.contains("..") && !decodedPath.contains('\\'), "账号服务请求路径无效");
    need(method == "GET" || method == "POST", "账号服务请求方式无效");
    const bool filmReview = method == "POST" && path == "/api/desktop/director/turn" &&
        QJsonDocument::fromJson(body).object()["role"] == "film_review";
    need(body.size() <= (filmReview ? 6 * 1024 * 1024 : maximumBytes) && (method != "GET" || body.isEmpty()), "账号服务请求超过传输限制");
    const auto identity = saved["identity_epoch"].toString();
    const auto cookies = QByteArray::fromBase64(saved["cookies"].toString().toLatin1());
    need(!cookies.isEmpty() && !identity.isEmpty(), "请先登录 FBW-X 账号，再开始创作");
    const auto currentSession = store.setting("canvas-session");
    if (currentSession["identity_epoch"] != identity || currentSession["account_id"] != saved["account_id"])
        throw ServiceFailure("账号会话已变化，请回到原账号沿原请求编号恢复", 409, false);
    Access::checkTestNetwork(origin.resolved(relative));
    Access::recordTestNetworkFactory(origin.resolved(relative));
    QNetworkAccessManager network;
    auto jar = new SessionCookies(&network);
    network.setCookieJar(jar);
    for (const auto &line : cookies.split('\n')) jar->setCookiesFromUrl(QNetworkCookie::parseCookies(line), origin);
    QNetworkRequest outbound(origin.resolved(relative));
    outbound.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    outbound.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    outbound.setRawHeader("Origin", origin.toString(QUrl::RemovePath | QUrl::StripTrailingSlash).toUtf8());
    outbound.setRawHeader("Accept", "application/json");
    outbound.setTransferTimeout(timeoutMs);
    applyRequestHeaders(outbound, method, decodedPath, headers, transfer, temporaryChunk);
    auto reply = method == "GET" ? network.get(outbound) : network.post(outbound, body);
    reply->setReadBufferSize(65536);
    QEventLoop loop;
    QTimer polling;
    polling.setInterval(40);
    QByteArray received;
    DirectorProgressStream stream;
    qsizetype receivedBytes = 0;
    bool framed = false, invalidStream = false;
    bool tooLarge = false;
    bool deadlineExpired = false;
    auto drain = [&] {
        const auto chunk = reply->readAll();
        if (chunk.isEmpty() || invalidStream || tooLarge) return;
        receivedBytes += chunk.size();
        if (receivedBytes > maximumBytes) {
            tooLarge = true;
            reply->abort();
            return;
        }
        const auto mime = reply->rawHeader("Content-Type").split(';').first().trimmed().toLower();
        framed = thinkingUpdate && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200 &&
                 mime == "application/x-ndjson";
        if (!framed) { received += chunk; return; }
        invalidStream = !stream.append(chunk, thinkingUpdate);
        if (invalidStream && !reply->isFinished()) reply->abort();
    };
    QObject::connect(reply, &QNetworkReply::readyRead, reply, drain);
    QObject::connect(&polling, &QTimer::timeout, reply, [&] {
        if (cancel && cancel->load()) reply->abort();
        else if (!deadlineExpired) deadlineExpired = abortExpiredRead(reply, method, deadline.elapsed(), timeoutMs);
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    polling.start();
    if (!reply->isFinished()) loop.exec();
    polling.stop();
    drain();
    ProtectedDirector::Response result;
    result.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    result.body = received;
    for (const auto &header : reply->rawHeaderPairs()) result.headers[header.first.toLower()] = header.second;
    result.contentRange = result.headers.value("content-range");
    result.contentType = result.headers.value("content-type");
    const bool redirected = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).isValid();
    const auto error = deadlineExpired ? QNetworkReply::TimeoutError : reply->error();
    reply->deleteLater();
    if (store.setting("canvas-session")["identity_epoch"] != identity)
        throw ServiceFailure("账号会话已变化，请回到原账号沿原请求编号恢复", 409, false);
    stopped(cancel);
    need(!tooLarge, "账号服务响应超过传输限制");
    need(!redirected && !(result.status >= 300 && result.status < 400),
         "服务重定向已阻止，账号会话仅用于已配置服务");
    if (framed && (invalidStream || !stream.complete()))
        throw ServiceFailure("导演流式回执尚未完整，请沿原请求核对", 0, true,
            networkDiagnostic(method, path, int(QNetworkReply::RemoteHostClosedError), 0));
    if (result.status == 0 || (result.status < 400 && error != QNetworkReply::NoError))
        throw ServiceFailure("服务请求结果待核对，请沿原请求编号恢复", result.status, true,
            networkDiagnostic(method, path, int(error), result.status));
    if (framed) {
        result.status = stream.status();
        result.body = stream.body();
        result.contentType = "application/json";
    }
    settleSession(store, saved, jar->serialize(), result.status);
    return result;
}

ProtectedDirector::Response ProtectedDirector::request(Store &store, const QByteArray &method,
        const QString &path, const QByteArray &body, const Cancel &cancel, const Headers &headers, int timeoutMs,
        const ThinkingUpdate &thinkingUpdate) {
    need(timeoutMs >= 1 && timeoutMs <= requestDeadlineMs, "账号服务请求等待时限无效");
    const auto saved = store.setting("canvas-session");
    QElapsedTimer deadline; deadline.start();
    return readOnlyGetRetry(store, method, saved, cancel,
        [&](int remaining) { return requestOnce(store, method, path, body, cancel, headers, saved, remaining, thinkingUpdate); },
        [&] { return deadline.elapsed(); }, [&](int milliseconds) {
            for (int elapsed = 0; elapsed < milliseconds; elapsed += 50) { stopped(cancel); QThread::msleep(50); }
        }, timeoutMs);
}

Array protectedHttpTests() {
    QTemporaryDir temporary;
    Store store(temporary.path());
    Array checks;
    const auto diagnostic = networkDiagnostic("POST", "/api/desktop/director/turn", int(QNetworkReply::RemoteHostClosedError), 0);
    checks.append(Object{{"name", "网络故障仅记录安全Qt错误码与请求阶段"},
        {"passed", diagnostic["network_error_code"] == int(QNetworkReply::RemoteHostClosedError) &&
            diagnostic["method"] == "POST" && diagnostic["request_phase"] == "director_submit" && diagnostic.size() == 4 &&
            networkDiagnostic("GET", "/api/desktop/director/turn/original", 7, 0)["request_phase"] == "director_poll"}});
    const Object session{{"identity_epoch", "fixture-original"}, {"account_id", "fixture-owner"}, {"cookies", "old"}};
    store.setSetting("canvas-session", session);
    store.setSetting("desktop-media-catalog", {{"identity_epoch", "fixture-original"}, {"models", Array{Object{{"id", "fixture-model"}}}}});
    settleSession(store, session, "renewed-cookie", 200);
    const auto renewed = store.setting("canvas-session");
    checks.append(Object{{"name", "后台正常cookie刷新保留已验证账号与身份nonce"},
        {"passed", renewed["identity_epoch"] == session["identity_epoch"] && renewed["account_id"] == session["account_id"] &&
            renewed["cookies"] == QString::fromLatin1(QByteArray("renewed-cookie").toBase64())}});
    settleSession(store, renewed, "expired-cookie", 401);
    const auto expired = store.setting("canvas-session");
    checks.append(Object{{"name", "后台401即时轮换身份并清除cookie账号与旧目录"},
        {"passed", !expired["identity_epoch"].toString().isEmpty() && expired["identity_epoch"] != renewed["identity_epoch"] &&
            !expired.contains("cookies") && !expired.contains("account_id") && store.setting("desktop-media-catalog").isEmpty()}});
    bool rejected = false;
    try { settleSession(store, renewed, "late-cookie", 200); }
    catch (const ServiceFailure &error) { rejected = error.status == 409; }
    checks.append(Object{{"name", "后台401后旧请求迟回不能恢复身份或cookie"},
        {"passed", rejected && store.setting("canvas-session") == expired}});
    const auto test = [&](const QString &name, const std::function<void()> &run) {
        try { run(); checks.append(Object{{"name", name}, {"passed", true}}); }
        catch (const std::exception &error) { checks.append(Object{{"name", name}, {"passed", false}, {"error", QString::fromUtf8(error.what())}}); }
    };
    test("导演实时摘要按完整事件增量到达，最终回执和错误码保持原样", [&] {
        DirectorProgressStream stream;
        const auto summary = json(Object{{"type", "summary"}, {"text", "先核对人物关系。"}}) + '\n';
        const Object body{{"status", "unverified"}, {"code", "fixture"}};
        const auto final = json(Object{{"type", "result"}, {"status", 503}, {"body", body}}) + '\n';
        QStringList displayed;
        const auto update = [&](const QString &value) { displayed.append(value); };
        need(stream.append(summary.left(summary.size() - 3), update) && displayed.isEmpty(), "半截UTF-8提前显示");
        need(stream.append(summary.right(3), update) && displayed == QStringList{"先核对人物关系。"} && !stream.complete(),
             "未到最终回执前摘要没有更新");
        need(stream.append(final, update) && stream.complete() && stream.status() == 503 &&
             QJsonDocument::fromJson(stream.body()).object() == body, "流式最终错误回执失真");
        need(!stream.append(summary, update) && displayed.size() == 1, "最终回执后仍接收摘要");
    });
    test("独立导演状态标头可构造原回合GET，其他请求和非法值继续拒绝", [&] {
        const QString original = "/api/desktop/director/turn/design-plan-original-0";
        const ProtectedDirector::Headers statusHeader{{"X-FBW-Director-Status", "1"}};
        QNetworkRequest outbound;
        applyRequestHeaders(outbound, "GET", original, statusHeader, false, false);
        need(outbound.rawHeader("X-FBW-Director-Status") == "1", "合法的原回合查询标头未写入传输请求");
        const auto rejected = [&](const QByteArray &method, const QString &path, const QByteArray &value) {
            try {
                QNetworkRequest request;
                applyRequestHeaders(request, method, path, {{"X-FBW-Director-Status", value}}, false, false);
            } catch (const Failure &) { return true; }
            return false;
        };
        need(rejected("POST", original, "1") && rejected("GET", "/api/desktop/director/turn", "1") &&
            rejected("GET", "/api/desktop/media/v2/catalog", "1") && rejected("GET", original, "0") &&
            rejected("GET", original, "1\r\n") && rejected("GET", original + "/extra", "1"),
            "状态标头被允许在原回合GET以外发送");
    });
    test("只读GET瞬断同请求重试一次且保留Range标头和剩余时限", [&] {
        for (const auto budget : {requestDeadlineMs, 1000}) for (const auto error :
            {QNetworkReply::RemoteHostClosedError, QNetworkReply::TimeoutError, QNetworkReply::SslHandshakeFailedError}) {
            store.setSetting("canvas-session", session);
            const QByteArray method = "GET", body;
            const QString path = "/api/desktop/media/v2/original/result/0";
            const ProtectedDirector::Headers headers{{"range", "bytes=0-3"}, {"if-match", "\"original-etag\""}};
            qint64 clock = 20; int calls = 0; QList<int> remaining; Array sent;
            const auto result = readOnlyGetRetry(store, method, session, {}, [&](int timeout) {
                ++calls; remaining.append(timeout);
                sent.append(Object{{"method", QString::fromLatin1(method)}, {"path", path}, {"body", QString::fromLatin1(body)},
                    {"range", QString::fromLatin1(headers["range"])}, {"etag", QString::fromLatin1(headers["if-match"])},
                    {"identity", store.setting("canvas-session")["identity_epoch"]}});
                if (calls == 1) { clock += 30; throw ServiceFailure("真实Qt瞬断形状", 0, true, networkDiagnostic(method, path, error, 0)); }
                return ProtectedDirector::Response{206, "data", "bytes 0-3/4", "application/octet-stream", {{"etag", "\"original-etag\""}}};
            }, [&] { return clock; }, [&](int milliseconds) { clock += milliseconds; }, budget);
            need(calls == 2 && remaining == QList<int>{budget - 20, budget - 300} &&
                sent.size() == 2 && sent[0] == sent[1] && result.status == 206 && result.body == "data" &&
                result.contentRange == "bytes 0-3/4" && store.setting("canvas-session") == session,
                "GET重试改变原请求或重置完整deadline");
        }
    });
    test("只读GET重试有界且POST已知终态和耗尽deadline不重发", [&] {
        for (const auto mode : {"repeat", "post", "401", "budget", "404", "deadline"}) {
            store.setSetting("canvas-session", session); qint64 clock = 0; int calls = 0; bool failed = false;
            const QByteArray method = QString(mode) == "post" ? "POST" : "GET";
            const int status = QString(mode) == "401" ? 401 : QString(mode) == "budget" ? 402 : QString(mode) == "404" ? 404 : 0;
            try {
                readOnlyGetRetry(store, method, session, {}, [&](int) -> ProtectedDirector::Response {
                    ++calls; if (QString(mode) == "deadline") clock = requestDeadlineMs;
                    auto detail = networkDiagnostic(method, "/api/desktop/media/v2/original", QNetworkReply::TimeoutError, status);
                    if (QString(mode) == "budget") detail["code"] = "API_BUDGET_EXCEEDED";
                    throw ServiceFailure("原失败", status, status == 0, detail);
                }, [&] { return clock; }, [&](int milliseconds) { clock += milliseconds; });
            } catch (const ServiceFailure &error) { failed = error.status == status && error.uncertain == (status == 0); }
            need(failed && calls == (QString(mode) == "repeat" ? 2 : 1) && store.setting("canvas-session") == session,
                "GET重试次数越界、已知错误重试或原失败语义变化");
        }
    });
    test("只读GET重试前取消与账号身份切换阻断第二次请求", [&] {
        for (const auto mode : {"cancel", "identity_epoch", "account_id", "late_deadline"}) {
            store.setSetting("canvas-session", session); qint64 clock = 0; int calls = 0; bool refused = false;
            auto cancel = std::make_shared<std::atomic_bool>(false);
            try {
                readOnlyGetRetry(store, "GET", session, cancel, [&](int) -> ProtectedDirector::Response {
                    ++calls; if (QString(mode) == "cancel") cancel->store(true);
                    throw ServiceFailure("Qt6/http0", 0, true, networkDiagnostic("GET", "/api/desktop/media/v2/original", QNetworkReply::SslHandshakeFailedError, 0));
                }, [&] { return clock; }, [&](int milliseconds) {
                    clock += milliseconds;
                    if (QString(mode) == "late_deadline") clock = requestDeadlineMs;
                    else { auto changed = session; changed[mode] = "changed"; store.setSetting("canvas-session", changed); }
                });
            } catch (const Failure &) { refused = true; }
            need(refused && calls == 1, "取消、身份切换或原deadline耗尽后仍发第二次请求");
        }
    });
    test("只读GET持续接收数据仍遵守单调时钟绝对deadline", [&] {
        class Reply final : public QNetworkReply {
        public:
            int aborts = 0;
            void abort() override { ++aborts; setFinished(true); }
            void receive() { emit readyRead(); }
        protected:
            qint64 readData(char *, qint64) override { return 0; }
        };
        Reply read, post;
        for (int elapsed = 0; elapsed <= 60; elapsed += 20) {
            read.receive(); post.receive();
            const auto expired = abortExpiredRead(&read, "GET", elapsed, 60);
            need(expired == (elapsed == 60) && !abortExpiredRead(&post, "POST", elapsed, 60), "GET绝对截止被数据活动重置或改变了POST");
        }
        need(read.aborts == 1 && post.aborts == 0 && !abortExpiredRead(&read, "GET", 100, 60), "绝对截止重复取消已完成读取");
    });
    return checks;
}
