#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/AI/StoppageChance.hpp>
#include <Poseidon/World/Entities/Weapons/CookOff.hpp>

using namespace Poseidon::CookOff;
using Catch::Approx;

namespace
{
constexpr float Closed = 1.4f, Open = 2.2f, Frame = 1.0f / 60;

// seconds until a gun left alone goes off, up to `most` (below 0: it did not)
float GoesOffAfter(Gun& gun, float heat, float threshold, bool open, float most)
{
    for (float t = 0; t < most; t += Frame)
    {
        if (gun.Update(heat, threshold, open, true, false, Frame))
        {
            return t;
        }
    }
    return -1;
}
} // namespace

TEST_CASE("cook-off: a round in a hot closed bolt's chamber goes off, sooner the hotter", "[cookoff]")
{
    Gun cool, warm, hot;
    CHECK(GoesOffAfter(cool, Closed - 0.05f, Closed, false, 30) < 0);
    const float at = GoesOffAfter(warm, Closed, Closed, false, 30),
                over = GoesOffAfter(hot, Hottest(Closed), Closed, false, 30);
    CHECK(at == Approx(LongSoak).margin(0.1f));
    CHECK(over == Approx(ShortSoak).margin(0.1f));
    Gun never;
    CHECK(GoesOffAfter(never, 5, 0, false, 30) < 0); // (a weapon that has no threshold)
}

TEST_CASE("cook-off: a closed bolt goes on round by round, until empty, opened or cooled", "[cookoff]")
{
    Gun gun;
    REQUIRE(GoesOffAfter(gun, Hottest(Closed), Closed, false, 5) >= 0);
    gun.Fired(Hottest(Closed), Closed, false);
    CHECK_FALSE(gun.Update(Hottest(Closed), Closed, false, true, false, Frame)); // (not at once)
    CHECK(GoesOffAfter(gun, Hottest(Closed), Closed, false, 5) == Approx(ShortSoak).margin(0.1f));
    CHECK(gun.Update(Hottest(Closed), Closed, false, true, false, Frame)); // (until it can fire)
    gun.Fired(Closed, Closed, false, 1.3f);
    CHECK(GoesOffAfter(gun, Closed * 0.95f, Closed, false, 9) == Approx(LongSoak * 1.3f).margin(0.1f)); // (a little cooler)
    gun.Fired(Closed, Closed, false);
    CHECK_FALSE(gun.Update(Closed * StaysHot * 0.99f, Closed, false, true, false, Frame));

    Gun empty = gun;
    empty.running = true;
    CHECK_FALSE(empty.Update(Hottest(Closed), Closed, false, false, false, Frame));
    CHECK_FALSE(empty.running);
}

TEST_CASE("cook-off: its handle held back a few seconds makes it safe", "[cookoff]")
{
    Gun gun;
    float heat = Hottest(Closed);
    REQUIRE(GoesOffAfter(gun, heat, Closed, false, 5) >= 0);
    float held = 0;
    for (; heat >= Closed; held += Frame)
    {
        CHECK_FALSE(gun.Update(heat, Closed, false, true, true, Frame));
        CHECK(gun.airing);
        heat = Aired(heat, Frame);
    }
    CHECK(held > 1);
    CHECK(held < 3);
    CHECK(GoesOffAfter(gun, heat, Closed, false, 10) < 0);
    CHECK_FALSE(gun.airing);

    // let go too soon, it goes off again
    Gun soon;
    soon.running = true;
    soon.Update(Hottest(Closed), Closed, false, true, true, Frame);
    CHECK(GoesOffAfter(soon, Aired(Hottest(Closed), 0.5f), Closed, false, 5) > 0);
}

TEST_CASE("cook-off: an open bolt never goes off at rest, only fails to stop", "[cookoff]")
{
    Gun gun;
    CHECK(GoesOffAfter(gun, Hottest(Open), Open, true, 30) < 0);
    gun.Fired(Open - 0.1f, Open, true);
    CHECK_FALSE(gun.Update(Open - 0.1f, Open, true, true, false, Frame));
    gun.Fired(Open, Open, true);
    CHECK(gun.Update(Open, Open, true, true, false, Frame));
}

TEST_CASE("cook-off: a closed bolt left alone slows down and stops by itself", "[cookoff]")
{
    using namespace Poseidon::StoppageChance;
    Gun gun;
    float heat = Hottest(Closed), last = 0, first = -1, gap = 0;
    int n = 0;
    for (float t = 0; t < 300; t += Frame)
    {
        heat = Cooled(heat, Frame);
        if (gun.Update(heat, Closed, false, true, false, Frame))
        {
            first = first < 0 ? t : first;
            gap = t - last;
            last = t;
            heat = std::min(Hottest(Closed), heat + HeatPerRound(8, 1.5f));
            gun.Fired(heat, Closed, false);
            n++;
        }
    }
    INFO(n << " rounds, the last after " << last << " s");
    CHECK(n > 5);
    CHECK(n < 60); // (within a belt)
    CHECK(gap > first * 2);
    CHECK(last < 120);
}

TEST_CASE("cook-off: how many rounds without a pause, by weapon", "[cookoff]")
{
    using namespace Poseidon::StoppageChance;
    auto rounds = [](float rpm, float rate, float threshold)
    {
        float heat = 0;
        int n = 0;
        for (; heat < threshold && n < 2000; n++)
        {
            heat = Cooled(heat, 60 / rpm) + HeatPerRound(8, rate);
        }
        return n;
    };
    const int hk21 = rounds(800, 1.5f, Closed), g36 = rounds(750, 1.2f, Closed), m249 = rounds(750, 0.75f, Open);
    CHECK(hk21 > 90); // about one belt
    CHECK(hk21 < 130);
    CHECK(g36 > 100); // (into its second Beta C)
    CHECK(g36 < 200);
    CHECK(m249 > 300);
}

TEST_CASE("cook-off: the warning comes before it", "[cookoff]")
{
    CHECK(Nearness(Closed * 0.7f, Closed, WarnFrom) == 0);
    CHECK(Nearness(Closed * 0.7f, Closed, SmokeFrom) > 0); // the smoke first
    CHECK(Nearness(Closed * 0.95f, Closed, WarnFrom) > 0);
    CHECK(Nearness(Closed, Closed, WarnFrom) == Approx(1));
    CHECK(Nearness(3, 0, WarnFrom) == 0);
}
