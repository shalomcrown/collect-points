#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <vector>

enum class GnssProtocol { None, Nmea, Ubx, Sbf, NovatelBinary };

//================================================================================
struct GnssFix {
    GnssProtocol protocol = GnssProtocol::None;
    double lat = 0.0;
    double lon = 0.0;
    double altitudeMsl = std::numeric_limits<double>::quiet_NaN();
    double horizontalAccuracyMeters = -1.0;
    double verticalAccuracyMeters = -1.0;
    int satellitesUsed = -1;
    int satellitesInView = -1;
    double hdop = -1.0;
    double pdop = -1.0;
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
    double hStdM = -1.0;
    double vStdM = -1.0;
    double accuracy3dM = -1.0;
};

//================================================================================
// Splits a byte stream into NMEA 0183, u-blox UBX, Septentrio SBF, NovAtel binary,
// and NovAtel ASCII (#AVEPOSA) frames. Every frame is checksum-validated; bytes that
// do not form a valid frame are skipped.
class GnssStreamParser {
public:
    using FixHandler = std::function<void(const GnssFix&)>;
    using AveragingHandler = std::function<void(const GnssAveragingStatus&)>;
    using FrameHandler = std::function<void(GnssProtocol, const std::uint8_t*, std::size_t)>;
    using PromptHandler = std::function<void(const std::string&)>;

    explicit GnssStreamParser(FixHandler onFix = {});

    //================================================================================
    void setAveragingHandler(AveragingHandler handler) { m_onAveraging = std::move(handler); }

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

private:
    void recordProtocol(GnssProtocol protocol);

    FixHandler m_onFix;
    AveragingHandler m_onAveraging;
    FrameHandler m_onFrame;
    PromptHandler m_onPrompt;
    std::vector<std::uint8_t> m_buffer;
    int m_validFrames = 0;
    GnssProtocol m_primaryProtocol = GnssProtocol::None;
    GnssFix m_telemetry;
};

//================================================================================
// Command builders for on-board averaging and PPK raw data logging.
namespace GnssCmd {

// Harmless read-only identification probes sent once after baud lock when only NMEA is seen:
// UBX-MON-VER poll (u-blox), CRLF prompt trigger (Septentrio), LOG VERSIONA ONCE (NovAtel).
std::vector<std::vector<std::uint8_t>> probeCommands();

// Enable 1 Hz native binary position/fix output on the current port (UBX-NAV-PVT, BESTPOSB, or SBF PVTGeodetic).
std::vector<std::vector<std::uint8_t>> enableFixCommands(GnssProtocol protocol,
                                                         const std::string& septentrioPort = "USB1");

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

}  // namespace GnssCmd
