#pragma once

#include "GnssProtocol.h"
#include "MapPoint.h"

#include <QDialog>

class QLabel;
class QPushButton;

//================================================================================
// Shown when background averaging / PPK collection completes (and from Saved Points).
// Lets the user share/export the raw PPK file or convert it to RINEX 3.04.
class PpkFinishDialog : public QDialog {
    Q_OBJECT

public:
    PpkFinishDialog(const PointRecord& record, GnssProtocol ppkProtocol, QWidget* parent = nullptr);

private:
    void exportRawFile();
    void convertToRinex();

    PointRecord m_record;
    GnssProtocol m_protocol = GnssProtocol::None;
    QLabel* m_statusLabel = nullptr;
    QPushButton* m_exportRawButton = nullptr;
    QPushButton* m_rinexButton = nullptr;
};
