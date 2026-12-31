#include "CorsDownloader.h"

#include "HatanakaDecoder.h"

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

//================================================================================
// One line per failed download, with the URL and the HTTP status when there is one.
QString describeDownloadFailure(const QUrl& url, bool isNav, int httpStatus, const QString& detail) {
    const QString kind = isNav ? QStringLiteral("navigation") : QStringLiteral("observation");
    if (httpStatus == 404) {
        return QStringLiteral("HTTP 404 (not found) for %1 file %2. The file may not be published yet, "
                              "or the station has no data for that day.")
                .arg(kind, url.toString());
    }
    const QString reason = httpStatus > 0 ? QStringLiteral("HTTP %1").arg(httpStatus) : detail;
    return QStringLiteral("Could not download %1 file %2: %3").arg(kind, url.toString(), reason);
}

//================================================================================
QString summarizeFailures(const QStringList& failures) {
    if (failures.isEmpty()) {
        return QStringLiteral("No base observation files could be downloaded for that station/time.");
    }
    constexpr int kMaxShown = 5;
    QStringList shown = failures.mid(0, kMaxShown);
    if (failures.size() > kMaxShown) {
        shown.append(QStringLiteral("...and %1 more.").arg(failures.size() - kMaxShown));
    }
    return shown.join(QLatin1Char('\n'));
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
QList<CorsStation> CorsDownloader::builtInStations(const QString& providerId) {
    static const QList<CorsStation> kAll = {
            // IGS / BKG (Global, including Middle East & Europe)
            {QStringLiteral("ramo"), QStringLiteral("Mitzpe Ramon"), QStringLiteral("Israel"), QStringLiteral("bkg"), 30.5976, 34.7631, 50.0},
            {QStringLiteral("bshm"), QStringLiteral("Haifa Technion"), QStringLiteral("Israel"), QStringLiteral("bkg"), 32.7790, 35.0230, 50.0},
            {QStringLiteral("drag"), QStringLiteral("Metzoki Dragot"), QStringLiteral("Israel"), QStringLiteral("bkg"), 31.5932, 35.3921, 50.0},
            {QStringLiteral("nico"), QStringLiteral("Nicosia"), QStringLiteral("Cyprus"), QStringLiteral("bkg"), 35.1410, 33.3964, 50.0},
            {QStringLiteral("zimm"), QStringLiteral("Zimmerwald"), QStringLiteral("Switzerland"), QStringLiteral("bkg"), 46.8771, 7.4653, 50.0},
            {QStringLiteral("wtza"), QStringLiteral("Wettzell"), QStringLiteral("Germany"), QStringLiteral("bkg"), 49.1442, 12.8789, 50.0},
            {QStringLiteral("pots"), QStringLiteral("Potsdam"), QStringLiteral("Germany"), QStringLiteral("bkg"), 52.3793, 13.0661, 50.0},
            {QStringLiteral("hers"), QStringLiteral("Hailsham"), QStringLiteral("UK"), QStringLiteral("bkg"), 50.8673, 0.3363, 50.0},
            {QStringLiteral("tlse"), QStringLiteral("Toulouse"), QStringLiteral("France"), QStringLiteral("bkg"), 43.5607, 1.4809, 50.0},
            {QStringLiteral("mate"), QStringLiteral("Matera"), QStringLiteral("Italy"), QStringLiteral("bkg"), 40.6491, 16.7045, 50.0},
            {QStringLiteral("vill"), QStringLiteral("Villafranca"), QStringLiteral("Spain"), QStringLiteral("bkg"), 40.4436, -3.9520, 50.0},
            {QStringLiteral("onsa"), QStringLiteral("Onsala"), QStringLiteral("Sweden"), QStringLiteral("bkg"), 57.3953, 11.9255, 50.0},

            // NOAA CORS (US)
            {QStringLiteral("zny1"), QStringLiteral("New York (Islip)"), QStringLiteral("USA"), QStringLiteral("noaa"), 40.7939, -73.0994, 50.0},
            {QStringLiteral("npri"), QStringLiteral("Newport"), QStringLiteral("USA"), QStringLiteral("noaa"), 41.5094, -71.3264, 50.0},
            {QStringLiteral("gode"), QStringLiteral("Greenbelt (GSFC)"), QStringLiteral("USA"), QStringLiteral("noaa"), 39.0217, -76.8268, 50.0},
            {QStringLiteral("txhe"), QStringLiteral("Houston"), QStringLiteral("USA"), QStringLiteral("noaa"), 29.7568, -95.3677, 50.0},
            {QStringLiteral("p222"), QStringLiteral("San Francisco Bay"), QStringLiteral("USA"), QStringLiteral("noaa"), 37.5393, -122.0830, 50.0},
            {QStringLiteral("jplm"), QStringLiteral("Pasadena (JPL)"), QStringLiteral("USA"), QStringLiteral("noaa"), 34.2048, -118.1732, 50.0},
            {QStringLiteral("seat"), QStringLiteral("Seattle"), QStringLiteral("USA"), QStringLiteral("noaa"), 47.6540, -122.3095, 50.0},
            {QStringLiteral("amc4"), QStringLiteral("Colorado Springs"), QStringLiteral("USA"), QStringLiteral("noaa"), 38.8031, -104.5246, 50.0},

            // EarthScope / GAGE (UNAVCO)
            {QStringLiteral("p222"), QStringLiteral("Fremont (Bay Area)"), QStringLiteral("USA"), QStringLiteral("earthscope"), 37.5393, -122.0830, 50.0},
            {QStringLiteral("p494"), QStringLiteral("San Diego"), QStringLiteral("USA"), QStringLiteral("earthscope"), 32.7597, -117.1319, 50.0},
            {QStringLiteral("p401"), QStringLiteral("Portland"), QStringLiteral("USA"), QStringLiteral("earthscope"), 45.5231, -122.6765, 50.0},
            {QStringLiteral("algo"), QStringLiteral("Algonquin Park"), QStringLiteral("Canada"), QStringLiteral("earthscope"), 45.9558, -78.0714, 50.0},
            {QStringLiteral("drao"), QStringLiteral("Penticton"), QStringLiteral("Canada"), QStringLiteral("earthscope"), 49.3226, -119.6250, 50.0},
            {QStringLiteral("bogi"), QStringLiteral("Bogota"), QStringLiteral("Colombia"), QStringLiteral("earthscope"), 4.6400, -74.0800, 50.0},

            // Geoscience Australia
            {QStringLiteral("sydn"), QStringLiteral("Sydney"), QStringLiteral("Australia"), QStringLiteral("ga"), -33.7809, 151.1504, 50.0},
            {QStringLiteral("melb"), QStringLiteral("Melbourne"), QStringLiteral("Australia"), QStringLiteral("ga"), -37.8136, 144.9631, 50.0},
            {QStringLiteral("tid1"), QStringLiteral("Tidbinbilla (Canberra)"), QStringLiteral("Australia"), QStringLiteral("ga"), -35.3992, 148.9800, 50.0},
            {QStringLiteral("pert"), QStringLiteral("Perth"), QStringLiteral("Australia"), QStringLiteral("ga"), -31.8020, 115.8853, 50.0},
            {QStringLiteral("alby"), QStringLiteral("Albany"), QStringLiteral("Australia"), QStringLiteral("ga"), -34.9513, 117.8101, 50.0},
            {QStringLiteral("hob2"), QStringLiteral("Hobart"), QStringLiteral("Australia"), QStringLiteral("ga"), -42.8047, 147.4387, 50.0},
    };

    QList<CorsStation> out;
    for (const CorsStation& s : kAll) {
        if (providerId.isEmpty() || s.providerId == providerId) {
            out.append(s);
        }
    }
    return out;
}

//================================================================================
QList<CorsStation> CorsDownloader::parseIgsNetworkCsv(const QByteArray& csvData, const QString& providerId) {
    QList<CorsStation> stations;
    const QList<QByteArray> lines = csvData.split('\n');
    if (lines.size() < 2) {
        return stations;
    }

    // Header row: find Site Name, Latitude, Longitude, Country/Region columns flexibly.
    const QStringList header = QString::fromUtf8(lines[0]).trimmed().split(QLatin1Char(','));
    int colId = 0;
    int colLat = -1;
    int colLon = -1;
    int colCity = -1;
    int colCountry = -1;
    for (int i = 0; i < header.size(); ++i) {
        const QString h = header[i].trimmed().toLower();
        if (h.contains(QStringLiteral("site")) || h == QStringLiteral("id") || h == QStringLiteral("station")) {
            colId = i;
        }
        else if (h.startsWith(QStringLiteral("lat"))) {
            colLat = i;
        }
        else if (h.startsWith(QStringLiteral("lon"))) {
            colLon = i;
        }
        else if (h.contains(QStringLiteral("city")) || h.contains(QStringLiteral("name"))) {
            colCity = i;
        }
        else if (h.contains(QStringLiteral("country"))) {
            colCountry = i;
        }
    }
    if (colLat < 0 || colLon < 0) {
        return stations;
    }

    QSet<QString> seen;
    for (int r = 1; r < lines.size(); ++r) {
        const QString line = QString::fromUtf8(lines[r]).trimmed();
        if (line.isEmpty()) {
            continue;
        }
        const QStringList cols = line.split(QLatin1Char(','));
        const int maxCol = std::max({colId, colLat, colLon, colCity, colCountry});
        if (cols.size() <= maxCol) {
            continue;
        }

        const QString id4 = cols[colId].trimmed().left(4).toLower();
        if (id4.size() < 4 || seen.contains(id4)) {
            continue;
        }

        bool okLat = false, okLon = false;
        const double lat = cols[colLat].trimmed().toDouble(&okLat);
        const double lon = cols[colLon].trimmed().toDouble(&okLon);
        if (okLat == false || okLon == false || lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
            continue;
        }

        seen.insert(id4);
        CorsStation st;
        st.id = id4;
        st.name = (colCity >= 0 && cols[colCity].trimmed().isEmpty() == false) ? cols[colCity].trimmed() : id4.toUpper();
        st.country = (colCountry >= 0) ? cols[colCountry].trimmed() : QString();
        st.providerId = providerId;
        st.lat = lat;
        st.lon = lon;
        st.coverageRadiusKm = 50.0;
        stations.append(st);
    }
    return stations;
}

//================================================================================
void CorsDownloader::fetchStationCatalog(const QString& providerId) {
    // No verified live station-list endpoint yet (the previously guessed IGSNetwork.csv URL returns 404),
    // so the built-in catalog is returned. parseIgsNetworkCsv() is ready for a real CSV source.
    emit stationCatalogReady(builtInStations(providerId),
                             QStringLiteral("Live station list is not available yet; showing built-in stations."));
}

//================================================================================
QString CorsDownloader::gpsHourLetter(int utcHour) {
    if (utcHour < 0 || utcHour > 23) {
        return QStringLiteral("a");
    }
    return QString(QChar('a' + utcHour));
}

//================================================================================
QList<QUrl> CorsDownloader::buildObsUrls(const QString& providerId,
                                         const QString& stationId,
                                         const QDateTime& utcStart,
                                         const QDateTime& utcEnd) {
    QList<QUrl> urls;
    const QString st = stationId.trimmed().toLower();
    if (st.size() < 4 || utcStart.isValid() == false || utcEnd.isValid() == false) {
        return urls;
    }

    const QDateTime startUtc = utcStart.toUTC();
    const QDateTime endUtc = utcEnd.toUTC();
    const QDateTime endClamped = endUtc < startUtc ? startUtc : endUtc;

    // Daily 30 s files (verified layouts):
    //   NOAA: https://noaa-cors-pds.s3.amazonaws.com/rinex/YYYY/DDD/ssss/ssssDDD0.YYo.gz  (plain RINEX 2)
    //   BKG:  https://igs.bkg.bund.de/root_ftp/IGS/obs/YYYY/DDD/ssssDDD0.YYd.gz          (Hatanaka RINEX 2)
    // Other providers return no URLs here; start() reports why.
    const bool isNoaa = providerId == QStringLiteral("noaa");
    const bool isBkg = providerId == QStringLiteral("bkg");
    if (isNoaa == false && isBkg == false) {
        return urls;
    }

    QSet<QString> seen;
    const QString st4 = st.left(4);
    const QDate startDate = startUtc.date();
    const QDate endDate = std::max(startDate, endClamped.date());
    for (QDate d = startDate; d <= endDate; d = d.addDays(1)) {
        const QString ddd = pad3(d.dayOfYear());
        const QString yy = pad2(d.year() % 100);
        const QString yearDir = QString::number(d.year()) + QLatin1Char('/') + ddd + QLatin1Char('/');
        const QString fileName = st4 + ddd + QStringLiteral("0.") + yy + (isNoaa ? QStringLiteral("o.gz") : QStringLiteral("d.gz"));
        const QString urlStr = (isNoaa ? QStringLiteral("https://noaa-cors-pds.s3.amazonaws.com/rinex/")
                                       : QStringLiteral("https://igs.bkg.bund.de/root_ftp/IGS/obs/")) +
                               yearDir + (isNoaa ? st4 + QLatin1Char('/') : QString()) + fileName;
        if (seen.contains(urlStr) == false) {
            seen.insert(urlStr);
            urls.append(QUrl(urlStr));
        }
    }
    return urls;
}

//================================================================================
QList<QUrl> CorsDownloader::buildNavUrls(const QString& providerId,
                                         const QDateTime& utcStart,
                                         const QDateTime& utcEnd) {
    QList<QUrl> urls;
    if (utcStart.isValid() == false || utcEnd.isValid() == false) {
        return urls;
    }

    const QDate startDate = utcStart.toUTC().date();
    const QDate endDate = std::max(startDate, utcEnd.toUTC().date());
    QSet<QString> seen;

    for (QDate d = startDate; d <= endDate; d = d.addDays(1)) {
        const int year = d.year();
        const QString ddd = pad3(d.dayOfYear());

        // IGS merged multi-GNSS broadcast ephemeris, daily, plain RINEX 3 (no login, verified):
        // https://igs.bkg.bund.de/root_ftp/IGS/BRDC/YYYY/DDD/BRDC00IGS_R_YYYYDDD0000_01D_MN.rnx.gz
        const QString urlStr = QStringLiteral("https://igs.bkg.bund.de/root_ftp/IGS/BRDC/") +
                               QString::number(year) + QLatin1Char('/') + ddd + QLatin1Char('/') +
                               QStringLiteral("BRDC00IGS_R_") + QString::number(year) + ddd +
                               QStringLiteral("0000_01D_MN.rnx.gz");
        if (seen.contains(urlStr) == false) {
            seen.insert(urlStr);
            urls.append(QUrl(urlStr));
        }
    }
    return urls;
}

//================================================================================
QByteArray CorsDownloader::gunzip(const QByteArray& compressed) {
    if (compressed.isEmpty()) {
        return {};
    }
    if (isGzipData(compressed) == false) {
        return compressed;
    }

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
    m_failures.clear();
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

    if (obsUrls.isEmpty()) {
        m_result.ok = false;
        m_result.error = QStringLiteral(
                "%1 has no supported observation source in this app yet (EarthScope needs a login; the GA "
                "path is not verified). Use NOAA CORS, IGS / BKG, or Local Base File(s).")
                                 .arg(request.providerId.toUpper());
        emit finished(m_result);
        return;
    }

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
        m_result.ok = m_result.obsFiles.isEmpty() == false;
        if (m_result.ok) {
            m_result.error.clear();
        } else {
            m_result.error = summarizeFailures(m_failures);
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
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            m_failures.append(describeDownloadFailure(item.url, item.isNav, httpStatus, reply->errorString()));
            fetchNext();
            return;
        }

        QByteArray data = reply->readAll();
        QString fileName = item.url.fileName();
        if (fileName.endsWith(QStringLiteral(".gz"), Qt::CaseInsensitive)) {
            const QByteArray unpacked = gunzip(data);
            if (unpacked.isEmpty() == false) {
                data = unpacked;
                fileName.chop(3);
            }
        }

        const QString outPath = QDir(m_outputDir).filePath(fileName);
        QFile file(outPath);
        if (file.open(QIODevice::WriteOnly) == false) {
            m_failures.append(QStringLiteral("Could not write %1").arg(outPath));
            fetchNext();
            return;
        }
        file.write(data);
        file.close();

        QString finalPath = outPath;
        if (HatanakaDecoder::isCompressedObsFile(outPath)) {
            // Restore the RINEX observation file and drop the compressed copy.
            const QString restored = HatanakaDecoder::restoredPathFor(outPath);
            QString decodeError;
            if (HatanakaDecoder::decompressFile(outPath, restored, &decodeError)) {
                QFile::remove(outPath);
                finalPath = restored;
            } else {
                m_failures.append(QStringLiteral("Could not decode %1: %2").arg(fileName, decodeError));
                fetchNext();
                return;
            }
        }

        if (item.isNav) {
            m_result.navFiles.append(finalPath);
        } else {
            m_result.obsFiles.append(finalPath);
        }
        fetchNext();
    });
}
