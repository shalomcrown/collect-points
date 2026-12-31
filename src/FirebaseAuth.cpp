#include "FirebaseAuth.h"

#include "firebase_build_config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>

#include <utility>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#endif

namespace {

constexpr int kTimeoutMs = 20000;
constexpr int kExpiryMarginSeconds = 60;

//================================================================================
// Error code from a Firebase reply, or empty on success. "NETWORK" when there was no usable reply.
QString replyError(QNetworkReply* reply, const QJsonObject& body) {
    const QString message = body.value(QLatin1String("error")).toObject().value(QLatin1String("message")).toString();
    if (message.isEmpty() == false) {
        return message;
    }
    return reply->error() == QNetworkReply::NoError ? QString() : QStringLiteral("NETWORK");
}

//================================================================================
// "WEAK_PASSWORD : Password should be..." -> "WEAK_PASSWORD"
QString errorCode(const QString& message) {
    return message.section(QLatin1Char(' '), 0, 0);
}

//================================================================================
bool endsSession(const QString& code) {
    return code == QLatin1String("TOKEN_EXPIRED") || code == QLatin1String("USER_DISABLED") ||
           code == QLatin1String("USER_NOT_FOUND") || code == QLatin1String("INVALID_REFRESH_TOKEN");
}

}  // namespace

//================================================================================
FirebaseConfig FirebaseConfig::fromBuild() {
    FirebaseConfig config;
    config.apiKey = QStringLiteral(POINT_COLLECTOR_FIREBASE_API_KEY);
    config.projectId = QStringLiteral(POINT_COLLECTOR_FIREBASE_PROJECT_ID);
    return config;
}

//================================================================================
FirebaseAuth::FirebaseAuth(const FirebaseConfig& config, const QString& sessionPath, QObject* parent)
    : QObject(parent),
      m_config(config),
      m_sessionPath(sessionPath) {
    m_network.setTransferTimeout(kTimeoutMs);
    if (m_config.isValid()) {
        loadSession();
    }
}

//================================================================================
QString FirebaseAuth::defaultSessionPath() {
#ifdef Q_OS_ANDROID
    // Keeps the sign-in token out of Android's cloud backup.
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    const QJniObject dir = context.callObjectMethod("getNoBackupFilesDir", "()Ljava/io/File;");
    if (dir.isValid()) {
        return dir.callObjectMethod("getAbsolutePath", "()Ljava/lang/String;").toString() +
               QStringLiteral("/firebase-session.json");
    }
#endif
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/firebase-session.json");
}

//================================================================================
QString FirebaseAuth::errorText(const QString& code) {
    if (code == QLatin1String("EMAIL_EXISTS")) {
        return tr("An account with this email already exists. Sign in instead.");
    }
    if (code == QLatin1String("INVALID_LOGIN_CREDENTIALS") || code == QLatin1String("INVALID_PASSWORD") ||
        code == QLatin1String("EMAIL_NOT_FOUND")) {
        return tr("Wrong email or password.");
    }
    if (code == QLatin1String("INVALID_EMAIL") || code == QLatin1String("MISSING_EMAIL")) {
        return tr("Enter a valid email address.");
    }
    if (code == QLatin1String("WEAK_PASSWORD") || code == QLatin1String("MISSING_PASSWORD") ||
        code == QLatin1String("PASSWORD_DOES_NOT_MEET_REQUIREMENTS")) {
        return tr("Choose a stronger password of at least 6 characters.");
    }
    if (code == QLatin1String("TOO_MANY_ATTEMPTS_TRY_LATER")) {
        return tr("Too many attempts. Try again later.");
    }
    if (code == QLatin1String("USER_DISABLED")) {
        return tr("This account has been disabled.");
    }
    if (code == QLatin1String("OPERATION_NOT_ALLOWED") || code == QLatin1String("CONFIGURATION_NOT_FOUND")) {
        return tr("Email and password sign-in is not turned on in the Firebase project.");
    }
    if (endsSession(code)) {
        return tr("Your session has ended. Sign in again.");
    }
    if (code == QLatin1String("NETWORK")) {
        return tr("Could not reach Firebase. Check the internet connection.");
    }
    return tr("Firebase error: %1").arg(code);
}

//================================================================================
QNetworkReply* FirebaseAuth::postJson(const QString& url, const QJsonObject& body) {
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("X-Goog-Api-Key", m_config.apiKey.toUtf8());
    QNetworkReply* reply = m_network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    return reply;
}

//================================================================================
void FirebaseAuth::signUp(const QString& email, const QString& password) {
    authenticate(QStringLiteral("signUp"), email, password);
}

//================================================================================
void FirebaseAuth::signIn(const QString& email, const QString& password) {
    authenticate(QStringLiteral("signInWithPassword"), email, password);
}

//================================================================================
void FirebaseAuth::authenticate(const QString& method, const QString& email, const QString& password) {
    QNetworkReply* reply = postJson(
            m_config.authBase + QStringLiteral("/accounts:") + method,
            {{QStringLiteral("email"), email.trimmed()},
             {QStringLiteral("password"), password},
             {QStringLiteral("returnSecureToken"), true}});
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QJsonObject body = QJsonDocument::fromJson(reply->readAll()).object();
        const QString error = replyError(reply, body);
        const QString uid = body.value(QLatin1String("localId")).toString();
        const QString refreshToken = body.value(QLatin1String("refreshToken")).toString();
        if (error.isEmpty() == false || uid.isEmpty() || refreshToken.isEmpty()) {
            emit failed(errorText(error.isEmpty() ? QStringLiteral("NETWORK") : errorCode(error)));
            return;
        }
        m_idToken = body.value(QLatin1String("idToken")).toString();
        m_idTokenExpiry = QDateTime::currentDateTimeUtc().addSecs(
                body.value(QLatin1String("expiresIn")).toString().toInt());
        setSession(uid, body.value(QLatin1String("email")).toString(), refreshToken);
        emit succeeded(tr("Signed in as %1.").arg(m_email));
    });
}

//================================================================================
void FirebaseAuth::sendPasswordReset(const QString& email) {
    QNetworkReply* reply = postJson(m_config.authBase + QStringLiteral("/accounts:sendOobCode"),
                                    {{QStringLiteral("requestType"), QStringLiteral("PASSWORD_RESET")},
                                     {QStringLiteral("email"), email.trimmed()}});
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QString error = errorCode(replyError(reply, QJsonDocument::fromJson(reply->readAll()).object()));
        // Does not reveal whether the account exists.
        if (error.isEmpty() || error == QLatin1String("EMAIL_NOT_FOUND")) {
            emit succeeded(tr("If that account exists, a password reset email is on its way."));
        } else {
            emit failed(errorText(error));
        }
    });
}

//================================================================================
void FirebaseAuth::signOut() {
    m_idToken.clear();
    setSession(QString(), QString(), QString());
}

//================================================================================
void FirebaseAuth::withIdToken(TokenCallback callback) {
    if (isSignedIn() == false) {
        callback(QString(), tr("Not signed in."));
        return;
    }
    if (m_idToken.isEmpty() == false &&
        QDateTime::currentDateTimeUtc().secsTo(m_idTokenExpiry) > kExpiryMarginSeconds) {
        callback(m_idToken, QString());
        return;
    }
    m_tokenCallbacks.append(std::move(callback));
    if (m_tokenCallbacks.size() == 1) {
        refreshIdToken();
    }
}

//================================================================================
void FirebaseAuth::refreshIdToken() {
    QNetworkRequest request{QUrl(m_config.tokenBase + QStringLiteral("/token"))};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    request.setRawHeader("X-Goog-Api-Key", m_config.apiKey.toUtf8());
    const QByteArray form = "grant_type=refresh_token&refresh_token=" + QUrl::toPercentEncoding(m_refreshToken);

    QNetworkReply* reply = m_network.post(request, form);
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::finished, this, [this, reply, session = m_sessionNumber]() {
        if (session != m_sessionNumber) {
            return;
        }
        const QJsonObject body = QJsonDocument::fromJson(reply->readAll()).object();
        const QString error = errorCode(replyError(reply, body));
        const QString idToken = body.value(QLatin1String("id_token")).toString();
        if (endsSession(error)) {
            finishTokenRequests(errorText(error));
            signOut();
            return;
        }
        if (error.isEmpty() == false || idToken.isEmpty()) {
            finishTokenRequests(errorText(error.isEmpty() ? QStringLiteral("NETWORK") : error));
            return;
        }
        m_idToken = idToken;
        m_idTokenExpiry = QDateTime::currentDateTimeUtc().addSecs(
                body.value(QLatin1String("expires_in")).toString().toInt());
        const QString newRefreshToken = body.value(QLatin1String("refresh_token")).toString();
        if (newRefreshToken.isEmpty() == false && newRefreshToken != m_refreshToken) {
            m_refreshToken = newRefreshToken;
            saveSession();
        }
        finishTokenRequests(QString());
    });
}

//================================================================================
void FirebaseAuth::finishTokenRequests(const QString& error) {
    const QList<TokenCallback> callbacks = std::exchange(m_tokenCallbacks, {});
    const QString token = error.isEmpty() ? m_idToken : QString();
    for (const TokenCallback& callback : callbacks) {
        callback(token, error);
    }
}

//================================================================================
void FirebaseAuth::setSession(const QString& uid, const QString& email, const QString& refreshToken) {
    ++m_sessionNumber;
    m_uid = uid;
    m_email = email;
    m_refreshToken = refreshToken;
    saveSession();
    // Requests waiting on the previous session's token must not hang.
    const QList<TokenCallback> callbacks = std::exchange(m_tokenCallbacks, {});
    for (const TokenCallback& callback : callbacks) {
        callback(QString(), tr("The signed-in account changed."));
    }
    emit sessionChanged();
}

//================================================================================
void FirebaseAuth::loadSession() {
    QFile file(m_sessionPath);
    if (file.open(QIODevice::ReadOnly) == false) {
        return;
    }
    const QJsonObject session = QJsonDocument::fromJson(file.readAll()).object();
    // A session belongs to one project; ignore it if the app was rebuilt for another.
    if (session.value(QLatin1String("projectId")).toString() != m_config.projectId) {
        return;
    }
    m_uid = session.value(QLatin1String("uid")).toString();
    m_email = session.value(QLatin1String("email")).toString();
    m_refreshToken = m_uid.isEmpty() ? QString() : session.value(QLatin1String("refreshToken")).toString();
}

//================================================================================
void FirebaseAuth::saveSession() {
    if (m_refreshToken.isEmpty()) {
        QFile::remove(m_sessionPath);
        return;
    }
    QDir().mkpath(QFileInfo(m_sessionPath).absolutePath());
    QSaveFile file(m_sessionPath);
    if (file.open(QIODevice::WriteOnly) == false) {
        qWarning("Could not save the Firebase session; you will need to sign in again next time.");
        return;
    }
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    file.write(QJsonDocument(QJsonObject{{QStringLiteral("projectId"), m_config.projectId},
                                         {QStringLiteral("uid"), m_uid},
                                         {QStringLiteral("email"), m_email},
                                         {QStringLiteral("refreshToken"), m_refreshToken}})
                       .toJson(QJsonDocument::Compact));
    if (file.commit() == false) {
        qWarning("Could not save the Firebase session; you will need to sign in again next time.");
    }
}
