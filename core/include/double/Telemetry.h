#pragma once

#include "double/Segmenter.h"

#include <cstdint>
#include <limits>

namespace dbl
{
// One absolute output column c, covering output samples [c*256, c*256+256).
struct TelemetryColumn
{
    int64_t index;
    float inMin, inMax;   // mono input at those positions
    float outMin, outMax; // mono output at those positions (after output gain)
    float shiftMs;        // planner shift at u_c, the input position read at the column centre (u = t - L - shift(u))
    float rate;           // (u(t_end) - u(t_start)) / 256, 1 = unchanged speed, >1 faster
    float cents, gainDb;  // planner pitch/gain at u_c
    float dryMin = 0.f, dryMax = 0.f;       // delayed dry channel mean, before balance and fader
    float voice1Min = 0.f, voice1Max = 0.f; // raw voice channel mean, before pan and fader
    float voice2Min = 0.f, voice2Max = 0.f;
    float shift2Ms = std::numeric_limits<float>::quiet_NaN(); // second planner shift at its own column-centre input
};

// Input position of an Onset/SilenceStart/SilenceEnd event.
struct TelemetrySegment
{
    int64_t pos;
    EventType type;
};
} // namespace dbl
