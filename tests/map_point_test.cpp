#include "GeoCoord.h"
#include "MapPoint.h"
#include "MapPointDialog.h"

#include <QDate>
#include <QGuiApplication>
#include <QLayout>
#include <QScreen>
#include <QScrollArea>
#include <QTime>
#include <QTimeZone>

#include <gtest/gtest.h>

namespace {

//================================================================================
GpsSnapshot validGps(double lat, double lon) {
    GpsSnapshot gps;
    gps.valid = true;
    gps.lat = lat;
    gps.lon = lon;
    gps.altMsl = 12.5;
    gps.hAccM = 1.2;
    gps.vAccM = 2.4;
    gps.gpsType = QStringLiteral("u-blox (UBX)");
    gps.satsUsed = 9;
    gps.satsInView = 14;
    gps.hdop = 0.9;
    gps.pdop = 1.6;
    return gps;
}

}  // namespace

//================================================================================
TEST(GeoDistanceTest, ZeroForSamePoint) {
    EXPECT_NEAR(Geo::distanceMeters(32.0853, 34.7818, 32.0853, 34.7818), 0.0, 1e-9);
}

//================================================================================
TEST(GeoDistanceTest, OneThousandthOfLatitudeIsAboutOneHundredElevenMeters) {
    // 0.001 degrees of latitude on R = 6371008.8 m is about 111.195 m.
    EXPECT_NEAR(Geo::distanceMeters(32.0, 34.0, 32.001, 34.0), 111.195, 0.01);
}

//================================================================================
TEST(GeoDistanceTest, IsSymmetric) {
    const double ab = Geo::distanceMeters(32.08, 34.78, 32.09, 34.80);
    const double ba = Geo::distanceMeters(32.09, 34.80, 32.08, 34.78);
    EXPECT_NEAR(ab, ba, 1e-9);
    EXPECT_GT(ab, 0.0);
}

//================================================================================
TEST(ProximityLimitTest, UnknownAccuracyUsesHundredMeters) {
    EXPECT_DOUBLE_EQ(proximityLimitMeters(std::nullopt), 100.0);
}

//================================================================================
TEST(ProximityLimitTest, NonPositiveAccuracyUsesHundredMeters) {
    EXPECT_DOUBLE_EQ(proximityLimitMeters(0.0), 100.0);
    EXPECT_DOUBLE_EQ(proximityLimitMeters(-1.0), 100.0);
}

//================================================================================
TEST(ProximityLimitTest, SmallAccuracyFloorsAtFiveMeters) {
    EXPECT_DOUBLE_EQ(proximityLimitMeters(1.0), 5.0);
}

//================================================================================
TEST(ProximityLimitTest, TwiceAccuracyWhenBetweenFloorAndCap) {
    EXPECT_DOUBLE_EQ(proximityLimitMeters(10.0), 20.0);
}

//================================================================================
TEST(ProximityLimitTest, CapsAtHundredMeters) {
    EXPECT_DOUBLE_EQ(proximityLimitMeters(80.0), 100.0);
    EXPECT_DOUBLE_EQ(proximityLimitMeters(500.0), 100.0);
}

//================================================================================
TEST(MakePointRecordTest, MapMethodLeavesGpsFieldsEmpty) {
    const QDateTime now(QDate(2026, 12, 18), QTime(9, 30, 15), Qt::UTC);
    const PointRecord record = makePointRecord(
            QStringLiteral("  PT-001  "), PointMethod::MapCoordinates, 32.0853, 34.7818,
            validGps(32.0854, 34.7818), now);

    EXPECT_EQ(record.name, QStringLiteral("PT-001"));
    EXPECT_EQ(record.method, PointMethod::MapCoordinates);
    EXPECT_DOUBLE_EQ(record.lat, 32.0853);
    EXPECT_DOUBLE_EQ(record.lon, 34.7818);
    EXPECT_FALSE(record.alt.has_value());
    EXPECT_FALSE(record.gpsLat.has_value());
    EXPECT_FALSE(record.gpsLon.has_value());
    EXPECT_FALSE(record.gpsAlt.has_value());
    EXPECT_FALSE(record.distanceM.has_value());
    EXPECT_FALSE(record.hAccM.has_value());
    EXPECT_FALSE(record.vAccM.has_value());
    EXPECT_TRUE(record.gpsType.isEmpty());
    EXPECT_FALSE(record.satsUsed.has_value());
    EXPECT_FALSE(record.satsInView.has_value());
    EXPECT_FALSE(record.hdop.has_value());
    EXPECT_FALSE(record.pdop.has_value());
}

//================================================================================
TEST(MakePointRecordTest, GpsMethodUsesGpsCoordinatesAndGpsFields) {
    const QDateTime now(QDate(2026, 12, 18), QTime(9, 30, 15), Qt::UTC);
    const PointRecord record = makePointRecord(
            QStringLiteral("PT-002"), PointMethod::GpsCoordinates, 32.0853, 34.7818,
            validGps(32.0850, 34.7810), now);

    EXPECT_EQ(record.method, PointMethod::GpsCoordinates);
    EXPECT_DOUBLE_EQ(record.lat, 32.0850);
    EXPECT_DOUBLE_EQ(record.lon, 34.7810);
    ASSERT_TRUE(record.alt.has_value());
    EXPECT_DOUBLE_EQ(*record.alt, 12.5);
    ASSERT_TRUE(record.gpsLat.has_value());
    EXPECT_DOUBLE_EQ(*record.gpsLat, 32.0850);
    ASSERT_TRUE(record.hAccM.has_value());
    EXPECT_DOUBLE_EQ(*record.hAccM, 1.2);
    EXPECT_EQ(record.gpsType, QStringLiteral("u-blox (UBX)"));
    ASSERT_TRUE(record.satsUsed.has_value());
    EXPECT_EQ(*record.satsUsed, 9);
    ASSERT_TRUE(record.satsInView.has_value());
    EXPECT_EQ(*record.satsInView, 14);
}

//================================================================================
TEST(MakePointRecordTest, GpsMethodWithoutFixFallsBackToMapCoordinates) {
    const QDateTime now(QDate(2026, 12, 18), QTime(9, 30, 15), Qt::UTC);
    const PointRecord record = makePointRecord(
            QStringLiteral("PT-003"), PointMethod::GpsCoordinates, 32.0853, 34.7818, GpsSnapshot{}, now);

    EXPECT_DOUBLE_EQ(record.lat, 32.0853);
    EXPECT_DOUBLE_EQ(record.lon, 34.7818);
    EXPECT_FALSE(record.gpsLat.has_value());
    EXPECT_FALSE(record.distanceM.has_value());
}

//================================================================================
TEST(MakePointRecordTest, TimestampIsIsoUtcEvenWhenGivenLocalTime) {
    const QDateTime local(QDate(2026, 12, 18), QTime(12, 0, 0), QTimeZone(3 * 3600));  // UTC+3
    const PointRecord record = makePointRecord(
            QStringLiteral("PT-004"), PointMethod::MapCoordinates, 32.0, 34.0, GpsSnapshot{}, local);

    EXPECT_EQ(record.timestampUtc, QStringLiteral("2026-12-18T09:00:00Z"));
}

//================================================================================
TEST(MakePointRecordTest, StoresTrimmedProjectName) {
    const QDateTime now(QDate(2026, 12, 18), QTime(9, 30, 15), Qt::UTC);
    const PointRecord record = makePointRecord(
            QStringLiteral("PT-005"), PointMethod::MapCoordinates, 32.0, 34.0, GpsSnapshot{}, now,
            QStringLiteral("  Site Alpha  "));
    EXPECT_EQ(record.project, QStringLiteral("Site Alpha"));
}

//================================================================================
TEST(PointMethodTest, ConvertsToStableStorageStrings) {
    EXPECT_EQ(pointMethodToString(PointMethod::MapCoordinates), QStringLiteral("map"));
    EXPECT_EQ(pointMethodToString(PointMethod::GpsCoordinates), QStringLiteral("gps"));
}

//================================================================================
TEST(CollectionWarningsTest, WarnsAboutPoorAccuracyAndMissingRawData) {
    PointRecord record;
    record.method = PointMethod::LocalAveraging;
    record.hAccM = 1.5;
    EXPECT_TRUE(collectionWarnings(record).isEmpty());

    record.hAccM = 10.45;
    EXPECT_EQ(collectionWarnings(record).size(), 1);

    record.ppkEpochs = 0;
    EXPECT_EQ(collectionWarnings(record).size(), 2);

    record.ppkEpochs = 60;
    record.method = PointMethod::PpkOnly;  // accuracy comes from post-processing
    EXPECT_TRUE(collectionWarnings(record).isEmpty());
}

//================================================================================
TEST(ParseDurationSecondsTest, ParsesPlainNumbersAndUnitSuffixes) {
    EXPECT_EQ(parseDurationSeconds(QStringLiteral("120")), 120);
    EXPECT_EQ(parseDurationSeconds(QStringLiteral("  90s  ")), 90);
    EXPECT_EQ(parseDurationSeconds(QStringLiteral("5m")), 300);
    EXPECT_EQ(parseDurationSeconds(QStringLiteral("2h")), 7200);
    EXPECT_EQ(parseDurationSeconds(QStringLiteral("1.5H")), 5400);
    EXPECT_EQ(parseDurationSeconds(QStringLiteral("2d")), 172800);
    EXPECT_EQ(parseDurationSeconds(QStringLiteral("1d 2h 30m 15s")), 86400 + 7200 + 1800 + 15);
    EXPECT_EQ(parseDurationSeconds(QStringLiteral("1D30M")), 86400 + 1800);
}

//================================================================================
TEST(ParseDurationSecondsTest, ParsesColonSeparatedValues) {
    // Two values = hours:minutes
    EXPECT_EQ(parseDurationSeconds(QStringLiteral("1:30")), 5400);
    EXPECT_EQ(parseDurationSeconds(QStringLiteral("0:05")), 300);
    // Three values = hours:minutes:seconds
    EXPECT_EQ(parseDurationSeconds(QStringLiteral("1:30:15")), 5415);
    EXPECT_EQ(parseDurationSeconds(QStringLiteral("0:02:00")), 120);
    // Four values = days:hours:minutes:seconds
    EXPECT_EQ(parseDurationSeconds(QStringLiteral("1:02:03:04")), 86400 + 7200 + 180 + 4);
}

//================================================================================
TEST(ParseDurationSecondsTest, RejectsInvalidInputs) {
    EXPECT_FALSE(parseDurationSeconds(QStringLiteral("")).has_value());
    EXPECT_FALSE(parseDurationSeconds(QStringLiteral("   ")).has_value());
    EXPECT_FALSE(parseDurationSeconds(QStringLiteral("-10")).has_value());
    EXPECT_FALSE(parseDurationSeconds(QStringLiteral("10x")).has_value());
    EXPECT_FALSE(parseDurationSeconds(QStringLiteral("1:2:3:4:5")).has_value());
    EXPECT_FALSE(parseDurationSeconds(QStringLiteral("1:")).has_value());
    EXPECT_FALSE(parseDurationSeconds(QStringLiteral("1:-30")).has_value());
    EXPECT_FALSE(parseDurationSeconds(QStringLiteral("abc")).has_value());
}

//================================================================================
TEST(MapPointDialogTest, InitialSizeFitsContentWithoutCutoffWhenScreenAllows) {
    MapPointContext ctx;
    ctx.mapLat = 32.1093248;
    ctx.mapLon = 34.8982685;
    ctx.gps = validGps(32.1093196, 34.8982717);
    ctx.gps.altMsl = 29.2;
    ctx.externalProtocol = GnssProtocol::Ubx;
    ctx.suggestedName = QStringLiteral("PT-001");

    MapPointDialog dialog(ctx);
    auto* scroll = dialog.findChild<QScrollArea*>();
    ASSERT_NE(scroll, nullptr);
    ASSERT_NE(scroll->widget(), nullptr);
    EXPECT_EQ(scroll->sizeAdjustPolicy(), QAbstractScrollArea::AdjustToContents);

    const QSize contentHint = scroll->widget()->sizeHint();
    const QSize dialogHint = dialog.sizeHint();
    EXPECT_GE(dialogHint.width(), contentHint.width());
    EXPECT_GE(dialogHint.height(), contentHint.height());

    const QSize avail = QGuiApplication::primaryScreen()
                                ? QGuiApplication::primaryScreen()->availableGeometry().size()
                                : QSize(1920, 1080);

    if (dialogHint.width() <= avail.width()) {
        EXPECT_GE(dialog.width(), dialogHint.width());
    }
    if (dialogHint.height() <= avail.height()) {
        EXPECT_GE(dialog.height(), dialogHint.height());
    }
}
