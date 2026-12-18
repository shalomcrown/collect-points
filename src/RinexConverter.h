#pragma once

#include "GeoCoord.h"
#include "GnssProtocol.h"

#include <QString>
#include <QStringList>

#include <optional>

//================================================================================
struct RinexResult {
    bool ok = false;
    QString obsPath;
    QString navPath;
    QStringList generatedFiles;
    QString error;
};

//================================================================================
// Converts receiver-native raw GNSS logs (.ubx, .gps, .sbf) into RINEX 3.04
// observation (.obs) and navigation (.nav) files using RTKLIB's convrnx.
namespace RinexConverter {

GnssProtocol inferProtocolFromFile(const QString& rawPath);

RinexResult convertToRinex(const QString& rawPath,
                           GnssProtocol protocol,
                           const QString& markerName,
                           const std::optional<GeoCoord>& approxPos,
                           const QString& outputDir);

}  // namespace RinexConverter
