#include "GnssProtocol.h"
#include "GeoCoord.h"

#include <algorithm>
#include <set>
#include <regex>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

namespace {

// Largest binary frame we will wait for. Anything longer is treated as line noise.
constexpr std::size_t kMaxFrameBytes = 8192;
constexpr std::size_t kMaxNmeaBytes = 512;

// Rough user-equivalent range error, used to turn HDOP into a metres estimate.
constexpr double kUereMeters = 5.0;
constexpr double kRadToDeg = 57.29577951308232;

enum class Result { Frame, NeedMore, NotAFrame };

struct Parsed {
    Result result = Result::NotAFrame;
    std::size_t consumed = 0;
    GnssProtocol protocol = GnssProtocol::None;
    std::optional<GnssFix> fix;
    std::optional<GnssAveragingStatus> averaging;
    bool binaryFrame = false;
    std::optional<GnssRfStatus> rfStatus;
    bool updatesJamming = false;
    bool updatesSpoofing = false;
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
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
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
    if (text.empty()) {
        return std::nullopt;
    }
    try {
        return std::stod(text);
    } catch (...) {
        return std::nullopt;
    }
}

//================================================================================
std::optional<int> parseInt(const std::string& text) {
    if (text.empty()) {
        return std::nullopt;
    }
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
    if (dot == std::string::npos || dot < 3) {
        return std::nullopt;
    }
    if (hemisphere != "N" && hemisphere != "S" && hemisphere != "E" && hemisphere != "W") {
        return std::nullopt;
    }
    const auto degrees = parseDouble(value.substr(0, dot - 2));
    const auto minutes = parseDouble(value.substr(dot - 2));
    if (degrees.has_value() == false || minutes.has_value() == false) {
        return std::nullopt;
    }

    double result = *degrees + *minutes / 60.0;
    if (hemisphere == "S" || hemisphere == "W") {
        result = -result;
    }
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
    if (line.empty() == false && line.back() == '\r') {
        line.pop_back();
    }

    // Layout: $<body>*HH where HH is the XOR of every byte between '$' and '*'.
    if (line.size() < 6 || line[0] != '$' || line[line.size() - 3] != '*') {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }
    const int high = hexValue(line[line.size() - 2]);
    const int low = hexValue(line[line.size() - 1]);
    if (high < 0 || low < 0) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }

    const std::string body = line.substr(1, line.size() - 4);
    unsigned char computed = 0;
    for (char c : body) computed ^= static_cast<unsigned char>(c);
    if (computed != static_cast<unsigned char>(high * 16 + low)) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }

    Parsed parsed{Result::Frame, static_cast<std::size_t>(end - p) + 1, GnssProtocol::Nmea, std::nullopt};

    const auto fields = splitFields(body);
    const std::string& address = fields[0];
    if (address.size() < 3) {
        return parsed;
    }
    const std::string sentence = address.substr(address.size() - 3);

    if (sentence == "GGA" && fields.size() >= 10) {
        // $xxGGA,time,lat,N/S,lon,E/W,quality,numSV,hdop,alt,M,...
        if (const auto sats = parseInt(fields[7])) {
            telemetry.satellitesUsed = *sats;
        }
        if (const auto hdop = parseDouble(fields[8])) {
            telemetry.hdop = *hdop;
        }

        const std::string& quality = fields[6];
        const auto lat = parseNmeaCoordinate(fields[2], fields[3]);
        const auto lon = parseNmeaCoordinate(fields[4], fields[5]);
        if (quality.empty() == false && quality != "0" && lat && lon) {
            GnssFix fix = telemetry;
            fix.protocol = GnssProtocol::Nmea;
            fix.lat = *lat;
            fix.lon = *lon;
            fix.altitudeMsl = parseDouble(fields[9]).value_or(std::numeric_limits<double>::quiet_NaN());
            if (fields.size() >= 12) {
                fix.undulationM = parseDouble(fields[11]).value_or(std::numeric_limits<double>::quiet_NaN());
            }
            if (fix.horizontalAccuracyMeters < 0.0 && telemetry.hdop >= 0.0) {
                fix.horizontalAccuracyMeters = telemetry.hdop * kUereMeters;
            }
            telemetry.horizontalAccuracyMeters = fix.horizontalAccuracyMeters;
            parsed.fix = fix;
        }
    } else if (sentence == "GSA" && fields.size() >= 17) {
        // $xxGSA,opMode,navMode,sv1..sv12,pdop,hdop,vdop
        if (const auto pdop = parseDouble(fields[15])) {
            telemetry.pdop = *pdop;
        }
        if (const auto hdop = parseDouble(fields[16])) {
            telemetry.hdop = *hdop;
        }
    } else if (sentence == "GSV" && fields.size() >= 4) {
        // $xxGSV,numMsg,msgNum,numSV,...  One set per constellation (talker = first two chars).
        if (telemetry.hasBinarySatsInView == false) {
            if (const auto inView = parseInt(fields[3])) {
                telemetry.gsvInViewByTalker[address.substr(0, 2)] = *inView;
                int total = 0;
                for (const auto& entry : telemetry.gsvInViewByTalker) total += entry.second;
                telemetry.satellitesInView = total;
            }
        }
    } else if (sentence == "GST" && fields.size() >= 9) {
        // $xxGST,time,rangeRms,stdMajor,stdMinor,orient,stdLat,stdLon,stdAlt
        const auto latStd = parseDouble(fields[6]);
        const auto lonStd = parseDouble(fields[7]);
        const auto altStd = parseDouble(fields[8]);
        if (latStd && lonStd) {
            telemetry.horizontalAccuracyMeters = std::hypot(*latStd, *lonStd);
        }
        if (altStd) {
            telemetry.verticalAccuracyMeters = *altStd;
        }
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
    if (n < 2) {
        return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    }
    if (p[1] != 0x62) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }
    if (n < 6) {
        return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    }

    const std::size_t length = readU16(p + 4);
    if (length + 8 > kMaxFrameBytes) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }
    const std::size_t total = length + 8;
    if (n < total) {
        return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    }

    std::uint8_t ckA = 0;
    std::uint8_t ckB = 0;
    for (std::size_t i = 2; i < 6 + length; ++i) {
        ckA = static_cast<std::uint8_t>(ckA + p[i]);
        ckB = static_cast<std::uint8_t>(ckB + ckA);
    }
    if (ckA != p[6 + length] || ckB != p[7 + length]) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }

    Parsed parsed{Result::Frame, total, GnssProtocol::Ubx, std::nullopt, std::nullopt, true};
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
            fix.undulationM = readI32(payload + 32) / 1000.0 - fix.altitudeMsl;
            fix.fixedPositionMode = (fixType == 5);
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
        fix.undulationM = readI32(payload + 12) / 1000.0 - fix.altitudeMsl;
        parsed.fix = fix;
    } else if (messageClass == 0x01 && messageId == 0x35 && length >= 8) {
        // NAV-SAT: iTOW@0, version@4, numSvs@5 (total satellites in view across all constellations)
        telemetry.satellitesInView = payload[5];
        telemetry.hasBinarySatsInView = true;
    } else if (messageClass == 0x01 && messageId == 0x3B && length >= 40) {
        // NAV-SVIN: dur@8 (s), meanX/Y/Z@12/16/20 (cm), meanXHP/YHP/ZHP@24/25/26 (0.1 mm),
        // meanAcc@28 (0.1 mm), obs@32, valid@36, active@37
        GnssAveragingStatus status;
        status.protocol = GnssProtocol::Ubx;
        status.elapsedSeconds = static_cast<int>(readU32(payload + 8));
        status.observations = static_cast<int>(readU32(payload + 32));
        status.accuracy3dM = readU32(payload + 28) / 10000.0;
        status.hStdM = status.accuracy3dM;
        status.complete = (payload[36] != 0) && (payload[37] == 0);
        status.active = (payload[37] != 0);

        const double meanX = readI32(payload + 12) * 0.01 + static_cast<std::int8_t>(payload[24]) * 0.0001;
        const double meanY = readI32(payload + 16) * 0.01 + static_cast<std::int8_t>(payload[25]) * 0.0001;
        const double meanZ = readI32(payload + 20) * 0.01 + static_cast<std::int8_t>(payload[26]) * 0.0001;
        if (std::hypot(meanX, meanY, meanZ) > 1000.0) {
            const GeoCoord g = Geo::ecefToGeodetic(meanX, meanY, meanZ);
            status.lat = g.lat;
            status.lon = g.lon;
            status.alt = g.alt;
            status.altIsEllipsoidal = true;
            status.hasPosition = g.valid;
        }
        parsed.averaging = status;
    } else if (messageClass == 0x01 && messageId == 0x03 && length >= 16) {
        // NAV-STATUS: flags2@7, bits 4..3 = spoofDetState (2 = indicated, 3 = multiple)
        const std::uint8_t spoofState = (payload[7] >> 3) & 0x03;
        GnssRfStatus rf;
        rf.spoofingDetected = (spoofState == 2 || spoofState == 3);
        if (rf.spoofingDetected) {
            rf.detail = (spoofState == 3) ? "u-blox: multiple spoofing indications" : "u-blox: spoofing indicated";
        }
        parsed.rfStatus = rf;
        parsed.updatesSpoofing = true;
    } else if (messageClass == 0x0A && messageId == 0x09 && length >= 60) {
        // MON-HW: flags@22, bits 3..2 = jammingState (2 = warning, 3 = critical)
        const std::uint8_t jamState = (payload[22] >> 2) & 0x03;
        GnssRfStatus rf;
        rf.jammingDetected = (jamState == 2 || jamState == 3);
        if (rf.jammingDetected) {
            rf.detail = (jamState == 3) ? "u-blox: critical jamming" : "u-blox: jamming warning";
        }
        parsed.rfStatus = rf;
        parsed.updatesJamming = true;
    }
    return parsed;
}

//--------------------------------------------------------------------------------
// Septentrio SBF: '$' '@', CRC-16 (LE16, over bytes 4..length), id (LE16, low 13 bits), length (LE16)

//================================================================================
Parsed parseSbf(const std::uint8_t* p, std::size_t n, GnssFix& telemetry) {
    if (n < 2) {
        return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    }
    if (p[1] != 0x40) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }
    if (n < 8) {
        return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    }

    const std::size_t length = readU16(p + 6);
    if (length < 8 || length > kMaxFrameBytes) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }
    if (n < length) {
        return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    }
    if (sbfCrc16(p + 4, length - 4) != readU16(p + 2)) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }

    Parsed parsed{Result::Frame, length, GnssProtocol::Sbf, std::nullopt, std::nullopt, true};
    const std::uint16_t blockId = readU16(p + 4) & 0x1FFF;

    if (blockId == 4007 && length >= 94) {
        // PVTGeodetic: Mode@14, Error@15, Lat@16 (rad), Lon@24 (rad), Height@32 (double),
        // Undulation@40 (float), NrSV@74 (uint8), HAccuracy@90 (cm), VAccuracy@92 (cm)
        if (p[74] != 255) {
            telemetry.satellitesUsed = p[74];
        }
        const std::uint16_t hAccCm = readU16(p + 90);
        const std::uint16_t vAccCm = readU16(p + 92);
        if (hAccCm != 65535) {
            telemetry.horizontalAccuracyMeters = hAccCm / 100.0;
        }
        if (vAccCm != 65535) {
            telemetry.verticalAccuracyMeters = vAccCm / 100.0;
        }

        const std::uint8_t mode = p[14] & 0x0F;
        const std::uint8_t error = p[15];
        if (mode != 0 && error == 0) {
            GnssFix fix = telemetry;
            fix.protocol = GnssProtocol::Sbf;
            fix.lat = readF64(p + 16) * kRadToDeg;
            fix.lon = readF64(p + 24) * kRadToDeg;
            fix.altitudeMsl = readF64(p + 32) - readF32(p + 40);
            fix.undulationM = readF32(p + 40);
            fix.fixedPositionMode = (mode == 3);
            parsed.fix = fix;
        }
    } else if (blockId == 4001 && length >= 24) {
        // DOP (4001): NrSV@14 (u1), PDOP@16 (u2, 0.01), TDOP@18, HDOP@20 (u2, 0.01)
        const std::uint16_t pdop = readU16(p + 16);
        const std::uint16_t hdop = readU16(p + 20);
        if (pdop != 0) {
            telemetry.pdop = pdop * 0.01;
        }
        if (hdop != 0) {
            telemetry.hdop = hdop * 0.01;
        }
    } else if (blockId == 4012 && length >= 16) {
        // SatVisibility (4012): TOW@8, WNc@12, N@14 (satellites in view), SBLength@15, sub-blocks from @16
        telemetry.satellitesInView = p[14];
    } else if (blockId == 4092 && length >= 20) {
        // RFStatus (4092): N@14, SBLength@15, Flags@16 (bit 0 = spoofing/authentic failure),
        // followed by N RFBand sub-blocks (Info@6, bit 11 = mitigation/interference active).
        const std::uint8_t nBands = p[14];
        const std::uint8_t sbLen = p[15];
        const std::uint8_t flags = p[16];
        GnssRfStatus rf;
        rf.spoofingDetected = (flags & 0x01) != 0;
        if (sbLen >= 8) {
            for (std::uint8_t i = 0; i < nBands; ++i) {
                const std::size_t off = 20 + static_cast<std::size_t>(i) * sbLen;
                if (off + 8 > length) {
                    break;
                }
                const std::uint16_t info = readU16(p + off + 6);
                if ((info & 0x0800u) != 0) {
                    rf.jammingDetected = true;
                }
            }
        }
        if (rf.spoofingDetected) {
            rf.detail = "Septentrio: spoofing detected";
        }
        else if (rf.jammingDetected) {
            rf.detail = "Septentrio: RF interference/jamming";
        }
        parsed.rfStatus = rf;
        parsed.updatesJamming = true;
        parsed.updatesSpoofing = true;
    }
    return parsed;
}

//--------------------------------------------------------------------------------
// NovAtel binary (long header): 0xAA 0x44 0x12, headerLength@3, messageId@4 (LE16),
// messageLength@8 (LE16), payload, CRC-32 (LE32, over everything before it)

//================================================================================
Parsed parseNovatel(const std::uint8_t* p, std::size_t n, GnssFix& telemetry) {
    if (n < 2) {
        return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    }
    if (p[1] != 0x44) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }
    if (n < 3) {
        return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    }
    if (p[2] != 0x12) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }
    if (n < 10) {
        return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    }

    const std::size_t headerLength = p[3];
    if (headerLength < 12 || headerLength > 64) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }
    const std::size_t messageLength = readU16(p + 8);
    const std::size_t total = headerLength + messageLength + 4;
    if (total > kMaxFrameBytes) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }
    if (n < total) {
        return {Result::NeedMore, 0, GnssProtocol::None, std::nullopt};
    }

    const std::size_t covered = headerLength + messageLength;
    if (novatelCrc32(p, covered) != readU32(p + covered)) {
        return {Result::NotAFrame, 0, GnssProtocol::None, std::nullopt};
    }

    Parsed parsed{Result::Frame, total, GnssProtocol::NovatelBinary, std::nullopt, std::nullopt, true};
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
            fix.undulationM = readF32(payload + 32);
            fix.fixedPositionMode = (positionType == 2 || positionType == 3);
            parsed.fix = fix;
        }
    } else if (messageId == 93 && messageLength >= 44) {
        // RXSTATUSB (93): rxstat@4 (bit 15 = jamming/interference), aux3stat@36 (bits 0..1 = spoofing on OEM7)
        const std::uint8_t* payload = p + headerLength;
        const std::uint32_t rxstat = readU32(payload + 4);
        const std::uint32_t aux3stat = readU32(payload + 36);
        GnssRfStatus rf;
        rf.jammingDetected = (rxstat & (1u << 15)) != 0;
        rf.spoofingDetected = (aux3stat & 0x03u) != 0;
        if (rf.spoofingDetected) {
            rf.detail = "NovAtel: spoofing detected";
        }
        else if (rf.jammingDetected) {
            rf.detail = "NovAtel: RF jamming detected";
        }
        parsed.rfStatus = rf;
        parsed.updatesJamming = true;
        parsed.updatesSpoofing = true;
    }
    return parsed;
}

//--------------------------------------------------------------------------------
// NovAtel ASCII: #AVEPOSA,<hdr>;lat,lon,hgt,latStd,lonStd,hgtStd,status,aveTime,samples*crc32\r\n

//================================================================================
Parsed parseNovatelAscii(const std::uint8_t* p, std::size_t n) {
    const std::size_t limit = std::min(n, kMaxNmeaBytes);
    const std::uint8_t* end = static_cast<const std::uint8_t*>(std::memchr(p, '\n', limit));
    if (end == nullptr) {
        return {limit < kMaxNmeaBytes ? Result::NeedMore : Result::NotAFrame, 0, GnssProtocol::None};
    }

    const std::size_t consumed = static_cast<std::size_t>(end - p) + 1;
    std::string line(reinterpret_cast<const char*>(p), consumed);
    while (line.empty() == false && (line.back() == '\r' || line.back() == '\n')) line.pop_back();

    const std::size_t star = line.rfind('*');
    if (star == std::string::npos || star + 9 != line.size()) {
        return {Result::NotAFrame, 0, GnssProtocol::None};
    }

    const std::uint32_t computed = novatelCrc32(p + 1, star - 1);
    std::uint32_t expected = 0;
    try {
        expected = static_cast<std::uint32_t>(std::stoul(line.substr(star + 1), nullptr, 16));
    } catch (...) {
        return {Result::NotAFrame, 0, GnssProtocol::None};
    }
    if (computed != expected) {
        return {Result::NotAFrame, 0, GnssProtocol::None};
    }

    Parsed parsed{Result::Frame, consumed, GnssProtocol::NovatelBinary, std::nullopt, std::nullopt, false};
    const std::size_t semi = line.find(';');
    if (semi == std::string::npos || semi >= star) {
        return parsed;
    }

    const std::string header = line.substr(1, semi - 1);
    const std::string body = line.substr(semi + 1, star - semi - 1);
    if (header.rfind("AVEPOSA,", 0) == 0 || header == "AVEPOSA") {
        const std::vector<std::string> fields = splitFields(body);
        if (fields.size() >= 9) {
            const auto lat = parseDouble(fields[0]);
            const auto lon = parseDouble(fields[1]);
            const auto hgt = parseDouble(fields[2]);
            const auto latStd = parseDouble(fields[3]);
            const auto lonStd = parseDouble(fields[4]);
            const auto hgtStd = parseDouble(fields[5]);
            if (lat && lon && hgt) {
                GnssAveragingStatus status;
                status.protocol = GnssProtocol::NovatelBinary;
                status.lat = *lat;
                status.lon = *lon;
                status.alt = *hgt;
                status.hasPosition = true;
                if (latStd && lonStd) {
                    status.hStdM = std::hypot(*latStd, *lonStd);
                }
                if (hgtStd) {
                    status.vStdM = *hgtStd;
                }
                status.complete = (fields[6] == "COMPLETE");
                status.active = status.complete == false;
                if (const auto t = parseInt(fields[7])) {
                    status.elapsedSeconds = *t;
                }
                if (const auto s = parseInt(fields[8])) {
                    status.observations = *s;
                }
                parsed.averaging = status;
            }
        }
    }
    return parsed;
}

//================================================================================
std::optional<std::string> matchSeptentrioPrompt(const std::uint8_t* p, std::size_t n) {
    // Septentrio CLI prompts look like "USB1>", "USB2>", "COM1>", "COM2>", "COM3>", "COM4>".
    if (n < 5) {
        return std::nullopt;
    }
    const std::string head(reinterpret_cast<const char*>(p), 5);
    if ((head.rfind("USB", 0) == 0 || head.rfind("COM", 0) == 0) &&
        head[3] >= '1' && head[3] <= '4' && head[4] == '>') {
        return head.substr(0, 4);
    }
    return std::nullopt;
}

//================================================================================
Parsed parseFrame(const std::uint8_t* p, std::size_t n, GnssFix& telemetry) {
    switch (p[0]) {
        case '$':
            if (n < 2) {
                return {Result::NeedMore, 0, GnssProtocol::None};
            }
            return p[1] == '@' ? parseSbf(p, n, telemetry) : parseNmea(p, n, telemetry);
        case 0xB5:
            return parseUbx(p, n, telemetry);
        case 0xAA:
            return parseNovatel(p, n, telemetry);
        case '#':
            return parseNovatelAscii(p, n);
        default:
            return {Result::NotAFrame, 0, GnssProtocol::None};
    }
}

}  // namespace

//================================================================================
// True when the buffer ends part-way through what may be a Septentrio prompt.
static bool isPartialSeptentrioPrompt(const std::uint8_t* p, std::size_t n) {
    if (n == 0 || n >= 5) {
        return false;
    }
    const std::string head(reinterpret_cast<const char*>(p), n);
    const std::string name = head.substr(0, 3);
    if (std::string("USB").rfind(name, 0) != 0 && std::string("COM").rfind(name, 0) != 0) {
        return false;
    }
    return n < 4 || (head[3] >= '1' && head[3] <= '4');
}

//================================================================================
GnssStreamParser::GnssStreamParser(FixHandler onFix)
    : m_onFix(std::move(onFix)) {}

//================================================================================
void GnssStreamParser::recordProtocol(GnssProtocol protocol) {
    if (protocol == GnssProtocol::None) {
        return;
    }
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
        if (const auto prompt = matchSeptentrioPrompt(m_buffer.data() + pos, m_buffer.size() - pos)) {
            ++found;
            ++m_validFrames;
            recordProtocol(GnssProtocol::Sbf);
            if (m_onPrompt) {
                m_onPrompt(*prompt);
            }
            pos += 5;
            continue;
        }

        if (isPartialSeptentrioPrompt(m_buffer.data() + pos, m_buffer.size() - pos)) {
            break;
        }

        const Parsed parsed = parseFrame(m_buffer.data() + pos, m_buffer.size() - pos, m_telemetry);
        if (parsed.result == Result::NeedMore) {
            break;
        }
        if (parsed.result == Result::NotAFrame) {
            ++pos;
            continue;
        }

        const std::uint8_t* framePtr = m_buffer.data() + pos;
        pos += parsed.consumed;
        ++found;
        ++m_validFrames;
        recordProtocol(parsed.protocol);
        if (parsed.binaryFrame && m_onFrame) {
            m_onFrame(parsed.protocol, framePtr, parsed.consumed);
        }
        if (parsed.fix && m_onFix) {
            m_onFix(*parsed.fix);
        }
        if (parsed.averaging && m_onAveraging) {
            m_onAveraging(*parsed.averaging);
        }
        if (parsed.rfStatus) {
            if (parsed.updatesJamming) {
                m_rfStatus.jammingDetected = parsed.rfStatus->jammingDetected;
            }
            if (parsed.updatesSpoofing) {
                m_rfStatus.spoofingDetected = parsed.rfStatus->spoofingDetected;
            }
            if (parsed.rfStatus->detail.empty() == false) {
                m_rfStatus.detail = parsed.rfStatus->detail;
            } else if (m_rfStatus.spoofingDetected == false && m_rfStatus.jammingDetected == false) {
                m_rfStatus.detail.clear();
            }
            if (m_onRfStatus) {
                m_onRfStatus(m_rfStatus);
            }
        }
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
    m_rfStatus = GnssRfStatus{};
}

namespace GnssCmd {

namespace {

//================================================================================
void putU32(std::vector<std::uint8_t>& buf, std::size_t offset, std::uint32_t value) {
    buf[offset] = static_cast<std::uint8_t>(value & 0xFF);
    buf[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    buf[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    buf[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

}  // namespace

//================================================================================
std::vector<std::vector<std::uint8_t>> probeCommands() {
    return {
        ubxFrame(0x0A, 0x04, {}),               // UBX-MON-VER poll (u-blox)
        asciiCommand("\r\n\r\n"),               // Septentrio CLI prompt (USB1> / COM1>)
        asciiCommand("LOG VERSIONA ONCE\r\n"),  // NovAtel #VERSIONA
    };
}

//================================================================================
std::vector<std::vector<std::uint8_t>> enableFixCommands(GnssProtocol protocol,
                                                         const std::string& septentrioPort,
                                                         int sbfStream) {
    switch (protocol) {
        case GnssProtocol::Ubx:
            return {
                ubxCfgMsg(0x01, 0x07, 1),  // UBX-NAV-PVT @ 1 Hz
                ubxCfgMsg(0x01, 0x35, 1),  // UBX-NAV-SAT @ 1 Hz (total satellites in view)
                ubxCfgMsg(0x01, 0x03, 1),  // UBX-NAV-STATUS @ 1 Hz (spoofing detector)
                ubxCfgMsg(0x0A, 0x09, 1),  // UBX-MON-HW @ 1 Hz (jamming detector)
            };
        case GnssProtocol::NovatelBinary:
            return {
                asciiCommand("LOG BESTPOSB ONTIME 1\r\n"),
                asciiCommand("LOG RXSTATUSB ONTIME 1\r\n"),
            };
        case GnssProtocol::Sbf: {
            const std::string port = septentrioPort.empty() ? "USB1" : septentrioPort;
            // "+SBF" adds to the port's output types, so RTCM/NMEA already configured keeps flowing.
            return {
                asciiCommand("setDataInOut," + port + ",,+SBF\r\n"),
                asciiCommand("setSBFOutput,Stream" + std::to_string(sbfStream) + "," + port +
                             ",PVTGeodetic+DOP+RFStatus+SatVisibility,sec1\r\n"),
            };
        }
        default:
            return {};
    }
}

//================================================================================
std::vector<std::vector<std::uint8_t>> forceEnableFixCommands(GnssProtocol protocol,
                                                              const std::string& septentrioPort) {
    return enableFixCommands(protocol, septentrioPort);
}

//================================================================================
std::vector<std::vector<std::uint8_t>> switchToRoverCommands(GnssProtocol protocol) {
    switch (protocol) {
        case GnssProtocol::Sbf:
            return {asciiCommand("setPVTMode,Rover,all\r\n")};
        case GnssProtocol::NovatelBinary:
            return {asciiCommand("FIX NONE\r\n")};
        case GnssProtocol::Ubx:
            return {ubxCfgTmode3Disable()};
        default:
            return {};
    }
}

//================================================================================
// Every rover needs the base position (1005 or 1006) and one observation type per constellation.
// MSM4 is what u-blox, NovAtel and Septentrio rovers all accept; it must not be mixed with MSM7 or
// the legacy 1004/1012. GLONASS fixing needs 1230, and some rovers use 1033 for it.
std::vector<std::vector<std::uint8_t>> baseStationCommands(GnssProtocol protocol,
                                                           const BaseStationSettings& settings) {
    if (std::isfinite(settings.latDeg) == false || std::abs(settings.latDeg) > 90.0 ||
        std::isfinite(settings.lonDeg) == false || std::abs(settings.lonDeg) > 180.0 ||
        std::isfinite(settings.ellipsoidalHeightM) == false || std::abs(settings.ellipsoidalHeightM) > 20000.0 ||
        std::isfinite(settings.accuracyM) == false || settings.accuracyM < 0.0 || settings.accuracyM > 1000.0) {
        return {};
    }
    const bool rtcm = settings.corrections == RtkCorrections::Rtcm3;
    const bool native = settings.corrections == RtkCorrections::NovatelNative;
    const std::string& port = settings.port;
    static const std::regex kPort("(COM|USB)[1-4]");
    if (protocol != GnssProtocol::Ubx && (rtcm || native) && std::regex_match(port, kPort) == false) {
        return {};
    }

    std::vector<std::vector<std::uint8_t>> cmds;
    switch (protocol) {
        case GnssProtocol::Ubx: {
            if (native) {
                return {};
            }
            // UBX-CFG-TMODE3: coarse parts in 1e-7 deg and cm, the rest in 1e-9 deg and 0.1 mm.
            const long long lat = std::llround(settings.latDeg * 1e9);
            const long long lon = std::llround(settings.lonDeg * 1e9);
            const long long height = std::llround(settings.ellipsoidalHeightM * 1e4);
            std::vector<std::uint8_t> payload(40, 0);
            payload[2] = 2;  // fixed mode
            payload[3] = 1;  // position is lat/lon/alt
            putU32(payload, 4, static_cast<std::uint32_t>(static_cast<std::int32_t>(lat / 100)));
            putU32(payload, 8, static_cast<std::uint32_t>(static_cast<std::int32_t>(lon / 100)));
            putU32(payload, 12, static_cast<std::uint32_t>(static_cast<std::int32_t>(height / 100)));
            payload[16] = static_cast<std::uint8_t>(static_cast<std::int8_t>(lat % 100));
            payload[17] = static_cast<std::uint8_t>(static_cast<std::int8_t>(lon % 100));
            payload[18] = static_cast<std::uint8_t>(static_cast<std::int8_t>(height % 100));
            putU32(payload, 20, static_cast<std::uint32_t>(std::llround(settings.accuracyM * 1e4)));
            cmds.push_back(ubxFrame(0x06, 0x71, payload));
            if (rtcm) {
                // Off: MSM7 1077/1087/1097/1127 and moving-base 4072.0/4072.1.
                for (const std::uint8_t id : {0x4D, 0x57, 0x61, 0x7F, 0xFE, 0xFD}) {
                    cmds.push_back(ubxCfgMsg(0xF5, id, 0));
                }
                // On: 1005, 1074, 1084, 1094, 1124, 1230. u-blox cannot output 1033.
                for (const std::uint8_t id : {0x05, 0x4A, 0x54, 0x5E, 0x7C, 0xE6}) {
                    cmds.push_back(ubxCfgMsg(0xF5, id, 1));
                }
            }
            return cmds;
        }
        case GnssProtocol::NovatelBinary: {
            // FIX POSITION takes the height above the receiver's own geoid setting.
            if (settings.undulationM.has_value() == false || std::isfinite(*settings.undulationM) == false) {
                return {};
            }
            std::ostringstream fix;
            fix << std::fixed << std::setprecision(10) << "FIX POSITION " << settings.latDeg << " "
                << settings.lonDeg << " " << std::setprecision(4)
                << settings.ellipsoidalHeightM - *settings.undulationM << "\r\n";
            cmds.push_back(asciiCommand(fix.str()));
            if (rtcm) {
                // NovAtel's documented MSM4 base set. The port still accepts NovAtel commands.
                cmds.push_back(asciiCommand("UNLOGALL " + port + "\r\n"));
                cmds.push_back(asciiCommand("INTERFACEMODE " + port + " NOVATEL RTCMV3 OFF\r\n"));
                for (const char* log : {"RTCM1006 ONTIME 10", "RTCM1008 ONTIME 10 2", "RTCM1033 ONTIME 10 4",
                                        "RTCM1230 ONTIME 1", "RTCM1074 ONTIME 1", "RTCM1084 ONTIME 1",
                                        "RTCM1094 ONTIME 1", "RTCM1114 ONTIME 1", "RTCM1124 ONTIME 1"}) {
                    cmds.push_back(asciiCommand("LOG " + port + " " + log + "\r\n"));
                }
            } else if (native) {
                cmds.push_back(asciiCommand("INTERFACEMODE " + port + " NOVATEL NOVATEL ON\r\n"));
                cmds.push_back(asciiCommand("LOG " + port + " NOVATELXOBS ONTIME 1\r\n"));
            }
            return cmds;
        }
        case GnssProtocol::Sbf: {
            if (native) {
                return {};
            }
            std::ostringstream pos;
            pos << std::fixed << std::setprecision(9) << "setStaticPosGeodetic,Geodetic1," << settings.latDeg << ","
                << settings.lonDeg << "," << std::setprecision(4) << settings.ellipsoidalHeightM << "\r\n";
            cmds.push_back(asciiCommand(pos.str()));
            cmds.push_back(asciiCommand("setPVTMode,Static,,Geodetic1\r\n"));
            if (rtcm) {
                cmds.push_back(asciiCommand("setRTCMv3Output," + port +
                                            ",RTCM1006+RTCM1008+RTCM1033+RTCM1230+MSM4\r\n"));
                cmds.push_back(asciiCommand("setDataInOut," + port + ",,+RTCMv3\r\n"));
            }
            return cmds;
        }
        default:
            return {};
    }
}

//================================================================================
std::optional<int> chooseSbfStream(const std::string& reply, const std::string& port) {
    static const std::regex kLine(R"(SBFOutput, Stream(\d+), (\w+), ([\w+]+), (\w+))");
    static const std::set<std::string> kOurs{"PVTGeodetic", "DOP", "RFStatus", "SatVisibility"};
    std::optional<int> unused;
    for (std::sregex_iterator it(reply.begin(), reply.end(), kLine), end; it != end; ++it) {
        const int stream = std::atoi((*it)[1].str().c_str());
        if (stream < 1 || stream > 9) {
            continue;
        }
        std::set<std::string> messages;
        std::istringstream list((*it)[3].str());
        for (std::string m; std::getline(list, m, '+');) messages.insert(m);
        if ((*it)[2] == port && messages == kOurs) {
            return stream;
        }
        if (unused.has_value() == false && (*it)[2] == "none" && (*it)[3] == "none") {
            unused = stream;
        }
    }
    return unused;
}

//================================================================================
std::vector<std::vector<std::uint8_t>> timeAndPositionSeedCommands(
        GnssProtocol protocol, int year, int month, int day, int hour, int minute, int second,
        double latDeg, double lonDeg, double altMeters) {
    switch (protocol) {
        case GnssProtocol::Ubx: {
            // UBX-MGA-INI-TIME_UTC (0x13 0x40, type 0x10)
            std::vector<std::uint8_t> timePayload(24, 0);
            timePayload[0] = 0x10;
            timePayload[1] = 0x00;
            timePayload[2] = 0x00;
            timePayload[3] = 0x80;  // unknown leap seconds
            timePayload[4] = static_cast<std::uint8_t>(year & 0xFF);
            timePayload[5] = static_cast<std::uint8_t>((year >> 8) & 0xFF);
            timePayload[6] = static_cast<std::uint8_t>(month);
            timePayload[7] = static_cast<std::uint8_t>(day);
            timePayload[8] = static_cast<std::uint8_t>(hour);
            timePayload[9] = static_cast<std::uint8_t>(minute);
            timePayload[10] = static_cast<std::uint8_t>(second);
            timePayload[16] = 2;  // +/- 2 s accuracy

            // UBX-MGA-INI-POS_LLH (0x13 0x40, type 0x01)
            std::vector<std::uint8_t> posPayload(20, 0);
            posPayload[0] = 0x01;
            const auto putI32 = [](std::vector<std::uint8_t>& buf, std::size_t off, std::int32_t v) {
                putU32(buf, off, static_cast<std::uint32_t>(v));
            };
            putI32(posPayload, 4, static_cast<std::int32_t>(std::llround(latDeg * 1e7)));
            putI32(posPayload, 8, static_cast<std::int32_t>(std::llround(lonDeg * 1e7)));
            putI32(posPayload, 12, static_cast<std::int32_t>(std::llround(altMeters * 100.0)));
            putU32(posPayload, 16, 5000000u);  // 50 km accuracy in cm
            return {ubxFrame(0x13, 0x40, timePayload), ubxFrame(0x13, 0x40, posPayload)};
        }
        case GnssProtocol::NovatelBinary: {
            // Convert UTC calendar date to GPS week & seconds of week (GPS epoch: 1980-01-06 00:00:00, +18s leap).
            const auto daysFromCivil = [](int y, int m, int d) -> std::int64_t {
                y -= (m <= 2);
                const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
                const std::uint64_t yoe = static_cast<std::uint64_t>(y - era * 400);
                const std::uint64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
                const std::uint64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
                return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
            };
            const std::int64_t gpsEpochDays = daysFromCivil(1980, 1, 6);
            const std::int64_t days = daysFromCivil(year, month, day) - gpsEpochDays;
            const std::int64_t totalSec = days * 86400 + hour * 3600 + minute * 60 + second + 18;
            const std::int64_t gpsWeek = totalSec / 604800;
            const std::int64_t sow = totalSec % 604800;

            std::ostringstream timeCmd;
            timeCmd << "SETAPPROXTIME " << gpsWeek << " " << sow << "\r\n";
            std::ostringstream posCmd;
            posCmd << std::fixed << std::setprecision(6)
                   << "SETAPPROXPOS " << latDeg << " " << lonDeg << " " << std::setprecision(2) << altMeters << "\r\n";
            return {asciiCommand(timeCmd.str()), asciiCommand(posCmd.str())};
        }
        case GnssProtocol::Sbf: {
            std::ostringstream posCmd;
            posCmd << std::fixed << std::setprecision(6)
                   << "setInitialPosition,Geodetic," << latDeg << "," << lonDeg << ","
                   << std::setprecision(2) << altMeters << "\r\n";
            return {asciiCommand(posCmd.str())};
        }
        default:
            return {};
    }
}

//================================================================================
std::vector<std::uint8_t> ubxFrame(std::uint8_t msgClass, std::uint8_t msgId,
                                   const std::vector<std::uint8_t>& payload) {
    std::vector<std::uint8_t> frame;
    frame.reserve(payload.size() + 8);
    frame.push_back(0xB5);
    frame.push_back(0x62);
    frame.push_back(msgClass);
    frame.push_back(msgId);
    frame.push_back(static_cast<std::uint8_t>(payload.size() & 0xFF));
    frame.push_back(static_cast<std::uint8_t>((payload.size() >> 8) & 0xFF));
    frame.insert(frame.end(), payload.begin(), payload.end());

    std::uint8_t ckA = 0;
    std::uint8_t ckB = 0;
    for (std::size_t i = 2; i < frame.size(); ++i) {
        ckA = static_cast<std::uint8_t>(ckA + frame[i]);
        ckB = static_cast<std::uint8_t>(ckB + ckA);
    }
    frame.push_back(ckA);
    frame.push_back(ckB);
    return frame;
}

//================================================================================
std::vector<std::uint8_t> ubxCfgMsg(std::uint8_t msgClass, std::uint8_t msgId, std::uint8_t rate) {
    // 8-byte UBX-CFG-MSG: [msgClass, msgId, I2C, UART1, UART2, USB, SPI, reserved]
    return ubxFrame(0x06, 0x01, {msgClass, msgId, 0, rate, rate, rate, 0, 0});
}

//================================================================================
std::vector<std::uint8_t> ubxCfgTmode3SurveyIn(std::uint32_t minDurationSec, double accLimitMeters) {
    std::vector<std::uint8_t> payload(40, 0);
    payload[0] = 0;  // version
    payload[2] = 1;  // mode = Survey-In
    putU32(payload, 24, minDurationSec);
    const double clampedAcc = std::max(0.0, accLimitMeters);
    putU32(payload, 28, static_cast<std::uint32_t>(std::llround(clampedAcc * 10000.0)));  // 0.1 mm units
    return ubxFrame(0x06, 0x71, payload);
}

//================================================================================
std::vector<std::uint8_t> ubxCfgTmode3Disable() {
    std::vector<std::uint8_t> payload(40, 0);
    return ubxFrame(0x06, 0x71, payload);  // mode = 0 (Disabled)
}

//================================================================================
std::vector<std::uint8_t> asciiCommand(const std::string& text) {
    return std::vector<std::uint8_t>(text.begin(), text.end());
}

//================================================================================
std::vector<std::vector<std::uint8_t>> novatelPosAveStart(double durationSeconds, double maxHStdMeters) {
    const double hours = std::clamp(durationSeconds / 3600.0, 0.01, 100.0);
    const double hstd = std::clamp(maxHStdMeters, 0.0, 100.0);
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(4) << "POSAVE ON " << hours << " " << hstd << "\r\n";
    return {
        asciiCommand(oss.str()),
        asciiCommand("LOG AVEPOSA ONCHANGED\r\n"),
    };
}

//================================================================================
std::vector<std::vector<std::uint8_t>> novatelPosAveStop(bool keepStatic) {
    std::vector<std::vector<std::uint8_t>> cmds;
    cmds.push_back(asciiCommand("UNLOG AVEPOSA\r\n"));
    cmds.push_back(asciiCommand("POSAVE OFF\r\n"));
    if (keepStatic == false) {
        cmds.push_back(asciiCommand("FIX NONE\r\n"));
    }
    return cmds;
}

//================================================================================
std::vector<std::vector<std::uint8_t>> ppkStartCommands(GnssProtocol protocol,
                                                        const std::string& septentrioPort) {
    switch (protocol) {
        case GnssProtocol::Ubx:
            return {
                ubxCfgMsg(0x02, 0x15, 1),  // UBX-RXM-RAWX @ 1 Hz
                ubxCfgMsg(0x02, 0x13, 1),  // UBX-RXM-SFRBX @ 1 Hz
            };
        case GnssProtocol::NovatelBinary:
            return {
                asciiCommand("LOG RANGECMPB ONTIME 1\r\n"),
                asciiCommand("LOG RAWEPHEMB ONNEW\r\n"),
                asciiCommand("LOG GLOEPHEMERISB ONNEW\r\n"),
                asciiCommand("LOG GALFNAVEPHEMERISB ONNEW\r\n"),
                asciiCommand("LOG GALINAVEPHEMERISB ONNEW\r\n"),
                asciiCommand("LOG BDSEPHEMERISB ONNEW\r\n"),
                asciiCommand("LOG IONUTCB ONCHANGED\r\n"),
            };
        case GnssProtocol::Sbf: {
            const std::string port = septentrioPort.empty() ? "USB1" : septentrioPort;
            return {
                asciiCommand("SSSSSSSSSS\r"),
                asciiCommand("setDataInOut," + port + ",,+SBF\r"),
                asciiCommand("setSBFOutput,Stream10," + port + ",rinex,sec1\r"),
                asciiCommand("exeSBFOnce," + port + ",GPS+GLO+GAL+BDS\r"),
            };
        }
        default:
            return {};
    }
}

//================================================================================
std::vector<std::vector<std::uint8_t>> ppkStopCommands(GnssProtocol protocol,
                                                       const std::string& septentrioPort) {
    switch (protocol) {
        case GnssProtocol::Ubx:
            return {
                ubxCfgMsg(0x02, 0x15, 0),
                ubxCfgMsg(0x02, 0x13, 0),
            };
        case GnssProtocol::NovatelBinary:
            return {
                asciiCommand("UNLOG RANGECMPB\r\n"),
                asciiCommand("UNLOG RAWEPHEMB\r\n"),
                asciiCommand("UNLOG GLOEPHEMERISB\r\n"),
                asciiCommand("UNLOG GALFNAVEPHEMERISB\r\n"),
                asciiCommand("UNLOG GALINAVEPHEMERISB\r\n"),
                asciiCommand("UNLOG BDSEPHEMERISB\r\n"),
                asciiCommand("UNLOG IONUTCB\r\n"),
            };
        case GnssProtocol::Sbf: {
            const std::string port = septentrioPort.empty() ? "USB1" : septentrioPort;
            return {
                asciiCommand("setSBFOutput,Stream10," + port + ",none\r"),
            };
        }
        default:
            return {};
    }
}

//================================================================================
std::string ppkFileExtension(GnssProtocol protocol) {
    switch (protocol) {
        case GnssProtocol::Ubx: return "ubx";
        case GnssProtocol::NovatelBinary: return "gps";
        case GnssProtocol::Sbf: return "sbf";
        default: return "bin";
    }
}

//================================================================================
bool isRawObservation(GnssProtocol protocol, const std::uint8_t* data, std::size_t size) {
    switch (protocol) {
        case GnssProtocol::Ubx:
            // UBX-RXM-RAWX, numMeas at payload offset 11.
            return size > 17 && data[2] == 0x02 && data[3] == 0x15 && data[17] > 0;
        case GnssProtocol::NovatelBinary: {
            // RANGE (43) or RANGECMP (140), observation count at the start of the body.
            if (size < 6) {
                return false;
            }
            const std::uint16_t id = readU16(data + 4);
            const std::size_t body = data[3];
            return (id == 43 || id == 140) && size >= body + 4 && readU16(data + body) > 0;
        }
        case GnssProtocol::Sbf:
            // MeasEpoch (4027), N1 at offset 14.
            return size > 14 && (readU16(data + 4) & 0x1FFF) == 4027 && data[14] > 0;
        default:
            return false;
    }
}

}  // namespace GnssCmd
