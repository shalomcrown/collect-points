#pragma once

#include "MapPoint.h"

#include <QDialog>
#include <QList>
#include <QString>

class PointDatabase;
class QPushButton;
class QTableWidget;
class SerialGpsReader;

//================================================================================
// Scrollable list of saved points, newest first, with delete and CSV export or share.
class SavedPointsDialog : public QDialog {
    Q_OBJECT

public:
    explicit SavedPointsDialog(PointDatabase& database, const QString& projectFilter = {},
                               QWidget* parent = nullptr);

    // The receiver "Set as RTK Base" talks to. When it cannot be used, blockedReason tells the user why.
    void setBaseReceiver(SerialGpsReader* receiver, const QString& blockedReason);

private:
    void reload();
    void deleteSelected();
    void openPpkForSelected();
    void exportCsv();
    void setSelectedAsRtkBase();

    PointDatabase& m_database;
    QString m_projectFilter;
    QList<PointRecord> m_records;
    QTableWidget* m_table = nullptr;
    QPushButton* m_deleteButton = nullptr;
    QPushButton* m_ppkButton = nullptr;
    QPushButton* m_rtkBaseButton = nullptr;
    SerialGpsReader* m_baseReceiver = nullptr;
    QString m_baseBlockedReason;
    QPushButton* m_exportButton = nullptr;
};
