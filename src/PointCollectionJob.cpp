#include "PointCollectionJob.h"

#include "SerialGpsReader.h"

#include <QDateTime>
#include <QDir>
#include <QStandardPaths>
#include <QTimer>

#include <cmath>
#include <limits>

namespace {

//================================================================================
QString sanitizeFilenamePart(const QString& text) {
    QString out;
    out.reserve(text.size());
    for (const QChar ch : text) {
        if (ch.isLetterOrNumber() || ch == QLatin1Char('-') || ch == QLatin1Char('_')) {
            out.append(ch);
        } else if (ch.isSpace()) {
            out.append(QLatin1Char('_'));
        }
    }
    return out.isEmpty() ? QStringLiteral("point") : out;
}

//================================================================================
QString makePpkFilePath(const QString& project, const QString& pointName, GnssProtocol protocol) {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/ppk");
    QDir().mkpath(dir);
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString prefix = project.isEmpty()
            ? sanitizeFilenamePart(pointName)
            : (sanitizeFilenamePart(project) + QLatin1Char('-') + sanitizeFilenamePart(pointName));
    const QString ext = QString::fromStdString(GnssCmd::ppkFileExtension(protocol));
    return QStringLiteral("%1/%2-%3.%4").arg(dir, prefix, stamp, ext);
}

//================================================================================
QString formatBytes(qint64 bytes) {
    if (bytes < 1024) {
        return QStringLiteral("%1 B").arg(bytes);
    }
    if (bytes < 1024 * 1024) {
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    }
    return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 2);
}

}  // namespace

//================================================================================
PointCollectionJob::PointCollectionJob(const CollectionOptions& options,
                                       SerialGpsReader* serialReader,
                                       const GpsSnapshot& initialGps,
                                       QObject* parent)
    : QObject(parent),
      m_options(options),
      m_serial(serialReader),
      m_latestGps(initialGps),
      m_localAverager(LocalAveragerConfig{
              static_cast<double>(options.durationSeconds),
              options.minDeviationMeters,
              static_cast<double>(options.stabilityWindowSeconds)}),
      m_tickTimer(new QTimer(this)) {
    m_tickTimer->setInterval(1000);
    connect(m_tickTimer, &QTimer::timeout, this, &PointCollectionJob::onTick);
}

//================================================================================
PointCollectionJob::~PointCollectionJob() {
    if (m_active) {
        cancel();
    }
}

//================================================================================
bool PointCollectionJob::start(QString* error) {
    if (m_options.averaging == AveragingMode::None && m_options.collectPpk == false) {
        if (error) {
            *error = QStringLiteral("Choose an averaging mode or enable PPK data collection.");
        }
        return false;
    }

    const GnssProtocol proto = (m_serial && m_serial->isRunning())
            ? m_serial->primaryProtocol()
            : GnssProtocol::None;

    if (m_options.averaging == AveragingMode::Device) {
        if (m_serial == nullptr || m_serial->isRunning() == false ||
            (proto != GnssProtocol::Ubx && proto != GnssProtocol::NovatelBinary)) {
            if (error) {
                *error = QStringLiteral("On-board GPS averaging requires a connected u-blox or NovAtel receiver.");
            }
            return false;
        }
        m_deviceProtocol = proto;
    }

    if (m_options.collectPpk) {
        if (m_serial == nullptr || m_serial->isRunning() == false ||
            (proto != GnssProtocol::Ubx && proto != GnssProtocol::NovatelBinary && proto != GnssProtocol::Sbf)) {
            if (error) {
                *error = QStringLiteral("PPK data collection requires a connected u-blox, NovAtel, or Septentrio receiver.");
            }
            return false;
        }
        m_ppkProtocol = proto;
        m_ppkPath = makePpkFilePath(m_options.project, m_options.pointName, proto);
        m_ppkFile.setFileName(m_ppkPath);
        if (m_ppkFile.open(QIODevice::WriteOnly) == false) {
            if (error) {
                *error = QStringLiteral("Could not create PPK file: %1").arg(m_ppkPath);
            }
            return false;
        }
    }

    m_active = true;
    m_elapsed.start();

    // Start on-board averaging commands if requested.
    if (m_options.averaging == AveragingMode::Device) {
        if (m_deviceProtocol == GnssProtocol::Ubx) {
            sendSerialCommands({
                GnssCmd::ubxCfgTmode3SurveyIn(static_cast<std::uint32_t>(m_options.durationSeconds),
                                              m_options.minDeviationMeters),
                GnssCmd::ubxCfgMsg(0x01, 0x3B, 1),  // UBX-NAV-SVIN @ 1 Hz
            });
        } else if (m_deviceProtocol == GnssProtocol::NovatelBinary) {
            sendSerialCommands(GnssCmd::novatelPosAveStart(
                    static_cast<double>(m_options.durationSeconds),
                    m_options.minDeviationMeters));
        }
    }

    // Start PPK raw observation + ephemeris logging if requested.
    if (m_options.collectPpk) {
        if (m_ppkProtocol == GnssProtocol::Sbf) {
            const QString knownPort = m_serial->detectedSeptentrioPort();
            if (knownPort.isEmpty() == false) {
                startSeptentrioPpk(knownPort);
            } else {
                // Ask the mosaic-X5 for its CLI prompt (e.g. "USB1>" / "COM1>") first, with fallback.
                m_waitingSeptentrioPort = true;
                m_serial->write(QByteArray("SSSSSSSSSS\r"));
                QTimer::singleShot(600, this, [this]() {
                    if (m_active && m_waitingSeptentrioPort) {
                        startSeptentrioPpk(QStringLiteral("USB1"));
                    }
                });
            }
        } else {
            sendSerialCommands(GnssCmd::ppkStartCommands(m_ppkProtocol));
        }
    }

    if (m_serial) {
        connect(m_serial, &SerialGpsReader::spoofingDetected, this, &PointCollectionJob::onSpoofingDetected);
    }

    m_tickTimer->start();
    onTick();
    return true;
}

//================================================================================
void PointCollectionJob::onSeptentrioPortDetected(const QString& port) {
    if (m_active == false || m_waitingSeptentrioPort == false) {
        return;
    }
    startSeptentrioPpk(port);
}

//================================================================================
void PointCollectionJob::startSeptentrioPpk(const QString& port) {
    m_waitingSeptentrioPort = false;
    m_septentrioPort = port;
    // The receiver drops commands that arrive while it is still handling the previous one.
    constexpr int kCommandGapMs = 250;
    int delayMs = 0;
    for (const auto& cmd : GnssCmd::ppkStartCommands(GnssProtocol::Sbf, port.toStdString())) {
        QTimer::singleShot(delayMs, this, [this, cmd]() {
            if (m_active) {
                sendSerialCommands({cmd});
            }
        });
        delayMs += kCommandGapMs;
    }
}

//================================================================================
// A low spread alone does not mean a good position: GNSS errors drift slowly, so a short run can
// look steady while being metres off. Stop early only if the receiver's own accuracy agrees.
bool PointCollectionJob::localAveragingDone(double elapsedSeconds) const {
    if (elapsedSeconds >= m_options.durationSeconds) {
        return true;
    }
    if (m_latestGps.hAccM.has_value() == false || *m_latestGps.hAccM > m_options.minDeviationMeters) {
        return false;
    }
    return m_localAverager.isComplete(elapsedSeconds);
}

//================================================================================
QString PointCollectionJob::localStopReason(double elapsedSeconds) const {
    return elapsedSeconds >= m_options.durationSeconds ? StopReason::kMaxTime : StopReason::kEarly;
}

//================================================================================
double PointCollectionJob::activeElapsedSeconds(double wallSeconds) const {
    const double currentPause = m_spoofingPaused ? std::max(0.0, wallSeconds - m_pauseStartedSec) : 0.0;
    return std::max(0.0, wallSeconds - m_pausedDurationSec - currentPause);
}

//================================================================================
void PointCollectionJob::onPositionUpdate(double lat, double lon, double altMsl, const GpsSnapshot& latestGps) {
    if (m_active == false) {
        return;
    }
    m_latestGps = latestGps;

    if (m_options.averaging == AveragingMode::Local) {
        if (m_spoofingPaused) {
            if (m_waitingUserSpoofingDecision == false && m_localAverager.isStationaryJump(lat, lon, altMsl)) {
                m_lastSpoofingSec = m_elapsed.elapsed() / 1000.0;
            }
            return;
        }
        if (m_localAverager.isStationaryJump(lat, lon, altMsl)) {
            onSpoofingDetected(QStringLiteral("Sudden position jump detected during stationary averaging"));
            return;
        }
        const double activeSec = activeElapsedSeconds(m_elapsed.elapsed() / 1000.0);
        m_localAverager.addFix(lat, lon, altMsl, activeSec);
        if (localAveragingDone(activeSec)) {
            finalizeAndEmit(localStopReason(activeSec));
        }
    }
}

//================================================================================
void PointCollectionJob::onDeviceAveragingStatus(const GnssAveragingStatus& status) {
    if (m_active == false || m_options.averaging != AveragingMode::Device) {
        return;
    }
    if (status.protocol != m_deviceProtocol) {
        return;
    }

    m_lastDeviceStatus = status;
    m_hasDeviceStatus = true;

    if (status.complete && status.hasPosition) {
        finalizeAndEmit(StopReason::kReceiver);
    }
}

//================================================================================
void PointCollectionJob::onRawFrame(GnssProtocol protocol, const QByteArray& frame) {
    if (m_active == false || m_spoofingPaused || m_options.collectPpk == false || m_ppkFile.isOpen() == false) {
        return;
    }
    if (protocol != m_ppkProtocol) {
        return;
    }

    const qint64 written = m_ppkFile.write(frame);
    if (written > 0) {
        m_ppkBytes += written;
    }
    if (GnssCmd::isRawObservation(protocol, reinterpret_cast<const std::uint8_t*>(frame.constData()),
                                  static_cast<std::size_t>(frame.size()))) {
        ++m_ppkEpochs;
    }
}

//================================================================================
void PointCollectionJob::onSpoofingDetected(const QString& reason) {
    if (m_active == false) {
        return;
    }
    if (m_options.averaging == AveragingMode::None) {
        // Only handle spoofing during averaging jobs.
        return;
    }

    const double wallSec = m_elapsed.elapsed() / 1000.0;
    m_lastSpoofingSec = wallSec;

    if (m_options.autoContinueAfterSpoofing && m_options.averaging == AveragingMode::Local) {
        if (m_spoofingPaused == false) {
            m_spoofingPaused = true;
            m_pauseStartedSec = wallSec;
            m_localAverager.removeRecentSamples(static_cast<double>(m_options.spoofingMarginSeconds));
            onTick();
        }
        return;
    }

    if (m_waitingUserSpoofingDecision == false) {
        m_spoofingPaused = true;
        m_waitingUserSpoofingDecision = true;
        m_pauseStartedSec = wallSec;
        onTick();
        emit spoofingPaused(reason);
    }
}

//================================================================================
void PointCollectionJob::keepAndFinish(bool trimRecent) {
    if (m_active == false) {
        return;
    }
    if (trimRecent && m_options.averaging == AveragingMode::Local) {
        m_localAverager.removeRecentSamples(static_cast<double>(m_options.spoofingMarginSeconds));
    }
    finalizeAndEmit(StopReason::kManual);
}

//================================================================================
void PointCollectionJob::finishNow() {
    if (m_active == false) {
        return;
    }
    finalizeAndEmit(StopReason::kManual);
}

//================================================================================
void PointCollectionJob::cancel() {
    if (m_active == false) {
        return;
    }
    m_active = false;
    m_tickTimer->stop();
    stopHardwareModes();

    if (m_ppkFile.isOpen()) {
        m_ppkFile.close();
    }
    if (m_ppkPath.isEmpty() == false) {
        QFile::remove(m_ppkPath);
        m_ppkPath.clear();
    }
    emit cancelled();
}

//================================================================================
void PointCollectionJob::onTick() {
    if (m_active == false) {
        return;
    }
    const double wallSec = m_elapsed.elapsed() / 1000.0;
    if (m_spoofingPaused && m_waitingUserSpoofingDecision == false) {
        if (wallSec - m_lastSpoofingSec >= static_cast<double>(m_options.spoofingMarginSeconds)) {
            m_pausedDurationSec += std::max(0.0, wallSec - m_pauseStartedSec);
            m_spoofingPaused = false;
        }
    }
    const double elapsedSec = activeElapsedSeconds(wallSec);

    CollectionProgress p;
    p.pointName = m_options.pointName;
    p.elapsedSeconds = static_cast<int>(elapsedSec);
    p.targetSeconds = m_options.durationSeconds;
    p.ppkBytesWritten = m_ppkBytes;

    QStringList parts;
    if (m_options.averaging == AveragingMode::Local) {
        parts << QStringLiteral("Local avg");
        p.sampleCount = m_localAverager.sampleCount();
        const GeoCoord mean = m_localAverager.meanGeodetic();
        if (mean.valid) {
            p.hasPosition = true;
            p.lat = mean.lat;
            p.lon = mean.lon;
            p.alt = mean.alt;
        }
        if (const auto hStd = m_localAverager.horizontalStdM()) {
            p.jitterOrStdM = *hStd;
            parts << QStringLiteral("H SD %1 m").arg(*hStd, 0, 'f', 3);
        } else {
            parts << QStringLiteral("%1 fixes").arg(p.sampleCount);
        }
    } else if (m_options.averaging == AveragingMode::Device) {
        parts << QStringLiteral("GPS avg");
        if (m_hasDeviceStatus) {
            p.sampleCount = m_lastDeviceStatus.observations;
            p.hasPosition = m_lastDeviceStatus.hasPosition;
            p.lat = m_lastDeviceStatus.lat;
            p.lon = m_lastDeviceStatus.lon;
            p.alt = deviceAltMsl().value_or(std::numeric_limits<double>::quiet_NaN());
            if (m_lastDeviceStatus.hStdM >= 0.0) {
                p.jitterOrStdM = m_lastDeviceStatus.hStdM;
                parts << QStringLiteral("SD %1 m").arg(m_lastDeviceStatus.hStdM, 0, 'f', 3);
            }
        } else {
            parts << QStringLiteral("waiting for receiver…");
        }
    }

    if (m_options.averaging != AveragingMode::None && m_latestGps.hAccM) {
        parts << QStringLiteral("HAcc %1 m%2")
                         .arg(*m_latestGps.hAccM, 0, 'f', 2)
                         .arg(isPoorAccuracy(m_latestGps.hAccM) ? QStringLiteral(" ⚠ poor") : QString());
    }

    if (m_options.collectPpk) {
        // Allows for the start commands and the receiver's first epochs.
        constexpr double kRawDataGraceSeconds = 10.0;
        const bool missing = m_ppkEpochs == 0 && elapsedSec >= kRawDataGraceSeconds;
        parts << QStringLiteral("PPK %1%2").arg(
                formatBytes(m_ppkBytes), missing ? QStringLiteral(" ⚠ no raw data") : QString());
    }

    if (m_spoofingPaused) {
        if (m_waitingUserSpoofingDecision) {
            parts << QStringLiteral("⚠ Spoofing — paused");
        } else {
            const int remaining = std::max(0, static_cast<int>(std::ceil(
                    static_cast<double>(m_options.spoofingMarginSeconds) - (wallSec - m_lastSpoofingSec))));
            parts << QStringLiteral("⚠ Spoofing — paused (resuming in %1 s)").arg(remaining);
        }
    }

    parts << QStringLiteral("%1/%2 s").arg(p.elapsedSeconds).arg(p.targetSeconds);
    p.summary = parts.join(QStringLiteral(" · "));
    emit progressChanged(p);

    // Auto-stop when PPK-only duration finishes, or local averaging reaches maxDurationSeconds.
    if (m_spoofingPaused == false) {
        if (m_options.averaging == AveragingMode::None && elapsedSec >= m_options.durationSeconds) {
            finalizeAndEmit(StopReason::kMaxTime);
        } else if (m_options.averaging == AveragingMode::Local && localAveragingDone(elapsedSec)) {
            finalizeAndEmit(localStopReason(elapsedSec));
        }
    }
}

//================================================================================
void PointCollectionJob::sendSerialCommands(const std::vector<std::vector<std::uint8_t>>& commands) {
    if (m_serial == nullptr || m_serial->isRunning() == false) {
        return;
    }
    for (const auto& cmd : commands) {
        m_serial->write(QByteArray(reinterpret_cast<const char*>(cmd.data()), static_cast<int>(cmd.size())));
    }
}

//================================================================================
void PointCollectionJob::stopHardwareModes() {
    if (m_options.averaging == AveragingMode::Device) {
        if (m_deviceProtocol == GnssProtocol::Ubx) {
            std::vector<std::vector<std::uint8_t>> cmds;
            cmds.push_back(GnssCmd::ubxCfgMsg(0x01, 0x3B, 0));  // disable UBX-NAV-SVIN
            if (m_options.keepStaticMode == false) {
                cmds.push_back(GnssCmd::ubxCfgTmode3Disable());
            }
            sendSerialCommands(cmds);
        } else if (m_deviceProtocol == GnssProtocol::NovatelBinary) {
            sendSerialCommands(GnssCmd::novatelPosAveStop(m_options.keepStaticMode));
        }
    }
    if (m_options.collectPpk) {
        sendSerialCommands(GnssCmd::ppkStopCommands(m_ppkProtocol, m_septentrioPort.toStdString()));
    }
}

//================================================================================
std::optional<double> PointCollectionJob::deviceAltMsl() const {
    if (std::isfinite(m_lastDeviceStatus.alt) == false) {
        return std::nullopt;
    }
    if (m_lastDeviceStatus.altIsEllipsoidal == false) {
        return m_lastDeviceStatus.alt;
    }
    if (m_latestGps.undulationM.has_value() == false) {
        return std::nullopt;
    }
    return m_lastDeviceStatus.alt - *m_latestGps.undulationM;
}

//================================================================================
void PointCollectionJob::finalizeAndEmit(const QString& stopReason) {
    m_active = false;
    m_tickTimer->stop();
    stopHardwareModes();

    if (m_ppkFile.isOpen()) {
        m_ppkFile.flush();
        m_ppkFile.close();
    }

    GpsSnapshot finalGps = m_latestGps;
    PointMethod method = PointMethod::PpkOnly;
    std::optional<double> avgHStdM;
    std::optional<double> avgVStdM;

    if (m_options.averaging == AveragingMode::Local) {
        method = PointMethod::LocalAveraging;
        const GeoCoord mean = m_localAverager.meanGeodetic();
        if (mean.valid) {
            finalGps.valid = true;
            finalGps.lat = mean.lat;
            finalGps.lon = mean.lon;
            if (std::isfinite(mean.alt)) {
                finalGps.altMsl = mean.alt;
            }
            avgHStdM = m_localAverager.horizontalStdM();
            avgVStdM = m_localAverager.verticalStdM();
        }
    } else if (m_options.averaging == AveragingMode::Device) {
        method = PointMethod::DeviceAveraging;
        if (m_hasDeviceStatus && m_lastDeviceStatus.hasPosition) {
            finalGps.valid = true;
            finalGps.lat = m_lastDeviceStatus.lat;
            finalGps.lon = m_lastDeviceStatus.lon;
            finalGps.altMsl = deviceAltMsl();  // empty rather than wrong when it cannot be converted
            if (m_lastDeviceStatus.hStdM >= 0.0) {
                avgHStdM = m_lastDeviceStatus.hStdM;
            }
            if (m_lastDeviceStatus.vStdM >= 0.0) {
                avgVStdM = m_lastDeviceStatus.vStdM;
            }
        }
    }

    PointRecord record = makePointRecord(
            m_options.pointName, method, m_options.mapLat, m_options.mapLon,
            finalGps, QDateTime::currentDateTimeUtc(), m_options.project);
    record.avgHStdM = avgHStdM;
    record.avgVStdM = avgVStdM;
    record.ppkFile = m_ppkPath;
    record.collectMaxS = m_options.durationSeconds;
    record.collectElapsedS = static_cast<int>(m_elapsed.elapsed() / 1000);
    record.stopReason = stopReason;
    if (m_options.averaging != AveragingMode::None) {
        record.collectStopBelowM = m_options.minDeviationMeters;
    }
    if (m_options.averaging == AveragingMode::Local) {
        record.collectWindowS = m_options.stabilityWindowSeconds;
        record.collectSamples = m_localAverager.sampleCount();
    } else if (m_options.averaging == AveragingMode::Device && m_hasDeviceStatus) {
        record.collectSamples = m_lastDeviceStatus.observations;
    }
    if (m_options.collectPpk) {
        record.ppkEpochs = m_ppkEpochs;
    }

    emit completed(record, m_ppkProtocol);
}
