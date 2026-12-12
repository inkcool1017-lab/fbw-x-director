#pragma once
#include "cloud.h"
#include <QtWidgets>
#include <QLockFile>
#include <memory>

Array updaterTests(const QString &directory = {});

class DesktopUpdater final : public QObject {
    Q_OBJECT
  public:
    enum class State { Idle, Checking, Available, Downloading, Ready, Failed };
    explicit DesktopUpdater(QObject *parent = nullptr);
    ~DesktopUpdater() override;
    void check();
    void download();
    void cancel();
    void showDialog(QWidget *parent);
    void startAutomaticChecks(bool enabled);
    State state() const { return state_; }
    QString installer() const { return installer_; }
    Object manifest() const { return manifest_; }
    QString error() const { return error_; }
    Array diagnosticEvents() const;
    void recordInstallHandoff(const QString &helper, bool started);
    bool verifyInstaller() const;
    void setWaitingForWork(bool waiting);
    QString stageHelper(const QString &source) const;
    static bool canRestart(const Array &jobs, bool localWork);
  signals:
    void changed();
    void updateAvailable(const QString &version);
    void restartRequested();
    void deferredRestartCancelled();
    void automaticChecksChanged(bool enabled);
  private:
    friend Array updaterTests(const QString &directory);
    DesktopUpdater(QUrl origin, QByteArray key, QString cache, QString current, QObject *parent);
    static Object validateManifest(const QByteArray &envelope, const QUrl &origin,
                                   const QByteArray &publicKey, const QString &current);
    void request(const QUrl &url, bool packagePart);
    void consume();
    void finished();
    void fail(const QString &message);
    void renderDialog();
    void nextPart();
    void cancelDownload();
    void appendEvent(const QString &step, int http = 0, int networkError = 0, const QString &applyDirectory = {});
    void restoreVerifiedParts();
    bool cachedInstallerMatches() const;
    QUrl origin_;
    QByteArray publicKey_;
    QString cache_, current_, error_, installer_, operationError_;
bool manifestFallback_ = false;
QString manifestPath_{QStringLiteral("/updates/v2/windows-x64.json")};
bool legacyFallback_ = true;
    QNetworkAccessManager network_;
    QPointer<QNetworkReply> reply_;
    QTimer deadline_, automaticTimer_, retryTimer_;
    std::unique_ptr<QLockFile> downloadLock_;
    std::unique_ptr<QFile> output_;
    QCryptographicHash completeHash_{QCryptographicHash::Sha256};
    QByteArray envelope_, rangeData_, partData_;
    Object manifest_;
    State state_ = State::Idle;
    int part_ = 0, timeoutMs_ = 20000, retries_ = 0, retryDelayMs_ = 500, integrityRetries_ = 0;
    qint64 received_ = 0, rangeEnd_ = 0, rangeSize_ = 4 * 1024 * 1024;
    bool cancelled_ = false, timedOut_ = false, automatic_ = true, checked_ = false;
    bool installAfterDownload_ = false, waitingForWork_ = false;
    QPointer<QDialog> dialog_;
    QLabel *summary_ = nullptr, *message_ = nullptr;
    QPlainTextEdit *notes_ = nullptr;
    QProgressBar *progress_ = nullptr;
    QPushButton *checkButton_ = nullptr, *downloadButton_ = nullptr, *cancelButton_ = nullptr,
                *installButton_ = nullptr, *websiteButton_ = nullptr;
};


