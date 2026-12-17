#include "GeoCoord.h"

#include <gtest/gtest.h>

//================================================================================
TEST(GeoCoordTest, RoundTripTelAvivAtZoom17) {
    const QPointF px = Geo::latLonToWorldPixel(Geo::kTelAvivLat, Geo::kTelAvivLon, Geo::kDefaultZoom);
    const GeoCoord back = Geo::worldPixelToLatLon(px.x(), px.y(), Geo::kDefaultZoom);
    EXPECT_TRUE(back.valid);
    EXPECT_NEAR(back.lat, Geo::kTelAvivLat, 1e-6);
    EXPECT_NEAR(back.lon, Geo::kTelAvivLon, 1e-6);
}

//================================================================================
TEST(GeoCoordTest, TileToWgs84BBoxAtZoom0CoversWorld) {
    const GeoBBox bbox = Geo::tileToWgs84BBox(0, 0, 0);
    EXPECT_NEAR(bbox.minLon, -180.0, 1e-6);
    EXPECT_NEAR(bbox.maxLon, 180.0, 1e-6);
    EXPECT_NEAR(bbox.minLat, -Geo::kMaxMercatorLat, 1e-5);
    EXPECT_NEAR(bbox.maxLat, Geo::kMaxMercatorLat, 1e-5);
}

//================================================================================
TEST(GeoCoordTest, WrapLonNormalizesRange) {
    EXPECT_NEAR(Geo::wrapLon(190.0), -170.0, 1e-9);
    EXPECT_NEAR(Geo::wrapLon(-190.0), 170.0, 1e-9);
}
