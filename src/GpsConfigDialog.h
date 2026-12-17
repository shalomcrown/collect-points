#pragma once

#include "GpsConfig.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;

//================================================================================
class GpsConfigDialog : public QDialog {
    Q_OBJECT

public:
    explicit GpsConfigDialog(const GpsConfig& current, QWidget* parent = nullptr);

    GpsConfig config() const;

private:
    void refreshDevices();
    void updateEnabledState();

    QComboBox* m_sourceCombo = nullptr;
    QComboBox* m_deviceCombo = nullptr;
    QCheckBox* m_autoBaudCheck = nullptr;
    QComboBox* m_baudCombo = nullptr;
    QLineEdit* m_tokenEdit = nullptr;
    QLabel* m_noteLabel = nullptr;
};
