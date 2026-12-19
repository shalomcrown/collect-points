#include "SerialGpsReader.h"

#include <QDateTime>
#include <QDir>
#include <QMetaObject>
#include <QSocketNotifier>
#include <QTimer>

#include <algorithm>

#if defined(Q_OS_UNIX) && !defined(Q_OS_ANDROID)
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#define POINT_COLLECTOR_SERIAL_POSIX 1
#elif defined(Q_OS_ANDROID)
#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#endif

namespace {

// How long to listen at each baud rate before moving on.
constexpr int kDwellMs = 1200;
// Valid frames needed to lock immediately (a single frame at the wrong rate is possible).
constexpr int kFramesToLockEarly = 2;

#ifdef POINT_COLLECTOR_SERIAL_POSIX
//================================================================================
speed_t speedForBaud(int baud) {
    switch (baud) {
        case 4800: return B4800;
        case 9600: return B9600;
        case 19200: return B19200;
        case 38400: return B38400;
        case 57600: return B57600;
        case 115200: return B115200;
        case 230400: return B230400;
        case 460800: return B460800;
        case 921600: return B921600;
        default: return B0;
    }
}

//================================================================================
bool configurePort(int fd, int baud) {
    const speed_t speed = speedForBaud(baud);
    if (speed == B0) return false;

    termios tio{};
    if (tcgetattr(fd, &tio) != 0) return false;

    cfmakeraw(&tio);
    tio.c_cflag |= static_cast<tcflag_t>(CLOCAL | CREAD | CS8);
    tio.c_cflag &= ~static_cast<tcflag_t>(CSTOPB | PARENB | CRTSCTS);
    tio.c_cc[VMIN] = 0;
    tio.c_cc[VTIME] = 0;
    cfsetispeed(&tio, speed);
    cfsetospeed(&tio, speed);

    tcflush(fd, TCIOFLUSH);
    return tcsetattr(fd, TCSANOW, &tio) == 0;
}
#endif

#ifdef Q_OS_ANDROID
constexpr const char* kUsbHelperClass = "com/kirayim/pointcollector/UsbSerialHelper";
constexpr int kAndroidStatusOk = 0;
constexpr int kAndroidStatusPermissionPending = 1;
constexpr int kPermissionPollMs = 500;
constexpr int kMaxPermissionPolls = 60;  // 30 seconds

//================================================================================
QString androidLastError() {
    return QJniObject::callStaticObjectMethod<jstring>(kUsbHelperClass, "getLastError").toString();
}
#endif

//================================================================================
QString deviceHintFromName(const QString& path) {
    const QString lower = path.toLower();
    if (lower.contains(QStringLiteral("u-blox")) || lower.contains(QStringLiteral("ublox"))) {
        return QStringLiteral("u-blox");
    }
    if (lower.contains(QStringLiteral("septentrio"))) return QStringLiteral("Septentrio");
    if (lower.contains(QStringLiteral("novatel"))) return QStringLiteral("NovAtel");
    if (lower.contains(QStringLiteral("prolific"))) return QStringLiteral("Prolific");
    if (lower.contains(QStringLiteral("ftdi"))) return QStringLiteral("FTDI");
    if (lower.contains(QStringLiteral("cp210"))) return QStringLiteral("CP210x");
    if (lower.contains(QStringLiteral("ch340")) || lower.contains(QStringLiteral("ch341"))) {
        return QStringLiteral("CH340");
    }
    return QString();
}

//================================================================================
QString protocolDisplayName(GnssProtocol protocol, const QString& devicePath) {
    switch (protocol) {
        case GnssProtocol::Ubx: return QStringLiteral("u-blox (UBX)");
        case GnssProtocol::Sbf: return QStringLiteral("Septentrio (SBF)");
        case GnssProtocol::NovatelBinary: return QStringLiteral("NovAtel");
        case GnssProtocol::Nmea: {
            const QString hint = deviceHintFromName(devicePath);
            return hint.isEmpty() ? QStringLiteral("NMEA") : QStringLiteral("%1 (NMEA)").arg(hint);
        }
        case GnssProtocol::None: {
            const QString hint = deviceHintFromName(devicePath);
            return hint.isEmpty() ? QStringLiteral("External GPS") : hint;
        }
    }
    return QStringLiteral("External GPS");
}

}  // namespace

//================================================================================
SerialGpsReader::SerialGpsReader(QObject* parent)
    : QObject(parent),
      m_dwellTimer(new QTimer(this)),
      m_fixWatchdogTimer(new QTimer(this)),
      m_parser([this](const GnssFix& fix) {
          m_fixReceivedSinceLock = true;
          m_fixWatchdogTimer->stop();
          emit positionUpdated(fix.lat, fix.lon, fix.altitudeMsl, fix.horizontalAccuracyMeters);
      }) {
    m_fixWatchdogTimer->setSingleShot(true);
    m_fixWatchdogTimer->setInterval(5000);
    connect(m_fixWatchdogTimer, &QTimer::timeout, this, &SerialGpsReader::onFixWatchdogTimeout);
    m_parser.setAveragingHandler([this](const GnssAveragingStatus& status) {
        emit averagingStatusUpdated(status);
    });
    m_parser.setFrameHandler([this](GnssProtocol proto, const std::uint8_t* data, std::size_t size) {
        emit rawFrameReceived(proto, QByteArray(reinterpret_cast<const char*>(data), static_cast<int>(size)));
    });
    m_parser.setPromptHandler([this](const std::string& port) {
        const QString qport = QString::fromStdString(port);
        if (m_septentrioPort != qport) {
            m_septentrioPort = qport;
            emit septentrioPortDetected(qport);
        }
    });
    m_parser.setRfStatusHandler([this](const GnssRfStatus& rf) {
        emitHudInfo();
        if (rf.spoofingDetected) {
            const QString detail = rf.detail.empty()
                    ? tr("GNSS spoofing detected by receiver")
                    : QString::fromStdString(rf.detail);
            emit spoofingDetected(detail);
        }
    });
    m_dwellTimer->setSingleShot(true);
    m_dwellTimer->setInterval(kDwellMs);
    connect(m_dwellTimer, &QTimer::timeout, this, &SerialGpsReader::onDwellExpired);

#ifdef Q_OS_ANDROID
    m_permissionTimer = new QTimer(this);
    m_permissionTimer->setInterval(kPermissionPollMs);
    connect(m_permissionTimer, &QTimer::timeout, this, &SerialGpsReader::onAndroidPermissionPoll);
#endif
}

//================================================================================
SerialGpsReader::~SerialGpsReader() {
    stop();
}

//================================================================================
bool SerialGpsReader::isSupported() {
#if defined(POINT_COLLECTOR_SERIAL_POSIX) || defined(Q_OS_ANDROID)
    return true;
#else
    return false;
#endif
}

//================================================================================
QStringList SerialGpsReader::availableDevices() {
    QStringList devices;
#ifdef POINT_COLLECTOR_SERIAL_POSIX
    const QDir byId("/dev/serial/by-id");
    for (const QString& name : byId.entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot)) {
        devices << byId.filePath(name);
    }

    const QDir dev("/dev");
    for (const QString& name : dev.entryList({"ttyUSB*", "ttyACM*"}, QDir::System | QDir::NoDotAndDotDot)) {
        devices << dev.filePath(name);
    }
    devices.removeDuplicates();
    std::sort(devices.begin(), devices.end());
#elif defined(Q_OS_ANDROID)
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    const QJniObject arrayObj = QJniObject::callStaticObjectMethod(
            kUsbHelperClass,
            "listDevices",
            "(Landroid/content/Context;)[Ljava/lang/String;",
            context.object<jobject>());
    if (arrayObj.isValid()) {
        QJniEnvironment env;
        auto jarr = arrayObj.object<jobjectArray>();
        const jsize len = env->GetArrayLength(jarr);
        for (jsize i = 0; i < len; ++i) {
            QJniObject item(env->GetObjectArrayElement(jarr, i));
            if (item.isValid()) devices << item.toString();
        }
    }
#endif
    return devices;
}

//================================================================================
bool SerialGpsReader::isRunning() const {
#ifdef Q_OS_ANDROID
    return m_androidOpen || (m_permissionTimer && m_permissionTimer->isActive());
#else
    return m_fd >= 0;
#endif
}

//================================================================================
bool SerialGpsReader::write(const QByteArray& data) {
    if (data.isEmpty()) return true;
#ifdef POINT_COLLECTOR_SERIAL_POSIX
    if (m_fd < 0) return false;
    const char* ptr = data.constData();
    qsizetype remaining = data.size();
    while (remaining > 0) {
        const ssize_t n = ::write(m_fd, ptr, static_cast<std::size_t>(remaining));
        if (n > 0) {
            ptr += n;
            remaining -= n;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            return false;
        }
    }
    return true;
#elif defined(Q_OS_ANDROID)
    if (!m_androidOpen) return false;
    QJniEnvironment env;
    jbyteArray jbytes = env->NewByteArray(static_cast<jsize>(data.size()));
    if (!jbytes) return false;
    env->SetByteArrayRegion(jbytes, 0, static_cast<jsize>(data.size()),
                            reinterpret_cast<const jbyte*>(data.constData()));
    const jint written = QJniObject::callStaticMethod<jint>(
            kUsbHelperClass, "write", "([BI)I", jbytes, static_cast<jint>(1500));
    env->DeleteLocalRef(jbytes);
    return written == data.size();
#else
    Q_UNUSED(data);
    return false;
#endif
}

//================================================================================
bool SerialGpsReader::start(const GpsConfig& config) {
    stop();

#if !defined(POINT_COLLECTOR_SERIAL_POSIX) && !defined(Q_OS_ANDROID)
    Q_UNUSED(config);
    emit statusChanged(tr("External serial GPS is not available on this platform yet"));
    return false;
#else
    if (config.devicePath.isEmpty()) {
        emit statusChanged(tr("No GPS device selected"));
        return false;
    }

    m_devicePath = config.devicePath;
    m_autoBaud = config.autoBaud;
    m_locked = false;
    m_fixReceivedSinceLock = false;
    m_nativeFixesRequested = false;
    if (m_fixWatchdogTimer) m_fixWatchdogTimer->stop();
    m_sweep = m_autoBaud ? GpsConfig::baudSearchSequence() : std::vector<int>{config.baudRate};
    m_sweepIndex = 0;

#ifdef POINT_COLLECTOR_SERIAL_POSIX
    m_fd = ::open(m_devicePath.toLocal8Bit().constData(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (m_fd < 0) {
        emit statusChanged(tr("Cannot open %1: %2").arg(m_devicePath, QString::fromLocal8Bit(std::strerror(errno))));
        return false;
    }

    m_notifier = new QSocketNotifier(m_fd, QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &SerialGpsReader::onReadable);

    if (!tryBaudRate(m_sweep.front())) {
        stop();
        return false;
    }
    return true;
#elif defined(Q_OS_ANDROID)
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    const QJniObject jDevice = QJniObject::fromString(m_devicePath);
    const jint result = QJniObject::callStaticMethod<jint>(
            kUsbHelperClass,
            "open",
            "(Landroid/content/Context;Ljava/lang/String;I)I",
            context.object<jobject>(),
            jDevice.object<jstring>(),
            static_cast<jint>(m_sweep.front()));

    if (result == kAndroidStatusPermissionPending) {
        emit statusChanged(tr("Waiting for USB permission for %1...").arg(m_devicePath));
        GpsHudInfo hud;
        hud.deviceLabel = protocolDisplayName(GnssProtocol::None, m_devicePath);
        hud.rateLabel = QStringLiteral("Waiting for USB permission...");
        emit hudInfoChanged(hud);
        m_permissionPollsLeft = kMaxPermissionPolls;
        m_permissionTimer->start();
        return true;
    }
    if (result != kAndroidStatusOk) {
        const QString err = androidLastError();
        emit statusChanged(tr("Cannot open %1: %2").arg(m_devicePath, err));
        GpsHudInfo hud;
        hud.deviceLabel = protocolDisplayName(GnssProtocol::None, m_devicePath);
        hud.rateLabel = err;
        emit hudInfoChanged(hud);
        return false;
    }

    m_androidOpen = true;
    m_baudRate = m_sweep.front();
    m_parser.reset();
    if (m_autoBaud) {
        emit statusChanged(tr("Trying %1 baud...").arg(m_baudRate));
        m_dwellTimer->start();
        emitHudInfo();
    } else {
        lockBaudRate();
    }
    startAndroidReaderThread();
    return true;
#endif
#endif
}

//================================================================================
void SerialGpsReader::stop() {
    m_dwellTimer->stop();
    if (m_notifier) {
        m_notifier->setEnabled(false);
        m_notifier->deleteLater();
        m_notifier = nullptr;
    }
    if (m_fd >= 0) {
#ifdef POINT_COLLECTOR_SERIAL_POSIX
        ::close(m_fd);
#endif
        m_fd = -1;
    }
#ifdef Q_OS_ANDROID
    if (m_permissionTimer) m_permissionTimer->stop();
    m_stopReader.store(true);
    if (m_readerThread.joinable()) {
        m_readerThread.join();
    }
    if (m_androidOpen) {
        QJniObject::callStaticMethod<void>(kUsbHelperClass, "close", "()V");
        m_androidOpen = false;
    }
#endif
    m_locked = false;
    m_fixReceivedSinceLock = false;
    m_nativeFixesRequested = false;
    if (m_fixWatchdogTimer) m_fixWatchdogTimer->stop();
    m_parser.reset();
}

//================================================================================
bool SerialGpsReader::tryBaudRate(int baudRate) {
#ifdef POINT_COLLECTOR_SERIAL_POSIX
    m_baudRate = baudRate;
    m_parser.reset();
    if (!configurePort(m_fd, baudRate)) {
        emit statusChanged(tr("Cannot set %1 baud on %2").arg(baudRate).arg(m_devicePath));
        return false;
    }

    if (m_autoBaud) {
        emit statusChanged(tr("Trying %1 baud...").arg(baudRate));
        // Probe silently-configured receivers (e.g. Septentrio USB1/USB2, NovAtel, u-blox).
        for (const auto& cmd : GnssCmd::probeCommands()) {
            write(QByteArray(reinterpret_cast<const char*>(cmd.data()), static_cast<int>(cmd.size())));
        }
        m_dwellTimer->start();
        emitHudInfo();
    } else {
        lockBaudRate();
    }
    return true;
#elif defined(Q_OS_ANDROID)
    m_baudRate = baudRate;
    m_parser.reset();
    const jboolean ok = QJniObject::callStaticMethod<jboolean>(
            kUsbHelperClass, "setBaudRate", "(I)Z", static_cast<jint>(baudRate));
    if (!ok) {
        emit statusChanged(tr("Cannot set %1 baud on %2: %3").arg(baudRate).arg(m_devicePath, androidLastError()));
        return false;
    }

    if (m_autoBaud) {
        emit statusChanged(tr("Trying %1 baud...").arg(baudRate));
        // Probe silently-configured receivers (e.g. Septentrio USB1/USB2, NovAtel, u-blox).
        for (const auto& cmd : GnssCmd::probeCommands()) {
            write(QByteArray(reinterpret_cast<const char*>(cmd.data()), static_cast<int>(cmd.size())));
        }
        m_dwellTimer->start();
        emitHudInfo();
    } else {
        lockBaudRate();
    }
    return true;
#else
    Q_UNUSED(baudRate);
    return false;
#endif
}

//================================================================================
GnssProtocol SerialGpsReader::primaryProtocol() const {
    const GnssProtocol detected = m_parser.primaryProtocol();
    if (detected == GnssProtocol::Ubx || detected == GnssProtocol::Sbf || detected == GnssProtocol::NovatelBinary) {
        return detected;
    }
    const QString hint = deviceHintFromName(m_devicePath);
    if (hint == QStringLiteral("u-blox")) return GnssProtocol::Ubx;
    if (hint == QStringLiteral("Septentrio")) return GnssProtocol::Sbf;
    if (hint == QStringLiteral("NovAtel")) return GnssProtocol::NovatelBinary;
    return detected;
}

//================================================================================
void SerialGpsReader::lockBaudRate() {
    m_locked = true;
    m_dwellTimer->stop();
    emit statusChanged(tr("GPS locked at %1 baud on %2").arg(m_baudRate).arg(m_devicePath));
    emit baudRateLocked(m_baudRate);
    // If the receiver is only outputting NMEA so far, probe for u-blox / Septentrio / NovAtel.
    if (m_parser.primaryProtocol() == GnssProtocol::None || m_parser.primaryProtocol() == GnssProtocol::Nmea) {
        for (const auto& cmd : GnssCmd::probeCommands()) {
            write(QByteArray(reinterpret_cast<const char*>(cmd.data()), static_cast<int>(cmd.size())));
        }
    }
    maybeEnableNativeFixes();
    if (!m_fixReceivedSinceLock) {
        m_fixWatchdogTimer->start();
    }
    emitHudInfo();
}

//================================================================================
void SerialGpsReader::onFixWatchdogTimeout() {
    if (!m_locked || m_fixReceivedSinceLock) return;
    const GnssProtocol proto = primaryProtocol();
    if (proto != GnssProtocol::Ubx && proto != GnssProtocol::NovatelBinary && proto != GnssProtocol::Sbf) {
        return;
    }
    for (const auto& cmd : GnssCmd::forceEnableFixCommands(proto, detectedSeptentrioPort().toStdString())) {
        write(QByteArray(reinterpret_cast<const char*>(cmd.data()), static_cast<int>(cmd.size())));
    }
}

//================================================================================
void SerialGpsReader::maybeEnableNativeFixes() {
    if (!m_locked || m_nativeFixesRequested) return;
    const GnssProtocol proto = primaryProtocol();
    if (proto != GnssProtocol::Ubx && proto != GnssProtocol::NovatelBinary && proto != GnssProtocol::Sbf) {
        return;
    }
    if (proto == GnssProtocol::Sbf && detectedSeptentrioPort().isEmpty()) {
        // Wait for the Septentrio CLI prompt (USB1> / COM1>) so we target the right port.
        return;
    }
    m_nativeFixesRequested = true;
    for (const auto& cmd : GnssCmd::enableFixCommands(proto, detectedSeptentrioPort().toStdString())) {
        write(QByteArray(reinterpret_cast<const char*>(cmd.data()), static_cast<int>(cmd.size())));
    }
    if (m_hasApproxPos) {
        const QDateTime utc = QDateTime::currentDateTimeUtc();
        const QDate d = utc.date();
        const QTime t = utc.time();
        for (const auto& cmd : GnssCmd::timeAndPositionSeedCommands(
                     proto, d.year(), d.month(), d.day(), t.hour(), t.minute(), t.second(),
                     m_approxLat, m_approxLon, m_approxAlt)) {
            write(QByteArray(reinterpret_cast<const char*>(cmd.data()), static_cast<int>(cmd.size())));
        }
    }
}

//================================================================================
void SerialGpsReader::setApproximatePosition(double latDeg, double lonDeg, double altMeters) {
    m_hasApproxPos = true;
    m_approxLat = latDeg;
    m_approxLon = lonDeg;
    m_approxAlt = altMeters;
}

//================================================================================
void SerialGpsReader::emitHudInfo() {
    const GnssFix& t = m_parser.latestTelemetry();
    GpsHudInfo info;
    info.deviceLabel = protocolDisplayName(m_parser.primaryProtocol(), m_devicePath);
    if (m_locked && m_baudRate > 0) {
        info.rateLabel = QStringLiteral("%1 baud").arg(m_baudRate);
    } else if (m_baudRate > 0) {
        info.rateLabel = QStringLiteral("Trying %1...").arg(m_baudRate);
    }
    info.horizontalAccuracyM = t.horizontalAccuracyMeters;
    info.verticalAccuracyM = t.verticalAccuracyMeters;
    info.satellitesUsed = t.satellitesUsed;
    info.satellitesInView = t.satellitesInView;
    info.hdop = t.hdop;
    info.pdop = t.pdop;
    const GnssRfStatus& rf = m_parser.latestRfStatus();
    info.jammingDetected = rf.jammingDetected;
    info.spoofingDetected = rf.spoofingDetected;
    info.rfWarningText = QString::fromStdString(rf.detail);
    emit hudInfoChanged(info);
}

//================================================================================
void SerialGpsReader::feedChunk(const std::uint8_t* data, std::size_t size) {
    const int frames = m_parser.feed(data, size);
    if (m_autoBaud && !m_locked &&
        (m_parser.validFrameCount() >= kFramesToLockEarly || !m_septentrioPort.isEmpty())) {
        lockBaudRate();
    } else {
        if (m_locked && !m_nativeFixesRequested) {
            maybeEnableNativeFixes();
        }
        if (frames > 0) {
            emitHudInfo();
        }
    }
}

//================================================================================
void SerialGpsReader::onReadable() {
#ifdef POINT_COLLECTOR_SERIAL_POSIX
    std::uint8_t chunk[4096];
    while (true) {
        // With VMIN=0 a read returns 0 when nothing is waiting; a real unplug is an error.
        const ssize_t count = ::read(m_fd, chunk, sizeof(chunk));
        if (count > 0) {
            feedChunk(chunk, static_cast<std::size_t>(count));
            continue;
        }
        if (count == 0 || errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) break;

        emit statusChanged(tr("Lost connection to %1: %2")
                                   .arg(m_devicePath, QString::fromLocal8Bit(std::strerror(errno))));
        stop();
        return;
    }
#endif
}

//================================================================================
void SerialGpsReader::onDwellExpired() {
    if (m_parser.validFrameCount() >= 1) {
        lockBaudRate();
        return;
    }

    ++m_sweepIndex;
    if (m_sweepIndex >= m_sweep.size()) {
        emit statusChanged(tr("No GPS data on %1 at any baud rate").arg(m_devicePath));
        GpsHudInfo hud;
        hud.deviceLabel = protocolDisplayName(GnssProtocol::None, m_devicePath);
        hud.rateLabel = QStringLiteral("No GPS data");
        emit hudInfoChanged(hud);
        stop();
        return;
    }
    if (!tryBaudRate(m_sweep[m_sweepIndex])) stop();
}

#ifdef Q_OS_ANDROID
//================================================================================
void SerialGpsReader::onAndroidPermissionPoll() {
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    const QJniObject jDevice = QJniObject::fromString(m_devicePath);
    const jboolean granted = QJniObject::callStaticMethod<jboolean>(
            kUsbHelperClass,
            "hasPermission",
            "(Landroid/content/Context;Ljava/lang/String;)Z",
            context.object<jobject>(),
            jDevice.object<jstring>());

    if (granted) {
        m_permissionTimer->stop();
        GpsConfig retry;
        retry.source = GpsConfig::Source::ExternalSerial;
        retry.devicePath = m_devicePath;
        retry.autoBaud = m_autoBaud;
        retry.baudRate = m_sweep.empty() ? 4800 : m_sweep.front();
        start(retry);
        return;
    }

    if (--m_permissionPollsLeft <= 0) {
        m_permissionTimer->stop();
        emit statusChanged(tr("USB permission was not granted for %1").arg(m_devicePath));
        GpsHudInfo hud;
        hud.deviceLabel = protocolDisplayName(GnssProtocol::None, m_devicePath);
        hud.rateLabel = QStringLiteral("USB permission denied");
        emit hudInfoChanged(hud);
    }
}

//================================================================================
void SerialGpsReader::startAndroidReaderThread() {
    m_stopReader.store(false);
    m_readerThread = std::thread([this]() {
        while (!m_stopReader.load()) {
            const QJniObject bytesObj = QJniObject::callStaticObjectMethod(
                    kUsbHelperClass, "read", "(I)[B", static_cast<jint>(200));
            if (!bytesObj.isValid()) {
                QMetaObject::invokeMethod(
                        this,
                        [this]() {
                            if (m_androidOpen) {
                                emit statusChanged(tr("Lost connection to %1").arg(m_devicePath));
                                stop();
                            }
                        },
                        Qt::QueuedConnection);
                return;
            }

            QJniEnvironment env;
            auto jbytes = bytesObj.object<jbyteArray>();
            const jsize len = env->GetArrayLength(jbytes);
            if (len > 0) {
                QByteArray chunk(len, Qt::Uninitialized);
                env->GetByteArrayRegion(jbytes, 0, len, reinterpret_cast<jbyte*>(chunk.data()));
                QMetaObject::invokeMethod(
                        this,
                        [this, chunk]() {
                            if (m_androidOpen) {
                                feedChunk(reinterpret_cast<const std::uint8_t*>(chunk.constData()),
                                          static_cast<std::size_t>(chunk.size()));
                            }
                        },
                        Qt::QueuedConnection);
            }
        }
    });
}
#endif
