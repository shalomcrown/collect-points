#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <vector>

class QNetworkAccessManager;

//================================================================================
struct CorsProvider {
    QString id;           // "noaa", "bkg", "ga", "custom"
    QString name;         // display name
    QString region;       // "US / Global", "Europe / Global", etc.
    QString hint;         // station ID hint
    bool requiresAuth = false;
    bool stubbed = false;
};

//================================================================================
struct CorsStation {
    QString id;                  // 4-char station ID (lowercase, e.g. "ramo", "zimm")
    QString name;                // city / site name
    QString country;
    QString providerId;          // "noaa", "bkg", "earthscope", "ga"
    double lat = 0.0;
    double lon = 0.0;
    double coverageRadiusKm = 50.0;
};

//================================================================================
struct CorsDownloadRequest {
    QString providerId;
    QString stationId;     // 4-char or 9-char station ID (e.g. "ZIMM" or "ALGO")
    QDateTime utcStart;
    QDateTime utcEnd;
    QString outputDir;
    QString customUrl;     // stubbed for future use
    QString customApiKey;  // stubbed for future use
};

//================================================================================
struct CorsDownloadResult {
    bool ok = false;
    QStringList obsFiles;
    QStringList navFiles;
    QString error;
};

//================================================================================
// Downloads public CORS / IGS RINEX base observations and navigation files
// covering a UTC time window. Custom URL / API key is stubbed for future use.
class CorsDownloader : public QObject {
    Q_OBJECT

public:
    explicit CorsDownloader(QObject* parent = nullptr);

    static std::vector<CorsProvider> providers();
    static QList<CorsStation> builtInStations(const QString& providerId);
    static QList<CorsStation> parseIgsNetworkCsv(const QByteArray& csvData, const QString& providerId);
    static QString gpsHourLetter(int utcHour);  // 0..23 -> "a".."x"
    static QList<QUrl> buildObsUrls(const QString& providerId,
                                    const QString& stationId,
                                    const QDateTime& utcStart,
                                    const QDateTime& utcEnd);
    static QList<QUrl> buildNavUrls(const QString& providerId,
                                    const QDateTime& utcStart,
                                    const QDateTime& utcEnd);

    // Decompresses a gzip (.gz) payload; returns empty QByteArray on failure.
    static QByteArray gunzip(const QByteArray& compressed);

    void start(const CorsDownloadRequest& request);
    void fetchStationCatalog(const QString& providerId);
    void cancel();

signals:
    void progress(const QString& message);
    void finished(const CorsDownloadResult& result);
    void stationCatalogReady(const QList<CorsStation>& stations, const QString& error);

private:
    void fetchNext();

    struct PendingItem {
        QUrl url;
        bool isNav = false;
    };

    QNetworkAccessManager* m_nam = nullptr;
    QString m_outputDir;
    QList<PendingItem> m_queue;
    QStringList m_failures;  // one line per failed download, decode, or write
    CorsDownloadResult m_result;
    bool m_cancelled = false;
};
