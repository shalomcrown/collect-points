#include "TileSource.h"

#include <QUrlQuery>

#include <gtest/gtest.h>

//================================================================================
TEST(TileSourceTest, XyzSubstitutesZXY) {
    TileSource src;
    src.type = TileSourceType::Xyz;
    src.urlTemplate = QStringLiteral("https://tile.example.com/{z}/{x}/{y}.png");

    const QUrl url = src.tileUrl(17, 78201, 53214);
    EXPECT_EQ(url.toString(), QStringLiteral("https://tile.example.com/17/78201/53214.png"));
}

//================================================================================
TEST(TileSourceTest, Wcs201BuildsGetCoverageQuery) {
    TileSource src;
    src.type = TileSourceType::Wcs;
    src.urlTemplate = QStringLiteral("https://gis.example.com/wcs");
    src.coverageId = QStringLiteral("ortho_rgb");
    src.wcsVersion = QStringLiteral("2.0.1");
    src.format = QStringLiteral("image/png");

    const QUrl url = src.tileUrl(10, 610, 415);
    const QUrlQuery query(url);
    EXPECT_EQ(query.queryItemValue(QStringLiteral("SERVICE")), QStringLiteral("WCS"));
    EXPECT_EQ(query.queryItemValue(QStringLiteral("REQUEST")), QStringLiteral("GetCoverage"));
    EXPECT_EQ(query.queryItemValue(QStringLiteral("VERSION")), QStringLiteral("2.0.1"));
    EXPECT_EQ(query.queryItemValue(QStringLiteral("COVERAGEID")), QStringLiteral("ortho_rgb"));
    EXPECT_EQ(query.queryItemValue(QStringLiteral("FORMAT")), QStringLiteral("image/png"));
    EXPECT_EQ(query.allQueryItemValues(QStringLiteral("SUBSET")).size(), 2);
}

//================================================================================
TEST(TileSourceTest, Wcs100BuildsBBoxQuery) {
    TileSource src;
    src.type = TileSourceType::Wcs;
    src.urlTemplate = QStringLiteral("https://gis.example.com/wcs");
    src.coverageId = QStringLiteral("dem");
    src.wcsVersion = QStringLiteral("1.0.0");

    const QUrl url = src.tileUrl(10, 610, 415);
    const QUrlQuery query(url);
    EXPECT_EQ(query.queryItemValue(QStringLiteral("COVERAGE")), QStringLiteral("dem"));
    EXPECT_EQ(query.queryItemValue(QStringLiteral("CRS")), QStringLiteral("EPSG:4326"));
    EXPECT_FALSE(query.queryItemValue(QStringLiteral("BBOX")).isEmpty());
}

//================================================================================
TEST(TileSourceTest, SaveAndLoadCustomSourceRoundTrip) {
    QVector<TileSource> sources = TileSourceRegistry::builtinSources();
    TileSource custom;
    custom.id = QStringLiteral("custom-wcs-1");
    custom.name = QStringLiteral("My WCS");
    custom.type = TileSourceType::Wcs;
    custom.urlTemplate = QStringLiteral("https://gis.example.com/wcs");
    custom.coverageId = QStringLiteral("layer1");
    custom.builtin = false;
    sources.push_back(custom);

    TileSourceRegistry::saveCustomSources(sources);
    const QVector<TileSource> reloaded = TileSourceRegistry::loadAll();
    const TileSource found = TileSourceRegistry::findByIdOrDefault(reloaded, QStringLiteral("custom-wcs-1"));
    EXPECT_EQ(found.id, QStringLiteral("custom-wcs-1"));
    EXPECT_EQ(found.type, TileSourceType::Wcs);
    EXPECT_EQ(found.coverageId, QStringLiteral("layer1"));
}
