#include "MapPoint.h"

#include "GeoCoord.h"

#include <algorithm>

namespace {

constexpr double kMaxProximityMeters = 100.0;
constexpr double kMinProximityMeters = 5.0;
constexpr double kPoorAccuracyMeters = 3.0;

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

    if (method != PointMethod::MapCoordinates && gps.valid) {
        record.lat = gps.lat;
        record.lon = gps.lon;
        record.alt = gps.altMsl;
        record.gpsLat = gps.lat;
        record.gpsLon = gps.lon;
        record.gpsAlt = gps.altMsl;
        record.distanceM = Geo::distanceMeters(mapLat, mapLon, gps.lat, gps.lon);
        record.hAccM = gps.hAccM;
        record.vAccM = gps.vAccM;
        record.gpsType = gps.gpsType;
        record.satsUsed = gps.satsUsed;
        record.satsInView = gps.satsInView;
        record.hdop = gps.hdop;
        record.pdop = gps.pdop;
    } else {
        record.lat = mapLat;
        record.lon = mapLon;
    }

    return record;
}

//================================================================================
QString pointMethodToString(PointMethod method) {
    switch (method) {
        case PointMethod::MapCoordinates: return QStringLiteral("map");
        case PointMethod::GpsCoordinates: return QStringLiteral("gps");
        case PointMethod::LocalAveraging: return QStringLiteral("local_avg");
        case PointMethod::DeviceAveraging: return QStringLiteral("gps_avg");
        case PointMethod::PpkOnly: return QStringLiteral("ppk");
    }
    return QStringLiteral("map");
}

//================================================================================
PointMethod pointMethodFromString(const QString& text) {
    if (text == QStringLiteral("gps")) {
        return PointMethod::GpsCoordinates;
    }
    if (text == QStringLiteral("local_avg")) {
        return PointMethod::LocalAveraging;
    }
    if (text == QStringLiteral("gps_avg")) {
        return PointMethod::DeviceAveraging;
    }
    if (text == QStringLiteral("ppk")) {
        return PointMethod::PpkOnly;
    }
    return PointMethod::MapCoordinates;
}

//================================================================================
QString pointMethodDisplayName(PointMethod method) {
    switch (method) {
        case PointMethod::MapCoordinates: return QStringLiteral("Map");
        case PointMethod::GpsCoordinates: return QStringLiteral("GPS");
        case PointMethod::LocalAveraging: return QStringLiteral("Local avg");
        case PointMethod::DeviceAveraging: return QStringLiteral("GPS avg");
        case PointMethod::PpkOnly: return QStringLiteral("PPK");
    }
    return QStringLiteral("Map");
}

//================================================================================
QString stopReasonDisplayName(const QString& reason) {
    if (reason == StopReason::kMaxTime) {
        return QStringLiteral("Max time reached");
    }
    if (reason == StopReason::kEarly) {
        return QStringLiteral("Early, limit reached");
    }
    if (reason == StopReason::kManual) {
        return QStringLiteral("Finished by user");
    }
    if (reason == StopReason::kReceiver) {
        return QStringLiteral("Receiver finished");
    }
    return reason;
}

//================================================================================
bool isPoorAccuracy(std::optional<double> hAccM) {
    return hAccM && *hAccM > kPoorAccuracyMeters;
}

//================================================================================
QStringList collectionWarnings(const PointRecord& record) {
    QStringList warnings;
    const bool averaged =
            record.method == PointMethod::LocalAveraging || record.method == PointMethod::DeviceAveraging;
    if (averaged && isPoorAccuracy(record.hAccM)) {
        warnings << QStringLiteral("Poor GPS accuracy (%1 m). The position may be off by this much or more, "
                                   "even if the SD is small.")
                            .arg(*record.hAccM, 0, 'f', 1);
    }
    if (record.ppkEpochs && *record.ppkEpochs == 0) {
        warnings << QStringLiteral("The PPK file has no raw observations, so it cannot be post-processed.");
    }
    return warnings;
}
