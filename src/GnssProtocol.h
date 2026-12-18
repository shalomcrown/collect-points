#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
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
// Splits a byte stream into NMEA 0183, u-blox UBX, Septentrio SBF and NovAtel binary frames.
// Every frame is checksum-validated; bytes that do not form a valid frame are skipped.
class GnssStreamParser {
public:
    using FixHandler = std::function<void(const GnssFix&)>;

    explicit GnssStreamParser(FixHandler onFix = {});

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
    std::vector<std::uint8_t> m_buffer;
    int m_validFrames = 0;
    GnssProtocol m_primaryProtocol = GnssProtocol::None;
    GnssFix m_telemetry;
};
