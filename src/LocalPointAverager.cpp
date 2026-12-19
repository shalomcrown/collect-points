#include "LocalPointAverager.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

//================================================================================
LocalPointAverager::LocalPointAverager(const LocalAveragerConfig& config)
    : m_config(config) {}

//================================================================================
void LocalPointAverager::addFix(double latDeg, double lonDeg, double altMeters, double elapsedSeconds) {
    const bool finiteAlt = std::isfinite(altMeters);
    if (finiteAlt) {
        m_hasAltitude = true;
    }
    const EcefCoord p = Geo::geodeticToEcef(latDeg, lonDeg, finiteAlt ? altMeters : 0.0);
    if (m_samples.empty()) {
        m_firstElapsed = elapsedSeconds;
    }
    m_samples.push_back(p);
    m_sum.x += p.x;
    m_sum.y += p.y;
    m_sum.z += p.z;
    m_lastElapsed = elapsedSeconds;
}

//================================================================================
GeoCoord LocalPointAverager::meanGeodetic() const {
    if (m_samples.empty()) {
        return GeoCoord{};
    }
    const double n = static_cast<double>(m_samples.size());
    GeoCoord g = Geo::ecefToGeodetic(m_sum.x / n, m_sum.y / n, m_sum.z / n);
    if (!m_hasAltitude) {
        g.alt = std::numeric_limits<double>::quiet_NaN();
    }
    return g;
}

//================================================================================
bool LocalPointAverager::hasStabilityWindow() const {
    if (m_samples.size() < 2) {
        return false;
    }
    const double window = std::max(1.0, m_config.stabilityWindowSeconds);
    return (m_lastElapsed - m_firstElapsed) >= window * 0.95;
}

//================================================================================
bool LocalPointAverager::isStationaryJump(double latDeg, double lonDeg, double altMeters,
                                          double maxHorizontalJumpM, double maxVerticalJumpM) const {
    if (m_samples.size() < 5) {
        return false;
    }
    const GeoCoord mean = meanGeodetic();
    if (!mean.valid) {
        return false;
    }
    const double n = static_cast<double>(m_samples.size());
    const EcefCoord meanEcef{m_sum.x / n, m_sum.y / n, m_sum.z / n};
    const bool finiteAlt = std::isfinite(altMeters);
    const EcefCoord p = Geo::geodeticToEcef(latDeg, lonDeg, finiteAlt ? altMeters : (std::isfinite(mean.alt) ? mean.alt : 0.0));
    const double dx = p.x - meanEcef.x;
    const double dy = p.y - meanEcef.y;
    const double dz = p.z - meanEcef.z;

    const double lat = mean.lat * std::numbers::pi / 180.0;
    const double lon = mean.lon * std::numbers::pi / 180.0;
    const double sinLat = std::sin(lat), cosLat = std::cos(lat);
    const double sinLon = std::sin(lon), cosLon = std::cos(lon);
    const double east = -sinLon * dx + cosLon * dy;
    const double north = -sinLat * cosLon * dx - sinLat * sinLon * dy + cosLat * dz;
    const double up = cosLat * cosLon * dx + cosLat * sinLon * dy + sinLat * dz;

    if (std::hypot(east, north) > maxHorizontalJumpM) {
        return true;
    }
    if (m_hasAltitude && finiteAlt && std::abs(up) > maxVerticalJumpM) {
        return true;
    }
    return false;
}

//================================================================================
std::optional<double> LocalPointAverager::horizontalStdM() const {
    if (m_samples.size() < 2) {
        return std::nullopt;
    }
    const double n = static_cast<double>(m_samples.size());
    const EcefCoord mean{m_sum.x / n, m_sum.y / n, m_sum.z / n};
    const GeoCoord g = Geo::ecefToGeodetic(mean.x, mean.y, mean.z);
    const double lat = g.lat * std::numbers::pi / 180.0;
    const double lon = g.lon * std::numbers::pi / 180.0;
    const double sinLat = std::sin(lat), cosLat = std::cos(lat);
    const double sinLon = std::sin(lon), cosLon = std::cos(lon);

    double sumSq = 0.0;
    for (const EcefCoord& s : m_samples) {
        const double dx = s.x - mean.x;
        const double dy = s.y - mean.y;
        const double dz = s.z - mean.z;
        const double east = -sinLon * dx + cosLon * dy;
        const double north = -sinLat * cosLon * dx - sinLat * sinLon * dy + cosLat * dz;
        sumSq += east * east + north * north;
    }
    return std::sqrt(sumSq / (n - 1.0));
}

//================================================================================
std::optional<double> LocalPointAverager::verticalStdM() const {
    if (!m_hasAltitude || m_samples.size() < 2) {
        return std::nullopt;
    }
    const double n = static_cast<double>(m_samples.size());
    const EcefCoord mean{m_sum.x / n, m_sum.y / n, m_sum.z / n};
    const GeoCoord g = Geo::ecefToGeodetic(mean.x, mean.y, mean.z);
    const double lat = g.lat * std::numbers::pi / 180.0;
    const double lon = g.lon * std::numbers::pi / 180.0;
    const double sinLat = std::sin(lat), cosLat = std::cos(lat);
    const double sinLon = std::sin(lon), cosLon = std::cos(lon);

    double sumSq = 0.0;
    for (const EcefCoord& s : m_samples) {
        const double dx = s.x - mean.x;
        const double dy = s.y - mean.y;
        const double dz = s.z - mean.z;
        const double up = cosLat * cosLon * dx + cosLat * sinLon * dy + sinLat * dz;
        sumSq += up * up;
    }
    return std::sqrt(sumSq / (n - 1.0));
}

//================================================================================
bool LocalPointAverager::isComplete(double elapsedSeconds) const {
    if (m_samples.empty()) {
        return elapsedSeconds >= m_config.maxDurationSeconds;
    }
    if (elapsedSeconds >= m_config.maxDurationSeconds) {
        return true;
    }
    if (m_config.minDeviationMeters > 0.0 && hasStabilityWindow()) {
        if (const auto hStd = horizontalStdM(); hStd && *hStd <= m_config.minDeviationMeters) {
            return true;
        }
    }
    return false;
}
