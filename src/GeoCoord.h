#pragma once

#include <QPointF>

//================================================================================
struct GeoCoord {
    double lat = 0.0;
    double lon = 0.0;
    double alt = 0.0;
    bool valid = false;
};

//================================================================================
struct GeoBBox {
    double minLon = 0.0;
    double minLat = 0.0;
    double maxLon = 0.0;
    double maxLat = 0.0;
};

namespace Geo {

constexpr double kTileSize = 256.0;
constexpr double kMaxMercatorLat = 85.05112877980659;
constexpr double kTelAvivLat = 32.0853;
constexpr double kTelAvivLon = 34.7818;
constexpr int kDefaultZoom = 17;

double clampLat(double lat);
double wrapLon(double lon);

QPointF latLonToWorldPixel(double lat, double lon, int zoom);
GeoCoord worldPixelToLatLon(double px, double py, int zoom);

GeoBBox tileToWgs84BBox(int z, int x, int y);
double metersPerPixel(double lat, int zoom);

}  // namespace Geo
