#include "MapWidget.h"

#include <gtest/gtest.h>

//================================================================================
TEST(MapWidgetTest, ZoomAboveMaxIsClampedToTwentyOne) {
    MapWidget map;
    map.setZoom(30.0);
    EXPECT_DOUBLE_EQ(map.zoom(), Geo::kMaxZoom);
    EXPECT_DOUBLE_EQ(Geo::kMaxZoom, 21.0);
}

//================================================================================
TEST(MapWidgetTest, FractionalZoomIsKept) {
    MapWidget map;
    map.setZoom(17.5);
    EXPECT_DOUBLE_EQ(map.zoom(), 17.5);
}

//================================================================================
TEST(MapWidgetTest, ZoomInFromFractionalSnapsToNextWholeLevel) {
    MapWidget map;
    map.setZoom(17.4);
    map.zoomIn();
    EXPECT_DOUBLE_EQ(map.zoom(), 18.0);
}

//================================================================================
TEST(MapWidgetTest, ZoomOutFromFractionalSnapsToPreviousWholeLevel) {
    MapWidget map;
    map.setZoom(17.4);
    map.zoomOut();
    EXPECT_DOUBLE_EQ(map.zoom(), 17.0);
}

//================================================================================
TEST(MapWidgetTest, ZoomInStopsAtMaxZoom) {
    MapWidget map;
    map.setZoom(Geo::kMaxZoom);
    map.zoomIn();
    EXPECT_DOUBLE_EQ(map.zoom(), Geo::kMaxZoom);
}
