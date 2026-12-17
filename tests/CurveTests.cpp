#include <catch2/catch_test_macros.hpp>

#include "double/Curve.h"

TEST_CASE("Curve: eval interpolates, clamps ends, truncate and discard keep values")
{
    dbl::Curve c;
    c.reserve(16);
    c.clear(3.0);
    REQUIRE(c.size() == 0);
    REQUIRE(c.eval(-5.0) == 3.0);
    REQUIRE(c.eval(100.0) == 3.0);

    c.add(10.0, 1.0);
    c.add(20.0, 3.0);
    c.add(40.0, -1.0);
    REQUIRE(c.size() == 3);

    REQUIRE(c.eval(0.0) == 1.0);   // before first point
    REQUIRE(c.eval(10.0) == 1.0);
    REQUIRE(c.eval(15.0) == 2.0);
    REQUIRE(c.eval(20.0) == 3.0);
    REQUIRE(c.eval(30.0) == 1.0);
    REQUIRE(c.eval(40.0) == -1.0);
    REQUIRE(c.eval(1000.0) == -1.0); // after last point

    // equal position replaces the last value
    c.add(40.0, -2.0);
    REQUIRE(c.size() == 3);
    REQUIRE(c.eval(40.0) == -2.0);
    REQUIRE(c.eval(30.0) == 0.5);

    // truncate removes points with pos >= u
    c.truncateFrom(20.0);
    REQUIRE(c.size() == 1);
    REQUIRE(c.eval(30.0) == 1.0);
    c.add(20.0, 5.0);
    c.add(30.0, 7.0);
    c.add(50.0, 11.0);
    REQUIRE(c.size() == 4);

    // discard keeps eval unchanged for u >= 25
    const double before25 = c.eval(25.0), before40 = c.eval(40.0), before60 = c.eval(60.0);
    c.discardBefore(25.0);
    REQUIRE(c.size() == 3);
    REQUIRE(c.eval(25.0) == before25);
    REQUIRE(c.eval(25.0) == 6.0);
    REQUIRE(c.eval(40.0) == before40);
    REQUIRE(c.eval(40.0) == 9.0);
    REQUIRE(c.eval(60.0) == before60);

    // discard past the end keeps the final value
    c.discardBefore(100.0);
    REQUIRE(c.size() == 1);
    REQUIRE(c.eval(100.0) == 11.0);

    c.clear();
    REQUIRE(c.size() == 0);
    REQUIRE(c.eval(1.0) == 0.0);
}

TEST_CASE("Curve: full curve drops oldest points instead of growing")
{
    dbl::Curve c;
    c.reserve(4);
    c.clear();
    for (int i = 0; i < 10; ++i)
        c.add(static_cast<double>(i), static_cast<double>(i * 2));
    REQUIRE(c.size() == 4);
    REQUIRE(c.eval(8.5) == 17.0);
    REQUIRE(c.eval(9.0) == 18.0);
    REQUIRE(c.eval(0.0) == 12.0); // oldest kept point is (6, 12)
}
