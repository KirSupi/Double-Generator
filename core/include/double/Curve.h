#pragma once

#include <cstddef>
#include <vector>

namespace dbl
{
// Piecewise-linear v(u). No allocation after reserve(); when full, the oldest points are dropped.
class Curve
{
public:
    void reserve(int maxPoints);
    void clear(double initialValue = 0.0);

    double eval(double u) const noexcept;  // before first point -> first value; after last -> last value; empty -> initialValue
    void truncateFrom(double u) noexcept;  // removes points with pos >= u
    void add(double u, double v) noexcept; // u must be >= last point pos; equal pos replaces the last value
    void discardBefore(double u) noexcept; // drop points no longer needed, keeping eval() unchanged for >= u
    int size() const noexcept;

private:
    struct Point
    {
        double u;
        double v;
    };

    std::vector<Point> points_;
    size_t maxPoints_ = 0; // 0: unbounded (reserve() not called)
    double initial_ = 0.0;
};
} // namespace dbl
