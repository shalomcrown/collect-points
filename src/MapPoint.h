#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>

#include <optional>

//================================================================================
// GPS state captured when a point is saved. Fields are empty when unknown.
struct GpsSnapshot {
    bool valid = false;
    double lat = 0.0;
    double lon = 0.0;
    std::optional<double> altMsl;
    std::optional<double> undulationM;  // geoid height above the ellipsoid, as reported by the receiver
    std::optional<double> hAccM;
    std::optional<double> vAccM;
    QString gpsType;
    std::optional<int> satsUsed;
    std::optional<int> satsInView;
    std::optional<double> hdop;
    std::optional<double> pdop;
};

//================================================================================
// Ways of mapping a point.
enum class PointMethod {
    MapCoordinates,
    GpsCoordinates,
    LocalAveraging,
    DeviceAveraging,
    PpkOnly,
};

//================================================================================
struct PointRecord {
    qint64 id = -1;
    QString project;       // empty when working without a project
    QString name;
    QString timestampUtc;  // ISO 8601, UTC
    PointMethod method = PointMethod::MapCoordinates;
    double lat = 0.0;
    double lon = 0.0;
    std::optional<double> alt;  // above sea level, unless hasEllipsoidalAlt()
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
    std::optional<double> avgHStdM;  // final horizontal SD from averaging; empty if not averaging
    std::optional<double> avgVStdM;  // final vertical SD from averaging; empty if not averaging
    QString ppkFile;       // local path to raw PPK recording, empty if none

    // Post-processed PPK solution (populated when PPK processing is applied).
    std::optional<double> ppkLat;
    std::optional<double> ppkLon;
    std::optional<double> ppkAlt;          // ellipsoidal height (m)
    QString ppkQuality;                    // "FIX", "FLOAT", "SINGLE", etc.
    std::optional<double> ppkHStdM;
    std::optional<double> ppkVStdM;
    std::optional<double> ppkArRatio;
    std::optional<double> ppkBaselineKm;
    QString ppkBaseName;

    // How a background collection was set up and why it ended. Empty for other points.
    std::optional<int> collectMaxS;
    std::optional<double> collectStopBelowM;  // averaging only
    std::optional<int> collectWindowS;        // local averaging only
    std::optional<int> collectElapsedS;
    std::optional<int> collectSamples;        // averaging only
    QString stopReason;                       // see StopReason
    std::optional<int> ppkEpochs;             // raw observation epochs recorded; empty if not recording

    std::optional<double> undulationM;        // ellipsoidal height = alt + undulationM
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
// Older versions saved the ellipsoidal height of u-blox device averaging as alt. Those points are
// the ones without an undulation, which is always saved with such a height now.
bool hasEllipsoidalAlt(const PointRecord& record);

//================================================================================
QString pointMethodToString(PointMethod method);
PointMethod pointMethodFromString(const QString& text);
QString pointMethodDisplayName(PointMethod method);

//================================================================================
// Stored values of PointRecord::stopReason.
namespace StopReason {
inline const QString kMaxTime = QStringLiteral("max_time");
inline const QString kEarly = QStringLiteral("early");
inline const QString kManual = QStringLiteral("manual");
inline const QString kReceiver = QStringLiteral("receiver");
}  // namespace StopReason

QString stopReasonDisplayName(const QString& reason);

//================================================================================
// True when the receiver's horizontal accuracy is too poor to trust an averaged position.
bool isPoorAccuracy(std::optional<double> hAccM);

//================================================================================
// Problems worth showing to the user for a collected point. Empty when there are none.
QStringList collectionWarnings(const PointRecord& record);

//================================================================================
// Parses a duration into whole seconds. Accepts:
//   - plain numbers as seconds ("120")
//   - unit suffixes d/h/m/s, case-insensitive and combinable ("2d", "1.5h", "1d 2h 30m")
//   - colon-separated values: H:M (two parts = hours:minutes), H:M:S, or D:H:M:S
// Returns std::nullopt on invalid or negative input.
std::optional<int> parseDurationSeconds(const QString& text);
