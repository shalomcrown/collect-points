#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>

class QCheckBox;
class QLineEdit;
class QListWidget;
class QPushButton;

//================================================================================
// Lets the user pick an existing project, work with no project, or start a new one.
class OpenProjectDialog : public QDialog {
    Q_OBJECT

public:
    OpenProjectDialog(const QStringList& existingProjects, const QString& currentProject,
                      QWidget* parent = nullptr);

    //================================================================================
    QString selectedProject() const { return m_selectedProject; }

private:
    void updateState();
    void acceptSelection();

    QListWidget* m_list = nullptr;
    QCheckBox* m_newCheck = nullptr;
    QLineEdit* m_newNameEdit = nullptr;
    QPushButton* m_okButton = nullptr;
    QString m_selectedProject;
};
