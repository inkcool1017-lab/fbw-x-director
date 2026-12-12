#pragma once

#include "engine.h"

class HarnessDirectorRuntime final {
public:
    static QString installation(const QString &appRoot);
    static bool available(const QString &appRoot);
    HarnessDirectorRuntime(const QString &installation, const QString &runId, const Cancel &cancel, const Object &llm = {});
    ~HarnessDirectorRuntime();

    void awaitTurn();
    void offerTools(const Array &calls);
    void awaitTool(const QString &callId);
    void completeTool(const Object &receipt);
    Object finish(Object result);

private:
    QString awaitRequest(const QString &kind, const QString &token = {});
    void reply(const QString &requestId, const Object &payload);
    void offerTokens(const Array &tokens);
    void checkRunning(const QString &operation);
    QTemporaryDir home_;
    QThreadPool pool_;
    QFuture<void> worker_;
    Cancel cancel_;
    std::atomic_bool stop_{false};
    std::atomic_bool completed_{false};
    QString turnRequest_, toolRequest_;
    QHash<QString, QString> tokens_;
    QMutex stateMutex_;
    QString lastEvent_;
    int toolCount_ = 0;
};

