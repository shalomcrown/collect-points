#include "RtkBaseDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <cmath>

namespace {

constexpr double kNoHeight = -1000.0;

}  // namespace

//================================================================================
BasePosition basePositionFor(const PointRecord& record, std::optional<double> undulationM, bool allowPpkFloat) {
    BasePosition position;
    const bool usablePpk = record.ppkQuality == QStringLiteral("FIX") ||
                           (allowPpkFloat && record.ppkQuality == QStringLiteral("FLOAT"));
    if (record.ppkLat && record.ppkLon && record.ppkAlt && usablePpk) {
        position.latDeg = *record.ppkLat;
        position.lonDeg = *record.ppkLon;
        position.ellipsoidalHeightM = record.ppkAlt;
        position.accuracyM = std::hypot(record.ppkHStdM.value_or(0.0), record.ppkVStdM.value_or(0.0));
        position.fromPpk = true;
        return position;
    }

    position.latDeg = record.lat;
    position.lonDeg = record.lon;
    // The averaging SD is far smaller than the real error, so use the receiver's own accuracy.
    position.accuracyM = std::hypot(record.hAccM.value_or(0.0), record.vAccM.value_or(0.0));
    if (record.alt && std::isfinite(*record.alt)) {
        const std::optional<double> undulation = record.undulationM ? record.undulationM : undulationM;
        if (hasEllipsoidalAlt(record)) {
            position.ellipsoidalHeightM = record.alt;
        } else if (undulation) {
            position.ellipsoidalHeightM = *record.alt + *undulation;
        }
    }
    return position;
}

//================================================================================
RtkBaseDialog::RtkBaseDialog(const PointRecord& record, GnssProtocol protocol, std::optional<double> undulationM,
                             const QString& currentPort, QWidget* parent)
    : QDialog(parent),
      m_record(record),
      m_protocol(protocol),
      m_undulationM(undulationM),
      m_position(basePositionFor(record, undulationM)) {
    setWindowTitle(tr("Set as RTK Base"));

    const bool hasPpkFloat = record.ppkLat && record.ppkLon && record.ppkAlt &&
                             record.ppkQuality == QStringLiteral("FLOAT");
    QWidget* sourceWidget = nullptr;
    if (hasPpkFloat) {
        m_sourceCombo = new QComboBox(this);
        m_sourceCombo->setObjectName(QStringLiteral("sourceCombo"));
        m_sourceCombo->addItem(tr("Saved position"), false);
        QString floatLabel = tr("PPK result (FLOAT)");
        if (record.ppkHStdM && record.ppkVStdM) {
            floatLabel = tr("PPK result (FLOAT — H %1 m, V %2 m)")
                                 .arg(*record.ppkHStdM, 0, 'f', 3)
                                 .arg(*record.ppkVStdM, 0, 'f', 3);
        }
        m_sourceCombo->addItem(floatLabel, true);
        sourceWidget = m_sourceCombo;
    } else {
        sourceWidget = new QLabel(m_position.fromPpk ? tr("PPK result (FIX)") : tr("Saved position"), this);
    }

    m_coordinatesLabel = new QLabel(QStringLiteral("%1, %2")
                                            .arg(m_position.latDeg, 0, 'f', 9)
                                            .arg(m_position.lonDeg, 0, 'f', 9), this);

    m_heightSpin = new QDoubleSpinBox(this);
    m_heightSpin->setObjectName(QStringLiteral("heightSpin"));
    m_heightSpin->setRange(kNoHeight, 10000.0);
    m_heightSpin->setDecimals(4);
    m_heightSpin->setSuffix(tr(" m"));
    m_heightSpin->setSpecialValueText(tr("Enter height"));
    m_heightSpin->setToolTip(tr("Height above the WGS84 ellipsoid, not above sea level."));
    m_heightSpin->setValue(m_position.ellipsoidalHeightM.value_or(kNoHeight));

    m_correctionsCombo = new QComboBox(this);
    m_correctionsCombo->setObjectName(QStringLiteral("correctionsCombo"));
    m_correctionsCombo->addItem(tr("RTCM 3 (any rover)"), static_cast<int>(RtkCorrections::Rtcm3));
    if (protocol == GnssProtocol::NovatelBinary) {
        m_correctionsCombo->addItem(tr("NovAtel native (NovAtel rovers only)"),
                                    static_cast<int>(RtkCorrections::NovatelNative));
    }
    m_correctionsCombo->addItem(tr("Do not change (fixed position only)"), static_cast<int>(RtkCorrections::None));

    m_portCombo = new QComboBox(this);
    m_portCombo->setObjectName(QStringLiteral("portCombo"));
    if (protocol == GnssProtocol::Ubx) {
        m_portCombo->addItem(tr("USB, UART1 and UART2"), QString());
    } else {
        const QStringList ports = protocol == GnssProtocol::Sbf
                ? QStringList{QStringLiteral("COM1"), QStringLiteral("COM2"), QStringLiteral("COM3"),
                              QStringLiteral("COM4"), QStringLiteral("USB1"), QStringLiteral("USB2")}
                : QStringList{QStringLiteral("COM1"), QStringLiteral("COM2"), QStringLiteral("COM3"),
                              QStringLiteral("USB1"), QStringLiteral("USB2"), QStringLiteral("USB3")};
        m_portCombo->addItem(tr("Choose a port"), QString());
        for (const QString& port : ports) {
            m_portCombo->addItem(port == currentPort ? tr("%1 (this connection)").arg(port) : port, port);
        }
    }

    m_hintLabel = new QLabel(this);
    m_hintLabel->setWordWrap(true);

    auto* form = new QFormLayout;
    form->addRow(tr("Point:"), new QLabel(record.name, this));
    form->addRow(tr("Source:"), sourceWidget);
    form->addRow(tr("Position:"), m_coordinatesLabel);
    form->addRow(tr("Ellipsoidal height:"), m_heightSpin);
    form->addRow(tr("Corrections:"), m_correctionsCombo);
    form->addRow(tr("Send on port:"), m_portCombo);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_applyButton = buttons->addButton(tr("Set as Base"), QDialogButtonBox::AcceptRole);
    m_applyButton->setObjectName(QStringLiteral("applyButton"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
#ifdef Q_OS_ANDROID
    layout->setContentsMargins(20, 12, 20, 20);
#else
    setMinimumWidth(420);
#endif
    layout->addLayout(form);
    layout->addWidget(m_hintLabel);
    layout->addWidget(buttons);

    if (m_sourceCombo) {
        connect(m_sourceCombo, &QComboBox::currentIndexChanged, this, &RtkBaseDialog::applyPositionSource);
    }
    connect(m_heightSpin, &QDoubleSpinBox::valueChanged, this, &RtkBaseDialog::updateState);
    connect(m_correctionsCombo, &QComboBox::currentIndexChanged, this, &RtkBaseDialog::updateState);
    connect(m_portCombo, &QComboBox::currentIndexChanged, this, &RtkBaseDialog::updateState);
    updateState();
}

//================================================================================
void RtkBaseDialog::applyPositionSource() {
    const bool useFloat = m_sourceCombo && m_sourceCombo->currentData().toBool();
    m_position = basePositionFor(m_record, m_undulationM, useFloat);
    m_coordinatesLabel->setText(QStringLiteral("%1, %2")
                                        .arg(m_position.latDeg, 0, 'f', 9)
                                        .arg(m_position.lonDeg, 0, 'f', 9));
    m_heightSpin->setValue(m_position.ellipsoidalHeightM.value_or(kNoHeight));
    updateState();
}

//================================================================================
BaseStationSettings RtkBaseDialog::settings() const {
    BaseStationSettings s;
    s.latDeg = m_position.latDeg;
    s.lonDeg = m_position.lonDeg;
    s.ellipsoidalHeightM = m_heightSpin->value();
    s.undulationM = m_undulationM;
    s.accuracyM = m_position.accuracyM;
    s.corrections = static_cast<RtkCorrections>(m_correctionsCombo->currentData().toInt());
    s.port = m_portCombo->currentData().toString().toStdString();
    return s;
}

//================================================================================
void RtkBaseDialog::updateState() {
    const auto corrections = static_cast<RtkCorrections>(m_correctionsCombo->currentData().toInt());
    m_portCombo->setEnabled(corrections != RtkCorrections::None && m_protocol != GnssProtocol::Ubx);

    const bool hasHeight = m_heightSpin->value() > kNoHeight;
    m_applyButton->setEnabled(hasHeight && GnssCmd::baseStationCommands(m_protocol, settings()).empty() == false);

    QString hint = tr("The antenna must stay on this point. Any error in its position moves every rover position.");
    if (m_sourceCombo && m_sourceCombo->currentData().toBool()) {
        hint = tr("Using a PPK FLOAT solution (ambiguities were not fixed). Check the H/V SD before relying on it. ")
               + hint;
    }
    if (m_protocol == GnssProtocol::NovatelBinary && m_undulationM.has_value() == false) {
        hint = tr("Wait for the receiver to get a position fix. It is needed to convert the height.");
    } else if (hasHeight == false) {
        hint = tr("This point has no height that can be converted yet. Enter the height above the WGS84 ellipsoid, "
                  "not above sea level.");
    } else if (m_protocol == GnssProtocol::NovatelBinary && corrections == RtkCorrections::Rtcm3) {
        hint += QLatin1Char(' ') + tr("The chosen port will send only RTCM. If this app is connected to that port, "
                                      "it stops getting positions until the receiver restarts.");
    }
    m_hintLabel->setText(hint);
}
