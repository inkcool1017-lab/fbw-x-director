#pragma once
#include <QtWidgets>

namespace ClientFrame {
QWidget *createWindowControls(QWidget *window, QStackedWidget *pages);
void installDialogFrames(QApplication &application);
bool nativeEvent(QWidget *window, void *message, qintptr *result,
                 int captionHeight, const QRect &controls, bool resizable);
void runDialogTests(QWidget *parent, const QString &directory, QJsonArray &checks);
void runWindowControlTests(QWidget *parent, const QString &directory, QJsonArray &checks);
}
