#include "OpenProjectDialog.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace {

constexpr int kProjectNameRole = Qt::UserRole + 1;

}  // namespace

//================================================================================
OpenProjectDialog::OpenProjectDialog(const QStringList& existingProjects, const QString& currentProject,
                                     QWidget* parent)
    : QDialog(parent),
      m_selectedProject(currentProject) {
    setWindowTitle(tr("Open Project"));

    auto* prompt = new QLabel(tr("Choose a project (only its points will be shown), or work without a project:"), this);
    prompt->setWordWrap(true);

    m_list = new QListWidget(this);
    auto* noneItem = new QListWidgetItem(tr("(No project — show all points)"), m_list);
    noneItem->setData(kProjectNameRole, QString());

    QStringList names = existingProjects;
    if (!currentProject.isEmpty() && !names.contains(currentProject)) {
        names.append(currentProject);
        names.sort(Qt::CaseInsensitive);
    }

    int selectedRow = 0;
    for (const QString& name : names) {
        auto* item = new QListWidgetItem(name, m_list);
        item->setData(kProjectNameRole, name);
        if (name == currentProject) {
            selectedRow = m_list->count() - 1;
        }
    }
    m_list->setCurrentRow(selectedRow);
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem*) {
        if (!m_newCheck->isChecked()) {
            acceptSelection();
        }
    });

    m_newCheck = new QCheckBox(tr("New project:"), this);
    m_newNameEdit = new QLineEdit(this);
    m_newNameEdit->setPlaceholderText(tr("Project name"));
    m_newNameEdit->setEnabled(false);
    connect(m_newCheck, &QCheckBox::toggled, this, [this](bool checked) {
        m_list->setEnabled(!checked);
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

    m_okButton = new QPushButton(tr("Open"), this);
    m_okButton->setDefault(true);
    auto* cancelButton = new QPushButton(tr("Cancel"), this);
    connect(m_okButton, &QPushButton::clicked, this, &OpenProjectDialog::acceptSelection);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    buttons->addWidget(m_okButton);
    buttons->addWidget(cancelButton);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(prompt);
    layout->addWidget(m_list, 1);
    layout->addLayout(newRow);
    layout->addLayout(buttons);

    updateState();
}

//================================================================================
void OpenProjectDialog::updateState() {
    if (m_newCheck->isChecked()) {
        m_okButton->setEnabled(!m_newNameEdit->text().trimmed().isEmpty());
    } else {
        m_okButton->setEnabled(m_list->currentItem() != nullptr);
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
