#pragma once

#include "FirebaseConfig.h"

#include <QDateTime>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>

#include <functional>

class QJsonObject;
class QNetworkReply;

//================================================================================
// Email/password sign-in through the Firebase Authentication REST API. The session is kept in a
// file only this user can read, so the app stays signed in between runs.
class FirebaseAuth : public QObject {
    Q_OBJECT

public:
    using TokenCallback = std::function<void(const QString& idToken, const QString& error)>;

    FirebaseAuth(const FirebaseConfig& config, const QString& sessionPath, QObject* parent = nullptr);

    //================================================================================
    const FirebaseConfig& config() const { return m_config; }
    bool isSignedIn() const { return m_refreshToken.isEmpty() == false; }
    QString uid() const { return m_uid; }
    QString email() const { return m_email; }

    void signUp(const QString& email, const QString& password);
    void signIn(const QString& email, const QString& password);
    void sendPasswordReset(const QString& email);
    void signOut();

    // Calls back with a valid ID token, refreshing it first if needed, or with an error.
    void withIdToken(TokenCallback callback);

    static QString defaultSessionPath();
    static QString errorText(const QString& code);

signals:
    void sessionChanged();
    void succeeded(const QString& message);
    void failed(const QString& message);

private:
    void authenticate(const QString& method, const QString& email, const QString& password);
    void refreshIdToken();
    void finishTokenRequests(const QString& error);
    void setSession(const QString& uid, const QString& email, const QString& refreshToken);
    void loadSession();
    void saveSession();
    QNetworkReply* postJson(const QString& url, const QJsonObject& body);

    FirebaseConfig m_config;
    QString m_sessionPath;
    QNetworkAccessManager m_network;
    QString m_uid;
    QString m_email;
    QString m_refreshToken;
    QString m_idToken;
    QDateTime m_idTokenExpiry;
    QList<TokenCallback> m_tokenCallbacks;
    int m_sessionNumber = 0;  // replies from an earlier session are ignored
};
