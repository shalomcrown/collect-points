#include "MainWindow.h"
#include "GeoCoord.h"
#include "MapWidget.h"
#include "OverlayIcons.h"
#include "TileSourceDialog.h"
#include "point_collector_version.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QResizeEvent>
#include <QSize>
#include <QTimer>

namespace {

constexpr int kMenuButtonSize = 44;
constexpr int kMenuIconSize = 24;
constexpr int kOverlayButtonSize = 38;
constexpr int kGpsIconSize = 20;

}  // namespace

//================================================================================
MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent),
      m_map(new MapWidget(this)),
      m_gps(this) {
    setWindowTitle(QStringLiteral("Point Collector"));
    resize(1024, 720);
    setCentralWidget(m_map);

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

    connect(&m_gps,
            &LocalGpsService::positionUpdated,
            this,
            [this](double lat, double lon, double, double accuracyMeters) {
                m_map->setGpsPosition(lat, lon, accuracyMeters);
                if (!m_centeredOnFirstGpsFix) {
                    m_centeredOnFirstGpsFix = true;
                    m_map->setCenter(lat, lon);
                    m_map->setZoom(Geo::kDefaultZoom);
                }
            });
    // Deferred so the event loop is running when the Android permission dialog is answered.
    QTimer::singleShot(0, this, [this]() { m_gps.start(); });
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
    m_androidMenu->addSeparator();
    m_androidMenu->addAction(QStringLiteral("Center on GPS"), this, &MainWindow::centerOnGps);
    m_androidMenu->addAction(QStringLiteral("Center on Tel Aviv"), this, &MainWindow::centerOnTelAviv);
    m_androidMenu->addSeparator();
    m_androidMenu->addAction(QStringLiteral("About"), this, &MainWindow::showAboutDialog);
#else
    QMenu* fileMenu = menuBar()->addMenu(QStringLiteral("&File"));
    fileMenu->addAction(QStringLiteral("E&xit"), qApp, &QApplication::quit);

    QMenu* mapMenu = menuBar()->addMenu(QStringLiteral("&Map"));
    m_tileSourceMenu = mapMenu->addMenu(QStringLiteral("&Tile Source"));
    mapMenu->addAction(QStringLiteral("&Configure Tile Sources..."), this, &MainWindow::openTileSourceDialog);
    mapMenu->addSeparator();
    mapMenu->addAction(QStringLiteral("Center on &GPS"), this, &MainWindow::centerOnGps);
    mapMenu->addAction(QStringLiteral("Center on &Tel Aviv"), this, &MainWindow::centerOnTelAviv);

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
    m_gpsBtn->move(rightX, kMargin + (m_zoomInBtn->height() + kGap) * 2 + kGap);
}

//================================================================================
void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    layoutOverlayControls();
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
void MainWindow::centerOnGps() {
    const GeoCoord pos = m_gps.lastPosition();
    if (pos.valid) {
        m_map->setCenter(pos.lat, pos.lon);
        m_map->setZoom(Geo::kDefaultZoom);
    } else {
        QMessageBox::information(
                this,
                QStringLiteral("Local GPS"),
                QStringLiteral("No local GPS fix available yet."));
    }
}

//================================================================================
void MainWindow::centerOnTelAviv() {
    m_map->setCenter(Geo::kTelAvivLat, Geo::kTelAvivLon);
    m_map->setZoom(Geo::kDefaultZoom);
}

//================================================================================
void MainWindow::showAboutDialog() {
    QMessageBox::about(
            this,
            QStringLiteral("About Point Collector"),
            QStringLiteral("Point Collector %1\nCross-platform WGS84 point collection tool.")
                    .arg(QStringLiteral(POINT_COLLECTOR_VERSION)));
}
