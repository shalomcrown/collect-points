#pragma once

#include "GnssProtocol.h"
#include "MapPoint.h"

#include <QDialog>

#include <optional>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;

//================================================================================
struct BasePosition {
    double latDeg = 0.0;
    double lonDeg = 0.0;
    std::optional<double> ellipsoidalHeightM;  // empty if the point has no usable height
    double accuracyM = 0.0;                    // 0 if unknown
    bool fromPpk = false;
};

//================================================================================
// The best position a saved point offers for a base: a fixed PPK result, else the saved position.
// Saved heights are above mean sea level, so they are converted with the undulation saved with the
// point, or else the one the receiver reports now (undulationM).
BasePosition basePositionFor(const PointRecord& record, std::optional<double> undulationM);

//================================================================================
// Asks how to set the connected receiver up as a static RTK base at a saved point.
class RtkBaseDialog : public QDialog {
    Q_OBJECT

public:
    RtkBaseDialog(const PointRecord& record, GnssProtocol protocol, std::optional<double> undulationM,
                  const QString& currentPort, QWidget* parent = nullptr);

    BaseStationSettings settings() const;

private:
    void updateState();

    GnssProtocol m_protocol;
    std::optional<double> m_undulationM;
    BasePosition m_position;
    QDoubleSpinBox* m_heightSpin = nullptr;
    QComboBox* m_correctionsCombo = nullptr;
    QComboBox* m_portCombo = nullptr;
    QLabel* m_hintLabel = nullptr;
    QPushButton* m_applyButton = nullptr;
};
