#include "MapPoint.h"

#include "GeoCoord.h"

#include <algorithm>

namespace {

constexpr double kMaxProximityMeters = 100.0;
constexpr double kMinProximityMeters = 5.0;

}  // namespace

//================================================================================
double proximityLimitMeters(std::optional<double> hAccM) {
    if (!hAccM || *hAccM <= 0.0) {
        return kMaxProximityMeters;
    }
    return std::min(kMaxProximityMeters, std::max(2.0 * *hAccM, kMinProximityMeters));
}

//================================================================================
PointRecord makePointRecord(const QString& name, PointMethod method, double mapLat, double mapLon,
                            const GpsSnapshot& gps, const QDateTime& nowUtc,
                            const QString& project) {
    PointRecord record;
    record.project = project.trimmed();
    record.name = name.trimmed();
    record.timestampUtc = nowUtc.toUTC().toString(Qt::ISODate);
    record.method = method;

    if (method == PointMethod::GpsCoordinates && gps.valid) {
        record.lat = gps.lat;
        record.lon = gps.lon;
        record.alt = gps.altMsl;
    } else {
        record.lat = mapLat;
        record.lon = mapLon;
    }

    if (gps.valid) {
        record.gpsLat = gps.lat;
        record.gpsLon = gps.lon;
        record.gpsAlt = gps.altMsl;
        record.distanceM = Geo::distanceMeters(mapLat, mapLon, gps.lat, gps.lon);
    }

    record.hAccM = gps.hAccM;
    record.vAccM = gps.vAccM;
    record.gpsType = gps.gpsType;
    record.satsUsed = gps.satsUsed;
    record.satsInView = gps.satsInView;
    record.hdop = gps.hdop;
    record.pdop = gps.pdop;
    return record;
}

//================================================================================
QString pointMethodToString(PointMethod method) {
    return method == PointMethod::GpsCoordinates ? QStringLiteral("gps") : QStringLiteral("map");
}
