#pragma once

#include <QDialog>

class FirebaseAuth;
class PointSync;
class QLabel;
class QLineEdit;
class QPushButton;
class QWidget;

//================================================================================
// Sign up, sign in and sign out, and see how the point sync is doing.
class AccountDialog : public QDialog {
    Q_OBJECT

public:
    AccountDialog(FirebaseAuth& auth, PointSync& sync, QWidget* parent = nullptr);

private:
    void updateState();
    void setBusy(bool busy);

    FirebaseAuth& m_auth;
    PointSync& m_sync;
    QLabel* m_infoLabel = nullptr;
    QLabel* m_messageLabel = nullptr;
    QWidget* m_signInPanel = nullptr;
    QWidget* m_accountPanel = nullptr;
    QLineEdit* m_emailEdit = nullptr;
    QLineEdit* m_passwordEdit = nullptr;
    QPushButton* m_signInButton = nullptr;
    QPushButton* m_signUpButton = nullptr;
    QPushButton* m_resetButton = nullptr;
};
