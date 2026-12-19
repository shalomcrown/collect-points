#include "CorsDownloader.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSet>
#include <QTimeZone>

#include <zlib.h>

namespace {

//================================================================================
QString pad3(int v) {
    return QStringLiteral("%1").arg(v, 3, 10, QLatin1Char('0'));
}

//================================================================================
QString pad2(int v) {
    return QStringLiteral("%1").arg(v, 2, 10, QLatin1Char('0'));
}

//================================================================================
bool isGzipData(const QByteArray& data) {
    return data.size() >= 2 &&
           static_cast<unsigned char>(data[0]) == 0x1f &&
           static_cast<unsigned char>(data[1]) == 0x8b;
}

}  // namespace

//================================================================================
CorsDownloader::CorsDownloader(QObject* parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this)) {}

//================================================================================
std::vector<CorsProvider> CorsDownloader::providers() {
    return {
            {
                    QStringLiteral("noaa"),
                    QStringLiteral("NOAA CORS Network"),
                    QStringLiteral("US / Global"),
                    QStringLiteral("4-char CORS station ID (e.g. zny1, p222)"),
                    false,
                    false,
            },
            {
                    QStringLiteral("bkg"),
                    QStringLiteral("IGS / BKG Data Center"),
                    QStringLiteral("Global (500+ IGS stations, no login)"),
                    QStringLiteral("4-char IGS station ID (e.g. zimm, wtza) — find stations on the IGS Data Portal"),
                    false,
                    false,
            },
            {
                    QStringLiteral("earthscope"),
                    QStringLiteral("EarthScope / GAGE (UNAVCO)"),
                    QStringLiteral("Americas / Global (no login)"),
                    QStringLiteral("4-char station ID (e.g. p222, algo) — 15s daily RINEX from EarthScope/UNAVCO"),
                    false,
                    false,
            },
            {
                    QStringLiteral("ga"),
                    QStringLiteral("Geoscience Australia"),
                    QStringLiteral("APAC / Global (no login)"),
                    QStringLiteral("4-char station ID (e.g. sydn, tid1)"),
                    false,
                    false,
            },
            {
                    QStringLiteral("cddis"),
                    QStringLiteral("IGS / NASA CDDIS (Earthdata Login)"),
                    QStringLiteral("Global (500+ IGS stations — requires free Earthdata login)"),
                    QStringLiteral("NASA CDDIS requires Earthdata login (use BKG mirror above for no-login IGS access)"),
                    true,
                    true,
            },
            {
                    QStringLiteral("custom"),
                    QStringLiteral("Custom URL (Coming Soon)"),
                    QStringLiteral("Custom"),
                    QStringLiteral("Custom archive URL + optional API key (stubbed)"),
                    true,
                    true,
            },
    };
}

//================================================================================
QString CorsDownloader::gpsHourLetter(int utcHour) {
    if (utcHour < 0 || utcHour > 23) return QStringLiteral("a");
    return QString(QChar('a' + utcHour));
}

//================================================================================
QList<QUrl> CorsDownloader::buildObsUrls(const QString& providerId,
                                         const QString& stationId,
                                         const QDateTime& utcStart,
                                         const QDateTime& utcEnd) {
    QList<QUrl> urls;
    const QString st = stationId.trimmed().toLower();
    if (st.size() < 4 || !utcStart.isValid() || !utcEnd.isValid()) return urls;

    const QDateTime startUtc = utcStart.toUTC();
    const QDateTime endUtc = utcEnd.toUTC();
    const QDateTime endClamped = endUtc < startUtc ? startUtc : endUtc;

    // Iterate over each UTC hour touched by [startUtc, endClamped].
    QDateTime cursor(startUtc.date(), QTime(startUtc.time().hour(), 0, 0), QTimeZone::utc());
    QSet<QString> seen;

    while (cursor <= endClamped) {
        const int year = cursor.date().year();
        const int yy = year % 100;
        const QString ddd = pad3(cursor.date().dayOfYear());
        const QString hh = pad2(cursor.time().hour());
        const QString hr = gpsHourLetter(cursor.time().hour());
        const QString st4 = st.left(4);

        QString urlStr;
        if (providerId == QStringLiteral("noaa")) {
            // NOAA CORS AWS Open Data (hourly RINEX 2 obs, gzipped):
            // https://noaa-cors-pds.s3.amazonaws.com/rinex/YYYY/DDD/ssss/ssssDDDh.YYo.gz
            urlStr = QStringLiteral("https://noaa-cors-pds.s3.amazonaws.com/rinex/%1/%2/%3/%3%2%4.%5o.gz")
                             .arg(year)
                             .arg(ddd, st4, hr, pad2(yy));
        } else if (providerId == QStringLiteral("bkg")) {
            // BKG IGS hourly RINEX 2 obs:
            // https://igs.bkg.bund.de/root_ftp/IGS/obs/YYYY/DDD/ssssDDDh.YYo.gz
            urlStr = QStringLiteral("https://igs.bkg.bund.de/root_ftp/IGS/obs/%1/%2/%3%2%4.%5o.gz")
                             .arg(year)
                             .arg(ddd, st4, hr, pad2(yy));
        } else if (providerId == QStringLiteral("ga")) {
            // Geoscience Australia hourly RINEX 2 obs:
            // https://data.gnss.ga.gov.au/docs/rinex/hourly/YYYY/DDD/HH/ssssDDDh.YYo.gz
            urlStr = QStringLiteral("https://data.gnss.ga.gov.au/docs/rinex/hourly/%1/%2/%3/%4%2%5.%6o.gz")
                             .arg(year)
                             .arg(ddd, hh, st4, hr, pad2(yy));
        } else if (providerId == QStringLiteral("earthscope")) {
            // EarthScope / GAGE (UNAVCO) daily 15s RINEX 2 obs:
            // https://data.unavco.org/archive/gnss/rinex/obs/YYYY/DDD/ssssDDD0.YYo.Z
            urlStr = QStringLiteral("https://data.unavco.org/archive/gnss/rinex/obs/%1/%2/%3%4")
                             .arg(year)
                             .arg(ddd, st4, ddd + QStringLiteral("0.") + pad2(yy) + QStringLiteral("o.gz"));
        }

        if (!urlStr.isEmpty() && !seen.contains(urlStr)) {
            seen.insert(urlStr);
            urls.append(QUrl(urlStr));
        }
        cursor = cursor.addSecs(3600);
    }
    return urls;
}

//================================================================================
QList<QUrl> CorsDownloader::buildNavUrls(const QString& providerId,
                                         const QDateTime& utcStart,
                                         const QDateTime& utcEnd) {
    QList<QUrl> urls;
    if (!utcStart.isValid() || !utcEnd.isValid()) return urls;

    const QDate startDate = utcStart.toUTC().date();
    const QDate endDate = std::max(startDate, utcEnd.toUTC().date());
    QSet<QString> seen;

    for (QDate d = startDate; d <= endDate; d = d.addDays(1)) {
        const int year = d.year();
        const int yy = year % 100;
        const QString ddd = pad3(d.dayOfYear());

        const QString brdcFile = QStringLiteral("brdc") + ddd + QStringLiteral("0.") + pad2(yy) + QStringLiteral("n.gz");
        QString urlStr;
        if (providerId == QStringLiteral("noaa")) {
            // Combined broadcast ephemeris on NOAA CORS S3:
            urlStr = QStringLiteral("https://noaa-cors-pds.s3.amazonaws.com/rinex/%1/%2/%3")
                             .arg(year)
                             .arg(ddd, brdcFile);
        } else if (providerId == QStringLiteral("bkg") || providerId == QStringLiteral("earthscope")) {
            urlStr = QStringLiteral("https://igs.bkg.bund.de/root_ftp/IGS/BRDC/%1/%2/%3")
                             .arg(year)
                             .arg(ddd, brdcFile);
        } else if (providerId == QStringLiteral("ga")) {
            urlStr = QStringLiteral("https://data.gnss.ga.gov.au/docs/rinex/daily/%1/%2/%3")
                             .arg(year)
                             .arg(ddd, brdcFile);
        }

        if (!urlStr.isEmpty() && !seen.contains(urlStr)) {
            seen.insert(urlStr);
            urls.append(QUrl(urlStr));
        }
    }
    return urls;
}

//================================================================================
QByteArray CorsDownloader::gunzip(const QByteArray& compressed) {
    if (compressed.isEmpty()) return {};
    if (!isGzipData(compressed)) return compressed;

    z_stream strm{};
    strm.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(compressed.constData()));
    strm.avail_in = static_cast<uInt>(compressed.size());

    if (inflateInit2(&strm, 16 + MAX_WBITS) != Z_OK) {
        return {};
    }

    QByteArray out;
    char buf[16384];
    int ret = Z_OK;
    while (ret == Z_OK) {
        strm.next_out = reinterpret_cast<Bytef*>(buf);
        strm.avail_out = sizeof(buf);
        ret = inflate(&strm, Z_NO_FLUSH);
        if (ret != Z_OK && ret != Z_STREAM_END) {
            inflateEnd(&strm);
            return {};
        }
        const std::size_t produced = sizeof(buf) - strm.avail_out;
        out.append(buf, static_cast<qsizetype>(produced));
    }
    inflateEnd(&strm);
    return out;
}

//================================================================================
void CorsDownloader::start(const CorsDownloadRequest& request) {
    m_cancelled = false;
    m_queue.clear();
    m_result = CorsDownloadResult{};
    m_outputDir = request.outputDir;

    if (request.providerId == QStringLiteral("custom")) {
        m_result.ok = false;
        m_result.error = QStringLiteral(
                "Custom URL / API key downloading is not yet implemented. "
                "Please select a public CORS provider or local base files.");
        emit finished(m_result);
        return;
    }

    if (request.stationId.trimmed().size() < 4) {
        m_result.ok = false;
        m_result.error = QStringLiteral("Please enter a valid 4-character CORS station ID.");
        emit finished(m_result);
        return;
    }

    QDir().mkpath(m_outputDir);

    const QList<QUrl> obsUrls =
            buildObsUrls(request.providerId, request.stationId, request.utcStart, request.utcEnd);
    const QList<QUrl> navUrls =
            buildNavUrls(request.providerId, request.utcStart, request.utcEnd);

    for (const QUrl& u : obsUrls) m_queue.append({u, false});
    for (const QUrl& u : navUrls) m_queue.append({u, true});

    if (m_queue.isEmpty()) {
        m_result.ok = false;
        m_result.error = QStringLiteral("No download URLs could be generated for the selected time range.");
        emit finished(m_result);
        return;
    }

    fetchNext();
}

//================================================================================
void CorsDownloader::cancel() {
    m_cancelled = true;
    m_queue.clear();
}

//================================================================================
void CorsDownloader::fetchNext() {
    if (m_cancelled) {
        m_result.ok = false;
        m_result.error = QStringLiteral("Download cancelled.");
        emit finished(m_result);
        return;
    }

    if (m_queue.isEmpty()) {
        m_result.ok = !m_result.obsFiles.isEmpty();
        if (!m_result.ok && m_result.error.isEmpty()) {
            m_result.error = QStringLiteral("No base observation files could be downloaded for that station/time.");
        }
        emit finished(m_result);
        return;
    }

    const PendingItem item = m_queue.takeFirst();
    emit progress(QStringLiteral("Downloading %1...").arg(item.url.fileName()));

    QNetworkRequest req(item.url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("PointCollector/0.1"));

    QNetworkReply* reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, item]() {
        reply->deleteLater();
        if (m_cancelled) {
            fetchNext();
            return;
        }

        if (reply->error() != QNetworkReply::NoError) {
            if (!item.isNav) {
                m_result.error = QStringLiteral("Failed to download %1: %2")
                                         .arg(item.url.fileName(), reply->errorString());
            }
            fetchNext();
            return;
        }

        QByteArray data = reply->readAll();
        QString fileName = item.url.fileName();
        if (fileName.endsWith(QStringLiteral(".gz"), Qt::CaseInsensitive)) {
            const QByteArray unpacked = gunzip(data);
            if (!unpacked.isEmpty()) {
                data = unpacked;
                fileName.chop(3);
            }
        }

        const QString outPath = QDir(m_outputDir).filePath(fileName);
        QFile file(outPath);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(data);
            file.close();
            if (item.isNav) {
                m_result.navFiles.append(outPath);
            } else {
                m_result.obsFiles.append(outPath);
            }
        }
        fetchNext();
    });
}
