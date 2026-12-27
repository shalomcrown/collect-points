#include "GeoCoord.h"
#include "MainWindow.h"
#include "MapWidget.h"
#include "point_collector_version.h"

#include <QRegularExpression>
#include <QString>

#include <gtest/gtest.h>

//================================================================================
TEST(VersionTest, VersionStringIsNonEmpty) {
    const QString version = QStringLiteral(POINT_COLLECTOR_VERSION);
    EXPECT_FALSE(version.isEmpty());
    const QRegularExpression pattern(QStringLiteral("^0\\.1\\.0-\\d{4}\\.\\d{4}\\.\\d{4}$"));
    EXPECT_TRUE(pattern.match(version).hasMatch()) << version.toStdString();
}

//================================================================================
TEST(MainWindowTest, DefaultsToTelAvivZoom17) {
    MainWindow window;
    EXPECT_EQ(window.windowTitle(), QStringLiteral("Point Collector"));
    ASSERT_NE(window.mapWidget(), nullptr);
    EXPECT_EQ(window.mapWidget()->zoom(), Geo::kDefaultZoom);
    EXPECT_NEAR(window.mapWidget()->center().lat, Geo::kTelAvivLat, 1e-6);
    EXPECT_NEAR(window.mapWidget()->center().lon, Geo::kTelAvivLon, 1e-6);
}
