#include "AgpsUploader.h"
#include "SerialGpsReader.h"

#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

#include <cmath>
#include <cstdint>

namespace {

//================================================================================
void putU16(QByteArray& buf, int off, std::uint16_t v) {
    buf[off] = static_cast<char>(v & 0xFF);
    buf[off + 1] = static_cast<char>((v >> 8) & 0xFF);
}

//================================================================================
void putU32(QByteArray& buf, int off, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        buf[off + i] = static_cast<char>((v >> (8 * i)) & 0xFF);
    }
}

//================================================================================
void putI32(QByteArray& buf, int off, std::int32_t v) {
    putU32(buf, off, static_cast<std::uint32_t>(v));
}

//================================================================================
QByteArray buildUbxFrame(std::uint8_t msgClass, std::uint8_t msgId, const QByteArray& payload) {
    QByteArray frame;
    frame.reserve(payload.size() + 8);
    frame.append(static_cast<char>(0xB5));
    frame.append(static_cast<char>(0x62));
    frame.append(static_cast<char>(msgClass));
    frame.append(static_cast<char>(msgId));
    frame.append(static_cast<char>(payload.size() & 0xFF));
    frame.append(static_cast<char>((payload.size() >> 8) & 0xFF));
    frame.append(payload);

    std::uint8_t ckA = 0;
    std::uint8_t ckB = 0;
    for (int i = 2; i < frame.size(); ++i) {
        ckA = static_cast<std::uint8_t>(ckA + static_cast<std::uint8_t>(frame[i]));
        ckB = static_cast<std::uint8_t>(ckB + ckA);
    }
    frame.append(static_cast<char>(ckA));
    frame.append(static_cast<char>(ckB));
    return frame;
}

}  // namespace

//================================================================================
AgpsUploader::AgpsUploader(QObject* parent)
    : QObject(parent) {}

//================================================================================
QByteArray AgpsUploader::buildUbxMgaIniTimeUtc(const QDateTime& utc) {
    const QDateTime t = utc.toUTC();
    QByteArray payload(24, '\0');
    payload[0] = 0x10;  // type: MGA-INI-TIME_UTC
    payload[1] = 0x00;  // version
    payload[2] = 0x00;  // ref: none (on receipt)
    payload[3] = static_cast<char>(0x80);  // leapSecs: unknown
    putU16(payload, 4, static_cast<std::uint16_t>(t.date().year()));
    payload[6] = static_cast<char>(t.date().month());
    payload[7] = static_cast<char>(t.date().day());
    payload[8] = static_cast<char>(t.time().hour());
    payload[9] = static_cast<char>(t.time().minute());
    payload[10] = static_cast<char>(t.time().second());
    putU32(payload, 12, static_cast<std::uint32_t>(t.time().msec()) * 1000000u);
    putU16(payload, 16, 2);  // tAccS: 2 seconds uncertainty
    return buildUbxFrame(0x13, 0x40, payload);
}

//================================================================================
QByteArray AgpsUploader::buildUbxMgaIniPosLlh(double latDeg, double lonDeg, double altMeters,
                                              double accuracyMeters) {
    QByteArray payload(20, '\0');
    payload[0] = 0x01;  // type: MGA-INI-POS_LLH
    payload[1] = 0x00;  // version
    putI32(payload, 4, static_cast<std::int32_t>(std::llround(latDeg * 1e7)));
    putI32(payload, 8, static_cast<std::int32_t>(std::llround(lonDeg * 1e7)));
    putI32(payload, 12, static_cast<std::int32_t>(std::llround(altMeters * 100.0)));
    putU32(payload, 16, static_cast<std::uint32_t>(std::llround(std::max(1.0, accuracyMeters) * 100.0)));
    return buildUbxFrame(0x13, 0x40, payload);
}

//================================================================================
void AgpsUploader::upload(SerialGpsReader* reader, const QString& assistNowToken,
                          double latDeg, double lonDeg, double altMeters) {
    if (reader == nullptr || reader->isRunning() == false) {
        emit finished(false, tr("External serial GPS is not connected."));
        return;
    }

    QByteArray seed = buildUbxMgaIniTimeUtc(QDateTime::currentDateTimeUtc());
    seed.append(buildUbxMgaIniPosLlh(latDeg, lonDeg, altMeters));

    const QString token = assistNowToken.trimmed();
    if (token.isEmpty()) {
        const bool ok = reader->write(seed);
        emit finished(ok, ok
                ? tr("Sent UBX time & position seed (%1 bytes). Add a u-blox AssistNow token in Configure GPS for full ephemeris.")
                          .arg(seed.size())
                : tr("Failed to write A-GPS seed to serial device."));
        return;
    }

    const QUrl url(QStringLiteral(
            "https://online-live1.services.u-blox.com/GetOnlineData.ashx?"
            "token=%1;gnss=gps,glo,gal,bds;datatype=eph,alm,aux,pos;lat=%2;lon=%3;alt=%4;pacc=50000")
            .arg(token)
            .arg(latDeg, 0, 'f', 6)
            .arg(lonDeg, 0, 'f', 6)
            .arg(altMeters, 0, 'f', 1));

    QNetworkReply* reply = m_network.get(QNetworkRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, reader, seed]() {
        reply->deleteLater();
        if (reader == nullptr || reader->isRunning() == false) {
            emit finished(false, tr("External serial GPS disconnected during A-GPS download."));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            const bool seedOk = reader->write(seed);
            emit finished(seedOk, tr("AssistNow download failed (%1). %2")
                    .arg(reply->errorString(),
                         seedOk ? tr("Sent offline time/position seed instead.")
                                : tr("Also failed to write offline seed.")));
            return;
        }
        const QByteArray payload = reply->readAll();
        const bool ok = reader->write(payload);
        emit finished(ok, ok
                ? tr("Uploaded %1 bytes of u-blox AssistNow ephemeris.").arg(payload.size())
                : tr("Downloaded %1 bytes, but failed to write to serial device.").arg(payload.size()));
    });
}
