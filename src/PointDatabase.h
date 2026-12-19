#pragma once

#include "MapPoint.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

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

    static QString defaultPath();

    // RFC 4180 CSV with CRLF line endings. Empty cells for unknown values.
    static QString toCsv(const QList<PointRecord>& records);

private:
    QString m_connectionName;
};
