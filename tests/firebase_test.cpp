#include "FirebaseAuth.h"
#include "PointDatabase.h"
#include "PointSync.h"

#include <QDateTime>
#include <QEventLoop>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>

#include <memory>

#include <gtest/gtest.h>

namespace {

const QString kPassword = QStringLiteral("correct horse");

//================================================================================
PointRecord samplePoint(const QString& name) {
    PointRecord record;
    record.name = name;
    record.project = QStringLiteral("Site A");
    record.timestampUtc = QStringLiteral("2026-12-27T05:31:59Z");
    record.method = PointMethod::LocalAveraging;
    record.lat = 32.0;  // a whole number must stay a double
    record.lon = 34.85454445;
    record.hAccM = 10.45;
    record.satsUsed = 14;
    record.collectSamples = 59;
    record.stopReason = StopReason::kManual;
    record.ppkFile = QStringLiteral("/data/ppk/local.sbf");
    return record;
}

//================================================================================
// Answers every HTTP request with the same status and body.
class FixedHttpServer {
public:
    FixedHttpServer(int status, const QByteArray& body) {
        m_server.listen(QHostAddress::LocalHost, 0);
        QObject::connect(&m_server, &QTcpServer::newConnection, &m_server, [this, status, body]() {
            QTcpSocket* client = m_server.nextPendingConnection();
            QObject::connect(client, &QTcpSocket::readyRead, client, [client, status, body]() {
                client->readAll();
                client->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Type: application/json\r\n" +
                              "Connection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" +
                              body);
                client->disconnectFromHost();
            });
        });
    }

    //================================================================================
    QString url() const { return QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort()); }

private:
    QTcpServer m_server;
};

//================================================================================
FirebaseConfig configFor(const QString& base) {
    FirebaseConfig config;
    config.apiKey = QStringLiteral("test-key");
    config.projectId = QStringLiteral("demo-point-collector");
    config.authBase = base;
    config.tokenBase = base;
    config.firestoreBase = base;
    return config;
}

//================================================================================
// Runs an auth action and returns the failure message, or empty on success.
template <typename Action>
QString authResult(FirebaseAuth& auth, Action action) {
    QString result = QStringLiteral("timed out");
    QEventLoop loop;
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    QObject::connect(&auth, &FirebaseAuth::succeeded, &loop, [&]() {
        result.clear();
        loop.quit();
    });
    QObject::connect(&auth, &FirebaseAuth::failed, &loop, [&](const QString& message) {
        result = message;
        loop.quit();
    });
    action();
    loop.exec();
    return result;
}

//================================================================================
bool syncOnce(PointSync& sync) {
    bool ok = false;
    QEventLoop loop;
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    QObject::connect(&sync, &PointSync::finished, &loop, [&](bool success) {
        ok = success;
        loop.quit();
    });
    sync.syncNow();
    loop.exec();
    return ok;
}

//================================================================================
// One installation of the app: its own database and sign-in session.
struct Device {
    explicit Device(const FirebaseConfig& config)
        : auth(config, dir.filePath(QStringLiteral("session.json"))),
          sync(database, auth) {
        database.open(dir.filePath(QStringLiteral("points.db")));
    }

    QTemporaryDir dir;
    PointDatabase database;
    FirebaseAuth auth;
    PointSync sync;
};

}  // namespace

//================================================================================
TEST(FirestorePointTest, RoundTripsKnownFieldsAndOmitsUnknownOnes) {
    PointRecord record = samplePoint(QStringLiteral("מרפסת"));
    record.undulationM = 17.9;
    const QJsonObject fields = FirestorePoint::toFields(record);
    EXPECT_FALSE(fields.contains(QStringLiteral("alt")));
    EXPECT_FALSE(fields.contains(QStringLiteral("ppkFile")));

    const PointRecord back = FirestorePoint::fromFields(
            QJsonDocument::fromJson(QJsonDocument(fields).toJson()).object());
    EXPECT_EQ(back.name, record.name);
    EXPECT_EQ(back.project, record.project);
    EXPECT_EQ(back.method, PointMethod::LocalAveraging);
    EXPECT_DOUBLE_EQ(back.lat, 32.0);
    EXPECT_DOUBLE_EQ(back.lon, 34.85454445);
    EXPECT_EQ(back.hAccM, 10.45);
    EXPECT_EQ(back.satsUsed, 14);
    EXPECT_EQ(back.stopReason, StopReason::kManual);
    EXPECT_FALSE(back.alt.has_value());
    EXPECT_FALSE(back.ppkEpochs.has_value());
    EXPECT_EQ(back.undulationM, 17.9);
}

//================================================================================
TEST(PointDatabaseSyncTest, TracksChangesOwnersAndDeletions) {
    QTemporaryDir dir;
    PointDatabase db;
    ASSERT_TRUE(db.open(dir.filePath(QStringLiteral("points.db"))));
    const QString ann = QStringLiteral("ann");
    const QString bob = QStringLiteral("bob");
    const auto id = db.insert(samplePoint(QStringLiteral("P1")));
    ASSERT_TRUE(id.has_value());

    QList<PendingPoint> pending = db.pendingPoints(ann);
    ASSERT_EQ(pending.size(), 1);
    EXPECT_EQ(pending[0].syncId.size(), 32);
    ASSERT_TRUE(db.claimForSync(*id, ann));
    EXPECT_FALSE(db.claimForSync(*id, bob));
    EXPECT_TRUE(db.pendingPoints(bob).isEmpty());

    // An edit made while the upload was under way stays pending.
    PointRecord edited = db.list().first();
    edited.ppkLat = 32.1;
    ASSERT_TRUE(db.updatePpkResult(edited));
    db.markSynced(*id, pending[0].revision);
    pending = db.pendingPoints(ann);
    ASSERT_EQ(pending.size(), 1);

    // An unsent local change wins over the server's copy.
    EXPECT_FALSE(db.applyRemotePoint(ann, pending[0].syncId, samplePoint(QStringLiteral("REMOTE"))));
    db.markSynced(*id, pending[0].revision);
    EXPECT_TRUE(db.pendingPoints(ann).isEmpty());

    EXPECT_TRUE(db.applyRemotePoint(ann, pending[0].syncId, samplePoint(QStringLiteral("REMOTE"))));
    ASSERT_EQ(db.count(), 1);
    EXPECT_EQ(db.list().first().name, QStringLiteral("REMOTE"));
    EXPECT_TRUE(db.pendingPoints(ann).isEmpty());

    ASSERT_TRUE(db.remove(*id));
    EXPECT_EQ(db.pendingDeletions(ann), QStringList{pending[0].syncId});
    EXPECT_TRUE(db.pendingDeletions(bob).isEmpty());
    // The server's copy must not bring it back before the deletion is sent.
    EXPECT_FALSE(db.applyRemotePoint(ann, pending[0].syncId, samplePoint(QStringLiteral("REMOTE"))));
    EXPECT_EQ(db.count(), 0);

    // A point that was never sent leaves nothing to delete on the server.
    const auto local = db.insert(samplePoint(QStringLiteral("P2")));
    ASSERT_TRUE(db.remove(*local));
    EXPECT_EQ(db.pendingDeletions(ann).size(), 1);
}

//================================================================================
TEST(FirebaseAuthTest, ReportsErrorsAndStaysSignedOut) {
    QTemporaryDir dir;
    const FixedHttpServer server(400, R"({"error":{"code":400,"message":"INVALID_LOGIN_CREDENTIALS"}})");
    FirebaseAuth auth(configFor(server.url()), dir.filePath(QStringLiteral("s.json")));
    EXPECT_EQ(authResult(auth, [&]() { auth.signIn(QStringLiteral("a@example.com"), kPassword); }),
              QStringLiteral("Wrong email or password."));
    EXPECT_FALSE(auth.isSignedIn());
}

//================================================================================
TEST(FirebaseAuthTest, SessionSurvivesRestartIsPrivateAndEndsWhenRevoked) {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("s.json"));
    {
        const FixedHttpServer server(200, R"({"localId":"u1","email":"a@example.com","idToken":"t",)"
                                          R"("refreshToken":"r","expiresIn":"3600"})");
        FirebaseAuth auth(configFor(server.url()), path);
        EXPECT_EQ(authResult(auth, [&]() { auth.signIn(QStringLiteral("a@example.com"), kPassword); }), QString());
    }
#ifndef Q_OS_WIN
    const auto othersMask = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ReadOther |
                            QFileDevice::WriteOther;
    EXPECT_FALSE(QFile::permissions(path).testAnyFlags(othersMask));
#endif

    const FixedHttpServer server(400, R"({"error":{"code":400,"message":"TOKEN_EXPIRED"}})");
    FirebaseAuth auth(configFor(server.url()), path);
    ASSERT_TRUE(auth.isSignedIn());
    EXPECT_EQ(auth.uid(), QStringLiteral("u1"));
    QString error;
    QEventLoop loop;
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    QObject::connect(&auth, &FirebaseAuth::sessionChanged, &loop, &QEventLoop::quit);
    auth.withIdToken([&](const QString&, const QString& message) { error = message; });
    loop.exec();
    EXPECT_FALSE(error.isEmpty());
    EXPECT_FALSE(auth.isSignedIn());
    EXPECT_FALSE(QFile::exists(path));
}

//================================================================================
TEST(PointSyncTest, FailedSyncKeepsChangesForLater) {
    const FixedHttpServer authServer(200, R"({"localId":"u1","email":"a@example.com","idToken":"t",)"
                                          R"("refreshToken":"r","expiresIn":"3600"})");
    const FixedHttpServer firestore(503, "{}");
    FirebaseConfig config = configFor(authServer.url());
    config.firestoreBase = firestore.url();
    Device device(config);
    ASSERT_TRUE(device.database.insert(samplePoint(QStringLiteral("P1"))).has_value());
    ASSERT_EQ(authResult(device.auth, [&]() { device.auth.signIn(QStringLiteral("a@example.com"), kPassword); }),
              QString());
    EXPECT_FALSE(syncOnce(device.sync));
    EXPECT_TRUE(device.sync.status().contains(QStringLiteral("503"))) << device.sync.status().toStdString();
    EXPECT_EQ(device.database.pendingPoints(QStringLiteral("u1")).size(), 1);
}

//================================================================================
// Run by scripts/test-firebase.sh; skipped when the emulators are not running.
class FirebaseEmulatorTest : public testing::Test {
protected:
    void SetUp() override {
        const QString authHost = qEnvironmentVariable("FIREBASE_AUTH_EMULATOR_HOST");
        const QString firestoreHost = qEnvironmentVariable("FIRESTORE_EMULATOR_HOST");
        if (authHost.isEmpty() || firestoreHost.isEmpty()) {
            GTEST_SKIP() << "Firebase emulators are not running";
        }
        config = configFor(QString());
        config.authBase = QStringLiteral("http://%1/identitytoolkit.googleapis.com/v1").arg(authHost);
        config.tokenBase = QStringLiteral("http://%1/securetoken.googleapis.com/v1").arg(authHost);
        config.firestoreBase = QStringLiteral("http://%1/v1").arg(firestoreHost);
        email = QUuid::createUuid().toString(QUuid::Id128) + QStringLiteral("@example.com");
    }

    //================================================================================
    // Writes one document directly, as an attacker would. Returns the HTTP status.
    int write(const QString& token, const QString& uid, const QString& id, const QJsonObject& fields,
              bool serverTime = true) {
        const QString documents =
                QStringLiteral("projects/%1/databases/(default)/documents").arg(config.projectId);
        QJsonObject write{{QStringLiteral("update"),
                           QJsonObject{{QStringLiteral("name"),
                                        QStringLiteral("%1/users/%2/points/%3").arg(documents, uid, id)},
                                       {QStringLiteral("fields"), fields}}}};
        if (serverTime) {
            write[QStringLiteral("updateTransforms")] =
                    QJsonArray{QJsonObject{{QStringLiteral("fieldPath"), QStringLiteral("updatedAt")},
                                           {QStringLiteral("setToServerValue"), QStringLiteral("REQUEST_TIME")}}};
        }
        return request(token, documents + QStringLiteral(":commit"),
                       QJsonObject{{QStringLiteral("writes"), QJsonArray{write}}});
    }

    //================================================================================
    int request(const QString& token, const QString& path, const QJsonObject& body) {
        QNetworkRequest request{QUrl(config.firestoreBase + QLatin1Char('/') + path)};
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        if (!token.isEmpty()) {
            request.setRawHeader("Authorization", "Bearer " + token.toUtf8());
        }
        std::unique_ptr<QNetworkReply> reply(network.post(request, QJsonDocument(body).toJson()));
        QEventLoop loop;
        QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec();
        return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    }

    //================================================================================
    static QString tokenOf(FirebaseAuth& auth) {
        QString token;
        auth.withIdToken([&](const QString& value, const QString&) { token = value; });
        return token;
    }

    FirebaseConfig config;
    QString email;
    QNetworkAccessManager network;
};

//================================================================================
TEST_F(FirebaseEmulatorTest, SignsUpSignsInAndRefreshesTheToken) {
    Device device(config);
    EXPECT_EQ(authResult(device.auth, [&]() { device.auth.signUp(email, QStringLiteral("123")); }),
              FirebaseAuth::errorText(QStringLiteral("WEAK_PASSWORD")));
    ASSERT_EQ(authResult(device.auth, [&]() { device.auth.signUp(email, kPassword); }), QString());
    const QString uid = device.auth.uid();
    EXPECT_EQ(device.auth.email(), email);
    device.auth.signOut();
    EXPECT_FALSE(device.auth.isSignedIn());
    EXPECT_EQ(authResult(device.auth, [&]() { device.auth.signUp(email, kPassword); }),
              FirebaseAuth::errorText(QStringLiteral("EMAIL_EXISTS")));
    EXPECT_EQ(authResult(device.auth, [&]() { device.auth.signIn(email, QStringLiteral("wrong one")); }),
              FirebaseAuth::errorText(QStringLiteral("INVALID_PASSWORD")));
    ASSERT_EQ(authResult(device.auth, [&]() { device.auth.signIn(email, kPassword); }), QString());
    EXPECT_EQ(device.auth.uid(), uid);

    // A restarted app has only the saved refresh token, so this goes through a real refresh.
    FirebaseAuth restarted(config, device.dir.filePath(QStringLiteral("session.json")));
    PointSync sync(device.database, restarted);
    EXPECT_TRUE(syncOnce(sync)) << sync.status().toStdString();
}

//================================================================================
TEST_F(FirebaseEmulatorTest, SyncsAdditionsEditsAndDeletionsBetweenDevices) {
    Device phone(config);
    Device laptop(config);
    ASSERT_EQ(authResult(phone.auth, [&]() { phone.auth.signUp(email, kPassword); }), QString());
    ASSERT_TRUE(syncOnce(phone.sync));
    // More than one page, saved before the laptop first signs in.
    for (int i = 0; i < 203; ++i) {
        ASSERT_TRUE(phone.database.insert(samplePoint(QStringLiteral("P%1").arg(i))).has_value());
    }
    ASSERT_TRUE(syncOnce(phone.sync)) << phone.sync.status().toStdString();
    EXPECT_TRUE(phone.database.pendingPoints(phone.auth.uid()).isEmpty());

    ASSERT_EQ(authResult(laptop.auth, [&]() { laptop.auth.signIn(email, kPassword); }), QString());
    ASSERT_TRUE(syncOnce(laptop.sync)) << laptop.sync.status().toStdString();
    ASSERT_EQ(laptop.database.count(), 203);
    EXPECT_TRUE(laptop.database.list().first().ppkFile.isEmpty());

    PointRecord edited = laptop.database.list().first();
    edited.ppkLat = 32.5;
    edited.ppkQuality = QStringLiteral("FIX");
    ASSERT_TRUE(laptop.database.updatePpkResult(edited));
    ASSERT_TRUE(laptop.database.remove(laptop.database.list().last().id));
    ASSERT_TRUE(syncOnce(laptop.sync)) << laptop.sync.status().toStdString();

    ASSERT_TRUE(syncOnce(phone.sync)) << phone.sync.status().toStdString();
    EXPECT_EQ(phone.database.count(), 202);
    int fixed = 0;
    for (const PointRecord& record : phone.database.list()) {
        fixed += record.ppkQuality == QStringLiteral("FIX") ? 1 : 0;
        EXPECT_FALSE(record.ppkFile.isEmpty());  // the phone keeps its own recordings
    }
    EXPECT_EQ(fixed, 1);
}

//================================================================================
TEST_F(FirebaseEmulatorTest, DeletionWinsOverAnEditMadeElsewhere) {
    Device phone(config);
    Device laptop(config);
    ASSERT_TRUE(phone.database.insert(samplePoint(QStringLiteral("P1"))).has_value());
    ASSERT_EQ(authResult(phone.auth, [&]() { phone.auth.signUp(email, kPassword); }), QString());
    ASSERT_TRUE(syncOnce(phone.sync));
    ASSERT_EQ(authResult(laptop.auth, [&]() { laptop.auth.signIn(email, kPassword); }), QString());
    ASSERT_TRUE(syncOnce(laptop.sync));
    ASSERT_EQ(laptop.database.count(), 1);

    PointRecord edited = laptop.database.list().first();
    edited.ppkLat = 32.5;
    ASSERT_TRUE(laptop.database.updatePpkResult(edited));
    ASSERT_TRUE(phone.database.remove(phone.database.list().first().id));
    ASSERT_TRUE(syncOnce(phone.sync));
    ASSERT_TRUE(syncOnce(laptop.sync));
    EXPECT_EQ(laptop.database.count(), 0);
    ASSERT_TRUE(syncOnce(phone.sync));
    EXPECT_EQ(phone.database.count(), 0);
}

//================================================================================
TEST_F(FirebaseEmulatorTest, RulesRefuseOtherUsersAndBadData) {
    Device owner(config);
    Device other(config);
    ASSERT_EQ(authResult(owner.auth, [&]() { owner.auth.signUp(email, kPassword); }), QString());
    ASSERT_EQ(authResult(other.auth, [&]() { other.auth.signUp(QStringLiteral("x") + email, kPassword); }), QString());
    const QString token = tokenOf(owner.auth);
    const QString uid = owner.auth.uid();
    const QString id(32, QLatin1Char('a'));

    // Every field filled in, so a field missing from the rules shows up here.
    PointRecord full = samplePoint(QStringLiteral("FULL"));
    full.alt = full.gpsLat = full.gpsLon = full.gpsAlt = full.distanceM = full.vAccM = full.hdop = full.pdop = 1.5;
    full.avgHStdM = full.avgVStdM = full.ppkLat = full.ppkLon = full.ppkAlt = full.ppkHStdM = full.ppkVStdM = 1.5;
    full.ppkArRatio = full.ppkBaselineKm = full.collectStopBelowM = full.undulationM = 1.5;
    full.satsInView = full.collectMaxS = full.collectWindowS = full.collectElapsedS = full.ppkEpochs = 5;
    full.gpsType = full.ppkQuality = full.ppkBaseName = QStringLiteral("x");
    QJsonObject good = FirestorePoint::toFields(full);
    good[QStringLiteral("deleted")] = QJsonObject{{QStringLiteral("booleanValue"), false}};
    const auto with = [&](const char* name, const QJsonObject& value) {
        QJsonObject fields = good;
        fields[QLatin1String(name)] = value;
        return fields;
    };
    const auto text = [](const QString& value) { return QJsonObject{{QStringLiteral("stringValue"), value}}; };
    const auto number = [](double value) { return QJsonObject{{QStringLiteral("doubleValue"), value}}; };

    EXPECT_EQ(write(QString(), uid, id, good), 403) << "signed out";
    EXPECT_EQ(write(tokenOf(other.auth), uid, id, good), 403) << "another user";
    EXPECT_EQ(write(token, uid, QStringLiteral("bad-id"), good), 403);
    EXPECT_EQ(write(token, uid, id, with("extra", text(QStringLiteral("x")))), 403);
    EXPECT_EQ(write(token, uid, id, with("name", text(QString(1001, QLatin1Char('x'))))), 403);
    EXPECT_EQ(write(token, uid, id, with("name", number(1))), 403);
    EXPECT_EQ(write(token, uid, id, with("lat", number(91))), 403);
    EXPECT_EQ(write(token, uid, id, with("alt", text(QStringLiteral("high")))), 403);
    EXPECT_EQ(write(token, uid, id, with("satsUsed", number(1.5))), 403);
    EXPECT_EQ(write(token, uid, id, with("method", text(QStringLiteral("magic")))), 403);
    EXPECT_EQ(write(token, uid, id,
                    with("updatedAt", {{QStringLiteral("timestampValue"), QStringLiteral("2020-01-01T00:00:00Z")}}),
                    false), 403) << "made-up time";
    QJsonObject incomplete = good;
    incomplete.remove(QStringLiteral("lat"));
    EXPECT_EQ(write(token, uid, id, incomplete), 403);

    ASSERT_EQ(write(token, uid, id, good), 200);
    EXPECT_EQ(write(token, uid, id, with("name", text(QString(1001, QLatin1Char('x'))))), 403) << "bad update";
    const QJsonObject query{
            {QStringLiteral("structuredQuery"),
             QJsonObject{{QStringLiteral("from"),
                          QJsonArray{QJsonObject{{QStringLiteral("collectionId"), QStringLiteral("points")}}}}}}};
    const QString path = QStringLiteral("projects/%1/databases/(default)/documents/users/%2:runQuery")
                                 .arg(config.projectId, uid);
    EXPECT_EQ(request(token, path, query), 200);
    EXPECT_EQ(request(tokenOf(other.auth), path, query), 403);
    EXPECT_EQ(request(QString(), path, query), 403);

    const QJsonObject deletion{{QStringLiteral("deleted"), QJsonObject{{QStringLiteral("booleanValue"), true}}}};
    ASSERT_EQ(write(token, uid, id, deletion), 200);
    EXPECT_EQ(write(token, uid, id, good), 403) << "a deleted point stays deleted";
}
