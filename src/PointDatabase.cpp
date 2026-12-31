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

constexpr int kSchemaVersion = 8;

const QString kColumns = QStringLiteral(
        "id, project, name, timestamp_utc, method, lat, lon, alt, gps_lat, gps_lon, gps_alt, distance_m, "
        "h_acc_m, v_acc_m, gps_type, sats_used, sats_in_view, hdop, pdop, avg_h_std_m, avg_v_std_m, ppk_file, "
        "ppk_lat, ppk_lon, ppk_alt, ppk_quality, ppk_h_std_m, ppk_v_std_m, ppk_ar_ratio, ppk_baseline_km, "
        "ppk_base_name, "
        "collect_max_s, collect_stop_below_m, collect_window_s, collect_elapsed_s, collect_samples, stop_reason, ppk_epochs, "
        "undulation_m");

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
    record.undulationM = optionalDouble(query.value(38));
    return record;
}

//================================================================================
// Every stored column except the id and the sync bookkeeping.
QList<QPair<QString, QVariant>> columnValues(const PointRecord& record) {
    return {
            {QStringLiteral("project"), record.project.isEmpty() ? QStringLiteral("") : record.project},
            {QStringLiteral("name"), record.name},
            {QStringLiteral("timestamp_utc"), record.timestampUtc},
            {QStringLiteral("method"), pointMethodToString(record.method)},
            {QStringLiteral("lat"), record.lat},
            {QStringLiteral("lon"), record.lon},
            {QStringLiteral("alt"), variantOf(record.alt)},
            {QStringLiteral("gps_lat"), variantOf(record.gpsLat)},
            {QStringLiteral("gps_lon"), variantOf(record.gpsLon)},
            {QStringLiteral("gps_alt"), variantOf(record.gpsAlt)},
            {QStringLiteral("distance_m"), variantOf(record.distanceM)},
            {QStringLiteral("h_acc_m"), variantOf(record.hAccM)},
            {QStringLiteral("v_acc_m"), variantOf(record.vAccM)},
            {QStringLiteral("gps_type"), record.gpsType},
            {QStringLiteral("sats_used"), variantOf(record.satsUsed)},
            {QStringLiteral("sats_in_view"), variantOf(record.satsInView)},
            {QStringLiteral("hdop"), variantOf(record.hdop)},
            {QStringLiteral("pdop"), variantOf(record.pdop)},
            {QStringLiteral("avg_h_std_m"), variantOf(record.avgHStdM)},
            {QStringLiteral("avg_v_std_m"), variantOf(record.avgVStdM)},
            {QStringLiteral("ppk_file"), record.ppkFile.isEmpty() ? QStringLiteral("") : record.ppkFile},
            {QStringLiteral("ppk_lat"), variantOf(record.ppkLat)},
            {QStringLiteral("ppk_lon"), variantOf(record.ppkLon)},
            {QStringLiteral("ppk_alt"), variantOf(record.ppkAlt)},
            {QStringLiteral("ppk_quality"), record.ppkQuality.isEmpty() ? QStringLiteral("") : record.ppkQuality},
            {QStringLiteral("ppk_h_std_m"), variantOf(record.ppkHStdM)},
            {QStringLiteral("ppk_v_std_m"), variantOf(record.ppkVStdM)},
            {QStringLiteral("ppk_ar_ratio"), variantOf(record.ppkArRatio)},
            {QStringLiteral("ppk_baseline_km"), variantOf(record.ppkBaselineKm)},
            {QStringLiteral("ppk_base_name"), record.ppkBaseName.isEmpty() ? QStringLiteral("") : record.ppkBaseName},
            {QStringLiteral("collect_max_s"), variantOf(record.collectMaxS)},
            {QStringLiteral("collect_stop_below_m"), variantOf(record.collectStopBelowM)},
            {QStringLiteral("collect_window_s"), variantOf(record.collectWindowS)},
            {QStringLiteral("collect_elapsed_s"), variantOf(record.collectElapsedS)},
            {QStringLiteral("collect_samples"), variantOf(record.collectSamples)},
            {QStringLiteral("stop_reason"), record.stopReason.isEmpty() ? QStringLiteral("") : record.stopReason},
            {QStringLiteral("ppk_epochs"), variantOf(record.ppkEpochs)},
            {QStringLiteral("undulation_m"), variantOf(record.undulationM)},
    };
}

//================================================================================
QString csvEscape(const QString& field) {
    const bool needsQuotes = field.contains(QLatin1Char(',')) || field.contains(QLatin1Char('"')) ||
                             field.contains(QLatin1Char('\n')) || field.contains(QLatin1Char('\r'));
    if (needsQuotes == false) {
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
    if (db.open() == false) {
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
            " ppk_epochs INTEGER,"
            " sync_id TEXT NOT NULL DEFAULT '',"
            " sync_uid TEXT NOT NULL DEFAULT '',"
            " sync_dirty INTEGER NOT NULL DEFAULT 1)"));
    if (created == false) {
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
            {QStringLiteral("undulation_m"), QStringLiteral("REAL")},
            {QStringLiteral("sync_id"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
            {QStringLiteral("sync_uid"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
            {QStringLiteral("sync_dirty"), QStringLiteral("INTEGER NOT NULL DEFAULT 1")},
    };
    for (const auto& [colName, colDef] : migrations) {
        if (existingCols.contains(colName) == false) {
            if (query.exec(QStringLiteral("ALTER TABLE points ADD COLUMN %1 %2").arg(colName, colDef)) == false) {
                if (error) {
                    *error = query.lastError().text();
                }
                return false;
            }
        }
    }

    // sync_id is filled here for points saved by a version without sync.
    const QStringList syncSetup = {
            QStringLiteral("CREATE TABLE IF NOT EXISTS sync_deletions (sync_id TEXT PRIMARY KEY, uid TEXT NOT NULL)"),
            QStringLiteral("CREATE TABLE IF NOT EXISTS sync_state (uid TEXT PRIMARY KEY, cursor TEXT NOT NULL)"),
            QStringLiteral("UPDATE points SET sync_id = lower(hex(randomblob(16))) WHERE sync_id = ''"),
            QStringLiteral("CREATE INDEX IF NOT EXISTS points_sync_id ON points (sync_id)"),
    };
    for (const QString& statement : syncSetup) {
        if (query.exec(statement) == false) {
            if (error) {
                *error = query.lastError().text();
            }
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
    const auto values = columnValues(record);
    QStringList names{QStringLiteral("sync_id")};
    QStringList marks{QStringLiteral("?")};
    for (const auto& [name, value] : values) {
        names << name;
        marks << QStringLiteral("?");
    }
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    query.prepare(QStringLiteral("INSERT INTO points (%1) VALUES (%2)")
                          .arg(names.join(QStringLiteral(", ")), marks.join(QStringLiteral(", "))));
    query.addBindValue(QUuid::createUuid().toString(QUuid::Id128));
    for (const auto& [name, value] : values) {
        query.addBindValue(value);
    }

    if (query.exec() == false) {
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
        if (query.exec(QStringLiteral("SELECT %1 FROM points ORDER BY timestamp_utc DESC, id DESC").arg(kColumns)) == false) {
            return records;
        }
    } else {
        query.prepare(QStringLiteral(
                "SELECT %1 FROM points WHERE project = ? ORDER BY timestamp_utc DESC, id DESC").arg(kColumns));
        query.addBindValue(projectFilter);
        if (query.exec() == false) {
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
        if (query.exec(QStringLiteral("SELECT COUNT(*) FROM points")) == false || query.next() == false) {
            return 0;
        }
    } else {
        query.prepare(QStringLiteral("SELECT COUNT(*) FROM points WHERE project = ?"));
        query.addBindValue(projectFilter);
        if (query.exec() == false || query.next() == false) {
            return 0;
        }
    }
    return query.value(0).toInt();
}

//================================================================================
QStringList PointDatabase::projects() const {
    QStringList names;
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    if (query.exec(QStringLiteral(
                "SELECT DISTINCT project FROM points WHERE project <> '' ORDER BY project ASC")) == false) {
        return names;
    }
    while (query.next()) {
        names.append(query.value(0).toString());
    }
    return names;
}

//================================================================================
bool PointDatabase::remove(qint64 id, QString* error) {
    return removeWhere(QStringLiteral("id = ?"), id, error) > 0;
}

//================================================================================
int PointDatabase::removeProject(const QString& project, QString* error) {
    if (project.trimmed().isEmpty()) {
        return 0;
    }
    return removeWhere(QStringLiteral("project = ?"), project, error);
}

//================================================================================
// Deletes points and remembers the synced ones, so they are deleted on the server too.
int PointDatabase::removeWhere(const QString& condition, const QVariant& value, QString* error) {
    QSqlDatabase db = QSqlDatabase::database(m_connectionName, false);
    db.transaction();
    QSqlQuery query(db);
    const QStringList statements = {
            QStringLiteral("INSERT OR REPLACE INTO sync_deletions (sync_id, uid) "
                           "SELECT sync_id, sync_uid FROM points WHERE sync_uid <> '' AND %1").arg(condition),
            QStringLiteral("DELETE FROM points WHERE %1").arg(condition),
    };
    for (const QString& statement : statements) {
        query.prepare(statement);
        query.addBindValue(value);
        if (query.exec() == false) {
            if (error) {
                *error = query.lastError().text();
            }
            db.rollback();
            return -1;
        }
    }
    const int removed = query.numRowsAffected();
    if (db.commit() == false) {
        if (error) {
            *error = db.lastError().text();
        }
        db.rollback();
        return -1;
    }
    return removed;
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
            "ppk_h_std_m = ?, ppk_v_std_m = ?, ppk_ar_ratio = ?, ppk_baseline_km = ?, ppk_base_name = ?, "
            "sync_dirty = sync_dirty + 1 WHERE id = ?"));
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
    if (query.exec() == false) {
        if (error) {
            *error = query.lastError().text();
        }
        return false;
    }
    return query.numRowsAffected() > 0;
}

//================================================================================
QList<PendingPoint> PointDatabase::pendingPoints(const QString& uid) const {
    QList<PendingPoint> points;
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    query.prepare(QStringLiteral("SELECT %1, sync_id, sync_dirty FROM points "
                                 "WHERE sync_dirty > 0 AND sync_uid IN ('', ?) ORDER BY id").arg(kColumns));
    query.addBindValue(uid);
    if (query.exec()) {
        while (query.next()) {
            points.append({recordFromQuery(query), query.value(QStringLiteral("sync_id")).toString(),
                           query.value(QStringLiteral("sync_dirty")).toInt()});
        }
    }
    return points;
}

//================================================================================
QStringList PointDatabase::pendingDeletions(const QString& uid) const {
    QStringList ids;
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    query.prepare(QStringLiteral("SELECT sync_id FROM sync_deletions WHERE uid = ?"));
    query.addBindValue(uid);
    if (query.exec()) {
        while (query.next()) {
            ids << query.value(0).toString();
        }
    }
    return ids;
}

//================================================================================
bool PointDatabase::claimForSync(qint64 id, const QString& uid) {
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    query.prepare(QStringLiteral("UPDATE points SET sync_uid = ? WHERE id = ? AND sync_uid IN ('', ?)"));
    query.addBindValue(uid);
    query.addBindValue(id);
    query.addBindValue(uid);
    return query.exec() && query.numRowsAffected() > 0;
}

//================================================================================
void PointDatabase::markSynced(qint64 id, int revision) {
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    query.prepare(QStringLiteral("UPDATE points SET sync_dirty = 0 WHERE id = ? AND sync_dirty = ?"));
    query.addBindValue(id);
    query.addBindValue(revision);
    query.exec();
}

//================================================================================
void PointDatabase::clearDeletion(const QString& syncId) {
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    query.prepare(QStringLiteral("DELETE FROM sync_deletions WHERE sync_id = ?"));
    query.addBindValue(syncId);
    query.exec();
}

//================================================================================
bool PointDatabase::applyRemotePoint(const QString& uid, const QString& syncId, const PointRecord& record) {
    if (pendingDeletions(uid).contains(syncId)) {
        return false;
    }
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    query.prepare(QStringLiteral("SELECT id, sync_dirty FROM points WHERE sync_id = ?"));
    query.addBindValue(syncId);
    if (query.exec() == false) {
        return false;
    }
    qint64 id = -1;
    if (query.next()) {
        if (query.value(1).toInt() > 0) {
            return false;
        }
        id = query.value(0).toLongLong();
    } else {
        const std::optional<qint64> inserted = insert(record);
        if (inserted.has_value() == false) {
            return false;
        }
        id = *inserted;
    }

    QStringList assignments;
    QVariantList values;
    for (const auto& [name, value] : columnValues(record)) {
        // The raw recording exists only on the device that made it.
        if (name != QLatin1String("ppk_file")) {
            // App versions that do not know the undulation drop it when they edit a point.
            assignments << (name == QLatin1String("undulation_m")
                                    ? QStringLiteral("undulation_m = COALESCE(?, undulation_m)")
                                    : name + QStringLiteral(" = ?"));
            values << value;
        }
    }
    query.prepare(QStringLiteral("UPDATE points SET %1, sync_id = ?, sync_uid = ?, sync_dirty = 0 WHERE id = ?")
                          .arg(assignments.join(QStringLiteral(", "))));
    values << syncId << uid << id;
    for (const QVariant& value : values) {
        query.addBindValue(value);
    }
    return query.exec();
}

//================================================================================
bool PointDatabase::applyRemoteDeletion(const QString& uid, const QString& syncId) {
    clearDeletion(syncId);
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    query.prepare(QStringLiteral("DELETE FROM points WHERE sync_id = ? AND sync_uid = ?"));
    query.addBindValue(syncId);
    query.addBindValue(uid);
    return query.exec() && query.numRowsAffected() > 0;
}

//================================================================================
QString PointDatabase::syncCursor(const QString& uid) const {
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    query.prepare(QStringLiteral("SELECT cursor FROM sync_state WHERE uid = ?"));
    query.addBindValue(uid);
    return query.exec() && query.next() ? query.value(0).toString() : QString();
}

//================================================================================
void PointDatabase::setSyncCursor(const QString& uid, const QString& cursor) {
    QSqlQuery query(QSqlDatabase::database(m_connectionName, false));
    query.prepare(QStringLiteral("INSERT OR REPLACE INTO sync_state (uid, cursor) VALUES (?, ?)"));
    query.addBindValue(uid);
    query.addBindValue(cursor.isEmpty() ? QStringLiteral("") : cursor);
    query.exec();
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
            "collect_max_s,collect_stop_below_m,collect_window_s,collect_elapsed_s,collect_samples,stop_reason,ppk_epochs,"
            "undulation_m,alt_type");

    for (const PointRecord& r : records) {
        QString altType;  // empty when there is no height
        if (hasEllipsoidalAlt(r)) {
            altType = QStringLiteral("ellipsoidal");
        } else if (r.alt) {
            altType = QStringLiteral("msl");
        }
        QStringList cells;
        cells << QString::number(r.id)
              << csvEscape(r.project)
              << csvEscape(r.name)
              << csvEscape(r.timestampUtc)
              << pointMethodToString(r.method)
              << csvNumber(r.lat, 9)
              << csvNumber(r.lon, 9)
              << csvNumber(r.alt, 2)
              << csvNumber(r.gpsLat, 9)
              << csvNumber(r.gpsLon, 9)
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
              << csvNumber(r.ppkLat, 9)
              << csvNumber(r.ppkLon, 9)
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
              << csvInt(r.ppkEpochs)
              << csvNumber(r.undulationM, 3)
              << altType;
        lines << cells.join(QLatin1Char(','));
    }
    return lines.join(QStringLiteral("\r\n")) + QStringLiteral("\r\n");
}
