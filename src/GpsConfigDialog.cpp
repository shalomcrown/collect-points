#include "GpsConfigDialog.h"

#include "SerialGpsReader.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QSizePolicy>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr int kSourceInternal = 0;
constexpr int kSourceExternal = 1;
constexpr int kSourceTcp = 2;
constexpr int kSourceUdp = 3;

}  // namespace

//================================================================================
GpsConfigDialog::GpsConfigDialog(const GpsConfig& current, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(tr("Configure GPS"));

    m_sourceCombo = new QComboBox(this);
    m_sourceCombo->addItem(tr("Internal device"), kSourceInternal);
    m_sourceCombo->addItem(tr("External serial device"), kSourceExternal);
    m_sourceCombo->addItem(tr("External TCP (IP:port)"), kSourceTcp);
    m_sourceCombo->addItem(tr("External UDP (port)"), kSourceUdp);
    int sourceIndex = kSourceInternal;
    switch (current.source) {
        case GpsConfig::Source::ExternalSerial: sourceIndex = kSourceExternal; break;
        case GpsConfig::Source::ExternalTcp: sourceIndex = kSourceTcp; break;
        case GpsConfig::Source::ExternalUdp: sourceIndex = kSourceUdp; break;
        case GpsConfig::Source::Internal: sourceIndex = kSourceInternal; break;
    }
    m_sourceCombo->setCurrentIndex(sourceIndex);

    m_deviceCombo = new QComboBox(this);
    m_deviceCombo->setEditable(true);
    m_deviceCombo->setInsertPolicy(QComboBox::NoInsert);
#ifdef Q_OS_ANDROID
    m_deviceCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_sourceCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
#else
    m_deviceCombo->setMinimumContentsLength(32);
#endif

    auto* refreshButton = new QPushButton(tr("Refresh"), this);

    auto* deviceRow = new QHBoxLayout;
    deviceRow->addWidget(m_deviceCombo, 1);
    deviceRow->addWidget(refreshButton);

    m_autoBaudCheck = new QCheckBox(tr("Detect baud rate automatically"), this);
    m_autoBaudCheck->setChecked(current.autoBaud);

    m_baudCombo = new QComboBox(this);
    for (int baud : GpsConfig::baudSearchSequence()) {
        if (m_baudCombo->findData(baud) < 0) {
            m_baudCombo->addItem(QString::number(baud), baud);
        }
    }
    const int baudIndex = m_baudCombo->findData(current.baudRate);
    if (baudIndex >= 0) {
        m_baudCombo->setCurrentIndex(baudIndex);
    }

    m_hostEdit = new QLineEdit(current.networkHost, this);
    m_hostEdit->setPlaceholderText(tr("IP address or hostname (e.g. 192.168.1.50)"));

    m_portSpin = new QSpinBox(this);
    m_portSpin->setRange(1, 65535);
    m_portSpin->setValue(current.networkPort > 0 && current.networkPort <= 65535 ? current.networkPort : 4001);

    m_tokenEdit = new QLineEdit(current.assistNowToken, this);
    m_tokenEdit->setPlaceholderText(tr("Optional u-blox AssistNow token"));

    m_noteLabel = new QLabel(this);
    m_noteLabel->setWordWrap(true);

    auto* form = new QFormLayout;
#ifdef Q_OS_ANDROID
    form->setRowWrapPolicy(QFormLayout::WrapAllRows);
#endif
    form->addRow(tr("Source:"), m_sourceCombo);
    form->addRow(tr("Serial device:"), deviceRow);
    form->addRow(QString(), m_autoBaudCheck);
    form->addRow(tr("Baud rate:"), m_baudCombo);
    form->addRow(tr("Host / IP:"), m_hostEdit);
    form->addRow(tr("Port:"), m_portSpin);
    form->addRow(tr("A-GPS token:"), m_tokenEdit);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);

    auto* layout = new QVBoxLayout(this);
#ifdef Q_OS_ANDROID
    layout->setContentsMargins(20, 12, 20, 20);
#endif
    layout->addLayout(form);
    layout->addWidget(m_noteLabel);
    layout->addWidget(buttons);

    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        const QSize avail = screen->availableGeometry().size();
        setMaximumSize(avail);
#ifdef Q_OS_ANDROID
        resize(avail);
#endif
    }

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(refreshButton, &QPushButton::clicked, this, &GpsConfigDialog::refreshDevices);
    connect(m_sourceCombo, &QComboBox::currentIndexChanged, this, &GpsConfigDialog::updateEnabledState);
    connect(m_autoBaudCheck, &QCheckBox::toggled, this, &GpsConfigDialog::updateEnabledState);

    refreshDevices();
    if (current.devicePath.isEmpty() == false) {
        const int idx = m_deviceCombo->findText(current.devicePath);
        if (idx >= 0) {
            m_deviceCombo->setCurrentIndex(idx);
        } else {
            m_deviceCombo->setEditText(current.devicePath);
        }
    }
    updateEnabledState();
}

//================================================================================
GpsConfig GpsConfigDialog::config() const {
    GpsConfig config;
    switch (m_sourceCombo->currentData().toInt()) {
        case kSourceExternal: config.source = GpsConfig::Source::ExternalSerial; break;
        case kSourceTcp: config.source = GpsConfig::Source::ExternalTcp; break;
        case kSourceUdp: config.source = GpsConfig::Source::ExternalUdp; break;
        default: config.source = GpsConfig::Source::Internal; break;
    }
    config.devicePath = m_deviceCombo->currentText().trimmed();
    config.autoBaud = m_autoBaudCheck->isChecked();
    config.baudRate = m_baudCombo->currentData().toInt();
    config.networkHost = m_hostEdit->text().trimmed();
    config.networkPort = m_portSpin->value();
    config.assistNowToken = m_tokenEdit->text().trimmed();
    return config;
}

//================================================================================
void GpsConfigDialog::refreshDevices() {
    const QString previous = m_deviceCombo->currentText().trimmed();
    const QStringList devices = SerialGpsReader::availableDevices();
    m_deviceCombo->clear();
    m_deviceCombo->addItems(devices);

    if (previous.isEmpty() == false) {
        const int idx = m_deviceCombo->findText(previous);
        if (idx >= 0) {
            m_deviceCombo->setCurrentIndex(idx);
        } else if (devices.isEmpty() == false) {
            m_deviceCombo->setCurrentIndex(0);
        } else {
            m_deviceCombo->setEditText(previous);
        }
    } else if (devices.isEmpty() == false) {
        m_deviceCombo->setCurrentIndex(0);
    }

    if (m_sourceCombo->currentData().toInt() == kSourceExternal && SerialGpsReader::isSupported()) {
        m_noteLabel->setText(devices.isEmpty()
                ? tr("No serial/USB GPS devices detected. Connect the device and tap Refresh.")
                : tr("Found %1 device(s).").arg(devices.size()));
    }
}

//================================================================================
void GpsConfigDialog::updateEnabledState() {
    const int src = m_sourceCombo->currentData().toInt();
    const bool externalSerial = (src == kSourceExternal);
    const bool externalTcp = (src == kSourceTcp);
    const bool externalUdp = (src == kSourceUdp);
    const bool networkActive = externalTcp || externalUdp;
    const bool supported = SerialGpsReader::isSupported();
    const bool serialActive = externalSerial && supported;

    m_deviceCombo->setEnabled(serialActive);
    m_autoBaudCheck->setEnabled(serialActive);
    m_baudCombo->setEnabled(serialActive && m_autoBaudCheck->isChecked() == false);
    m_hostEdit->setEnabled(networkActive);
    m_portSpin->setEnabled(networkActive);
    m_tokenEdit->setEnabled(serialActive || networkActive);

    if (externalTcp) {
        m_hostEdit->setPlaceholderText(tr("IP address or hostname (e.g. 192.168.1.50)"));
        m_noteLabel->setText(tr("Connects to a serial-to-Ethernet TCP stream carrying NMEA, UBX, SBF or NovAtel frames."));
    } else if (externalUdp) {
        m_hostEdit->setPlaceholderText(tr("Optional sender IP filter (leave blank for any)"));
        m_noteLabel->setText(tr("Listens for UDP datagrams on the specified port. Optionally enter a sender IP to filter."));
    } else if (externalSerial && supported == false) {
        m_noteLabel->setText(tr("External serial GPS is not available on this platform yet. "
                                "Windows COM port support is not implemented yet."));
    } else if (m_autoBaudCheck->isChecked() && serialActive) {
        m_noteLabel->setText(tr("Auto-detect tries 921600 down to 4800 baud, then back up, "
                                "and locks onto the first rate that gives valid NMEA, UBX, SBF or NovAtel frames."));
    } else {
        m_noteLabel->clear();
    }
}
