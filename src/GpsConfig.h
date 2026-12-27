#pragma once

#include <QString>
#include <vector>

class QSettings;

//================================================================================
// Which GPS the map uses, and how to reach an external one.
struct GpsConfig {
    enum class Source { Internal, ExternalSerial, ExternalTcp, ExternalUdp };

    Source source = Source::Internal;
    QString devicePath;
    bool autoBaud = true;
    int baudRate = 4800;
    QString networkHost;
    int networkPort = 4001;
    QString assistNowToken;

    bool isExternal() const { return source != Source::Internal; }

    static GpsConfig load(const QSettings& settings);
    void save(QSettings& settings) const;

    // Baud rates tried by auto-detect: high to low, then low to high again.
    static std::vector<int> baudSearchSequence();
};

bool operator==(const GpsConfig& a, const GpsConfig& b);

//================================================================================
// Live GPS device and fix-quality summary shown on the map HUD.
struct GpsHudInfo {
    QString deviceLabel;              // e.g. "Internal GPS", "u-blox (UBX)", "NMEA"
    QString rateLabel;                // e.g. "4800 baud", "Trying 115200..."
    double horizontalAccuracyM = -1.0;
    double verticalAccuracyM = -1.0;
    int satellitesUsed = -1;
    int satellitesInView = -1;
    double hdop = -1.0;
    double pdop = -1.0;
    bool jammingDetected = false;
    bool spoofingDetected = false;
    QString rfWarningText;
};
