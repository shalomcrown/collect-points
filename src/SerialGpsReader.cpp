#include "SerialGpsReader.h"

#include <QDateTime>
#include <QDir>
#include <QHostAddress>
#include <QMetaObject>
#include <QSocketNotifier>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>

#include <algorithm>
#include <cmath>

#if defined(Q_OS_UNIX) && defined(Q_OS_ANDROID) == false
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
    if (speed == B0) {
        return false;
    }

    termios tio{};
    if (tcgetattr(fd, &tio) != 0) {
        return false;
    }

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
    if (lower.contains(QStringLiteral("septentrio"))) {
        return QStringLiteral("Septentrio");
    }
    if (lower.contains(QStringLiteral("novatel"))) {
        return QStringLiteral("NovAtel");
    }
    if (lower.contains(QStringLiteral("prolific"))) {
        return QStringLiteral("Prolific");
    }
    if (lower.contains(QStringLiteral("ftdi"))) {
        return QStringLiteral("FTDI");
    }
    if (lower.contains(QStringLiteral("cp210"))) {
        return QStringLiteral("CP210x");
    }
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
          m_lastFix = fix;
          if (std::isfinite(fix.undulationM) && std::abs(fix.undulationM) < 200.0) {
              m_undulation = fix.undulationM;
          }
          emit positionUpdated(fix.lat, fix.lon, fix.altitudeMsl, fix.horizontalAccuracyMeters);
          if (fix.fixedPositionMode && m_fixedModeNotified == false) {
              m_fixedModeNotified = true;
              emit fixedModeDetected(fix.protocol);
          }
      }) {
    m_fixWatchdogTimer->setSingleShot(true);
    m_fixWatchdogTimer->setInterval(5000);
    connect(m_fixWatchdogTimer, &QTimer::timeout, this, &SerialGpsReader::onFixWatchdogTimeout);
    m_sbfQueryTimer = new QTimer(this);
    m_sbfQueryTimer->setSingleShot(true);
    m_sbfQueryTimer->setInterval(3000);
    connect(m_sbfQueryTimer, &QTimer::timeout, this, &SerialGpsReader::finishSbfOutput);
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
            if (item.isValid()) {
                devices << item.toString();
            }
        }
    }
#endif
    return devices;
}

//================================================================================
bool SerialGpsReader::isRunning() const {
    if (m_tcpSocket != nullptr || m_udpSocket != nullptr) {
        return true;
    }
#ifdef Q_OS_ANDROID
    return m_androidOpen || (m_permissionTimer && m_permissionTimer->isActive());
#else
    return m_fd >= 0;
#endif
}

//================================================================================
bool SerialGpsReader::write(const QByteArray& data) {
    if (data.isEmpty()) {
        return true;
    }
    if (m_tcpSocket != nullptr) {
        if (m_tcpSocket->state() != QAbstractSocket::ConnectedState) {
            return false;
        }
        return m_tcpSocket->write(data) == data.size();
    }
    if (m_udpSocket != nullptr) {
        if (m_networkHost.isEmpty() || m_networkPort <= 0) {
            return false;
        }
        const QHostAddress addr(m_networkHost);
        if (addr.isNull()) {
            return false;
        }
        return m_udpSocket->writeDatagram(data, addr, static_cast<quint16>(m_networkPort)) == data.size();
    }
#ifdef POINT_COLLECTOR_SERIAL_POSIX
    if (m_fd < 0) {
        return false;
    }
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
    if (m_androidOpen == false) {
        return false;
    }
    QJniEnvironment env;
    jbyteArray jbytes = env->NewByteArray(static_cast<jsize>(data.size()));
    if (jbytes == nullptr) {
        return false;
    }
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

    if (config.source == GpsConfig::Source::ExternalTcp) {
        return startTcp(config.networkHost.trimmed(), config.networkPort);
    }
    if (config.source == GpsConfig::Source::ExternalUdp) {
        return startUdp(config.networkHost.trimmed(), config.networkPort);
    }

#if defined(POINT_COLLECTOR_SERIAL_POSIX) == false && defined(Q_OS_ANDROID) == false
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
    if (m_fixWatchdogTimer) {
        m_fixWatchdogTimer->stop();
    }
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

    if (tryBaudRate(m_sweep.front()) == false) {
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
    ++m_commandSequence;
    m_lastFix.reset();
    m_undulation.reset();
    m_dwellTimer->stop();
    if (m_reconnectTimer) {
        m_reconnectTimer->stop();
    }
    if (m_tcpSocket) {
        m_tcpSocket->disconnect(this);
        m_tcpSocket->abort();
        m_tcpSocket->deleteLater();
        m_tcpSocket = nullptr;
    }
    if (m_udpSocket) {
        m_udpSocket->disconnect(this);
        m_udpSocket->close();
        m_udpSocket->deleteLater();
        m_udpSocket = nullptr;
    }
    m_networkHost.clear();
    m_networkPort = 0;
    m_networkRateLabel.clear();
    m_septentrioPort.clear();
    m_sbfQueryTimer->stop();
    m_sbfQueryActive = false;
    m_sbfOutputAdded = false;
    m_fixedModeNotified = false;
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
    if (m_permissionTimer) {
        m_permissionTimer->stop();
    }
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
    if (m_fixWatchdogTimer) {
        m_fixWatchdogTimer->stop();
    }
    m_parser.reset();
}

//================================================================================
bool SerialGpsReader::tryBaudRate(int baudRate) {
#ifdef POINT_COLLECTOR_SERIAL_POSIX
    m_baudRate = baudRate;
    m_parser.reset();
    if (configurePort(m_fd, baudRate) == false) {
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
    if (ok == false) {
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
    if (hint == QStringLiteral("u-blox")) {
        return GnssProtocol::Ubx;
    }
    if (hint == QStringLiteral("Septentrio")) {
        return GnssProtocol::Sbf;
    }
    if (hint == QStringLiteral("NovAtel")) {
        return GnssProtocol::NovatelBinary;
    }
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
    if (m_fixReceivedSinceLock == false) {
        m_fixWatchdogTimer->start();
    }
    emitHudInfo();
}

//================================================================================
void SerialGpsReader::onFixWatchdogTimeout() {
    if (m_locked == false || m_fixReceivedSinceLock) {
        return;
    }
    const bool network = m_tcpSocket || m_udpSocket;
    if (network && m_networkProbed == false) {
        m_networkProbed = true;
        if (sendCommands(GnssCmd::probeCommands()) == false) {
            emit statusChanged(tr("No position data, and no way to send commands to the receiver. "
                                  "For UDP, enter the receiver's IP address."));
            return;
        }
        emit statusChanged(tr("No position data yet, identifying the receiver..."));
        m_fixWatchdogTimer->start();
        return;
    }

    const GnssProtocol proto = primaryProtocol();
    if (proto == GnssProtocol::Sbf) {
        if (m_sbfOutputAdded) {
            emit statusChanged(tr("Receiver is set up, waiting for a position fix"));
        } else if (detectedSeptentrioPort().isEmpty() == false) {
            requestSbfOutput();
        }
        return;
    }
    if (proto != GnssProtocol::Ubx && proto != GnssProtocol::NovatelBinary) {
        if (network) {
            emit statusChanged(tr("No position data, and the receiver did not identify itself"));
        }
        return;
    }
    sendCommands(GnssCmd::forceEnableFixCommands(proto));
}

//================================================================================
void SerialGpsReader::setFixTimeout(int milliseconds) {
    m_fixWatchdogTimer->setInterval(milliseconds);
}

//================================================================================
bool SerialGpsReader::switchToRoverMode() {
    const auto cmds = GnssCmd::switchToRoverCommands(primaryProtocol());
    if (cmds.empty()) {
        return false;
    }
    const bool ok = sendCommands(cmds);
    if (ok) {
        emit statusChanged(tr("Switched receiver to Rover mode"));
    }
    return ok;
}

//================================================================================
bool SerialGpsReader::setBaseStation(const BaseStationSettings& settings) {
    const GnssProtocol protocol = primaryProtocol();
    const auto cmds = GnssCmd::baseStationCommands(protocol, settings);
    if (isRunning() == false || cmds.empty() || sendCommands({cmds.front()}) == false) {
        return false;
    }
    m_fixedModeNotified = true;  // the user asked for fixed mode, so do not offer to undo it
    // Septentrio's CLI can drop a command sent in the same burst as another.
    const int spacingMs = protocol == GnssProtocol::Sbf ? 250 : 50;
    const int sequence = ++m_commandSequence;
    for (std::size_t i = 1; i < cmds.size(); ++i) {
        QTimer::singleShot(spacingMs * static_cast<int>(i), this, [this, sequence, cmd = cmds[i]]() {
            if (sequence != m_commandSequence) {
                return;
            }
            if (sendCommands({cmd}) == false) {
                ++m_commandSequence;
                emit statusChanged(tr("Could not send all base station commands to the receiver"));
            }
        });
    }
    emit statusChanged(tr("Sent base station position to the receiver"));
    return true;
}

//================================================================================
bool SerialGpsReader::sendCommands(const std::vector<std::vector<std::uint8_t>>& commands) {
    for (const auto& cmd : commands) {
        if (write(QByteArray(reinterpret_cast<const char*>(cmd.data()), static_cast<int>(cmd.size()))) == false) {
            return false;
        }
    }
    return true;
}

//================================================================================
// A network receiver may be serving others, so it is only sent commands if no fix arrives.
void SerialGpsReader::beginNetworkFixSearch() {
    ++m_commandSequence;
    m_lastFix.reset();
    m_undulation.reset();
    m_parser.reset();
    m_septentrioPort.clear();
    m_fixReceivedSinceLock = false;
    m_nativeFixesRequested = false;
    m_networkProbed = false;
    m_sbfQueryActive = false;
    m_sbfOutputAdded = false;
    m_fixedModeNotified = false;
    m_sbfQueryTimer->stop();
    m_fixWatchdogTimer->start();
}

//================================================================================
// Reads which SBF streams are in use, so that adding ours never replaces one of them.
void SerialGpsReader::requestSbfOutput() {
    if (m_sbfQueryActive) {
        return;
    }
    m_sbfReply.clear();
    m_sbfQueryActive = write(QByteArrayLiteral("getSBFOutput\r\n"));
    if (m_sbfQueryActive) {
        m_sbfQueryTimer->start();
    }
}

//================================================================================
void SerialGpsReader::finishSbfOutput() {
    m_sbfQueryActive = false;
    m_sbfQueryTimer->stop();
    const std::string port = m_septentrioPort.toStdString();
    const auto stream = GnssCmd::chooseSbfStream(m_sbfReply.toStdString(), port);
    m_sbfReply.clear();
    if (stream.has_value() == false) {
        emit statusChanged(tr("Could not find a free SBF stream on the receiver; its settings were not changed"));
        return;
    }
    const auto cmds = GnssCmd::enableFixCommands(GnssProtocol::Sbf, port, *stream);
    if (cmds.empty()) {
        return;
    }
    // Send setDataInOut first; Septentrio's CLI can drop a second command sent in the same burst.
    m_sbfOutputAdded = write(QByteArray(reinterpret_cast<const char*>(cmds[0].data()),
                                        static_cast<int>(cmds[0].size())));
    if (m_sbfOutputAdded && cmds.size() > 1) {
        const std::vector<std::vector<std::uint8_t>> rest(cmds.begin() + 1, cmds.end());
        QTimer::singleShot(250, this, [this, rest]() {
            if (isRunning() && m_locked) {
                sendCommands(rest);
            }
        });
    }
    if (m_sbfOutputAdded) {
        emit statusChanged(tr("Added position output to %1 (SBF stream %2)").arg(m_septentrioPort).arg(*stream));
        if (m_fixReceivedSinceLock == false) {
            m_fixWatchdogTimer->start();
        }
    }
}

//================================================================================
void SerialGpsReader::maybeEnableNativeFixes() {
    if (m_locked == false || m_nativeFixesRequested) {
        return;
    }
    const bool network = m_tcpSocket || m_udpSocket;
    if (network && (m_networkProbed == false || m_fixReceivedSinceLock)) {
        return;
    }
    const GnssProtocol proto = primaryProtocol();
    if (proto != GnssProtocol::Ubx && proto != GnssProtocol::NovatelBinary && proto != GnssProtocol::Sbf) {
        return;
    }
    if (proto == GnssProtocol::Sbf && detectedSeptentrioPort().isEmpty()) {
        // Wait for the Septentrio CLI prompt (USB1> / COM1>) so we target the right port.
        return;
    }
    m_nativeFixesRequested = true;
    if (proto == GnssProtocol::Sbf) {
        requestSbfOutput();
    } else {
        sendCommands(GnssCmd::enableFixCommands(proto));
    }
    // Do not seed a network receiver: it may be a base station with a surveyed position.
    if (m_hasApproxPos && network == false) {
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
    if (m_networkRateLabel.isEmpty() == false) {
        info.rateLabel = m_networkRateLabel;
    } else if (m_locked && m_baudRate > 0) {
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
    if (m_sbfQueryActive) {
        m_sbfReply.append(reinterpret_cast<const char*>(data), static_cast<qsizetype>(size));
        const qsizetype reply = m_sbfReply.indexOf("$R: getSBFOutput");
        if (reply >= 0 && m_sbfReply.indexOf(m_septentrioPort.toLatin1() + '>', reply) >= 0) {
            finishSbfOutput();
        }
    }
    if (m_autoBaud && m_locked == false &&
        (m_parser.validFrameCount() >= kFramesToLockEarly || m_septentrioPort.isEmpty() == false)) {
        lockBaudRate();
    } else {
        if (m_locked && m_nativeFixesRequested == false) {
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
        if (count == 0 || errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            break;
        }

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
    if (tryBaudRate(m_sweep[m_sweepIndex]) == false) {
        stop();
    }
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
        while (m_stopReader.load() == false) {
            const QJniObject bytesObj = QJniObject::callStaticObjectMethod(
                    kUsbHelperClass, "read", "(I)[B", static_cast<jint>(200));
            if (bytesObj.isValid() == false) {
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

//================================================================================
bool SerialGpsReader::startTcp(const QString& host, int port) {
    if (host.isEmpty() || port <= 0 || port > 65535) {
        emit statusChanged(tr("Enter a valid TCP host/IP and port (1–65535)"));
        return false;
    }

    m_networkHost = host;
    m_networkPort = port;
    m_devicePath = QStringLiteral("tcp://%1:%2").arg(host).arg(port);
    m_networkRateLabel = QStringLiteral("TCP %1:%2 (connecting...)").arg(host).arg(port);
    m_autoBaud = false;
    m_locked = true;
    m_baudRate = 0;
    m_fixReceivedSinceLock = false;
    m_nativeFixesRequested = false;
    m_parser.reset();

    if (m_reconnectTimer == nullptr) {
        m_reconnectTimer = new QTimer(this);
        m_reconnectTimer->setSingleShot(true);
        m_reconnectTimer->setInterval(3000);
        connect(m_reconnectTimer, &QTimer::timeout, this, [this]() {
            if (m_tcpSocket && m_networkHost.isEmpty() == false && m_networkPort > 0) {
                m_networkRateLabel = QStringLiteral("TCP %1:%2 (reconnecting...)").arg(m_networkHost).arg(m_networkPort);
                emitHudInfo();
                m_tcpSocket->connectToHost(m_networkHost, static_cast<quint16>(m_networkPort));
            }
        });
    }

    m_tcpSocket = new QTcpSocket(this);
    connect(m_tcpSocket, &QTcpSocket::connected, this, [this]() {
        m_networkRateLabel = QStringLiteral("TCP %1:%2").arg(m_networkHost).arg(m_networkPort);
        emit statusChanged(tr("Connected to GPS at %1:%2").arg(m_networkHost).arg(m_networkPort));
        beginNetworkFixSearch();
        emitHudInfo();
    });
    connect(m_tcpSocket, &QTcpSocket::readyRead, this, &SerialGpsReader::onTcpReadyRead);
    connect(m_tcpSocket, &QTcpSocket::disconnected, this, [this]() {
        if (m_tcpSocket == nullptr) {
            return;
        }
        m_networkRateLabel = QStringLiteral("TCP %1:%2 (disconnected)").arg(m_networkHost).arg(m_networkPort);
        emit statusChanged(tr("Disconnected from %1:%2, retrying...").arg(m_networkHost).arg(m_networkPort));
        m_fixWatchdogTimer->stop();
        m_sbfQueryTimer->stop();
        m_sbfQueryActive = false;
        emitHudInfo();
        m_reconnectTimer->start();
    });
    connect(m_tcpSocket, &QAbstractSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (m_tcpSocket == nullptr) {
            return;
        }
        const QString err = m_tcpSocket->errorString();
        m_networkRateLabel = QStringLiteral("TCP error: %1").arg(err);
        emit statusChanged(tr("TCP GPS error (%1:%2): %3").arg(m_networkHost).arg(m_networkPort).arg(err));
        emitHudInfo();
        if (m_tcpSocket->state() == QAbstractSocket::UnconnectedState) {
            m_reconnectTimer->start();
        }
    });

    emit statusChanged(tr("Connecting to GPS at %1:%2...").arg(host).arg(port));
    emitHudInfo();
    m_tcpSocket->connectToHost(host, static_cast<quint16>(port));
    return true;
}

//================================================================================
bool SerialGpsReader::startUdp(const QString& host, int port) {
    if (port <= 0 || port > 65535) {
        emit statusChanged(tr("Enter a valid UDP port (1–65535)"));
        return false;
    }

    m_udpSocket = new QUdpSocket(this);
    if (m_udpSocket->bind(QHostAddress::AnyIPv4,
                           static_cast<quint16>(port),
                           QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint) == false) {
        const QString err = m_udpSocket->errorString();
        m_udpSocket->deleteLater();
        m_udpSocket = nullptr;
        emit statusChanged(tr("Cannot bind UDP port %1: %2").arg(port).arg(err));
        return false;
    }

    m_networkHost = host;
    m_networkPort = port;
    m_devicePath = host.isEmpty() ? QStringLiteral("udp://:%1").arg(port)
                                  : QStringLiteral("udp://%1:%2").arg(host).arg(port);
    m_networkRateLabel = host.isEmpty() ? QStringLiteral("UDP :%1").arg(port)
                                        : QStringLiteral("UDP %1:%2").arg(host).arg(port);
    m_autoBaud = false;
    m_locked = true;
    m_baudRate = 0;
    m_fixReceivedSinceLock = false;
    m_nativeFixesRequested = false;
    m_parser.reset();

    connect(m_udpSocket, &QUdpSocket::readyRead, this, &SerialGpsReader::onUdpReadyRead);

    emit statusChanged(tr("Listening for UDP GPS on port %1").arg(port));
    beginNetworkFixSearch();
    emitHudInfo();
    return true;
}

//================================================================================
void SerialGpsReader::onTcpReadyRead() {
    if (m_tcpSocket == nullptr) {
        return;
    }
    const QByteArray chunk = m_tcpSocket->readAll();
    if (chunk.isEmpty() == false) {
        feedChunk(reinterpret_cast<const std::uint8_t*>(chunk.constData()),
                  static_cast<std::size_t>(chunk.size()));
    }
}

//================================================================================
void SerialGpsReader::onUdpReadyRead() {
    if (m_udpSocket == nullptr) {
        return;
    }
    const QHostAddress filterAddr(m_networkHost);
    const bool hasFilter = m_networkHost.isEmpty() == false && filterAddr.isNull() == false;
    while (m_udpSocket->hasPendingDatagrams()) {
        QByteArray datagram;
        datagram.resize(static_cast<qsizetype>(m_udpSocket->pendingDatagramSize()));
        QHostAddress sender;
        quint16 senderPort = 0;
        const qint64 n = m_udpSocket->readDatagram(datagram.data(), datagram.size(), &sender, &senderPort);
        if (n <= 0) {
            continue;
        }
        if (hasFilter && sender.isEqual(filterAddr, QHostAddress::ConvertV4MappedToIPv4) == false) {
            continue;
        }
        feedChunk(reinterpret_cast<const std::uint8_t*>(datagram.constData()),
                  static_cast<std::size_t>(n));
    }
}
