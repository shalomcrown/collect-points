#include "MainWindow.h"
#include "point_collector_version.h"

#include <QApplication>

//================================================================================
int main(int argc, char** argv) {
    QApplication application(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("point-collector"));
    QApplication::setApplicationName(QStringLiteral("Point Collector"));
    QApplication::setApplicationVersion(QStringLiteral(POINT_COLLECTOR_VERSION));

    MainWindow window;
    window.show();
    return application.exec();
}
