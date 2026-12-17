#include "AnalysisHistory.h"

#include "double/DoubleEngine.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr int64_t kCol = dbl::DoubleEngine::kTelemetryColumn;

int64_t floorDiv(int64_t a, int64_t b)
{
    const int64_t q = a / b;
    return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q;
}
} // namespace

AnalysisHistory::AnalysisHistory()
{
    setFormat(48000.0, 19200);
}

void AnalysisHistory::setFormat(double sr, int latency)
{
    if (sr == sampleRate_ && latency == latency_ && ! slots_.empty())
        return;
    sampleRate_ = sr;
    latency_ = latency;
    // the input lane is drawn latency earlier than the output columns that carry it
    const auto capacity = static_cast<size_t>(
        std::max(1.0, std::ceil((kSeconds * sr + static_cast<double>(latency)) / static_cast<double>(kCol))));
    slots_.assign(capacity, dbl::TelemetryColumn {});
    searchColumns_ = static_cast<int64_t>(std::ceil(dbl::Planner::kMaxTimingMs * sr / 1000.0 / kCol)) + 2;
    clear();
}

void AnalysisHistory::clear()
{
    for (auto& s : slots_)
        s.index = kNone;
    latest_ = first_ = kNone;
    segments_.clear();
}

int64_t AnalysisHistory::oldestIndex() const noexcept
{
    return empty() ? kNone : std::max(first_, latest_ - static_cast<int64_t>(slots_.size()) + 1);
}

void AnalysisHistory::add(const UiRecord& r)
{
    const auto capacity = static_cast<int64_t>(slots_.size());
    switch (r.kind)
    {
        case UiRecord::Reset:
            clear();
            break;

        case UiRecord::Column:
        {
            if (! empty() && r.column.index <= latest_)
                clear(); // went back in time without a reset marker
            slots_[static_cast<size_t>(((r.column.index % capacity) + capacity) % capacity)] = r.column;
            if (empty())
                first_ = r.column.index;
            latest_ = r.column.index;

            // keep the last event before the held columns: it tells whether they start in silence
            const int64_t oldest = (latest_ - capacity + 1) * kCol;
            while (segments_.size() >= 2 && segments_[1].pos < oldest)
                segments_.pop_front();
            break;
        }

        case UiRecord::Segment:
        {
            const auto it = std::upper_bound(segments_.begin(), segments_.end(), r.segment.pos,
                                             [](int64_t pos, const dbl::TelemetrySegment& s) { return pos < s.pos; });
            segments_.insert(it, r.segment);
            break;
        }
    }
}

const dbl::TelemetryColumn* AnalysisHistory::column(int64_t index) const
{
    const auto capacity = static_cast<int64_t>(slots_.size());
    if (empty() || index > latest_ || index <= latest_ - capacity)
        return nullptr;
    const auto& slot = slots_[static_cast<size_t>(((index % capacity) + capacity) % capacity)];
    return slot.index == index ? &slot : nullptr;
}

std::vector<int64_t> AnalysisHistory::segmentsBetween(int64_t posFrom, int64_t posTo) const
{
    std::vector<int64_t> out;
    for (const auto& s : segments_)
        if (s.pos >= posFrom && s.pos < posTo)
            out.push_back(s.pos);
    return out;
}

// Column c is read at compensated time t_c = c*256 + 128 - latency, at input position u_c = t_c - shift_c; u is
// increasing in c, so pos lies between two neighbouring columns and t is interpolated between them.
std::optional<double> AnalysisHistory::outputXForInputPos(int64_t pos, Voice voice) const
{
    if (empty())
        return std::nullopt;
    const double samplesPerMs = sampleRate_ / 1000.0;
    const auto timeOf = [&](const dbl::TelemetryColumn& c)
    { return static_cast<double>(c.index * kCol + kCol / 2 - latency_); };
    const auto inputOf = [&](const dbl::TelemetryColumn& c)
    {
        const float shift = voice == Voice::first ? c.shiftMs : c.shift2Ms;
        return timeOf(c) - static_cast<double>(shift) * samplesPerMs;
    };

    const auto p = static_cast<double>(pos);
    const int64_t guess = floorDiv(pos + latency_ - kCol / 2, kCol);
    for (int64_t c = guess - searchColumns_; c <= guess + searchColumns_; ++c)
    {
        const auto* a = column(c);
        if (a == nullptr)
            continue;
        const double ua = inputOf(*a);
        if (ua == p)
            return timeOf(*a); // no neighbour needed for an exact sample
        const auto* b = column(c + 1);
        if (b == nullptr)
            continue;
        const double ub = inputOf(*b);
        // A missing shift (NaN) also makes this pair ineligible for interpolation.
        if (ua <= p && p <= ub && ub > ua)
            return timeOf(*a) + (p - ua) / (ub - ua) * (timeOf(*b) - timeOf(*a));
    }
    return std::nullopt;
}
