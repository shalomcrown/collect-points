#pragma once

#include "AgpsUploader.h"
#include "GeoCoord.h"
#include "GpsConfig.h"
#include "LocalGpsService.h"
#include "SerialGpsReader.h"
#include "TileSource.h"

#include <QMainWindow>
#include <QVector>

class MapWidget;
class QAction;
class QActionGroup;
class QMenu;
class QPushButton;

//================================================================================
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);

    MapWidget* mapWidget() const;

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void setupMenus();
    void setupOverlayControls();
    void layoutOverlayControls();
    void rebuildTileSourceMenu();
    void selectTileSource(const QString& id);
    void openTileSourceDialog();
    void openGpsConfigDialog();
    void uploadAgps();
    void setKeepScreenOn(bool enabled);
    void applyGpsConfig(const GpsConfig& config);
    void onGpsPosition(double lat, double lon, double altitudeMsl, double accuracyMeters);
    void centerOnGps();
    void centerOnTelAviv();
    void showAboutDialog();

    MapWidget* m_map = nullptr;
    LocalGpsService m_gps;
    SerialGpsReader m_serialGps;
    AgpsUploader m_agps;
    GpsConfig m_gpsConfig;
    GeoCoord m_lastGpsPosition;
    QString m_lastGpsStatus;
    QVector<TileSource> m_tileSources;
    QString m_activeSourceId;
    bool m_centeredOnFirstGpsFix = false;

    QMenu* m_tileSourceMenu = nullptr;
    QActionGroup* m_tileSourceGroup = nullptr;
    QMenu* m_androidMenu = nullptr;
    QPushButton* m_androidMenuBtn = nullptr;
    QPushButton* m_zoomInBtn = nullptr;
    QPushButton* m_zoomOutBtn = nullptr;
    QPushButton* m_gpsBtn = nullptr;
};
