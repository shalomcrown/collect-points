#include "LocalGpsService.h"

#include <QCoreApplication>
#include <QDebug>

#include <limits>
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
#include <QPermissions>
#endif

#ifdef POINT_COLLECTOR_HAS_POSITIONING
#include <QGeoCoordinate>
#include <QGeoPositionInfo>
#include <QGeoPositionInfoSource>
#endif

//================================================================================
LocalGpsService::LocalGpsService(QObject* parent)
    : QObject(parent) {}

//================================================================================
void LocalGpsService::start() {
#ifdef POINT_COLLECTOR_HAS_POSITIONING
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    requestPermission(true);
#else
    startSource();
#endif
#else
    emit statusChanged(QStringLiteral("Local GPS unavailable (Qt6::Positioning not built)"));
#endif
}

#ifdef POINT_COLLECTOR_HAS_POSITIONING
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
//================================================================================
void LocalGpsService::requestPermission(bool precise) {
    QLocationPermission permission;
    permission.setAccuracy(precise ? QLocationPermission::Precise : QLocationPermission::Approximate);
    permission.setAvailability(QLocationPermission::WhenInUse);

    switch (qApp->checkPermission(permission)) {
        case Qt::PermissionStatus::Undetermined:
            qApp->requestPermission(permission, this, [this, precise](const QPermission& result) {
                if (result.status() == Qt::PermissionStatus::Granted) {
                    startSource();
                } else if (precise) {
                    // The user may have chosen "Approximate" in the dialog; accept that instead.
                    requestPermission(false);
                } else {
                    emit statusChanged(QStringLiteral("Location permission denied"));
                }
            });
            return;
        case Qt::PermissionStatus::Denied:
            if (precise) {
                requestPermission(false);
                return;
            }
            emit statusChanged(QStringLiteral("Location permission denied"));
            return;
        case Qt::PermissionStatus::Granted:
            startSource();
            return;
    }
}
#endif
#endif

//================================================================================
void LocalGpsService::startSource() {
#ifdef POINT_COLLECTOR_HAS_POSITIONING
    if (m_source == nullptr) {
        m_source = QGeoPositionInfoSource::createDefaultSource(this);
        if (m_source == nullptr) {
            emit statusChanged(QStringLiteral("No local GPS source available"));
            return;
        }
        connect(m_source, &QGeoPositionInfoSource::positionUpdated, this, &LocalGpsService::handlePositionUpdate);
        connect(m_source, &QGeoPositionInfoSource::errorOccurred, this,
                [this](QGeoPositionInfoSource::Error error) {
                    qWarning() << "Local GPS error" << static_cast<int>(error);
                    emit statusChanged(QStringLiteral("Local GPS error"));
                });
        m_source->setUpdateInterval(1000);
    }
    m_source->startUpdates();
    emit statusChanged(QStringLiteral("Waiting for local GPS fix..."));

    // Use the cached fix immediately when the platform has one (e.g. indoors).
    const QGeoPositionInfo lastKnown = m_source->lastKnownPosition();
    if (lastKnown.isValid()) {
        handlePositionUpdate(lastKnown);
    }
#endif
}

//================================================================================
void LocalGpsService::stop() {
#ifdef POINT_COLLECTOR_HAS_POSITIONING
    if (m_source) {
        m_source->stopUpdates();
    }
#endif
}

//================================================================================
bool LocalGpsService::isAvailable() const {
#ifdef POINT_COLLECTOR_HAS_POSITIONING
    return m_source != nullptr;
#else
    return false;
#endif
}

//================================================================================
GeoCoord LocalGpsService::lastPosition() const {
    return m_lastPosition;
}

//================================================================================
double LocalGpsService::lastHorizontalAccuracy() const {
    return m_lastAccuracy;
}

#ifdef POINT_COLLECTOR_HAS_POSITIONING
//================================================================================
void LocalGpsService::handlePositionUpdate(const QGeoPositionInfo& info) {
    if (info.isValid() == false) {
        return;
    }
    const QGeoCoordinate coord = info.coordinate();
    if (coord.isValid() == false) {
        return;
    }
    m_lastPosition.lat = coord.latitude();
    m_lastPosition.lon = coord.longitude();
    m_lastPosition.alt = coord.type() == QGeoCoordinate::Coordinate3D
            ? coord.altitude()
            : std::numeric_limits<double>::quiet_NaN();
    m_lastPosition.valid = true;

    m_lastAccuracy = info.hasAttribute(QGeoPositionInfo::HorizontalAccuracy)
                             ? info.attribute(QGeoPositionInfo::HorizontalAccuracy)
                             : -1.0;
    const double verticalAccuracy = info.hasAttribute(QGeoPositionInfo::VerticalAccuracy)
            ? info.attribute(QGeoPositionInfo::VerticalAccuracy)
            : -1.0;

    GpsHudInfo hud;
    hud.deviceLabel = QStringLiteral("Internal GPS");
    hud.horizontalAccuracyM = m_lastAccuracy;
    hud.verticalAccuracyM = verticalAccuracy;
    emit hudInfoChanged(hud);

    emit positionUpdated(m_lastPosition.lat, m_lastPosition.lon, m_lastPosition.alt, m_lastAccuracy);
}
#endif
