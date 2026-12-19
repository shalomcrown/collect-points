#include "CorsDownloader.h"
#include "PointDatabase.h"
#include "PpkProcessor.h"

#include <QDateTime>
#include <QTemporaryDir>
#include <QTimeZone>

#include <gtest/gtest.h>

//================================================================================
TEST(PpkProcessorTest, RecognizesRinexObsExtensions) {
    EXPECT_TRUE(PpkProcessor::isRinexObsFile(QStringLiteral("/tmp/rover.obs")));
    EXPECT_TRUE(PpkProcessor::isRinexObsFile(QStringLiteral("/tmp/rover.rnx")));
    EXPECT_TRUE(PpkProcessor::isRinexObsFile(QStringLiteral("/tmp/zimm123a.26o")));
    EXPECT_FALSE(PpkProcessor::isRinexObsFile(QStringLiteral("/tmp/rover.ubx")));
    EXPECT_FALSE(PpkProcessor::isRinexObsFile(QStringLiteral("/tmp/rover.sbf")));
    EXPECT_FALSE(PpkProcessor::isRinexObsFile(QStringLiteral("/tmp/brdc1230.26n")));
}

//================================================================================
TEST(PpkProcessorTest, ParsesRtklibLlhPosOutputAndComputesBaseline) {
    const QString pos = QStringLiteral(
            "% program   : RTKLIB ver.2.4.3 b34k\n"
            "% ref pos   :   32.000000000   34.750000000    50.0000\n"
            "%  GPST                  latitude(deg) longitude(deg)  height(m)   Q  ns   sdn(m)   sde(m)   sdu(m)  sdne(m)  sdeu(m)  sdun(m) age(s)  ratio\n"
            "2026/12/19 10:00:00.000   32.010000000   34.750000000    52.1000   2  12   0.0800   0.0600   0.1500   0.0000   0.0000   0.0000   0.00    1.5\n"
            "2026/12/19 10:01:00.000   32.010000100   34.750000200    52.1234   1  14   0.0030   0.0040   0.0090   0.0000   0.0000   0.0000   0.00   42.7\n");

    const PpkPointResult r = PpkProcessor::parsePosContent(pos);
    ASSERT_TRUE(r.ok);
    EXPECT_EQ(r.qualityCode, 1);
    EXPECT_EQ(r.quality, QStringLiteral("FIX"));
    EXPECT_NEAR(r.lat, 32.0100001, 1e-7);
    EXPECT_NEAR(r.lon, 34.7500002, 1e-7);
    EXPECT_NEAR(r.altEllipsoidalM, 52.1234, 1e-4);
    EXPECT_NEAR(r.hStdM, 0.005, 1e-6);  // hypot(0.003, 0.004)
    EXPECT_NEAR(r.vStdM, 0.009, 1e-6);
    EXPECT_NEAR(r.arRatio, 42.7, 1e-3);
    EXPECT_EQ(r.fixedEpochs, 1);
    EXPECT_EQ(r.totalEpochs, 2);
    ASSERT_TRUE(r.baselineKm.has_value());
    EXPECT_NEAR(*r.baselineKm, 1.112, 0.05);  // ~0.01 deg lat ≈ 1.11 km
}

//================================================================================
TEST(CorsDownloaderTest, ListsPublicProvidersAndStubbedCustom) {
    const auto list = CorsDownloader::providers();
    ASSERT_GE(list.size(), 4u);
    bool hasNoaa = false;
    bool hasCustomStub = false;
    for (const CorsProvider& p : list) {
        if (p.id == QStringLiteral("noaa") && !p.stubbed) hasNoaa = true;
        if (p.id == QStringLiteral("custom") && p.stubbed) hasCustomStub = true;
    }
    EXPECT_TRUE(hasNoaa);
    EXPECT_TRUE(hasCustomStub);
}

//================================================================================
TEST(CorsDownloaderTest, BuildsHourlyObsAndDailyNavUrls) {
    const QDateTime t0(QDate(2026, 6, 15), QTime(10, 45, 0), QTimeZone::utc());
    const QDateTime t1(QDate(2026, 6, 15), QTime(11, 15, 0), QTimeZone::utc());

    const QList<QUrl> noaaObs = CorsDownloader::buildObsUrls(QStringLiteral("noaa"), QStringLiteral("ZNY1"), t0, t1);
    ASSERT_EQ(noaaObs.size(), 2);
    EXPECT_TRUE(noaaObs[0].toString().contains(QStringLiteral("/2026/166/zny1/zny1166k.26o.gz")));
    EXPECT_TRUE(noaaObs[1].toString().contains(QStringLiteral("/2026/166/zny1/zny1166l.26o.gz")));

    const QList<QUrl> noaaNav = CorsDownloader::buildNavUrls(QStringLiteral("noaa"), t0, t1);
    ASSERT_EQ(noaaNav.size(), 1);
    EXPECT_TRUE(noaaNav[0].toString().contains(QStringLiteral("/2026/166/brdc1660.26n.gz")));

    const QList<QUrl> esObs =
            CorsDownloader::buildObsUrls(QStringLiteral("earthscope"), QStringLiteral("P222"), t0, t1);
    ASSERT_EQ(esObs.size(), 1);
    EXPECT_TRUE(esObs[0].toString().contains(QStringLiteral("data.unavco.org/archive/gnss/rinex/obs/2026/166/p2221660.26o.gz")));
}

//================================================================================
TEST(CorsDownloaderTest, CustomProviderReturnsStubbedError) {
    CorsDownloader dl;
    bool called = false;
    CorsDownloadResult res;
    QObject::connect(&dl, &CorsDownloader::finished, [&](const CorsDownloadResult& r) {
        called = true;
        res = r;
    });

    CorsDownloadRequest req;
    req.providerId = QStringLiteral("custom");
    req.customUrl = QStringLiteral("https://example.com/rinex");
    req.customApiKey = QStringLiteral("secret");
    dl.start(req);

    ASSERT_TRUE(called);
    EXPECT_FALSE(res.ok);
    EXPECT_TRUE(res.error.contains(QStringLiteral("not yet implemented"), Qt::CaseInsensitive));
}

//================================================================================
TEST(PpkDatabaseTest, UpdatesPpkResultAndExportsToCsv) {
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());

    PointDatabase db;
    ASSERT_TRUE(db.open(tmp.filePath(QStringLiteral("points.db"))));

    PointRecord rec;
    rec.project = QStringLiteral("SurveyA");
    rec.name = QStringLiteral("BM1");
    rec.timestampUtc = QStringLiteral("2026-12-19T10:00:00Z");
    rec.method = PointMethod::PpkOnly;
    rec.lat = 32.01;
    rec.lon = 34.75;
    rec.ppkFile = QStringLiteral("/tmp/bm1.ubx");

    const auto id = db.insert(rec);
    ASSERT_TRUE(id.has_value());

    rec.id = *id;
    rec.ppkLat = 32.01000012;
    rec.ppkLon = 34.75000034;
    rec.ppkAlt = 52.123;
    rec.ppkQuality = QStringLiteral("FIX");
    rec.ppkHStdM = 0.0045;
    rec.ppkVStdM = 0.0091;
    rec.ppkArRatio = 38.4;
    rec.ppkBaselineKm = 4.25;
    rec.ppkBaseName = QStringLiteral("NOAA:ZNY1");

    ASSERT_TRUE(db.updatePpkResult(rec));

    const QList<PointRecord> loaded = db.list(QStringLiteral("SurveyA"));
    ASSERT_EQ(loaded.size(), 1);
    EXPECT_EQ(loaded[0].ppkQuality, QStringLiteral("FIX"));
    ASSERT_TRUE(loaded[0].ppkLat.has_value());
    EXPECT_NEAR(*loaded[0].ppkLat, 32.01000012, 1e-8);
    EXPECT_EQ(loaded[0].ppkBaseName, QStringLiteral("NOAA:ZNY1"));

    const QString csv = PointDatabase::toCsv(loaded);
    EXPECT_TRUE(csv.contains(QStringLiteral("ppk_quality")));
    EXPECT_TRUE(csv.contains(QStringLiteral("FIX")));
    EXPECT_TRUE(csv.contains(QStringLiteral("NOAA:ZNY1")));
}
