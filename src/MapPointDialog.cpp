#include "MapPointDialog.h"

#include "GeoCoord.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

//================================================================================
MapPointDialog::MapPointDialog(const MapPointContext& context, QWidget* parent)
    : QDialog(parent),
      m_context(context) {
    setWindowTitle(tr("Map Point"));
    setMinimumWidth(360);

    m_nameEdit = new QLineEdit(context.suggestedName, this);
    m_nameEdit->setPlaceholderText(tr("Point name"));
    connect(m_nameEdit, &QLineEdit::textChanged, this, &MapPointDialog::updateState);

    m_mapCoordLabel = new QLabel(this);
    m_gpsCoordLabel = new QLabel(this);
    m_distanceLabel = new QLabel(this);
    m_warningLabel = new QLabel(this);
    m_warningLabel->setWordWrap(true);

    auto* form = new QFormLayout;
    if (!context.project.isEmpty()) {
        form->addRow(tr("Project:"), new QLabel(context.project, this));
    }
    form->addRow(tr("Name:"), m_nameEdit);
    form->addRow(tr("Map point:"), m_mapCoordLabel);
    form->addRow(tr("Current GPS:"), m_gpsCoordLabel);
    form->addRow(tr("Distance:"), m_distanceLabel);

    // Mapping methods. Add new methods here; each maps to a PointMethod value.
    m_mapButton = new QPushButton(tr("Use map coordinates"), this);
    m_gpsButton = new QPushButton(tr("Use current coordinates"), this);
    auto* cancelButton = new QPushButton(tr("Cancel"), this);
    connect(m_mapButton, &QPushButton::clicked, this, [this]() { chooseMethod(PointMethod::MapCoordinates); });
    connect(m_gpsButton, &QPushButton::clicked, this, [this]() { chooseMethod(PointMethod::GpsCoordinates); });
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);

    auto* buttons = new QVBoxLayout;
    buttons->addWidget(m_mapButton);
    buttons->addWidget(m_gpsButton);
    buttons->addWidget(cancelButton);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(m_warningLabel);
    layout->addLayout(buttons);

    m_mapCoordLabel->setText(QStringLiteral("%1, %2").arg(context.mapLat, 0, 'f', 7).arg(context.mapLon, 0, 'f', 7));
    updateState();
}

//================================================================================
QString MapPointDialog::pointName() const {
    return m_nameEdit->text().trimmed();
}

//================================================================================
void MapPointDialog::chooseMethod(PointMethod method) {
    m_method = method;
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
                                   "Move the map so the + is closer, or use current coordinates.")
                                        .arg(*distance, 0, 'f', 1)
                                        .arg(limit, 0, 'f', 1));
    } else {
        m_warningLabel->setText(tr("Within %1 m of your GPS position.").arg(limit, 0, 'f', 1));
    }

    m_mapButton->setEnabled(hasName && nearGps);
    m_gpsButton->setEnabled(hasName && gps.valid);
}
