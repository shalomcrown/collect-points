#include "PpkProcessDialog.h"

#include "CorsStationDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QSizePolicy>
#include <QScroller>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTableWidget>
#include <QThread>
#include <QVBoxLayout>

#include <algorithm>

namespace {

enum Columns {
    ColSelect = 0,
    ColName,
    ColProject,
    ColTimestamp,
    ColRawFile,
    ColQuality,
    ColPpkLat,
    ColPpkLon,
    ColHStd,
    ColVStd,
    ColRatio,
    ColShift,
    ColCount,
};

}  // namespace

//================================================================================
PpkProcessDialog::PpkProcessDialog(PointDatabase& database, const QString& activeProject, QWidget* parent)
    : QDialog(parent)
    , m_database(database)
    , m_downloader(new CorsDownloader(this)) {
    setWindowTitle(tr("Process PPK"));

    auto* root = new QVBoxLayout(this);
#ifdef Q_OS_ANDROID
    // Keep clear of the rounded display corners on phones.
    root->setContentsMargins(20, 12, 20, 20);
#endif

    // --- Project filter & selection buttons ---
    auto* topBar = new QHBoxLayout();
    topBar->addWidget(new QLabel(tr("Project:"), this));
    m_projectCombo = new QComboBox(this);
#ifdef Q_OS_ANDROID
    // Do not let the combo's contents set the dialog's minimum width.
    m_projectCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
#endif
    topBar->addWidget(m_projectCombo, 1);
    m_selectAllButton = new QPushButton(tr("Select All"), this);
    m_selectNoneButton = new QPushButton(tr("Select None"), this);
    topBar->addWidget(m_selectAllButton);
    topBar->addWidget(m_selectNoneButton);
    root->addLayout(topBar);

    // --- Points table ---
    m_table = new QTableWidget(0, ColCount, this);
    m_table->setHorizontalHeaderLabels({
            tr("Use"),
            tr("Point"),
            tr("Project"),
            tr("Timestamp (UTC)"),
            tr("Raw File"),
            tr("PPK Quality"),
            tr("PPK Lat"),
            tr("PPK Lon"),
            tr("H SD (m)"),
            tr("V SD (m)"),
            tr("AR Ratio"),
            tr("Shift (m)"),
    });
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
#ifdef Q_OS_ANDROID
    QScroller::grabGesture(m_table->viewport(), QScroller::LeftMouseButtonGesture);
#endif
    root->addWidget(m_table, 1);

    // --- Base Station Source group ---
    auto* baseGroup = new QGroupBox(tr("Base Station Source"), this);
    auto* baseLayout = new QVBoxLayout(baseGroup);

#ifdef Q_OS_ANDROID
    auto* modeRow = new QVBoxLayout();
#else
    auto* modeRow = new QHBoxLayout();
#endif
    m_localRadio = new QRadioButton(tr("Local Base File(s)"), baseGroup);
    m_corsRadio = new QRadioButton(tr("Public CORS Source"), baseGroup);
    m_customRadio = new QRadioButton(tr("Custom URL (Coming Soon)"), baseGroup);
    m_localRadio->setChecked(true);
    modeRow->addWidget(m_localRadio);
    modeRow->addWidget(m_corsRadio);
    modeRow->addWidget(m_customRadio);
#ifndef Q_OS_ANDROID
    modeRow->addStretch();
#endif
    baseLayout->addLayout(modeRow);

    m_sourceStack = new QStackedWidget(baseGroup);
#ifdef Q_OS_ANDROID
    // The stack reports the largest page as its minimum width; ignore it so the dialog fits the screen.
    m_sourceStack->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
#endif

    // Page 0: Local Base File(s)
    auto* localPage = new QWidget(m_sourceStack);
    auto* localForm = new QFormLayout(localPage);
#ifdef Q_OS_ANDROID
    localForm->setRowWrapPolicy(QFormLayout::WrapAllRows);
#endif
    auto* obsRow = new QHBoxLayout();
    m_baseObsEdit = new QLineEdit(localPage);
    m_baseObsEdit->setPlaceholderText(tr("RINEX (.obs, .rnx, .26o) or raw (.ubx, .sbf, .gps)"));
    auto* obsBrowse = new QPushButton(tr("Browse..."), localPage);
    obsRow->addWidget(m_baseObsEdit, 1);
    obsRow->addWidget(obsBrowse);
    localForm->addRow(tr("Base Obs:"), obsRow);

    auto* navRow = new QHBoxLayout();
    m_baseNavEdit = new QLineEdit(localPage);
    m_baseNavEdit->setPlaceholderText(tr("Optional RINEX nav (.nav, .26n)"));
    auto* navBrowse = new QPushButton(tr("Browse..."), localPage);
    navRow->addWidget(m_baseNavEdit, 1);
    navRow->addWidget(navBrowse);
    localForm->addRow(tr("Base Nav:"), navRow);

#ifdef Q_OS_ANDROID
    auto* posRow = new QVBoxLayout();
#else
    auto* posRow = new QHBoxLayout();
#endif
    m_overrideBasePosCheck = new QCheckBox(tr("Override base position:"), localPage);
    m_baseLatSpin = new QDoubleSpinBox(localPage);
    m_baseLatSpin->setRange(-90.0, 90.0);
    m_baseLatSpin->setDecimals(9);
    m_baseLatSpin->setPrefix(tr("Lat "));
    m_baseLonSpin = new QDoubleSpinBox(localPage);
    m_baseLonSpin->setRange(-180.0, 180.0);
    m_baseLonSpin->setDecimals(9);
    m_baseLonSpin->setPrefix(tr("Lon "));
    m_baseAltSpin = new QDoubleSpinBox(localPage);
    m_baseAltSpin->setRange(-1000.0, 10000.0);
    m_baseAltSpin->setDecimals(3);
    m_baseAltSpin->setPrefix(tr("Ellip "));
    m_baseAltSpin->setSuffix(tr(" m"));
    m_baseLatSpin->setEnabled(false);
    m_baseLonSpin->setEnabled(false);
    m_baseAltSpin->setEnabled(false);
    posRow->addWidget(m_overrideBasePosCheck);
    posRow->addWidget(m_baseLatSpin);
    posRow->addWidget(m_baseLonSpin);
    posRow->addWidget(m_baseAltSpin);
    localForm->addRow(QString(), posRow);
    m_sourceStack->addWidget(localPage);

    // Page 1: Public CORS Source
    auto* corsPage = new QWidget(m_sourceStack);
    auto* corsForm = new QFormLayout(corsPage);
#ifdef Q_OS_ANDROID
    corsForm->setRowWrapPolicy(QFormLayout::WrapAllRows);
#endif
    m_providerCombo = new QComboBox(corsPage);
#ifdef Q_OS_ANDROID
    m_providerCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
#endif
    for (const CorsProvider& p : CorsDownloader::providers()) {
        if (p.stubbed == false) {
            m_providerCombo->addItem(QStringLiteral("%1 (%2)").arg(p.name, p.region), p.id);
        }
    }
    auto* stationRow = new QHBoxLayout();
    m_stationIdEdit = new QLineEdit(corsPage);
    m_stationIdEdit->setMaxLength(9);
    m_stationIdEdit->setPlaceholderText(tr("4-char station ID (e.g. ramo, zimm, zny1)"));
    auto* pickStationButton = new QPushButton(tr("Select on Map..."), corsPage);
    stationRow->addWidget(m_stationIdEdit, 1);
    stationRow->addWidget(pickStationButton);
    m_providerHintLabel = new QLabel(corsPage);
    m_providerHintLabel->setWordWrap(true);
    corsForm->addRow(tr("Provider:"), m_providerCombo);
    corsForm->addRow(tr("Station ID:"), stationRow);
    corsForm->addRow(QString(), m_providerHintLabel);
    m_sourceStack->addWidget(corsPage);

    // Page 2: Custom URL (Stubbed)
    auto* customPage = new QWidget(m_sourceStack);
    auto* customForm = new QFormLayout(customPage);
#ifdef Q_OS_ANDROID
    customForm->setRowWrapPolicy(QFormLayout::WrapAllRows);
#endif
    m_customUrlEdit = new QLineEdit(customPage);
    m_customUrlEdit->setPlaceholderText(tr("https://example.org/rinex/... (not yet implemented)"));
    m_customKeyEdit = new QLineEdit(customPage);
    m_customKeyEdit->setEchoMode(QLineEdit::Password);
    m_customKeyEdit->setPlaceholderText(tr("Optional API key / token (not yet implemented)"));
    auto* stubNote = new QLabel(
            tr("Custom URL and API key downloading is reserved for a future update. "
               "Use Local Base File(s) or a Public CORS Source for now."),
            customPage);
    stubNote->setWordWrap(true);
    customForm->addRow(tr("Base URL:"), m_customUrlEdit);
    customForm->addRow(tr("API Key:"), m_customKeyEdit);
    customForm->addRow(QString(), stubNote);
    m_sourceStack->addWidget(customPage);

    baseLayout->addWidget(m_sourceStack);
    root->addWidget(baseGroup);

    // --- Progress & action buttons ---
    m_progressBar = new QProgressBar(this);
    m_progressBar->setVisible(false);
    root->addWidget(m_progressBar);

    m_statusLabel = new QLabel(tr("Select points with PPK recordings and a base station source."), this);
    m_statusLabel->setWordWrap(true);
    root->addWidget(m_statusLabel);

    auto* buttons = new QHBoxLayout();
    m_runButton = new QPushButton(tr("Run PPK"), this);
    m_cancelButton = new QPushButton(tr("Cancel"), this);
    m_cancelButton->setEnabled(false);
#ifdef Q_OS_ANDROID
    m_applyButton = new QPushButton(tr("Apply Results"), this);
#else
    m_applyButton = new QPushButton(tr("Apply Results to Database"), this);
#endif
    m_applyButton->setEnabled(false);
    m_closeButton = new QPushButton(tr("Close"), this);
    buttons->addWidget(m_runButton);
    buttons->addWidget(m_cancelButton);
    buttons->addStretch();
    buttons->addWidget(m_applyButton);
    buttons->addWidget(m_closeButton);
    root->addLayout(buttons);

    // Connections
    connect(m_projectCombo, &QComboBox::currentIndexChanged, this, &PpkProcessDialog::reloadPoints);
    connect(m_selectAllButton, &QPushButton::clicked, this, [this]() { setAllChecked(true); });
    connect(m_selectNoneButton, &QPushButton::clicked, this, [this]() { setAllChecked(false); });
    connect(m_localRadio, &QRadioButton::toggled, this, &PpkProcessDialog::onSourceModeChanged);
    connect(m_corsRadio, &QRadioButton::toggled, this, &PpkProcessDialog::onSourceModeChanged);
    connect(m_customRadio, &QRadioButton::toggled, this, &PpkProcessDialog::onSourceModeChanged);
    connect(m_providerCombo, &QComboBox::currentIndexChanged, this, &PpkProcessDialog::onProviderChanged);
    connect(pickStationButton, &QPushButton::clicked, this, &PpkProcessDialog::pickCorsStationOnMap);
    connect(obsBrowse, &QPushButton::clicked, this, &PpkProcessDialog::browseBaseObs);
    connect(navBrowse, &QPushButton::clicked, this, &PpkProcessDialog::browseBaseNav);
    connect(m_overrideBasePosCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_baseLatSpin->setEnabled(on);
        m_baseLonSpin->setEnabled(on);
        m_baseAltSpin->setEnabled(on);
    });
    connect(m_runButton, &QPushButton::clicked, this, &PpkProcessDialog::startProcessing);
    connect(m_cancelButton, &QPushButton::clicked, this, &PpkProcessDialog::cancelProcessing);
    connect(m_applyButton, &QPushButton::clicked, this, &PpkProcessDialog::applyResults);
    connect(m_closeButton, &QPushButton::clicked, this, &QDialog::accept);

    connect(m_downloader, &CorsDownloader::progress, this, [this](const QString& msg) {
        m_statusLabel->setText(msg);
    });
    connect(m_downloader, &CorsDownloader::finished, this, [this](const CorsDownloadResult& dl) {
        if (dl.ok == false) {
            setBusy(false);
            m_statusLabel->setText(dl.error);
            QMessageBox::warning(this, tr("CORS Download"), dl.error);
            return;
        }
        PpkBaseInput base;
        base.obsFiles = dl.obsFiles;
        base.navFiles = dl.navFiles;
        base.baseName = QStringLiteral("%1:%2")
                                .arg(m_providerCombo->currentData().toString().toUpper(),
                                     m_stationIdEdit->text().trimmed().toUpper());
        runSolverBatch(base);
    });

    populateProjects(activeProject);
    onProviderChanged();
    reloadPoints();

    const QSize hint = sizeHint();
    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        const QSize avail = screen->availableGeometry().size();
        setMaximumSize(avail);
#ifdef Q_OS_ANDROID
        resize(avail);
#else
        resize(std::min(std::max(900, hint.width()), avail.width()),
               std::min(std::max(620, hint.height()), avail.height()));
#endif
    } else {
        resize(std::max(900, hint.width()), std::max(620, hint.height()));
    }
}

//================================================================================
PpkProcessDialog::~PpkProcessDialog() {
    cancelProcessing();
    if (m_workerThread) {
        m_workerThread->wait();
    }
}

//================================================================================
void PpkProcessDialog::populateProjects(const QString& activeProject) {
    m_projectCombo->blockSignals(true);
    m_projectCombo->clear();
    m_projectCombo->addItem(tr("All Projects"), QString());
    int selectIdx = 0;
    for (const QString& p : m_database.projects()) {
        m_projectCombo->addItem(p, p);
        if (p == activeProject) {
            selectIdx = m_projectCombo->count() - 1;
        }
    }
    m_projectCombo->setCurrentIndex(selectIdx);
    m_projectCombo->blockSignals(false);
}

//================================================================================
void PpkProcessDialog::reloadPoints() {
    const QString project = m_projectCombo->currentData().toString();
    const QList<PointRecord> all = m_database.list(project);

    m_points.clear();
    for (const PointRecord& r : all) {
        if (r.ppkFile.isEmpty() == false && QFileInfo::exists(r.ppkFile)) {
            m_points.append(r);
        }
    }

    m_table->setRowCount(m_points.size());
    for (int row = 0; row < m_points.size(); ++row) {
        const PointRecord& r = m_points[row];
        auto* checkItem = new QTableWidgetItem();
        checkItem->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        checkItem->setCheckState(Qt::Checked);
        m_table->setItem(row, ColSelect, checkItem);
        m_table->setItem(row, ColName, new QTableWidgetItem(r.name));
        m_table->setItem(row, ColProject, new QTableWidgetItem(r.project));
        m_table->setItem(row, ColTimestamp, new QTableWidgetItem(r.timestampUtc));
        m_table->setItem(row, ColRawFile, new QTableWidgetItem(QFileInfo(r.ppkFile).fileName()));
        m_table->setItem(row, ColQuality, new QTableWidgetItem(r.ppkQuality));
        m_table->setItem(row, ColPpkLat,
                         new QTableWidgetItem(r.ppkLat ? QString::number(*r.ppkLat, 'f', 9) : QString()));
        m_table->setItem(row, ColPpkLon,
                         new QTableWidgetItem(r.ppkLon ? QString::number(*r.ppkLon, 'f', 9) : QString()));
        m_table->setItem(row, ColHStd,
                         new QTableWidgetItem(r.ppkHStdM ? QString::number(*r.ppkHStdM, 'f', 4) : QString()));
        m_table->setItem(row, ColVStd,
                         new QTableWidgetItem(r.ppkVStdM ? QString::number(*r.ppkVStdM, 'f', 4) : QString()));
        m_table->setItem(row, ColRatio,
                         new QTableWidgetItem(r.ppkArRatio ? QString::number(*r.ppkArRatio, 'f', 1) : QString()));
        m_table->setItem(row, ColShift, new QTableWidgetItem());
    }

    if (m_points.isEmpty()) {
        m_statusLabel->setText(tr("No saved points with existing PPK files in this project."));
    } else {
        m_statusLabel->setText(tr("%1 point(s) with PPK recordings available.").arg(m_points.size()));
    }
}

//================================================================================
void PpkProcessDialog::setAllChecked(bool checked) {
    for (int row = 0; row < m_table->rowCount(); ++row) {
        if (QTableWidgetItem* item = m_table->item(row, ColSelect)) {
            item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
        }
    }
}

//================================================================================
void PpkProcessDialog::onSourceModeChanged() {
    if (m_localRadio->isChecked()) {
        m_sourceStack->setCurrentIndex(0);
    } else if (m_corsRadio->isChecked()) {
        m_sourceStack->setCurrentIndex(1);
    } else {
        m_sourceStack->setCurrentIndex(2);
    }
}

//================================================================================
void PpkProcessDialog::onProviderChanged() {
    const QString id = m_providerCombo->currentData().toString();
    for (const CorsProvider& p : CorsDownloader::providers()) {
        if (p.id == id) {
            m_providerHintLabel->setText(p.hint);
            return;
        }
    }
}

//================================================================================
void PpkProcessDialog::pickCorsStationOnMap() {
    const QString providerId = m_providerCombo->currentData().toString();
    const QString providerName = m_providerCombo->currentText();

    // Compute centroid and markers from checked points (falling back to all listed points).
    QVector<SavedPointMarker> markers;
    double sumLat = 0.0;
    double sumLon = 0.0;
    int count = 0;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        if (m_table->item(row, ColSelect) && m_table->item(row, ColSelect)->checkState() == Qt::Checked) {
            const PointRecord& r = m_points[row];
            const double lat = r.gpsLat.value_or(r.lat);
            const double lon = r.gpsLon.value_or(r.lon);
            markers.append({lat, lon, r.name});
            sumLat += lat;
            sumLon += lon;
            ++count;
        }
    }
    GeoCoord center;
    if (count > 0) {
        center = GeoCoord{sumLat / count, sumLon / count, 0.0, true};
    }

    CorsStationDialog dlg(providerId, providerName, center, markers, this);
    if (dlg.exec() == QDialog::Accepted && dlg.selectedStationId().isEmpty() == false) {
        m_stationIdEdit->setText(dlg.selectedStationId().toUpper());
    }
}

//================================================================================
void PpkProcessDialog::browseBaseObs() {
    const QStringList files = QFileDialog::getOpenFileNames(
            this,
            tr("Select Base Station Observation File(s)"),
            QString(),
            tr("GNSS / RINEX Files (*.obs *.rnx *.??o *.crx *.??d *.ubx *.sbf *.gps);;All Files (*)"));
    if (files.isEmpty() == false) {
        m_baseObsEdit->setText(files.join(QLatin1Char(';')));
    }
}

//================================================================================
void PpkProcessDialog::browseBaseNav() {
    const QStringList files = QFileDialog::getOpenFileNames(
            this,
            tr("Select Base Navigation File(s)"),
            QString(),
            tr("RINEX Nav Files (*.nav *.??n *.??p *.rnx);;All Files (*)"));
    if (files.isEmpty() == false) {
        m_baseNavEdit->setText(files.join(QLatin1Char(';')));
    }
}

//================================================================================
void PpkProcessDialog::startProcessing() {
    QList<int> selectedRows;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        if (m_table->item(row, ColSelect) && m_table->item(row, ColSelect)->checkState() == Qt::Checked) {
            selectedRows.append(row);
        }
    }
    if (selectedRows.isEmpty()) {
        QMessageBox::information(this, tr("Process PPK"), tr("Please select at least one point to process."));
        return;
    }

    if (m_customRadio->isChecked()) {
        QMessageBox::information(
                this,
                tr("Custom URL"),
                tr("Custom URL / API key downloading is not yet implemented.\n"
                   "Please choose Local Base File(s) or a Public CORS Source."));
        return;
    }

    m_cancelRequested = false;
    m_results.clear();
    m_applyButton->setEnabled(false);

    if (m_localRadio->isChecked()) {
        const QStringList obsFiles = m_baseObsEdit->text().split(QLatin1Char(';'), Qt::SkipEmptyParts);
        if (obsFiles.isEmpty()) {
            QMessageBox::warning(this, tr("Base Station"), tr("Please select at least one base observation file."));
            return;
        }
        PpkBaseInput base;
        for (const QString& f : obsFiles) base.obsFiles.append(f.trimmed());
        for (const QString& f : m_baseNavEdit->text().split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
            base.navFiles.append(f.trimmed());
        }
        if (m_overrideBasePosCheck->isChecked()) {
            base.basePosition = GeoCoord{m_baseLatSpin->value(), m_baseLonSpin->value(), m_baseAltSpin->value(), true};
        }
        base.baseName = QFileInfo(base.obsFiles.first()).fileName();
        setBusy(true);
        runSolverBatch(base);
        return;
    }

    // Public CORS Source: compute UTC range from selected points and download base files.
    QDateTime minUtc;
    QDateTime maxUtc;
    for (int row : selectedRows) {
        const QDateTime dt = QDateTime::fromString(m_points[row].timestampUtc, Qt::ISODate).toUTC();
        if (dt.isValid() == false) {
            continue;
        }
        if (minUtc.isValid() == false || dt < minUtc) {
            minUtc = dt;
        }
        if (maxUtc.isValid() == false || dt > maxUtc) {
            maxUtc = dt;
        }
    }
    if (minUtc.isValid() == false) {
        QMessageBox::warning(this, tr("CORS Download"), tr("Selected points do not have valid UTC timestamps."));
        return;
    }

    CorsDownloadRequest req;
    req.providerId = m_providerCombo->currentData().toString();
    req.stationId = m_stationIdEdit->text().trimmed();
    req.utcStart = minUtc.addSecs(-1800);  // 30-min margin before first point
    req.utcEnd = maxUtc.addSecs(1800);     // 30-min margin after last point
    req.outputDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/ppk/base");

    setBusy(true);
    m_downloader->start(req);
}

//================================================================================
void PpkProcessDialog::cancelProcessing() {
    m_cancelRequested = true;
    if (m_downloader) {
        m_downloader->cancel();
    }
}

//================================================================================
void PpkProcessDialog::runSolverBatch(const PpkBaseInput& base) {
    QList<QPair<int, PointRecord>> batch;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        if (m_table->item(row, ColSelect) && m_table->item(row, ColSelect)->checkState() == Qt::Checked) {
            batch.append({row, m_points[row]});
        }
    }

    m_progressBar->setRange(0, batch.size());
    m_progressBar->setValue(0);
    m_progressBar->setVisible(true);

    if (m_workerThread) {
        m_workerThread->wait();
        m_workerThread->deleteLater();
        m_workerThread = nullptr;
    }

    m_workerThread = QThread::create([this, batch, base]() {
        const PpkOptions opts;
        for (int i = 0; i < batch.size(); ++i) {
            if (m_cancelRequested) {
                break;
            }
            const int row = batch[i].first;
            const PointRecord point = batch[i].second;
            QMetaObject::invokeMethod(
                    this,
                    [this, i, point, total = batch.size()]() {
                        m_statusLabel->setText(tr("Processing %1 (%2 / %3)...")
                                                       .arg(point.name)
                                                       .arg(i + 1)
                                                       .arg(total));
                    },
                    Qt::QueuedConnection);

            const PpkPointResult res = PpkProcessor::processPoint(point, base, opts);
            QMetaObject::invokeMethod(
                    this,
                    [this, row, res, done = i + 1]() {
                        onPointProcessed(row, res);
                        m_progressBar->setValue(done);
                    },
                    Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(this, &PpkProcessDialog::onBatchFinished, Qt::QueuedConnection);
    });
    m_workerThread->start();
}

//================================================================================
void PpkProcessDialog::onPointProcessed(int row, const PpkPointResult& result) {
    if (row < 0 || row >= m_points.size()) {
        return;
    }
    const qint64 id = m_points[row].id;

    if (result.ok) {
        m_results.insert(id, result);
        m_table->item(row, ColQuality)->setText(result.quality);
        m_table->item(row, ColPpkLat)->setText(QString::number(result.lat, 'f', 9));
        m_table->item(row, ColPpkLon)->setText(QString::number(result.lon, 'f', 9));
        m_table->item(row, ColHStd)->setText(QString::number(result.hStdM, 'f', 4));
        m_table->item(row, ColVStd)->setText(QString::number(result.vStdM, 'f', 4));
        m_table->item(row, ColRatio)->setText(QString::number(result.arRatio, 'f', 1));
        m_table->item(row, ColShift)
                ->setText(result.shiftFromOriginalM ? QString::number(*result.shiftFromOriginalM, 'f', 3) : QString());
    } else {
        m_table->item(row, ColQuality)->setText(tr("ERR: %1").arg(result.error));
    }
}

//================================================================================
void PpkProcessDialog::onBatchFinished() {
    setBusy(false);
    m_applyButton->setEnabled(m_results.isEmpty() == false);
    if (m_cancelRequested) {
        m_statusLabel->setText(tr("PPK processing cancelled. %1 point(s) solved.").arg(m_results.size()));
    } else {
        m_statusLabel->setText(tr("PPK processing finished: %1 point(s) solved.").arg(m_results.size()));
    }
}

//================================================================================
void PpkProcessDialog::applyResults() {
    int saved = 0;
    QString lastError;
    for (PointRecord& r : m_points) {
        if (m_results.contains(r.id) == false) {
            continue;
        }
        const PpkPointResult& res = m_results[r.id];
        r.ppkLat = res.lat;
        r.ppkLon = res.lon;
        r.ppkAlt = res.altEllipsoidalM;
        r.ppkQuality = res.quality;
        r.ppkHStdM = res.hStdM;
        r.ppkVStdM = res.vStdM;
        r.ppkArRatio = res.arRatio;
        r.ppkBaselineKm = res.baselineKm;
        r.ppkBaseName = res.baseName;
        if (m_database.updatePpkResult(r, &lastError)) {
            ++saved;
        }
    }

    if (saved > 0) {
        m_resultsApplied = true;
        m_applyButton->setEnabled(false);
        m_statusLabel->setText(tr("Saved PPK results for %1 point(s).").arg(saved));
    } else {
        QMessageBox::warning(this, tr("Save PPK Results"),
                             tr("Could not save PPK results:\n%1").arg(lastError));
    }
}

//================================================================================
void PpkProcessDialog::done(int r) {
    if (m_applyButton && m_applyButton->isEnabled()) {
        const auto answer = QMessageBox::question(
                this,
                tr("Unapplied PPK Results"),
                tr("PPK results have not been saved to the database yet.\n\nSave them before closing?"),
                QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
                QMessageBox::Save);
        if (answer == QMessageBox::Cancel) {
            return;
        }
        if (answer == QMessageBox::Save) {
            applyResults();
        }
    }
    QDialog::done(r);
}

//================================================================================
void PpkProcessDialog::setBusy(bool busy) {
    m_runButton->setEnabled(busy == false);
    m_cancelButton->setEnabled(busy);
    m_projectCombo->setEnabled(busy == false);
    m_selectAllButton->setEnabled(busy == false);
    m_selectNoneButton->setEnabled(busy == false);
    m_closeButton->setEnabled(busy == false);
    if (busy == false) {
        m_progressBar->setVisible(false);
    }
}
