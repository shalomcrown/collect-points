#include "GpsConfig.h"

#include <QSettings>


namespace {

constexpr const char* kSourceKey = "gps/source";
constexpr const char* kDevicePathKey = "gps/devicePath";
constexpr const char* kAutoBaudKey = "gps/autoBaud";
constexpr const char* kBaudRateKey = "gps/baudRate";
constexpr const char* kNetworkHostKey = "gps/networkHost";
constexpr const char* kNetworkPortKey = "gps/networkPort";
constexpr const char* kAssistNowTokenKey = "gps/assistNowToken";

const std::vector<int> kStandardBaudRates = {4800,   9600,   19200,  38400,  57600,
                                             115200, 230400, 460800, 921600};

}  // namespace

//================================================================================
GpsConfig GpsConfig::load(const QSettings& settings) {
    GpsConfig config;
    const QString source = settings.value(kSourceKey, "internal").toString();
    if (source == "external") {
        config.source = Source::ExternalSerial;
    } else if (source == "tcp") {
        config.source = Source::ExternalTcp;
    } else if (source == "udp") {
        config.source = Source::ExternalUdp;
    } else {
        config.source = Source::Internal;
    }
    config.devicePath = settings.value(kDevicePathKey).toString();
    config.autoBaud = settings.value(kAutoBaudKey, true).toBool();
    config.baudRate = settings.value(kBaudRateKey, 4800).toInt();
    config.networkHost = settings.value(kNetworkHostKey).toString();
    config.networkPort = settings.value(kNetworkPortKey, 4001).toInt();
    config.assistNowToken = settings.value(kAssistNowTokenKey).toString();
    return config;
}

//================================================================================
void GpsConfig::save(QSettings& settings) const {
    const char* sourceStr = "internal";
    switch (source) {
        case Source::ExternalSerial: sourceStr = "external"; break;
        case Source::ExternalTcp: sourceStr = "tcp"; break;
        case Source::ExternalUdp: sourceStr = "udp"; break;
        case Source::Internal: sourceStr = "internal"; break;
    }
    settings.setValue(kSourceKey, sourceStr);
    settings.setValue(kDevicePathKey, devicePath);
    settings.setValue(kAutoBaudKey, autoBaud);
    settings.setValue(kBaudRateKey, baudRate);
    settings.setValue(kNetworkHostKey, networkHost);
    settings.setValue(kNetworkPortKey, networkPort);
    settings.setValue(kAssistNowTokenKey, assistNowToken);
    settings.sync();
}

//================================================================================
std::vector<int> GpsConfig::baudSearchSequence() {
    // Down pass ends at the lowest rate, so the up pass starts one step above it.
    std::vector<int> sequence(kStandardBaudRates.rbegin(), kStandardBaudRates.rend());
    sequence.insert(sequence.end(), kStandardBaudRates.begin() + 1, kStandardBaudRates.end());
    return sequence;
}

//================================================================================
bool operator==(const GpsConfig& a, const GpsConfig& b) {
    return a.source == b.source && a.devicePath == b.devicePath && a.autoBaud == b.autoBaud &&
           a.baudRate == b.baudRate && a.networkHost == b.networkHost && a.networkPort == b.networkPort &&
           a.assistNowToken == b.assistNowToken;
}
