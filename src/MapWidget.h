#pragma once

#include "GeoCoord.h"
#include "GpsConfig.h"
#include "TileCache.h"
#include "TileSource.h"

#include <QPoint>
#include <QWidget>

#include <QVector>

class QEvent;
class QGestureEvent;

//================================================================================
// A previously saved point drawn on the map.
struct SavedPointMarker {
    double lat = 0.0;
    double lon = 0.0;
    QString name;
};

//================================================================================
// A CORS / base station marker with a translucent coverage circle on the map.
struct CoverageCircleOverlay {
    QString id;
    QString label;
    double lat = 0.0;
    double lon = 0.0;
    double radiusKm = 50.0;
    bool selected = false;
};

//================================================================================
class MapWidget : public QWidget {
    Q_OBJECT

public:
    explicit MapWidget(QWidget* parent = nullptr);

    void setCenter(double lat, double lon);
    GeoCoord center() const;

    void setZoom(double zoom);
    double zoom() const;
    void zoomIn();
    void zoomOut();

    void setTileSource(const TileSource& source);
    const TileSource& tileSource() const;

    void setGpsPosition(double lat, double lon, double horizontalAccuracyMeters);
    void setGpsHudInfo(const GpsHudInfo& info);
    void setSavedPoints(const QVector<SavedPointMarker>& points);
    void setCoverageCircles(const QVector<CoverageCircleOverlay>& circles);
    void setProjectName(const QString& project);

signals:
    void centerChanged(double lat, double lon);
    void zoomChanged(double zoom);
    void mapPointRequested(double lat, double lon);
    void coverageCircleClicked(const QString& id);

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    int tileZoom() const;
    bool gestureEvent(QGestureEvent* event);
    GeoCoord screenToLatLon(QPointF pos) const;

    TileCache m_tileCache;
    TileSource m_tileSource;
    double m_centerLat = Geo::kTelAvivLat;
    double m_centerLon = Geo::kTelAvivLon;
    double m_zoom = Geo::kDefaultZoom;

    GeoCoord m_gpsPosition;
    double m_gpsAccuracyMeters = -1.0;
    GpsHudInfo m_gpsHud;
    QVector<SavedPointMarker> m_savedPoints;
    QVector<CoverageCircleOverlay> m_coverageCircles;
    QString m_projectName;

    bool m_dragging = false;
    QPoint m_pressPos;
    QPoint m_lastDragPos;

    // Pinch state: the geo point under the fingers stays under them while zooming.
    double m_pinchStartZoom = 0.0;
    GeoCoord m_pinchAnchor;
};
