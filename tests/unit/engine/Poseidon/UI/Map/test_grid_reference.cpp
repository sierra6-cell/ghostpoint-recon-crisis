#include <catch2/catch_test_macros.hpp>
#include <Poseidon/UI/Map/GridReference.hpp>

#include <string>

using namespace Poseidon::GridReference;

static std::string Six(float x, float z)
{
    char buf[7];
    Format6(x, z, buf);
    return buf;
}

static std::string Label(int index, float step)
{
    char buf[4];
    FormatAxisLabel(index, step, buf);
    return buf;
}

TEST_CASE("6-figure reference counts 100 m squares from the south-west corner", "[UI][Map][grid]")
{
    CHECK(Six(0.0f, 0.0f) == "000000");
    CHECK(Six(99.9f, 99.9f) == "000000");
    CHECK(Six(100.0f, 0.0f) == "001000");
    CHECK(Six(3450.0f, 7120.0f) == "034071");
    // Top-right corner of a 12.8 km island.
    CHECK(Six(12799.0f, 12799.0f) == "127127");
}

TEST_CASE("6-figure reference wraps off-map and beyond 100 km", "[UI][Map][grid]")
{
    CHECK(Six(-1.0f, -50.0f) == "999999");
    CHECK(Six(100050.0f, 0.0f) == "000000");
}

TEST_CASE("Axis labels use 3 digits for 100 m lines and 2 for 1 km lines", "[UI][Map][grid]")
{
    CHECK(Label(34, SquareSize) == "034");
    CHECK(Label(3, MajorSize) == "03");
    CHECK(Label(-1, SquareSize) == "999");
    CHECK(Label(-1, MajorSize) == "99");
}

TEST_CASE("Line step drops to 1 km when 100 m squares get too small", "[UI][Map][grid]")
{
    CHECK(LineStep(0.5f, 24.0f) == SquareSize);
    CHECK(LineStep(0.1f, 24.0f) == MajorSize);
}
