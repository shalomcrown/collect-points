#include "PointDatabase.h"

#include <QDir>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStringList>
#include <QTemporaryDir>
#include <QUuid>

#include <gtest/gtest.h>

namespace {

//================================================================================
PointRecord sampleRecord(const QString& name, const QString& timestampUtc) {
    PointRecord record;
    record.name = name;
    record.timestampUtc = timestampUtc;
    record.method = PointMethod::MapCoordinates;
    record.lat = 32.0853;
    record.lon = 34.7818;
    return record;
}

//================================================================================
QStringList csvLines(const QString& csv) {
    QStringList lines = csv.split(QStringLiteral("\r\n"));
    lines.removeAll(QString());
    return lines;
}

}  // namespace

//================================================================================
TEST(PointDatabaseTest, OpenCreatesEmptyDatabase) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    PointDatabase db;
    QString error;
    ASSERT_TRUE(db.open(dir.filePath(QStringLiteral("points.db")), &error)) << error.toStdString();
    EXPECT_TRUE(db.isOpen());
    EXPECT_EQ(db.count(), 0);
    EXPECT_TRUE(db.list().isEmpty());
}

//================================================================================
TEST(PointDatabaseTest, OpenCreatesMissingDirectories) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    PointDatabase db;
    ASSERT_TRUE(db.open(dir.filePath(QStringLiteral("nested/deeper/points.db"))));
    EXPECT_TRUE(db.isOpen());
}

//================================================================================
TEST(PointDatabaseTest, InsertReturnsIdAndCounts) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    PointDatabase db;
    ASSERT_TRUE(db.open(dir.filePath(QStringLiteral("points.db"))));

    QString error;
    const auto id = db.insert(sampleRecord(QStringLiteral("PT-001"), QStringLiteral("2026-12-18T09:00:00Z")), &error);
    ASSERT_TRUE(id.has_value()) << error.toStdString();
    EXPECT_GT(*id, 0);
    EXPECT_EQ(db.count(), 1);
}

//================================================================================
TEST(PointDatabaseTest, ListReturnsNewestFirst) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    PointDatabase db;
    ASSERT_TRUE(db.open(dir.filePath(QStringLiteral("points.db"))));

    db.insert(sampleRecord(QStringLiteral("older"), QStringLiteral("2026-12-18T09:00:00Z")));
    db.insert(sampleRecord(QStringLiteral("newest"), QStringLiteral("2026-12-18T11:00:00Z")));
    db.insert(sampleRecord(QStringLiteral("middle"), QStringLiteral("2026-12-18T10:00:00Z")));

    const QList<PointRecord> records = db.list();
    ASSERT_EQ(records.size(), 3);
    EXPECT_EQ(records[0].name, QStringLiteral("newest"));
    EXPECT_EQ(records[1].name, QStringLiteral("middle"));
    EXPECT_EQ(records[2].name, QStringLiteral("older"));
}

//================================================================================
TEST(PointDatabaseTest, RoundTripsAllFieldsIncludingUnknownValues) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    PointDatabase db;
    ASSERT_TRUE(db.open(dir.filePath(QStringLiteral("points.db"))));

    PointRecord written = sampleRecord(QStringLiteral("PT-GPS"), QStringLiteral("2026-12-18T09:00:00Z"));
    written.method = PointMethod::GpsCoordinates;
    written.alt = 12.5;
    written.gpsLat = 32.0853;
    written.gpsLon = 34.7818;
    written.gpsAlt = 12.5;
    written.distanceM = 0.0;
    written.hAccM = 1.25;
    written.vAccM = 2.5;
    written.gpsType = QStringLiteral("NMEA");
    written.satsUsed = 7;
    written.satsInView = 12;
    written.hdop = 1.1;
    written.pdop = 1.9;
    written.avgHStdM = 0.042;
    written.avgVStdM = 0.089;
    written.collectMaxS = 120;
    written.collectStopBelowM = 0.05;
    written.collectWindowS = 60;
    written.collectElapsedS = 58;
    written.collectSamples = 59;
    written.stopReason = StopReason::kManual;
    written.ppkEpochs = 0;
    written.undulationM = 17.9;
    ASSERT_TRUE(db.insert(written).has_value());

    PointRecord unknown = sampleRecord(QStringLiteral("PT-NONE"), QStringLiteral("2026-12-18T08:00:00Z"));
    ASSERT_TRUE(db.insert(unknown).has_value());

    const QList<PointRecord> records = db.list();
    ASSERT_EQ(records.size(), 2);

    const PointRecord& back = records[0];
    EXPECT_EQ(back.name, QStringLiteral("PT-GPS"));
    EXPECT_EQ(back.method, PointMethod::GpsCoordinates);
    EXPECT_DOUBLE_EQ(back.lat, 32.0853);
    ASSERT_TRUE(back.alt.has_value());
    EXPECT_DOUBLE_EQ(*back.alt, 12.5);
    EXPECT_DOUBLE_EQ(*back.hAccM, 1.25);
    EXPECT_EQ(back.gpsType, QStringLiteral("NMEA"));
    EXPECT_EQ(*back.satsUsed, 7);
    EXPECT_EQ(*back.satsInView, 12);
    EXPECT_DOUBLE_EQ(*back.hdop, 1.1);
    EXPECT_DOUBLE_EQ(*back.pdop, 1.9);
    ASSERT_TRUE(back.avgHStdM.has_value());
    EXPECT_DOUBLE_EQ(*back.avgHStdM, 0.042);
    ASSERT_TRUE(back.avgVStdM.has_value());
    EXPECT_DOUBLE_EQ(*back.avgVStdM, 0.089);
    EXPECT_EQ(back.collectMaxS, 120);
    EXPECT_EQ(back.collectStopBelowM, 0.05);
    EXPECT_EQ(back.collectWindowS, 60);
    EXPECT_EQ(back.collectElapsedS, 58);
    EXPECT_EQ(back.collectSamples, 59);
    EXPECT_EQ(back.stopReason, StopReason::kManual);
    EXPECT_EQ(back.ppkEpochs, 0);
    EXPECT_EQ(back.undulationM, 17.9);

    const PointRecord& none = records[1];
    EXPECT_FALSE(none.alt.has_value());
    EXPECT_FALSE(none.gpsLat.has_value());
    EXPECT_FALSE(none.hAccM.has_value());
    EXPECT_FALSE(none.satsUsed.has_value());
    EXPECT_FALSE(none.hdop.has_value());
    EXPECT_FALSE(none.avgHStdM.has_value());
    EXPECT_FALSE(none.avgVStdM.has_value());
    EXPECT_FALSE(none.collectMaxS.has_value());
    EXPECT_TRUE(none.stopReason.isEmpty());
    EXPECT_FALSE(none.ppkEpochs.has_value());
    EXPECT_EQ(none.method, PointMethod::MapCoordinates);
}

//================================================================================
TEST(PointDatabaseTest, RemoveDeletesOnlyTheGivenPoint) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    PointDatabase db;
    ASSERT_TRUE(db.open(dir.filePath(QStringLiteral("points.db"))));

    const auto keep = db.insert(sampleRecord(QStringLiteral("keep"), QStringLiteral("2026-12-18T09:00:00Z")));
    const auto drop = db.insert(sampleRecord(QStringLiteral("drop"), QStringLiteral("2026-12-18T10:00:00Z")));
    ASSERT_TRUE(keep.has_value());
    ASSERT_TRUE(drop.has_value());

    EXPECT_TRUE(db.remove(*drop));
    EXPECT_EQ(db.count(), 1);
    ASSERT_EQ(db.list().size(), 1);
    EXPECT_EQ(db.list().first().name, QStringLiteral("keep"));
}

//================================================================================
TEST(PointDatabaseTest, RemoveUnknownIdReturnsFalse) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    PointDatabase db;
    ASSERT_TRUE(db.open(dir.filePath(QStringLiteral("points.db"))));
    EXPECT_FALSE(db.remove(9999));
}

//================================================================================
TEST(PointDatabaseTest, DataPersistsAcrossReopen) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("points.db"));
    {
        PointDatabase db;
        ASSERT_TRUE(db.open(path));
        ASSERT_TRUE(db.insert(sampleRecord(QStringLiteral("PT-001"), QStringLiteral("2026-12-18T09:00:00Z"))).has_value());
    }
    PointDatabase reopened;
    ASSERT_TRUE(reopened.open(path));
    ASSERT_EQ(reopened.count(), 1);
    EXPECT_EQ(reopened.list().first().name, QStringLiteral("PT-001"));
}

//================================================================================
TEST(PointDatabaseTest, ProjectsAndFiltering) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    PointDatabase db;
    ASSERT_TRUE(db.open(dir.filePath(QStringLiteral("points.db"))));

    PointRecord p1 = sampleRecord(QStringLiteral("A1"), QStringLiteral("2026-12-18T09:00:00Z"));
    p1.project = QStringLiteral("Beta");
    PointRecord p2 = sampleRecord(QStringLiteral("A2"), QStringLiteral("2026-12-18T10:00:00Z"));
    p2.project = QStringLiteral("Alpha");
    PointRecord p3 = sampleRecord(QStringLiteral("A3"), QStringLiteral("2026-12-18T11:00:00Z"));
    p3.project = QStringLiteral("Alpha");
    PointRecord p4 = sampleRecord(QStringLiteral("A4"), QStringLiteral("2026-12-18T12:00:00Z"));

    ASSERT_TRUE(db.insert(p1).has_value());
    ASSERT_TRUE(db.insert(p2).has_value());
    ASSERT_TRUE(db.insert(p3).has_value());
    ASSERT_TRUE(db.insert(p4).has_value());

    EXPECT_EQ(db.projects(), (QStringList{QStringLiteral("Alpha"), QStringLiteral("Beta")}));
    EXPECT_EQ(db.count(), 4);
    EXPECT_EQ(db.count(QStringLiteral("Alpha")), 2);
    EXPECT_EQ(db.count(QStringLiteral("Beta")), 1);
    EXPECT_EQ(db.list(QStringLiteral("Alpha")).size(), 2);
    EXPECT_EQ(db.list().size(), 4);
}

//================================================================================
TEST(PointDatabaseTest, RemoveProjectDeletesOnlyThatProjectsPoints) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    PointDatabase db;
    ASSERT_TRUE(db.open(dir.filePath(QStringLiteral("points.db"))));

    PointRecord a1 = sampleRecord(QStringLiteral("A1"), QStringLiteral("2026-12-18T09:00:00Z"));
    a1.project = QStringLiteral("Alpha");
    PointRecord a2 = sampleRecord(QStringLiteral("A2"), QStringLiteral("2026-12-18T10:00:00Z"));
    a2.project = QStringLiteral("Alpha");
    PointRecord b1 = sampleRecord(QStringLiteral("B1"), QStringLiteral("2026-12-18T11:00:00Z"));
    b1.project = QStringLiteral("Beta");
    PointRecord none = sampleRecord(QStringLiteral("N1"), QStringLiteral("2026-12-18T12:00:00Z"));

    ASSERT_TRUE(db.insert(a1).has_value());
    ASSERT_TRUE(db.insert(a2).has_value());
    ASSERT_TRUE(db.insert(b1).has_value());
    ASSERT_TRUE(db.insert(none).has_value());

    EXPECT_EQ(db.removeProject(QString()), 0);
    EXPECT_EQ(db.count(), 4);

    EXPECT_EQ(db.removeProject(QStringLiteral("Alpha")), 2);
    EXPECT_EQ(db.count(), 2);
    EXPECT_EQ(db.count(QStringLiteral("Alpha")), 0);
    EXPECT_EQ(db.projects(), QStringList{QStringLiteral("Beta")});
}

//================================================================================
TEST(PointDatabaseTest, MigratesV1DatabaseToAddProjectColumn) {
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("legacy.db"));
    const QString conn = QUuid::createUuid().toString();
    {
        QSqlDatabase raw = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
        raw.setDatabaseName(path);
        ASSERT_TRUE(raw.open());
        QSqlQuery q(raw);
        ASSERT_TRUE(q.exec(QStringLiteral(
                "CREATE TABLE points ("
                " id INTEGER PRIMARY KEY AUTOINCREMENT,"
                " name TEXT NOT NULL,"
                " timestamp_utc TEXT NOT NULL,"
                " method TEXT NOT NULL,"
                " lat REAL NOT NULL,"
                " lon REAL NOT NULL,"
                " alt REAL, gps_lat REAL, gps_lon REAL, gps_alt REAL, distance_m REAL,"
                " h_acc_m REAL, v_acc_m REAL, gps_type TEXT, sats_used INTEGER, sats_in_view INTEGER,"
                " hdop REAL, pdop REAL)")));
        ASSERT_TRUE(q.exec(QStringLiteral(
                "INSERT INTO points (name, timestamp_utc, method, lat, lon, alt) "
                "VALUES ('OLD-1', '2026-12-18T08:00:00Z', 'gps', 32.0, 34.0, 42.5)")));
        ASSERT_TRUE(q.exec(QStringLiteral("PRAGMA user_version = 1")));
        raw.close();
    }
    QSqlDatabase::removeDatabase(conn);

    PointDatabase db;
    QString error;
    ASSERT_TRUE(db.open(path, &error)) << error.toStdString();
    const QList<PointRecord> rows = db.list();
    ASSERT_EQ(rows.size(), 1);
    EXPECT_EQ(rows[0].name, QStringLiteral("OLD-1"));
    EXPECT_TRUE(rows[0].project.isEmpty());
    EXPECT_FALSE(rows[0].avgHStdM.has_value());
    EXPECT_FALSE(rows[0].avgVStdM.has_value());
    EXPECT_FALSE(rows[0].collectMaxS.has_value());
    EXPECT_FALSE(rows[0].ppkEpochs.has_value());
    EXPECT_FALSE(rows[0].undulationM.has_value());
    ASSERT_TRUE(rows[0].alt.has_value());
    EXPECT_DOUBLE_EQ(*rows[0].alt, 42.5);
}

//================================================================================
TEST(PointDatabaseCsvTest, EmptyExportHasOnlyHeaderWithCrlf) {
    const QString csv = PointDatabase::toCsv({});
    EXPECT_TRUE(csv.startsWith(QStringLiteral("id,project,name,timestamp_utc,method,lat,lon,alt,")));
    EXPECT_TRUE(csv.endsWith(QStringLiteral("\r\n")));
    EXPECT_EQ(csvLines(csv).size(), 1);
}

//================================================================================
TEST(PointDatabaseCsvTest, ShowsWhichHeightsAreEllipsoidal) {
    PointRecord record = sampleRecord(QStringLiteral("PT-001"), QStringLiteral("2026-12-18T09:00:00Z"));
    record.method = PointMethod::DeviceAveraging;
    record.gpsType = QStringLiteral("u-blox (UBX)");
    const auto lastCells = [](const PointRecord& r) {
        return csvLines(PointDatabase::toCsv({r}))[1].split(QLatin1Char(',')).mid(38).join(QLatin1Char(','));
    };
    EXPECT_FALSE(hasEllipsoidalAlt(record));
    EXPECT_EQ(lastCells(record), QStringLiteral(","));
    record.alt = 48.0;
    EXPECT_TRUE(hasEllipsoidalAlt(record));
    EXPECT_EQ(lastCells(record), QStringLiteral(",ellipsoidal"));
    record.undulationM = 18.0;
    EXPECT_FALSE(hasEllipsoidalAlt(record));
    EXPECT_EQ(lastCells(record), QStringLiteral("18.000,msl"));

    // Older non-u-blox points without a saved undulation still have an MSL height.
    PointRecord legacy = sampleRecord(QStringLiteral("PT-002"), QStringLiteral("2026-12-29T18:52:01Z"));
    legacy.method = PointMethod::LocalAveraging;
    legacy.gpsType = QStringLiteral("Septentrio (SBF)");
    legacy.alt = 27.46;
    EXPECT_FALSE(hasEllipsoidalAlt(legacy));
    EXPECT_EQ(lastCells(legacy), QStringLiteral(",msl"));
}

//================================================================================
TEST(PointDatabaseTest, RemoteEditWithoutUndulationKeepsTheKnownOne) {
    QTemporaryDir dir;
    PointDatabase db;
    ASSERT_TRUE(db.open(dir.filePath(QStringLiteral("points.db"))));
    const QString uid = QStringLiteral("ann");
    const QString id(32, QLatin1Char('a'));
    PointRecord record = sampleRecord(QStringLiteral("PT-001"), QStringLiteral("2026-12-18T09:00:00Z"));
    record.undulationM = 18.0;
    ASSERT_TRUE(db.applyRemotePoint(uid, id, record));
    record.undulationM.reset();
    record.name = QStringLiteral("renamed");
    ASSERT_TRUE(db.applyRemotePoint(uid, id, record));
    ASSERT_EQ(db.list().size(), 1);
    EXPECT_EQ(db.list()[0].name, QStringLiteral("renamed"));
    EXPECT_EQ(db.list()[0].undulationM, 18.0);
}

//================================================================================
TEST(PointDatabaseCsvTest, RowUsesFixedPrecisionAndEmptyCellsForUnknown) {
    PointRecord record = sampleRecord(QStringLiteral("PT-001"), QStringLiteral("2026-12-18T09:00:00Z"));
    record.id = 7;
    record.project = QStringLiteral("Site A");
    record.alt = 45.25;
    record.hAccM = 1.5;
    record.collectElapsedS = 58;
    record.stopReason = StopReason::kManual;

    const QStringList lines = csvLines(PointDatabase::toCsv({record}));
    ASSERT_EQ(lines.size(), 2);
    const QStringList cells = lines[1].split(QLatin1Char(','));
    ASSERT_EQ(cells.size(), 40);
    EXPECT_EQ(lines[0].split(QLatin1Char(',')).size(), 40);
    EXPECT_EQ(cells[34], QStringLiteral("58"));      // collect_elapsed_s
    EXPECT_EQ(cells[36], QStringLiteral("manual"));  // stop_reason
    EXPECT_EQ(cells[0], QStringLiteral("7"));
    EXPECT_EQ(cells[1], QStringLiteral("Site A"));
    EXPECT_EQ(cells[2], QStringLiteral("PT-001"));
    EXPECT_EQ(cells[4], QStringLiteral("map"));
    EXPECT_EQ(cells[5], QStringLiteral("32.085300000"));
    EXPECT_EQ(cells[6], QStringLiteral("34.781800000"));
    EXPECT_EQ(cells[7], QStringLiteral("45.25"));   // alt
    EXPECT_EQ(cells[12], QStringLiteral("1.50"));   // h acc
    EXPECT_EQ(cells[15], QStringLiteral(""));       // sats used unknown
    EXPECT_EQ(cells[19], QStringLiteral(""));       // avg_h_std_m blank when not averaging
    EXPECT_EQ(cells[20], QStringLiteral(""));       // avg_v_std_m blank when not averaging
    EXPECT_EQ(cells[21], QStringLiteral(""));       // ppk_file empty
}

//================================================================================
TEST(PointDatabaseCsvTest, QuotesNamesWithCommasQuotesAndNewlines) {
    PointRecord record = sampleRecord(QStringLiteral("Pt, \"A\"\nB"), QStringLiteral("2026-12-18T09:00:00Z"));
    const QString csv = PointDatabase::toCsv({record});

    EXPECT_TRUE(csv.contains(QStringLiteral("\"Pt, \"\"A\"\"\nB\"")));
    EXPECT_TRUE(csv.endsWith(QStringLiteral("\r\n")));
}

//================================================================================
TEST(PointDatabaseCsvTest, PlainNamesAreNotQuoted) {
    const QString csv = PointDatabase::toCsv({sampleRecord(QStringLiteral("PT-009"), QStringLiteral("2026-12-18T09:00:00Z"))});
    EXPECT_TRUE(csv.contains(QStringLiteral(",PT-009,")));
    EXPECT_FALSE(csv.contains(QStringLiteral("\"PT-009\"")));
}
