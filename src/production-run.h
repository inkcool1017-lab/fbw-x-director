#pragma once
#include <QtWidgets/QApplication>
#include "store.h"
Array productionRunTests();
void writeReportFailure(const QString &reportPath, const std::exception &failure);
int runDirectorRequest(QApplication &app, const QString &dataRoot, const QString &appRoot,
                       const QString &skillRoot, const QString &requestPath, const QString &reportPath);
