#include "GnssProtocol.h"
#include "PointDatabase.h"
#include "PpkProcessDialog.h"
#include "RtkBaseDialog.h"
#include "SavedPointsDialog.h"
#include "SerialGpsReader.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFile>
#include <QPushButton>
#include <QTableWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace {

using Commands = std::vector<std::vector<std::uint8_t>>;

//================================================================================
std::string joined(const Commands& commands) {
    std::string text;
    for (const auto& cmd : commands) {
        text.append(cmd.begin(), cmd.end());
    }
    return text;
}

//================================================================================
std::int32_t readI32(const std::vector<std::uint8_t>& b, std::size_t off) {
    const std::uint32_t value = static_cast<std::uint32_t>(b[off]) | (static_cast<std::uint32_t>(b[off + 1]) << 8) |
                                (static_cast<std::uint32_t>(b[off + 2]) << 16) |
                                (static_cast<std::uint32_t>(b[off + 3]) << 24);
    return static_cast<std::int32_t>(value);
}

//================================================================================
void putI32(std::vector<std::uint8_t>& b, std::size_t off, std::int32_t v) {
    for (int i = 0; i < 4; ++i) {
        b[off + i] = static_cast<std::uint8_t>(static_cast<std::uint32_t>(v) >> (8 * i));
    }
}

//================================================================================
BaseStationSettings settingsWith(RtkCorrections corrections, const std::string& port = {}) {
    BaseStationSettings s;
    s.latDeg = 32.1093248123;
    s.lonDeg = -34.8982685456;
    s.ellipsoidalHeightM = 47.1234;
    s.undulationM = 17.9;
    s.accuracyM = 0.02;
    s.corrections = corrections;
    s.port = port;
    return s;
}

//================================================================================
// Rate set by the last UBX-CFG-MSG for an RTCM message, or -1 if it is never configured.
int ubxRtcmRate(const Commands& commands, std::uint8_t id) {
    int rate = -1;
    for (const auto& cmd : commands) {
        if (cmd.size() == 16 && cmd[2] == 0x06 && cmd[3] == 0x01 && cmd[6] == 0xF5 && cmd[7] == id) {
            EXPECT_EQ(cmd[9], cmd[10]);   // UART1 == UART2
            EXPECT_EQ(cmd[10], cmd[11]);  // UART2 == USB
            rate = cmd[9];
        }
    }
    return rate;
}

//================================================================================
// UBX-NAV-PVT with a 3D fix at 32.0, 34.0: 30 m MSL, 48 m ellipsoidal.
std::vector<std::uint8_t> navPvt(std::uint8_t fixType = 3) {
    std::vector<std::uint8_t> payload(92, 0);
    payload[20] = fixType;
    payload[21] = 0x01;
    putI32(payload, 24, 340000000);
    putI32(payload, 28, 320000000);
    putI32(payload, 32, 48000);
    putI32(payload, 36, 30000);
    return GnssCmd::ubxFrame(0x01, 0x07, payload);
}

//================================================================================
QByteArray toBytes(const std::vector<std::uint8_t>& data) {
    return QByteArray(reinterpret_cast<const char*>(data.data()), static_cast<qsizetype>(data.size()));
}

//================================================================================
void spin(int milliseconds) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

}  // namespace

//================================================================================
TEST(BaseStationCommandsTest, UbxFixedPositionUsesEllipsoidalHeightWithHighPrecisionParts) {
    const auto cmds = GnssCmd::baseStationCommands(GnssProtocol::Ubx, settingsWith(RtkCorrections::None));
    ASSERT_EQ(cmds.size(), 1u);
    const auto& f = cmds[0];
    ASSERT_EQ(f.size(), 48u);
    EXPECT_EQ(f[2], 0x06);
    EXPECT_EQ(f[3], 0x71);
    EXPECT_EQ(f[8], 2);  // fixed mode
    EXPECT_EQ(f[9], 1);  // lat/lon/alt

    const double lat = readI32(f, 10) * 1e-7 + static_cast<std::int8_t>(f[22]) * 1e-9;
    const double lon = readI32(f, 14) * 1e-7 + static_cast<std::int8_t>(f[23]) * 1e-9;
    const double height = readI32(f, 18) * 0.01 + static_cast<std::int8_t>(f[24]) * 0.0001;
    EXPECT_NEAR(lat, 32.1093248123, 6e-10);
    EXPECT_NEAR(lon, -34.8982685456, 6e-10);
    EXPECT_NEAR(height, 47.1234, 6e-5);
    EXPECT_EQ(readI32(f, 26), 200);  // 0.1 mm units
}

//================================================================================
TEST(BaseStationCommandsTest, UbxRtcmEnablesTheWholeMsm4SetAndDisablesMsm7) {
    const auto cmds = GnssCmd::baseStationCommands(GnssProtocol::Ubx, settingsWith(RtkCorrections::Rtcm3));
    for (const int id : {0x05, 0x4A, 0x54, 0x5E, 0x7C, 0xE6}) {
        EXPECT_EQ(ubxRtcmRate(cmds, static_cast<std::uint8_t>(id)), 1) << id;
    }
    for (const int id : {0x4D, 0x57, 0x61, 0x7F, 0xFE, 0xFD}) {
        EXPECT_EQ(ubxRtcmRate(cmds, static_cast<std::uint8_t>(id)), 0) << id;
    }
}

//================================================================================
TEST(BaseStationCommandsTest, NovatelSubtractsUndulationFromHeight) {
    const auto cmds = GnssCmd::baseStationCommands(GnssProtocol::NovatelBinary, settingsWith(RtkCorrections::None));
    EXPECT_EQ(joined(cmds), "FIX POSITION 32.1093248123 -34.8982685456 29.2234\r\n");
}

//================================================================================
TEST(BaseStationCommandsTest, NovatelWithoutUndulationSendsNothing) {
    BaseStationSettings s = settingsWith(RtkCorrections::None);
    s.undulationM.reset();
    EXPECT_TRUE(GnssCmd::baseStationCommands(GnssProtocol::NovatelBinary, s).empty());
}

//================================================================================
TEST(BaseStationCommandsTest, NovatelRtcmSetsUpTheChosenPort) {
    const std::string text = joined(
            GnssCmd::baseStationCommands(GnssProtocol::NovatelBinary, settingsWith(RtkCorrections::Rtcm3, "COM2")));
    EXPECT_NE(text.find("UNLOGALL COM2\r\n"), std::string::npos);
    // The port must still accept NovAtel commands so that the setting can be undone.
    EXPECT_NE(text.find("INTERFACEMODE COM2 NOVATEL RTCMV3 OFF\r\n"), std::string::npos);
    for (const char* id : {"1006", "1008", "1033", "1230", "1074", "1084", "1094", "1114", "1124"}) {
        EXPECT_NE(text.find(std::string("LOG COM2 RTCM") + id + " ONTIME "), std::string::npos) << id;
    }
    EXPECT_EQ(text.find("RTCM1004"), std::string::npos);
    EXPECT_EQ(text.find("RTCM1077"), std::string::npos);
}

//================================================================================
TEST(BaseStationCommandsTest, NovatelNativeLogsNovatelxWithoutClearingThePort) {
    const std::string text = joined(GnssCmd::baseStationCommands(
            GnssProtocol::NovatelBinary, settingsWith(RtkCorrections::NovatelNative, "USB1")));
    EXPECT_NE(text.find("INTERFACEMODE USB1 NOVATEL NOVATEL ON\r\n"), std::string::npos);
    EXPECT_NE(text.find("LOG USB1 NOVATELXOBS ONTIME 1\r\n"), std::string::npos);
    EXPECT_EQ(text.find("UNLOGALL"), std::string::npos);
}

//================================================================================
TEST(BaseStationCommandsTest, SeptentrioUsesEllipsoidalHeightAndKeepsOtherOutput) {
    const std::string text =
            joined(GnssCmd::baseStationCommands(GnssProtocol::Sbf, settingsWith(RtkCorrections::Rtcm3, "COM1")));
    EXPECT_NE(text.find("setStaticPosGeodetic,Geodetic1,32.109324812,-34.898268546,47.1234\r\n"), std::string::npos)
            << text;
    EXPECT_NE(text.find("setPVTMode,Static,,Geodetic1\r\n"), std::string::npos);
    EXPECT_NE(text.find("setRTCMv3Output,COM1,RTCM1006+RTCM1008+RTCM1033+RTCM1230+MSM4\r\n"), std::string::npos);
    EXPECT_NE(text.find("setDataInOut,COM1,,+RTCMv3\r\n"), std::string::npos);
}

//================================================================================
TEST(BaseStationCommandsTest, RejectsUnsupportedOrInvalidRequests) {
    using GnssCmd::baseStationCommands;
    EXPECT_TRUE(baseStationCommands(GnssProtocol::Nmea, settingsWith(RtkCorrections::None)).empty());
    EXPECT_TRUE(baseStationCommands(GnssProtocol::Ubx, settingsWith(RtkCorrections::NovatelNative)).empty());
    EXPECT_TRUE(baseStationCommands(GnssProtocol::Sbf, settingsWith(RtkCorrections::NovatelNative, "COM1")).empty());
    EXPECT_TRUE(baseStationCommands(GnssProtocol::Sbf, settingsWith(RtkCorrections::Rtcm3)).empty());
    EXPECT_TRUE(baseStationCommands(GnssProtocol::NovatelBinary, settingsWith(RtkCorrections::Rtcm3)).empty());
    EXPECT_TRUE(baseStationCommands(GnssProtocol::Sbf, settingsWith(RtkCorrections::Rtcm3, "COM1\r\nreset")).empty());

    BaseStationSettings bad = settingsWith(RtkCorrections::None);
    bad.ellipsoidalHeightM = std::nan("");
    EXPECT_TRUE(baseStationCommands(GnssProtocol::Ubx, bad).empty());
    bad = settingsWith(RtkCorrections::None);
    bad.latDeg = 91.0;
    EXPECT_TRUE(baseStationCommands(GnssProtocol::Ubx, bad).empty());
}

//================================================================================
TEST(UndulationTest, IsReportedByUbxAndNmeaFixes) {
    std::vector<double> values;
    GnssStreamParser parser([&values](const GnssFix& fix) { values.push_back(fix.undulationM); });
    const auto pvt = navPvt();
    parser.feed(pvt.data(), pvt.size());
    const std::string gga = "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\r\n";
    parser.feed(reinterpret_cast<const std::uint8_t*>(gga.data()), gga.size());
    ASSERT_EQ(values.size(), 2u);
    EXPECT_NEAR(values[0], 18.0, 1e-9);
    EXPECT_NEAR(values[1], 46.9, 1e-9);
}

//================================================================================
TEST(BasePositionTest, SavedMslHeightNeedsTheUndulation) {
    PointRecord record;
    record.method = PointMethod::LocalAveraging;
    record.lat = 32.0;
    record.lon = 34.0;
    record.alt = 30.0;
    EXPECT_FALSE(basePositionFor(record, std::nullopt).ellipsoidalHeightM.has_value());
    EXPECT_NEAR(basePositionFor(record, 18.0).ellipsoidalHeightM.value_or(0.0), 48.0, 1e-9);
}

//================================================================================
TEST(BasePositionTest, OnlyOldUbloxSurveyInHeightsAreAlreadyEllipsoidal) {
    PointRecord record;
    record.method = PointMethod::DeviceAveraging;
    record.gpsType = QStringLiteral("u-blox (UBX)");
    record.alt = 48.0;
    EXPECT_NEAR(basePositionFor(record, 18.0).ellipsoidalHeightM.value_or(0.0), 48.0, 1e-9);

    // Points saved now hold a height above sea level and their own undulation.
    record.alt = 30.0;
    record.undulationM = 18.0;
    EXPECT_NEAR(basePositionFor(record, std::nullopt).ellipsoidalHeightM.value_or(0.0), 48.0, 1e-9);
    EXPECT_NEAR(basePositionFor(record, 25.0).ellipsoidalHeightM.value_or(0.0), 48.0, 1e-9);

    record.alt = 48.0;
    record.undulationM.reset();
    record.gpsType = QStringLiteral("NovAtel");
    EXPECT_NEAR(basePositionFor(record, 18.0).ellipsoidalHeightM.value_or(0.0), 66.0, 1e-9);
}

//================================================================================
TEST(BasePositionTest, PrefersOnlyFixedPpkResults) {
    PointRecord record;
    record.method = PointMethod::LocalAveraging;
    record.lat = 32.0;
    record.lon = 34.0;
    record.alt = 30.0;
    record.ppkLat = 32.5;
    record.ppkLon = 34.5;
    record.ppkAlt = 50.0;
    record.ppkQuality = QStringLiteral("FIX");
    BasePosition p = basePositionFor(record, 18.0);
    EXPECT_TRUE(p.fromPpk);
    EXPECT_DOUBLE_EQ(p.latDeg, 32.5);
    EXPECT_NEAR(p.ellipsoidalHeightM.value_or(0.0), 50.0, 1e-9);

    record.ppkQuality = QStringLiteral("FLOAT");
    p = basePositionFor(record, 18.0);
    EXPECT_FALSE(p.fromPpk);
    EXPECT_DOUBLE_EQ(p.latDeg, 32.0);

    p = basePositionFor(record, 18.0, true);
    EXPECT_TRUE(p.fromPpk);
    EXPECT_DOUBLE_EQ(p.latDeg, 32.5);
    EXPECT_NEAR(p.ellipsoidalHeightM.value_or(0.0), 50.0, 1e-9);
}

//================================================================================
TEST(RtkBaseDialogTest, AllowsOptingInToPpkFloatResult) {
    PointRecord record;
    record.name = QStringLiteral("PT-FLOAT");
    record.method = PointMethod::LocalAveraging;
    record.lat = 32.0;
    record.lon = 34.0;
    record.alt = 30.0;
    record.ppkLat = 32.5;
    record.ppkLon = 34.5;
    record.ppkAlt = 50.0;
    record.ppkQuality = QStringLiteral("FLOAT");
    record.ppkHStdM = 0.04;
    record.ppkVStdM = 0.08;

    RtkBaseDialog dialog(record, GnssProtocol::Ubx, 18.0, {});
    auto* source = dialog.findChild<QComboBox*>(QStringLiteral("sourceCombo"));
    ASSERT_NE(source, nullptr);
    EXPECT_DOUBLE_EQ(dialog.settings().latDeg, 32.0);
    EXPECT_NEAR(dialog.settings().ellipsoidalHeightM, 48.0, 1e-9);

    source->setCurrentIndex(1);
    EXPECT_DOUBLE_EQ(dialog.settings().latDeg, 32.5);
    EXPECT_DOUBLE_EQ(dialog.settings().lonDeg, 34.5);
    EXPECT_NEAR(dialog.settings().ellipsoidalHeightM, 50.0, 1e-9);
}

//================================================================================
TEST(RtkBaseDialogTest, RequiresAHeightAndOffersNativeOnlyForNovatel) {
    PointRecord mapPoint;
    mapPoint.name = QStringLiteral("PT-001");
    RtkBaseDialog ubx(mapPoint, GnssProtocol::Ubx, 18.0, {});
    auto* apply = ubx.findChild<QPushButton*>(QStringLiteral("applyButton"));
    auto* height = ubx.findChild<QDoubleSpinBox*>(QStringLiteral("heightSpin"));
    auto* corrections = ubx.findChild<QComboBox*>(QStringLiteral("correctionsCombo"));
    ASSERT_TRUE(apply && height && corrections);
    EXPECT_FALSE(apply->isEnabled());  // a map point has no height
    height->setValue(48.0);
    EXPECT_TRUE(apply->isEnabled());
    EXPECT_EQ(corrections->findData(static_cast<int>(RtkCorrections::NovatelNative)), -1);
    EXPECT_NEAR(ubx.settings().ellipsoidalHeightM, 48.0, 1e-9);

    RtkBaseDialog novatel(mapPoint, GnssProtocol::NovatelBinary, 18.0, {});
    corrections = novatel.findChild<QComboBox*>(QStringLiteral("correctionsCombo"));
    EXPECT_NE(corrections->findData(static_cast<int>(RtkCorrections::NovatelNative)), -1);

    // NovAtel cannot be given a height until its undulation is known.
    RtkBaseDialog noFix(mapPoint, GnssProtocol::NovatelBinary, std::nullopt, {});
    noFix.findChild<QDoubleSpinBox*>(QStringLiteral("heightSpin"))->setValue(48.0);
    EXPECT_FALSE(noFix.findChild<QPushButton*>(QStringLiteral("applyButton"))->isEnabled());
}

//================================================================================
TEST(SavedPointsDialogTest, RtkBaseButtonNeedsExactlyOneSelectedPoint) {
    QTemporaryDir dir;
    PointDatabase database;
    ASSERT_TRUE(database.open(dir.filePath(QStringLiteral("points.db"))));
    PointRecord record;
    record.name = QStringLiteral("A");
    record.timestampUtc = QStringLiteral("2026-12-29T09:00:00Z");
    ASSERT_TRUE(database.insert(record).has_value());
    record.name = QStringLiteral("B");
    ASSERT_TRUE(database.insert(record).has_value());

    SavedPointsDialog dialog(database);
    auto* button = dialog.findChild<QPushButton*>(QStringLiteral("rtkBaseButton"));
    auto* table = dialog.findChild<QTableWidget*>();
    ASSERT_TRUE(button && table);
    EXPECT_FALSE(button->isEnabled());
    table->selectRow(0);
    EXPECT_TRUE(button->isEnabled());
    table->selectAll();
    EXPECT_FALSE(button->isEnabled());
}

//================================================================================
TEST(SavedPointsDialogTest, ShowsNineDecimalPlacesForLatAndLon) {
    QTemporaryDir dir;
    PointDatabase database;
    ASSERT_TRUE(database.open(dir.filePath(QStringLiteral("points.db"))));
    PointRecord record;
    record.name = QStringLiteral("PT-9");
    record.timestampUtc = QStringLiteral("2026-12-30T09:00:00Z");
    record.lat = 32.123456789;
    record.lon = 34.987654321;
    record.ppkQuality = QStringLiteral("FIX");
    ASSERT_TRUE(database.insert(record).has_value());

    SavedPointsDialog dialog(database);
    auto* table = dialog.findChild<QTableWidget*>();
    ASSERT_NE(table, nullptr);
    ASSERT_EQ(table->rowCount(), 1);
    EXPECT_EQ(table->item(0, 3)->text(), QStringLiteral("32.123456789"));
    EXPECT_EQ(table->item(0, 4)->text(), QStringLiteral("34.987654321"));
    EXPECT_EQ(table->item(0, 16)->text(), QStringLiteral("FIX"));
}

//================================================================================
TEST(PpkProcessDialogTest, ShowsNineDecimalPlacesForPpkLatAndLon) {
    QTemporaryDir dir;
    PointDatabase database;
    ASSERT_TRUE(database.open(dir.filePath(QStringLiteral("points.db"))));
    const QString rawPath = dir.filePath(QStringLiteral("raw.ubx"));
    QFile rawFile(rawPath);
    ASSERT_TRUE(rawFile.open(QIODevice::WriteOnly));
    rawFile.write("x");
    rawFile.close();

    PointRecord record;
    record.name = QStringLiteral("PT-PPK");
    record.timestampUtc = QStringLiteral("2026-12-30T09:00:00Z");
    record.lat = 32.0;
    record.lon = 34.0;
    record.ppkFile = rawPath;
    record.ppkLat = 32.123456789;
    record.ppkLon = 34.987654321;
    record.ppkQuality = QStringLiteral("FIX");
    ASSERT_TRUE(database.insert(record).has_value());

    PpkProcessDialog dialog(database, QString());
    auto* table = dialog.findChild<QTableWidget*>();
    ASSERT_NE(table, nullptr);
    ASSERT_EQ(table->rowCount(), 1);
    EXPECT_EQ(table->item(0, 6)->text(), QStringLiteral("32.123456789"));
    EXPECT_EQ(table->item(0, 7)->text(), QStringLiteral("34.987654321"));
}

//================================================================================
TEST(SerialGpsReaderBaseTest, SendsBaseCommandsAndDoesNotOfferRoverMode) {
    QTcpServer server;
    ASSERT_TRUE(server.listen(QHostAddress::LocalHost, 0));
    QByteArray received;
    QTcpSocket* client = nullptr;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&]() {
        client = server.nextPendingConnection();
        QObject::connect(client, &QTcpSocket::readyRead, client, [&]() { received += client->readAll(); });
        client->write(toBytes(navPvt()));
    });

    SerialGpsReader reader;
    int fixedModeSignals = 0;
    QObject::connect(&reader, &SerialGpsReader::fixedModeDetected, &reader, [&]() { ++fixedModeSignals; });
    EXPECT_FALSE(reader.setBaseStation(settingsWith(RtkCorrections::Rtcm3)));  // not connected

    GpsConfig cfg;
    cfg.source = GpsConfig::Source::ExternalTcp;
    cfg.networkHost = QStringLiteral("127.0.0.1");
    cfg.networkPort = server.serverPort();
    ASSERT_TRUE(reader.start(cfg));
    spin(200);
    ASSERT_NE(client, nullptr);
    ASSERT_TRUE(reader.undulation().has_value());
    EXPECT_NEAR(*reader.undulation(), 18.0, 1e-9);

    const BaseStationSettings settings = settingsWith(RtkCorrections::Rtcm3);
    ASSERT_TRUE(reader.setBaseStation(settings));
    client->write(toBytes(navPvt(5)));
    spin(1200);

    const std::string expected = joined(GnssCmd::baseStationCommands(GnssProtocol::Ubx, settings));
    EXPECT_EQ(received.toStdString(), expected);
    EXPECT_EQ(fixedModeSignals, 0);

    reader.stop();
    EXPECT_FALSE(reader.undulation().has_value());
}
