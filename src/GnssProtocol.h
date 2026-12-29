#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <vector>

enum class GnssProtocol { None, Nmea, Ubx, Sbf, NovatelBinary };

//================================================================================
struct GnssRfStatus {
    bool jammingDetected = false;
    bool spoofingDetected = false;
    std::string detail;
};

//================================================================================
struct GnssFix {
    GnssProtocol protocol = GnssProtocol::None;
    double lat = 0.0;
    double lon = 0.0;
    double altitudeMsl = std::numeric_limits<double>::quiet_NaN();
    // Geoid height above the WGS84 ellipsoid: ellipsoidal height = altitudeMsl + undulationM.
    double undulationM = std::numeric_limits<double>::quiet_NaN();
    double horizontalAccuracyMeters = -1.0;
    double verticalAccuracyMeters = -1.0;
    int satellitesUsed = -1;
    int satellitesInView = -1;
    double hdop = -1.0;
    double pdop = -1.0;
    // NMEA GSV in-view counts per talker (GP, GL, GA, GB...). Summed for satellitesInView so one
    // constellation reporting 0 cannot overwrite the others.
    std::map<std::string, int> gsvInViewByTalker;
    // Set when a binary message (e.g. UBX-NAV-SAT) provides authoritative total satellites in view.
    bool hasBinarySatsInView = false;
    // Set when the receiver reports a fixed/static base-station position mode.
    bool fixedPositionMode = false;
};

//================================================================================
// Progress reported by an external GNSS receiver during on-board averaging
// (u-blox UBX-NAV-SVIN or NovAtel #AVEPOSA).
struct GnssAveragingStatus {
    GnssProtocol protocol = GnssProtocol::None;
    bool active = false;
    bool complete = false;
    bool hasPosition = false;
    int elapsedSeconds = 0;
    int observations = 0;
    double lat = 0.0;
    double lon = 0.0;
    double alt = std::numeric_limits<double>::quiet_NaN();
    bool altIsEllipsoidal = false;  // otherwise alt is above sea level
    double hStdM = -1.0;
    double vStdM = -1.0;
    double accuracy3dM = -1.0;
};

//================================================================================
// Corrections an RTK base sends to rovers.
enum class RtkCorrections { None, Rtcm3, NovatelNative };

//================================================================================
struct BaseStationSettings {
    double latDeg = 0.0;
    double lonDeg = 0.0;
    double ellipsoidalHeightM = 0.0;
    std::optional<double> undulationM;  // as reported by the receiver; required for NovAtel
    double accuracyM = 0.0;             // 3D accuracy of the position, 0 if unknown
    RtkCorrections corrections = RtkCorrections::None;
    std::string port;                   // correction output port; unused for u-blox (all ports)
};

//================================================================================
// Splits a byte stream into NMEA 0183, u-blox UBX, Septentrio SBF, NovAtel binary,
// and NovAtel ASCII (#AVEPOSA) frames. Every frame is checksum-validated; bytes that
// do not form a valid frame are skipped.
class GnssStreamParser {
public:
    using FixHandler = std::function<void(const GnssFix&)>;
    using AveragingHandler = std::function<void(const GnssAveragingStatus&)>;
    using RfStatusHandler = std::function<void(const GnssRfStatus&)>;
    using FrameHandler = std::function<void(GnssProtocol, const std::uint8_t*, std::size_t)>;
    using PromptHandler = std::function<void(const std::string&)>;

    explicit GnssStreamParser(FixHandler onFix = {});

    //================================================================================
    void setAveragingHandler(AveragingHandler handler) { m_onAveraging = std::move(handler); }

    //================================================================================
    void setRfStatusHandler(RfStatusHandler handler) { m_onRfStatus = std::move(handler); }

    //================================================================================
    void setFrameHandler(FrameHandler handler) { m_onFrame = std::move(handler); }

    //================================================================================
    void setPromptHandler(PromptHandler handler) { m_onPrompt = std::move(handler); }

    // Returns how many checksum-valid frames this chunk contained (with or without a fix).
    int feed(const std::uint8_t* data, std::size_t size);

    void reset();
    //================================================================================
    int validFrameCount() const { return m_validFrames; }

    // Prefers any binary protocol seen on the stream over NMEA (receivers often emit both).
    //================================================================================
    GnssProtocol primaryProtocol() const { return m_primaryProtocol; }

    // Latest merged quality/satellite fields (updated even before a position fix is available).
    //================================================================================
    const GnssFix& latestTelemetry() const { return m_telemetry; }

    //================================================================================
    const GnssRfStatus& latestRfStatus() const { return m_rfStatus; }

private:
    void recordProtocol(GnssProtocol protocol);

    FixHandler m_onFix;
    AveragingHandler m_onAveraging;
    RfStatusHandler m_onRfStatus;
    FrameHandler m_onFrame;
    PromptHandler m_onPrompt;
    std::vector<std::uint8_t> m_buffer;
    int m_validFrames = 0;
    GnssProtocol m_primaryProtocol = GnssProtocol::None;
    GnssFix m_telemetry;
    GnssRfStatus m_rfStatus;
};

//================================================================================
// Command builders for on-board averaging and PPK raw data logging.
namespace GnssCmd {

// Harmless read-only identification probes sent once after baud lock when only NMEA is seen:
// UBX-MON-VER poll (u-blox), CRLF prompt trigger (Septentrio), LOG VERSIONA ONCE (NovAtel).
std::vector<std::vector<std::uint8_t>> probeCommands();

// Enable 1 Hz native binary position/fix + RF status output on the current port
// (UBX-NAV-PVT/STATUS/MON-HW, BESTPOSB/RXSTATUSB, or SBF PVTGeodetic+RFStatus).
std::vector<std::vector<std::uint8_t>> enableFixCommands(GnssProtocol protocol,
                                                         const std::string& septentrioPort = "USB1",
                                                         int sbfStream = 1);

// Picks the SBF stream for our fix output from a getSBFOutput reply: the one we added earlier
// on this port, else the first unused one. Stream10 is left for PPK. Empty if none is known free.
std::optional<int> chooseSbfStream(const std::string& reply, const std::string& port);

// Fallback sent if no fixes arrive within 5 s of lock.
std::vector<std::vector<std::uint8_t>> forceEnableFixCommands(GnssProtocol protocol,
                                                              const std::string& septentrioPort = "USB1");

// Commands to switch a receiver from Fixed/Static base-station mode back to Rover mode.
std::vector<std::vector<std::uint8_t>> switchToRoverCommands(GnssProtocol protocol);

// Commands to fix the receiver at a known position as an RTK base and send corrections.
// Empty if the receiver does not support the request or the settings are not valid.
std::vector<std::vector<std::uint8_t>> baseStationCommands(GnssProtocol protocol,
                                                           const BaseStationSettings& settings);

// Seed approximate UTC time and position to speed up cold/warm starts.
std::vector<std::vector<std::uint8_t>> timeAndPositionSeedCommands(
        GnssProtocol protocol, int year, int month, int day, int hour, int minute, int second,
        double latDeg, double lonDeg, double altMeters = 0.0);

std::vector<std::uint8_t> ubxFrame(std::uint8_t msgClass, std::uint8_t msgId,
                                   const std::vector<std::uint8_t>& payload);
std::vector<std::uint8_t> ubxCfgMsg(std::uint8_t msgClass, std::uint8_t msgId, std::uint8_t rate);
std::vector<std::uint8_t> ubxCfgTmode3SurveyIn(std::uint32_t minDurationSec, double accLimitMeters);
std::vector<std::uint8_t> ubxCfgTmode3Disable();

std::vector<std::uint8_t> asciiCommand(const std::string& text);
std::vector<std::vector<std::uint8_t>> novatelPosAveStart(double durationSeconds, double maxHStdMeters);
std::vector<std::vector<std::uint8_t>> novatelPosAveStop(bool keepStatic);

std::vector<std::vector<std::uint8_t>> ppkStartCommands(GnssProtocol protocol,
                                                        const std::string& septentrioPort = "USB1");
std::vector<std::vector<std::uint8_t>> ppkStopCommands(GnssProtocol protocol,
                                                       const std::string& septentrioPort = "USB1");
std::string ppkFileExtension(GnssProtocol protocol);

//================================================================================
// True if a complete frame holds raw observations for at least one satellite (what PPK needs).
bool isRawObservation(GnssProtocol protocol, const std::uint8_t* data, std::size_t size);

}  // namespace GnssCmd
