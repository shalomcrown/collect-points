#pragma once

#include <QString>

//================================================================================
// Firebase project settings and REST endpoints. Tests point the endpoints at the local emulators.
struct FirebaseConfig {
    QString apiKey;
    QString projectId;
    QString authBase = QStringLiteral("https://identitytoolkit.googleapis.com/v1");
    QString tokenBase = QStringLiteral("https://securetoken.googleapis.com/v1");
    QString firestoreBase = QStringLiteral("https://firestore.googleapis.com/v1");

    //================================================================================
    bool isValid() const { return apiKey.isEmpty() == false && projectId.isEmpty() == false; }

    // Settings taken from firebase/google-services.json at build time; not valid if it was missing.
    static FirebaseConfig fromBuild();
};
