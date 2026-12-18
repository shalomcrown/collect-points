#include "GeoCoord.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Geo {

//================================================================================
double clampLat(double lat) {
    return std::clamp(lat, -kMaxMercatorLat, kMaxMercatorLat);
}

//================================================================================
double wrapLon(double lon) {
    double wrapped = std::fmod(lon + 180.0, 360.0);
    if (wrapped < 0.0) {
        wrapped += 360.0;
    }
    return wrapped - 180.0;
}

//================================================================================
QPointF latLonToWorldPixel(double lat, double lon, double zoom) {
    const double clampedLat = clampLat(lat);
    const double rad = clampedLat * std::numbers::pi / 180.0;
    const double scale = kTileSize * std::exp2(zoom);
    const double x = (wrapLon(lon) + 180.0) / 360.0 * scale;
    const double y = (1.0 - std::log(std::tan(rad) + 1.0 / std::cos(rad)) / std::numbers::pi) * 0.5 * scale;
    return QPointF(x, y);
}

//================================================================================
GeoCoord worldPixelToLatLon(double px, double py, double zoom) {
    const double scale = kTileSize * std::exp2(zoom);
    const double lon = wrapLon(px / scale * 360.0 - 180.0);
    const double n = std::numbers::pi - 2.0 * std::numbers::pi * py / scale;
    const double lat = std::atan(std::sinh(n)) * 180.0 / std::numbers::pi;
    return GeoCoord{clampLat(lat), lon, 0.0, true};
}

//================================================================================
GeoBBox tileToWgs84BBox(int z, int x, int y) {
    const double n = std::ldexp(1.0, z);
    const double minLon = x / n * 360.0 - 180.0;
    const double maxLon = (x + 1) / n * 360.0 - 180.0;

    const double latNorthRad = std::atan(std::sinh(std::numbers::pi * (1.0 - 2.0 * y / n)));
    const double latSouthRad = std::atan(std::sinh(std::numbers::pi * (1.0 - 2.0 * (y + 1) / n)));
    const double maxLat = latNorthRad * 180.0 / std::numbers::pi;
    const double minLat = latSouthRad * 180.0 / std::numbers::pi;

    return GeoBBox{minLon, minLat, maxLon, maxLat};
}

//================================================================================
double metersPerPixel(double lat, double zoom) {
    constexpr double kEarthCircumferenceMeters = 40075016.68557849;
    const double rad = clampLat(lat) * std::numbers::pi / 180.0;
    return std::cos(rad) * kEarthCircumferenceMeters / (kTileSize * std::exp2(zoom));
}

//================================================================================
double distanceMeters(double lat1, double lon1, double lat2, double lon2) {
    constexpr double kEarthRadiusMeters = 6371008.8;
    const double phi1 = clampLat(lat1) * std::numbers::pi / 180.0;
    const double phi2 = clampLat(lat2) * std::numbers::pi / 180.0;
    const double dPhi = phi2 - phi1;
    const double dLambda = (lon2 - lon1) * std::numbers::pi / 180.0;

    const double a = std::sin(dPhi / 2.0) * std::sin(dPhi / 2.0) +
                     std::cos(phi1) * std::cos(phi2) * std::sin(dLambda / 2.0) * std::sin(dLambda / 2.0);
    return 2.0 * kEarthRadiusMeters * std::atan2(std::sqrt(a), std::sqrt(1.0 - a));
}

//================================================================================
EcefCoord geodeticToEcef(double latDeg, double lonDeg, double altMeters) {
    constexpr double kA = 6378137.0;
    constexpr double kF = 1.0 / 298.257223563;
    constexpr double kE2 = kF * (2.0 - kF);

    const double lat = latDeg * std::numbers::pi / 180.0;
    const double lon = lonDeg * std::numbers::pi / 180.0;
    const double sinLat = std::sin(lat);
    const double cosLat = std::cos(lat);
    const double sinLon = std::sin(lon);
    const double cosLon = std::cos(lon);
    const double n = kA / std::sqrt(1.0 - kE2 * sinLat * sinLat);

    return EcefCoord{
            (n + altMeters) * cosLat * cosLon,
            (n + altMeters) * cosLat * sinLon,
            (n * (1.0 - kE2) + altMeters) * sinLat};
}

//================================================================================
GeoCoord ecefToGeodetic(double x, double y, double z) {
    constexpr double kA = 6378137.0;
    constexpr double kF = 1.0 / 298.257223563;
    constexpr double kE2 = kF * (2.0 - kF);

    const double p = std::hypot(x, y);
    if (p < 1e-12 && std::abs(z) < 1e-12) {
        return GeoCoord{};
    }
    const double lon = std::atan2(y, x);
    double lat = std::atan2(z, p * (1.0 - kE2));
    double alt = 0.0;
    for (int i = 0; i < 8; ++i) {
        const double sinLat = std::sin(lat);
        const double n = kA / std::sqrt(1.0 - kE2 * sinLat * sinLat);
        alt = (std::abs(std::cos(lat)) > 1e-10)
                ? (p / std::cos(lat) - n)
                : (std::abs(z) - n * (1.0 - kE2));
        const double nextLat = std::atan2(z, p * (1.0 - kE2 * n / (n + alt)));
        if (std::abs(nextLat - lat) < 1e-13) {
            lat = nextLat;
            break;
        }
        lat = nextLat;
    }
    return GeoCoord{lat * 180.0 / std::numbers::pi, lon * 180.0 / std::numbers::pi, alt, true};
}

}  // namespace Geo
