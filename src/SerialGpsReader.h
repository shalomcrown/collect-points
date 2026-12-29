#pragma once

#include "GnssProtocol.h"
#include "GpsConfig.h"

#include <QByteArray>
#include <QObject>
#include <QStringList>

#ifdef Q_OS_ANDROID
#include <atomic>
#include <optional>
#include <thread>
#endif

class QSocketNotifier;
class QTcpSocket;
class QTimer;
class QUdpSocket;

//================================================================================
// Reads an external GNSS receiver from a serial port and emits positions.
//
// Linux/desktop uses POSIX termios; Android uses UsbManager via UsbSerialHelper.
// Windows COM support is not implemented yet.
class SerialGpsReader : public QObject {
    Q_OBJECT

public:
    explicit SerialGpsReader(QObject* parent = nullptr);
    ~SerialGpsReader() override;

    static bool isSupported();
    static QStringList availableDevices();

    // With autoBaud, sweeps the standard rates until checksum-valid frames arrive.
    bool start(const GpsConfig& config);
    void stop();
    bool isRunning() const;
    bool write(const QByteArray& data);
    void setApproximatePosition(double latDeg, double lonDeg, double altMeters = 0.0);

    GnssProtocol primaryProtocol() const;

    // How long to wait for a fix before asking the receiver for one (default 5 s).
    void setFixTimeout(int milliseconds);
    bool switchToRoverMode();

    // Fixes the receiver at a known position as an RTK base. Commands are sent spaced out; true means
    // the first was sent, not that the receiver accepted them.
    bool setBaseStation(const BaseStationSettings& settings);

    //================================================================================
    // Latest fix from this connection, if any.
    std::optional<GnssFix> lastFix() const { return m_lastFix; }

    //================================================================================
    // Latest geoid undulation reported by the receiver, if any.
    std::optional<double> undulation() const { return m_undulation; }

    //================================================================================
    QString detectedSeptentrioPort() const { return m_septentrioPort; }

signals:
    void positionUpdated(double lat, double lon, double altitudeMsl, double accuracyMeters);
    void baudRateLocked(int baudRate);
    void statusChanged(const QString& message);
    void hudInfoChanged(const GpsHudInfo& info);
    void averagingStatusUpdated(const GnssAveragingStatus& status);
    void rawFrameReceived(GnssProtocol protocol, const QByteArray& frame);
    void septentrioPortDetected(const QString& port);
    void spoofingDetected(const QString& reason);
    void fixedModeDetected(GnssProtocol protocol);

private:
    bool tryBaudRate(int baudRate);
    bool startTcp(const QString& host, int port);
    bool startUdp(const QString& host, int port);
    void lockBaudRate();
    void maybeEnableNativeFixes();
    void beginNetworkFixSearch();
    bool sendCommands(const std::vector<std::vector<std::uint8_t>>& commands);
    void requestSbfOutput();
    void finishSbfOutput();
    void onFixWatchdogTimeout();
    void emitHudInfo();
    void feedChunk(const std::uint8_t* data, std::size_t size);
    void onReadable();
    void onTcpReadyRead();
    void onUdpReadyRead();
    void onDwellExpired();
#ifdef Q_OS_ANDROID
    void onAndroidPermissionPoll();
    void startAndroidReaderThread();
#endif

    int m_fd = -1;
    QString m_devicePath;
    QSocketNotifier* m_notifier = nullptr;
    QTcpSocket* m_tcpSocket = nullptr;
    QUdpSocket* m_udpSocket = nullptr;
    QTimer* m_dwellTimer = nullptr;
    QTimer* m_fixWatchdogTimer = nullptr;
    QTimer* m_reconnectTimer = nullptr;
    QString m_networkHost;
    int m_networkPort = 0;
    QString m_networkRateLabel;
    bool m_networkProbed = false;
    QTimer* m_sbfQueryTimer = nullptr;
    bool m_sbfQueryActive = false;
    bool m_sbfOutputAdded = false;
    bool m_fixedModeNotified = false;
    QByteArray m_sbfReply;
    std::optional<GnssFix> m_lastFix;
    std::optional<double> m_undulation;
    int m_commandSequence = 0;  // changes when queued commands must no longer be sent
    GnssStreamParser m_parser;
    QString m_septentrioPort;

    bool m_autoBaud = false;
    bool m_locked = false;
    bool m_fixReceivedSinceLock = false;
    int m_baudRate = 0;
    bool m_nativeFixesRequested = false;
    bool m_hasApproxPos = false;
    double m_approxLat = 0.0;
    double m_approxLon = 0.0;
    double m_approxAlt = 0.0;
    std::vector<int> m_sweep;
    std::size_t m_sweepIndex = 0;

#ifdef Q_OS_ANDROID
    bool m_androidOpen = false;
    QTimer* m_permissionTimer = nullptr;
    int m_permissionPollsLeft = 0;
    std::atomic<bool> m_stopReader{false};
    std::thread m_readerThread;
#endif
};
