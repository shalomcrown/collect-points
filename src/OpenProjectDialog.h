#pragma once

#include <QDialog>
#include <QString>

class PointDatabase;
class QCheckBox;
class QLineEdit;
class QListWidget;
class QPushButton;

//================================================================================
// Lets the user pick an existing project, work with no project, start a new one,
// or delete a project and all of its points.
class OpenProjectDialog : public QDialog {
    Q_OBJECT

public:
    OpenProjectDialog(PointDatabase& database, const QString& currentProject,
                      QWidget* parent = nullptr);

    //================================================================================
    QString selectedProject() const { return m_selectedProject; }

    //================================================================================
    bool activeProjectDeleted() const { return m_activeProjectDeleted; }

private:
    void populateList(const QString& selectProject);
    void deleteSelected();
    void updateState();
    void acceptSelection();

    PointDatabase& m_database;
    QString m_initialProject;
    QListWidget* m_list = nullptr;
    QCheckBox* m_newCheck = nullptr;
    QLineEdit* m_newNameEdit = nullptr;
    QPushButton* m_deleteButton = nullptr;
    QPushButton* m_okButton = nullptr;
    QString m_selectedProject;
    bool m_activeProjectDeleted = false;
};
