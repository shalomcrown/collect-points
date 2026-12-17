#include "SerialGpsReader.h"

#include <QEventLoop>
#include <QTimer>

#include <gtest/gtest.h>

#include <cstdlib>

//================================================================================
TEST(SerialGpsReaderTest, MissingDeviceFailsWithStatus) {
    SerialGpsReader reader;
    QString status;
    QObject::connect(&reader, &SerialGpsReader::statusChanged, [&status](const QString& message) {
        status = message;
    });

    GpsConfig config;
    config.source = GpsConfig::Source::ExternalSerial;
    config.devicePath = QStringLiteral("/dev/point-collector-no-such-device");

    EXPECT_FALSE(reader.start(config));
    EXPECT_FALSE(reader.isRunning());
    EXPECT_FALSE(status.isEmpty());
}

//================================================================================
TEST(SerialGpsReaderTest, EmptyDevicePathFailsWithStatus) {
    SerialGpsReader reader;
    GpsConfig config;
    config.source = GpsConfig::Source::ExternalSerial;

    EXPECT_FALSE(reader.start(config));
    EXPECT_FALSE(reader.isRunning());
}

//================================================================================
// Runs against a real receiver. Skipped unless POINT_COLLECTOR_GPS_DEVICE is set, e.g.
//   POINT_COLLECTOR_GPS_DEVICE=/dev/ttyUSB0 POINT_COLLECTOR_GPS_BAUD=4800 ./point_collector_tests
TEST(SerialGpsReaderHardwareTest, AutoBaudLocksOnAttachedReceiver) {
    const char* device = std::getenv("POINT_COLLECTOR_GPS_DEVICE");
    if (!device || !SerialGpsReader::isSupported()) {
        GTEST_SKIP() << "Set POINT_COLLECTOR_GPS_DEVICE to run against a real receiver";
    }

    SerialGpsReader reader;
    QString lastStatus;
    int lockedBaud = 0;
    QEventLoop loop;
    QObject::connect(&reader, &SerialGpsReader::statusChanged, [&lastStatus](const QString& message) {
        lastStatus = message;
    });
    QObject::connect(&reader, &SerialGpsReader::baudRateLocked, [&lockedBaud, &loop](int baud) {
        lockedBaud = baud;
        loop.quit();
    });
    QTimer::singleShot(60000, &loop, &QEventLoop::quit);

    GpsConfig config;
    config.source = GpsConfig::Source::ExternalSerial;
    config.devicePath = QString::fromLocal8Bit(device);
    config.autoBaud = true;

    ASSERT_TRUE(reader.start(config)) << lastStatus.toStdString();
    loop.exec();

    EXPECT_GT(lockedBaud, 0) << lastStatus.toStdString();
    if (const char* expected = std::getenv("POINT_COLLECTOR_GPS_BAUD")) {
        EXPECT_EQ(lockedBaud, std::atoi(expected));
    }
    reader.stop();
}
