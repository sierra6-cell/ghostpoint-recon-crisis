#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Poseidon/World/Entities/Weapons/PistolAim.hpp>

using Catch::Approx;
using Poseidon::Foundation::Vector3;
using namespace Poseidon::PistolAim;

TEST_CASE("PistolAim: held up, it is brought down by its own rise; level or low, not at all", "[weapons]")
{
    REQUIRE(Angle(Vector3(0, 1, 1)) == Approx(0.785398f).margin(1e-4f));
    REQUIRE(Angle(Vector3(1, 0.5f, 0)) == Approx(std::atan2(0.5f, 1.0f)).margin(1e-4f));
    REQUIRE(Angle(Vector3(0, 0, 1)) == 0);
    REQUIRE(Angle(Vector3(0, -1, 1)) == 0);
    // (straight up: no further than the steepest)
    REQUIRE(Angle(Vector3(0, 1, 0)) == Approx(Steepest));
}

TEST_CASE("PistolAim: along its sights or just fired, it comes down, and goes back up after", "[weapons]")
{
    REQUIRE(Aiming(true, -1));
    REQUIRE(Aiming(false, 0.2f));
    REQUIRE_FALSE(Aiming(false, Hold + 0.1f));
    REQUIRE_FALSE(Aiming(false, -1));
    float at = 0;
    at = Step(at, true, Time / 2);
    REQUIRE(at == Approx(0.5f));
    at = Step(at, true, Time);
    REQUIRE(at == 1);
    at = Step(at, false, Time * 2);
    REQUIRE(at == 0);
}
