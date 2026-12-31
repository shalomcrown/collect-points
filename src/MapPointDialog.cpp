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
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr int kAvgNone = 0;
constexpr int kAvgLocal = 1;
constexpr int kAvgDevice = 2;

constexpr int kMinDurationSeconds = 10;
constexpr int kMaxDurationSeconds = 30 * 86400;  // 30 days
constexpr int kMinWindowSeconds = 10;
constexpr int kMaxWindowSeconds = 7 * 86400;     // 7 days
constexpr int kMinSpoofingMarginSeconds = 0;
constexpr int kMaxSpoofingMarginSeconds = 7 * 86400;

//================================================================================
// QScrollArea::sizeHint() caps height at a small default even with AdjustToContents.
class ContentScrollArea : public QScrollArea {
public:
    using QScrollArea::QScrollArea;

    //================================================================================
    QSize sizeHint() const override {
        if (widget()) {
            return widget()->sizeHint();
        }
        return QScrollArea::sizeHint();
    }
};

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
    if (context.project.isEmpty() == false) {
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
    if (supportsPpk == false) {
        m_ppkCheck->setToolTip(tr("Requires an external u-blox, NovAtel, or Septentrio receiver."));
    }
    connect(m_ppkCheck, &QCheckBox::toggled, this, &MapPointDialog::updateState);

    const QString durationTip = tr("Accepts seconds (120), units (5m, 1.5h, 2d, 1d 2h), "
                                   "or colon-separated time (H:M, H:M:S, D:H:M:S).");

    m_durationEdit = new QLineEdit(QStringLiteral("120s"), bgGroup);
    m_durationEdit->setPlaceholderText(tr("e.g. 120s, 5m, 1:30, 2d"));
    m_durationEdit->setToolTip(durationTip);
    connect(m_durationEdit, &QLineEdit::textChanged, this, &MapPointDialog::updateState);

    m_minDevSpin = new QDoubleSpinBox(bgGroup);
    m_minDevSpin->setRange(0.001, 100.0);
    m_minDevSpin->setDecimals(3);
    m_minDevSpin->setSingleStep(0.01);
    m_minDevSpin->setValue(0.05);
    m_minDevSpin->setSuffix(tr(" m"));

    m_minDevSpin->setToolTip(tr("Averaging on PC / Phone stops before the max time only if both the spread and "
                                "the receiver's reported accuracy are at or below this value."));

    m_windowEdit = new QLineEdit(QStringLiteral("60s"), bgGroup);
    m_windowEdit->setPlaceholderText(tr("e.g. 60s, 5m, 0:10"));
    m_windowEdit->setToolTip(durationTip);
    connect(m_windowEdit, &QLineEdit::textChanged, this, &MapPointDialog::updateState);

    m_autoContinueSpoofingCheck = new QCheckBox(tr("Automatically continue after spoofing"), bgGroup);
    m_autoContinueSpoofingCheck->setChecked(true);
    m_autoContinueSpoofingCheck->setToolTip(
            tr("When spoofing is detected, pause averaging, discard the preceding spoofing margin of data, "
               "and resume automatically after the same margin passes with no spoofing."));
    connect(m_autoContinueSpoofingCheck, &QCheckBox::toggled, this, &MapPointDialog::updateState);

    m_spoofingMarginEdit = new QLineEdit(QStringLiteral("5m"), bgGroup);
    m_spoofingMarginEdit->setPlaceholderText(tr("e.g. 5m, 300s, 0:05"));
    m_spoofingMarginEdit->setToolTip(
            tr("How much recent data to remove when spoofing is detected, and how long to wait after spoofing "
               "ends before resuming. ") + durationTip);
    connect(m_spoofingMarginEdit, &QLineEdit::textChanged, this, &MapPointDialog::updateState);

    m_keepStaticCheck = new QCheckBox(tr("Keep GPS in static mode when done"), bgGroup);
    m_keepStaticCheck->setChecked(false);

    m_bgHintLabel = new QLabel(bgGroup);
    m_bgHintLabel->setWordWrap(true);
    m_bgHintLabel->setStyleSheet(QStringLiteral("color: #c62828;"));
    m_bgHintLabel->hide();

    m_startBgButton = new QPushButton(tr("Start GPS Collection"), bgGroup);
    connect(m_startBgButton, &QPushButton::clicked, this, &MapPointDialog::chooseBackgroundCollection);

    bgForm->addRow(tr("Averaging:"), m_averagingCombo);
    bgForm->addRow(QString(), m_ppkCheck);
    bgForm->addRow(tr("Max time:"), m_durationEdit);
    bgForm->addRow(tr("Stop early below:"), m_minDevSpin);
    bgForm->addRow(tr("Stability window:"), m_windowEdit);
    bgForm->addRow(QString(), m_autoContinueSpoofingCheck);
    bgForm->addRow(tr("Spoofing margin:"), m_spoofingMarginEdit);
    bgForm->addRow(QString(), m_keepStaticCheck);
    bgForm->addRow(m_bgHintLabel);
    bgForm->addRow(m_startBgButton);

    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->addLayout(form);
    contentLayout->addWidget(m_warningLabel);
    contentLayout->addWidget(m_mapButton);
    contentLayout->addWidget(m_gpsButton);
    contentLayout->addWidget(bgGroup);

    auto* scroll = new ContentScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
    scroll->setWidget(content);

    auto* cancelButton = new QPushButton(tr("Cancel"), this);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);

    auto* rootLayout = new QVBoxLayout(this);
#ifdef Q_OS_ANDROID
    rootLayout->setContentsMargins(20, 12, 20, 20);
#endif
    rootLayout->addWidget(scroll, 1);
    rootLayout->addWidget(cancelButton);

    m_mapCoordLabel->setText(QStringLiteral("%1, %2").arg(context.mapLat, 0, 'f', 7).arg(context.mapLon, 0, 'f', 7));
    updateState();

    const QSize hint = sizeHint();
    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        const QSize avail = screen->availableGeometry().size();
        setMaximumSize(avail);
#ifdef Q_OS_ANDROID
        resize(avail);
#else
        resize(std::min(std::max(440, hint.width()), avail.width()),
               std::min(std::max(620, hint.height()), avail.height()));
#endif
    } else {
        setMinimumWidth(380);
        resize(std::max(440, hint.width()), std::max(620, hint.height()));
    }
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
    opts.durationSeconds = parseDurationSeconds(m_durationEdit->text()).value_or(120);
    opts.minDeviationMeters = m_minDevSpin->value();
    opts.stabilityWindowSeconds = parseDurationSeconds(m_windowEdit->text()).value_or(60);
    opts.autoContinueAfterSpoofing = m_autoContinueSpoofingCheck->isEnabled() && m_autoContinueSpoofingCheck->isChecked();
    opts.spoofingMarginSeconds = parseDurationSeconds(m_spoofingMarginEdit->text()).value_or(300);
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
    const bool hasName = pointName().isEmpty() == false;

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
    const bool nearGps = gps.valid == false || (distance && *distance <= limit);

    if (gps.valid == false) {
        m_warningLabel->setText(tr("No GPS fix yet, so the distance to your position is not checked."));
    } else if (nearGps == false) {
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
    const bool usesWindow = (avgMode == kAvgLocal);
    m_minDevSpin->setEnabled(avgMode != kAvgNone);
    m_windowEdit->setEnabled(usesWindow);
    m_autoContinueSpoofingCheck->setEnabled(usesWindow);
    m_spoofingMarginEdit->setEnabled(usesWindow);
    m_keepStaticCheck->setEnabled(avgMode == kAvgDevice);

    const std::optional<int> durationS = parseDurationSeconds(m_durationEdit->text());
    const bool durationOk = durationS && *durationS >= kMinDurationSeconds && *durationS <= kMaxDurationSeconds;
    const std::optional<int> windowS = parseDurationSeconds(m_windowEdit->text());
    const bool windowOk = usesWindow == false || (windowS && *windowS >= kMinWindowSeconds && *windowS <= kMaxWindowSeconds);
    const std::optional<int> marginS = parseDurationSeconds(m_spoofingMarginEdit->text());
    const bool marginOk = usesWindow == false ||
                          (marginS && *marginS >= kMinSpoofingMarginSeconds && *marginS <= kMaxSpoofingMarginSeconds);

    QString hint;
    if (durationOk == false) {
        hint = tr("Enter a valid max time between 10 s and 30 d (e.g. 120s, 5m, 1:30, 2d).");
    } else if (windowOk == false) {
        hint = tr("Enter a valid stability window between 10 s and 7 d (e.g. 60s, 5m, 0:10).");
    } else if (marginOk == false) {
        hint = tr("Enter a valid spoofing margin between 0 s and 7 d (e.g. 5m, 300s).");
    }
    m_bgHintLabel->setText(hint);
    m_bgHintLabel->setVisible(hint.isEmpty() == false);

    m_startBgButton->setEnabled(hasName && (avgMode != kAvgNone || hasPpk) && durationOk && windowOk && marginOk);
}
