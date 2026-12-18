#include "PointDatabase.h"

#include <QDir>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QStringList>
#include <QUuid>
#include <QVariant>

namespace {

constexpr int kSchemaVersion = 4;

const QString kColumns = QStringLiteral(
        "id, project, name, timestamp_utc, method, lat, lon, alt, gps_lat, gps_lon, gps_alt, distance_m, "
        "h_acc_m, v_acc_m, gps_type, sats_used, sats_in_view, hdop, pdop, avg_h_std_m, avg_v_std_m, ppk_file");

//================================================================================
QVariant variantOf(const std::optional<double>& value) {
    return value ? QVariant(*value) : QVariant();
}

//================================================================================
QVariant variantOf(const std::optional<int>& value) {
    return value ? QVariant(*value) : QVariant();
}

//================================================================================
std::optional<double> optionalDouble(const QVariant& value) {
    if (value.isNull()) return std::nullopt;
    return value.toDouble();
}

//================================================================================
std::optional<int> optionalInt(const QVariant& value) {
    if (value.isNull()) return std::nullopt;
    return value.toInt();
}

//================================================================================
PointRecord recordFromQuery(const QSqlQuery& query) {
    PointRecord record;
    record.id = query.value(0).toLongLong();
    record.project = query.value(1).toString();
    record.name = query.value(2).toString();
    record.timestampUtc = query.value(3).toString();
    record.method = pointMethodFromString(query.value(4).toString());
    record.lat = query.value(5).toDouble();
    record.lon = query.value(6).toDouble();
    record.alt = optionalDouble(query.value(7));
    record.gpsLat = optionalDouble(query.value(8));
    record.gpsLon = optionalDouble(query.value(9));
    record.gpsAlt = optionalDouble(query.value(10));
    record.distanceM = optionalDouble(query.value(11));
    record.hAccM = optionalDouble(query.value(12));
    record.vAccM = optionalDouble(query.value(13));
    record.gpsType = query.value(14).toString();
    record.satsUsed = optionalInt(query.value(15));
    record.satsInView = optionalInt(query.value(16));
    record.hdop = optionalDouble(query.value(17));
    record.pdop = optionalDouble(query.value(18));
    record.avgHStdM = optionalDouble(query.value(19));
    record.avgVStdM = optionalDouble(query.value(20));
    record.ppkFile = query.value(21).toString();
    return record;
}

//================================================================================
QString csvEscape(const QString& field) {
    const bool needsQuotes = field.contains(QLatin1Char(',')) || field.contains(QLatin1Char('"')) ||
                             field.contains(QLatin1Char('\n')) || field.contains(QLatin1Char('\r'));
    if (!needsQuotes) return field;
    QString escaped = field;
    escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

//================================================================================
QString csvNumber(const std::optional<double>& value, int precision) {
    return value ? QString::number(*value, 'f', precision) : QString();
}

//================================================================================
QString csvInt(const std::optional<int>& value) {
    return value ? QString::number(*value) : QString();
}

}  // namespace

//================================================================================
PointDatabase::PointDatabase()
    : m_connectionName(QUuid::createUuid().toString()) {}

//================================================================================
PointDatabase::~PointDatabase() {
    {
        QSqlDatabase db = QSqlDatabase::database(m_connectionName, false);
        if (db.isValid() && db.isOpen()) db.close();
    }
    QSqlDatabase::removeDatabase(m_connectionName);
}

//================================================================================
bool PointDatabase::open(const QString& path, QString* error) {
    QDir().mkpath(QFileInfo(path).absolutePath());

    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    db.setDatabaseName(path);
    if (!db.open()) {
        if (error) *error = db.lastError().text();
        return false;
    }

    QSqlQuery query(db);
    const bool created = query.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS points ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " project TEXT NOT NULL DEFAULT '',"
            " name TEXT NOT NULL,"
            " timestamp_utc TEXT NOT NULL,"
            " method TEXT NOT NULL,"
            " lat REAL NOT NULL,"
            " lon REAL NOT NULL,"
            " alt REAL,"
            " gps_lat REAL,"
            " gps_lon REAL,"
            " gps_alt REAL,"
            " distance_m REAL,"
            " h_acc_m REAL,"
            " v_acc_m REAL,"
            " gps_type TEXT,"
            " sats_used INTEGER,"
            " sats_in_view INTEGER,"
            " hdop REAL,"
            " pdop REAL,"
            " avg_h_std_m REAL,"
            " avg_v_std_m REAL,"
            " ppk_file TEXT NOT NULL DEFAULT '')"));
    if (!created) {
        if (error) *error = query.lastError().text();
        return false;
    }

    // Migrate older databases that predate project, ppk_file, or averaging SD columns.
    bool hasProjectColumn = false;
    bool hasPpkFileColumn = false;
    bool hasAvgHStdColumn = false;
    bool hasAvgVStdColumn = false;
    if (query.exec(QStringLiteral("PRAGMA table_info(points)"))) {
        while (query.next()) {
            const QString col = query.value(1).toString();
            if (col == QStringLiteral("project")) hasProjectColumn = true;
            if (col == QStringLiteral("ppk_file")) hasPpkFileColumn = true;
            if (col == QStringLiteral("avg_h_std_m")) hasAvgHStdColumn = true;
            if (col == QStringLiteral("avg_v_std_m")) hasAvgVStdColumn = true;
        }
    }
    if (!hasProjectColumn) {
        if (!query.exec(QStringLiteral("ALTER TABLE points ADD COLUMN project TEXT NOT NULL DEFAULT ''"))) {
            if (error) *error = query.lastError().text();
            return false;
        }
    }
    if (!hasPpkFileColumn) {
        if (!query.exec(QStringLiteral("ALTER TABLE points ADD COLUMN ppk_file TEXT NOT NULL DEFAULT ''"))) {
            if (error) *error = query.lastError().text();
            return false;
        }
    }
    if (!hasAvgHStdColumn) {
        if (!query.exec(QStringLiteral("ALTER TABLE points ADD COLUMN avg_h_std_m REAL"))) {
            if (error) *error = query.lastError().text();
            return false;
        }
    }
    if (!hasAvgVStdColumn) {
        if (!query.exec(QStringLiteral("ALTER TABLE points ADD COLUMN avg_v_std_m REAL"))) {
            if (error) *error = query.lastError().text();
            return false;
        }
    }

    query.exec(QStringLiteral("PRAGMA user_version = %1").arg(kSchemaVersion));
    return true;
}

//================================================================================
bool PointDatabase::isOpen() const {
    const QSqlDatabase db = QSqlDatabase::database(m_connectionName, false);
    return db.isValid() && db.isOpen();
}

//================================================================================
std::optional<qint64> PointDatabase::insert(const PointRecord& record, QString* error) {
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    query.prepare(QStringLiteral(
            "INSERT INTO points (project, name, timestamp_utc, method, lat, lon, alt, gps_lat, gps_lon, gps_alt, "
            "distance_m, h_acc_m, v_acc_m, gps_type, sats_used, sats_in_view, hdop, pdop, "
            "avg_h_std_m, avg_v_std_m, ppk_file) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    query.addBindValue(record.project.isEmpty() ? QStringLiteral("") : record.project);
    query.addBindValue(record.name);
    query.addBindValue(record.timestampUtc);
    query.addBindValue(pointMethodToString(record.method));
    query.addBindValue(record.lat);
    query.addBindValue(record.lon);
    query.addBindValue(variantOf(record.alt));
    query.addBindValue(variantOf(record.gpsLat));
    query.addBindValue(variantOf(record.gpsLon));
    query.addBindValue(variantOf(record.gpsAlt));
    query.addBindValue(variantOf(record.distanceM));
    query.addBindValue(variantOf(record.hAccM));
    query.addBindValue(variantOf(record.vAccM));
    query.addBindValue(record.gpsType);
    query.addBindValue(variantOf(record.satsUsed));
    query.addBindValue(variantOf(record.satsInView));
    query.addBindValue(variantOf(record.hdop));
    query.addBindValue(variantOf(record.pdop));
    query.addBindValue(variantOf(record.avgHStdM));
    query.addBindValue(variantOf(record.avgVStdM));
    query.addBindValue(record.ppkFile.isEmpty() ? QStringLiteral("") : record.ppkFile);

    if (!query.exec()) {
        if (error) *error = query.lastError().text();
        return std::nullopt;
    }
    return query.lastInsertId().toLongLong();
}

//================================================================================
QList<PointRecord> PointDatabase::list(const QString& projectFilter) const {
    QList<PointRecord> records;
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    if (projectFilter.isEmpty()) {
        if (!query.exec(QStringLiteral("SELECT %1 FROM points ORDER BY timestamp_utc DESC, id DESC").arg(kColumns))) {
            return records;
        }
    } else {
        query.prepare(QStringLiteral(
                "SELECT %1 FROM points WHERE project = ? ORDER BY timestamp_utc DESC, id DESC").arg(kColumns));
        query.addBindValue(projectFilter);
        if (!query.exec()) {
            return records;
        }
    }
    while (query.next()) {
        records.append(recordFromQuery(query));
    }
    return records;
}

//================================================================================
int PointDatabase::count(const QString& projectFilter) const {
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    if (projectFilter.isEmpty()) {
        if (!query.exec(QStringLiteral("SELECT COUNT(*) FROM points")) || !query.next()) {
            return 0;
        }
    } else {
        query.prepare(QStringLiteral("SELECT COUNT(*) FROM points WHERE project = ?"));
        query.addBindValue(projectFilter);
        if (!query.exec() || !query.next()) {
            return 0;
        }
    }
    return query.value(0).toInt();
}

//================================================================================
QStringList PointDatabase::projects() const {
    QStringList names;
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    if (!query.exec(QStringLiteral(
                "SELECT DISTINCT project FROM points WHERE project <> '' ORDER BY project ASC"))) {
        return names;
    }
    while (query.next()) {
        names.append(query.value(0).toString());
    }
    return names;
}

//================================================================================
bool PointDatabase::remove(qint64 id, QString* error) {
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    query.prepare(QStringLiteral("DELETE FROM points WHERE id = ?"));
    query.addBindValue(id);
    if (!query.exec()) {
        if (error) *error = query.lastError().text();
        return false;
    }
    return query.numRowsAffected() > 0;
}

//================================================================================
int PointDatabase::removeProject(const QString& project, QString* error) {
    if (project.trimmed().isEmpty()) {
        return 0;
    }
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    query.prepare(QStringLiteral("DELETE FROM points WHERE project = ?"));
    query.addBindValue(project);
    if (!query.exec()) {
        if (error) *error = query.lastError().text();
        return -1;
    }
    return query.numRowsAffected();
}

//================================================================================
QString PointDatabase::defaultPath() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/points.db");
}

//================================================================================
QString PointDatabase::toCsv(const QList<PointRecord>& records) {
    QStringList lines;
    lines << QStringLiteral(
            "id,project,name,timestamp_utc,method,lat,lon,alt,gps_lat,gps_lon,gps_alt,distance_m,"
            "h_acc_m,v_acc_m,gps_type,sats_used,sats_in_view,hdop,pdop,avg_h_std_m,avg_v_std_m,ppk_file");

    for (const PointRecord& r : records) {
        QStringList cells;
        cells << QString::number(r.id)
              << csvEscape(r.project)
              << csvEscape(r.name)
              << csvEscape(r.timestampUtc)
              << pointMethodToString(r.method)
              << csvNumber(r.lat, 7)
              << csvNumber(r.lon, 7)
              << csvNumber(r.alt, 2)
              << csvNumber(r.gpsLat, 7)
              << csvNumber(r.gpsLon, 7)
              << csvNumber(r.gpsAlt, 2)
              << csvNumber(r.distanceM, 2)
              << csvNumber(r.hAccM, 2)
              << csvNumber(r.vAccM, 2)
              << csvEscape(r.gpsType)
              << csvInt(r.satsUsed)
              << csvInt(r.satsInView)
              << csvNumber(r.hdop, 2)
              << csvNumber(r.pdop, 2)
              << csvNumber(r.avgHStdM, 3)
              << csvNumber(r.avgVStdM, 3)
              << csvEscape(r.ppkFile);
        lines << cells.join(QLatin1Char(','));
    }
    return lines.join(QStringLiteral("\r\n")) + QStringLiteral("\r\n");
}
