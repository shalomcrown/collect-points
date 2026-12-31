#pragma once

#include "AgpsUploader.h"
#include "FirebaseAuth.h"
#include "GeoCoord.h"
#include "GpsConfig.h"
#include "LocalGpsService.h"
#include "MapPoint.h"
#include "PointCollectionJob.h"
#include "PointDatabase.h"
#include "PointSync.h"
#include "SerialGpsReader.h"
#include "TileSource.h"

#include <QMainWindow>
#include <QVector>

class MapWidget;
class QAction;
class QActionGroup;
class QFrame;
class QLabel;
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
    bool eventFilter(QObject* watched, QEvent* event) override;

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
    void onGpsHudChanged(const GpsHudInfo& info);
    void centerOnGps();
    void centerOnTelAviv();
    void showAboutDialog();
    void addMapPointAtCenter();
    void openMapPointDialog(double lat, double lon);
    void startBackgroundCollection(const CollectionOptions& options);
    void onCollectionProgress(const CollectionProgress& progress);
    void onCollectionCompleted(const PointRecord& record, GnssProtocol ppkProtocol);
    void onCollectionCancelled();
    void onCollectionAborted(const QString& reason);
    void onCollectionSpoofingPaused(const QString& reason);
    void openSavedPoints();
    void openPpkProcessDialog();
    void openProjectDialog();
    void setActiveProject(const QString& project);
    void openAccountDialog();
    void refreshSavedPointMarkers();  // after local changes; also schedules a sync
    void updateSavedPointMarkers();
    GpsSnapshot currentGpsSnapshot() const;

    MapWidget* m_map = nullptr;
    LocalGpsService m_gps;
    SerialGpsReader m_serialGps;
    AgpsUploader m_agps;
    GpsConfig m_gpsConfig;
    GeoCoord m_lastGpsPosition;
    GpsHudInfo m_gpsHud;
    QString m_lastGpsStatus;
    PointDatabase m_points;
    FirebaseAuth m_auth{FirebaseConfig::fromBuild(), FirebaseAuth::defaultSessionPath()};
    PointSync m_sync{m_points, m_auth};
    QString m_activeProject;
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
    QPushButton* m_mapPointBtn = nullptr;

    QFrame* m_collectionBanner = nullptr;
    QLabel* m_collectionLabel = nullptr;
    QPushButton* m_collectionFinishBtn = nullptr;
    QPushButton* m_collectionCancelBtn = nullptr;
    PointCollectionJob* m_collectionJob = nullptr;
};
