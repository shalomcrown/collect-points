#pragma once

#include "TileSource.h"

#include <QCache>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QString>

//================================================================================
class TileCache : public QObject {
    Q_OBJECT

public:
    explicit TileCache(QObject* parent = nullptr);

    const QPixmap* requestTile(const TileSource& source, int z, int x, int y);
    // Returns a tile from memory or disk without starting a network request.
    const QPixmap* cachedTile(const TileSource& source, int z, int x, int y);
    void clearMemoryCache();

signals:
    void tileReady(const QString& sourceId, int z, int x, int y);

private:
    static QString makeKey(const QString& sourceId, int z, int x, int y);
    QString diskPath(const QString& sourceId, int z, int x, int y) const;

    QNetworkAccessManager m_network;
    QCache<QString, QPixmap> m_memoryCache;
    QSet<QString> m_inFlight;
    QSet<QString> m_failed;
    QString m_cacheRoot;
};
