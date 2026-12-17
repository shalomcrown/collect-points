#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>

class SerialGpsReader;

//================================================================================
// Builds u-blox MGA-INI time/position seed frames and optionally fetches
// u-blox AssistNow Online ephemeris data over HTTPS to upload to the receiver.
class AgpsUploader : public QObject {
    Q_OBJECT

public:
    explicit AgpsUploader(QObject* parent = nullptr);

    static QByteArray buildUbxMgaIniTimeUtc(const QDateTime& utc);
    static QByteArray buildUbxMgaIniPosLlh(double latDeg, double lonDeg, double altMeters,
                                           double accuracyMeters = 50000.0);

    void upload(SerialGpsReader* reader, const QString& assistNowToken,
                double latDeg, double lonDeg, double altMeters);

signals:
    void finished(bool ok, const QString& message);

private:
    QNetworkAccessManager m_network;
};
