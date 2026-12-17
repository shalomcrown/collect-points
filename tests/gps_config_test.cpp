#include "GpsConfig.h"

#include <QSettings>
#include <QTemporaryDir>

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
