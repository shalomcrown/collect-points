#pragma once

#include "CorsDownloader.h"
#include "MapPoint.h"
#include "PointDatabase.h"
#include "PpkProcessor.h"

#include <QDialog>
#include <QList>
#include <QMap>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QStackedWidget;
class QTableWidget;
class QThread;

//================================================================================
// Dialog for selecting saved points with PPK recordings, choosing a base station
// source (local files, public CORS archive, or stubbed custom URL), running
// in-process RTKLIB PPK post-processing, and saving results back to PointDatabase.
class PpkProcessDialog : public QDialog {
    Q_OBJECT

public:
    PpkProcessDialog(PointDatabase& database, const QString& activeProject, QWidget* parent = nullptr);
    ~PpkProcessDialog() override;

    bool resultsApplied() const { return m_resultsApplied; }

protected:
    void done(int r) override;

private:
    void populateProjects(const QString& activeProject);
    void reloadPoints();
    void setAllChecked(bool checked);
    void onSourceModeChanged();
    void onProviderChanged();
    void pickCorsStationOnMap();
    void browseBaseObs();
    void browseBaseNav();
    void startProcessing();
    void cancelProcessing();
    void runSolverBatch(const PpkBaseInput& base);
    void onPointProcessed(int row, const PpkPointResult& result);
    void onBatchFinished();
    void applyResults();
    void setBusy(bool busy);

    PointDatabase& m_database;
    QList<PointRecord> m_points;
    QMap<qint64, PpkPointResult> m_results;
    bool m_resultsApplied = false;
    bool m_cancelRequested = false;

    // Point selection
    QComboBox* m_projectCombo = nullptr;
    QTableWidget* m_table = nullptr;
    QPushButton* m_selectAllButton = nullptr;
    QPushButton* m_selectNoneButton = nullptr;

    // Base station source
    QRadioButton* m_localRadio = nullptr;
    QRadioButton* m_corsRadio = nullptr;
    QRadioButton* m_customRadio = nullptr;
    QStackedWidget* m_sourceStack = nullptr;

    // Local base controls
    QLineEdit* m_baseObsEdit = nullptr;
    QLineEdit* m_baseNavEdit = nullptr;
    QCheckBox* m_overrideBasePosCheck = nullptr;
    QDoubleSpinBox* m_baseLatSpin = nullptr;
    QDoubleSpinBox* m_baseLonSpin = nullptr;
    QDoubleSpinBox* m_baseAltSpin = nullptr;

    // Public CORS controls
    QComboBox* m_providerCombo = nullptr;
    QLineEdit* m_stationIdEdit = nullptr;
    QLabel* m_providerHintLabel = nullptr;

    // Custom URL controls (stubbed)
    QLineEdit* m_customUrlEdit = nullptr;
    QLineEdit* m_customKeyEdit = nullptr;

    // Execution & status
    QProgressBar* m_progressBar = nullptr;
    QLabel* m_statusLabel = nullptr;
    QPushButton* m_runButton = nullptr;
    QPushButton* m_cancelButton = nullptr;
    QPushButton* m_applyButton = nullptr;
    QPushButton* m_closeButton = nullptr;

    CorsDownloader* m_downloader = nullptr;
    QThread* m_workerThread = nullptr;
};
