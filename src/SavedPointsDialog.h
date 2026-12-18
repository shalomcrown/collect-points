#pragma once

#include <QDialog>
#include <QString>

class PointDatabase;
class QPushButton;
class QTableWidget;

//================================================================================
// Scrollable list of saved points, newest first, with delete and CSV export or share.
class SavedPointsDialog : public QDialog {
    Q_OBJECT

public:
    explicit SavedPointsDialog(PointDatabase& database, const QString& projectFilter = {},
                               QWidget* parent = nullptr);

private:
    void reload();
    void deleteSelected();
    void exportCsv();

    PointDatabase& m_database;
    QString m_projectFilter;
    QTableWidget* m_table = nullptr;
    QPushButton* m_deleteButton = nullptr;
    QPushButton* m_exportButton = nullptr;
};
