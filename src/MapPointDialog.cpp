#include "MapPointDialog.h"

#include "GeoCoord.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr int kAvgNone = 0;
constexpr int kAvgLocal = 1;
constexpr int kAvgDevice = 2;

}  // namespace

//================================================================================
MapPointDialog::MapPointDialog(const MapPointContext& context, QWidget* parent)
    : QDialog(parent),
      m_context(context) {
    setWindowTitle(tr("Map Point"));

    auto* content = new QWidget(this);

    m_nameEdit = new QLineEdit(context.suggestedName, content);
    m_nameEdit->setPlaceholderText(tr("Point name"));
    connect(m_nameEdit, &QLineEdit::textChanged, this, &MapPointDialog::updateState);

    m_mapCoordLabel = new QLabel(content);
    m_gpsCoordLabel = new QLabel(content);
    m_distanceLabel = new QLabel(content);
    m_warningLabel = new QLabel(content);
    m_warningLabel->setWordWrap(true);

    auto* form = new QFormLayout;
    if (!context.project.isEmpty()) {
        form->addRow(tr("Project:"), new QLabel(context.project, content));
    }
    form->addRow(tr("Name:"), m_nameEdit);
    form->addRow(tr("Map point:"), m_mapCoordLabel);
    form->addRow(tr("Current GPS:"), m_gpsCoordLabel);
    form->addRow(tr("Distance:"), m_distanceLabel);

    m_mapButton = new QPushButton(tr("Use map coordinates"), content);
    m_gpsButton = new QPushButton(tr("Use current coordinates"), content);
    connect(m_mapButton, &QPushButton::clicked, this, [this]() { chooseMethod(PointMethod::MapCoordinates); });
    connect(m_gpsButton, &QPushButton::clicked, this, [this]() { chooseMethod(PointMethod::GpsCoordinates); });

    // Background GPS device options: local averaging, on-board averaging (u-blox/NovAtel), and PPK.
    auto* bgGroup = new QGroupBox(tr("Use GPS device (background)"), content);
    auto* bgForm = new QFormLayout(bgGroup);

    const bool supportsDeviceAvg = (context.externalProtocol == GnssProtocol::Ubx ||
                                    context.externalProtocol == GnssProtocol::NovatelBinary);
    const bool supportsPpk = (context.externalProtocol == GnssProtocol::Ubx ||
                              context.externalProtocol == GnssProtocol::NovatelBinary ||
                              context.externalProtocol == GnssProtocol::Sbf);

    m_averagingCombo = new QComboBox(bgGroup);
    m_averagingCombo->addItem(tr("Average on PC / Phone"), kAvgLocal);
    if (supportsDeviceAvg) {
        m_averagingCombo->addItem(tr("Average on GPS device"), kAvgDevice);
    }
    m_averagingCombo->addItem(tr("None (PPK only)"), kAvgNone);
    connect(m_averagingCombo, &QComboBox::currentIndexChanged, this, &MapPointDialog::updateState);

    m_ppkCheck = new QCheckBox(tr("Collect PPK raw data"), bgGroup);
    m_ppkCheck->setEnabled(supportsPpk);
    if (!supportsPpk) {
        m_ppkCheck->setToolTip(tr("Requires an external u-blox, NovAtel, or Septentrio receiver."));
    }
    connect(m_ppkCheck, &QCheckBox::toggled, this, &MapPointDialog::updateState);

    m_durationSpin = new QSpinBox(bgGroup);
    m_durationSpin->setRange(10, 86400);
    m_durationSpin->setValue(120);
    m_durationSpin->setSuffix(tr(" s"));

    m_minDevSpin = new QDoubleSpinBox(bgGroup);
    m_minDevSpin->setRange(0.001, 100.0);
    m_minDevSpin->setDecimals(3);
    m_minDevSpin->setSingleStep(0.01);
    m_minDevSpin->setValue(0.05);
    m_minDevSpin->setSuffix(tr(" m"));

    m_minDevSpin->setToolTip(tr("Averaging on PC / Phone stops before the max time only if both the spread and "
                                "the receiver's reported accuracy are at or below this value."));

    m_windowSpin = new QSpinBox(bgGroup);
    m_windowSpin->setRange(10, 3600);
    m_windowSpin->setValue(60);
    m_windowSpin->setSuffix(tr(" s"));

    m_keepStaticCheck = new QCheckBox(tr("Keep GPS in static mode when done"), bgGroup);
    m_keepStaticCheck->setChecked(false);

    m_startBgButton = new QPushButton(tr("Start GPS Collection"), bgGroup);
    connect(m_startBgButton, &QPushButton::clicked, this, &MapPointDialog::chooseBackgroundCollection);

    bgForm->addRow(tr("Averaging:"), m_averagingCombo);
    bgForm->addRow(QString(), m_ppkCheck);
    bgForm->addRow(tr("Max time:"), m_durationSpin);
    bgForm->addRow(tr("Stop early below:"), m_minDevSpin);
    bgForm->addRow(tr("Stability window:"), m_windowSpin);
    bgForm->addRow(QString(), m_keepStaticCheck);
    bgForm->addRow(m_startBgButton);

    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->addLayout(form);
    contentLayout->addWidget(m_warningLabel);
    contentLayout->addWidget(m_mapButton);
    contentLayout->addWidget(m_gpsButton);
    contentLayout->addWidget(bgGroup);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(content);

    auto* cancelButton = new QPushButton(tr("Cancel"), this);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);

    auto* rootLayout = new QVBoxLayout(this);
#ifdef Q_OS_ANDROID
    rootLayout->setContentsMargins(20, 12, 20, 20);
#endif
    rootLayout->addWidget(scroll, 1);
    rootLayout->addWidget(cancelButton);

    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        const QSize avail = screen->availableGeometry().size();
        setMaximumSize(avail);
#ifdef Q_OS_ANDROID
        resize(avail);
#else
        resize(std::min(440, avail.width()), std::min(620, avail.height()));
#endif
    } else {
        setMinimumWidth(380);
    }

    m_mapCoordLabel->setText(QStringLiteral("%1, %2").arg(context.mapLat, 0, 'f', 7).arg(context.mapLon, 0, 'f', 7));
    updateState();
}

//================================================================================
QString MapPointDialog::pointName() const {
    return m_nameEdit->text().trimmed();
}

//================================================================================
CollectionOptions MapPointDialog::collectionOptions() const {
    CollectionOptions opts;
    opts.pointName = pointName();
    opts.project = m_context.project;
    opts.mapLat = m_context.mapLat;
    opts.mapLon = m_context.mapLon;

    const int avgMode = m_averagingCombo->currentData().toInt();
    if (avgMode == kAvgLocal) {
        opts.averaging = AveragingMode::Local;
    }
    else if (avgMode == kAvgDevice) {
        opts.averaging = AveragingMode::Device;
    }
    else {
        opts.averaging = AveragingMode::None;
    }

    opts.collectPpk = m_ppkCheck->isEnabled() && m_ppkCheck->isChecked();
    opts.durationSeconds = m_durationSpin->value();
    opts.minDeviationMeters = m_minDevSpin->value();
    opts.stabilityWindowSeconds = m_windowSpin->value();
    opts.keepStaticMode = m_keepStaticCheck->isEnabled() && m_keepStaticCheck->isChecked();
    return opts;
}

//================================================================================
void MapPointDialog::chooseMethod(PointMethod method) {
    m_method = method;
    m_backgroundCollection = false;
    accept();
}

//================================================================================
void MapPointDialog::chooseBackgroundCollection() {
    m_backgroundCollection = true;
    accept();
}

//================================================================================
void MapPointDialog::updateState() {
    const GpsSnapshot& gps = m_context.gps;
    const bool hasName = !pointName().isEmpty();

    if (gps.valid) {
        QString gpsText = QStringLiteral("%1, %2").arg(gps.lat, 0, 'f', 7).arg(gps.lon, 0, 'f', 7);
        if (gps.altMsl) {
            gpsText += QStringLiteral("  (%1 m)").arg(*gps.altMsl, 0, 'f', 1);
        }
        m_gpsCoordLabel->setText(gpsText);
    } else {
        m_gpsCoordLabel->setText(tr("No GPS fix"));
    }

    std::optional<double> distance;
    if (gps.valid) {
        distance = Geo::distanceMeters(m_context.mapLat, m_context.mapLon, gps.lat, gps.lon);
        m_distanceLabel->setText(tr("%1 m").arg(*distance, 0, 'f', 1));
    } else {
        m_distanceLabel->setText(tr("—"));
    }

    const double limit = proximityLimitMeters(gps.hAccM);
    const bool nearGps = !gps.valid || (distance && *distance <= limit);

    if (!gps.valid) {
        m_warningLabel->setText(tr("No GPS fix yet, so the distance to your position is not checked."));
    } else if (!nearGps) {
        m_warningLabel->setText(tr("The map point is %1 m from your GPS position. The limit is %2 m. "
                                   "Move the map so the + is closer, or use current/averaged GPS coordinates.")
                                        .arg(*distance, 0, 'f', 1)
                                        .arg(limit, 0, 'f', 1));
    } else {
        m_warningLabel->setText(tr("Within %1 m of your GPS position.").arg(limit, 0, 'f', 1));
    }

    m_mapButton->setEnabled(hasName && nearGps);
    m_gpsButton->setEnabled(hasName && gps.valid);

    const int avgMode = m_averagingCombo->currentData().toInt();
    const bool hasPpk = m_ppkCheck->isEnabled() && m_ppkCheck->isChecked();
    m_minDevSpin->setEnabled(avgMode != kAvgNone);
    m_windowSpin->setEnabled(avgMode == kAvgLocal);
    m_keepStaticCheck->setEnabled(avgMode == kAvgDevice);
    m_startBgButton->setEnabled(hasName && (avgMode != kAvgNone || hasPpk));
}
