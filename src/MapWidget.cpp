#include "MapWidget.h"

#include <QEvent>
#include <QGesture>
#include <QGestureEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPinchGesture>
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
    grabGesture(Qt::PinchGesture);

    connect(&m_tileCache, &TileCache::tileReady, this, [this](const QString& sourceId, int z, int, int) {
        if (sourceId == m_tileSource.id && z == tileZoom()) {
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
void MapWidget::setZoom(double zoom) {
    const double clamped = std::clamp(zoom, static_cast<double>(m_tileSource.minZoom), Geo::kMaxZoom);
    if (clamped == m_zoom) {
        return;
    }
    m_zoom = clamped;
    update();
    emit zoomChanged(m_zoom);
}

//================================================================================
double MapWidget::zoom() const {
    return m_zoom;
}

//================================================================================
int MapWidget::tileZoom() const {
    // Above the source's max zoom, the deepest available tiles are scaled up (overzoom).
    return std::clamp(static_cast<int>(std::floor(m_zoom)), m_tileSource.minZoom, m_tileSource.maxZoom);
}

//================================================================================
void MapWidget::zoomIn() {
    // Button and double-tap steps land on whole zoom levels.
    setZoom(std::floor(m_zoom) + 1.0);
}

//================================================================================
void MapWidget::zoomOut() {
    setZoom(std::ceil(m_zoom) - 1.0);
}

//================================================================================
void MapWidget::setTileSource(const TileSource& source) {
    m_tileSource = source;
    const double clamped = std::clamp(m_zoom, static_cast<double>(m_tileSource.minZoom), Geo::kMaxZoom);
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
void MapWidget::setGpsHudInfo(const GpsHudInfo& info) {
    m_gpsHud = info;
    update();
}

//================================================================================
void MapWidget::setSavedPoints(const QVector<SavedPointMarker>& points) {
    m_savedPoints = points;
    update();
}

//================================================================================
void MapWidget::setCoverageCircles(const QVector<CoverageCircleOverlay>& circles) {
    m_coverageCircles = circles;
    update();
}

//================================================================================
void MapWidget::setProjectName(const QString& project) {
    m_projectName = project;
    update();
}

//================================================================================
GeoCoord MapWidget::screenToLatLon(QPointF pos) const {
    const QPointF centerPx = Geo::latLonToWorldPixel(m_centerLat, m_centerLon, m_zoom);
    return Geo::worldPixelToLatLon(centerPx.x() - width() * 0.5 + pos.x(),
                                   centerPx.y() - height() * 0.5 + pos.y(),
                                   m_zoom);
}

//================================================================================
void MapWidget::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.fillRect(rect(), QColor(232, 232, 232));

    const QPointF centerPx = Geo::latLonToWorldPixel(m_centerLat, m_centerLon, m_zoom);
    const double topLeftX = centerPx.x() - width() * 0.5;
    const double topLeftY = centerPx.y() - height() * 0.5;

    // Tiles are fetched at tileZ and scaled by `scale` screen pixels per tile pixel,
    // so fractional zoom and zoom above the source's max both draw from the nearest level.
    const int tileZ = tileZoom();
    const double scale = std::exp2(m_zoom - tileZ);
    const double tileOriginX = topLeftX / scale;
    const double tileOriginY = topLeftY / scale;

    const int tileCount = 1 << tileZ;
    const int maxTileIndex = tileCount - 1;
    const int startTileX = static_cast<int>(std::floor(tileOriginX / Geo::kTileSize));
    const int endTileX = static_cast<int>(std::floor((tileOriginX + width() / scale) / Geo::kTileSize));
    const int startTileY = std::max(0, static_cast<int>(std::floor(tileOriginY / Geo::kTileSize)));
    const int endTileY = std::min(
            maxTileIndex, static_cast<int>(std::floor((tileOriginY + height() / scale) / Geo::kTileSize)));

    for (int ty = startTileY; ty <= endTileY; ++ty) {
        for (int tx = startTileX; tx <= endTileX; ++tx) {
            const int wrappedX = ((tx % tileCount) + tileCount) % tileCount;
            // Round edges, not sizes, so neighbouring tiles meet without seams.
            const double left = (tx * Geo::kTileSize - tileOriginX) * scale;
            const double top = (ty * Geo::kTileSize - tileOriginY) * scale;
            const double right = left + Geo::kTileSize * scale;
            const double bottom = top + Geo::kTileSize * scale;
            const QRect tileRect(
                    static_cast<int>(std::lround(left)),
                    static_cast<int>(std::lround(top)),
                    static_cast<int>(std::lround(right) - std::lround(left)),
                    static_cast<int>(std::lround(bottom) - std::lround(top)));

            const QPixmap* pixmap = m_tileCache.requestTile(m_tileSource, tileZ, wrappedX, ty);
            if (pixmap) {
                painter.drawPixmap(tileRect, *pixmap);
            } else {
                // Fall back to the nearest cached parent tile while loading or when a server
                // does not serve tiles at this zoom level.
                bool drewFallback = false;
                for (int dz = 1; dz <= 4 && tileZ - dz >= m_tileSource.minZoom; ++dz) {
                    const int pz = tileZ - dz;
                    const int px = wrappedX >> dz;
                    const int py = ty >> dz;
                    if (const QPixmap* parent = m_tileCache.cachedTile(m_tileSource, pz, px, py)) {
                        const int divisor = 1 << dz;
                        const double subW = static_cast<double>(parent->width()) / divisor;
                        const double subH = static_cast<double>(parent->height()) / divisor;
                        const QRectF srcRect((wrappedX & (divisor - 1)) * subW,
                                             (ty & (divisor - 1)) * subH, subW, subH);
                        painter.drawPixmap(QRectF(tileRect), *parent, srcRect);
                        drewFallback = true;
                        break;
                    }
                }
                if (drewFallback == false) {
                    painter.setPen(QColor(210, 210, 210));
                    painter.drawRect(tileRect);
                }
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

    // Saved map points with their names.
    // Coverage circles (e.g. CORS base stations + PPK radius).
    if (m_coverageCircles.isEmpty() == false) {
        painter.setRenderHint(QPainter::Antialiasing, true);
        QFont stationFont = font();
        stationFont.setPointSize(8);
        stationFont.setBold(true);
        painter.setFont(stationFont);
        const QFontMetrics stationMetrics(stationFont);

        for (const CoverageCircleOverlay& c : m_coverageCircles) {
            const QPointF px = Geo::latLonToWorldPixel(c.lat, c.lon, m_zoom);
            const QPointF pos(px.x() - topLeftX, px.y() - topLeftY);
            const double mpp = Geo::metersPerPixel(c.lat, m_zoom);
            const double radiusPx = (mpp > 0.0) ? (c.radiusKm * 1000.0 / mpp) : 0.0;

            if (pos.x() + radiusPx < -50 || pos.y() + radiusPx < -50 ||
                pos.x() - radiusPx > width() + 50 || pos.y() - radiusPx > height() + 50) {
                continue;
            }

            if (radiusPx >= 2.0 && radiusPx <= 4000.0) {
                const QColor fill = c.selected ? QColor(34, 197, 94, 55) : QColor(14, 165, 233, 35);
                const QColor stroke = c.selected ? QColor(22, 163, 74, 220) : QColor(2, 132, 199, 170);
                painter.setBrush(fill);
                painter.setPen(QPen(stroke, c.selected ? 2.5 : 1.5));
                painter.drawEllipse(pos, radiusPx, radiusPx);
            }

            painter.setPen(QPen(Qt::white, 2));
            painter.setBrush(c.selected ? QColor(22, 163, 74) : QColor(2, 132, 199));
            painter.drawEllipse(pos, c.selected ? 7.5 : 6.0, c.selected ? 7.5 : 6.0);

            if (c.label.isEmpty() == false) {
                const int labelW = stationMetrics.horizontalAdvance(c.label) + 10;
                const QRect labelRect(static_cast<int>(pos.x()) + 10,
                                      static_cast<int>(pos.y()) - stationMetrics.height() / 2 - 3,
                                      labelW,
                                      stationMetrics.height() + 6);
                painter.setPen(Qt::NoPen);
                painter.setBrush(c.selected ? QColor(22, 101, 52, 220) : QColor(15, 23, 42, 180));
                painter.drawRoundedRect(labelRect, 4, 4);
                painter.setPen(Qt::white);
                painter.drawText(labelRect, Qt::AlignCenter, c.label);
            }
        }
    }

    {
        painter.setRenderHint(QPainter::Antialiasing, true);
        QFont pointFont = font();
        pointFont.setPointSize(8);
        painter.setFont(pointFont);
        const QFontMetrics pointMetrics(pointFont);
        for (const SavedPointMarker& marker : m_savedPoints) {
            const QPointF px = Geo::latLonToWorldPixel(marker.lat, marker.lon, m_zoom);
            const QPointF pos(px.x() - topLeftX, px.y() - topLeftY);
            if (pos.x() < -120 || pos.y() < -40 || pos.x() > width() + 120 || pos.y() > height() + 40) {
                continue;
            }
            painter.setPen(QPen(Qt::white, 2));
            painter.setBrush(QColor(255, 140, 0));
            painter.drawEllipse(pos, 6.0, 6.0);

            const int labelW = pointMetrics.horizontalAdvance(marker.name) + 10;
            const QRect labelRect(static_cast<int>(pos.x()) + 9,
                                  static_cast<int>(pos.y()) - pointMetrics.height() / 2 - 3,
                                  labelW,
                                  pointMetrics.height() + 6);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(0, 0, 0, 150));
            painter.drawRoundedRect(labelRect, 4, 4);
            painter.setPen(Qt::white);
            painter.drawText(labelRect, Qt::AlignCenter, marker.name);
        }
    }

    // Red + at the centre: the spot a "Map Point" save uses.
    {
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QPointF c(width() / 2.0, height() / 2.0);
        constexpr double kArm = 14.0;
        const QLineF horizontal(c.x() - kArm, c.y(), c.x() + kArm, c.y());
        const QLineF vertical(c.x(), c.y() - kArm, c.x(), c.y() + kArm);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(255, 255, 255, 220), 5));
        painter.drawLine(horizontal);
        painter.drawLine(vertical);
        painter.setPen(QPen(QColor(220, 20, 20), 2.5));
        painter.drawLine(horizontal);
        painter.drawLine(vertical);
    }

    // Coordinate & zoom badge (bottom-left)
    const QString coordText = QStringLiteral("%1, %2  |  z%3")
                                      .arg(m_centerLat, 0, 'f', 6)
                                      .arg(m_centerLon, 0, 'f', 6)
                                      .arg(QString::number(m_zoom, 'g', 4));
    QFont badgeFont = font();
    badgeFont.setPointSize(9);
    painter.setFont(badgeFont);
    const QFontMetrics fm(badgeFont);
    const QRect coordRect(8, height() - fm.height() - 14, fm.horizontalAdvance(coordText) + 14, fm.height() + 6);
    painter.fillRect(coordRect, QColor(0, 0, 0, 150));
    painter.setPen(Qt::white);
    painter.drawText(coordRect, Qt::AlignCenter, coordText);

    // Attribution badge (bottom-right)
    if (m_tileSource.attribution.isEmpty() == false) {
        const QString attr = m_tileSource.attribution;
        const int attrW = fm.horizontalAdvance(attr) + 14;
        const QRect attrRect(width() - attrW - 8, height() - fm.height() - 14, attrW, fm.height() + 6);
        painter.fillRect(attrRect, QColor(255, 255, 255, 190));
        painter.setPen(QColor(40, 40, 40));
        painter.drawText(attrRect, Qt::AlignCenter, attr);
    }

    auto drawWrappedPill = [&](const QString& text, int maxPillWidth, int y, bool anchorBottom) {
        if (text.isEmpty() || maxPillWidth < 40) {
            return;
        }
        constexpr int kPadX = 10;
        constexpr int kPadY = 4;
        const int maxTextW = std::max(20, maxPillWidth - 2 * kPadX);
        const QRect textBounds = fm.boundingRect(
                QRect(0, 0, maxTextW, 1000), Qt::TextWordWrap | Qt::AlignCenter, text);
        const int pillW = std::min(maxPillWidth, textBounds.width() + 2 * kPadX);
        const int pillH = textBounds.height() + 2 * kPadY;
        const int pillX = (width() - pillW) / 2;
        const int pillY = anchorBottom ? (y - pillH) : y;
        const QRect pillRect(pillX, pillY, pillW, pillH);

        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setBrush(QColor(0, 0, 0, 165));
        painter.setPen(Qt::NoPen);
        painter.drawRoundedRect(pillRect, 6, 6);
        painter.setPen(Qt::white);
        painter.drawText(pillRect.adjusted(kPadX, kPadY, -kPadX, -kPadY),
                         Qt::TextWordWrap | Qt::AlignCenter, text);
    };

    // Top HUD pill: device type and baud rate (clear of left menu button & right zoom buttons).
    if (m_gpsHud.deviceLabel.isEmpty() == false) {
        const QString topText = m_gpsHud.rateLabel.isEmpty()
                ? m_gpsHud.deviceLabel
                : QStringLiteral("%1 · %2").arg(m_gpsHud.deviceLabel, m_gpsHud.rateLabel);
        drawWrappedPill(topText, std::max(120, width() - 128), 12, false);
    }

    // High-contrast RF warning pill when spoofing or jamming is detected.
    if (m_gpsHud.spoofingDetected || m_gpsHud.jammingDetected) {
        const bool spoofing = m_gpsHud.spoofingDetected;
        const QString warnText = spoofing
                ? QStringLiteral("⚠ SPOOFING DETECTED")
                : QStringLiteral("⚠ JAMMING DETECTED");
        const int warnW = std::min(width() - 128, fm.horizontalAdvance(warnText) + 20);
        const int warnH = fm.height() + 10;
        const QRect warnRect((width() - warnW) / 2, 46, warnW, warnH);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setBrush(spoofing ? QColor(198, 40, 40, 235) : QColor(230, 126, 34, 235));
        painter.setPen(Qt::NoPen);
        painter.drawRoundedRect(warnRect, 6, 6);
        painter.setPen(Qt::white);
        painter.drawText(warnRect, Qt::AlignCenter, warnText);
    }

    // Active project badge (top-left on desktop, below the menu button on Android).
    if (m_projectName.isEmpty() == false) {
        const QString projText = QStringLiteral("Project: %1").arg(m_projectName);
        const int badgeW = std::min(width() - 80, fm.horizontalAdvance(projText) + 16);
        const int badgeH = fm.height() + 8;
#ifdef Q_OS_ANDROID
        const int badgeY = 64;
#else
        const int badgeY = 12;
#endif
        const QRect projRect(12, badgeY, badgeW, badgeH);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setBrush(QColor(25, 118, 210, 200));
        painter.setPen(Qt::NoPen);
        painter.drawRoundedRect(projRect, 6, 6);
        painter.setPen(Qt::white);
        painter.drawText(projRect.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft,
                         fm.elidedText(projText, Qt::ElideRight, badgeW - 16));
    }

    // Bottom HUD pill: H/V accuracy, satellites used/in view, HDOP/PDOP.
    {
        QStringList parts;
        const QString hStr = m_gpsHud.horizontalAccuracyM >= 0.0
                ? QStringLiteral("%1m").arg(m_gpsHud.horizontalAccuracyM, 0, 'f', 1)
                : QStringLiteral("—");
        const QString vStr = m_gpsHud.verticalAccuracyM >= 0.0
                ? QStringLiteral("%1m").arg(m_gpsHud.verticalAccuracyM, 0, 'f', 1)
                : QStringLiteral("—");
        parts << QStringLiteral("H:%1 V:%2").arg(hStr, vStr);

        if (m_gpsHud.satellitesUsed >= 0 || m_gpsHud.satellitesInView >= 0) {
            const QString used = m_gpsHud.satellitesUsed >= 0
                    ? QString::number(m_gpsHud.satellitesUsed) : QStringLiteral("—");
            const QString avail = m_gpsHud.satellitesInView >= 0
                    ? QString::number(m_gpsHud.satellitesInView) : QStringLiteral("—");
            parts << QStringLiteral("Sats:%1/%2").arg(used, avail);
        }

        if (m_gpsHud.hdop >= 0.0 || m_gpsHud.pdop >= 0.0) {
            const QString hdop = m_gpsHud.hdop >= 0.0
                    ? QString::number(m_gpsHud.hdop, 'f', 1) : QStringLiteral("—");
            const QString pdop = m_gpsHud.pdop >= 0.0
                    ? QString::number(m_gpsHud.pdop, 'f', 1) : QStringLiteral("—");
            parts << QStringLiteral("HDOP:%1 PDOP:%2").arg(hdop, pdop);
        }

        const QString bottomText = parts.join(QStringLiteral("  |  "));
        const int bottomAnchorY = height() - fm.height() - 20;
        drawWrappedPill(bottomText, std::max(120, width() - 16), bottomAnchorY, true);
    }
}

//================================================================================
void MapWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_dragging = true;
        m_pressPos = event->pos();
        m_lastDragPos = event->pos();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
    } else if (event->button() == Qt::RightButton) {
        // Desktop shortcut for the Map Point dialog. Touch screens use the overlay button.
        const GeoCoord clicked = screenToLatLon(event->position());
        emit mapPointRequested(clicked.lat, clicked.lon);
        event->accept();
    }
}

//================================================================================
void MapWidget::mouseMoveEvent(QMouseEvent* event) {
    if (m_dragging == false) {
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

        if (m_coverageCircles.isEmpty() == false && (event->pos() - m_pressPos).manhattanLength() <= 6) {
            const QPointF centerPx = Geo::latLonToWorldPixel(m_centerLat, m_centerLon, m_zoom);
            const double topLeftX = centerPx.x() - width() / 2.0;
            const double topLeftY = centerPx.y() - height() / 2.0;
            QString bestId;
            double bestDist = 20.0;
            for (const CoverageCircleOverlay& c : m_coverageCircles) {
                const QPointF px = Geo::latLonToWorldPixel(c.lat, c.lon, m_zoom);
                const QPointF pos(px.x() - topLeftX, px.y() - topLeftY);
                const double d = std::hypot(pos.x() - event->position().x(), pos.y() - event->position().y());
                if (d < bestDist) {
                    bestDist = d;
                    bestId = c.id;
                }
            }
            if (bestId.isEmpty() == false) {
                emit coverageCircleClicked(bestId);
            }
        }
        event->accept();
    }
}

//================================================================================
void MapWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const GeoCoord clicked = screenToLatLon(event->position());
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
    const double stepped = delta > 0 ? std::floor(m_zoom) + 1.0 : std::ceil(m_zoom) - 1.0;
    const double nextZoom = std::clamp(stepped, static_cast<double>(m_tileSource.minZoom), Geo::kMaxZoom);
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

//================================================================================
bool MapWidget::event(QEvent* event) {
    if (event->type() == QEvent::Gesture) {
        return gestureEvent(static_cast<QGestureEvent*>(event));
    }
    return QWidget::event(event);
}

//================================================================================
bool MapWidget::gestureEvent(QGestureEvent* event) {
    QGesture* gesture = event->gesture(Qt::PinchGesture);
    if (gesture == nullptr) {
        return false;
    }
    auto* pinch = static_cast<QPinchGesture*>(gesture);
    if (pinch->totalScaleFactor() <= 0.0) {
        return false;
    }

    // Offset of the two-finger midpoint from the viewport centre, in screen pixels.
    const QPointF fingers = pinch->centerPoint();
    const QPointF fromCentre(fingers.x() - width() * 0.5, fingers.y() - height() * 0.5);

    if (pinch->state() == Qt::GestureStarted) {
        m_pinchStartZoom = m_zoom;
        const QPointF centerPx = Geo::latLonToWorldPixel(m_centerLat, m_centerLon, m_zoom);
        m_pinchAnchor = Geo::worldPixelToLatLon(centerPx.x() + fromCentre.x(), centerPx.y() + fromCentre.y(), m_zoom);
    }

    // The geo point captured under the fingers stays under the midpoint, so pinch and pan happen together.
    const double zoom = std::clamp(
            m_pinchStartZoom + std::log2(pinch->totalScaleFactor()),
            static_cast<double>(m_tileSource.minZoom),
            Geo::kMaxZoom);
    const QPointF anchorPx = Geo::latLonToWorldPixel(m_pinchAnchor.lat, m_pinchAnchor.lon, zoom);
    const GeoCoord newCenter = Geo::worldPixelToLatLon(
            anchorPx.x() - fromCentre.x(),
            anchorPx.y() - fromCentre.y(),
            zoom);

    m_zoom = zoom;
    m_centerLat = newCenter.lat;
    m_centerLon = newCenter.lon;
    update();
    emit zoomChanged(m_zoom);
    emit centerChanged(m_centerLat, m_centerLon);

    event->accept();
    return true;
}
