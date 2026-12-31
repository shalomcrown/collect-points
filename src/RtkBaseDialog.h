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
// The best position a saved point offers for a base: a fixed PPK result (or FLOAT when
// allowPpkFloat is true), else the saved position. Saved heights are above mean sea level, so they
// are converted with the undulation saved with the point, or else the one the receiver reports now.
BasePosition basePositionFor(const PointRecord& record, std::optional<double> undulationM,
                             bool allowPpkFloat = false);

//================================================================================
// Asks how to set the connected receiver up as a static RTK base at a saved point.
class RtkBaseDialog : public QDialog {
    Q_OBJECT

public:
    RtkBaseDialog(const PointRecord& record, GnssProtocol protocol, std::optional<double> undulationM,
                  const QString& currentPort, QWidget* parent = nullptr);

    BaseStationSettings settings() const;

private:
    void applyPositionSource();
    void updateState();

    PointRecord m_record;
    GnssProtocol m_protocol;
    std::optional<double> m_undulationM;
    BasePosition m_position;
    QComboBox* m_sourceCombo = nullptr;
    QLabel* m_coordinatesLabel = nullptr;
    QDoubleSpinBox* m_heightSpin = nullptr;
    QComboBox* m_correctionsCombo = nullptr;
    QComboBox* m_portCombo = nullptr;
    QLabel* m_hintLabel = nullptr;
    QPushButton* m_applyButton = nullptr;
};
