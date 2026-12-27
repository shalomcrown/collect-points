#include "AgpsUploader.h"
#include "GnssProtocol.h"

#include <QDateTime>
#include <QTimeZone>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;

struct ParseResult {
    int frames = 0;
    std::vector<GnssFix> fixes;
};

//================================================================================
ParseResult parseAll(const Bytes& data) {
    ParseResult result;
    GnssStreamParser parser([&result](const GnssFix& fix) { result.fixes.push_back(fix); });
    result.frames = parser.feed(data.data(), data.size());
    return result;
}

//================================================================================
Bytes bytesOf(const std::string& text) {
    return Bytes(text.begin(), text.end());
}

//================================================================================
void append(Bytes& target, const Bytes& extra) {
    target.insert(target.end(), extra.begin(), extra.end());
}

//================================================================================
void putU16(Bytes& b, std::size_t off, std::uint16_t v) {
    b[off] = static_cast<std::uint8_t>(v & 0xFF);
    b[off + 1] = static_cast<std::uint8_t>(v >> 8);
}

//================================================================================
void putU32(Bytes& b, std::size_t off, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[off + i] = static_cast<std::uint8_t>(v >> (8 * i));
}

//================================================================================
void putF64(Bytes& b, std::size_t off, double v) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    putU32(b, off, static_cast<std::uint32_t>(bits));
    putU32(b, off + 4, static_cast<std::uint32_t>(bits >> 32));
}

//================================================================================
void putF32(Bytes& b, std::size_t off, float v) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    putU32(b, off, bits);
}

//================================================================================
void putI32(Bytes& b, std::size_t off, std::int32_t v) {
    putU32(b, off, static_cast<std::uint32_t>(v));
}

//--------------------------------------------------------------------------------
// Frame builders. The checksums here mirror the reference Java parsers.

//================================================================================
std::string nmea(const std::string& body) {
    unsigned char checksum = 0;
    for (char c : body) checksum ^= static_cast<unsigned char>(c);
    char suffix[8];
    std::snprintf(suffix, sizeof(suffix), "*%02X\r\n", checksum);
    return "$" + body + suffix;
}

//================================================================================
Bytes ubx(std::uint8_t messageClass, std::uint8_t messageId, const Bytes& payload) {
    Bytes frame = {0xB5, 0x62, messageClass, messageId, 0, 0};
    putU16(frame, 4, static_cast<std::uint16_t>(payload.size()));
    append(frame, payload);
    std::uint8_t ckA = 0;
    std::uint8_t ckB = 0;
    for (std::size_t i = 2; i < frame.size(); ++i) {
        ckA = static_cast<std::uint8_t>(ckA + frame[i]);
        ckB = static_cast<std::uint8_t>(ckB + ckA);
    }
    frame.push_back(ckA);
    frame.push_back(ckB);
    return frame;
}

//================================================================================
std::uint16_t sbfCrc16(const std::uint8_t* p, std::size_t n) {
    std::uint16_t crc = 0;
    for (std::size_t i = 0; i < n; ++i) {
        crc ^= static_cast<std::uint16_t>(p[i] << 8);
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x8000) ? static_cast<std::uint16_t>((crc << 1) ^ 0x1021)
                                 : static_cast<std::uint16_t>(crc << 1);
        }
    }
    return crc;
}

//================================================================================
// SBF block with header filled in; the caller writes the body at absolute offsets.
Bytes sbfBlock(std::uint16_t blockId, std::size_t total) {
    Bytes block(total, 0);
    block[0] = 0x24;
    block[1] = 0x40;
    putU16(block, 4, blockId);
    putU16(block, 6, static_cast<std::uint16_t>(total));
    putU16(block, 2, sbfCrc16(block.data() + 4, total - 4));
    return block;
}

//================================================================================
Bytes novatel(std::uint16_t messageId, const Bytes& payload) {
    constexpr std::size_t kHeaderLength = 28;
    Bytes frame(kHeaderLength, 0);
    frame[0] = 0xAA;
    frame[1] = 0x44;
    frame[2] = 0x12;
    frame[3] = static_cast<std::uint8_t>(kHeaderLength);
    putU16(frame, 4, messageId);
    putU16(frame, 8, static_cast<std::uint16_t>(payload.size()));
    append(frame, payload);

    std::uint32_t crc = 0;
    for (std::uint8_t byte : frame) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    Bytes crcBytes(4, 0);
    putU32(crcBytes, 0, crc);
    append(frame, crcBytes);
    return frame;
}

constexpr double kLatDeg = 48.1173;
constexpr double kLonDeg = 11.516666666666667;
constexpr double kRadPerDeg = 3.14159265358979323846 / 180.0;

}  // namespace

//================================================================================
// NMEA

//================================================================================
TEST(GnssProtocolTest, NmeaGgaWithFixReportsPositionAndAccuracy) {
    const std::string sentence = nmea("GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,");
    EXPECT_EQ(sentence.substr(sentence.size() - 5), "*47\r\n");

    const ParseResult result = parseAll(bytesOf(sentence));
    ASSERT_EQ(result.frames, 1);
    ASSERT_EQ(result.fixes.size(), 1u);
    const GnssFix& fix = result.fixes.front();
    EXPECT_EQ(fix.protocol, GnssProtocol::Nmea);
    EXPECT_NEAR(fix.lat, kLatDeg, 1e-6);
    EXPECT_NEAR(fix.lon, kLonDeg, 1e-6);
    EXPECT_NEAR(fix.altitudeMsl, 545.4, 1e-6);
    EXPECT_NEAR(fix.horizontalAccuracyMeters, 4.5, 1e-6);
}

//================================================================================
TEST(GnssProtocolTest, NmeaGgaFromAttachedDeviceIsValidButHasNoFix) {
    // Captured from the attached USB-serial receiver at 4800 baud, before it had a fix.
    const ParseResult result = parseAll(bytesOf("$GPGGA,,,,,,0,00,,,M,0.0,M,,0000*48\r\n"));
    EXPECT_EQ(result.frames, 1);
    EXPECT_TRUE(result.fixes.empty());
}

//================================================================================
TEST(GnssProtocolTest, NmeaBadChecksumIsRejected) {
    const ParseResult result =
            parseAll(bytesOf("$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*48\r\n"));
    EXPECT_EQ(result.frames, 0);
    EXPECT_TRUE(result.fixes.empty());
}

//================================================================================
TEST(GnssProtocolTest, NmeaRmcActiveStatusReportsFix) {
    const ParseResult result = parseAll(
            bytesOf(nmea("GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W")));
    ASSERT_EQ(result.frames, 1);
    ASSERT_EQ(result.fixes.size(), 1u);
    EXPECT_NEAR(result.fixes.front().lat, kLatDeg, 1e-6);
    EXPECT_NEAR(result.fixes.front().lon, kLonDeg, 1e-6);
}

//================================================================================
TEST(GnssProtocolTest, NmeaRmcVoidStatusIsNotAFix) {
    // Same shape as the attached device's output before it has a fix.
    const ParseResult result = parseAll(bytesOf(nmea("GPRMC,,V,,,,,,,,,,N")));
    EXPECT_EQ(result.frames, 1);
    EXPECT_TRUE(result.fixes.empty());
}

//================================================================================
TEST(GnssProtocolTest, NmeaSouthAndWestHemispheresAreNegative) {
    const ParseResult result = parseAll(bytesOf(nmea("GPGLL,4807.038,S,01131.000,W,123519,A")));
    ASSERT_EQ(result.fixes.size(), 1u);
    EXPECT_NEAR(result.fixes.front().lat, -kLatDeg, 1e-6);
    EXPECT_NEAR(result.fixes.front().lon, -kLonDeg, 1e-6);
}

//================================================================================
// u-blox UBX

//================================================================================
TEST(GnssProtocolTest, UbxNavPvtWithFixReportsPosition) {
    Bytes payload(92, 0);
    payload[20] = 3;     // fixType: 3D
    payload[21] = 0x01;  // gnssFixOK
    putI32(payload, 24, 115166667);  // lon, 1e-7 deg
    putI32(payload, 28, 481173000);  // lat, 1e-7 deg
    putI32(payload, 36, 545400);     // hMSL, mm
    putU32(payload, 40, 3200);       // hAcc, mm

    const ParseResult result = parseAll(ubx(0x01, 0x07, payload));
    ASSERT_EQ(result.frames, 1);
    ASSERT_EQ(result.fixes.size(), 1u);
    const GnssFix& fix = result.fixes.front();
    EXPECT_EQ(fix.protocol, GnssProtocol::Ubx);
    EXPECT_NEAR(fix.lat, kLatDeg, 1e-7);
    EXPECT_NEAR(fix.lon, kLonDeg, 1e-6);
    EXPECT_NEAR(fix.altitudeMsl, 545.4, 1e-6);
    EXPECT_NEAR(fix.horizontalAccuracyMeters, 3.2, 1e-6);
}

//================================================================================
TEST(GnssProtocolTest, UbxNavPvtWithoutGnssFixOkIsIgnored) {
    Bytes payload(92, 0);
    payload[20] = 3;
    payload[21] = 0x00;
    putI32(payload, 28, 481173000);
    putI32(payload, 24, 115166667);

    const ParseResult result = parseAll(ubx(0x01, 0x07, payload));
    EXPECT_EQ(result.frames, 1);
    EXPECT_TRUE(result.fixes.empty());
}

//================================================================================
TEST(GnssProtocolTest, UbxNavPosllhReportsPosition) {
    Bytes payload(28, 0);
    putU32(payload, 0, 1000);     // iTOW
    putI32(payload, 4, 115166667);
    putI32(payload, 8, 481173000);
    putI32(payload, 16, 545400);
    putU32(payload, 20, 2500);

    const ParseResult result = parseAll(ubx(0x01, 0x02, payload));
    ASSERT_EQ(result.fixes.size(), 1u);
    EXPECT_NEAR(result.fixes.front().lat, kLatDeg, 1e-7);
    EXPECT_NEAR(result.fixes.front().horizontalAccuracyMeters, 2.5, 1e-6);
}

//================================================================================
TEST(GnssProtocolTest, UbxBadChecksumIsRejected) {
    Bytes frame = ubx(0x01, 0x02, Bytes(28, 0));
    frame.back() ^= 0xFF;
    EXPECT_EQ(parseAll(frame).frames, 0);
}

//================================================================================
// Septentrio SBF

//================================================================================
TEST(GnssProtocolTest, SbfSatVisibilityReportsSatellitesInView) {
    Bytes block = sbfBlock(4012, 16 + 35 * 8);
    block[14] = 35;  // N: satellites in view
    block[15] = 8;   // SBLength
    putU16(block, 2, sbfCrc16(block.data() + 4, block.size() - 4));

    GnssStreamParser parser;
    ASSERT_EQ(parser.feed(block.data(), block.size()), 1);
    EXPECT_EQ(parser.latestTelemetry().satellitesInView, 35);
}

//================================================================================
TEST(GnssProtocolTest, SbfPvtGeodeticWithFixReportsPosition) {
    Bytes block = sbfBlock(4007, 100);
    block[14] = 1;  // mode: stand-alone PVT
    block[15] = 0;  // error
    putF64(block, 16, kLatDeg * kRadPerDeg);
    putF64(block, 24, kLonDeg * kRadPerDeg);
    putF64(block, 32, 600.0);  // ellipsoidal height
    putF32(block, 40, 54.6f);  // undulation
    putU16(block, 90, 250);    // HAccuracy, cm
    // Recompute the CRC now that the body is filled in.
    putU16(block, 2, sbfCrc16(block.data() + 4, block.size() - 4));

    const ParseResult result = parseAll(block);
    ASSERT_EQ(result.frames, 1);
    ASSERT_EQ(result.fixes.size(), 1u);
    const GnssFix& fix = result.fixes.front();
    EXPECT_EQ(fix.protocol, GnssProtocol::Sbf);
    EXPECT_NEAR(fix.lat, kLatDeg, 1e-6);
    EXPECT_NEAR(fix.lon, kLonDeg, 1e-6);
    EXPECT_NEAR(fix.altitudeMsl, 545.4, 1e-3);
    EXPECT_NEAR(fix.horizontalAccuracyMeters, 2.5, 1e-6);
}

//================================================================================
TEST(GnssProtocolTest, SbfPvtWithErrorFlagIsIgnored) {
    Bytes block = sbfBlock(4007, 100);
    block[14] = 1;
    block[15] = 2;  // error code set
    putU16(block, 2, sbfCrc16(block.data() + 4, block.size() - 4));

    const ParseResult result = parseAll(block);
    EXPECT_EQ(result.frames, 1);
    EXPECT_TRUE(result.fixes.empty());
}

//================================================================================
TEST(GnssProtocolTest, SbfBadCrcIsRejected) {
    Bytes block = sbfBlock(4007, 100);
    block[14] = 1;
    putU16(block, 2, sbfCrc16(block.data() + 4, block.size() - 4));
    block[40] ^= 0x01;  // corrupt body after the CRC was computed
    EXPECT_EQ(parseAll(block).frames, 0);
}

//================================================================================
// NovAtel binary

//================================================================================
TEST(GnssProtocolTest, NovatelBestPosWithSolutionReportsPosition) {
    Bytes payload(88, 0);
    putU32(payload, 0, 0);    // solution status: computed
    putU32(payload, 4, 16);   // position type: single
    putF64(payload, 8, kLatDeg);
    putF64(payload, 16, kLonDeg);
    putF64(payload, 24, 545.4);
    putF32(payload, 40, 1.2f);
    putF32(payload, 44, 1.6f);

    const ParseResult result = parseAll(novatel(42, payload));
    ASSERT_EQ(result.frames, 1);
    ASSERT_EQ(result.fixes.size(), 1u);
    const GnssFix& fix = result.fixes.front();
    EXPECT_EQ(fix.protocol, GnssProtocol::NovatelBinary);
    EXPECT_NEAR(fix.lat, kLatDeg, 1e-9);
    EXPECT_NEAR(fix.lon, kLonDeg, 1e-9);
    EXPECT_NEAR(fix.altitudeMsl, 545.4, 1e-9);
    EXPECT_NEAR(fix.horizontalAccuracyMeters, 2.0, 1e-4);
}

//================================================================================
TEST(GnssProtocolTest, NovatelBestPosWithNoPositionTypeIsIgnored) {
    Bytes payload(88, 0);
    putU32(payload, 4, 0);  // position type: none
    putF64(payload, 8, kLatDeg);
    putF64(payload, 16, kLonDeg);

    const ParseResult result = parseAll(novatel(42, payload));
    EXPECT_EQ(result.frames, 1);
    EXPECT_TRUE(result.fixes.empty());
}

//================================================================================
TEST(GnssProtocolTest, NovatelBadCrcIsRejected) {
    Bytes frame = novatel(42, Bytes(88, 0));
    frame[40] ^= 0x10;
    EXPECT_EQ(parseAll(frame).frames, 0);
}

//================================================================================
// Mixed streams and recovery

//================================================================================
TEST(GnssProtocolTest, MixedStreamOfAllFourProtocolsParsesWhenFedByteByByte) {
    Bytes payloadUbx(92, 0);
    payloadUbx[20] = 3;
    payloadUbx[21] = 1;
    putI32(payloadUbx, 24, 115166667);
    putI32(payloadUbx, 28, 481173000);

    Bytes sbf = sbfBlock(4007, 100);
    sbf[14] = 1;
    putF64(sbf, 16, kLatDeg * kRadPerDeg);
    putF64(sbf, 24, kLonDeg * kRadPerDeg);
    putU16(sbf, 2, sbfCrc16(sbf.data() + 4, sbf.size() - 4));

    Bytes payloadNovatel(88, 0);
    putU32(payloadNovatel, 4, 16);
    putF64(payloadNovatel, 8, kLatDeg);
    putF64(payloadNovatel, 16, kLonDeg);

    Bytes stream = bytesOf(nmea("GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,"));
    append(stream, ubx(0x01, 0x07, payloadUbx));
    append(stream, sbf);
    append(stream, novatel(42, payloadNovatel));

    std::vector<GnssProtocol> protocols;
    GnssStreamParser collecting([&protocols](const GnssFix& fix) { protocols.push_back(fix.protocol); });
    int frames = 0;
    for (std::uint8_t byte : stream) frames += collecting.feed(&byte, 1);

    EXPECT_EQ(frames, 4);
    ASSERT_EQ(protocols.size(), 4u);
    EXPECT_EQ(protocols[0], GnssProtocol::Nmea);
    EXPECT_EQ(protocols[1], GnssProtocol::Ubx);
    EXPECT_EQ(protocols[2], GnssProtocol::Sbf);
    EXPECT_EQ(protocols[3], GnssProtocol::NovatelBinary);
    EXPECT_EQ(collecting.validFrameCount(), 4);
}

//================================================================================
TEST(GnssProtocolTest, PartialSentenceWaitsForRestOfLine) {
    const std::string sentence = nmea("GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,");
    const std::size_t half = sentence.size() / 2;

    std::vector<GnssFix> fixes;
    GnssStreamParser parser([&fixes](const GnssFix& fix) { fixes.push_back(fix); });
    const Bytes data = bytesOf(sentence);

    EXPECT_EQ(parser.feed(data.data(), half), 0);
    EXPECT_TRUE(fixes.empty());
    EXPECT_EQ(parser.feed(data.data() + half, data.size() - half), 1);
    EXPECT_EQ(fixes.size(), 1u);
}

//================================================================================
TEST(GnssProtocolTest, GarbageBetweenFramesIsSkipped) {
    Bytes stream = {'j', 'u', 'n', 'k', 0x01, 0xFF, 0x00, 0x13};
    append(stream, bytesOf(nmea("GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W")));
    stream.push_back(0x00);
    append(stream, bytesOf(nmea("GPGLL,4807.038,N,01131.000,E,123519,A")));

    EXPECT_EQ(parseAll(stream).frames, 2);
}

//================================================================================
TEST(GnssProtocolTest, CorruptFrameDoesNotStopNextFrame) {
    Bytes stream = bytesOf("$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*00\r\n");
    append(stream, ubx(0x01, 0x02, Bytes(28, 0)));

    const ParseResult result = parseAll(stream);
    EXPECT_EQ(result.frames, 1);
    EXPECT_EQ(result.fixes.size(), 1u);
    EXPECT_EQ(result.fixes.front().protocol, GnssProtocol::Ubx);
}

//================================================================================
TEST(GnssProtocolTest, ResetClearsValidFrameCount) {
    GnssStreamParser parser;
    const Bytes data = bytesOf(nmea("GPGGA,,,,,,0,00,,,M,0.0,M,,"));
    EXPECT_EQ(parser.feed(data.data(), data.size()), 1);
    EXPECT_EQ(parser.validFrameCount(), 1);
    parser.reset();
    EXPECT_EQ(parser.validFrameCount(), 0);
    EXPECT_EQ(parser.primaryProtocol(), GnssProtocol::None);
}

//================================================================================
TEST(GnssProtocolTest, NmeaAuxSentencesPopulateSatsDopAndAccuracy) {
    GnssStreamParser parser;
    const std::string stream =
            nmea("GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,") +
            nmea("GPGSA,A,3,04,05,,09,12,,,24,,,,,1.8,0.9,1.5") +
            nmea("GPGSV,3,1,12,03,00,000,14,10,00,000,23,14,00,000,17,22,00,000,12") +
            nmea("GPGST,123519,1.0,1.2,0.8,45.0,0.6,0.8,1.5");
    const Bytes bytes = bytesOf(stream);
    EXPECT_EQ(parser.feed(bytes.data(), bytes.size()), 4);

    const GnssFix& t = parser.latestTelemetry();
    EXPECT_EQ(parser.primaryProtocol(), GnssProtocol::Nmea);
    EXPECT_EQ(t.satellitesUsed, 8);
    EXPECT_EQ(t.satellitesInView, 12);
    EXPECT_NEAR(t.hdop, 0.9, 1e-6);
    EXPECT_NEAR(t.pdop, 1.8, 1e-6);
    EXPECT_NEAR(t.horizontalAccuracyMeters, 1.0, 1e-6);
    EXPECT_NEAR(t.verticalAccuracyMeters, 1.5, 1e-6);
}

TEST(GnssProtocolTest, NmeaGsvSumsInViewAcrossConstellations) {
    GnssStreamParser parser;
    // GPS reports 9 in view; GLONASS set reports 0 and must not wipe the GPS count.
    const std::string stream =
            nmea("GPGSV,1,1,09,03,00,000,14,10,00,000,23") +
            nmea("GLGSV,1,1,00");
    const Bytes bytes = bytesOf(stream);
    EXPECT_EQ(parser.feed(bytes.data(), bytes.size()), 2);
    EXPECT_EQ(parser.latestTelemetry().satellitesInView, 9);
}

//================================================================================
TEST(GnssProtocolTest, UbxNavSatTakesPrecedenceOverPartialNmeaGsv) {
    GnssStreamParser parser;
    std::vector<std::uint8_t> navSatPayload(8, 0);
    navSatPayload[5] = 24;  // numSvs = 24 across all constellations
    const auto navSat = GnssCmd::ubxFrame(0x01, 0x35, navSatPayload);
    ASSERT_EQ(parser.feed(navSat.data(), navSat.size()), 1);
    EXPECT_EQ(parser.latestTelemetry().satellitesInView, 24);

    // Partial NMEA GSV reporting only 6 must not overwrite UBX-NAV-SAT.
    const Bytes gsv = bytesOf(nmea("GPGSV,1,1,06,03,00,000,14"));
    ASSERT_EQ(parser.feed(gsv.data(), gsv.size()), 1);
    EXPECT_EQ(parser.latestTelemetry().satellitesInView, 24);
}

//================================================================================
TEST(GnssProtocolTest, BinaryProtocolTakesPrecedenceOverNmea) {
    GnssStreamParser parser;
    const Bytes nmeaBytes = bytesOf(nmea("GPGGA,,,,,,0,00,,,M,0.0,M,,"));
    parser.feed(nmeaBytes.data(), nmeaBytes.size());
    EXPECT_EQ(parser.primaryProtocol(), GnssProtocol::Nmea);

    Bytes payload(92, 0);
    payload[20] = 3;
    payload[21] = 1;
    payload[23] = 11;          // numSV
    putU32(payload, 40, 1200); // hAcc 1.2m
    putU32(payload, 44, 2300); // vAcc 2.3m
    putU16(payload, 76, 145);  // pDOP 1.45
    const Bytes ubxFrame = ubx(0x01, 0x07, payload);
    parser.feed(ubxFrame.data(), ubxFrame.size());
    EXPECT_EQ(parser.primaryProtocol(), GnssProtocol::Ubx);

    // Subsequent NMEA frames must not downgrade the detected binary protocol.
    const Bytes rmcBytes = bytesOf(nmea("GPRMC,,V,,,,,,,,,,N"));
    parser.feed(rmcBytes.data(), rmcBytes.size());
    EXPECT_EQ(parser.primaryProtocol(), GnssProtocol::Ubx);
    EXPECT_EQ(parser.latestTelemetry().satellitesUsed, 11);
    EXPECT_NEAR(parser.latestTelemetry().verticalAccuracyMeters, 2.3, 1e-6);
    EXPECT_NEAR(parser.latestTelemetry().pdop, 1.45, 1e-6);
}

//================================================================================
TEST(AgpsUploaderTest, UbxMgaIniSeedFramesAreValidUbx) {
    const QDateTime utc(QDate(2026, 12, 18), QTime(12, 34, 56, 250), QTimeZone::utc());
    const QByteArray timeFrame = AgpsUploader::buildUbxMgaIniTimeUtc(utc);
    const QByteArray posFrame = AgpsUploader::buildUbxMgaIniPosLlh(32.0853, 34.7818, 25.0);

    EXPECT_EQ(timeFrame.size(), 32);
    EXPECT_EQ(posFrame.size(), 28);

    QByteArray combined = timeFrame + posFrame;
    GnssStreamParser parser;
    const int frames = parser.feed(reinterpret_cast<const std::uint8_t*>(combined.constData()),
                                   static_cast<std::size_t>(combined.size()));
    EXPECT_EQ(frames, 2);
    EXPECT_EQ(parser.primaryProtocol(), GnssProtocol::Ubx);
}

//================================================================================
TEST(GnssProtocolTest, DetectsFixedModeAcrossSbfNovatelAndUbx) {
    // Septentrio SBF PVTGeodetic (4007): Mode@14 low nibble == 3 (Fixed location)
    {
        Bytes b = sbfBlock(4007, 96);
        b[14] = 3;  // Fixed location
        b[15] = 0;  // Error = 0
        putU16(b, 2, sbfCrc16(b.data() + 4, b.size() - 4));
        const ParseResult r = parseAll(b);
        ASSERT_EQ(r.fixes.size(), 1u);
        EXPECT_TRUE(r.fixes[0].fixedPositionMode);

        b[14] = 1;  // Standalone (Rover)
        putU16(b, 2, sbfCrc16(b.data() + 4, b.size() - 4));
        const ParseResult r2 = parseAll(b);
        ASSERT_EQ(r2.fixes.size(), 1u);
        EXPECT_FALSE(r2.fixes[0].fixedPositionMode);
    }

    // NovAtel BESTPOSB (42): solStatus@0 == 0, posType@4 == 2 (FIXEDPOS)
    {
        Bytes payload(72, 0);
        putU32(payload, 0, 0);  // SOL_COMPUTED
        putU32(payload, 4, 2);  // FIXEDPOS
        const ParseResult r = parseAll(novatel(42, payload));
        ASSERT_EQ(r.fixes.size(), 1u);
        EXPECT_TRUE(r.fixes[0].fixedPositionMode);

        putU32(payload, 4, 16);  // SINGLE (Rover)
        const ParseResult r2 = parseAll(novatel(42, payload));
        ASSERT_EQ(r2.fixes.size(), 1u);
        EXPECT_FALSE(r2.fixes[0].fixedPositionMode);
    }

    // u-blox UBX-NAV-PVT (0x01 0x07): fixType@20 == 5 (Time-only / Fixed mode), flags@21 bit 0 set
    {
        Bytes payload(92, 0);
        payload[20] = 5;
        payload[21] = 0x01;
        const ParseResult r = parseAll(GnssCmd::ubxFrame(0x01, 0x07, payload));
        ASSERT_EQ(r.fixes.size(), 1u);
        EXPECT_TRUE(r.fixes[0].fixedPositionMode);

        payload[20] = 3;  // 3D fix (Rover)
        const ParseResult r2 = parseAll(GnssCmd::ubxFrame(0x01, 0x07, payload));
        ASSERT_EQ(r2.fixes.size(), 1u);
        EXPECT_FALSE(r2.fixes[0].fixedPositionMode);
    }
}

//================================================================================
TEST(GnssProtocolTest, SwitchToRoverCommandsMatchReceiverProtocols) {
    const auto sbf = GnssCmd::switchToRoverCommands(GnssProtocol::Sbf);
    ASSERT_EQ(sbf.size(), 1u);
    EXPECT_EQ(std::string(sbf[0].begin(), sbf[0].end()), "setPVTMode,Rover,all\r\n");

    const auto nov = GnssCmd::switchToRoverCommands(GnssProtocol::NovatelBinary);
    ASSERT_EQ(nov.size(), 1u);
    EXPECT_EQ(std::string(nov[0].begin(), nov[0].end()), "FIX NONE\r\n");

    const auto ubx = GnssCmd::switchToRoverCommands(GnssProtocol::Ubx);
    ASSERT_EQ(ubx.size(), 1u);
    GnssStreamParser parser;
    EXPECT_EQ(parser.feed(ubx[0].data(), ubx[0].size()), 1);
    EXPECT_EQ(parser.primaryProtocol(), GnssProtocol::Ubx);
}
