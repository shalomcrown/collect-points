#pragma once

#include "GeoCoord.h"
#include "GnssProtocol.h"
#include "LocalPointAverager.h"
#include "MapPoint.h"

#include <QElapsedTimer>
#include <QFile>
#include <QObject>
#include <QString>

#include <optional>

class QTimer;
class SerialGpsReader;

//================================================================================
enum class AveragingMode { None, Local, Device };

//================================================================================
struct CollectionOptions {
    QString pointName;
    QString project;
    double mapLat = 0.0;
    double mapLon = 0.0;
    AveragingMode averaging = AveragingMode::Local;
    bool collectPpk = false;
    int durationSeconds = 120;
    double minDeviationMeters = 0.05;
    int stabilityWindowSeconds = 60;
    bool keepStaticMode = false;
};

//================================================================================
struct CollectionProgress {
    QString pointName;
    QString summary;
    int elapsedSeconds = 0;
    int targetSeconds = 0;
    qint64 ppkBytesWritten = 0;
    int sampleCount = 0;
    std::optional<double> jitterOrStdM;
    bool hasPosition = false;
    double lat = 0.0;
    double lon = 0.0;
    double alt = 0.0;
};

//================================================================================
// Runs background point averaging and/or PPK raw data collection while the map stays usable.
class PointCollectionJob : public QObject {
    Q_OBJECT

public:
    PointCollectionJob(const CollectionOptions& options,
                       SerialGpsReader* serialReader,
                       const GpsSnapshot& initialGps,
                       QObject* parent = nullptr);
    ~PointCollectionJob() override;

    bool start(QString* error = nullptr);
    void onPositionUpdate(double lat, double lon, double altMsl, const GpsSnapshot& latestGps);
    void onDeviceAveragingStatus(const GnssAveragingStatus& status);
    void onRawFrame(GnssProtocol protocol, const QByteArray& frame);
    void onSeptentrioPortDetected(const QString& port);
    void onSpoofingDetected(const QString& reason);

    void finishNow();
    void cancel();

    //================================================================================
    bool isActive() const { return m_active; }

    //================================================================================
    GnssProtocol ppkProtocol() const { return m_ppkProtocol; }

signals:
    void progressChanged(const CollectionProgress& progress);
    void completed(const PointRecord& record, GnssProtocol ppkProtocol);
    void cancelled();
    void aborted(const QString& reason);

private:
    void onTick();
    void sendSerialCommands(const std::vector<std::vector<std::uint8_t>>& commands);
    void startSeptentrioPpk(const QString& port);
    bool localAveragingDone(double elapsedSeconds) const;
    void stopHardwareModes();
    void finalizeAndEmit(const QString& stopReason);
    std::optional<double> deviceAltMsl() const;
    QString localStopReason(double elapsedSeconds) const;

    CollectionOptions m_options;
    SerialGpsReader* m_serial = nullptr;
    GpsSnapshot m_latestGps;
    LocalPointAverager m_localAverager;

    QTimer* m_tickTimer = nullptr;
    QElapsedTimer m_elapsed;
    bool m_active = false;

    GnssProtocol m_deviceProtocol = GnssProtocol::None;
    GnssProtocol m_ppkProtocol = GnssProtocol::None;
    GnssAveragingStatus m_lastDeviceStatus;
    bool m_hasDeviceStatus = false;

    QString m_septentrioPort;
    bool m_waitingSeptentrioPort = false;
    QFile m_ppkFile;
    QString m_ppkPath;
    qint64 m_ppkBytes = 0;
    int m_ppkEpochs = 0;
};
