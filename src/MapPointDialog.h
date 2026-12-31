#pragma once

#include "GnssProtocol.h"
#include "MapPoint.h"
#include "PointCollectionJob.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;

//================================================================================
// Everything the Map Point dialog needs to show and save.
struct MapPointContext {
    double mapLat = 0.0;
    double mapLon = 0.0;
    GpsSnapshot gps;
    GnssProtocol externalProtocol = GnssProtocol::None;
    QString suggestedName;
    QString project;
};

//================================================================================
// Asks for a point name and how to map the point: instant (map / current GPS) or
// background GPS collection (local averaging, on-board GPS averaging, and/or PPK).
class MapPointDialog : public QDialog {
    Q_OBJECT

public:
    explicit MapPointDialog(const MapPointContext& context, QWidget* parent = nullptr);

    QString pointName() const;

    //================================================================================
    PointMethod method() const { return m_method; }

    //================================================================================
    bool isBackgroundCollection() const { return m_backgroundCollection; }

    CollectionOptions collectionOptions() const;

private:
    void chooseMethod(PointMethod method);
    void chooseBackgroundCollection();
    void updateState();

    MapPointContext m_context;
    PointMethod m_method = PointMethod::MapCoordinates;
    bool m_backgroundCollection = false;

    QLineEdit* m_nameEdit = nullptr;
    QLabel* m_mapCoordLabel = nullptr;
    QLabel* m_gpsCoordLabel = nullptr;
    QLabel* m_distanceLabel = nullptr;
    QLabel* m_warningLabel = nullptr;
    QPushButton* m_mapButton = nullptr;
    QPushButton* m_gpsButton = nullptr;

    QComboBox* m_averagingCombo = nullptr;
    QCheckBox* m_ppkCheck = nullptr;
    QLineEdit* m_durationEdit = nullptr;
    QDoubleSpinBox* m_minDevSpin = nullptr;
    QLineEdit* m_windowEdit = nullptr;
    QCheckBox* m_autoContinueSpoofingCheck = nullptr;
    QLineEdit* m_spoofingMarginEdit = nullptr;
    QCheckBox* m_keepStaticCheck = nullptr;
    QLabel* m_bgHintLabel = nullptr;
    QPushButton* m_startBgButton = nullptr;
};
