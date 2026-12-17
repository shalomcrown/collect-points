#pragma once

#include <QString>
#include <QUrl>
#include <QVector>

//================================================================================
enum class TileSourceType {
    Xyz,
    Wcs,
};

//================================================================================
struct TileSource {
    QString id;
    QString name;
    TileSourceType type = TileSourceType::Xyz;
    QString urlTemplate;
    QString coverageId;
    QString wcsVersion = QStringLiteral("2.0.1");
    QString format = QStringLiteral("image/png");
    int minZoom = 0;
    int maxZoom = 19;
    QString attribution;
    bool builtin = false;

    QUrl tileUrl(int z, int x, int y) const;
};

//================================================================================
class TileSourceRegistry {
public:
    static QVector<TileSource> builtinSources();
    static QVector<TileSource> loadAll();
    static void saveCustomSources(const QVector<TileSource>& allSources);

    static QString loadActiveSourceId();
    static void saveActiveSourceId(const QString& id);
    static TileSource findByIdOrDefault(const QVector<TileSource>& sources, const QString& id);
};
