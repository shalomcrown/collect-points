#include "GeoCoord.h"
#include "GnssProtocol.h"
#include "LocalPointAverager.h"
#include "PointCollectionJob.h"
#include "PointDatabase.h"
#include "RinexConverter.h"
#include "SerialGpsReader.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>

#include <cmath>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace {

//================================================================================
std::uint32_t novatelCrc32ForTest(const std::string& s) {
    std::uint32_t crc = 0;
    for (const char ch : s) {
        std::uint32_t c = (crc ^ static_cast<std::uint8_t>(ch)) & 0xFFu;
        for (int b = 0; b < 8; ++b) {
            c = (c & 1u) ? ((c >> 1) ^ 0xEDB88320u) : (c >> 1);
        }
        crc = ((crc >> 8) & 0x00FFFFFFu) ^ c;
    }
    return crc;
}

//================================================================================
void putI32(std::vector<std::uint8_t>& buf, std::size_t off, std::int32_t v) {
    buf[off] = static_cast<std::uint8_t>(v & 0xFF);
    buf[off + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
    buf[off + 2] = static_cast<std::uint8_t>((v >> 16) & 0xFF);
    buf[off + 3] = static_cast<std::uint8_t>((v >> 24) & 0xFF);
}

//================================================================================
void putU32(std::vector<std::uint8_t>& buf, std::size_t off, std::uint32_t v) {
    putI32(buf, off, static_cast<std::int32_t>(v));
}

}  // namespace

//================================================================================
TEST(GeoEcefTest, RoundTripsGeodeticCoordinates) {
    const double lat = 32.0853123;
    const double lon = 34.7818456;
    const double alt = 54.32;
    const EcefCoord ecef = Geo::geodeticToEcef(lat, lon, alt);
    const GeoCoord back = Geo::ecefToGeodetic(ecef.x, ecef.y, ecef.z);
    ASSERT_TRUE(back.valid);
    EXPECT_NEAR(back.lat, lat, 1e-8);
    EXPECT_NEAR(back.lon, lon, 1e-8);
    EXPECT_NEAR(back.alt, alt, 1e-4);
}

//================================================================================
TEST(LocalPointAveragerTest, AveragesFixesAndStopsEarlyWhenHorizontalSdIsBelowLimit) {
    LocalAveragerConfig cfg;
    cfg.maxDurationSeconds = 300.0;
    cfg.minDeviationMeters = 0.05;
    cfg.stabilityWindowSeconds = 60.0;

    LocalPointAverager avg(cfg);
    for (int t = 0; t <= 65; ++t) {
        // Tiny alternating 1 cm offset around a fixed point.
        const double offsetDeg = (t % 2 == 0 ? 1e-7 : -1e-7);
        avg.addFix(32.0853 + offsetDeg, 34.7818, 25.0, static_cast<double>(t));
    }

    const GeoCoord mean = avg.meanGeodetic();
    ASSERT_TRUE(mean.valid);
    EXPECT_NEAR(mean.lat, 32.0853, 1e-6);
    EXPECT_NEAR(mean.lon, 34.7818, 1e-6);
    EXPECT_NEAR(mean.alt, 25.0, 1e-3);

    EXPECT_TRUE(avg.hasStabilityWindow());
    const auto hStd = avg.horizontalStdM();
    ASSERT_TRUE(hStd.has_value());
    EXPECT_LT(*hStd, 0.05);
    EXPECT_TRUE(avg.isComplete(65.0));
}

//================================================================================
TEST(LocalPointAveragerTest, DoesNotStopEarlyBeforeStabilityWindowElapses) {
    LocalAveragerConfig cfg;
    cfg.maxDurationSeconds = 120.0;
    cfg.minDeviationMeters = 0.5;
    cfg.stabilityWindowSeconds = 60.0;

    LocalPointAverager avg(cfg);
    for (int t = 0; t <= 30; ++t) {
        avg.addFix(32.0853, 34.7818, 10.0, static_cast<double>(t));
    }
    EXPECT_FALSE(avg.hasStabilityWindow());
    EXPECT_FALSE(avg.isComplete(30.0));
    EXPECT_TRUE(avg.isComplete(120.0));
}

//================================================================================
TEST(LocalPointAveragerTest, DoesNotStopEarlyWhenHorizontalSdExceedsLimit) {
    LocalAveragerConfig cfg;
    cfg.maxDurationSeconds = 300.0;
    cfg.minDeviationMeters = 0.05;
    cfg.stabilityWindowSeconds = 60.0;

    LocalPointAverager avg(cfg);
    for (int t = 0; t <= 65; ++t) {
        // ~1.1 m alternating offset => horizontal SD ~1.1 m > 0.05 m.
        const double offsetDeg = (t % 2 == 0 ? 1e-5 : -1e-5);
        avg.addFix(32.0853 + offsetDeg, 34.7818, 25.0, static_cast<double>(t));
    }
    EXPECT_TRUE(avg.hasStabilityWindow());
    ASSERT_TRUE(avg.horizontalStdM().has_value());
    EXPECT_GT(*avg.horizontalStdM(), 0.05);
    EXPECT_FALSE(avg.isComplete(65.0));
}

//================================================================================
TEST(GnssAveragingTest, ParsesUbxNavSvinWithHighPrecisionEcef) {
    const EcefCoord ecef = Geo::geodeticToEcef(32.0853, 34.7818, 40.0);
    std::vector<std::uint8_t> payload(40, 0);
    putU32(payload, 8, 90);  // dur = 90 s
    putI32(payload, 12, static_cast<std::int32_t>(std::llround(ecef.x * 100.0)));
    putI32(payload, 16, static_cast<std::int32_t>(std::llround(ecef.y * 100.0)));
    putI32(payload, 20, static_cast<std::int32_t>(std::llround(ecef.z * 100.0)));
    putU32(payload, 28, 350);  // meanAcc = 0.035 m (350 * 0.1 mm)
    putU32(payload, 32, 88);   // obs
    payload[36] = 1;           // valid
    payload[37] = 0;           // active = 0 (done)

    const auto frame = GnssCmd::ubxFrame(0x01, 0x3B, payload);

    GnssAveragingStatus got;
    bool called = false;
    std::size_t rawBytes = 0;
    GnssStreamParser parser;
    parser.setAveragingHandler([&](const GnssAveragingStatus& s) {
        got = s;
        called = true;
    });
    parser.setFrameHandler([&](GnssProtocol p, const std::uint8_t*, std::size_t n) {
        EXPECT_EQ(p, GnssProtocol::Ubx);
        rawBytes += n;
    });

    EXPECT_EQ(parser.feed(frame.data(), frame.size()), 1);
    ASSERT_TRUE(called);
    EXPECT_TRUE(got.complete);
    EXPECT_FALSE(got.active);
    EXPECT_EQ(got.elapsedSeconds, 90);
    EXPECT_EQ(got.observations, 88);
    EXPECT_NEAR(got.accuracy3dM, 0.035, 1e-6);
    ASSERT_TRUE(got.hasPosition);
    EXPECT_NEAR(got.lat, 32.0853, 1e-5);
    EXPECT_NEAR(got.lon, 34.7818, 1e-5);
    EXPECT_NEAR(got.alt, 40.0, 0.05);
    EXPECT_EQ(rawBytes, frame.size());
}

//================================================================================
TEST(GnssAveragingTest, ParsesNovatelAveposaAndValidatesCrc) {
    const std::string body =
            "AVEPOSA,USB1,0,72.5,FINESTEERING,2210,147873.000,02100020,e3b4,16809;"
            "32.0853100,34.7818200,45.5000,0.0300,0.0400,0.0800,COMPLETE,120,120";
    std::ostringstream oss;
    oss << '#' << body << '*' << std::hex << std::setw(8) << std::setfill('0') << novatelCrc32ForTest(body) << "\r\n";
    const std::string line = oss.str();

    GnssAveragingStatus got;
    bool called = false;
    GnssStreamParser parser;
    parser.setAveragingHandler([&](const GnssAveragingStatus& s) {
        got = s;
        called = true;
    });

    EXPECT_EQ(parser.feed(reinterpret_cast<const std::uint8_t*>(line.data()), line.size()), 1);
    ASSERT_TRUE(called);
    EXPECT_TRUE(got.complete);
    EXPECT_FALSE(got.active);
    EXPECT_EQ(got.elapsedSeconds, 120);
    EXPECT_NEAR(got.lat, 32.08531, 1e-7);
    EXPECT_NEAR(got.lon, 34.78182, 1e-7);
    EXPECT_NEAR(got.alt, 45.5, 1e-4);
    EXPECT_NEAR(got.hStdM, 0.05, 1e-6);
    EXPECT_NEAR(got.vStdM, 0.08, 1e-6);
}

//================================================================================
TEST(GnssAveragingTest, DetectsSeptentrioCliPrompt) {
    std::string detected;
    GnssStreamParser parser;
    parser.setPromptHandler([&](const std::string& p) { detected = p; });
    const std::string resp = "\r\nUSB2> ";
    parser.feed(reinterpret_cast<const std::uint8_t*>(resp.data()), resp.size());
    EXPECT_EQ(detected, "USB2");
    EXPECT_EQ(parser.primaryProtocol(), GnssProtocol::Sbf);
    EXPECT_GE(parser.validFrameCount(), 1);
}

//================================================================================
TEST(GnssCmdTest, BuildsValidUbxAndPpkCommands) {
    const auto svin = GnssCmd::ubxCfgTmode3SurveyIn(180, 0.25);
    ASSERT_EQ(svin.size(), 48u);
    EXPECT_EQ(svin[0], 0xB5);
    EXPECT_EQ(svin[1], 0x62);
    EXPECT_EQ(svin[2], 0x06);
    EXPECT_EQ(svin[3], 0x71);

    // Feed our own generated UBX frame through GnssStreamParser to prove checksum validity.
    GnssStreamParser parser;
    EXPECT_EQ(parser.feed(svin.data(), svin.size()), 1);

    EXPECT_EQ(GnssCmd::ppkFileExtension(GnssProtocol::Ubx), "ubx");
    EXPECT_EQ(GnssCmd::ppkFileExtension(GnssProtocol::NovatelBinary), "gps");
    EXPECT_EQ(GnssCmd::ppkFileExtension(GnssProtocol::Sbf), "sbf");

    EXPECT_EQ(GnssCmd::ppkStartCommands(GnssProtocol::Ubx).size(), 2u);
    EXPECT_EQ(GnssCmd::ppkStartCommands(GnssProtocol::NovatelBinary).size(), 7u);
    EXPECT_EQ(GnssCmd::ppkStartCommands(GnssProtocol::Sbf, "USB1").size(), 4u);

    const auto probes = GnssCmd::probeCommands();
    ASSERT_EQ(probes.size(), 3u);
    EXPECT_EQ(parser.feed(probes[0].data(), probes[0].size()), 1);  // valid UBX-MON-VER poll

    EXPECT_EQ(GnssCmd::enableFixCommands(GnssProtocol::Ubx).size(), 4u);
    EXPECT_EQ(GnssCmd::enableFixCommands(GnssProtocol::NovatelBinary).size(), 2u);
    EXPECT_EQ(GnssCmd::enableFixCommands(GnssProtocol::Sbf, "USB1").size(), 2u);
    EXPECT_EQ(GnssCmd::forceEnableFixCommands(GnssProtocol::Sbf, "USB1").size(), 2u);

    const auto ubxSeed = GnssCmd::timeAndPositionSeedCommands(
            GnssProtocol::Ubx, 2026, 12, 18, 12, 0, 0, 32.0853, 34.7818, 25.0);
    ASSERT_EQ(ubxSeed.size(), 2u);
    EXPECT_EQ(parser.feed(ubxSeed[0].data(), ubxSeed[0].size()), 1);
    EXPECT_EQ(parser.feed(ubxSeed[1].data(), ubxSeed[1].size()), 1);

    const auto novSeed = GnssCmd::timeAndPositionSeedCommands(
            GnssProtocol::NovatelBinary, 2026, 12, 18, 12, 0, 0, 32.0853, 34.7818, 25.0);
    ASSERT_EQ(novSeed.size(), 2u);
    const std::string novTime(novSeed[0].begin(), novSeed[0].end());
    EXPECT_TRUE(novTime.rfind("SETAPPROXTIME ", 0) == 0);

    const auto sbfSeed = GnssCmd::timeAndPositionSeedCommands(
            GnssProtocol::Sbf, 2026, 12, 18, 12, 0, 0, 32.0853, 34.7818, 25.0);
    ASSERT_EQ(sbfSeed.size(), 1u);
    const std::string sbfPos(sbfSeed[0].begin(), sbfSeed[0].end());
    EXPECT_TRUE(sbfPos.rfind("setInitialPosition,Geodetic,", 0) == 0);
}

//================================================================================
TEST(RinexConverterTest, InfersProtocolAndRejectsMissingFile) {
    EXPECT_EQ(RinexConverter::inferProtocolFromFile(QStringLiteral("/tmp/test.ubx")), GnssProtocol::Ubx);
    EXPECT_EQ(RinexConverter::inferProtocolFromFile(QStringLiteral("/tmp/test.gps")), GnssProtocol::NovatelBinary);
    EXPECT_EQ(RinexConverter::inferProtocolFromFile(QStringLiteral("/tmp/test.sbf")), GnssProtocol::Sbf);

    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const RinexResult res = RinexConverter::convertToRinex(
            dir.filePath(QStringLiteral("missing.ubx")), GnssProtocol::Ubx, QStringLiteral("PT-001"),
            std::nullopt, dir.path());
    EXPECT_FALSE(res.ok);
    EXPECT_FALSE(res.error.isEmpty());
}

//================================================================================
TEST(PointCollectionJobTest, QueuedCompletionWithDeleteLaterAndNestedEventLoopDoesNotCrash) {
    CollectionOptions opts;
    opts.pointName = QStringLiteral("PT-AVG");
    opts.averaging = AveragingMode::Local;
    opts.durationSeconds = 120;
    opts.minDeviationMeters = 0.05;
    opts.stabilityWindowSeconds = 60;
    opts.mapLat = 32.0853;
    opts.mapLon = 34.7818;

    GpsSnapshot gps;
    gps.valid = true;
    gps.lat = 32.0853;
    gps.lon = 34.7818;
    gps.altMsl = 25.0;
    gps.hAccM = 1.2;
    gps.vAccM = 2.4;

    auto* job = new PointCollectionJob(opts, nullptr, gps);
    QString error;
    ASSERT_TRUE(job->start(&error)) << error.toStdString();

    bool completed = false;
    PointRecord received;
    QObject::connect(
            job, &PointCollectionJob::completed, job,
            [&](const PointRecord& record, GnssProtocol) {
                received = record;
                job->deleteLater();
                // Simulate PpkFinishDialog::exec() running a nested event loop that processes DeferredDelete.
                QEventLoop nested;
                QTimer::singleShot(0, &nested, &QEventLoop::quit);
                nested.exec();
                completed = true;
            },
            Qt::QueuedConnection);

    job->onPositionUpdate(32.0853000, 34.7818000, 25.0, gps);
    job->onPositionUpdate(32.0853002, 34.7818000, 25.1, gps);
    job->finishNow();

    QCoreApplication::processEvents();
    ASSERT_TRUE(completed);
    EXPECT_EQ(received.method, PointMethod::LocalAveraging);
    ASSERT_TRUE(received.avgHStdM.has_value());
    ASSERT_TRUE(received.avgVStdM.has_value());
    ASSERT_TRUE(received.hAccM.has_value());
    EXPECT_DOUBLE_EQ(*received.hAccM, 1.2);
    EXPECT_EQ(received.stopReason, StopReason::kManual);
    EXPECT_EQ(received.collectMaxS, 120);
    EXPECT_EQ(received.collectStopBelowM, 0.05);
    EXPECT_EQ(received.collectWindowS, 60);
    EXPECT_EQ(received.collectSamples, 2);
    EXPECT_FALSE(received.ppkEpochs.has_value());
}

//================================================================================
TEST(GnssRfStatusTest, DetectsUbxSpoofingAndJamming) {
    GnssStreamParser parser;
    GnssRfStatus latest;
    parser.setRfStatusHandler([&](const GnssRfStatus& rf) { latest = rf; });

    // UBX-NAV-STATUS (0x01 0x03) with flags2@7 spoofDetState = 2 (bits 4..3 = 0b10 => 0x10).
    std::vector<std::uint8_t> navStatus(16, 0);
    navStatus[7] = 0x10;
    const auto f1 = GnssCmd::ubxFrame(0x01, 0x03, navStatus);
    ASSERT_EQ(parser.feed(f1.data(), f1.size()), 1);
    EXPECT_TRUE(latest.spoofingDetected);
    EXPECT_FALSE(latest.jammingDetected);

    // UBX-MON-HW (0x0A 0x09) with flags@22 jammingState = 3 (bits 3..2 = 0b11 => 0x0C).
    std::vector<std::uint8_t> monHw(60, 0);
    monHw[22] = 0x0C;
    const auto f2 = GnssCmd::ubxFrame(0x0A, 0x09, monHw);
    ASSERT_EQ(parser.feed(f2.data(), f2.size()), 1);
    EXPECT_TRUE(latest.spoofingDetected);
    EXPECT_TRUE(latest.jammingDetected);
}

//================================================================================
TEST(LocalPointAveragerTest, RemovesRecentSamplesWithinSpoofingMargin) {
    LocalPointAverager avg;
    // 10 samples at 0..900 s (100 s apart).
    for (int i = 0; i < 10; ++i) {
        const double lat = (i >= 7) ? 32.0900 : 32.0853;  // last 300 s drifted
        avg.addFix(lat, 34.7818, 25.0, static_cast<double>(i * 100));
    }
    EXPECT_EQ(avg.sampleCount(), 10);

    // Removing the last 300 s drops t=600, 700, 800, 900 (cutoff = 900 - 300 = 600).
    const int removed = avg.removeRecentSamples(300.0);
    EXPECT_EQ(removed, 4);
    EXPECT_EQ(avg.sampleCount(), 6);
    EXPECT_DOUBLE_EQ(avg.lastElapsedSeconds(), 500.0);
    EXPECT_NEAR(avg.meanGeodetic().lat, 32.0853, 1e-6);
}

//================================================================================
TEST(PointCollectionJobTest, AutoContinuePausesTrimsAndResumesAfterSpoofing) {
    CollectionOptions opts;
    opts.pointName = QStringLiteral("PT-SPOOF-AUTO");
    opts.averaging = AveragingMode::Local;
    opts.durationSeconds = 120;
    opts.autoContinueAfterSpoofing = true;
    opts.spoofingMarginSeconds = 1;  // short margin for unit test
    opts.mapLat = 32.0853;
    opts.mapLon = 34.7818;

    GpsSnapshot gps;
    gps.valid = true;
    gps.lat = 32.0853;
    gps.lon = 34.7818;
    gps.altMsl = 25.0;

    PointCollectionJob job(opts, nullptr, gps);
    QString error;
    ASSERT_TRUE(job.start(&error)) << error.toStdString();

    for (int i = 0; i < 6; ++i) {
        job.onPositionUpdate(32.0853, 34.7818, 25.0, gps);
    }
    EXPECT_TRUE(job.isActive());
    EXPECT_FALSE(job.isSpoofingPaused());
    EXPECT_EQ(job.localSampleCount(), 6);

    // Sudden ~1.1 km jump pauses instead of aborting, and trims samples within the margin.
    job.onPositionUpdate(32.0953, 34.7818, 25.0, gps);
    EXPECT_TRUE(job.isActive());
    EXPECT_TRUE(job.isSpoofingPaused());
    EXPECT_EQ(job.localSampleCount(), 0);

    // Fixes arriving while paused are ignored.
    job.onPositionUpdate(32.0853, 34.7818, 25.0, gps);
    EXPECT_EQ(job.localSampleCount(), 0);

    // Wait past the 1 s cooldown so the 1 Hz tick timer auto-resumes.
    QEventLoop loop;
    QTimer::singleShot(2200, &loop, &QEventLoop::quit);
    loop.exec();
    EXPECT_FALSE(job.isSpoofingPaused());

    // Fixes are accepted again after resuming.
    job.onPositionUpdate(32.0853, 34.7818, 25.0, gps);
    EXPECT_EQ(job.localSampleCount(), 1);
    job.cancel();
}

//================================================================================
TEST(PointCollectionJobTest, ManualSpoofingModePausesAndAllowsKeepingData) {
    CollectionOptions opts;
    opts.pointName = QStringLiteral("PT-SPOOF-MANUAL");
    opts.averaging = AveragingMode::Local;
    opts.durationSeconds = 120;
    opts.autoContinueAfterSpoofing = false;
    opts.spoofingMarginSeconds = 0;
    opts.mapLat = 32.0853;
    opts.mapLon = 34.7818;

    GpsSnapshot gps;
    gps.valid = true;
    gps.lat = 32.0853;
    gps.lon = 34.7818;
    gps.altMsl = 25.0;

    PointCollectionJob job(opts, nullptr, gps);
    QString error;
    ASSERT_TRUE(job.start(&error)) << error.toStdString();

    QString pausedReason;
    QObject::connect(&job, &PointCollectionJob::spoofingPaused, [&](const QString& reason) { pausedReason = reason; });
    PointRecord saved;
    bool completed = false;
    QObject::connect(&job, &PointCollectionJob::completed, [&](const PointRecord& record, GnssProtocol) {
        saved = record;
        completed = true;
    });

    for (int i = 0; i < 6; ++i) {
        job.onPositionUpdate(32.0853, 34.7818, 25.0, gps);
    }
    EXPECT_TRUE(pausedReason.isEmpty());

    // Sudden ~1.1 km jump pauses and asks the user instead of discarding.
    job.onPositionUpdate(32.0953, 34.7818, 25.0, gps);
    EXPECT_FALSE(pausedReason.isEmpty());
    EXPECT_TRUE(job.isActive());
    EXPECT_TRUE(job.isSpoofingPaused());
    EXPECT_EQ(job.localSampleCount(), 6);

    // User chooses to keep the collected data.
    job.keepAndFinish(false);
    EXPECT_TRUE(completed);
    EXPECT_FALSE(job.isActive());
    EXPECT_NEAR(saved.lat, 32.0853, 1e-6);
    EXPECT_EQ(saved.collectSamples, 6);
}

namespace {

//================================================================================
void runEventLoop(int milliseconds) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

//================================================================================
// Feeds steady fixes past the stability window; true if averaging ended before the max time.
bool stopsEarlyWithAccuracy(double hAccM) {
    CollectionOptions opts;
    opts.pointName = QStringLiteral("PT-EARLY");
    opts.durationSeconds = 120;
    opts.minDeviationMeters = 0.5;
    opts.stabilityWindowSeconds = 1;
    GpsSnapshot gps;
    gps.valid = true;
    gps.hAccM = hAccM;
    PointCollectionJob job(opts, nullptr, gps);
    if (!job.start()) {
        ADD_FAILURE() << "job did not start";
        return false;
    }
    for (int i = 0; i < 14; ++i) {
        job.onPositionUpdate(32.0853, 34.7818, 25.0, gps);
        runEventLoop(100);
    }
    return !job.isActive();
}

//================================================================================
// Runs PPK against a stand-in Septentrio that, like the real one, ignores commands sent too close together.
QByteArray acceptedPpkCommands(int cancelAfterMs) {
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost, 0)) {
        return "listen failed";
    }
    QByteArray accepted;
    QElapsedTimer sinceLast;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&]() {
        QTcpSocket* client = server.nextPendingConnection();
        client->write("USB1>\r\n$GPGGA,123519,3205.1180,N,03446.9080,E,1,08,0.9,50.0,M,18.0,M,,*7A\r\n");
        QObject::connect(client, &QTcpSocket::readyRead, client, [&, client]() {
            const QByteArray data = client->readAll();
            if (!sinceLast.isValid() || sinceLast.elapsed() > 100) {
                accepted += data.left(data.indexOf('\r') + 1);
            }
            sinceLast.start();
        });
    });
    SerialGpsReader reader;
    GpsConfig cfg;
    cfg.source = GpsConfig::Source::ExternalTcp;
    cfg.networkHost = QStringLiteral("127.0.0.1");
    cfg.networkPort = server.serverPort();
    reader.start(cfg);
    runEventLoop(200);

    CollectionOptions opts;
    opts.pointName = QStringLiteral("PT-PPK");
    opts.averaging = AveragingMode::None;
    opts.collectPpk = true;
    PointCollectionJob job(opts, &reader, GpsSnapshot{});
    QString error;
    if (!job.start(&error)) {
        return error.toUtf8();
    }
    runEventLoop(cancelAfterMs);
    job.cancel();
    runEventLoop(1000);
    reader.stop();
    return accepted;
}

//================================================================================
// Runs on-board averaging against a stand-in u-blox and returns the point saved when survey-in ends
// at 48 m above the ellipsoid.
PointRecord ubloxSurveyInPoint(std::optional<double> undulationM) {
    const EcefCoord ecef = Geo::geodeticToEcef(32.0853, 34.7818, 48.0);
    std::vector<std::uint8_t> svin(40, 0);
    putI32(svin, 12, static_cast<std::int32_t>(std::llround(ecef.x * 100.0)));
    putI32(svin, 16, static_cast<std::int32_t>(std::llround(ecef.y * 100.0)));
    putI32(svin, 20, static_cast<std::int32_t>(std::llround(ecef.z * 100.0)));
    svin[36] = 1;  // valid and no longer active
    const auto frame = GnssCmd::ubxFrame(0x01, 0x3B, svin);
    const QByteArray bytes(reinterpret_cast<const char*>(frame.data()), static_cast<qsizetype>(frame.size()));

    PointRecord saved;
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost, 0)) {
        ADD_FAILURE() << "listen failed";
        return saved;
    }
    QTcpSocket* client = nullptr;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&]() {
        client = server.nextPendingConnection();
        client->write(bytes);
    });
    SerialGpsReader reader;
    GpsConfig cfg;
    cfg.source = GpsConfig::Source::ExternalTcp;
    cfg.networkHost = QStringLiteral("127.0.0.1");
    cfg.networkPort = server.serverPort();
    reader.start(cfg);
    runEventLoop(200);

    CollectionOptions opts;
    opts.averaging = AveragingMode::Device;
    GpsSnapshot gps;
    gps.valid = true;
    gps.altMsl = 31.0;  // the live height, which must not stand in for the averaged one
    gps.undulationM = undulationM;
    gps.gpsType = QStringLiteral("u-blox (UBX)");
    PointCollectionJob job(opts, &reader, gps);
    QObject::connect(&reader, &SerialGpsReader::averagingStatusUpdated, &job,
                     &PointCollectionJob::onDeviceAveragingStatus);
    bool completed = false;
    QObject::connect(&job, &PointCollectionJob::completed, &job, [&](const PointRecord& record, GnssProtocol) {
        saved = record;
        completed = true;
    });
    QString error;
    EXPECT_TRUE(job.start(&error)) << error.toStdString();
    if (client) {
        client->write(bytes);
    }
    runEventLoop(200);
    EXPECT_TRUE(completed);
    reader.stop();
    return saved;
}

}  // namespace

//================================================================================
TEST(PointCollectionJobTest, UbloxSurveyInHeightIsSavedAboveSeaLevel) {
    const PointRecord record = ubloxSurveyInPoint(18.0);
    ASSERT_TRUE(record.alt.has_value());
    EXPECT_NEAR(*record.alt, 30.0, 0.05);
    EXPECT_EQ(record.undulationM, 18.0);
    EXPECT_FALSE(hasEllipsoidalAlt(record));
}

//================================================================================
TEST(PointCollectionJobTest, UbloxSurveyInHeightIsLeftOutWhenItCannotBeConverted) {
    const PointRecord record = ubloxSurveyInPoint(std::nullopt);
    EXPECT_NEAR(record.lat, 32.0853, 1e-6);
    EXPECT_FALSE(record.alt.has_value());
}

//================================================================================
TEST(PointCollectionJobTest, LowSpreadDoesNotStopEarlyWhenReceiverAccuracyIsPoor) {
    EXPECT_FALSE(stopsEarlyWithAccuracy(10.0));
    EXPECT_TRUE(stopsEarlyWithAccuracy(0.02));
}

//================================================================================
TEST(PointCollectionJobTest, SeptentrioPpkCommandsAreSpacedSoNoneAreDropped) {
    const QByteArray sent = acceptedPpkCommands(1200);
    EXPECT_TRUE(sent.contains("setDataInOut,USB1,,+SBF")) << sent.toStdString();
    EXPECT_TRUE(sent.contains("setSBFOutput,Stream10,USB1,rinex,sec1")) << sent.toStdString();
    EXPECT_TRUE(sent.contains("exeSBFOnce,USB1")) << sent.toStdString();
}

//================================================================================
TEST(PointCollectionJobTest, CancellingPpkDropsStartCommandsNotYetSent) {
    const QByteArray sent = acceptedPpkCommands(150);
    EXPECT_FALSE(sent.contains("rinex")) << sent.toStdString();
    EXPECT_TRUE(sent.contains("setSBFOutput,Stream10,USB1,none")) << sent.toStdString();
}

//================================================================================
TEST(PointCollectionJobTest, ProgressShowsAccuracyAndStopReasonIsMaxTime) {
    CollectionOptions opts;
    opts.pointName = QStringLiteral("PT-MAX");
    opts.durationSeconds = 1;
    GpsSnapshot gps;
    gps.valid = true;
    gps.hAccM = 10.45;
    PointCollectionJob job(opts, nullptr, gps);
    QString summary;
    PointRecord received;
    QObject::connect(&job, &PointCollectionJob::progressChanged,
                     [&](const CollectionProgress& p) { summary = p.summary; });
    QObject::connect(&job, &PointCollectionJob::completed,
                     [&](const PointRecord& record, GnssProtocol) { received = record; });
    ASSERT_TRUE(job.start());
    EXPECT_TRUE(summary.contains(QStringLiteral("HAcc 10.45 m ⚠ poor"))) << summary.toStdString();
    runEventLoop(2300);
    EXPECT_FALSE(job.isActive());
    EXPECT_EQ(received.stopReason, StopReason::kMaxTime);
}

//================================================================================
TEST(GnssRawObservationTest, RecognisesOnlyFramesWithObservations) {
    const auto check = [](GnssProtocol protocol, const std::vector<std::uint8_t>& frame) {
        return GnssCmd::isRawObservation(protocol, frame.data(), frame.size());
    };
    std::vector<std::uint8_t> sbf(20, 0);
    sbf[4] = 0xBB;  // 4027 = 0x0FBB, MeasEpoch
    sbf[5] = 0x0F;
    EXPECT_FALSE(check(GnssProtocol::Sbf, sbf));  // no satellites
    sbf[14] = 5;
    EXPECT_TRUE(check(GnssProtocol::Sbf, sbf));
    sbf[4] = 0xA7;  // 4007, PVTGeodetic
    EXPECT_FALSE(check(GnssProtocol::Sbf, sbf));

    std::vector<std::uint8_t> rawx(16, 0);
    EXPECT_FALSE(check(GnssProtocol::Ubx, GnssCmd::ubxFrame(0x02, 0x15, rawx)));
    rawx[11] = 5;
    EXPECT_TRUE(check(GnssProtocol::Ubx, GnssCmd::ubxFrame(0x02, 0x15, rawx)));
    EXPECT_FALSE(check(GnssProtocol::Ubx, GnssCmd::ubxFrame(0x01, 0x07, rawx)));

    std::vector<std::uint8_t> novatel(36, 0);
    novatel[3] = 28;
    novatel[4] = 140;
    EXPECT_FALSE(check(GnssProtocol::NovatelBinary, novatel));
    novatel[28] = 5;
    EXPECT_TRUE(check(GnssProtocol::NovatelBinary, novatel));
    EXPECT_FALSE(check(GnssProtocol::NovatelBinary, {0xAA, 0x44}));
}
