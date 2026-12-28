#include <catch2/catch_test_macros.hpp>
#include <Poseidon/AI/QuickCommandWheel.hpp>

using namespace Poseidon::QuickCommand;

TEST_CASE("Quick command: the wheel's slots go clockwise from the top", "[quickcommand]")
{
    CHECK(SlotAt(0, 0) == -1);
    CHECK(SlotAt(0.1f, -0.1f) == -1);
    CHECK(SlotAt(0, -1) == 0);
    CHECK(SlotAt(0.7f, -0.7f) == 1);
    CHECK(SlotAt(1, 0) == 2);
    CHECK(SlotAt(0, 1) == 4);
    CHECK(SlotAt(-1, 0) == 6);
    CHECK(SlotAt(-0.7f, -0.7f) == 7);
    // either side of straight up
    CHECK(SlotAt(-0.1f, -1) == 0);
    CHECK(SlotAt(0.1f, -1) == 0);
}

TEST_CASE("Quick command: the pointer stays on the wheel and turns back at once", "[quickcommand]")
{
    float x = 0, y = 0;
    Push(x, y, 5, 0);
    CHECK(SlotAt(x, y) == 2);
    Push(x, y, -2, 0);
    CHECK(SlotAt(x, y) == 6);
}

TEST_CASE("Quick command: the marker is on what is within a few degrees of it", "[quickcommand]")
{
    CHECK(UnderMarker(1));
    CHECK(UnderMarker(std::cos(3 * 3.14159f / 180)));
    CHECK_FALSE(UnderMarker(std::cos(6 * 3.14159f / 180)));
    CHECK_FALSE(UnderMarker(-1));
}
