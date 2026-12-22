#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/AI/StoppageChance.hpp>

using namespace Poseidon::StoppageChance;
using Catch::Approx;

TEST_CASE("stoppage chance: a clean, cool weapon fired slowly stops once in its rounds", "[stoppage]")
{
    CHECK(PerShot(3000, 1, 0, 0, 1, 1) == Approx(1.0f / 3000));
    CHECK(PerShot(0, 1, 0, 0, 1, 1) == 0); // (no figure: never)
    CHECK(PerShot(3000, 3, 0, 0, 1, 1) == Approx(3.0f / 3000)); // a burst: each round's chance
}

TEST_CASE("stoppage chance: fouling, heat, rate and the campaign wear it down", "[stoppage]")
{
    CHECK(Wear(static_cast<int>(FoulRounds), 0, 1) == Approx(2));
    CHECK(Wear(0, 1, 1) == Approx(1 + HeatRise));
    CHECK(Wear(0, 0, 0.1f) == Approx(RapidRise));
    CHECK(PerShot(1000, 1, 0, 0, 1, 2) == Approx(2.0f / 1000));
    CHECK(PerShot(1, 10, 10000, 1, 0, 5) == 0.5f); // (never more than even)
}
