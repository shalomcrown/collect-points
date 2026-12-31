#include "TileCache.h"
#include "point_collector_version.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>

//================================================================================
TileCache::TileCache(QObject* parent)
    : QObject(parent),
      m_memoryCache(256),
      m_cacheRoot(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/tiles")) {}

//================================================================================
QString TileCache::makeKey(const QString& sourceId, int z, int x, int y) {
    return QStringLiteral("%1/%2/%3/%4").arg(sourceId).arg(z).arg(x).arg(y);
}

//================================================================================
QString TileCache::diskPath(const QString& sourceId, int z, int x, int y) const {
    return QStringLiteral("%1/%2/%3/%4/%5.tile").arg(m_cacheRoot, sourceId).arg(z).arg(x).arg(y);
}

//================================================================================
void TileCache::clearMemoryCache() {
    m_memoryCache.clear();
    m_failed.clear();
}

//================================================================================
const QPixmap* TileCache::cachedTile(const TileSource& source, int z, int x, int y) {
    const QString key = makeKey(source.id, z, x, y);
    if (const QPixmap* cached = m_memoryCache.object(key)) {
        return cached;
    }

    const QString path = diskPath(source.id, z, x, y);
    if (QFileInfo::exists(path)) {
        auto* pixmap = new QPixmap();
        if (pixmap->load(path) && pixmap->isNull() == false) {
            m_memoryCache.insert(key, pixmap);
            return m_memoryCache.object(key);
        }
        delete pixmap;
    }
    return nullptr;
}

//================================================================================
const QPixmap* TileCache::requestTile(const TileSource& source, int z, int x, int y) {
    if (const QPixmap* cached = cachedTile(source, z, x, y)) {
        return cached;
    }

    const QString key = makeKey(source.id, z, x, y);
    if (m_inFlight.contains(key) || m_failed.contains(key)) {
        return nullptr;
    }

    const QString path = diskPath(source.id, z, x, y);

    const QUrl url = source.tileUrl(z, x, y);
    if (url.isValid() == false) {
        return nullptr;
    }

    m_inFlight.insert(key);
    QNetworkRequest request(url);
    request.setHeader(
            QNetworkRequest::UserAgentHeader,
            QStringLiteral("point-collector/%1").arg(QStringLiteral(POINT_COLLECTOR_VERSION)));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply* reply = m_network.get(request);
    const QString sourceId = source.id;
    connect(reply, &QNetworkReply::finished, this, [this, reply, key, path, sourceId, z, x, y]() {
        m_inFlight.remove(key);
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 400 || status == 404 || status == 410) {
                m_failed.insert(key);
            }
            qWarning() << "Tile request failed" << reply->url().toString() << reply->errorString();
            return;
        }
        const QByteArray bytes = reply->readAll();
        auto* pixmap = new QPixmap();
        if (pixmap->loadFromData(bytes) == false || pixmap->isNull()) {
            qWarning() << "Tile decode failed" << reply->url().toString();
            delete pixmap;
            return;
        }

        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(bytes);
        }

        m_memoryCache.insert(key, pixmap);
        emit tileReady(sourceId, z, x, y);
    });

    return nullptr;
}
