#include <Poseidon/World/Entities/Weapons/MagazineGrip.hpp>
#include <Poseidon/World/Entities/Weapons/ReloadPace.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;
using namespace Poseidon;

TEST_CASE("A reload goes as animated until the magazine is in, then straight home", "[weapons]")
{
    using namespace ReloadPace;
    const float speed = 0.2f; // (five seconds)
    const Pace pace{0.60f, 0.91f, 0.42f, 0.22f};
    CHECK(Between(pace, speed, 0, pace.in) == Approx(3.0f));
    CHECK(Between(pace, speed, pace.in, 1) == Approx(0.64f));
    CHECK(Between(pace, speed, 0.8f, 0.7f) == 0);

    // the same in steps of any length as in one, and over at the end of them
    for (const float step : {0.004f, 0.0167f, 0.05f, 0.31f})
    {
        float t = 0, clock = 0;
        while (t < 1)
        {
            const float next = Advance(pace, speed, t, step);
            CHECK(next > t);
            CHECK(Between(pace, speed, t, next) == Approx(step).margin(1e-3));
            t = next;
            clock += step;
        }
        CHECK(clock >= 3.64f - 1e-2f);
        CHECK(clock < 3.64f + step + 1e-2f);
    }

    // one with no pace of its own, as it was; one already quicker, no slower
    CHECK(Advance(Pace{}, speed, 0.3f, 1.0f) == Approx(0.5f));
    CHECK(Between(Pace{}, speed, 0, 1) == Approx(5.0f));
    CHECK(Between(pace, 2.0f, pace.in, 1) == Approx(0.2f));
}

TEST_CASE("A handle on the bolt carrier goes back and home with each shot", "[weapons]")
{
    using namespace MagazineGripping::BoltHandle;
    CHECK(Cycled(-1, 0.1f) == 0);
    CHECK(Cycled(0, 0.1f) == 0);
    CHECK(Cycled(10, 0.1f) == 0);
    for (const float interval : {0.0667f, 0.0909f, 0.1f, 0.5f})
    {
        CHECK(Cycled(ShotBack, interval) == Approx(Travel));
        CHECK(Cycled(ShotHeld, interval) == Approx(Travel));
        CHECK(Cycled(std::min(interval, ShotMost), interval) == 0); // (home before the next)
        // seen at 30 frames a second too
        CHECK(Cycled(1 / 30.0f, interval) > 0.9f * Travel);
    }
}
