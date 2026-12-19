#include "CorsDownloader.h"
#include "HatanakaDecoder.h"
#include "PointDatabase.h"
#include "PpkProcessor.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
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

    // NOAA: one daily 30 s RINEX 2 file per UTC date (verified layout: rinex/YYYY/DDD/ssss/ssssDDD0.YYo.gz).
    const QList<QUrl> noaaObs = CorsDownloader::buildObsUrls(QStringLiteral("noaa"), QStringLiteral("ZNY1"), t0, t1);
    ASSERT_EQ(noaaObs.size(), 1);
    EXPECT_EQ(noaaObs[0].toString(),
              QStringLiteral("https://noaa-cors-pds.s3.amazonaws.com/rinex/2026/166/zny1/zny11660.26o.gz"));

    // IGS merged daily broadcast nav (verified layout), used for every provider.
    const QList<QUrl> nav = CorsDownloader::buildNavUrls(QStringLiteral("noaa"), t0, t1);
    ASSERT_EQ(nav.size(), 1);
    EXPECT_EQ(nav[0].toString(),
              QStringLiteral("https://igs.bkg.bund.de/root_ftp/IGS/BRDC/2026/166/BRDC00IGS_R_20261660000_01D_MN.rnx.gz"));
}

//================================================================================
TEST(CorsDownloaderTest, BkgBuildsDailyHatanakaRinex2Url) {
    const QDateTime t0(QDate(2026, 6, 15), QTime(10, 45, 0), QTimeZone::utc());
    const QList<QUrl> bkg = CorsDownloader::buildObsUrls(QStringLiteral("bkg"), QStringLiteral("ZIMM"), t0, t0);
    ASSERT_EQ(bkg.size(), 1);
    EXPECT_EQ(bkg[0].toString(),
              QStringLiteral("https://igs.bkg.bund.de/root_ftp/IGS/obs/2026/166/zimm1660.26d.gz"));
}

//================================================================================
TEST(CorsDownloaderTest, EarthScopeAndGaReturnNoObsUrls) {
    const QDateTime t0(QDate(2026, 6, 15), QTime(10, 45, 0), QTimeZone::utc());
    EXPECT_TRUE(CorsDownloader::buildObsUrls(QStringLiteral("earthscope"), QStringLiteral("P222"), t0, t0).isEmpty());
    EXPECT_TRUE(CorsDownloader::buildObsUrls(QStringLiteral("ga"), QStringLiteral("SYDN"), t0, t0).isEmpty());
}

//================================================================================
TEST(HatanakaDecoderTest, RecognizesCompressedNamesAndRestoresRinexNames) {
    EXPECT_TRUE(HatanakaDecoder::isCompressedObsFile(QStringLiteral("/tmp/zimm3500.25d")));
    EXPECT_TRUE(HatanakaDecoder::isCompressedObsFile(QStringLiteral("/tmp/ZIMM00CHE_R_20253500000_01D_30S_GO.crx")));
    EXPECT_FALSE(HatanakaDecoder::isCompressedObsFile(QStringLiteral("/tmp/zimm3500.25o")));
    EXPECT_FALSE(HatanakaDecoder::isCompressedObsFile(QStringLiteral("/tmp/rover.ubx")));

    EXPECT_EQ(QFileInfo(HatanakaDecoder::restoredPathFor(QStringLiteral("/tmp/zimm3500.25d"))).fileName(),
              QStringLiteral("zimm3500.25o"));
    EXPECT_EQ(QFileInfo(HatanakaDecoder::restoredPathFor(QStringLiteral("/tmp/ZIMM00CHE_R_20253500000_01D_30S_GO.crx")))
                      .fileName(),
              QStringLiteral("ZIMM00CHE_R_20253500000_01D_30S_GO.rnx"));
}

//================================================================================
TEST(HatanakaDecoderTest, DecodesCrinexSampleToMatchReferenceRinex) {
    const QString dataDir = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir().filePath(QStringLiteral("data/hatanaka"));
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    const QString outPath = tmp.filePath(QStringLiteral("sample.rnx"));

    QString error;
    ASSERT_TRUE(HatanakaDecoder::decompressFile(dataDir + QStringLiteral("/sample.crx"), outPath, &error))
            << error.toStdString();

    QFile decoded(outPath);
    QFile expected(dataDir + QStringLiteral("/sample.rnx"));
    ASSERT_TRUE(decoded.open(QIODevice::ReadOnly));
    ASSERT_TRUE(expected.open(QIODevice::ReadOnly));
    EXPECT_EQ(decoded.readAll(), expected.readAll());
}

//================================================================================
TEST(HatanakaDecoderTest, GarbageInputFailsAndLeavesNoOutput) {
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    const QString inPath = tmp.filePath(QStringLiteral("bad.crx"));
    const QString outPath = tmp.filePath(QStringLiteral("bad.rnx"));
    QFile in(inPath);
    ASSERT_TRUE(in.open(QIODevice::WriteOnly));
    in.write("this is not a compact rinex file\n");
    in.close();

    QString error;
    EXPECT_FALSE(HatanakaDecoder::decompressFile(inPath, outPath, &error));
    EXPECT_FALSE(error.isEmpty());
    EXPECT_FALSE(QFileInfo::exists(outPath));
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

//================================================================================
TEST(CorsStationCatalogTest, BuiltInStationsCoverAllPublicProviders) {
    EXPECT_FALSE(CorsDownloader::builtInStations(QStringLiteral("bkg")).isEmpty());
    EXPECT_FALSE(CorsDownloader::builtInStations(QStringLiteral("noaa")).isEmpty());
    EXPECT_FALSE(CorsDownloader::builtInStations(QStringLiteral("earthscope")).isEmpty());
    EXPECT_FALSE(CorsDownloader::builtInStations(QStringLiteral("ga")).isEmpty());
}

//================================================================================
TEST(CorsStationCatalogTest, ParsesIgsNetworkCsv) {
    const QByteArray csv =
            "Site Name,City,Country,Latitude,Longitude\n"
            "RAMO00ISR,Mitzpe Ramon,Israel,30.5976,34.7631\n"
            "ZIMM00CHE,Zimmerwald,Switzerland,46.8771,7.4653\n"
            "BAD,NoCoords,Nowhere,notanumber,0.0\n";

    const QList<CorsStation> stations = CorsDownloader::parseIgsNetworkCsv(csv, QStringLiteral("bkg"));
    ASSERT_EQ(stations.size(), 2);
    EXPECT_EQ(stations[0].id, QStringLiteral("ramo"));
    EXPECT_EQ(stations[0].name, QStringLiteral("Mitzpe Ramon"));
    EXPECT_EQ(stations[0].country, QStringLiteral("Israel"));
    EXPECT_NEAR(stations[0].lat, 30.5976, 1e-4);
    EXPECT_EQ(stations[1].id, QStringLiteral("zimm"));
}
