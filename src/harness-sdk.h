#pragma once

#include <QJsonObject>
#include <QProcess>
#include <functional>
#include <stdexcept>

class HarnessSdk final {
public:
    using Notification = std::function<void(const QJsonObject &)>;
    using Cancelled = std::function<bool()>;
    enum class FailureKind { Start, Timeout, Disconnected, Directory };
    class TransportFailure final : public std::runtime_error {
    public:
        TransportFailure(FailureKind kind, const QString &message)
            : std::runtime_error(message.toStdString()), kind(kind) {}
        const FailureKind kind;
    };
    static QString executable(const QString &installation);
    static bool available(const QString &installation);
    HarnessSdk(const QString &installDirectory, const QString &isolatedHome, const QString &profilePatch,
               const QString &offlineFixture = {}, const QString &directorBridge = {}, const QString &workspaceMode = {});
    ~HarnessSdk();

    QJsonObject initialize(const QString &cwd, const Cancelled &cancelled = {}, int timeoutMs = 20000);
    void setDirectory(const QString &sessionId, const QString &cwd, const Cancelled &cancelled = {}, int timeoutMs = 20000);
    QString directory(const QString &sessionId);
    void resume(const QString &sessionId);
    QString prompt(const QString &sessionId, const QString &text, const Notification &notify = {},
                   const Cancelled &cancelled = {});
    void wait(const QString &sessionId, const Notification &notify = {}, const Cancelled &cancelled = {});
    QJsonObject run(const QString &sessionId, const QString &text, const std::function<void(const QString &)> &acknowledged,
                    const Notification &notify = {}, const Cancelled &cancelled = {});
    void shutdown();

private:
    QJsonObject request(const QString &method, const QJsonObject &params = {}, const Notification &notify = {},
                        const Cancelled &cancelled = {}, int timeoutMs = 20000);
    void stopProcess();
    void write(const QJsonObject &frame);

    QProcess process_;
    QByteArray buffer_;
    int nextId_ = 0;
};
