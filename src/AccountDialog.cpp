#include "AccountDialog.h"

#include "FirebaseAuth.h"
#include "PointSync.h"

#include <QFormLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>

//================================================================================
AccountDialog::AccountDialog(FirebaseAuth& auth, PointSync& sync, QWidget* parent)
    : QDialog(parent),
      m_auth(auth),
      m_sync(sync) {
    setWindowTitle(tr("Account & Sync"));

    m_infoLabel = new QLabel(this);
    m_infoLabel->setWordWrap(true);
    m_infoLabel->setTextFormat(Qt::PlainText);
    m_messageLabel = new QLabel(this);
    m_messageLabel->setWordWrap(true);
    m_messageLabel->setTextFormat(Qt::PlainText);

    m_signInPanel = new QWidget(this);
    m_emailEdit = new QLineEdit(m_signInPanel);
    m_emailEdit->setInputMethodHints(Qt::ImhEmailCharactersOnly | Qt::ImhNoAutoUppercase);
    m_passwordEdit = new QLineEdit(m_signInPanel);
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    m_signInButton = new QPushButton(tr("Sign In"), m_signInPanel);
    m_signInButton->setDefault(true);
    m_signUpButton = new QPushButton(tr("Create Account"), m_signInPanel);
    m_signUpButton->setAutoDefault(false);
    m_resetButton = new QPushButton(tr("Forgot Password..."), m_signInPanel);
    m_resetButton->setAutoDefault(false);
    auto* form = new QFormLayout(m_signInPanel);
    form->setContentsMargins(0, 0, 0, 0);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->addRow(tr("Email:"), m_emailEdit);
    form->addRow(tr("Password:"), m_passwordEdit);
    form->addRow(m_signInButton);
    form->addRow(m_signUpButton);
    form->addRow(m_resetButton);

    m_accountPanel = new QWidget(this);
    auto* syncButton = new QPushButton(tr("Sync Now"), m_accountPanel);
    auto* signOutButton = new QPushButton(tr("Sign Out"), m_accountPanel);
    signOutButton->setAutoDefault(false);
    auto* accountLayout = new QVBoxLayout(m_accountPanel);
    accountLayout->setContentsMargins(0, 0, 0, 0);
    accountLayout->addWidget(syncButton);
    accountLayout->addWidget(signOutButton);

    auto* closeButton = new QPushButton(tr("Close"), this);
    closeButton->setAutoDefault(false);

    auto* layout = new QVBoxLayout(this);
#ifdef Q_OS_ANDROID
    layout->setContentsMargins(20, 12, 20, 20);
#else
    setMinimumWidth(360);
#endif
    layout->addWidget(m_infoLabel);
    layout->addWidget(m_signInPanel);
    layout->addWidget(m_accountPanel);
    layout->addWidget(m_messageLabel);
    layout->addStretch(1);
    layout->addWidget(closeButton);
    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        setMaximumSize(screen->availableGeometry().size());
    }

    connect(m_signInButton, &QPushButton::clicked, this, [this]() {
        setBusy(true);
        m_auth.signIn(m_emailEdit->text(), m_passwordEdit->text());
    });
    connect(m_signUpButton, &QPushButton::clicked, this, [this]() {
        setBusy(true);
        m_auth.signUp(m_emailEdit->text(), m_passwordEdit->text());
    });
    connect(m_resetButton, &QPushButton::clicked, this, [this]() {
        setBusy(true);
        m_auth.sendPasswordReset(m_emailEdit->text());
    });
    connect(syncButton, &QPushButton::clicked, &m_sync, &PointSync::syncNow);
    connect(signOutButton, &QPushButton::clicked, &m_auth, &FirebaseAuth::signOut);
    connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);

    connect(&m_auth, &FirebaseAuth::succeeded, this, [this](const QString& message) {
        setBusy(false);
        m_messageLabel->setText(m_auth.isSignedIn() ? m_sync.status() : message);
    });
    connect(&m_auth, &FirebaseAuth::failed, this, [this](const QString& message) {
        setBusy(false);
        m_messageLabel->setText(message);
    });
    connect(&m_auth, &FirebaseAuth::sessionChanged, this, &AccountDialog::updateState);
    connect(&m_sync, &PointSync::statusChanged, m_messageLabel, &QLabel::setText);

    updateState();
}

//================================================================================
void AccountDialog::setBusy(bool busy) {
    m_signInPanel->setEnabled(busy == false);
    if (busy) {
        m_messageLabel->setText(tr("Contacting Firebase…"));
    }
}

//================================================================================
void AccountDialog::updateState() {
    const bool available = m_auth.config().isValid();
    const bool signedIn = m_auth.isSignedIn();
    m_passwordEdit->clear();
    m_signInPanel->setVisible(available && signedIn == false);
    m_accountPanel->setVisible(signedIn);
    m_messageLabel->setText(m_sync.status());
    if (available == false) {
        m_infoLabel->setText(tr("This build has no Firebase settings, so sign-in and sync are turned off."));
    } else if (signedIn) {
        m_infoLabel->setText(tr("Signed in as %1.\n\nPoints sync between your devices. Raw PPK files stay on the "
                                "device that recorded them. Signing out keeps your points on this device.")
                                     .arg(m_auth.email()));
    } else {
        m_infoLabel->setText(tr("Sign in to sync your points between devices. All points saved on this device that "
                                "are not yet in an account will be added to yours."));
    }
}
