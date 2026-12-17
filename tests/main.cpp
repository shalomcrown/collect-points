#include "point_collector_version.h"

#include <QApplication>
#include <QSettings>

#include <gtest/gtest.h>

//================================================================================
int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication application(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("point-collector-test"));
    QApplication::setApplicationName(QStringLiteral("point-collector-test"));
    QApplication::setApplicationVersion(QStringLiteral(POINT_COLLECTOR_VERSION));
    QSettings settings;
    settings.clear();
    settings.sync();
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
