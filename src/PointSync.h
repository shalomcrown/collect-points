#pragma once

#include "MapPoint.h"
#include "PointDatabase.h"

#include <QJsonObject>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>

class FirebaseAuth;

//================================================================================
// Conversion between saved points and Firestore REST document fields.
namespace FirestorePoint {
QJsonObject toFields(const PointRecord& record);
PointRecord fromFields(const QJsonObject& fields);
}  // namespace FirestorePoint

//================================================================================
// Keeps the local points and users/{uid}/points in Firestore the same. The local database stays the
// source the app reads, so everything works offline and changes are sent when a connection is back.
// Each run pulls remote changes, then pushes local ones. If a point was changed in two places, the
// last one to sync wins, and a deletion always wins. Raw PPK files are not uploaded.
class PointSync : public QObject {
    Q_OBJECT

public:
    PointSync(PointDatabase& database, FirebaseAuth& auth, QObject* parent = nullptr);

    void start();     // sync now if signed in, then regularly
    void schedule();  // sync shortly, after local changes
    void syncNow();

    //================================================================================
    bool isSyncing() const { return m_syncing; }
    QString status() const { return m_status; }

signals:
    void pointsChanged();  // remote changes were stored locally
    void statusChanged(const QString& status);
    void finished(bool ok);

private:
    using ReplyHandler = std::function<void(int httpStatus, const QByteArray& body)>;

    void pull(const QJsonObject& startAfter);
    void collectPushes();
    void pushNext();
    void post(const QString& path, const QJsonObject& body, ReplyHandler handler);
    void finish(const QString& error);
    void setStatus(const QString& status);
    QString documentsPath() const;
    QString pointName(const QString& syncId) const;

    struct Push {
        QString syncId;
        qint64 pointId = -1;  // -1 for a deletion
        int revision = 0;
        QJsonObject fields;
    };

    PointDatabase& m_database;
    FirebaseAuth& m_auth;
    QNetworkAccessManager m_network;
    QTimer m_delayTimer;
    QTimer m_regularTimer;
    QString m_status;
    QString m_uid;
    QString m_token;
    QString m_cursor;
    QList<Push> m_pushes;
    int m_rejected = 0;
    bool m_syncing = false;
    bool m_again = false;
    bool m_pulledChanges = false;
};
