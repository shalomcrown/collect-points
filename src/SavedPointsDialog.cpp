#include "SavedPointsDialog.h"

#include "GeoCoord.h"
#include "PointDatabase.h"
#include "PpkFinishDialog.h"
#include "RtkBaseDialog.h"
#include "SerialGpsReader.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QScroller>
#include <QStandardPaths>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#endif

namespace {

constexpr int kIdRole = Qt::UserRole + 1;
constexpr double kMaxBaseDistanceMeters = 20.0;

//================================================================================
QString optionalText(const std::optional<double>& value, int precision) {
    return value ? QString::number(*value, 'f', precision) : QString();
}

//================================================================================
QString displayTimestamp(const QString& isoUtc) {
    QString text = isoUtc;
    text.replace(QLatin1Char('T'), QLatin1Char(' '));
    text.remove(QLatin1Char('Z'));
    return text;
}

#ifdef Q_OS_ANDROID
//================================================================================
void shareCsvOnAndroid(const QString& path) {
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    const QJniObject jPath = QJniObject::fromString(path);
    const QJniObject jMime = QJniObject::fromString(QStringLiteral("text/csv"));
    const QJniObject jTitle = QJniObject::fromString(QStringLiteral("Point Collector points"));
    QJniObject::callStaticMethod<void>(
            "com/kirayim/pointcollector/ShareHelper",
            "shareFile",
            "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V",
            activity.object<jobject>(),
            jPath.object<jstring>(),
            jMime.object<jstring>(),
            jTitle.object<jstring>());
}
#endif

}  // namespace

//================================================================================
SavedPointsDialog::SavedPointsDialog(PointDatabase& database, const QString& projectFilter,
                                     QWidget* parent)
    : QDialog(parent),
      m_database(database),
      m_projectFilter(projectFilter) {
    setWindowTitle(m_projectFilter.isEmpty()
                           ? tr("Saved Points")
                           : tr("Saved Points — %1").arg(m_projectFilter));

    m_table = new QTableWidget(0, 19, this);
    m_table->setHorizontalHeaderLabels({
            tr("Name"), tr("Project"), tr("Date/time (UTC)"), tr("Lat"), tr("Lon"), tr("Alt (m)"),
            tr("Method"), tr("Avg H SD (m)"), tr("Avg V SD (m)"),
            tr("H acc (m)"), tr("V acc (m)"), tr("GPS type"), tr("Sats used/view"),
            tr("HDOP"), tr("PDOP"), tr("PPK"), tr("PPK Quality"), tr("Duration (s)"), tr("Stopped")});
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setStretchLastSection(false);
    m_table->setAlternatingRowColors(true);
    m_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_table->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_table->setMinimumSize(0, 0);
#ifdef Q_OS_ANDROID
    QScroller::grabGesture(m_table->viewport(), QScroller::LeftMouseButtonGesture);
#endif

    m_deleteButton = new QPushButton(tr("Delete"), this);
    m_ppkButton = new QPushButton(tr("PPK / RINEX..."), this);
    m_rtkBaseButton = new QPushButton(tr("Set as RTK Base..."), this);
    m_rtkBaseButton->setObjectName(QStringLiteral("rtkBaseButton"));
    m_rtkBaseButton->setToolTip(tr("Fix the connected receiver at this point and send RTK corrections."));
    m_exportButton = new QPushButton(tr("Export CSV..."), this);
    auto* closeButton = new QPushButton(tr("Close"), this);
    connect(m_deleteButton, &QPushButton::clicked, this, &SavedPointsDialog::deleteSelected);
    connect(m_ppkButton, &QPushButton::clicked, this, &SavedPointsDialog::openPpkForSelected);
    connect(m_rtkBaseButton, &QPushButton::clicked, this, &SavedPointsDialog::setSelectedAsRtkBase);
    connect(m_exportButton, &QPushButton::clicked, this, &SavedPointsDialog::exportCsv);
    connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() {
        const auto rows = m_table->selectionModel()->selectedRows();
        m_deleteButton->setEnabled(rows.isEmpty() == false);
        bool hasPpk = false;
        if (rows.size() == 1) {
            const int r = rows.first().row();
            if (r >= 0 && r < m_records.size()) {
                hasPpk = m_records[r].ppkFile.isEmpty() == false && QFileInfo::exists(m_records[r].ppkFile);
            }
        }
        m_ppkButton->setEnabled(hasPpk);
        m_rtkBaseButton->setEnabled(rows.size() == 1);
    });

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(m_deleteButton);
    buttons->addWidget(m_ppkButton);
    buttons->addWidget(m_rtkBaseButton);
    buttons->addStretch(1);
    buttons->addWidget(m_exportButton);
    buttons->addWidget(closeButton);

    auto* layout = new QVBoxLayout(this);
#ifdef Q_OS_ANDROID
    layout->setContentsMargins(20, 12, 20, 20);
#endif
    layout->addWidget(m_table, 1);
    layout->addLayout(buttons);

    // Keep the dialog within the screen so the table scrolls and the buttons stay reachable.
    const QSize hint = sizeHint();
    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        const QSize avail = screen->availableGeometry().size();
        setMaximumSize(avail);
#ifdef Q_OS_ANDROID
        resize(avail);
#else
        resize(std::min(std::max(960, hint.width()), avail.width()),
               std::min(std::max(500, hint.height()), avail.height()));
#endif
    } else {
        resize(std::max(900, hint.width()), std::max(480, hint.height()));
    }

    reload();
}

//================================================================================
void SavedPointsDialog::reload() {
    m_records = m_database.list(m_projectFilter);
    m_table->setRowCount(0);
    for (const PointRecord& r : m_records) {
        const int row = m_table->rowCount();
        m_table->insertRow(row);

        const QString sats = (r.satsUsed || r.satsInView)
                ? QStringLiteral("%1/%2").arg(r.satsUsed ? QString::number(*r.satsUsed) : QStringLiteral("—"),
                                              r.satsInView ? QString::number(*r.satsInView) : QStringLiteral("—"))
                : QString();
        const std::optional<double> displayAlt = r.alt ? r.alt : r.gpsAlt;
        const QString ppkName = r.ppkFile.isEmpty() ? QString() : QFileInfo(r.ppkFile).fileName();
        const QStringList cells = {
            r.name,
            r.project,
            displayTimestamp(r.timestampUtc),
            QString::number(r.lat, 'f', 9),
            QString::number(r.lon, 'f', 9),
            hasEllipsoidalAlt(r) ? tr("%1 (ellipsoidal)").arg(optionalText(displayAlt, 2)) : optionalText(displayAlt, 2),
            pointMethodDisplayName(r.method),
            optionalText(r.avgHStdM, 3),
            optionalText(r.avgVStdM, 3),
            optionalText(r.hAccM, 2),
            optionalText(r.vAccM, 2),
            r.gpsType,
            sats,
            optionalText(r.hdop, 2),
            optionalText(r.pdop, 2),
            ppkName,
            r.ppkQuality,
            r.collectElapsedS ? QStringLiteral("%1/%2").arg(*r.collectElapsedS).arg(r.collectMaxS.value_or(0))
                              : QString(),
            stopReasonDisplayName(r.stopReason),
        };
        for (int col = 0; col < cells.size(); ++col) {
            auto* item = new QTableWidgetItem(cells[col]);
            if (col == 0) {
                item->setData(kIdRole, QVariant::fromValue(r.id));
            }
            m_table->setItem(row, col, item);
        }
    }
    m_table->resizeColumnsToContents();
    m_deleteButton->setEnabled(false);
    m_ppkButton->setEnabled(false);
    m_rtkBaseButton->setEnabled(false);
    m_exportButton->setEnabled(m_records.isEmpty() == false);
}

//================================================================================
void SavedPointsDialog::openPpkForSelected() {
    const auto rows = m_table->selectionModel()->selectedRows();
    if (rows.size() != 1) {
        return;
    }
    const int r = rows.first().row();
    if (r < 0 || r >= m_records.size()) {
        return;
    }

    PpkFinishDialog dialog(m_records[r], GnssProtocol::None, this);
    dialog.exec();
}

//================================================================================
void SavedPointsDialog::setBaseReceiver(SerialGpsReader* receiver, const QString& blockedReason) {
    m_baseReceiver = receiver;
    m_baseBlockedReason = blockedReason;
}

//================================================================================
void SavedPointsDialog::setSelectedAsRtkBase() {
    const auto rows = m_table->selectionModel()->selectedRows();
    if (rows.size() != 1 || rows.first().row() >= m_records.size()) {
        return;
    }
    const QString title = tr("Set as RTK Base");
    if (m_baseBlockedReason.isEmpty() == false) {
        QMessageBox::information(this, title, m_baseBlockedReason);
        return;
    }
    const GnssProtocol protocol = m_baseReceiver ? m_baseReceiver->primaryProtocol() : GnssProtocol::None;
    if (m_baseReceiver == nullptr || m_baseReceiver->isRunning() == false ||
        (protocol != GnssProtocol::Ubx && protocol != GnssProtocol::NovatelBinary && protocol != GnssProtocol::Sbf)) {
        QMessageBox::information(this, title, tr("Connect a u-blox, NovAtel or Septentrio receiver first "
                                                 "(Configure GPS). It must send its own binary messages, "
                                                 "not only NMEA."));
        return;
    }

    RtkBaseDialog dialog(m_records[rows.first().row()], protocol, m_baseReceiver->undulation(),
                         m_baseReceiver->detectedSeptentrioPort(), this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const BaseStationSettings settings = dialog.settings();

    // Receivers stop sending corrections when the fixed position is clearly wrong.
    if (const auto fix = m_baseReceiver->lastFix()) {
        const double distance = Geo::distanceMeters(settings.latDeg, settings.lonDeg, fix->lat, fix->lon);
        if (distance > kMaxBaseDistanceMeters) {
            const auto answer = QMessageBox::warning(
                    this, title,
                    tr("This point is %1 m from the receiver's current position. The antenna must be on the point, "
                       "or rovers will get wrong positions or no corrections.\n\nContinue anyway?")
                            .arg(distance, 0, 'f', 0),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (answer != QMessageBox::Yes) {
                return;
            }
        }
    }

    // The connection may have changed while the dialogs were open.
    if (m_baseReceiver->primaryProtocol() != protocol || m_baseReceiver->setBaseStation(settings) == false) {
        QMessageBox::warning(this, title, tr("Could not send the base station commands to the receiver."));
        return;
    }
    QMessageBox::information(
            this, title,
            tr("The base station commands were sent. Check that a rover receives corrections before relying on it.\n\n"
               "The setting is not saved in the receiver, so it is lost when the receiver restarts."));
}

//================================================================================
void SavedPointsDialog::deleteSelected() {
    const QModelIndexList rows = m_table->selectionModel()->selectedRows();
    if (rows.isEmpty()) {
        return;
    }

    const auto answer = QMessageBox::question(
            this, tr("Delete points"), tr("Delete %1 selected point(s)?").arg(rows.size()));
    if (answer != QMessageBox::Yes) {
        return;
    }

    for (const QModelIndex& index : rows) {
        const qint64 id = m_table->item(index.row(), 0)->data(kIdRole).toLongLong();
        m_database.remove(id);
    }
    reload();
}

//================================================================================
void SavedPointsDialog::exportCsv() {
    const QList<PointRecord> records = m_database.list(m_projectFilter);
    const QString csv = PointDatabase::toCsv(records);
    const QByteArray bytes = csv.toUtf8();

#ifdef Q_OS_ANDROID
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/exports");
    QDir().mkpath(dir);
    const QString path = dir + QStringLiteral("/points-%1.csv")
                                       .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss")));
    QFile file(path);
    if (file.open(QIODevice::WriteOnly) == false || file.write(bytes) != bytes.size()) {
        QMessageBox::warning(this, tr("Export"), tr("Could not write %1").arg(path));
        return;
    }
    file.close();
    shareCsvOnAndroid(path);
#else
    const QString defaultName = QDir::homePath() + QStringLiteral("/points.csv");
    const QString path = QFileDialog::getSaveFileName(
            this, tr("Export points"), defaultName, tr("CSV files (*.csv)"));
    if (path.isEmpty()) {
        return;
    }

    QFile file(path);
    if (file.open(QIODevice::WriteOnly) == false || file.write(bytes) != bytes.size()) {
        QMessageBox::warning(this, tr("Export"), tr("Could not write %1").arg(path));
        return;
    }
    QMessageBox::information(this, tr("Export"), tr("Exported %1 point(s) to %2")
                                                        .arg(records.size())
                                                        .arg(path));
#endif
}
