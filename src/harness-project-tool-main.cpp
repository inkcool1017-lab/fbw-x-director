#include "harness-project-tool.h"
#include <QCoreApplication>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    return app.arguments().size() == 2 ? serveHarnessProject(app.arguments()[1]) : 2;
}
