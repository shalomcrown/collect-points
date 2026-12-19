#pragma once

#include "GeoCoord.h"
#include "MapPoint.h"

#include <QString>
#include <QStringList>

#include <optional>

//================================================================================
struct PpkBaseInput {
    QStringList obsFiles;                    // RINEX obs (.obs/.rnx/.??o) or raw (.ubx/.sbf/.gps)
    QStringList navFiles;                    // optional RINEX nav (.nav/.??n/.??p)
    std::optional<GeoCoord> basePosition;    // optional surveyed base lat/lon/ellipsoidal alt
    double baseAntennaHeightM = 0.0;
    QString baseName;                        // display label saved into PointRecord::ppkBaseName
};

//================================================================================
struct PpkOptions {
    double elevationMaskDeg = 15.0;
    double roverAntennaHeightM = 0.0;
    bool combinedForwardBackward = true;     // SOLTYPE_COMBINED vs SOLTYPE_FORWARD
    bool fixAndHold = true;                  // ARMODE_FIXHOLD vs ARMODE_CONT
};

//================================================================================
struct PpkPointResult {
    bool ok = false;
    QString error;

    double lat = 0.0;
    double lon = 0.0;
    double altEllipsoidalM = 0.0;
    int qualityCode = 0;                     // RTKLIB Q: 1=FIX, 2=FLOAT, 4=DGPS, 5=SINGLE
    QString quality;                         // "FIX", "FLOAT", "DGPS", "SINGLE", "NONE"
    double hStdM = 0.0;                      // horizontal SD: hypot(sdn, sde)
    double vStdM = 0.0;                      // vertical SD: sdu
    double arRatio = 0.0;
    int fixedEpochs = 0;
    int totalEpochs = 0;
    std::optional<double> baselineKm;
    std::optional<double> shiftFromOriginalM;
    QString solutionPath;
    QString baseName;
};

//================================================================================
// Runs RTKLIB post-processing (postpos) in-process for stationary PPK points.
namespace PpkProcessor {

bool isRinexObsFile(const QString& path);
QString qualityNameForCode(int rtklibQ);

// Parses an RTKLIB LLH .pos file (SOLF_LLH) into a summary result.
PpkPointResult parsePosContent(const QString& content);
PpkPointResult parsePosFile(const QString& posPath);

// Processes a single PointRecord against the supplied base station files.
// Thread-safe: internal RTKLIB calls are serialized behind a mutex.
PpkPointResult processPoint(const PointRecord& point,
                            const PpkBaseInput& base,
                            const PpkOptions& options = {},
                            const QString& workDir = {});

}  // namespace PpkProcessor
