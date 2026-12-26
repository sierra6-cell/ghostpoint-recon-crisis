#include <Poseidon/World/Entities/Weapons/BarrelSpin.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using Poseidon::BarrelSpin;

TEST_CASE("A minigun's barrels turn as it fires and stop within a second after", "[weapons][barrels]")
{
    for (const float step : {1 / 120.0f, 1 / 60.0f, 1 / 25.0f})
    {
        BarrelSpin spin;
        for (int i = 0; i < 10; i++)
        {
            spin.Simulate(step);
        }
        CHECK(spin.angle == 0);
        CHECK_FALSE(spin.Turning());

        // a round every 0.02 s or every step, for a second
        for (float t = 0; t < 1; t += step)
        {
            spin.Fire();
            const float was = spin.angle;
            spin.Simulate(step);
            // never so far that six barrels would seem to stand or go backwards
            CHECK(std::remainder(spin.angle - was, BarrelSpin::Turn) >= 0);
            CHECK(std::remainder(spin.angle - was, BarrelSpin::Turn) < 0.52f);
        }
        CHECK(spin.speed == Catch::Approx(BarrelSpin::Full));

        float after = 0, last = spin.speed;
        while (spin.Turning() && after < 3)
        {
            spin.Simulate(step);
            after += step;
            CHECK(spin.speed <= last);
            last = spin.speed;
        }
        CHECK(after > 0.5f);
        CHECK(after <= 1.0f);
        const float stopped = spin.angle;
        spin.Simulate(step);
        CHECK(spin.angle == stopped);
    }
}
