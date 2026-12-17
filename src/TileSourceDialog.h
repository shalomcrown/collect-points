#pragma once

#include "TileSource.h"

#include <QDialog>
#include <QVector>

class QComboBox;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;

//================================================================================
class TileSourceDialog : public QDialog {
    Q_OBJECT

public:
    TileSourceDialog(const QVector<TileSource>& sources, const QString& activeId, QWidget* parent = nullptr);

    QVector<TileSource> sources() const;
    QString selectedSourceId() const;

private:
    void populateList();
    void loadEditorForRow(int row);
    void updateWcsFieldsEnabled();
    void addCustomSource();
    void saveCurrentSource();
    void removeCurrentSource();

    QVector<TileSource> m_sources;
    QString m_selectedId;

    QListWidget* m_list = nullptr;
    QLineEdit* m_nameEdit = nullptr;
    QComboBox* m_typeCombo = nullptr;
    QLineEdit* m_urlEdit = nullptr;
    QLineEdit* m_coverageEdit = nullptr;
    QLineEdit* m_wcsVersionEdit = nullptr;
    QLineEdit* m_formatEdit = nullptr;
    QSpinBox* m_minZoomSpin = nullptr;
    QSpinBox* m_maxZoomSpin = nullptr;
    QLineEdit* m_attributionEdit = nullptr;
    QPushButton* m_saveBtn = nullptr;
    QPushButton* m_removeBtn = nullptr;
};
