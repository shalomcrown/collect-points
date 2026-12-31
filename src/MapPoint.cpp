#include "MapPoint.h"

#include "GeoCoord.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

constexpr double kMaxProximityMeters = 100.0;
constexpr double kMinProximityMeters = 5.0;
constexpr double kPoorAccuracyMeters = 3.0;

}  // namespace

//================================================================================
double proximityLimitMeters(std::optional<double> hAccM) {
    if (hAccM.has_value() == false || *hAccM <= 0.0) {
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
        record.undulationM = gps.undulationM;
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
bool hasEllipsoidalAlt(const PointRecord& record) {
    return record.method == PointMethod::DeviceAveraging && record.alt && record.undulationM.has_value() == false &&
           record.gpsType.contains(QStringLiteral("u-blox"), Qt::CaseInsensitive);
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

//================================================================================
std::optional<int> parseDurationSeconds(const QString& text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return std::nullopt;
    }

    auto toCheckedInt = [](double seconds) -> std::optional<int> {
        if (std::isfinite(seconds) == false || seconds < 0.0 ||
            seconds > static_cast<double>(std::numeric_limits<int>::max())) {
            return std::nullopt;
        }
        return static_cast<int>(std::llround(seconds));
    };

    // Colon-separated: H:M, H:M:S, or D:H:M:S.
    if (trimmed.contains(QLatin1Char(':'))) {
        const QStringList parts = trimmed.split(QLatin1Char(':'));
        if (parts.size() < 2 || parts.size() > 4) {
            return std::nullopt;
        }
        static const QRegularExpression kDigits(QStringLiteral("^\\d+$"));
        QList<double> values;
        values.reserve(parts.size());
        for (const QString& rawPart : parts) {
            const QString part = rawPart.trimmed();
            if (kDigits.match(part).hasMatch() == false) {
                return std::nullopt;
            }
            bool ok = false;
            const double v = part.toDouble(&ok);
            if (ok == false) {
                return std::nullopt;
            }
            values.append(v);
        }
        double total = 0.0;
        if (values.size() == 2) {
            total = values[0] * 3600.0 + values[1] * 60.0;
        } else if (values.size() == 3) {
            total = values[0] * 3600.0 + values[1] * 60.0 + values[2];
        } else {
            total = values[0] * 86400.0 + values[1] * 3600.0 + values[2] * 60.0 + values[3];
        }
        return toCheckedInt(total);
    }

    // Plain number -> seconds.
    static const QRegularExpression kPlainNumber(QStringLiteral("^\\d+(?:\\.\\d+)?$"));
    if (kPlainNumber.match(trimmed).hasMatch()) {
        bool ok = false;
        const double seconds = trimmed.toDouble(&ok);
        if (ok == false) {
            return std::nullopt;
        }
        return toCheckedInt(seconds);
    }

    // Unit-suffixed tokens: e.g. "2d", "1.5h", "1d 2h 30m 15s".
    static const QRegularExpression kUnitToken(
            QStringLiteral("(\\d+(?:\\.\\d+)?)\\s*([dhmsDHMS])"));
    double total = 0.0;
    qsizetype pos = 0;
    int matches = 0;
    while (pos < trimmed.size()) {
        while (pos < trimmed.size() && trimmed[pos].isSpace()) {
            ++pos;
        }
        if (pos >= trimmed.size()) {
            break;
        }
        const QRegularExpressionMatch match = kUnitToken.match(trimmed, pos, QRegularExpression::NormalMatch,
                                                               QRegularExpression::AnchorAtOffsetMatchOption);
        if (match.hasMatch() == false) {
            return std::nullopt;
        }
        bool ok = false;
        const double value = match.captured(1).toDouble(&ok);
        if (ok == false) {
            return std::nullopt;
        }
        const QChar unit = match.captured(2).at(0).toLower();
        double factor = 1.0;
        if (unit == QLatin1Char('d')) {
            factor = 86400.0;
        } else if (unit == QLatin1Char('h')) {
            factor = 3600.0;
        } else if (unit == QLatin1Char('m')) {
            factor = 60.0;
        }
        total += value * factor;
        pos = match.capturedEnd();
        ++matches;
    }
    if (matches == 0) {
        return std::nullopt;
    }
    return toCheckedInt(total);
}
