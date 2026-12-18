#pragma once

#include "MapPoint.h"

#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;

//================================================================================
// Everything the Map Point dialog needs to show and save.
struct MapPointContext {
    double mapLat = 0.0;
    double mapLon = 0.0;
    GpsSnapshot gps;
    QString suggestedName;
    QString project;
};

//================================================================================
// Asks for a point name and how to map the point, after checking it is near the GPS fix.
class MapPointDialog : public QDialog {
    Q_OBJECT

public:
    explicit MapPointDialog(const MapPointContext& context, QWidget* parent = nullptr);

    QString pointName() const;
    //================================================================================
    PointMethod method() const { return m_method; }  // valid after accept()

private:
    void chooseMethod(PointMethod method);
    void updateState();

    MapPointContext m_context;
    PointMethod m_method = PointMethod::MapCoordinates;

    QLineEdit* m_nameEdit = nullptr;
    QLabel* m_mapCoordLabel = nullptr;
    QLabel* m_gpsCoordLabel = nullptr;
    QLabel* m_distanceLabel = nullptr;
    QLabel* m_warningLabel = nullptr;
    QPushButton* m_mapButton = nullptr;
    QPushButton* m_gpsButton = nullptr;
};
