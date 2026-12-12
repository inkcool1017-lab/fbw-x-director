#pragma once
#include "store.h"
#include <array>

namespace ProductionOverview {
struct Phase {
    QString label;
    QString detail;
    bool needsAttention = false;
};
struct Scene {
    QString id;
    QString title;
    std::array<Phase, 4> phases;
};
QList<Scene> scenes(const Object &project, const Array &media);
bool originalReceiptIntent(const QString &text);
bool originalContinuationIntent(const QString &text);
bool simpleContinuationIntent(const QString &text);
Object latestDirectorJob(const Array &jobs, const QString &projectId);
QMap<QString, QStringList> directorJobLinks(const Array &jobs, const QString &projectId);
bool hasOriginalPending(const Object &job);
bool hasVerifiedOriginal(const Object &job);
bool awaitsVideoUserDecision(const QString &reply);
bool reportsOngoingVideoWork(const QString &reply);
bool hasVideoContinuationCheckpoint(const Object &job);
bool hasUnfinishedVideoTurn(const Object &job);
QString directorOutcomeLabel(const Object &job);
QString directorSummary(const Object &job);
void recordDirectorReply(Object &job, int round, const QString &text);
QStringList directorReplies(const Object &job);
Array tests();
}
