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

//================================================================================
struct EcefCoord {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

namespace Geo {

constexpr double kTileSize = 256.0;
constexpr double kMaxMercatorLat = 85.05112877980659;
constexpr double kTelAvivLat = 32.0853;
constexpr double kTelAvivLon = 34.7818;
constexpr int kDefaultZoom = 17;
constexpr double kMaxZoom = 21.0;

double clampLat(double lat);
double wrapLon(double lon);

// Zoom is fractional: 2^zoom scales the world, so 17.5 sits halfway between 17 and 18.
QPointF latLonToWorldPixel(double lat, double lon, double zoom);
GeoCoord worldPixelToLatLon(double px, double py, double zoom);

GeoBBox tileToWgs84BBox(int z, int x, int y);
double metersPerPixel(double lat, double zoom);

// Great-circle distance on a spherical Earth (Haversine).
double distanceMeters(double lat1, double lon1, double lat2, double lon2);

// WGS84 ellipsoid geodetic <-> ECEF conversions (meters).
EcefCoord geodeticToEcef(double latDeg, double lonDeg, double altMeters);
GeoCoord ecefToGeodetic(double x, double y, double z);

}  // namespace Geo
