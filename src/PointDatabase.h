#pragma once

#include "MapPoint.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <optional>

//================================================================================
// A local point with changes that have not reached the server yet.
struct PendingPoint {
    PointRecord record;
    QString syncId;
    int revision = 0;  // pass to markSynced() so edits made meanwhile are kept as pending
};

//================================================================================
// Saved map points in a local SQLite file. Each instance owns its own connection.
class PointDatabase {
public:
    PointDatabase();
    ~PointDatabase();

    PointDatabase(const PointDatabase&) = delete;
    PointDatabase& operator=(const PointDatabase&) = delete;

    bool open(const QString& path, QString* error = nullptr);
    bool isOpen() const;

    std::optional<qint64> insert(const PointRecord& record, QString* error = nullptr);
    QList<PointRecord> list(const QString& projectFilter = {}) const;  // newest first; empty = all
    int count(const QString& projectFilter = {}) const;                // empty = all
    QStringList projects() const;                                      // distinct non-empty names, sorted
    bool remove(qint64 id, QString* error = nullptr);
    int removeProject(const QString& project, QString* error = nullptr);  // returns deleted count, or -1 on error
    bool updatePpkResult(const PointRecord& record, QString* error = nullptr);

    // Sync support. Points belong to the account that first synced them; points made before
    // signing in belong to nobody and are taken by the next account that syncs.
    QList<PendingPoint> pendingPoints(const QString& uid) const;
    QStringList pendingDeletions(const QString& uid) const;
    bool claimForSync(qint64 id, const QString& uid);  // false if the point is gone or not this account's
    void markSynced(qint64 id, int revision);
    void clearDeletion(const QString& syncId);
    // Store a change from the server. Unsent local changes win. True if anything was stored.
    bool applyRemotePoint(const QString& uid, const QString& syncId, const PointRecord& record);
    bool applyRemoteDeletion(const QString& uid, const QString& syncId);
    QString syncCursor(const QString& uid) const;  // server time of the last change seen, or empty
    void setSyncCursor(const QString& uid, const QString& cursor);

    static QString defaultPath();

    // RFC 4180 CSV with CRLF line endings. Empty cells for unknown values.
    static QString toCsv(const QList<PointRecord>& records);

private:
    int removeWhere(const QString& condition, const QVariant& value, QString* error);

    QString m_connectionName;
};
