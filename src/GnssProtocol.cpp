#include "GnssProtocol.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <utility>

namespace {

// Largest binary frame we will wait for. Anything longer is treated as line noise.
constexpr std::size_t kMaxFrameBytes = 4096;
constexpr std::size_t kMaxNmeaBytes = 256;

// Rough user-equivalent range error, used to turn HDOP into a metres estimate.
constexpr double kUereMeters = 5.0;
constexpr double kRadToDeg = 57.29577951308232;

enum class Result { Frame, NeedMore, NotAFrame };

struct Parsed {
    Result result = Result::NotAFrame;
    std::size_t consumed = 0;
    GnssProtocol protocol = GnssProtocol::None;
    std::optional<GnssFix> fix;
};

//--------------------------------------------------------------------------------
//================================================================================
// Little-endian readers (all supported GNSS binary protocols are little-endian)
std::uint16_t readU16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

//================================================================================
std::uint32_t readU32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

//================================================================================
std::int32_t readI32(const std::uint8_t* p) {
    return static_cast<std::int32_t>(readU32(p));
}

//================================================================================
double readF64(const std::uint8_t* p) {
    const std::uint64_t bits = readU32(p) | (static_cast<std::uint64_t>(readU32(p + 4)) << 32);
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

//================================================================================
float readF32(const std::uint8_t* p) {
    const std::uint32_t bits = readU32(p);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

//--------------------------------------------------------------------------------
// Checksums

//================================================================================
// CRC-16/XMODEM (poly 0x1021, init 0, no reflection). Same as SBFParser.java's table.
std::uint16_t sbfCrc16(const std::uint8_t* p, std::size_t n) {
    std::uint16_t crc = 0;
    for (std::size_t i = 0; i < n; ++i) {
        crc ^= static_cast<std::uint16_t>(p[i] << 8);
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x8000) ? static_cast<std::uint16_t>((crc << 1) ^ 0x1021)
                                 : static_cast<std::uint16_t>(crc << 1);
        }
    }
    return crc;
}

//================================================================================
// Reflected CRC-32 (poly 0xEDB88320) with init 0 and no final XOR. Matches NovatelParser.java.
std::uint32_t novatelCrc32(const std::uint8_t* p, std::size_t n) {
    std::uint32_t crc = 0;
    for (std::size_t i = 0; i < n; ++i) {
        crc ^= p[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
        }
    }
    return crc;
}

//================================================================================
int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

//--------------------------------------------------------------------------------
// NMEA helpers

//================================================================================
std::vector<std::string> splitFields(const std::string& text) {
    std::vector<std::string> fields;
    std::string current;
    for (char c : text) {
        if (c == ',') {
            fields.push_back(current);
            current.clear();
        } else {
            current += c;
        }
    }
    fields.push_back(current);
    return fields;
}

//================================================================================
std::optional<double> parseDouble(const std::string& text) {
    if (text.empty()) return std::nullopt;
    try {
        return std::stod(text);
    } catch (...) {
        return std::nullopt;
    }
}

//================================================================================
std::optional<int> parseInt(const std::string& text) {
    if (text.empty()) return std::nullopt;
    try {
        return std::stoi(text);
    } catch (...) {
        return std::nullopt;
    }
}

//================================================================================
// NMEA encodes coordinates as ddmm.mmmm (latitude) or dddmm.mmmm (longitude).
std::optional<double> parseNmeaCoordinate(const std::string& value, const std::string& hemisphere) {
    const auto dot = value.find('.');
    if (dot == std::string::npos || dot < 3) return std::nullopt;
    if (hemisphere != "N" && hemisphere != "S" && hemisphere != "E" && hemisphere != "W") {
        return std::nullopt;
    }
    const auto degrees = parseDouble(value.substr(0, dot - 2));
    const auto minutes = parseDouble(value.substr(dot - 2));
    if (!degrees || !minutes) return std::nullopt;

    double result = *degrees + *minutes / 60.0;
    if (hemisphere == "S" || hemisphere == "W") result = -result;
    return result;
}

//================================================================================
Parsed parseNmea(const std::uint8_t* p, std::size_t n, GnssFix& telemetry) {
    const std::size_t limit = std::min(n, kMaxNmeaBytes);
    const std::uint8_t* end = std::find(p, p + limit, static_cast<std::uint8_t>('\n'));
    if (end == p + limit) {
        return {limit < kMaxNmeaBytes ? Result::NeedMore : Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }

    std::string line(reinterpret_cast<const char*>(p), static_cast<std::size_t>(end - p));
    if (!line.empty() && line.back() == '\r') line.pop_back();

    // Layout: $<body>*HH where HH is the XOR of every byte between '$' and '*'.
    if (line.size() < 6 || line[0] != '$' || line[line.size() - 3] != '*') {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }
    const int high = hexValue(line[line.size() - 2]);
    const int low = hexValue(line[line.size() - 1]);
    if (high < 0 || low < 0) return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};

    const std::string body = line.substr(1, line.size() - 4);
    unsigned char computed = 0;
    for (char c : body) computed ^= static_cast<unsigned char>(c);
    if (computed != static_cast<unsigned char>(high * 16 + low)) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }

    Parsed parsed{Result::Frame, static_cast<std::size_t>(end - p) + 1, GnssProtocol::Nmea, std::nullopt};

    const auto fields = splitFields(body);
    const std::string& address = fields[0];
    if (address.size() < 3) return parsed;
    const std::string sentence = address.substr(address.size() - 3);

    if (sentence == "GGA" && fields.size() >= 10) {
        // $xxGGA,time,lat,N/S,lon,E/W,quality,numSV,hdop,alt,M,...
        if (const auto sats = parseInt(fields[7])) telemetry.satellitesUsed = *sats;
        if (const auto hdop = parseDouble(fields[8])) telemetry.hdop = *hdop;

        const std::string& quality = fields[6];
        const auto lat = parseNmeaCoordinate(fields[2], fields[3]);
        const auto lon = parseNmeaCoordinate(fields[4], fields[5]);
        if (!quality.empty() && quality != "0" && lat && lon) {
            GnssFix fix = telemetry;
            fix.protocol = GnssProtocol::Nmea;
            fix.lat = *lat;
            fix.lon = *lon;
            fix.altitudeMsl = parseDouble(fields[9]).value_or(std::numeric_limits<double>::quiet_NaN());
            if (fix.horizontalAccuracyMeters < 0.0 && telemetry.hdop >= 0.0) {
                fix.horizontalAccuracyMeters = telemetry.hdop * kUereMeters;
            }
            telemetry.horizontalAccuracyMeters = fix.horizontalAccuracyMeters;
            parsed.fix = fix;
        }
    } else if (sentence == "GSA" && fields.size() >= 17) {
        // $xxGSA,opMode,navMode,sv1..sv12,pdop,hdop,vdop
        if (const auto pdop = parseDouble(fields[15])) telemetry.pdop = *pdop;
        if (const auto hdop = parseDouble(fields[16])) telemetry.hdop = *hdop;
    } else if (sentence == "GSV" && fields.size() >= 4) {
        // $xxGSV,numMsg,msgNum,numSV,...
        if (const auto inView = parseInt(fields[3])) telemetry.satellitesInView = *inView;
    } else if (sentence == "GST" && fields.size() >= 9) {
        // $xxGST,time,rangeRms,stdMajor,stdMinor,orient,stdLat,stdLon,stdAlt
        const auto latStd = parseDouble(fields[6]);
        const auto lonStd = parseDouble(fields[7]);
        const auto altStd = parseDouble(fields[8]);
        if (latStd && lonStd) {
            telemetry.horizontalAccuracyMeters = std::hypot(*latStd, *lonStd);
        }
        if (altStd) telemetry.verticalAccuracyMeters = *altStd;
    } else if (sentence == "RMC" && fields.size() >= 7) {
        // $xxRMC,time,status,lat,N/S,lon,E/W,...
        const auto lat = parseNmeaCoordinate(fields[3], fields[4]);
        const auto lon = parseNmeaCoordinate(fields[5], fields[6]);
        if (fields[2] == "A" && lat && lon) {
            GnssFix fix = telemetry;
            fix.protocol = GnssProtocol::Nmea;
            fix.lat = *lat;
            fix.lon = *lon;
            parsed.fix = fix;
        }
    } else if (sentence == "GLL" && fields.size() >= 7) {
        // $xxGLL,lat,N/S,lon,E/W,time,status,...
        const auto lat = parseNmeaCoordinate(fields[1], fields[2]);
        const auto lon = parseNmeaCoordinate(fields[3], fields[4]);
        if (fields[6] == "A" && lat && lon) {
            GnssFix fix = telemetry;
            fix.protocol = GnssProtocol::Nmea;
            fix.lat = *lat;
            fix.lon = *lon;
            parsed.fix = fix;
        }
    }
    return parsed;
}

//--------------------------------------------------------------------------------
// u-blox UBX: 0xB5 0x62, class, id, length (LE16), payload, Fletcher-8 (CK_A, CK_B)

//================================================================================
Parsed parseUbx(const std::uint8_t* p, std::size_t n, GnssFix& telemetry) {
    if (n < 2) return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    if (p[1] != 0x62) return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    if (n < 6) return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};

    const std::size_t length = readU16(p + 4);
    if (length + 8 > kMaxFrameBytes) return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    const std::size_t total = length + 8;
    if (n < total) return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};

    std::uint8_t ckA = 0;
    std::uint8_t ckB = 0;
    for (std::size_t i = 2; i < 6 + length; ++i) {
        ckA = static_cast<std::uint8_t>(ckA + p[i]);
        ckB = static_cast<std::uint8_t>(ckB + ckA);
    }
    if (ckA != p[6 + length] || ckB != p[7 + length]) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }

    Parsed parsed{Result::Frame, total, GnssProtocol::Ubx, std::nullopt};
    const std::uint8_t messageClass = p[2];
    const std::uint8_t messageId = p[3];
    const std::uint8_t* payload = p + 6;

    if (messageClass == 0x01 && messageId == 0x07 && length >= 92) {
        // NAV-PVT: fixType@20, flags@21, numSV@23, lon@24, lat@28 (1e-7 deg),
        // hMSL@36 (mm), hAcc@40 (mm), vAcc@44 (mm), pDOP@76 (0.01)
        telemetry.satellitesUsed = payload[23];
        telemetry.horizontalAccuracyMeters = readU32(payload + 40) / 1000.0;
        telemetry.verticalAccuracyMeters = readU32(payload + 44) / 1000.0;
        telemetry.pdop = readU16(payload + 76) * 0.01;

        const std::uint8_t fixType = payload[20];
        const std::uint8_t flags = payload[21];
        if ((flags & 0x01) && fixType >= 2) {
            GnssFix fix = telemetry;
            fix.protocol = GnssProtocol::Ubx;
            fix.lon = readI32(payload + 24) * 1e-7;
            fix.lat = readI32(payload + 28) * 1e-7;
            fix.altitudeMsl = readI32(payload + 36) / 1000.0;
            parsed.fix = fix;
        }
    } else if (messageClass == 0x01 && messageId == 0x02 && length >= 28) {
        // NAV-POSLLH: lon@4, lat@8 (1e-7 deg), hMSL@16 (mm), hAcc@20 (mm), vAcc@24 (mm)
        telemetry.horizontalAccuracyMeters = readU32(payload + 20) / 1000.0;
        telemetry.verticalAccuracyMeters = readU32(payload + 24) / 1000.0;
        GnssFix fix = telemetry;
        fix.protocol = GnssProtocol::Ubx;
        fix.lon = readI32(payload + 4) * 1e-7;
        fix.lat = readI32(payload + 8) * 1e-7;
        fix.altitudeMsl = readI32(payload + 16) / 1000.0;
        parsed.fix = fix;
    }
    return parsed;
}

//--------------------------------------------------------------------------------
// Septentrio SBF: '$' '@', CRC-16 (LE16, over bytes 4..length), id (LE16, low 13 bits), length (LE16)

//================================================================================
Parsed parseSbf(const std::uint8_t* p, std::size_t n, GnssFix& telemetry) {
    if (n < 2) return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    if (p[1] != 0x40) return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    if (n < 8) return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};

    const std::size_t length = readU16(p + 6);
    if (length < 8 || length > kMaxFrameBytes) return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    if (n < length) return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    if (sbfCrc16(p + 4, length - 4) != readU16(p + 2)) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }

    Parsed parsed{Result::Frame, length, GnssProtocol::Sbf, std::nullopt};
    const std::uint16_t blockId = readU16(p + 4) & 0x1FFF;

    if (blockId == 4007 && length >= 94) {
        // PVTGeodetic: Mode@14, Error@15, Lat@16 (rad), Lon@24 (rad), Height@32 (double),
        // Undulation@40 (float), NrSV@66 (uint8), HAccuracy@90 (cm), VAccuracy@92 (cm)
        if (p[66] != 255) telemetry.satellitesUsed = p[66];
        const std::uint16_t hAccCm = readU16(p + 90);
        const std::uint16_t vAccCm = readU16(p + 92);
        if (hAccCm != 65535) telemetry.horizontalAccuracyMeters = hAccCm / 100.0;
        if (vAccCm != 65535) telemetry.verticalAccuracyMeters = vAccCm / 100.0;

        const std::uint8_t mode = p[14] & 0x0F;
        const std::uint8_t error = p[15];
        if (mode != 0 && error == 0) {
            GnssFix fix = telemetry;
            fix.protocol = GnssProtocol::Sbf;
            fix.lat = readF64(p + 16) * kRadToDeg;
            fix.lon = readF64(p + 24) * kRadToDeg;
            fix.altitudeMsl = readF64(p + 32) - readF32(p + 40);
            parsed.fix = fix;
        }
    }
    return parsed;
}

//--------------------------------------------------------------------------------
// NovAtel binary (long header): 0xAA 0x44 0x12, headerLength@3, messageId@4 (LE16),
// messageLength@8 (LE16), payload, CRC-32 (LE32, over everything before it)

//================================================================================
Parsed parseNovatel(const std::uint8_t* p, std::size_t n, GnssFix& telemetry) {
    if (n < 2) return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    if (p[1] != 0x44) return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    if (n < 3) return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    if (p[2] != 0x12) return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    if (n < 10) return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};

    const std::size_t headerLength = p[3];
    if (headerLength < 12 || headerLength > 64) return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    const std::size_t messageLength = readU16(p + 8);
    const std::size_t total = headerLength + messageLength + 4;
    if (total > kMaxFrameBytes) return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    if (n < total) return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};

    const std::size_t covered = headerLength + messageLength;
    if (novatelCrc32(p, covered) != readU32(p + covered)) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }

    Parsed parsed{Result::Frame, total, GnssProtocol::NovatelBinary, std::nullopt};
    const std::uint16_t messageId = readU16(p + 4);

    if (messageId == 42 && messageLength >= 52) {
        // BESTPOS: solStatus@0, posType@4, lat@8, lon@16, height(MSL)@24,
        // latStd@40, lonStd@44, hgtStd@48, #SVs@64, #solnSVs@65
        const std::uint8_t* payload = p + headerLength;
        const double latStd = readF32(payload + 40);
        const double lonStd = readF32(payload + 44);
        const double hgtStd = readF32(payload + 48);
        telemetry.horizontalAccuracyMeters = std::hypot(latStd, lonStd);
        telemetry.verticalAccuracyMeters = hgtStd;
        if (messageLength >= 66) {
            telemetry.satellitesInView = payload[64];
            telemetry.satellitesUsed = payload[65];
        }

        const std::uint32_t solutionStatus = readU32(payload);
        const std::uint32_t positionType = readU32(payload + 4);
        if (solutionStatus == 0 && positionType != 0) {
            GnssFix fix = telemetry;
            fix.protocol = GnssProtocol::NovatelBinary;
            fix.lat = readF64(payload + 8);
            fix.lon = readF64(payload + 16);
            fix.altitudeMsl = readF64(payload + 24);
            parsed.fix = fix;
        }
    }
    return parsed;
}

//================================================================================
Parsed parseFrame(const std::uint8_t* p, std::size_t n, GnssFix& telemetry) {
    switch (p[0]) {
        case '$':
            if (n < 2) return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
            return p[1] == '@' ? parseSbf(p, n, telemetry) : parseNmea(p, n, telemetry);
        case 0xB5:
            return parseUbx(p, n, telemetry);
        case 0xAA:
            return parseNovatel(p, n, telemetry);
        default:
            return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }
}

}  // namespace

//================================================================================
GnssStreamParser::GnssStreamParser(FixHandler onFix)
    : m_onFix(std::move(onFix)) {}

//================================================================================
void GnssStreamParser::recordProtocol(GnssProtocol protocol) {
    if (protocol == GnssProtocol::None) return;
    // Binary protocols take precedence over NMEA because most receivers output NMEA alongside binary.
    if (protocol != GnssProtocol::Nmea || m_primaryProtocol == GnssProtocol::None) {
        m_primaryProtocol = protocol;
        m_telemetry.protocol = m_primaryProtocol;
    }
}

//================================================================================
int GnssStreamParser::feed(const std::uint8_t* data, std::size_t size) {
    m_buffer.insert(m_buffer.end(), data, data + size);

    int found = 0;
    std::size_t pos = 0;
    while (pos < m_buffer.size()) {
        const Parsed parsed = parseFrame(m_buffer.data() + pos, m_buffer.size() - pos, m_telemetry);
        if (parsed.result == Result::NeedMore) break;
        if (parsed.result == Result::NotAFrame) {
            ++pos;
            continue;
        }

        pos += parsed.consumed;
        ++found;
        ++m_validFrames;
        recordProtocol(parsed.protocol);
        if (parsed.fix && m_onFix) m_onFix(*parsed.fix);
    }

    m_buffer.erase(m_buffer.begin(), m_buffer.begin() + static_cast<std::ptrdiff_t>(pos));
    if (m_buffer.size() > kMaxFrameBytes) {
        // Nothing legitimate is this long without a complete frame; keep only the tail.
        m_buffer.erase(m_buffer.begin(),
                       m_buffer.end() - static_cast<std::ptrdiff_t>(kMaxFrameBytes));
    }
    return found;
}

//================================================================================
void GnssStreamParser::reset() {
    m_buffer.clear();
    m_validFrames = 0;
    m_primaryProtocol = GnssProtocol::None;
    m_telemetry = GnssFix{};
}
