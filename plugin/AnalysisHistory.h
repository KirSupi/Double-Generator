#pragma once

#include "double/Telemetry.h"

#include <cstdint>
#include <deque>
#include <limits>
#include <optional>
#include <vector>

// Telemetry passed from the audio thread to the editor.
struct UiRecord
{
    enum Kind : uint8_t { Column, Segment, Reset } kind = Column;
    dbl::TelemetryColumn column {};
    dbl::TelemetrySegment segment {};
};

// The last kSeconds + latency of telemetry columns and segment events, for the analysis display (UI thread only).
class AnalysisHistory
{
public:
    static constexpr double kSeconds = 8.0;
    static constexpr int64_t kNone = std::numeric_limits<int64_t>::min();

    AnalysisHistory();

    void setFormat(double sr, int latency); // clears when the format changes
    void add(const UiRecord&);
    void clear();

    double sampleRate() const noexcept { return sampleRate_; }
    int latency() const noexcept { return latency_; }
    bool empty() const noexcept { return latest_ == kNone; }
    int64_t latestIndex() const noexcept { return latest_; } // kNone if empty
    int64_t oldestIndex() const noexcept; // first column of the held range, kNone if empty
    int capacity() const noexcept { return static_cast<int>(slots_.size()); }
    const dbl::TelemetryColumn* column(int64_t index) const; // nullptr if not held

    std::vector<int64_t> segmentsBetween(int64_t posFrom, int64_t posTo) const; // event positions in [from, to)
    // Events in position order; the first one may lie before the held columns (it gives the state at the start).
    const std::deque<dbl::TelemetrySegment>& segments() const noexcept { return segments_; }

    enum class Voice { first, second };
    // Compensated output time (output time - latency) at which this double reads input position pos.
    // Empty if the surrounding column data for that voice is unavailable.
    std::optional<double> outputXForInputPos(int64_t pos, Voice voice = Voice::first) const;

private:
    double sampleRate_ = 0.0;
    int latency_ = 0;
    int64_t searchColumns_ = 0; // columns the largest shift can span

    std::vector<dbl::TelemetryColumn> slots_; // index % capacity, index kNone = empty
    int64_t latest_ = kNone;
    int64_t first_ = kNone; // first column added since clear()
    std::deque<dbl::TelemetrySegment> segments_;
};
