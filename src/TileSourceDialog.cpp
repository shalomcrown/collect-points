#include "TileSourceDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScreen>
#include <QSizePolicy>
#include <QSpinBox>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>

//================================================================================
TileSourceDialog::TileSourceDialog(
        const QVector<TileSource>& sources,
        const QString& activeId,
        QWidget* parent)
    : QDialog(parent),
      m_sources(sources),
      m_selectedId(activeId) {
    setWindowTitle(QStringLiteral("Tile Sources"));

    auto* root = new QVBoxLayout(this);
#ifdef Q_OS_ANDROID
    root->setContentsMargins(20, 12, 20, 20);
    auto* content = new QVBoxLayout();
#else
    auto* content = new QHBoxLayout();
#endif

    // Left: source list + Add/Remove
    auto* leftCol = new QVBoxLayout();
    m_list = new QListWidget(this);
    leftCol->addWidget(m_list, 1);

    auto* listBtns = new QHBoxLayout();
    auto* addBtn = new QPushButton(QStringLiteral("Add"), this);
    m_removeBtn = new QPushButton(QStringLiteral("Remove"), this);
    listBtns->addWidget(addBtn);
    listBtns->addWidget(m_removeBtn);
    leftCol->addLayout(listBtns);
    content->addLayout(leftCol, 1);

    // Right: editor form
    auto* rightCol = new QVBoxLayout();
    auto* form = new QFormLayout();
#ifdef Q_OS_ANDROID
    form->setRowWrapPolicy(QFormLayout::WrapAllRows);
#endif
    m_nameEdit = new QLineEdit(this);
    m_typeCombo = new QComboBox(this);
#ifdef Q_OS_ANDROID
    m_typeCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
#endif
    m_typeCombo->addItem(QStringLiteral("HTTP/S XYZ Tiles"), static_cast<int>(TileSourceType::Xyz));
    m_typeCombo->addItem(QStringLiteral("WCS Server"), static_cast<int>(TileSourceType::Wcs));

    m_urlEdit = new QLineEdit(this);
    m_urlEdit->setPlaceholderText(QStringLiteral("https://tile.example.com/{z}/{x}/{y}.png"));

    m_coverageEdit = new QLineEdit(this);
    m_coverageEdit->setPlaceholderText(QStringLiteral("Coverage ID (WCS only)"));
    m_wcsVersionEdit = new QLineEdit(this);
    m_wcsVersionEdit->setPlaceholderText(QStringLiteral("2.0.1"));
    m_formatEdit = new QLineEdit(this);
    m_formatEdit->setPlaceholderText(QStringLiteral("image/png"));

    m_minZoomSpin = new QSpinBox(this);
    m_minZoomSpin->setRange(0, 22);
    m_maxZoomSpin = new QSpinBox(this);
    m_maxZoomSpin->setRange(0, 22);
    m_maxZoomSpin->setValue(19);

    m_attributionEdit = new QLineEdit(this);

    form->addRow(QStringLiteral("Name:"), m_nameEdit);
    form->addRow(QStringLiteral("Type:"), m_typeCombo);
    form->addRow(QStringLiteral("URL:"), m_urlEdit);
    form->addRow(QStringLiteral("WCS Coverage:"), m_coverageEdit);
    form->addRow(QStringLiteral("WCS Version:"), m_wcsVersionEdit);
    form->addRow(QStringLiteral("WCS Format:"), m_formatEdit);
    form->addRow(QStringLiteral("Min Zoom:"), m_minZoomSpin);
    form->addRow(QStringLiteral("Max Zoom:"), m_maxZoomSpin);
    form->addRow(QStringLiteral("Attribution:"), m_attributionEdit);
    rightCol->addLayout(form);

    m_saveBtn = new QPushButton(QStringLiteral("Apply Changes"), this);
    rightCol->addWidget(m_saveBtn);
    rightCol->addStretch(1);
    content->addLayout(rightCol, 2);
    root->addLayout(content, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    root->addWidget(buttons);

    connect(m_list, &QListWidget::currentRowChanged, this, &TileSourceDialog::loadEditorForRow);
    connect(m_typeCombo, &QComboBox::currentIndexChanged, this, &TileSourceDialog::updateWcsFieldsEnabled);
    connect(addBtn, &QPushButton::clicked, this, &TileSourceDialog::addCustomSource);
    connect(m_saveBtn, &QPushButton::clicked, this, &TileSourceDialog::saveCurrentSource);
    connect(m_removeBtn, &QPushButton::clicked, this, &TileSourceDialog::removeCurrentSource);
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() {
        const int row = m_list->currentRow();
        if (row >= 0 && row < m_sources.size()) {
            if (m_sources[row].builtin == false) {
                saveCurrentSource();
            }
            m_selectedId = m_sources[row].id;
        }
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    populateList();

    const QSize hint = sizeHint();
    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        const QSize avail = screen->availableGeometry().size();
        setMaximumSize(avail);
#ifdef Q_OS_ANDROID
        resize(avail);
#else
        resize(std::min(std::max(680, hint.width()), avail.width()),
               std::min(std::max(440, hint.height()), avail.height()));
#endif
    } else {
        resize(std::max(680, hint.width()), std::max(440, hint.height()));
    }
}

//================================================================================
QVector<TileSource> TileSourceDialog::sources() const {
    return m_sources;
}

//================================================================================
QString TileSourceDialog::selectedSourceId() const {
    return m_selectedId;
}

//================================================================================
void TileSourceDialog::populateList() {
    m_list->clear();
    int selectRow = 0;
    for (int i = 0; i < m_sources.size(); ++i) {
        const TileSource& src = m_sources[i];
        const QString label = src.builtin ? src.name : (src.name + QStringLiteral(" (custom)"));
        m_list->addItem(label);
        if (src.id == m_selectedId) {
            selectRow = i;
        }
    }
    if (m_list->count() > 0) {
        m_list->setCurrentRow(selectRow);
    }
}

//================================================================================
void TileSourceDialog::loadEditorForRow(int row) {
    if (row < 0 || row >= m_sources.size()) {
        return;
    }
    const TileSource& src = m_sources[row];
    m_nameEdit->setText(src.name);
    m_typeCombo->setCurrentIndex(src.type == TileSourceType::Wcs ? 1 : 0);
    m_urlEdit->setText(src.urlTemplate);
    m_coverageEdit->setText(src.coverageId);
    m_wcsVersionEdit->setText(src.wcsVersion);
    m_formatEdit->setText(src.format);
    m_minZoomSpin->setValue(src.minZoom);
    m_maxZoomSpin->setValue(src.maxZoom);
    m_attributionEdit->setText(src.attribution);

    const bool editable = src.builtin == false;
    m_nameEdit->setReadOnly(editable == false);
    m_typeCombo->setEnabled(editable);
    m_urlEdit->setReadOnly(editable == false);
    m_minZoomSpin->setEnabled(editable);
    m_maxZoomSpin->setEnabled(editable);
    m_attributionEdit->setReadOnly(editable == false);
    m_saveBtn->setEnabled(editable);
    m_removeBtn->setEnabled(editable);
    updateWcsFieldsEnabled();
}

//================================================================================
void TileSourceDialog::updateWcsFieldsEnabled() {
    const int row = m_list->currentRow();
    const bool editable = row >= 0 && row < m_sources.size() && m_sources[row].builtin == false;
    const bool isWcs = m_typeCombo->currentData().toInt() == static_cast<int>(TileSourceType::Wcs);
    m_coverageEdit->setEnabled(editable && isWcs);
    m_wcsVersionEdit->setEnabled(editable && isWcs);
    m_formatEdit->setEnabled(editable && isWcs);
    m_urlEdit->setPlaceholderText(
            isWcs ? QStringLiteral("https://server.example.com/wcs")
                  : QStringLiteral("https://tile.example.com/{z}/{x}/{y}.png"));
}

//================================================================================
void TileSourceDialog::addCustomSource() {
    TileSource src;
    src.id = QStringLiteral("custom-") + QUuid::createUuid().toString(QUuid::Id128).left(8);
    src.name = QStringLiteral("Custom Source");
    src.type = TileSourceType::Xyz;
    src.urlTemplate = QStringLiteral("https://tile.openstreetmap.org/{z}/{x}/{y}.png");
    src.builtin = false;
    m_sources.push_back(src);
    m_selectedId = src.id;
    populateList();
}

//================================================================================
void TileSourceDialog::saveCurrentSource() {
    const int row = m_list->currentRow();
    if (row < 0 || row >= m_sources.size() || m_sources[row].builtin) {
        return;
    }
    TileSource& src = m_sources[row];
    src.name = m_nameEdit->text().trimmed();
    src.type = static_cast<TileSourceType>(m_typeCombo->currentData().toInt());
    src.urlTemplate = m_urlEdit->text().trimmed();
    src.coverageId = m_coverageEdit->text().trimmed();
    src.wcsVersion = m_wcsVersionEdit->text().trimmed();
    src.format = m_formatEdit->text().trimmed();
    src.minZoom = m_minZoomSpin->value();
    src.maxZoom = std::max(src.minZoom, m_maxZoomSpin->value());
    src.attribution = m_attributionEdit->text().trimmed();

    if (QListWidgetItem* item = m_list->item(row)) {
        item->setText(src.name + QStringLiteral(" (custom)"));
    }
}

//================================================================================
void TileSourceDialog::removeCurrentSource() {
    const int row = m_list->currentRow();
    if (row < 0 || row >= m_sources.size() || m_sources[row].builtin) {
        return;
    }
    m_sources.removeAt(row);
    m_selectedId = m_sources.isEmpty() ? QString() : m_sources.front().id;
    populateList();
}
