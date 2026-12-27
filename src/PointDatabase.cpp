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

constexpr int kSchemaVersion = 6;

const QString kColumns = QStringLiteral(
        "id, project, name, timestamp_utc, method, lat, lon, alt, gps_lat, gps_lon, gps_alt, distance_m, "
        "h_acc_m, v_acc_m, gps_type, sats_used, sats_in_view, hdop, pdop, avg_h_std_m, avg_v_std_m, ppk_file, "
        "ppk_lat, ppk_lon, ppk_alt, ppk_quality, ppk_h_std_m, ppk_v_std_m, ppk_ar_ratio, ppk_baseline_km, "
        "ppk_base_name, "
        "collect_max_s, collect_stop_below_m, collect_window_s, collect_elapsed_s, collect_samples, stop_reason, ppk_epochs");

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
    if (value.isNull()) {
        return std::nullopt;
    }
    return value.toDouble();
}

//================================================================================
std::optional<int> optionalInt(const QVariant& value) {
    if (value.isNull()) {
        return std::nullopt;
    }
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
    record.ppkLat = optionalDouble(query.value(22));
    record.ppkLon = optionalDouble(query.value(23));
    record.ppkAlt = optionalDouble(query.value(24));
    record.ppkQuality = query.value(25).toString();
    record.ppkHStdM = optionalDouble(query.value(26));
    record.ppkVStdM = optionalDouble(query.value(27));
    record.ppkArRatio = optionalDouble(query.value(28));
    record.ppkBaselineKm = optionalDouble(query.value(29));
    record.ppkBaseName = query.value(30).toString();
    record.collectMaxS = optionalInt(query.value(31));
    record.collectStopBelowM = optionalDouble(query.value(32));
    record.collectWindowS = optionalInt(query.value(33));
    record.collectElapsedS = optionalInt(query.value(34));
    record.collectSamples = optionalInt(query.value(35));
    record.stopReason = query.value(36).toString();
    record.ppkEpochs = optionalInt(query.value(37));
    return record;
}

//================================================================================
QString csvEscape(const QString& field) {
    const bool needsQuotes = field.contains(QLatin1Char(',')) || field.contains(QLatin1Char('"')) ||
                             field.contains(QLatin1Char('\n')) || field.contains(QLatin1Char('\r'));
    if (!needsQuotes) {
        return field;
    }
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
        if (db.isValid() && db.isOpen()) {
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(m_connectionName);
}

//================================================================================
bool PointDatabase::open(const QString& path, QString* error) {
    QDir().mkpath(QFileInfo(path).absolutePath());

    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    db.setDatabaseName(path);
    if (!db.open()) {
        if (error) {
            *error = db.lastError().text();
        }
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
            " ppk_file TEXT NOT NULL DEFAULT '',"
            " ppk_lat REAL,"
            " ppk_lon REAL,"
            " ppk_alt REAL,"
            " ppk_quality TEXT NOT NULL DEFAULT '',"
            " ppk_h_std_m REAL,"
            " ppk_v_std_m REAL,"
            " ppk_ar_ratio REAL,"
            " ppk_baseline_km REAL,"
            " ppk_base_name TEXT NOT NULL DEFAULT '',"
            " collect_max_s INTEGER,"
            " collect_stop_below_m REAL,"
            " collect_window_s INTEGER,"
            " collect_elapsed_s INTEGER,"
            " collect_samples INTEGER,"
            " stop_reason TEXT NOT NULL DEFAULT '',"
            " ppk_epochs INTEGER)"));
    if (!created) {
        if (error) {
            *error = query.lastError().text();
        }
        return false;
    }

    // Migrate older databases that predate project, ppk_file, averaging SD, or PPK result columns.
    QStringList existingCols;
    if (query.exec(QStringLiteral("PRAGMA table_info(points)"))) {
        while (query.next()) {
            existingCols.append(query.value(1).toString());
        }
    }
    const QList<QPair<QString, QString>> migrations = {
            {QStringLiteral("project"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
            {QStringLiteral("ppk_file"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
            {QStringLiteral("avg_h_std_m"), QStringLiteral("REAL")},
            {QStringLiteral("avg_v_std_m"), QStringLiteral("REAL")},
            {QStringLiteral("ppk_lat"), QStringLiteral("REAL")},
            {QStringLiteral("ppk_lon"), QStringLiteral("REAL")},
            {QStringLiteral("ppk_alt"), QStringLiteral("REAL")},
            {QStringLiteral("ppk_quality"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
            {QStringLiteral("ppk_h_std_m"), QStringLiteral("REAL")},
            {QStringLiteral("ppk_v_std_m"), QStringLiteral("REAL")},
            {QStringLiteral("ppk_ar_ratio"), QStringLiteral("REAL")},
            {QStringLiteral("ppk_baseline_km"), QStringLiteral("REAL")},
            {QStringLiteral("ppk_base_name"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
            {QStringLiteral("collect_max_s"), QStringLiteral("INTEGER")},
            {QStringLiteral("collect_stop_below_m"), QStringLiteral("REAL")},
            {QStringLiteral("collect_window_s"), QStringLiteral("INTEGER")},
            {QStringLiteral("collect_elapsed_s"), QStringLiteral("INTEGER")},
            {QStringLiteral("collect_samples"), QStringLiteral("INTEGER")},
            {QStringLiteral("stop_reason"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
            {QStringLiteral("ppk_epochs"), QStringLiteral("INTEGER")},
    };
    for (const auto& [colName, colDef] : migrations) {
        if (!existingCols.contains(colName)) {
            if (!query.exec(QStringLiteral("ALTER TABLE points ADD COLUMN %1 %2").arg(colName, colDef))) {
                if (error) {
                    *error = query.lastError().text();
                }
                return false;
            }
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
            "avg_h_std_m, avg_v_std_m, ppk_file, "
            "ppk_lat, ppk_lon, ppk_alt, ppk_quality, ppk_h_std_m, ppk_v_std_m, ppk_ar_ratio, ppk_baseline_km, "
            "ppk_base_name, "
            "collect_max_s, collect_stop_below_m, collect_window_s, collect_elapsed_s, collect_samples, stop_reason, ppk_epochs) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, "
            "?, ?, ?, ?, ?, ?, ?)"));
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
    query.addBindValue(variantOf(record.ppkLat));
    query.addBindValue(variantOf(record.ppkLon));
    query.addBindValue(variantOf(record.ppkAlt));
    query.addBindValue(record.ppkQuality.isEmpty() ? QStringLiteral("") : record.ppkQuality);
    query.addBindValue(variantOf(record.ppkHStdM));
    query.addBindValue(variantOf(record.ppkVStdM));
    query.addBindValue(variantOf(record.ppkArRatio));
    query.addBindValue(variantOf(record.ppkBaselineKm));
    query.addBindValue(record.ppkBaseName.isEmpty() ? QStringLiteral("") : record.ppkBaseName);
    query.addBindValue(variantOf(record.collectMaxS));
    query.addBindValue(variantOf(record.collectStopBelowM));
    query.addBindValue(variantOf(record.collectWindowS));
    query.addBindValue(variantOf(record.collectElapsedS));
    query.addBindValue(variantOf(record.collectSamples));
    query.addBindValue(record.stopReason.isEmpty() ? QStringLiteral("") : record.stopReason);
    query.addBindValue(variantOf(record.ppkEpochs));

    if (!query.exec()) {
        if (error) {
            *error = query.lastError().text();
        }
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
        if (error) {
            *error = query.lastError().text();
        }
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
        if (error) {
            *error = query.lastError().text();
        }
        return -1;
    }
    return query.numRowsAffected();
}

//================================================================================
bool PointDatabase::updatePpkResult(const PointRecord& record, QString* error) {
    if (record.id < 0) {
        if (error) {
            *error = QStringLiteral("Invalid point ID.");
        }
        return false;
    }
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    query.prepare(QStringLiteral(
            "UPDATE points SET ppk_lat = ?, ppk_lon = ?, ppk_alt = ?, ppk_quality = ?, "
            "ppk_h_std_m = ?, ppk_v_std_m = ?, ppk_ar_ratio = ?, ppk_baseline_km = ?, ppk_base_name = ? "
            "WHERE id = ?"));
    query.addBindValue(variantOf(record.ppkLat));
    query.addBindValue(variantOf(record.ppkLon));
    query.addBindValue(variantOf(record.ppkAlt));
    query.addBindValue(record.ppkQuality.isEmpty() ? QStringLiteral("") : record.ppkQuality);
    query.addBindValue(variantOf(record.ppkHStdM));
    query.addBindValue(variantOf(record.ppkVStdM));
    query.addBindValue(variantOf(record.ppkArRatio));
    query.addBindValue(variantOf(record.ppkBaselineKm));
    query.addBindValue(record.ppkBaseName.isEmpty() ? QStringLiteral("") : record.ppkBaseName);
    query.addBindValue(record.id);
    if (!query.exec()) {
        if (error) {
            *error = query.lastError().text();
        }
        return false;
    }
    return query.numRowsAffected() > 0;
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
            "h_acc_m,v_acc_m,gps_type,sats_used,sats_in_view,hdop,pdop,avg_h_std_m,avg_v_std_m,ppk_file,"
            "ppk_lat,ppk_lon,ppk_alt,ppk_quality,ppk_h_std_m,ppk_v_std_m,ppk_ar_ratio,ppk_baseline_km,ppk_base_name,"
            "collect_max_s,collect_stop_below_m,collect_window_s,collect_elapsed_s,collect_samples,stop_reason,ppk_epochs");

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
              << csvEscape(r.ppkFile)
              << csvNumber(r.ppkLat, 8)
              << csvNumber(r.ppkLon, 8)
              << csvNumber(r.ppkAlt, 3)
              << csvEscape(r.ppkQuality)
              << csvNumber(r.ppkHStdM, 4)
              << csvNumber(r.ppkVStdM, 4)
              << csvNumber(r.ppkArRatio, 1)
              << csvNumber(r.ppkBaselineKm, 2)
              << csvEscape(r.ppkBaseName)
              << csvInt(r.collectMaxS)
              << csvNumber(r.collectStopBelowM, 3)
              << csvInt(r.collectWindowS)
              << csvInt(r.collectElapsedS)
              << csvInt(r.collectSamples)
              << csvEscape(r.stopReason)
              << csvInt(r.ppkEpochs);
        lines << cells.join(QLatin1Char(','));
    }
    return lines.join(QStringLiteral("\r\n")) + QStringLiteral("\r\n");
}
