#pragma once

#include "GeoCoord.h"
#include "TileCache.h"
#include "TileSource.h"

#include <QPoint>
#include <QWidget>

//================================================================================
class MapWidget : public QWidget {
    Q_OBJECT

public:
    explicit MapWidget(QWidget* parent = nullptr);

    void setCenter(double lat, double lon);
    GeoCoord center() const;

    void setZoom(int zoom);
    int zoom() const;
    void zoomIn();
    void zoomOut();

    void setTileSource(const TileSource& source);
    const TileSource& tileSource() const;

    void setGpsPosition(double lat, double lon, double horizontalAccuracyMeters);

signals:
    void centerChanged(double lat, double lon);
    void zoomChanged(int zoom);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    TileCache m_tileCache;
    TileSource m_tileSource;
    double m_centerLat = Geo::kTelAvivLat;
    double m_centerLon = Geo::kTelAvivLon;
    int m_zoom = Geo::kDefaultZoom;

    GeoCoord m_gpsPosition;
    double m_gpsAccuracyMeters = -1.0;

    bool m_dragging = false;
    QPoint m_lastDragPos;
};
