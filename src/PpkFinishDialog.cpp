#include "PpkFinishDialog.h"

#include "RinexConverter.h"

#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QStandardPaths>
#include <QVBoxLayout>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJniObject>
#endif

namespace {

#ifdef Q_OS_ANDROID
//================================================================================
void shareFilesOnAndroid(const QStringList& paths, const QString& mimeType, const QString& title) {
    if (paths.isEmpty()) {
        return;
    }
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    const QJniObject jMime = QJniObject::fromString(mimeType);
    const QJniObject jTitle = QJniObject::fromString(title);

    if (paths.size() == 1) {
        const QJniObject jPath = QJniObject::fromString(paths.first());
        QJniObject::callStaticMethod<void>(
                "com/kirayim/pointcollector/ShareHelper",
                "shareFile",
                "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V",
                activity.object<jobject>(),
                jPath.object<jstring>(),
                jMime.object<jstring>(),
                jTitle.object<jstring>());
        return;
    }

    QJniEnvironment env;
    jclass stringClass = env->FindClass("java/lang/String");
    jobjectArray arr = env->NewObjectArray(static_cast<jsize>(paths.size()), stringClass, nullptr);
    for (int i = 0; i < paths.size(); ++i) {
        const QJniObject str = QJniObject::fromString(paths[i]);
        env->SetObjectArrayElement(arr, static_cast<jsize>(i), str.object<jstring>());
    }
    QJniObject::callStaticMethod<void>(
            "com/kirayim/pointcollector/ShareHelper",
            "shareFiles",
            "(Landroid/app/Activity;[Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V",
            activity.object<jobject>(),
            arr,
            jMime.object<jstring>(),
            jTitle.object<jstring>());
}
#endif

//================================================================================
QString formatFileSize(qint64 bytes) {
    if (bytes < 1024) {
        return QStringLiteral("%1 B").arg(bytes);
    }
    if (bytes < 1024 * 1024) {
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    }
    return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 2);
}

}  // namespace

//================================================================================
PpkFinishDialog::PpkFinishDialog(const PointRecord& record, GnssProtocol ppkProtocol, QWidget* parent)
    : QDialog(parent),
      m_record(record),
      m_protocol(ppkProtocol == GnssProtocol::None
                         ? RinexConverter::inferProtocolFromFile(record.ppkFile)
                         : ppkProtocol) {
    setWindowTitle(tr("Point Saved — %1").arg(record.name));
#ifndef Q_OS_ANDROID
    setMinimumWidth(360);
#endif

    auto* form = new QFormLayout;
    form->addRow(tr("Point:"), new QLabel(record.name, this));
    form->addRow(tr("Method:"), new QLabel(pointMethodDisplayName(record.method), this));
    form->addRow(tr("Coordinates:"),
                 new QLabel(QStringLiteral("%1, %2").arg(record.lat, 0, 'f', 9).arg(record.lon, 0, 'f', 9), this));
    if (record.alt) {
        form->addRow(tr("Altitude:"), new QLabel((hasEllipsoidalAlt(record) ? tr("%1 m (ellipsoidal)") : tr("%1 m"))
                                                            .arg(*record.alt, 0, 'f', 2), this));
    }
    if (record.avgHStdM || record.avgVStdM) {
        QString sd;
        if (record.avgHStdM) {
            sd += tr("H: %1 m").arg(*record.avgHStdM, 0, 'f', 3);
        }
        if (record.avgVStdM) {
            if (sd.isEmpty() == false) {
                sd += QStringLiteral("   ");
            }
            sd += tr("V: %1 m").arg(*record.avgVStdM, 0, 'f', 3);
        }
        form->addRow(tr("Averaging SD:"), new QLabel(sd, this));
    }
    if (record.hAccM) {
        QString acc = tr("H: %1 m").arg(*record.hAccM, 0, 'f', 3);
        if (record.vAccM) {
            acc += tr("   V: %1 m").arg(*record.vAccM, 0, 'f', 3);
        }
        form->addRow(tr("GPS accuracy:"), new QLabel(acc, this));
    }

    if (record.collectElapsedS) {
        QString collected = tr("%1 of %2 s").arg(*record.collectElapsedS).arg(record.collectMaxS.value_or(0));
        if (record.collectSamples) {
            collected += tr(", %1 fixes").arg(*record.collectSamples);
        }
        form->addRow(tr("Collected:"), new QLabel(collected, this));
        form->addRow(tr("Stopped:"), new QLabel(stopReasonDisplayName(record.stopReason), this));
    }
    if (record.collectStopBelowM) {
        QString limit = tr("%1 m").arg(*record.collectStopBelowM, 0, 'f', 3);
        if (record.collectWindowS) {
            limit += tr(" after %1 s").arg(*record.collectWindowS);
        }
        form->addRow(tr("Stop early below:"), new QLabel(limit, this));
    }

    const QFileInfo rawInfo(record.ppkFile);
    const bool hasPpk = record.ppkFile.isEmpty() == false && rawInfo.exists();
    if (hasPpk) {
        form->addRow(tr("PPK raw file:"),
                     new QLabel(QStringLiteral("%1 (%2)").arg(rawInfo.fileName(), formatFileSize(rawInfo.size())), this));
    }

    m_statusLabel = new QLabel(this);
    m_statusLabel->setWordWrap(true);

    auto* layout = new QVBoxLayout(this);
#ifdef Q_OS_ANDROID
    layout->setContentsMargins(20, 12, 20, 20);
#endif
    layout->addLayout(form);
    const QStringList warnings = collectionWarnings(record);
    if (warnings.isEmpty() == false) {
        auto* warningLabel = new QLabel(QStringLiteral("⚠ ") + warnings.join(QStringLiteral("\n⚠ ")), this);
        warningLabel->setWordWrap(true);
        warningLabel->setStyleSheet(QStringLiteral("color: #c62828; font-weight: bold;"));
        layout->addWidget(warningLabel);
    }
    layout->addWidget(m_statusLabel);

    auto* buttons = new QVBoxLayout;
    if (hasPpk) {
#ifdef Q_OS_ANDROID
        m_exportRawButton = new QPushButton(tr("Share Raw PPK File..."), this);
        m_rinexButton = new QPushButton(tr("Convert to RINEX 3.04 && Share..."), this);
#else
        m_exportRawButton = new QPushButton(tr("Export Raw PPK File..."), this);
        m_rinexButton = new QPushButton(tr("Convert to RINEX 3.04..."), this);
#endif
        connect(m_exportRawButton, &QPushButton::clicked, this, &PpkFinishDialog::exportRawFile);
        connect(m_rinexButton, &QPushButton::clicked, this, &PpkFinishDialog::convertToRinex);
        buttons->addWidget(m_exportRawButton);
        buttons->addWidget(m_rinexButton);
    }

    auto* closeButton = new QPushButton(tr("Close"), this);
    connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(closeButton);
    layout->addLayout(buttons);
}

//================================================================================
void PpkFinishDialog::exportRawFile() {
    const QFileInfo info(m_record.ppkFile);
    if (info.exists() == false) {
        QMessageBox::warning(this, tr("PPK File"), tr("Raw file no longer exists:\n%1").arg(m_record.ppkFile));
        return;
    }

#ifdef Q_OS_ANDROID
    shareFilesOnAndroid({m_record.ppkFile}, QStringLiteral("application/octet-stream"),
                        tr("PPK Raw Data — %1").arg(m_record.name));
#else
    const QString defaultDest = QDir::homePath() + QLatin1Char('/') + info.fileName();
    const QString dest = QFileDialog::getSaveFileName(
            this, tr("Export Raw PPK File"), defaultDest,
            tr("GNSS Raw (*.%1);;All files (*)").arg(info.suffix()));
    if (dest.isEmpty()) {
        return;
    }

    QFile::remove(dest);
    if (QFile::copy(m_record.ppkFile, dest) == false) {
        QMessageBox::warning(this, tr("Export"), tr("Could not copy file to %1").arg(dest));
        return;
    }
    m_statusLabel->setText(tr("Saved raw file to %1").arg(dest));
#endif
}

//================================================================================
void PpkFinishDialog::convertToRinex() {
    QString outDir;
#ifdef Q_OS_ANDROID
    outDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/rinex");
#else
    outDir = QFileDialog::getExistingDirectory(this, tr("Select Folder for RINEX 3.04 Files"), QDir::homePath());
    if (outDir.isEmpty()) {
        return;
    }
#endif

    std::optional<GeoCoord> approx;
    if (m_record.lat != 0.0 || m_record.lon != 0.0) {
        approx = GeoCoord{m_record.lat, m_record.lon, m_record.alt.value_or(0.0), true};
    }

    const RinexResult res = RinexConverter::convertToRinex(
            m_record.ppkFile, m_protocol, m_record.name, approx, outDir);
    if (res.ok == false) {
        QMessageBox::warning(this, tr("RINEX Conversion"), res.error);
        return;
    }

    QStringList names;
    for (const QString& f : res.generatedFiles) {
        names.append(QFileInfo(f).fileName());
    }
    m_statusLabel->setText(tr("Created RINEX 3.04: %1").arg(names.join(QStringLiteral(", "))));

#ifdef Q_OS_ANDROID
    shareFilesOnAndroid(res.generatedFiles, QStringLiteral("text/plain"),
                        tr("RINEX 3.04 — %1").arg(m_record.name));
#endif
}
