#include "double/Curve.h"

#include <algorithm>

namespace dbl
{
void Curve::reserve(int maxPoints)
{
    maxPoints_ = static_cast<size_t>(std::max(2, maxPoints));
    points_.reserve(maxPoints_);
}

void Curve::clear(double initialValue)
{
    points_.clear();
    initial_ = initialValue;
}

double Curve::eval(double u) const noexcept
{
    if (points_.empty())
        return initial_;
    if (u <= points_.front().u)
        return points_.front().v;
    if (u >= points_.back().u)
        return points_.back().v;

    const auto next = std::upper_bound(points_.begin(), points_.end(), u, [](double x, const Point& p) { return x < p.u; });
    const Point& b = *next;
    const Point& a = *(next - 1);
    return a.v + (b.v - a.v) * ((u - a.u) / (b.u - a.u));
}

void Curve::truncateFrom(double u) noexcept
{
    while (!points_.empty() && points_.back().u >= u)
        points_.pop_back();
}

void Curve::add(double u, double v) noexcept
{
    while (!points_.empty() && points_.back().u > u)
        points_.pop_back();
    if (!points_.empty() && points_.back().u == u)
    {
        points_.back().v = v;
        return;
    }
    if (maxPoints_ > 0 && points_.size() >= maxPoints_)
        points_.erase(points_.begin());
    points_.push_back({ u, v });
}

void Curve::discardBefore(double u) noexcept
{
    // keep the last point at or before u, it anchors the segment containing u
    const auto firstAfter = std::upper_bound(points_.begin(), points_.end(), u, [](double x, const Point& p) { return x < p.u; });
    if (firstAfter - points_.begin() > 1)
        points_.erase(points_.begin(), firstAfter - 1);
}

int Curve::size() const noexcept
{
    return static_cast<int>(points_.size());
}
} // namespace dbl
