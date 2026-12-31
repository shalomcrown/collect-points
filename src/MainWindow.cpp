#include "MainWindow.h"
#include "AccountDialog.h"
#include "GeoCoord.h"
#include "GpsConfigDialog.h"
#include "MapPointDialog.h"
#include "MapWidget.h"
#include "OpenProjectDialog.h"
#include "OverlayIcons.h"
#include "PpkFinishDialog.h"
#include "PpkProcessDialog.h"
#include "SavedPointsDialog.h"
#include "TileSourceDialog.h"
#include "point_collector_version.h"

#include <QAction>
#include <QActionGroup>
#include <QDateTime>
#include <QDebug>
#include <QFrame>
#include <QHBoxLayout>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QGuiApplication>
#include <QLabel>
#include <QScreen>
#include <QScroller>
#include <QTabWidget>
#include <QTextBrowser>
#include <QVBoxLayout>

#include <algorithm>
#include <QSettings>
#include <QVBoxLayout>
#include <cmath>
#include <QApplication>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QResizeEvent>
#include <QSize>
#include <QTimer>

#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

namespace {

constexpr int kMenuButtonSize = 44;
constexpr int kMenuIconSize = 24;
constexpr int kOverlayButtonSize = 38;
constexpr int kGpsIconSize = 20;
constexpr int kMapPointIconSize = 22;

}  // namespace

//================================================================================
MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent),
      m_map(new MapWidget(this)),
      m_gps(this),
      m_serialGps(this),
      m_agps(this) {
    setWindowTitle(QStringLiteral("Point Collector"));
    resize(1024, 720);

    // Non-blocking banner docked above the map while background averaging or PPK runs.
    auto* central = new QWidget(this);
    m_collectionBanner = new QFrame(central);
    m_collectionBanner->setStyleSheet(QStringLiteral(
            "QFrame { background-color: #1565c0; color: white; padding: 4px 8px; }"
            "QLabel { color: white; font-weight: bold; }"
            "QPushButton { background-color: rgba(255,255,255,230); color: #111; "
            "  border: none; border-radius: 4px; padding: 4px 8px; font-weight: bold; }"));
    m_collectionLabel = new QLabel(m_collectionBanner);
    m_collectionLabel->setWordWrap(true);
    m_collectionFinishBtn = new QPushButton(QStringLiteral("Finish & Save"), m_collectionBanner);
    m_collectionCancelBtn = new QPushButton(QStringLiteral("Cancel"), m_collectionBanner);
    connect(m_collectionFinishBtn, &QPushButton::clicked, this, [this]() {
        if (m_collectionJob) {
            m_collectionJob->finishNow();
        }
    });
    connect(m_collectionCancelBtn, &QPushButton::clicked, this, [this]() {
        if (m_collectionJob) {
            m_collectionJob->cancel();
        }
    });
    auto* bannerLayout = new QHBoxLayout(m_collectionBanner);
    bannerLayout->setContentsMargins(6, 4, 6, 4);
    bannerLayout->addWidget(m_collectionLabel, 1);
    bannerLayout->addWidget(m_collectionFinishBtn);
    bannerLayout->addWidget(m_collectionCancelBtn);
    m_collectionBanner->hide();

    auto* centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);
    centralLayout->addWidget(m_collectionBanner);
    centralLayout->addWidget(m_map, 1);
    setCentralWidget(central);
    m_map->installEventFilter(this);

    m_tileSources = TileSourceRegistry::loadAll();
    m_activeSourceId = TileSourceRegistry::loadActiveSourceId();
    const TileSource active = TileSourceRegistry::findByIdOrDefault(m_tileSources, m_activeSourceId);
    m_activeSourceId = active.id;

    m_map->setTileSource(active);
    m_map->setCenter(Geo::kTelAvivLat, Geo::kTelAvivLon);
    m_map->setZoom(Geo::kDefaultZoom);

    setupMenus();
    setupOverlayControls();
    layoutOverlayControls();

    connect(&m_gps, &LocalGpsService::positionUpdated, this, &MainWindow::onGpsPosition);
    connect(&m_gps, &LocalGpsService::hudInfoChanged, this, &MainWindow::onGpsHudChanged);
    connect(&m_serialGps, &SerialGpsReader::positionUpdated, this, &MainWindow::onGpsPosition);
    connect(&m_serialGps, &SerialGpsReader::hudInfoChanged, this, &MainWindow::onGpsHudChanged);
    connect(&m_serialGps, &SerialGpsReader::averagingStatusUpdated, this, [this](const GnssAveragingStatus& s) {
        if (m_collectionJob) {
            m_collectionJob->onDeviceAveragingStatus(s);
        }
    });
    connect(&m_serialGps, &SerialGpsReader::rawFrameReceived, this, [this](GnssProtocol p, const QByteArray& f) {
        if (m_collectionJob) {
            m_collectionJob->onRawFrame(p, f);
        }
    });
    connect(&m_serialGps, &SerialGpsReader::septentrioPortDetected, this, [this](const QString& port) {
        if (m_collectionJob) {
            m_collectionJob->onSeptentrioPortDetected(port);
        }
    });
    connect(&m_serialGps, &SerialGpsReader::fixedModeDetected, this, [this](GnssProtocol proto) {
        QString name = QStringLiteral("GNSS");
        if (proto == GnssProtocol::Sbf) {
            name = QStringLiteral("Septentrio");
        }
        else if (proto == GnssProtocol::NovatelBinary) {
            name = QStringLiteral("NovAtel");
        }
        else if (proto == GnssProtocol::Ubx) {
            name = QStringLiteral("u-blox");
        }

        const auto reply = QMessageBox::question(
                this,
                QStringLiteral("Receiver in Fixed Mode"),
                QStringLiteral("The connected %1 receiver is in Fixed (base station) mode.\n\n"
                               "Switch it to Rover mode so you can make measurements?")
                        .arg(name),
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::No);
        if (reply == QMessageBox::Yes) {
            if (m_serialGps.switchToRoverMode() == false) {
                QMessageBox::warning(
                        this,
                        QStringLiteral("Receiver Mode"),
                        QStringLiteral("Could not send the Rover mode command to the receiver."));
            }
        }
    });
    connect(m_map, &MapWidget::mapPointRequested, this, &MainWindow::openMapPointDialog);
    connect(&m_serialGps, &SerialGpsReader::statusChanged, this, [this](const QString& status) {
        m_lastGpsStatus = status;
        qInfo().noquote() << status;
    });
    connect(&m_agps, &AgpsUploader::finished, this, [this](bool ok, const QString& message) {
        if (ok) {
            QMessageBox::information(this, QStringLiteral("A-GPS"), message);
        } else {
            QMessageBox::warning(this, QStringLiteral("A-GPS"), message);
        }
    });

    // Deferred so the event loop is running when the Android permission dialog is answered.
    QTimer::singleShot(0, this, [this]() {
        QString dbError;
        if (m_points.open(PointDatabase::defaultPath(), &dbError) == false) {
            QMessageBox::critical(this, QStringLiteral("Saved Points"),
                                  QStringLiteral("Could not open the points database:\n%1").arg(dbError));
        }
        connect(&m_sync, &PointSync::pointsChanged, this, &MainWindow::updateSavedPointMarkers);
        m_sync.start();

        QSettings settings;
        setActiveProject(settings.value(QStringLiteral("ui/activeProject")).toString());
        applyGpsConfig(GpsConfig::load(settings));
#ifdef Q_OS_ANDROID
        setKeepScreenOn(settings.value(QStringLiteral("ui/keepScreenOn"), false).toBool());
#endif
    });
}

//================================================================================
MapWidget* MainWindow::mapWidget() const {
    return m_map;
}

//================================================================================
void MainWindow::setupMenus() {
    m_tileSourceGroup = new QActionGroup(this);
    m_tileSourceGroup->setExclusive(true);

#ifdef Q_OS_ANDROID
    m_androidMenu = new QMenu(this);
    m_tileSourceMenu = m_androidMenu->addMenu(QStringLiteral("Tile Source"));
    m_androidMenu->addAction(QStringLiteral("Configure Tile Sources..."), this, &MainWindow::openTileSourceDialog);
    m_androidMenu->addAction(QStringLiteral("Configure GPS..."), this, &MainWindow::openGpsConfigDialog);
    m_androidMenu->addAction(QStringLiteral("Upload A-GPS / Ephemeris"), this, &MainWindow::uploadAgps);
    QAction* keepScreenAction = m_androidMenu->addAction(QStringLiteral("Keep Screen On"));
    keepScreenAction->setCheckable(true);
    {
        QSettings settings;
        keepScreenAction->setChecked(settings.value(QStringLiteral("ui/keepScreenOn"), false).toBool());
    }
    connect(keepScreenAction, &QAction::toggled, this, &MainWindow::setKeepScreenOn);
    m_androidMenu->addSeparator();
    m_androidMenu->addAction(QStringLiteral("Center on GPS"), this, &MainWindow::centerOnGps);
    m_androidMenu->addAction(QStringLiteral("Center on Tel Aviv"), this, &MainWindow::centerOnTelAviv);
    m_androidMenu->addSeparator();
    m_androidMenu->addAction(QStringLiteral("Add Map Point..."), this, &MainWindow::addMapPointAtCenter);
    m_androidMenu->addAction(QStringLiteral("Saved Points..."), this, &MainWindow::openSavedPoints);
    m_androidMenu->addAction(QStringLiteral("Process PPK..."), this, &MainWindow::openPpkProcessDialog);
    m_androidMenu->addAction(QStringLiteral("Open Project..."), this, &MainWindow::openProjectDialog);
    m_androidMenu->addAction(QStringLiteral("Account && Sync..."), this, &MainWindow::openAccountDialog);
    m_androidMenu->addSeparator();
    m_androidMenu->addAction(QStringLiteral("About"), this, &MainWindow::showAboutDialog);
#else
    QMenu* fileMenu = menuBar()->addMenu(QStringLiteral("&File"));
    fileMenu->addAction(QStringLiteral("E&xit"), qApp, &QApplication::quit);

    QMenu* mapMenu = menuBar()->addMenu(QStringLiteral("&Map"));
    m_tileSourceMenu = mapMenu->addMenu(QStringLiteral("&Tile Source"));
    mapMenu->addAction(QStringLiteral("&Configure Tile Sources..."), this, &MainWindow::openTileSourceDialog);
    mapMenu->addAction(QStringLiteral("Configure &GPS..."), this, &MainWindow::openGpsConfigDialog);
    mapMenu->addAction(QStringLiteral("Upload &A-GPS / Ephemeris"), this, &MainWindow::uploadAgps);
    mapMenu->addSeparator();
    mapMenu->addAction(QStringLiteral("Center on &GPS"), this, &MainWindow::centerOnGps);
    mapMenu->addAction(QStringLiteral("Center on &Tel Aviv"), this, &MainWindow::centerOnTelAviv);
    mapMenu->addSeparator();
    mapMenu->addAction(QStringLiteral("Add &Map Point..."), this, &MainWindow::addMapPointAtCenter);
    mapMenu->addAction(QStringLiteral("&Saved Points..."), this, &MainWindow::openSavedPoints);
    mapMenu->addAction(QStringLiteral("Process &PPK..."), this, &MainWindow::openPpkProcessDialog);
    mapMenu->addAction(QStringLiteral("Open &Project..."), this, &MainWindow::openProjectDialog);
    mapMenu->addAction(QStringLiteral("Acco&unt && Sync..."), this, &MainWindow::openAccountDialog);

    QMenu* helpMenu = menuBar()->addMenu(QStringLiteral("&Help"));
    helpMenu->addAction(QStringLiteral("&About"), this, &MainWindow::showAboutDialog);
#endif

    rebuildTileSourceMenu();
}

//================================================================================
void MainWindow::setupOverlayControls() {
    const QString btnStyle = QStringLiteral(
            "QPushButton {"
            "  background-color: rgba(255, 255, 255, 225);"
            "  color: #202020;"
            "  border: 1px solid rgba(0, 0, 0, 70);"
            "  border-radius: 6px;"
            "  font-size: 16px;"
            "  font-weight: bold;"
            "}"
            "QPushButton:pressed {"
            "  background-color: rgba(220, 220, 220, 240);"
            "}");

#ifdef Q_OS_ANDROID
    m_androidMenuBtn = new QPushButton(m_map);
    m_androidMenuBtn->setFixedSize(kMenuButtonSize, kMenuButtonSize);
    m_androidMenuBtn->setIcon(makeMenuIcon(kMenuIconSize));
    m_androidMenuBtn->setIconSize(QSize(kMenuIconSize, kMenuIconSize));
    m_androidMenuBtn->setStyleSheet(btnStyle);
    m_androidMenuBtn->setToolTip(QStringLiteral("Menu"));
    connect(m_androidMenuBtn, &QPushButton::clicked, this, [this]() {
        m_androidMenu->exec(m_androidMenuBtn->mapToGlobal(QPoint(0, m_androidMenuBtn->height())));
    });
#endif

    m_zoomInBtn = new QPushButton(QStringLiteral("+"), m_map);
    m_zoomInBtn->setFixedSize(38, 38);
    m_zoomInBtn->setStyleSheet(btnStyle);
    m_zoomInBtn->setToolTip(QStringLiteral("Zoom In"));
    connect(m_zoomInBtn, &QPushButton::clicked, m_map, &MapWidget::zoomIn);

    m_zoomOutBtn = new QPushButton(QStringLiteral("\u2212"), m_map);
    m_zoomOutBtn->setFixedSize(38, 38);
    m_zoomOutBtn->setStyleSheet(btnStyle);
    m_zoomOutBtn->setToolTip(QStringLiteral("Zoom Out"));
    connect(m_zoomOutBtn, &QPushButton::clicked, m_map, &MapWidget::zoomOut);

    m_gpsBtn = new QPushButton(m_map);
    m_gpsBtn->setFixedSize(kOverlayButtonSize, kOverlayButtonSize);
    m_gpsBtn->setIcon(makeGpsIcon(kGpsIconSize));
    m_gpsBtn->setIconSize(QSize(kGpsIconSize, kGpsIconSize));
    m_gpsBtn->setStyleSheet(btnStyle);
    m_gpsBtn->setToolTip(QStringLiteral("Center on GPS"));
    connect(m_gpsBtn, &QPushButton::clicked, this, &MainWindow::centerOnGps);

    m_mapPointBtn = new QPushButton(m_map);
    m_mapPointBtn->setFixedSize(kOverlayButtonSize, kOverlayButtonSize);
    m_mapPointBtn->setIcon(makeMapPointIcon(kMapPointIconSize));
    m_mapPointBtn->setIconSize(QSize(kMapPointIconSize, kMapPointIconSize));
    m_mapPointBtn->setStyleSheet(btnStyle);
    m_mapPointBtn->setToolTip(QStringLiteral("Map Point"));
    connect(m_mapPointBtn, &QPushButton::clicked, this, &MainWindow::addMapPointAtCenter);
}

//================================================================================
void MainWindow::layoutOverlayControls() {
    constexpr int kMargin = 12;
    constexpr int kGap = 6;

    if (m_androidMenuBtn) {
        m_androidMenuBtn->move(kMargin, kMargin);
    }

    const int rightX = m_map->width() - m_zoomInBtn->width() - kMargin;
    m_zoomInBtn->move(rightX, kMargin);
    m_zoomOutBtn->move(rightX, kMargin + m_zoomInBtn->height() + kGap);
    const int gpsY = kMargin + (m_zoomInBtn->height() + kGap) * 2 + kGap;
    m_gpsBtn->move(rightX, gpsY);
    m_mapPointBtn->move(rightX, gpsY + m_gpsBtn->height() + kGap);
}

//================================================================================
void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    layoutOverlayControls();
}

//================================================================================
bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_map && event->type() == QEvent::Resize) {
        layoutOverlayControls();
    }
    return QMainWindow::eventFilter(watched, event);
}

//================================================================================
void MainWindow::rebuildTileSourceMenu() {
    m_tileSourceMenu->clear();
    for (QAction* action : m_tileSourceGroup->actions()) {
        m_tileSourceGroup->removeAction(action);
        action->deleteLater();
    }

    for (const TileSource& src : m_tileSources) {
        QAction* action = m_tileSourceMenu->addAction(src.name);
        action->setCheckable(true);
        action->setChecked(src.id == m_activeSourceId);
        m_tileSourceGroup->addAction(action);
        const QString id = src.id;
        connect(action, &QAction::triggered, this, [this, id]() { selectTileSource(id); });
    }
}

//================================================================================
void MainWindow::selectTileSource(const QString& id) {
    const TileSource src = TileSourceRegistry::findByIdOrDefault(m_tileSources, id);
    m_activeSourceId = src.id;
    TileSourceRegistry::saveActiveSourceId(m_activeSourceId);
    m_map->setTileSource(src);
    rebuildTileSourceMenu();
}

//================================================================================
void MainWindow::openTileSourceDialog() {
    TileSourceDialog dialog(m_tileSources, m_activeSourceId, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    m_tileSources = dialog.sources();
    TileSourceRegistry::saveCustomSources(m_tileSources);
    selectTileSource(dialog.selectedSourceId());
}

//================================================================================
void MainWindow::openGpsConfigDialog() {
    GpsConfigDialog dialog(m_gpsConfig, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const GpsConfig config = dialog.config();
    QSettings settings;
    config.save(settings);
    applyGpsConfig(config);
}

//================================================================================
void MainWindow::uploadAgps() {
    const GeoCoord seedPos = m_lastGpsPosition.valid ? m_lastGpsPosition : m_map->center();
    const double alt = std::isfinite(seedPos.alt) ? seedPos.alt : 0.0;
    m_agps.upload(&m_serialGps, m_gpsConfig.assistNowToken, seedPos.lat, seedPos.lon, alt);
}

//================================================================================
void MainWindow::setKeepScreenOn(bool enabled) {
    QSettings settings;
    settings.setValue(QStringLiteral("ui/keepScreenOn"), enabled);
    settings.sync();
#ifdef Q_OS_ANDROID
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    QJniObject::callStaticMethod<void>(
            "com/kirayim/pointcollector/UsbSerialHelper",
            "setKeepScreenOn",
            "(Landroid/app/Activity;Z)V",
            activity.object<jobject>(),
            static_cast<jboolean>(enabled));
#endif
}

//================================================================================
void MainWindow::applyGpsConfig(const GpsConfig& config) {
    if (m_collectionJob && m_collectionJob->isActive()) {
        m_collectionJob->cancel();
    }
    m_gpsConfig = config;
    m_serialGps.stop();
    m_gps.stop();
    m_lastGpsStatus.clear();

    // A fix or HUD from the previous source must not feed points saved from the new one.
    m_lastGpsPosition = GeoCoord{};
    onGpsHudChanged(GpsHudInfo{});

    if (config.isExternal()) {
        const GeoCoord seedPos = m_lastGpsPosition.valid ? m_lastGpsPosition : m_map->center();
        m_serialGps.setApproximatePosition(seedPos.lat, seedPos.lon, std::isfinite(seedPos.alt) ? seedPos.alt : 0.0);
        if (m_serialGps.start(config) == false) {
            QMessageBox::warning(this, QStringLiteral("Configure GPS"), m_lastGpsStatus);
        }
    } else {
        GpsHudInfo hud;
        hud.deviceLabel = QStringLiteral("Internal GPS");
        onGpsHudChanged(hud);
        m_gps.start();
    }
}

//================================================================================
void MainWindow::onGpsHudChanged(const GpsHudInfo& info) {
    m_gpsHud = info;
    m_map->setGpsHudInfo(info);
}

//================================================================================
GpsSnapshot MainWindow::currentGpsSnapshot() const {
    GpsSnapshot snap;
    snap.valid = m_lastGpsPosition.valid;
    if (snap.valid) {
        snap.lat = m_lastGpsPosition.lat;
        snap.lon = m_lastGpsPosition.lon;
        if (std::isfinite(m_lastGpsPosition.alt)) {
            snap.altMsl = m_lastGpsPosition.alt;
        }
        if (m_gpsConfig.isExternal()) {
            snap.undulationM = m_serialGps.undulation();
        }
    }
    if (m_gpsHud.horizontalAccuracyM >= 0.0) {
        snap.hAccM = m_gpsHud.horizontalAccuracyM;
    }
    if (m_gpsHud.verticalAccuracyM >= 0.0) {
        snap.vAccM = m_gpsHud.verticalAccuracyM;
    }
    snap.gpsType = m_gpsHud.deviceLabel;
    if (m_gpsHud.satellitesUsed >= 0) {
        snap.satsUsed = m_gpsHud.satellitesUsed;
    }
    if (m_gpsHud.satellitesInView >= 0) {
        snap.satsInView = m_gpsHud.satellitesInView;
    }
    if (m_gpsHud.hdop >= 0.0) {
        snap.hdop = m_gpsHud.hdop;
    }
    if (m_gpsHud.pdop >= 0.0) {
        snap.pdop = m_gpsHud.pdop;
    }
    return snap;
}

//================================================================================
void MainWindow::addMapPointAtCenter() {
    // The red + sits at the map centre, so the centre is the point being mapped.
    const GeoCoord center = m_map->center();
    openMapPointDialog(center.lat, center.lon);
}

//================================================================================
void MainWindow::openMapPointDialog(double lat, double lon) {
    if (m_points.isOpen() == false) {
        QMessageBox::warning(this, QStringLiteral("Map Point"),
                             QStringLiteral("The points database is not open, so the point cannot be saved."));
        return;
    }
    if (m_collectionJob && m_collectionJob->isActive()) {
        QMessageBox::information(this, QStringLiteral("Map Point"),
                                 QStringLiteral("A background point collection is already running. "
                                                "Finish or cancel it before starting another."));
        return;
    }

    MapPointContext context;
    context.mapLat = lat;
    context.mapLon = lon;
    context.gps = currentGpsSnapshot();
    context.externalProtocol = (m_gpsConfig.isExternal() && m_serialGps.isRunning())
            ? m_serialGps.primaryProtocol()
            : GnssProtocol::None;
    context.project = m_activeProject;
    context.suggestedName = QStringLiteral("PT-%1").arg(m_points.count(m_activeProject) + 1, 3, 10, QLatin1Char('0'));

    MapPointDialog dialog(context, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    if (dialog.isBackgroundCollection()) {
        startBackgroundCollection(dialog.collectionOptions());
        return;
    }

    const PointRecord record = makePointRecord(
            dialog.pointName(), dialog.method(), lat, lon, context.gps, QDateTime::currentDateTimeUtc(),
            m_activeProject);
    QString error;
    if (m_points.insert(record, &error) == false) {
        QMessageBox::warning(this, QStringLiteral("Map Point"),
                             QStringLiteral("Could not save the point:\n%1").arg(error));
        return;
    }
    refreshSavedPointMarkers();
}

//================================================================================
void MainWindow::startBackgroundCollection(const CollectionOptions& options) {
    if (m_collectionJob) {
        m_collectionJob->disconnect(this);
        m_collectionJob->deleteLater();
        m_collectionJob = nullptr;
    }

    m_collectionJob = new PointCollectionJob(options, &m_serialGps, currentGpsSnapshot(), this);
    connect(m_collectionJob, &PointCollectionJob::progressChanged, this, &MainWindow::onCollectionProgress);
    // QueuedConnection ensures PointCollectionJob::finalizeAndEmit() / cancel() has unwound
    // off the call stack before onCollectionCompleted() deletes the job and runs dialog.exec().
    connect(m_collectionJob, &PointCollectionJob::completed,
            this, &MainWindow::onCollectionCompleted, Qt::QueuedConnection);
    connect(m_collectionJob, &PointCollectionJob::cancelled,
            this, &MainWindow::onCollectionCancelled, Qt::QueuedConnection);
    connect(m_collectionJob, &PointCollectionJob::aborted,
            this, &MainWindow::onCollectionAborted, Qt::QueuedConnection);
    connect(m_collectionJob, &PointCollectionJob::spoofingPaused,
            this, &MainWindow::onCollectionSpoofingPaused, Qt::QueuedConnection);

    QString error;
    if (m_collectionJob->start(&error) == false) {
        m_collectionJob->deleteLater();
        m_collectionJob = nullptr;
        QMessageBox::warning(this, QStringLiteral("GPS Collection"), error);
        return;
    }

    m_collectionBanner->show();
    QTimer::singleShot(0, this, &MainWindow::layoutOverlayControls);
}

//================================================================================
void MainWindow::onCollectionProgress(const CollectionProgress& progress) {
    m_collectionLabel->setText(QStringLiteral("%1 — %2").arg(progress.pointName, progress.summary));
}

//================================================================================
void MainWindow::onCollectionCompleted(const PointRecord& record, GnssProtocol ppkProtocol) {
    m_collectionBanner->hide();
    QTimer::singleShot(0, this, &MainWindow::layoutOverlayControls);

    if (m_collectionJob) {
        m_collectionJob->disconnect(this);
        m_collectionJob->deleteLater();
        m_collectionJob = nullptr;
    }

    QString error;
    if (m_points.insert(record, &error) == false) {
        QMessageBox::warning(this, QStringLiteral("Map Point"),
                             QStringLiteral("Could not save the collected point:\n%1").arg(error));
        return;
    }
    refreshSavedPointMarkers();

    PpkFinishDialog dialog(record, ppkProtocol, this);
    dialog.exec();
}

//================================================================================
void MainWindow::onCollectionCancelled() {
    m_collectionBanner->hide();
    QTimer::singleShot(0, this, &MainWindow::layoutOverlayControls);
    if (m_collectionJob) {
        m_collectionJob->disconnect(this);
        m_collectionJob->deleteLater();
        m_collectionJob = nullptr;
    }
}

//================================================================================
void MainWindow::onCollectionAborted(const QString& reason) {
    m_collectionBanner->hide();
    QTimer::singleShot(0, this, &MainWindow::layoutOverlayControls);
    if (m_collectionJob) {
        m_collectionJob->disconnect(this);
        m_collectionJob->deleteLater();
        m_collectionJob = nullptr;
    }
    QMessageBox::critical(
            this, QStringLiteral("GNSS Spoofing Detected"),
            QStringLiteral("Point averaging was stopped and discarded because GNSS spoofing was detected:\n\n%1")
                    .arg(reason));
}

//================================================================================
void MainWindow::onCollectionSpoofingPaused(const QString& reason) {
    if (m_collectionJob == nullptr || m_collectionJob->isActive() == false) {
        return;
    }

    const CollectionOptions opts = m_collectionJob->options();
    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(tr("GNSS Spoofing Detected"));
    box.setText(tr("GNSS spoofing was detected during averaging:\n\n%1\n\n"
                   "Averaging is paused. What would you like to do with the data collected so far?")
                        .arg(reason));

    QPushButton* trimAndKeepButton = nullptr;
    if (opts.averaging == AveragingMode::Local && opts.spoofingMarginSeconds > 0) {
        const QString marginText = (opts.spoofingMarginSeconds % 60 == 0)
                ? tr("%1 min").arg(opts.spoofingMarginSeconds / 60)
                : tr("%1 s").arg(opts.spoofingMarginSeconds);
        trimAndKeepButton = box.addButton(tr("Save (remove last %1)").arg(marginText), QMessageBox::AcceptRole);
    }
    QPushButton* keepAllButton = box.addButton(tr("Save all data"), QMessageBox::ActionRole);
    QPushButton* discardButton = box.addButton(tr("Discard"), QMessageBox::DestructiveRole);
    box.setDefaultButton(trimAndKeepButton ? trimAndKeepButton : keepAllButton);
    box.exec();

    if (m_collectionJob == nullptr || m_collectionJob->isActive() == false) {
        return;
    }
    if (box.clickedButton() == trimAndKeepButton) {
        m_collectionJob->keepAndFinish(true);
    } else if (box.clickedButton() == keepAllButton) {
        m_collectionJob->keepAndFinish(false);
    } else if (box.clickedButton() == discardButton) {
        m_collectionJob->cancel();
    } else {
        m_collectionJob->cancel();
    }
}

//================================================================================
void MainWindow::openSavedPoints() {
    if (m_points.isOpen() == false) {
        QMessageBox::warning(this, QStringLiteral("Saved Points"),
                             QStringLiteral("The points database is not open."));
        return;
    }
    SavedPointsDialog dialog(m_points, m_activeProject, this);
    const bool collecting = m_collectionJob && m_collectionJob->isActive();
    dialog.setBaseReceiver(m_gpsConfig.isExternal() ? &m_serialGps : nullptr,
                           collecting ? QStringLiteral("Finish or cancel the current GPS collection first.")
                                      : QString());
    dialog.exec();
    refreshSavedPointMarkers();
}

//================================================================================
void MainWindow::openPpkProcessDialog() {
    if (m_points.isOpen() == false) {
        QMessageBox::warning(this, QStringLiteral("Process PPK"),
                             QStringLiteral("The points database is not open."));
        return;
    }
    PpkProcessDialog dialog(m_points, m_activeProject, this);
    dialog.exec();
    if (dialog.resultsApplied()) {
        refreshSavedPointMarkers();
    }
}

//================================================================================
void MainWindow::openProjectDialog() {
    if (m_points.isOpen() == false) {
        QMessageBox::warning(this, QStringLiteral("Open Project"),
                             QStringLiteral("The points database is not open."));
        return;
    }
    OpenProjectDialog dialog(m_points, m_activeProject, this);
    if (dialog.exec() == QDialog::Accepted) {
        setActiveProject(dialog.selectedProject());
    } else if (dialog.activeProjectDeleted()) {
        setActiveProject(QString());
    }
    m_sync.schedule();  // a project may have been deleted even if the dialog was cancelled
}

//================================================================================
void MainWindow::openAccountDialog() {
    AccountDialog dialog(m_auth, m_sync, this);
    dialog.exec();
}

//================================================================================
void MainWindow::setActiveProject(const QString& project) {
    m_activeProject = project.trimmed();
    QSettings settings;
    settings.setValue(QStringLiteral("ui/activeProject"), m_activeProject);
    setWindowTitle(m_activeProject.isEmpty()
                           ? QStringLiteral("Point Collector")
                           : QStringLiteral("Point Collector — %1").arg(m_activeProject));
    m_map->setProjectName(m_activeProject);
    refreshSavedPointMarkers();
}

//================================================================================
void MainWindow::refreshSavedPointMarkers() {
    updateSavedPointMarkers();
    m_sync.schedule();
}

//================================================================================
void MainWindow::updateSavedPointMarkers() {
    QVector<SavedPointMarker> markers;
    if (m_points.isOpen()) {
        const QList<PointRecord> records = m_points.list(m_activeProject);
        markers.reserve(records.size());
        for (const PointRecord& record : records) {
            markers.append(SavedPointMarker{record.lat, record.lon, record.name});
        }
    }
    m_map->setSavedPoints(markers);
}

//================================================================================
void MainWindow::onGpsPosition(double lat, double lon, double altitudeMsl, double accuracyMeters) {
    m_lastGpsPosition = GeoCoord{lat, lon, altitudeMsl, true};
    m_map->setGpsPosition(lat, lon, accuracyMeters);
    if (m_collectionJob && m_collectionJob->isActive()) {
        m_collectionJob->onPositionUpdate(lat, lon, altitudeMsl, currentGpsSnapshot());
    }
    if (m_centeredOnFirstGpsFix == false) {
        m_centeredOnFirstGpsFix = true;
        m_map->setCenter(lat, lon);
        m_map->setZoom(Geo::kDefaultZoom);
    }
}

//================================================================================
void MainWindow::centerOnGps() {
    const GeoCoord pos = m_gpsConfig.isExternal() ? m_lastGpsPosition
                                                                                 : m_gps.lastPosition();
    if (pos.valid) {
        m_map->setCenter(pos.lat, pos.lon);
        m_map->setZoom(Geo::kDefaultZoom);
    } else {
        QMessageBox::information(
                this,
                QStringLiteral("GPS"),
                QStringLiteral("No GPS fix available yet."));
    }
}

//================================================================================
void MainWindow::centerOnTelAviv() {
    m_map->setCenter(Geo::kTelAvivLat, Geo::kTelAvivLon);
    m_map->setZoom(Geo::kDefaultZoom);
}

//================================================================================
void MainWindow::showAboutDialog() {
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("About Point Collector"));

    auto* layout = new QVBoxLayout(&dialog);
#ifdef Q_OS_ANDROID
    layout->setContentsMargins(20, 12, 20, 20);
#endif

    auto* header = new QLabel(
            QStringLiteral("<b>Point Collector %1</b> — Cross-platform WGS84 point collection tool.")
                    .arg(QStringLiteral(POINT_COLLECTOR_VERSION)),
            &dialog);
    header->setWordWrap(true);
    layout->addWidget(header);

    auto makeMarkdownTab = [&](const QString& resourcePath, const QString& fallback) {
        auto* browser = new QTextBrowser(&dialog);
        browser->setOpenExternalLinks(true);
#ifdef Q_OS_ANDROID
        browser->setTextInteractionFlags(Qt::LinksAccessibleByMouse);
        QScroller::grabGesture(browser->viewport(), QScroller::LeftMouseButtonGesture);
#endif
        QFile file(resourcePath);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            browser->setMarkdown(QString::fromUtf8(file.readAll()));
        } else {
            browser->setPlainText(fallback);
        }
        return browser;
    };

    auto* tabs = new QTabWidget(&dialog);
    tabs->addTab(makeMarkdownTab(QStringLiteral(":/guide/README.md"), QStringLiteral("README not available.")),
                 tr("Guide"));
    tabs->addTab(makeMarkdownTab(QStringLiteral(":/guide/LICENSE.md"), QStringLiteral("License not available.")),
                 tr("License"));
    layout->addWidget(tabs, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    const QSize hint = dialog.sizeHint();
    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        const QSize avail = screen->availableGeometry().size();
        dialog.setMaximumSize(avail);
#ifdef Q_OS_ANDROID
        dialog.resize(avail);
#else
        dialog.resize(std::min(std::max(680, hint.width()), avail.width()),
                      std::min(std::max(560, hint.height()), avail.height()));
#endif
    } else {
        dialog.resize(std::max(680, hint.width()), std::max(560, hint.height()));
    }

    dialog.exec();
}
