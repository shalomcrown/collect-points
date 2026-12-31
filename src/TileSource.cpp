#include "TileSource.h"
#include "GeoCoord.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QUrlQuery>

namespace {

constexpr auto kCustomSourcesKey = "map/customTileSources";
constexpr auto kActiveSourceIdKey = "map/activeTileSourceId";

}  // namespace

//================================================================================
QUrl TileSource::tileUrl(int z, int x, int y) const {
    if (type == TileSourceType::Xyz) {
        QString url = urlTemplate;
        url.replace(QStringLiteral("{z}"), QString::number(z));
        url.replace(QStringLiteral("{x}"), QString::number(x));
        url.replace(QStringLiteral("{y}"), QString::number(y));
        return QUrl(url);
    }

    const GeoBBox bbox = Geo::tileToWgs84BBox(z, x, y);
    QUrl url(urlTemplate);
    QUrlQuery query(url);
    query.addQueryItem(QStringLiteral("SERVICE"), QStringLiteral("WCS"));
    query.addQueryItem(QStringLiteral("REQUEST"), QStringLiteral("GetCoverage"));
    const QString version = wcsVersion.isEmpty() ? QStringLiteral("2.0.1") : wcsVersion;
    query.addQueryItem(QStringLiteral("VERSION"), version);

    if (version.startsWith(QStringLiteral("2."))) {
        query.addQueryItem(QStringLiteral("COVERAGEID"), coverageId);
        query.addQueryItem(QStringLiteral("FORMAT"), format.isEmpty() ? QStringLiteral("image/png") : format);
        query.addQueryItem(
                QStringLiteral("SUBSET"),
                QStringLiteral("Long(%1,%2)")
                        .arg(bbox.minLon, 0, 'f', 8)
                        .arg(bbox.maxLon, 0, 'f', 8));
        query.addQueryItem(
                QStringLiteral("SUBSET"),
                QStringLiteral("Lat(%1,%2)")
                        .arg(bbox.minLat, 0, 'f', 8)
                        .arg(bbox.maxLat, 0, 'f', 8));
        query.addQueryItem(QStringLiteral("SCALESIZE"), QStringLiteral("Long(256),Lat(256)"));
    } else {
        query.addQueryItem(QStringLiteral("COVERAGE"), coverageId);
        query.addQueryItem(QStringLiteral("CRS"), QStringLiteral("EPSG:4326"));
        query.addQueryItem(
                QStringLiteral("BBOX"),
                QStringLiteral("%1,%2,%3,%4")
                        .arg(bbox.minLon, 0, 'f', 8)
                        .arg(bbox.minLat, 0, 'f', 8)
                        .arg(bbox.maxLon, 0, 'f', 8)
                        .arg(bbox.maxLat, 0, 'f', 8));
        query.addQueryItem(QStringLiteral("WIDTH"), QStringLiteral("256"));
        query.addQueryItem(QStringLiteral("HEIGHT"), QStringLiteral("256"));
        query.addQueryItem(QStringLiteral("FORMAT"), format.isEmpty() ? QStringLiteral("image/png") : format);
    }

    url.setQuery(query);
    return url;
}

//================================================================================
QVector<TileSource> TileSourceRegistry::builtinSources() {
    return {
        TileSource{
            .id = QStringLiteral("osm"),
            .name = QStringLiteral("OpenStreetMap"),
            .type = TileSourceType::Xyz,
            .urlTemplate = QStringLiteral("https://tile.openstreetmap.org/{z}/{x}/{y}.png"),
            .minZoom = 0,
            .maxZoom = 19,
            .attribution = QStringLiteral("© OpenStreetMap contributors"),
            .builtin = true,
        },
        TileSource{
            .id = QStringLiteral("opentopomap"),
            .name = QStringLiteral("OpenTopoMap"),
            .type = TileSourceType::Xyz,
            .urlTemplate = QStringLiteral("https://tile.opentopomap.org/{z}/{x}/{y}.png"),
            .minZoom = 0,
            .maxZoom = 17,
            .attribution = QStringLiteral("© OpenTopoMap (CC-BY-SA)"),
            .builtin = true,
        },
        TileSource{
            .id = QStringLiteral("esri-imagery"),
            .name = QStringLiteral("Esri World Imagery"),
            .type = TileSourceType::Xyz,
            .urlTemplate = QStringLiteral(
                    "https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/{z}/{y}/{x}"),
            .minZoom = 0,
            .maxZoom = 19,
            .attribution = QStringLiteral("© Esri"),
            .builtin = true,
        },
        TileSource{
            .id = QStringLiteral("carto-positron"),
            .name = QStringLiteral("CartoDB Positron"),
            .type = TileSourceType::Xyz,
            .urlTemplate = QStringLiteral("https://basemaps.cartocdn.com/light_all/{z}/{x}/{y}.png"),
            .minZoom = 0,
            .maxZoom = 19,
            .attribution = QStringLiteral("© OpenStreetMap contributors © CARTO"),
            .builtin = true,
        },
    };
}

//================================================================================
QVector<TileSource> TileSourceRegistry::loadAll() {
    QVector<TileSource> result = builtinSources();
    QSettings settings;
    const QByteArray raw = settings.value(kCustomSourcesKey).toByteArray();
    if (raw.isEmpty()) {
        return result;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(raw);
    if (doc.isArray() == false) {
        return result;
    }

    for (const QJsonValue& val : doc.array()) {
        if (val.isObject() == false) {
            continue;
        }
        const QJsonObject obj = val.toObject();
        TileSource src;
        src.id = obj.value(QStringLiteral("id")).toString();
        src.name = obj.value(QStringLiteral("name")).toString();
        src.type = obj.value(QStringLiteral("type")).toString() == QStringLiteral("wcs")
                           ? TileSourceType::Wcs
                           : TileSourceType::Xyz;
        src.urlTemplate = obj.value(QStringLiteral("urlTemplate")).toString();
        src.coverageId = obj.value(QStringLiteral("coverageId")).toString();
        src.wcsVersion = obj.value(QStringLiteral("wcsVersion")).toString(QStringLiteral("2.0.1"));
        src.format = obj.value(QStringLiteral("format")).toString(QStringLiteral("image/png"));
        src.minZoom = obj.value(QStringLiteral("minZoom")).toInt(0);
        src.maxZoom = obj.value(QStringLiteral("maxZoom")).toInt(19);
        src.attribution = obj.value(QStringLiteral("attribution")).toString();
        src.builtin = false;
        if (src.id.isEmpty() == false && src.name.isEmpty() == false && src.urlTemplate.isEmpty() == false) {
            result.push_back(src);
        }
    }
    return result;
}

//================================================================================
void TileSourceRegistry::saveCustomSources(const QVector<TileSource>& allSources) {
    QJsonArray array;
    for (const TileSource& src : allSources) {
        if (src.builtin) {
            continue;
        }
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), src.id);
        obj.insert(QStringLiteral("name"), src.name);
        obj.insert(
                QStringLiteral("type"),
                src.type == TileSourceType::Wcs ? QStringLiteral("wcs") : QStringLiteral("xyz"));
        obj.insert(QStringLiteral("urlTemplate"), src.urlTemplate);
        obj.insert(QStringLiteral("coverageId"), src.coverageId);
        obj.insert(QStringLiteral("wcsVersion"), src.wcsVersion);
        obj.insert(QStringLiteral("format"), src.format);
        obj.insert(QStringLiteral("minZoom"), src.minZoom);
        obj.insert(QStringLiteral("maxZoom"), src.maxZoom);
        obj.insert(QStringLiteral("attribution"), src.attribution);
        array.append(obj);
    }

    QSettings settings;
    settings.setValue(kCustomSourcesKey, QJsonDocument(array).toJson(QJsonDocument::Compact));
    settings.sync();
}

//================================================================================
QString TileSourceRegistry::loadActiveSourceId() {
    QSettings settings;
    return settings.value(kActiveSourceIdKey, QStringLiteral("osm")).toString();
}

//================================================================================
void TileSourceRegistry::saveActiveSourceId(const QString& id) {
    QSettings settings;
    settings.setValue(kActiveSourceIdKey, id);
    settings.sync();
}

//================================================================================
TileSource TileSourceRegistry::findByIdOrDefault(const QVector<TileSource>& sources, const QString& id) {
    for (const TileSource& src : sources) {
        if (src.id == id) {
            return src;
        }
    }
    if (sources.isEmpty() == false) {
        return sources.front();
    }
    return builtinSources().front();
}
