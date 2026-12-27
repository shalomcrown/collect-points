#include "GpsConfig.h"
#include "SerialGpsReader.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QHostAddress>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QUdpSocket>

#include <gtest/gtest.h>

//================================================================================
TEST(GpsConfigTest, DefaultsWhenNothingSaved) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QSettings settings(dir.filePath(QStringLiteral("gps.ini")), QSettings::IniFormat);

    const GpsConfig config = GpsConfig::load(settings);
    EXPECT_EQ(config.source, GpsConfig::Source::Internal);
    EXPECT_TRUE(config.devicePath.isEmpty());
    EXPECT_TRUE(config.autoBaud);
    EXPECT_EQ(config.baudRate, 4800);
}

//================================================================================
TEST(GpsConfigTest, ExternalSerialSettingsRoundTrip) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("gps.ini"));

    GpsConfig written;
    written.source = GpsConfig::Source::ExternalSerial;
    written.devicePath = QStringLiteral("/dev/serial/by-id/usb-Prolific_Technology_Inc._USB-Serial_Controller_D-if00-port0");
    written.autoBaud = false;
    written.baudRate = 9600;

    {
        QSettings settings(path, QSettings::IniFormat);
        written.save(settings);
    }

    const QSettings reloaded(path, QSettings::IniFormat);
    EXPECT_EQ(GpsConfig::load(reloaded), written);
}

//================================================================================
TEST(GpsConfigTest, BaudSearchGoesDownThenUp) {
    const std::vector<int> sequence = GpsConfig::baudSearchSequence();
    ASSERT_EQ(sequence.size(), 17u);

    // High to low first, starting at 921600 so fast receivers are found quickly.
    EXPECT_EQ(sequence.front(), 921600);
    EXPECT_EQ(sequence[8], 4800);
    for (std::size_t i = 1; i < 9; ++i) {
        EXPECT_GT(sequence[i - 1], sequence[i]);
    }

    // Then low to high again, without repeating 4800 straight after the down pass.
    EXPECT_EQ(sequence[9], 9600);
    EXPECT_EQ(sequence.back(), 921600);
    for (std::size_t i = 9; i < sequence.size(); ++i) {
        EXPECT_LT(sequence[i - 1], sequence[i]);
    }
}

//================================================================================
TEST(GpsConfigTest, ExternalTcpAndUdpSettingsRoundTrip) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("gps.ini"));

    for (GpsConfig::Source src : {GpsConfig::Source::ExternalTcp, GpsConfig::Source::ExternalUdp}) {
        GpsConfig written;
        written.source = src;
        written.networkHost = QStringLiteral("192.168.1.50");
        written.networkPort = 10110;
        {
            QSettings settings(path, QSettings::IniFormat);
            written.save(settings);
        }
        const QSettings reloaded(path, QSettings::IniFormat);
        EXPECT_EQ(GpsConfig::load(reloaded), written);
    }
}

//================================================================================
TEST(SerialGpsReaderNetworkTest, ReadsNmeaOverTcpLoopback) {
    QTcpServer server;
    ASSERT_TRUE(server.listen(QHostAddress::LocalHost, 0));

    SerialGpsReader reader;
    double gotLat = 0.0;
    double gotLon = 0.0;
    bool gotFix = false;
    QEventLoop loop;
    QObject::connect(&reader, &SerialGpsReader::positionUpdated, &loop,
                     [&](double lat, double lon, double, double) {
                         gotLat = lat;
                         gotLon = lon;
                         gotFix = true;
                         loop.quit();
                     });

    QObject::connect(&server, &QTcpServer::newConnection, &server, [&]() {
        QTcpSocket* client = server.nextPendingConnection();
        client->write("$GPGGA,123519,3205.1180,N,03446.9080,E,1,08,0.9,50.0,M,18.0,M,,*7A\r\n");
        client->flush();
    });

    GpsConfig cfg;
    cfg.source = GpsConfig::Source::ExternalTcp;
    cfg.networkHost = QStringLiteral("127.0.0.1");
    cfg.networkPort = server.serverPort();
    ASSERT_TRUE(reader.start(cfg));
    EXPECT_TRUE(reader.isRunning());

    QTimer::singleShot(2000, &loop, &QEventLoop::quit);
    loop.exec();

    EXPECT_TRUE(gotFix);
    EXPECT_NEAR(gotLat, 32.0 + 5.1180 / 60.0, 1e-4);
    EXPECT_NEAR(gotLon, 34.0 + 46.9080 / 60.0, 1e-4);
    reader.stop();
}

//================================================================================
TEST(SerialGpsReaderNetworkTest, ReadsNmeaOverUdpLoopback) {
    // Find an unused port on localhost.
    QUdpSocket probe;
    ASSERT_TRUE(probe.bind(QHostAddress::LocalHost, 0));
    const quint16 port = probe.localPort();
    probe.close();

    SerialGpsReader reader;
    double gotLat = 0.0;
    double gotLon = 0.0;
    bool gotFix = false;
    QEventLoop loop;
    QObject::connect(&reader, &SerialGpsReader::positionUpdated, &loop,
                     [&](double lat, double lon, double, double) {
                         gotLat = lat;
                         gotLon = lon;
                         gotFix = true;
                         loop.quit();
                     });

    GpsConfig cfg;
    cfg.source = GpsConfig::Source::ExternalUdp;
    cfg.networkHost = QStringLiteral("127.0.0.1");
    cfg.networkPort = port;
    ASSERT_TRUE(reader.start(cfg));
    EXPECT_TRUE(reader.isRunning());

    QUdpSocket sender;
    const QByteArray nmea("$GPGGA,123519,3205.1180,N,03446.9080,E,1,08,0.9,50.0,M,18.0,M,,*7A\r\n");
    sender.writeDatagram(nmea, QHostAddress::LocalHost, port);

    QTimer::singleShot(2000, &loop, &QEventLoop::quit);
    loop.exec();

    EXPECT_TRUE(gotFix);
    EXPECT_NEAR(gotLat, 32.0 + 5.1180 / 60.0, 1e-4);
    EXPECT_NEAR(gotLon, 34.0 + 46.9080 / 60.0, 1e-4);
    reader.stop();
}

//================================================================================
TEST(SbfStreamTest, KeepsUsedStreamsAndReusesOurs) {
    const std::string used = "SBFOutput, Stream1, COM1, PVTGeodetic, sec1\r\n";
    const std::string free2 = "SBFOutput, Stream2, none, none, off\r\n";
    const std::string ours3 = "SBFOutput, Stream3, USB1, PVTGeodetic+DOP+SatVisibility+RFStatus, sec1\r\n";
    EXPECT_EQ(GnssCmd::chooseSbfStream(used + free2, "USB1"), 2);
    EXPECT_EQ(GnssCmd::chooseSbfStream(used + free2 + ours3, "USB1"), 3);
    EXPECT_EQ(GnssCmd::chooseSbfStream(used + free2 + ours3, "USB2"), 2);
    EXPECT_FALSE(GnssCmd::chooseSbfStream(used, "USB1"));
    EXPECT_FALSE(GnssCmd::chooseSbfStream("SBFOutput, Stream10, none, none, off\r\n", "USB1"));
    EXPECT_FALSE(GnssCmd::chooseSbfStream("", "USB1"));
}

namespace {

//================================================================================
// Talks to a stand-in receiver for a while and returns everything the app sent to it.
QByteArray runFakeReceiver(const QByteArray& greeting, bool answersCommands) {
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost, 0)) return "listen failed";
    SerialGpsReader reader;
    reader.setFixTimeout(100);
    reader.setApproximatePosition(32.0, 34.0);
    QByteArray received;
    bool prompted = false;
    bool listed = false;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&]() {
        QTcpSocket* client = server.nextPendingConnection();
        client->write(greeting);
        QObject::connect(client, &QTcpSocket::readyRead, client, [&, client]() {
            received += client->readAll();
            if (!answersCommands) return;
            if (!prompted && received.contains("\r\n\r\n")) {
                prompted = true;
                client->write("\r\nUS");  // prompt split across packets
                client->flush();
                QTimer::singleShot(20, client, [client]() { client->write("B1>"); });
            }
            if (!listed && received.contains("getSBFOutput")) {
                listed = true;
                client->write("$R: getSBFOutput\r\n  SBFOutput, Stream1, COM1, MeasEpoch, sec1\r\n"
                              "  SBFOutput, Stream2, none, none, off\r\nUSB1>");
            }
        });
    });
    GpsConfig cfg;
    cfg.source = GpsConfig::Source::ExternalTcp;
    cfg.networkHost = QStringLiteral("127.0.0.1");
    cfg.networkPort = server.serverPort();
    reader.start(cfg);
    QEventLoop loop;
    QTimer::singleShot(800, &loop, &QEventLoop::quit);
    loop.exec();
    reader.stop();
    return received;
}

}  // namespace

//================================================================================
TEST(SerialGpsReaderNetworkTest, AddsSeptentrioOutputWithoutReplacingExisting) {
    const QByteArray sent = runFakeReceiver(QByteArray::fromHex("d300133ed00103"), true);
    EXPECT_TRUE(sent.contains("setDataInOut,USB1,,+SBF\r\n")) << sent.toStdString();
    EXPECT_TRUE(sent.contains("setSBFOutput,Stream2,USB1,PVTGeodetic+DOP+RFStatus+SatVisibility,sec1"));
    EXPECT_FALSE(sent.contains("setSBFOutput,Stream1,"));
    EXPECT_FALSE(sent.contains("setInitialPosition"));
}

//================================================================================
TEST(SerialGpsReaderNetworkTest, SendsNothingWhenFixesAlreadyArrive) {
    EXPECT_TRUE(runFakeReceiver("$GPGGA,123519,3205.1180,N,03446.9080,E,1,08,0.9,50.0,M,18.0,M,,*7A\r\n", true).isEmpty());
}
