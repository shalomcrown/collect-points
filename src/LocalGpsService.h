#pragma once

#include "GeoCoord.h"
#include "GpsConfig.h"

#include <QObject>
#include <QString>

#ifdef POINT_COLLECTOR_HAS_POSITIONING
class QGeoPositionInfo;
class QGeoPositionInfoSource;
#endif

//================================================================================
class LocalGpsService : public QObject {
    Q_OBJECT

public:
    explicit LocalGpsService(QObject* parent = nullptr);

    void start();
    void stop();
    bool isAvailable() const;
    GeoCoord lastPosition() const;
    double lastHorizontalAccuracy() const;

signals:
    void positionUpdated(double lat, double lon, double alt, double horizontalAccuracyMeters);
    void statusChanged(const QString& status);
    void hudInfoChanged(const GpsHudInfo& info);

private:
    void startSource();
#ifdef POINT_COLLECTOR_HAS_POSITIONING
    void requestPermission(bool precise);
    void handlePositionUpdate(const QGeoPositionInfo& info);
    QGeoPositionInfoSource* m_source = nullptr;
#endif
    GeoCoord m_lastPosition;
    double m_lastAccuracy = -1.0;
};
