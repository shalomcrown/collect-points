#include "PointSync.h"

#include "FirebaseAuth.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

#include <cmath>
#include <utility>

namespace {

constexpr int kTimeoutMs = 20000;
constexpr int kChangeDelayMs = 2000;
constexpr int kRegularIntervalMs = 5 * 60 * 1000;
constexpr int kPageSize = 200;
// Re-reads a little before the last change seen, in case writes became visible out of order.
constexpr int kOverlapSeconds = 120;

const QString kUpdatedAt = QStringLiteral("updatedAt");
const QString kDeleted = QStringLiteral("deleted");

struct DoubleField {
    const char* name;
    std::optional<double> PointRecord::* member;
};
struct IntField {
    const char* name;
    std::optional<int> PointRecord::* member;
};
struct StringField {
    const char* name;
    QString PointRecord::* member;
};

// Keep these in step with firestore.rules, which rejects unknown fields.
constexpr DoubleField kDoubleFields[] = {
        {"alt", &PointRecord::alt},
        {"gpsLat", &PointRecord::gpsLat},
        {"gpsLon", &PointRecord::gpsLon},
        {"gpsAlt", &PointRecord::gpsAlt},
        {"distanceM", &PointRecord::distanceM},
        {"hAccM", &PointRecord::hAccM},
        {"vAccM", &PointRecord::vAccM},
        {"hdop", &PointRecord::hdop},
        {"pdop", &PointRecord::pdop},
        {"avgHStdM", &PointRecord::avgHStdM},
        {"avgVStdM", &PointRecord::avgVStdM},
        {"ppkLat", &PointRecord::ppkLat},
        {"ppkLon", &PointRecord::ppkLon},
        {"ppkAlt", &PointRecord::ppkAlt},
        {"ppkHStdM", &PointRecord::ppkHStdM},
        {"ppkVStdM", &PointRecord::ppkVStdM},
        {"ppkArRatio", &PointRecord::ppkArRatio},
        {"ppkBaselineKm", &PointRecord::ppkBaselineKm},
        {"collectStopBelowM", &PointRecord::collectStopBelowM},
        {"undulationM", &PointRecord::undulationM},
};
constexpr IntField kIntFields[] = {
        {"satsUsed", &PointRecord::satsUsed},
        {"satsInView", &PointRecord::satsInView},
        {"collectMaxS", &PointRecord::collectMaxS},
        {"collectWindowS", &PointRecord::collectWindowS},
        {"collectElapsedS", &PointRecord::collectElapsedS},
        {"collectSamples", &PointRecord::collectSamples},
        {"ppkEpochs", &PointRecord::ppkEpochs},
};
constexpr StringField kStringFields[] = {
        {"project", &PointRecord::project},
        {"name", &PointRecord::name},
        {"timestampUtc", &PointRecord::timestampUtc},
        {"gpsType", &PointRecord::gpsType},
        {"ppkQuality", &PointRecord::ppkQuality},
        {"ppkBaseName", &PointRecord::ppkBaseName},
        {"stopReason", &PointRecord::stopReason},
};

//================================================================================
QJsonObject typed(const char* type, const QJsonValue& value) {
    return {{QLatin1String(type), value}};
}

//================================================================================
std::optional<double> numberOf(const QJsonObject& value) {
    if (value.contains(QLatin1String("doubleValue"))) {
        return value.value(QLatin1String("doubleValue")).toDouble();
    }
    if (value.contains(QLatin1String("integerValue"))) {
        return value.value(QLatin1String("integerValue")).toVariant().toDouble();
    }
    return std::nullopt;
}

//================================================================================
QString cursorWithOverlap(const QString& cursor) {
    return QDateTime::fromString(cursor, Qt::ISODateWithMs).addSecs(-kOverlapSeconds).toUTC().toString(Qt::ISODateWithMs);
}

}  // namespace

//================================================================================
QJsonObject FirestorePoint::toFields(const PointRecord& record) {
    QJsonObject fields;
    fields[QLatin1String("method")] = typed("stringValue", pointMethodToString(record.method));
    fields[QLatin1String("lat")] = typed("doubleValue", record.lat);
    fields[QLatin1String("lon")] = typed("doubleValue", record.lon);
    for (const auto& [name, member] : kDoubleFields) {
        const std::optional<double>& value = record.*member;
        if (value && std::isfinite(*value)) {
            fields[QLatin1String(name)] = typed("doubleValue", *value);
        }
    }
    for (const auto& [name, member] : kIntFields) {
        if (const std::optional<int>& value = record.*member) {
            fields[QLatin1String(name)] = typed("integerValue", QString::number(*value));
        }
    }
    for (const auto& [name, member] : kStringFields) {
        fields[QLatin1String(name)] = typed("stringValue", record.*member);
    }
    return fields;
}

//================================================================================
PointRecord FirestorePoint::fromFields(const QJsonObject& fields) {
    const auto field = [&](const char* name) { return fields.value(QLatin1String(name)).toObject(); };
    PointRecord record;
    record.method = pointMethodFromString(field("method").value(QLatin1String("stringValue")).toString());
    record.lat = numberOf(field("lat")).value_or(0.0);
    record.lon = numberOf(field("lon")).value_or(0.0);
    for (const auto& [name, member] : kDoubleFields) {
        record.*member = numberOf(field(name));
    }
    for (const auto& [name, member] : kIntFields) {
        if (const auto value = numberOf(field(name))) {
            record.*member = static_cast<int>(*value);
        }
    }
    for (const auto& [name, member] : kStringFields) {
        record.*member = field(name).value(QLatin1String("stringValue")).toString();
    }
    return record;
}

//================================================================================
PointSync::PointSync(PointDatabase& database, FirebaseAuth& auth, QObject* parent)
    : QObject(parent),
      m_database(database),
      m_auth(auth) {
    m_network.setTransferTimeout(kTimeoutMs);
    m_delayTimer.setSingleShot(true);
    m_delayTimer.setInterval(kChangeDelayMs);
    m_regularTimer.setInterval(kRegularIntervalMs);
    connect(&m_delayTimer, &QTimer::timeout, this, &PointSync::syncNow);
    connect(&m_regularTimer, &QTimer::timeout, this, &PointSync::syncNow);
    connect(&m_auth, &FirebaseAuth::sessionChanged, this, [this]() {
        setStatus(QString());
        syncNow();
    });
}

//================================================================================
void PointSync::start() {
    m_regularTimer.start();
    syncNow();
}

//================================================================================
void PointSync::schedule() {
    if (m_auth.isSignedIn()) {
        m_delayTimer.start();
    }
}

//================================================================================
void PointSync::syncNow() {
    if (m_auth.isSignedIn() == false || m_database.isOpen() == false) {
        return;
    }
    if (m_syncing) {
        m_again = true;
        return;
    }
    m_syncing = true;
    m_again = false;
    m_pulledChanges = false;
    m_rejected = 0;
    m_pushes.clear();
    m_uid = m_auth.uid();
    m_cursor = m_database.syncCursor(m_uid);
    setStatus(tr("Syncing…"));
    m_auth.withIdToken([this](const QString& token, const QString& error) {
        if (error.isEmpty() == false) {
            finish(error);
            return;
        }
        m_token = token;
        pull({});
    });
}

//================================================================================
QString PointSync::documentsPath() const {
    return QStringLiteral("projects/%1/databases/(default)/documents").arg(m_auth.config().projectId);
}

//================================================================================
QString PointSync::pointName(const QString& syncId) const {
    return QStringLiteral("%1/users/%2/points/%3").arg(documentsPath(), m_uid, syncId);
}

//================================================================================
void PointSync::post(const QString& path, const QJsonObject& body, ReplyHandler handler) {
    QNetworkRequest request{QUrl(m_auth.config().firestoreBase + QLatin1Char('/') + path)};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("Authorization", "Bearer " + m_token.toUtf8());
    QNetworkReply* reply = m_network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, handler = std::move(handler)]() {
        reply->deleteLater();
        if (m_auth.uid() != m_uid) {
            finish(tr("The signed-in account changed."));
            return;
        }
        handler(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), reply->readAll());
    });
}

//================================================================================
void PointSync::pull(const QJsonObject& startAfter) {
    QJsonObject query{
            {QStringLiteral("from"), QJsonArray{QJsonObject{{QStringLiteral("collectionId"), QStringLiteral("points")}}}},
            {QStringLiteral("orderBy"),
             QJsonArray{QJsonObject{{QStringLiteral("field"), QJsonObject{{QStringLiteral("fieldPath"), kUpdatedAt}}}},
                        QJsonObject{{QStringLiteral("field"),
                                     QJsonObject{{QStringLiteral("fieldPath"), QStringLiteral("__name__")}}}}}},
            {QStringLiteral("limit"), kPageSize}};
    const QString since = m_database.syncCursor(m_uid);
    if (since.isEmpty() == false) {
        query[QLatin1String("where")] = QJsonObject{
                {QStringLiteral("fieldFilter"),
                 QJsonObject{{QStringLiteral("field"), QJsonObject{{QStringLiteral("fieldPath"), kUpdatedAt}}},
                             {QStringLiteral("op"), QStringLiteral("GREATER_THAN_OR_EQUAL")},
                             {QStringLiteral("value"), typed("timestampValue", cursorWithOverlap(since))}}}};
    }
    if (startAfter.isEmpty() == false) {
        query[QLatin1String("startAt")] = startAfter;
    }

    post(QStringLiteral("%1/users/%2:runQuery").arg(documentsPath(), m_uid),
         {{QStringLiteral("structuredQuery"), query}}, [this](int status, const QByteArray& body) {
        if (status != 200) {
            finish(status == 0 ? tr("No connection. Changes will be sent later.")
                               : tr("Could not download points (HTTP %1).").arg(status));
            return;
        }
        int received = 0;
        QJsonObject next;
        const QJsonArray results = QJsonDocument::fromJson(body).array();
        for (const QJsonValue& result : results) {
            const QJsonObject document = result.toObject().value(QLatin1String("document")).toObject();
            if (document.isEmpty()) {
                continue;
            }
            ++received;
            const QString name = document.value(QLatin1String("name")).toString();
            const QString syncId = name.section(QLatin1Char('/'), -1);
            const QJsonObject fields = document.value(QLatin1String("fields")).toObject();
            const bool deleted =
                    fields.value(kDeleted).toObject().value(QLatin1String("booleanValue")).toBool();
            const bool changed = deleted
                    ? m_database.applyRemoteDeletion(m_uid, syncId)
                    : m_database.applyRemotePoint(m_uid, syncId, FirestorePoint::fromFields(fields));
            m_pulledChanges = m_pulledChanges || changed;
            const QJsonObject updatedAt = fields.value(kUpdatedAt).toObject();
            m_cursor = updatedAt.value(QLatin1String("timestampValue")).toString();
            next = {{QStringLiteral("values"), QJsonArray{updatedAt, typed("referenceValue", name)}},
                    {QStringLiteral("before"), false}};
        }
        if (received == kPageSize) {
            pull(next);
            return;
        }
        // Stored only once every page is in, so an interrupted pull starts again.
        m_database.setSyncCursor(m_uid, m_cursor);
        collectPushes();
        pushNext();
    });
}

//================================================================================
void PointSync::collectPushes() {
    for (const QString& syncId : m_database.pendingDeletions(m_uid)) {
        m_pushes.append({syncId, -1, 0, {{kDeleted, typed("booleanValue", true)}}});
    }
    for (const PendingPoint& point : m_database.pendingPoints(m_uid)) {
        QJsonObject fields = FirestorePoint::toFields(point.record);
        fields[kDeleted] = typed("booleanValue", false);
        m_pushes.append({point.syncId, point.record.id, point.revision, fields});
    }
}

//================================================================================
void PointSync::pushNext() {
    if (m_pushes.isEmpty()) {
        finish(m_rejected == 0 ? QString() : tr("%1 point(s) were refused by the server.").arg(m_rejected));
        return;
    }
    const Push push = m_pushes.takeFirst();
    // Deleted or replaced since the list was made; the next sync handles it.
    if (push.pointId >= 0 && m_database.claimForSync(push.pointId, m_uid) == false) {
        pushNext();
        return;
    }
    const QJsonObject write{
            {QStringLiteral("update"),
             QJsonObject{{QStringLiteral("name"), pointName(push.syncId)}, {QStringLiteral("fields"), push.fields}}},
            {QStringLiteral("updateTransforms"),
             QJsonArray{QJsonObject{{QStringLiteral("fieldPath"), kUpdatedAt},
                                    {QStringLiteral("setToServerValue"), QStringLiteral("REQUEST_TIME")}}}}};
    post(documentsPath() + QStringLiteral(":commit"), {{QStringLiteral("writes"), QJsonArray{write}}},
         [this, push](int status, const QByteArray&) {
        if (status == 200) {
            if (push.pointId >= 0) {
                m_database.markSynced(push.pointId, push.revision);
            } else {
                m_database.clearDeletion(push.syncId);
            }
        } else if (status == 403 || status == 400) {
            // One bad point must not block the others.
            ++m_rejected;
        } else {
            finish(status == 0 ? tr("No connection. Changes will be sent later.")
                               : tr("Could not upload points (HTTP %1).").arg(status));
            return;
        }
        pushNext();
    });
}

//================================================================================
void PointSync::finish(const QString& error) {
    m_syncing = false;
    m_token.clear();
    m_pushes.clear();
    if (m_auth.isSignedIn()) {
        setStatus(error.isEmpty()
                          ? tr("Last synced at %1.").arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")))
                          : error);
    } else {
        setStatus(QString());
    }
    if (m_pulledChanges) {
        emit pointsChanged();
    }
    emit finished(error.isEmpty());
    if (m_again) {
        m_again = false;
        m_delayTimer.start();
    }
}

//================================================================================
void PointSync::setStatus(const QString& status) {
    if (m_status != status) {
        m_status = status;
        emit statusChanged(status);
    }
}
