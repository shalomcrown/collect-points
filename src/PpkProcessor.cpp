#include "PpkProcessor.h"

#include "HatanakaDecoder.h"
#include "RinexConverter.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTextStream>

#include <cmath>
#include <mutex>
#include <vector>

extern "C" {
#include "rtklib.h"
}

namespace {

std::mutex g_rtklibMutex;

//================================================================================
QString defaultWorkDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/ppk/work");
}

//================================================================================
// Resolves an obs file: if it is a raw receiver log (.ubx/.sbf/.gps), converts it
// to RINEX 3.04 into workDir and appends any generated nav file to navOut.
bool ensureRinexFile(const QString& inputPath,
                     const QString& markerName,
                     const std::optional<GeoCoord>& approxPos,
                     const QString& workDir,
                     QString* obsOut,
                     QStringList* navOut,
                     QString* error) {
    if (PpkProcessor::isRinexObsFile(inputPath)) {
        *obsOut = inputPath;
        return true;
    }

    if (HatanakaDecoder::isCompressedObsFile(inputPath)) {
        const QString restoredName = QFileInfo(HatanakaDecoder::restoredPathFor(inputPath)).fileName();
        const QString restored = QDir(workDir).filePath(restoredName);
        QString decodeError;
        if (HatanakaDecoder::decompressFile(inputPath, restored, &decodeError) == false) {
            if (error) {
                *error = QStringLiteral("Hatanaka decoding failed: %1").arg(decodeError);
            }
            return false;
        }
        *obsOut = restored;
        return true;
    }

    const GnssProtocol proto = RinexConverter::inferProtocolFromFile(inputPath);
    if (proto == GnssProtocol::None) {
        if (error) {
            *error = QStringLiteral("Unsupported GNSS file format: %1").arg(QFileInfo(inputPath).fileName());
        }
        return false;
    }

    const RinexResult rnx = RinexConverter::convertToRinex(inputPath, proto, markerName, approxPos, workDir);
    if (rnx.ok == false || rnx.obsPath.isEmpty()) {
        if (error) {
            *error = rnx.error.isEmpty() ? QStringLiteral("RINEX conversion failed.") : rnx.error;
        }
        return false;
    }
    *obsOut = rnx.obsPath;
    if (rnx.navPath.isEmpty() == false && QFileInfo::exists(rnx.navPath) && navOut) {
        navOut->append(rnx.navPath);
    }
    return true;
}

}  // namespace

namespace PpkProcessor {

//================================================================================
bool isRinexObsFile(const QString& path) {
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == QStringLiteral("obs") || ext == QStringLiteral("rnx")) {
        return true;
    }
    // Classic RINEX 2.x observation extensions: .24o, .25o, .26o, etc.
    static const QRegularExpression re(QStringLiteral("^\\d{2}o$"));
    return re.match(ext).hasMatch();
}

//================================================================================
QString qualityNameForCode(int rtklibQ) {
    switch (rtklibQ) {
        case 1: return QStringLiteral("FIX");
        case 2: return QStringLiteral("FLOAT");
        case 3: return QStringLiteral("SBAS");
        case 4: return QStringLiteral("DGPS");
        case 5: return QStringLiteral("SINGLE");
        case 6: return QStringLiteral("PPP");
        default: return QStringLiteral("NONE");
    }
}

//================================================================================
PpkPointResult parsePosContent(const QString& content) {
    PpkPointResult result;
    std::optional<GeoCoord> refPos;

    struct Epoch {
        double lat = 0.0;
        double lon = 0.0;
        double alt = 0.0;
        int q = 0;
        double sdn = 0.0;
        double sde = 0.0;
        double sdu = 0.0;
        double ratio = 0.0;
    };

    std::vector<Epoch> epochs;
    int bestQ = 99;
    int fixedCount = 0;

    const QStringList lines = content.split(QLatin1Char('\n'));
    for (const QString& rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty()) {
            continue;
        }

        if (line.startsWith(QLatin1Char('%'))) {
            // Look for "% ref pos   :   32.085300000   34.781800000    45.1234"
            if (line.contains(QStringLiteral("ref pos"), Qt::CaseInsensitive)) {
                const int colon = line.indexOf(QLatin1Char(':'));
                if (colon >= 0) {
                    const QStringList parts = line.mid(colon + 1).simplified().split(QLatin1Char(' '));
                    if (parts.size() >= 3) {
                        bool ok1 = false, ok2 = false, ok3 = false;
                        const double lat = parts[0].toDouble(&ok1);
                        const double lon = parts[1].toDouble(&ok2);
                        const double alt = parts[2].toDouble(&ok3);
                        if (ok1 && ok2) {
                            refPos = GeoCoord{lat, lon, ok3 ? alt : 0.0, true};
                        }
                    }
                }
            }
            continue;
        }

        // Standard RTKLIB LLH row:
        // YYYY/MM/DD HH:MM:SS.SSS  lat  lon  height  Q  ns  sdn  sde  sdu  sdne  sdeu  sdun  age  ratio
        const QStringList parts = line.simplified().split(QLatin1Char(' '));
        if (parts.size() < 15) {
            continue;
        }

        bool okLat = false, okLon = false, okAlt = false, okQ = false;
        Epoch ep;
        ep.lat = parts[2].toDouble(&okLat);
        ep.lon = parts[3].toDouble(&okLon);
        ep.alt = parts[4].toDouble(&okAlt);
        ep.q = parts[5].toInt(&okQ);
        ep.sdn = parts[7].toDouble();
        ep.sde = parts[8].toDouble();
        ep.sdu = parts[9].toDouble();
        ep.ratio = parts[14].toDouble();
        if (okLat == false || okLon == false || okAlt == false || okQ == false || ep.q <= 0) {
            continue;
        }

        epochs.push_back(ep);
        if (ep.q == 1) {
            ++fixedCount;
        }
        if (ep.q < bestQ) {
            bestQ = ep.q;
        }
    }

    if (epochs.empty()) {
        result.error = QStringLiteral("No valid solution epochs were produced by RTKLIB.");
        return result;
    }

    // In static combined mode, take the last epoch at the best quality level (highest convergence).
    const Epoch* chosen = nullptr;
    for (auto it = epochs.rbegin(); it != epochs.rend(); ++it) {
        if (it->q == bestQ) {
            chosen = &(*it);
            break;
        }
    }
    if (chosen == nullptr) {
        chosen = &epochs.back();
    }

    result.ok = true;
    result.lat = chosen->lat;
    result.lon = chosen->lon;
    result.altEllipsoidalM = chosen->alt;
    result.qualityCode = chosen->q;
    result.quality = qualityNameForCode(chosen->q);
    result.hStdM = std::hypot(chosen->sdn, chosen->sde);
    result.vStdM = std::abs(chosen->sdu);
    result.arRatio = chosen->ratio;
    result.fixedEpochs = fixedCount;
    result.totalEpochs = static_cast<int>(epochs.size());

    if (refPos && refPos->valid) {
        result.baselineKm = Geo::distanceMeters(refPos->lat, refPos->lon, result.lat, result.lon) / 1000.0;
    }
    return result;
}

//================================================================================
PpkPointResult parsePosFile(const QString& posPath) {
    QFile file(posPath);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text) == false) {
        PpkPointResult r;
        r.error = QStringLiteral("Could not open solution file: %1").arg(posPath);
        return r;
    }
    QTextStream in(&file);
    PpkPointResult r = parsePosContent(in.readAll());
    r.solutionPath = posPath;
    return r;
}

//================================================================================
PpkPointResult processPoint(const PointRecord& point,
                            const PpkBaseInput& base,
                            const PpkOptions& options,
                            const QString& workDir) {
    PpkPointResult result;
    result.baseName = base.baseName;

    if (point.ppkFile.isEmpty() || QFileInfo::exists(point.ppkFile) == false) {
        result.error = QStringLiteral("Rover PPK file is missing.");
        return result;
    }
    if (base.obsFiles.isEmpty()) {
        result.error = QStringLiteral("No base station observation files were provided.");
        return result;
    }

    const QString dir = workDir.isEmpty() ? defaultWorkDir() : workDir;
    QDir().mkpath(dir);

    std::optional<GeoCoord> approxRover;
    if (point.gpsLat && point.gpsLon) {
        approxRover = GeoCoord{*point.gpsLat, *point.gpsLon, point.gpsAlt.value_or(0.0), true};
    } else {
        approxRover = GeoCoord{point.lat, point.lon, point.alt.value_or(0.0), true};
    }

    QString roverObs;
    QStringList navFiles = base.navFiles;
    QString convErr;
    if (ensureRinexFile(point.ppkFile, point.name, approxRover, dir, &roverObs, &navFiles, &convErr) == false) {
        result.error = QStringLiteral("Rover RINEX conversion failed: %1").arg(convErr);
        return result;
    }

    QStringList baseObsList;
    for (const QString& b : base.obsFiles) {
        QString bObs;
        if (ensureRinexFile(b, QStringLiteral("BASE"), base.basePosition, dir, &bObs, &navFiles, &convErr) == false) {
            result.error = QStringLiteral("Base RINEX conversion failed: %1").arg(convErr);
            return result;
        }
        baseObsList.append(bObs);
    }

    // Build RTKLIB input list: rover obs, base obs, then nav files.
    std::vector<QByteArray> utf8Paths;
    utf8Paths.push_back(roverObs.toUtf8());
    for (const QString& bObs : baseObsList) utf8Paths.push_back(bObs.toUtf8());
    for (const QString& nav : navFiles) {
        if (nav.isEmpty() == false && QFileInfo::exists(nav)) {
            utf8Paths.push_back(nav.toUtf8());
        }
    }

    std::vector<const char*> infiles;
    infiles.reserve(utf8Paths.size());
    for (const QByteArray& p : utf8Paths) infiles.push_back(p.constData());

    const QString outPath = QDir(dir).filePath(QFileInfo(point.ppkFile).completeBaseName() + QStringLiteral(".pos"));
    const QByteArray outPathUtf8 = outPath.toUtf8();

    prcopt_t popt = prcopt_default;
    popt.mode = PMODE_STATIC;
    popt.soltype = options.combinedForwardBackward ? 2 : 0;  // 2 = combined, 0 = forward
    popt.nf = 3;
    popt.elmin = options.elevationMaskDeg * D2R;
    popt.navsys = SYS_GPS | SYS_GLO | SYS_GAL | SYS_QZS | SYS_CMP;
    popt.modear = options.fixAndHold ? ARMODE_FIXHOLD : ARMODE_CONT;
    popt.glomodear = GLO_ARMODE_AUTOCAL;
    popt.antdel[0][2] = options.roverAntennaHeightM;
    popt.antdel[1][2] = base.baseAntennaHeightM;

    if (base.basePosition && base.basePosition->valid) {
        popt.refpos = POSOPT_POS_LLH;
        popt.rb[0] = base.basePosition->lat * D2R;
        popt.rb[1] = base.basePosition->lon * D2R;
        popt.rb[2] = std::isfinite(base.basePosition->alt) ? base.basePosition->alt : 0.0;
    } else {
        popt.refpos = POSOPT_RINEX;
    }

    solopt_t sopt = solopt_default;
    sopt.posf = SOLF_LLH;
    sopt.times = TIMES_GPST;
    sopt.timef = 1;
    sopt.degf = 0;
    sopt.outhead = 1;
    sopt.outopt = 0;
    sopt.height = 0;  // ellipsoidal height

    filopt_t fopt{};

    int ret = -1;
    {
        std::lock_guard<std::mutex> lock(g_rtklibMutex);
        const gtime_t ts{0, 0.0};
        const gtime_t te{0, 0.0};
        ret = postpos(ts, te, 0.0, 0.0, &popt, &sopt, &fopt,
                      infiles.data(), static_cast<int>(infiles.size()),
                      outPathUtf8.constData(), "", "");
    }

    if (ret != 0 && QFileInfo::exists(outPath) == false) {
        result.error = QStringLiteral("RTKLIB postpos failed (code %1).").arg(ret);
        return result;
    }

    result = parsePosFile(outPath);
    result.baseName = base.baseName.isEmpty() ? QFileInfo(base.obsFiles.first()).fileName() : base.baseName;

    if (result.ok) {
        const double origLat = point.gpsLat.value_or(point.lat);
        const double origLon = point.gpsLon.value_or(point.lon);
        result.shiftFromOriginalM = Geo::distanceMeters(origLat, origLon, result.lat, result.lon);
        if (result.baselineKm.has_value() == false && base.basePosition && base.basePosition->valid) {
            result.baselineKm =
                    Geo::distanceMeters(base.basePosition->lat, base.basePosition->lon, result.lat, result.lon) /
                    1000.0;
        }
    }
    return result;
}

}  // namespace PpkProcessor
