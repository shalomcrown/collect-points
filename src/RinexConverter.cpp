#include "RinexConverter.h"

#include <QDir>
#include <QFileInfo>

#include <array>
#include <cmath>
#include <cstdarg>
#include <cstring>
#include <string>

extern "C" {
#include "rtklib.h"
}

// RTKLIB expects the host application to provide these three progress callbacks.
extern "C" {

//================================================================================
int showmsg(const char*, ...) {
    return 0;
}

//================================================================================
void settspan(gtime_t, gtime_t) {}

//================================================================================
void settime(gtime_t) {}

}  // extern "C"

namespace {

//================================================================================
int rtklibFormatFor(GnssProtocol protocol) {
    switch (protocol) {
        case GnssProtocol::Ubx: return STRFMT_UBX;
        case GnssProtocol::NovatelBinary: return STRFMT_OEM4;
        case GnssProtocol::Sbf: return STRFMT_SEPT;
        default: return -1;
    }
}

//================================================================================
void copyString(char* dst, std::size_t dstSize, const QString& src) {
    if (dstSize == 0) {
        return;
    }
    const QByteArray utf8 = src.toUtf8();
    const std::size_t len = std::min(dstSize - 1, static_cast<std::size_t>(utf8.size()));
    std::memcpy(dst, utf8.constData(), len);
    dst[len] = '\0';
}

}  // namespace

namespace RinexConverter {

//================================================================================
GnssProtocol inferProtocolFromFile(const QString& rawPath) {
    const QString ext = QFileInfo(rawPath).suffix().toLower();
    if (ext == QStringLiteral("ubx")) {
        return GnssProtocol::Ubx;
    }
    if (ext == QStringLiteral("gps") || ext == QStringLiteral("oem7") || ext == QStringLiteral("nov")) {
        return GnssProtocol::NovatelBinary;
    }
    if (ext == QStringLiteral("sbf")) {
        return GnssProtocol::Sbf;
    }
    return GnssProtocol::None;
}

//================================================================================
RinexResult convertToRinex(const QString& rawPath,
                           GnssProtocol protocol,
                           const QString& markerName,
                           const std::optional<GeoCoord>& approxPos,
                           const QString& outputDir) {
    RinexResult result;
    const QFileInfo inputInfo(rawPath);
    if (inputInfo.exists() == false || inputInfo.size() == 0) {
        result.error = QStringLiteral("Raw PPK file does not exist or is empty.");
        return result;
    }

    if (protocol == GnssProtocol::None) {
        protocol = inferProtocolFromFile(rawPath);
    }
    const int format = rtklibFormatFor(protocol);
    if (format < 0) {
        result.error = QStringLiteral("Unsupported raw format for RINEX conversion.");
        return result;
    }

    QDir().mkpath(outputDir);
    const QString base = QDir(outputDir).filePath(inputInfo.completeBaseName());
    const QString obsPath = base + QStringLiteral(".obs");
    const QString navPath = base + QStringLiteral(".nav");

    rnxopt_t opt{};
    opt.rnxver = 304;
    opt.obstype = OBSTYPE_PR | OBSTYPE_CP | OBSTYPE_DOP | OBSTYPE_SNR;
    opt.freqtype = FREQTYPE_ALL;
    opt.navsys = SYS_GPS | SYS_GLO | SYS_GAL | SYS_QZS | SYS_SBS | SYS_CMP | SYS_IRN;
    opt.ttol = 0.005;
    opt.outiono = 1;
    opt.outtime = 1;
    opt.outleaps = 1;
    opt.autopos = 1;
    opt.phshift = 1;
    opt.halfcyc = 1;
    opt.sep_nav = 0;

    for (int i = 0; i < RNX_NUMSYS; ++i) {
        for (int j = 0; j < MAXCODE; ++j) {
            opt.mask[i][j] = '1';
        }
        opt.mask[i][MAXCODE] = '\0';
    }

    copyString(opt.prog, sizeof(opt.prog), QStringLiteral("Point Collector"));
    copyString(opt.marker, sizeof(opt.marker), markerName.isEmpty() ? inputInfo.completeBaseName() : markerName);

    if (approxPos && approxPos->valid) {
        const double alt = std::isfinite(approxPos->alt) ? approxPos->alt : 0.0;
        const EcefCoord ecef = Geo::geodeticToEcef(approxPos->lat, approxPos->lon, alt);
        opt.apppos[0] = ecef.x;
        opt.apppos[1] = ecef.y;
        opt.apppos[2] = ecef.z;
    }

    const QByteArray inBytes = rawPath.toUtf8();
    const QByteArray obsBytes = obsPath.toUtf8();
    const QByteArray navBytes = navPath.toUtf8();

    std::array<std::string, 9> outStorage;
    outStorage[0] = obsBytes.toStdString();
    outStorage[1] = navBytes.toStdString();

    std::array<char*, 9> ofile{};
    for (std::size_t i = 0; i < outStorage.size(); ++i) {
        ofile[i] = outStorage[i].data();
    }

    const int ok = convrnx(format, &opt, inBytes.constData(), ofile.data());
    if (ok == false) {
        result.error = QStringLiteral("RINEX conversion failed (no valid raw observations found).");
        return result;
    }

    if (QFileInfo::exists(obsPath) && QFileInfo(obsPath).size() > 0) {
        result.obsPath = obsPath;
        result.generatedFiles.append(obsPath);
    }
    if (QFileInfo::exists(navPath) && QFileInfo(navPath).size() > 0) {
        result.navPath = navPath;
        result.generatedFiles.append(navPath);
    }

    if (result.generatedFiles.isEmpty()) {
        result.error = QStringLiteral("Conversion finished, but no RINEX observation or navigation records were present in the raw file.");
        return result;
    }

    result.ok = true;
    return result;
}

}  // namespace RinexConverter
