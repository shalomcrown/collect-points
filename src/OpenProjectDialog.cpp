#include "OpenProjectDialog.h"

#include "PointDatabase.h"

#include <QCheckBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>

namespace {

constexpr int kProjectNameRole = Qt::UserRole + 1;

}  // namespace

//================================================================================
OpenProjectDialog::OpenProjectDialog(PointDatabase& database, const QString& currentProject,
                                     QWidget* parent)
    : QDialog(parent),
      m_database(database),
      m_initialProject(currentProject),
      m_selectedProject(currentProject) {
    setWindowTitle(tr("Open Project"));

    auto* prompt = new QLabel(tr("Choose a project (only its points will be shown), or work without a project:"), this);
    prompt->setWordWrap(true);

    m_list = new QListWidget(this);
    connect(m_list, &QListWidget::currentItemChanged, this, [this]() { updateState(); });
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem*) {
        if (m_newCheck->isChecked() == false) {
            acceptSelection();
        }
    });

    m_newCheck = new QCheckBox(tr("New project:"), this);
    m_newNameEdit = new QLineEdit(this);
    m_newNameEdit->setPlaceholderText(tr("Project name"));
    m_newNameEdit->setEnabled(false);
    connect(m_newCheck, &QCheckBox::toggled, this, [this](bool checked) {
        m_list->setEnabled(checked == false);
        m_newNameEdit->setEnabled(checked);
        if (checked) {
            m_newNameEdit->setFocus();
        }
        updateState();
    });
    connect(m_newNameEdit, &QLineEdit::textChanged, this, &OpenProjectDialog::updateState);

    auto* newRow = new QHBoxLayout;
    newRow->addWidget(m_newCheck);
    newRow->addWidget(m_newNameEdit, 1);

    m_deleteButton = new QPushButton(tr("Delete"), this);
    m_okButton = new QPushButton(tr("Open"), this);
    m_okButton->setDefault(true);
    auto* cancelButton = new QPushButton(tr("Cancel"), this);
    connect(m_deleteButton, &QPushButton::clicked, this, &OpenProjectDialog::deleteSelected);
    connect(m_okButton, &QPushButton::clicked, this, &OpenProjectDialog::acceptSelection);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(m_deleteButton);
    buttons->addStretch(1);
    buttons->addWidget(m_okButton);
    buttons->addWidget(cancelButton);

    auto* layout = new QVBoxLayout(this);
#ifdef Q_OS_ANDROID
    layout->setContentsMargins(20, 12, 20, 20);
#endif
    layout->addWidget(prompt);
    layout->addWidget(m_list, 1);
    layout->addLayout(newRow);
    layout->addLayout(buttons);

    populateList(currentProject);
    updateState();

    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        const QSize avail = screen->availableGeometry().size();
        setMaximumSize(avail);
#ifdef Q_OS_ANDROID
        resize(avail);
#endif
    }
}

//================================================================================
void OpenProjectDialog::populateList(const QString& selectProject) {
    m_list->clear();
    auto* noneItem = new QListWidgetItem(tr("(No project — show all points)"), m_list);
    noneItem->setData(kProjectNameRole, QString());

    QStringList names = m_database.projects();
    if (selectProject.isEmpty() == false && names.contains(selectProject) == false) {
        names.append(selectProject);
        names.sort(Qt::CaseInsensitive);
    }

    int selectedRow = 0;
    for (const QString& name : names) {
        auto* item = new QListWidgetItem(name, m_list);
        item->setData(kProjectNameRole, name);
        if (name == selectProject) {
            selectedRow = m_list->count() - 1;
        }
    }
    m_list->setCurrentRow(selectedRow);
}

//================================================================================
void OpenProjectDialog::deleteSelected() {
    QListWidgetItem* item = m_list->currentItem();
    if (item == nullptr) {
        return;
    }
    const QString project = item->data(kProjectNameRole).toString();
    if (project.isEmpty()) {
        return;
    }

    const int pointCount = m_database.count(project);
    const auto answer = QMessageBox::question(
            this,
            tr("Delete Project"),
            tr("Delete project \"%1\" and its %2 point(s)?").arg(project).arg(pointCount));
    if (answer != QMessageBox::Yes) {
        return;
    }

    QString error;
    if (m_database.removeProject(project, &error) < 0) {
        QMessageBox::warning(this, tr("Delete Project"), tr("Could not delete project:\n%1").arg(error));
        return;
    }

    if (project == m_initialProject) {
        m_activeProjectDeleted = true;
    }
    populateList(QString());
    updateState();
}

//================================================================================
void OpenProjectDialog::updateState() {
    if (m_newCheck->isChecked()) {
        m_okButton->setEnabled(m_newNameEdit->text().trimmed().isEmpty() == false);
        m_deleteButton->setEnabled(false);
    } else {
        QListWidgetItem* item = m_list->currentItem();
        m_okButton->setEnabled(item != nullptr);
        m_deleteButton->setEnabled(item != nullptr && item->data(kProjectNameRole).toString().isEmpty() == false);
    }
}

//================================================================================
void OpenProjectDialog::acceptSelection() {
    if (m_newCheck->isChecked()) {
        m_selectedProject = m_newNameEdit->text().trimmed();
    } else if (QListWidgetItem* item = m_list->currentItem()) {
        m_selectedProject = item->data(kProjectNameRole).toString();
    } else {
        m_selectedProject.clear();
    }
    accept();
}
