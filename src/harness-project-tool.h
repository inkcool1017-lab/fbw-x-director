#pragma once

#include <QJsonObject>
#include <functional>

int serveHarnessProject(const QString &snapshotPath, const std::function<QJsonObject()> &enqueueConfirmed = {});
