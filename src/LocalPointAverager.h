#pragma once

#include "GeoCoord.h"

#include <optional>
#include <vector>

//================================================================================
struct LocalAveragerConfig {
    double maxDurationSeconds = 120.0;
    double minDeviationMeters = 0.05;
    double stabilityWindowSeconds = 60.0;
};

//================================================================================
// Averages incoming GNSS fixes in WGS84 ECEF on the local PC or phone.
// Stops when maxDurationSeconds elapses or once stabilityWindowSeconds have
// elapsed and the overall horizontal standard deviation is <= minDeviationMeters.
class LocalPointAverager {
public:
    explicit LocalPointAverager(const LocalAveragerConfig& config = {});

    void addFix(double latDeg, double lonDeg, double altMeters, double elapsedSeconds);
    // Drops samples from the last windowSeconds (relative to the latest sample) and returns how many were removed.
    int removeRecentSamples(double windowSeconds);

    //================================================================================
    int sampleCount() const { return static_cast<int>(m_samples.size()); }

    //================================================================================
    double lastElapsedSeconds() const { return m_lastElapsed; }

    GeoCoord meanGeodetic() const;
    bool hasStabilityWindow() const;
    bool isStationaryJump(double latDeg, double lonDeg, double altMeters,
                          double maxHorizontalJumpM = 50.0, double maxVerticalJumpM = 100.0) const;
    std::optional<double> horizontalStdM() const;
    std::optional<double> verticalStdM() const;
    bool isComplete(double elapsedSeconds) const;

private:
    struct Sample {
        EcefCoord ecef;
        double elapsedSeconds = 0.0;
        bool hasAlt = false;
    };

    LocalAveragerConfig m_config;
    std::vector<Sample> m_samples;
    EcefCoord m_sum;
    bool m_hasAltitude = false;
    double m_firstElapsed = 0.0;
    double m_lastElapsed = 0.0;
};
