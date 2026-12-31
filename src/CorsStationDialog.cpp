#include "CorsStationDialog.h"

#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QScroller>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

//================================================================================
CorsStationDialog::CorsStationDialog(const QString& providerId,
                                     const QString& providerName,
                                     const GeoCoord& roverCenter,
                                     const QVector<SavedPointMarker>& roverMarkers,
                                     QWidget* parent)
    : QDialog(parent)
    , m_providerId(providerId)
    , m_roverCenter(roverCenter)
    , m_downloader(new CorsDownloader(this)) {
    setWindowTitle(tr("Select CORS Station — %1").arg(providerName));

    auto* root = new QVBoxLayout(this);
#ifdef Q_OS_ANDROID
    root->setContentsMargins(20, 12, 20, 20);
#endif

    // Top bar: search filter + refresh from network
    auto* topBar = new QHBoxLayout();
    topBar->addWidget(new QLabel(tr("Filter:"), this));
    m_filterEdit = new QLineEdit(this);
    m_filterEdit->setPlaceholderText(tr("Filter by station ID, name, or country..."));
    topBar->addWidget(m_filterEdit, 1);
    m_refreshButton = new QPushButton(tr("Refresh List"), this);
    topBar->addWidget(m_refreshButton);
    root->addLayout(topBar);

    auto* splitter = new QSplitter(Qt::Vertical, this);

    // Interactive map showing rover points and CORS station coverage circles
    m_map = new MapWidget(splitter);
#ifdef Q_OS_ANDROID
    m_map->setMinimumHeight(180);
#else
    m_map->setMinimumHeight(260);
#endif
    m_map->setSavedPoints(roverMarkers);
    if (m_roverCenter.valid) {
        m_map->setCenter(m_roverCenter.lat, m_roverCenter.lon);
        m_map->setZoom(8.0);
    } else {
        m_map->setZoom(4.0);
    }
    splitter->addWidget(m_map);

    // Distance-sorted station table
    m_table = new QTableWidget(0, 5, splitter);
    m_table->setHorizontalHeaderLabels({
            tr("Station ID"),
            tr("Name"),
            tr("Country"),
            tr("Distance (km)"),
            tr("PPK Range (~50 km)"),
    });
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
#ifdef Q_OS_ANDROID
    QScroller::grabGesture(m_table->viewport(), QScroller::LeftMouseButtonGesture);
#endif
    splitter->addWidget(m_table);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    root->addWidget(splitter, 1);

    m_statusLabel = new QLabel(this);
    m_statusLabel->setWordWrap(true);
    root->addWidget(m_statusLabel);

    auto* buttons = new QHBoxLayout();
    buttons->addStretch();
    m_selectButton = new QPushButton(tr("Select Station"), this);
    m_selectButton->setEnabled(false);
    auto* cancelButton = new QPushButton(tr("Cancel"), this);
    buttons->addWidget(m_selectButton);
    buttons->addWidget(cancelButton);
    root->addLayout(buttons);

    connect(m_filterEdit, &QLineEdit::textChanged, this, &CorsStationDialog::rebuildTableAndMap);
    connect(m_refreshButton, &QPushButton::clicked, this, &CorsStationDialog::refreshFromNetwork);
    connect(m_selectButton, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);

    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() {
        const auto items = m_table->selectedItems();
        if (items.isEmpty()) {
            return;
        }
        const int row = items.first()->row();
        if (row >= 0 && row < m_filteredStations.size()) {
            selectStationById(m_filteredStations[row].id, true);
        }
    });
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (row >= 0 && row < m_filteredStations.size()) {
            m_selectedId = m_filteredStations[row].id;
            accept();
        }
    });
    connect(m_map, &MapWidget::coverageCircleClicked, this, [this](const QString& id) {
        selectStationById(id, false);
    });
    connect(m_downloader, &CorsDownloader::stationCatalogReady, this,
            [this](const QList<CorsStation>& stations, const QString& err) {
                m_refreshButton->setEnabled(true);
                setStations(stations);
                if (err.isEmpty() == false) {
                    m_statusLabel->setText(err);
                } else {
                    m_statusLabel->setText(tr("Loaded %1 station(s). Click a station on the map or table.")
                                                   .arg(stations.size()));
                }
            });

    setStations(CorsDownloader::builtInStations(m_providerId));

    const QSize hint = sizeHint();
    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        const QSize avail = screen->availableGeometry().size();
        setMaximumSize(avail);
#ifdef Q_OS_ANDROID
        resize(avail);
#else
        resize(std::min(std::max(860, hint.width()), avail.width()),
               std::min(std::max(620, hint.height()), avail.height()));
#endif
    } else {
        resize(std::max(860, hint.width()), std::max(620, hint.height()));
    }
}

//================================================================================
void CorsStationDialog::setStations(const QList<CorsStation>& stations) {
    m_allStations = stations;
    if (m_roverCenter.valid) {
        std::sort(m_allStations.begin(), m_allStations.end(), [this](const CorsStation& a, const CorsStation& b) {
            const double da = Geo::distanceMeters(m_roverCenter.lat, m_roverCenter.lon, a.lat, a.lon);
            const double db = Geo::distanceMeters(m_roverCenter.lat, m_roverCenter.lon, b.lat, b.lon);
            return da < db;
        });
    }
    rebuildTableAndMap();
    m_statusLabel->setText(tr("Showing %1 station(s). Click a station on the map or table to select.")
                                   .arg(m_filteredStations.size()));
}

//================================================================================
void CorsStationDialog::rebuildTableAndMap() {
    const QString needle = m_filterEdit->text().trimmed().toLower();
    m_filteredStations.clear();
    for (const CorsStation& s : m_allStations) {
        if (needle.isEmpty() ||
            s.id.toLower().contains(needle) ||
            s.name.toLower().contains(needle) ||
            s.country.toLower().contains(needle)) {
            m_filteredStations.append(s);
        }
    }

    m_table->blockSignals(true);
    m_table->setRowCount(m_filteredStations.size());
    QVector<CoverageCircleOverlay> circles;
    circles.reserve(m_filteredStations.size());

    int selectedRow = -1;
    for (int row = 0; row < m_filteredStations.size(); ++row) {
        const CorsStation& s = m_filteredStations[row];
        const bool isSel = (m_selectedId.isEmpty() == false && s.id == m_selectedId);
        if (isSel) {
            selectedRow = row;
        }

        m_table->setItem(row, 0, new QTableWidgetItem(s.id.toUpper()));
        m_table->setItem(row, 1, new QTableWidgetItem(s.name));
        m_table->setItem(row, 2, new QTableWidgetItem(s.country));

        if (m_roverCenter.valid) {
            const double distKm = Geo::distanceMeters(m_roverCenter.lat, m_roverCenter.lon, s.lat, s.lon) / 1000.0;
            m_table->setItem(row, 3, new QTableWidgetItem(QString::number(distKm, 'f', 1)));
            m_table->setItem(row, 4, new QTableWidgetItem(distKm <= s.coverageRadiusKm ? tr("In range") : tr("Far")));
        } else {
            m_table->setItem(row, 3, new QTableWidgetItem(QStringLiteral("—")));
            m_table->setItem(row, 4, new QTableWidgetItem(QStringLiteral("—")));
        }

        CoverageCircleOverlay c;
        c.id = s.id;
        c.label = s.id.toUpper();
        c.lat = s.lat;
        c.lon = s.lon;
        c.radiusKm = s.coverageRadiusKm;
        c.selected = isSel;
        circles.append(c);
    }

    if (selectedRow >= 0) {
        m_table->selectRow(selectedRow);
    }
    m_table->blockSignals(false);
    m_map->setCoverageCircles(circles);
}

//================================================================================
void CorsStationDialog::selectStationById(const QString& id, bool panMap) {
    m_selectedId = id.toLower();
    m_selectButton->setEnabled(m_selectedId.isEmpty() == false);
    rebuildTableAndMap();

    if (panMap) {
        for (const CorsStation& s : m_filteredStations) {
            if (s.id == m_selectedId) {
                m_map->setCenter(s.lat, s.lon);
                break;
            }
        }
    }
}

//================================================================================
void CorsStationDialog::refreshFromNetwork() {
    m_refreshButton->setEnabled(false);
    m_statusLabel->setText(tr("Fetching station list from network..."));
    m_downloader->fetchStationCatalog(m_providerId);
}
