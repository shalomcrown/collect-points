#pragma once

#include <QDateTime>
#include <QString>

#include <optional>

//================================================================================
// GPS state captured when a point is saved. Fields are empty when unknown.
struct GpsSnapshot {
    bool valid = false;
    double lat = 0.0;
    double lon = 0.0;
    std::optional<double> altMsl;
    std::optional<double> hAccM;
    std::optional<double> vAccM;
    QString gpsType;
    std::optional<int> satsUsed;
    std::optional<int> satsInView;
    std::optional<double> hdop;
    std::optional<double> pdop;
};

//================================================================================
// Ways of mapping a point. More will be added later.
enum class PointMethod { MapCoordinates, GpsCoordinates };

//================================================================================
struct PointRecord {
    qint64 id = -1;
    QString project;       // empty when working without a project
    QString name;
    QString timestampUtc;  // ISO 8601, UTC
    PointMethod method = PointMethod::MapCoordinates;
    double lat = 0.0;
    double lon = 0.0;
    std::optional<double> alt;
    std::optional<double> gpsLat;
    std::optional<double> gpsLon;
    std::optional<double> gpsAlt;
    std::optional<double> distanceM;  // map point to GPS fix
    std::optional<double> hAccM;
    std::optional<double> vAccM;
    QString gpsType;
    std::optional<int> satsUsed;
    std::optional<int> satsInView;
    std::optional<double> hdop;
    std::optional<double> pdop;
};

//================================================================================
// Largest allowed distance between the map point and the GPS fix. Capped at 100 m and
// tightened to twice the horizontal accuracy when the receiver reports it (minimum 5 m).
double proximityLimitMeters(std::optional<double> hAccM);

//================================================================================
// Builds a record for the chosen method. GpsCoordinates requires gps.valid.
PointRecord makePointRecord(const QString& name, PointMethod method, double mapLat, double mapLon,
                            const GpsSnapshot& gps, const QDateTime& nowUtc,
                            const QString& project = {});

//================================================================================
QString pointMethodToString(PointMethod method);
