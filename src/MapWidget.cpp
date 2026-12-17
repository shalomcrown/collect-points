#include "MapWidget.h"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

//================================================================================
MapWidget::MapWidget(QWidget* parent)
    : QWidget(parent),
      m_tileSource(TileSourceRegistry::builtinSources().front()) {
    setMinimumSize(320, 240);
    setMouseTracking(false);
    setCursor(Qt::OpenHandCursor);

    connect(&m_tileCache, &TileCache::tileReady, this, [this](const QString& sourceId, int z, int, int) {
        if (sourceId == m_tileSource.id && z == m_zoom) {
            update();
        }
    });
}

//================================================================================
void MapWidget::setCenter(double lat, double lon) {
    m_centerLat = Geo::clampLat(lat);
    m_centerLon = Geo::wrapLon(lon);
    update();
    emit centerChanged(m_centerLat, m_centerLon);
}

//================================================================================
GeoCoord MapWidget::center() const {
    return GeoCoord{m_centerLat, m_centerLon, 0.0, true};
}

//================================================================================
void MapWidget::setZoom(int zoom) {
    const int clamped = std::clamp(zoom, m_tileSource.minZoom, m_tileSource.maxZoom);
    if (clamped == m_zoom) {
        return;
    }
    m_zoom = clamped;
    update();
    emit zoomChanged(m_zoom);
}

//================================================================================
int MapWidget::zoom() const {
    return m_zoom;
}

//================================================================================
void MapWidget::zoomIn() {
    setZoom(m_zoom + 1);
}

//================================================================================
void MapWidget::zoomOut() {
    setZoom(m_zoom - 1);
}

//================================================================================
void MapWidget::setTileSource(const TileSource& source) {
    m_tileSource = source;
    const int clamped = std::clamp(m_zoom, m_tileSource.minZoom, m_tileSource.maxZoom);
    if (clamped != m_zoom) {
        m_zoom = clamped;
        emit zoomChanged(m_zoom);
    }
    update();
}

//================================================================================
const TileSource& MapWidget::tileSource() const {
    return m_tileSource;
}

//================================================================================
void MapWidget::setGpsPosition(double lat, double lon, double horizontalAccuracyMeters) {
    m_gpsPosition = GeoCoord{Geo::clampLat(lat), Geo::wrapLon(lon), 0.0, true};
    m_gpsAccuracyMeters = horizontalAccuracyMeters;
    update();
}

//================================================================================
void MapWidget::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), QColor(232, 232, 232));

    const QPointF centerPx = Geo::latLonToWorldPixel(m_centerLat, m_centerLon, m_zoom);
    const double topLeftX = centerPx.x() - width() * 0.5;
    const double topLeftY = centerPx.y() - height() * 0.5;

    const int maxTileIndex = (1 << m_zoom) - 1;
    const int startTileX = static_cast<int>(std::floor(topLeftX / Geo::kTileSize));
    const int endTileX = static_cast<int>(std::floor((topLeftX + width()) / Geo::kTileSize));
    const int startTileY = std::max(0, static_cast<int>(std::floor(topLeftY / Geo::kTileSize)));
    const int endTileY = std::min(maxTileIndex, static_cast<int>(std::floor((topLeftY + height()) / Geo::kTileSize)));
    const int tileCount = 1 << m_zoom;

    for (int ty = startTileY; ty <= endTileY; ++ty) {
        for (int tx = startTileX; tx <= endTileX; ++tx) {
            const int wrappedX = ((tx % tileCount) + tileCount) % tileCount;
            const int drawX = static_cast<int>(std::floor(tx * Geo::kTileSize - topLeftX));
            const int drawY = static_cast<int>(std::floor(ty * Geo::kTileSize - topLeftY));
            const QRect tileRect(drawX, drawY, static_cast<int>(Geo::kTileSize), static_cast<int>(Geo::kTileSize));

            const QPixmap* pixmap = m_tileCache.requestTile(m_tileSource, m_zoom, wrappedX, ty);
            if (pixmap) {
                painter.drawPixmap(tileRect, *pixmap);
            } else {
                painter.setPen(QColor(210, 210, 210));
                painter.drawRect(tileRect);
            }
        }
    }

    // Draw GPS position marker if available
    if (m_gpsPosition.valid) {
        const QPointF gpsPx = Geo::latLonToWorldPixel(m_gpsPosition.lat, m_gpsPosition.lon, m_zoom);
        const QPointF screenPos(gpsPx.x() - topLeftX, gpsPx.y() - topLeftY);
        painter.setRenderHint(QPainter::Antialiasing, true);

        if (m_gpsAccuracyMeters > 0.0) {
            const double radiusPx = m_gpsAccuracyMeters / Geo::metersPerPixel(m_gpsPosition.lat, m_zoom);
            if (radiusPx > 4.0 && radiusPx < std::max(width(), height())) {
                painter.setBrush(QColor(30, 136, 229, 45));
                painter.setPen(QPen(QColor(30, 136, 229, 140), 1.5));
                painter.drawEllipse(screenPos, radiusPx, radiusPx);
            }
        }

        painter.setBrush(QColor(30, 136, 229));
        painter.setPen(QPen(Qt::white, 2.5));
        painter.drawEllipse(screenPos, 7.0, 7.0);
    }

    // Coordinate & zoom badge (bottom-left)
    const QString coordText = QStringLiteral("%1, %2  |  z%3")
                                      .arg(m_centerLat, 0, 'f', 6)
                                      .arg(m_centerLon, 0, 'f', 6)
                                      .arg(m_zoom);
    QFont badgeFont = font();
    badgeFont.setPointSize(9);
    painter.setFont(badgeFont);
    const QFontMetrics fm(badgeFont);
    const QRect coordRect(8, height() - fm.height() - 14, fm.horizontalAdvance(coordText) + 14, fm.height() + 6);
    painter.fillRect(coordRect, QColor(0, 0, 0, 150));
    painter.setPen(Qt::white);
    painter.drawText(coordRect, Qt::AlignCenter, coordText);

    // Attribution badge (bottom-right)
    if (!m_tileSource.attribution.isEmpty()) {
        const QString attr = m_tileSource.attribution;
        const int attrW = fm.horizontalAdvance(attr) + 14;
        const QRect attrRect(width() - attrW - 8, height() - fm.height() - 14, attrW, fm.height() + 6);
        painter.fillRect(attrRect, QColor(255, 255, 255, 190));
        painter.setPen(QColor(40, 40, 40));
        painter.drawText(attrRect, Qt::AlignCenter, attr);
    }
}

//================================================================================
void MapWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_dragging = true;
        m_lastDragPos = event->pos();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
    }
}

//================================================================================
void MapWidget::mouseMoveEvent(QMouseEvent* event) {
    if (!m_dragging) {
        return;
    }
    const QPoint delta = event->pos() - m_lastDragPos;
    m_lastDragPos = event->pos();

    const QPointF centerPx = Geo::latLonToWorldPixel(m_centerLat, m_centerLon, m_zoom);
    const GeoCoord next = Geo::worldPixelToLatLon(centerPx.x() - delta.x(), centerPx.y() - delta.y(), m_zoom);
    setCenter(next.lat, next.lon);
    event->accept();
}

//================================================================================
void MapWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && m_dragging) {
        m_dragging = false;
        setCursor(Qt::OpenHandCursor);
        event->accept();
    }
}

//================================================================================
void MapWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const QPointF centerPx = Geo::latLonToWorldPixel(m_centerLat, m_centerLon, m_zoom);
        const QPointF clickWorld(
                centerPx.x() - width() * 0.5 + event->position().x(),
                centerPx.y() - height() * 0.5 + event->position().y());
        const GeoCoord clicked = Geo::worldPixelToLatLon(clickWorld.x(), clickWorld.y(), m_zoom);
        setCenter(clicked.lat, clicked.lon);
        zoomIn();
        event->accept();
    }
}

//================================================================================
void MapWidget::wheelEvent(QWheelEvent* event) {
    const int delta = event->angleDelta().y();
    if (delta == 0) {
        return;
    }
    const int nextZoom = std::clamp(m_zoom + (delta > 0 ? 1 : -1), m_tileSource.minZoom, m_tileSource.maxZoom);
    if (nextZoom == m_zoom) {
        return;
    }

    // Keep the point under the cursor fixed during zoom
    const QPointF cursorPos = event->position();
    const QPointF centerPx = Geo::latLonToWorldPixel(m_centerLat, m_centerLon, m_zoom);
    const QPointF worldBefore(
            centerPx.x() - width() * 0.5 + cursorPos.x(),
            centerPx.y() - height() * 0.5 + cursorPos.y());
    const GeoCoord cursorGeo = Geo::worldPixelToLatLon(worldBefore.x(), worldBefore.y(), m_zoom);

    m_zoom = nextZoom;
    const QPointF worldAfter = Geo::latLonToWorldPixel(cursorGeo.lat, cursorGeo.lon, m_zoom);
    const QPointF newCenterPx(
            worldAfter.x() - cursorPos.x() + width() * 0.5,
            worldAfter.y() - cursorPos.y() + height() * 0.5);
    const GeoCoord newCenter = Geo::worldPixelToLatLon(newCenterPx.x(), newCenterPx.y(), m_zoom);

    m_centerLat = newCenter.lat;
    m_centerLon = newCenter.lon;
    update();
    emit zoomChanged(m_zoom);
    emit centerChanged(m_centerLat, m_centerLon);
    event->accept();
}
