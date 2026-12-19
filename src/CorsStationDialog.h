#pragma once

#include "CorsDownloader.h"
#include "GeoCoord.h"
#include "MapWidget.h"

#include <QDialog>
#include <QList>
#include <QVector>

class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

//================================================================================
// Interactive CORS station picker: shows the provider's stations with their ~50 km
// PPK coverage circles on a MapWidget alongside a distance-sorted table.
class CorsStationDialog : public QDialog {
    Q_OBJECT

public:
    CorsStationDialog(const QString& providerId,
                      const QString& providerName,
                      const GeoCoord& roverCenter,
                      const QVector<SavedPointMarker>& roverMarkers,
                      QWidget* parent = nullptr);

    QString selectedStationId() const { return m_selectedId; }

private:
    void setStations(const QList<CorsStation>& stations);
    void rebuildTableAndMap();
    void selectStationById(const QString& id, bool panMap);
    void refreshFromNetwork();

    QString m_providerId;
    GeoCoord m_roverCenter;
    QList<CorsStation> m_allStations;
    QList<CorsStation> m_filteredStations;
    QString m_selectedId;

    MapWidget* m_map = nullptr;
    QLineEdit* m_filterEdit = nullptr;
    QTableWidget* m_table = nullptr;
    QLabel* m_statusLabel = nullptr;
    QPushButton* m_refreshButton = nullptr;
    QPushButton* m_selectButton = nullptr;
    CorsDownloader* m_downloader = nullptr;
};
