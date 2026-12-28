#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/AI/StoppageChance.hpp>

using namespace Poseidon::StoppageChance;
using Catch::Approx;

namespace
{
// `rounds` fired without a pause at `rpm`, as EntityAI::FireWeapon wears a gun by each
struct Fired
{
    float fouling = 0, heat = 0;
    void Fire(int rounds, float rpm, float heatRate, float foulRate, float gas = 0, Suppressor sd = {1, 1},
              int burst = 0, float pause = 0)
    {
        for (int i = 0; i < rounds; i++)
        {
            fouling += sd.foul * FoulPerRound(heat, foulRate);
            heat = std::min(1.0f, heat + sd.heat * HeatPerRound(8, heatRate, gas));
            const float rate = gas > 0 ? HeatSlowed(heat) * FoulSlowed(fouling, gas) : 1.0f;
            heat = Cooled(heat, 60 / (rpm * rate) + (burst > 0 && i % burst == burst - 1 ? pause : 0));
        }
    }
};
constexpr float Adverse = 1000.0f / 750;
} // namespace

TEST_CASE("stoppage chance: a clean, cool weapon fired slowly stops once in its rounds", "[stoppage]")
{
    CHECK(PerShot(3000, 1, 0, 0, 1, 1) == Approx(1.0f / 3000));
    CHECK(PerShot(0, 1, 0, 0, 1, 1) == 0);                      // (no figure: never)
    CHECK(PerShot(3000, 3, 0, 0, 1, 1) == Approx(3.0f / 3000)); // a burst: each round's chance
}

TEST_CASE("stoppage chance: fouling, heat, rate and the campaign wear it down", "[stoppage]")
{
    CHECK(Wear(FoulRounds, 0, 1) == Approx(2));
    CHECK(Wear(0, 1, 1) == Approx(1 + HeatRise));
    CHECK(Wear(0, 2, 1) == Approx(1 + HeatRise)); // (hotter still: cooking off, not stopping more)
    CHECK(Wear(0, 0, 0.1f) == Approx(RapidRise));
    CHECK(PerShot(1000, 1, 0, 0, 1, 2) == Approx(2.0f / 1000));
    CHECK(PerShot(1, 10, 10000, 1, 0, 5) == 0.5f); // (never more than even)
}

TEST_CASE("stoppage chance: sustained fire fouls a gun more than bursts of as many rounds", "[stoppage]")
{
    Fired sustained, bursts;
    sustained.Fire(200, 750, 0.75f, 0.8f, 1);
    bursts.Fire(200, 750, 0.75f, 0.8f, 1, {1, 1}, 5, 4);
    CHECK(sustained.fouling > bursts.fouling * 1.1f);
}

TEST_CASE("stoppage chance: the M249's fouling shows in its second box", "[stoppage]")
{
    Fired gun;
    CHECK(FoulSlowed(0, 1) == 1);
    gun.Fire(200, 750, 0.75f, 0.8f, 1);
    CHECK(FoulSlowed(gun.fouling, 1) > 0.97f);
    gun.Fire(200, 750, 0.75f, 0.8f, 1);
    CHECK(FoulSlowed(gun.fouling, 1) < 0.93f);
    CHECK(FoulSlowed(gun.fouling, 1) > 0.88f);
}

TEST_CASE("stoppage chance: the M249 hot through at about half its rate", "[stoppage]")
{
    // (the owner 12-28: as it was, 750 a minute at about 650 cool and 400 hot)
    CHECK(750 * HeatSlowed(0) == Approx(651).margin(2));
    CHECK(750 * HeatSlowed(1) == Approx(401).margin(2));
    CHECK(HeatSlowed(1, 2) < HeatSlowed(1));
}

TEST_CASE("stoppage chance: adverse gas batters a clean gun and carries a fouled one", "[stoppage]")
{
    CHECK(GasFactor(0, 1) == Approx(1));
    CHECK(GasFactor(0, Adverse) > 1.5f);
    CHECK(GasFactor(1000, Adverse) < GasFactor(1000, 1) / 2);
    // (still at two thirds of its clean rate for nearly twice the rounds)
    CHECK(FoulSlowed(990, 1) == Approx(0.667f).margin(0.01f));
    CHECK(Adverse * FoulSlowed(1820, Adverse) > 0.667f);
    // hotter sooner: by the round, and by the minute more
    CHECK(HeatPerRound(8, 1, Adverse) > HeatPerRound(8, 1, 1));
    CHECK(HeatPerRound(8, 1, 1) == Approx(HeatPerRound(8, 1)));
}

TEST_CASE("stoppage chance: a barrel cools to half in about 40 s", "[stoppage]")
{
    CHECK(Cooled(1, 0) == 1);
    CHECK(Cooled(1, 42) == Approx(0.5f).margin(0.01f));
}

TEST_CASE("stoppage chance: a suppressor on full-power rounds fouls and heats a weapon", "[stoppage]")
{
    const Suppressor none = SuppressorWear(false, 900), full = SuppressorWear(true, 900),
                     subsonic = SuppressorWear(true, 310);
    CHECK(none.heat == 1);
    CHECK(none.foul == 1);
    CHECK(full.heat > 1.5f);
    CHECK(full.foul >= 2);
    CHECK(subsonic.foul == 1); // (the AKM on subsonic rounds as reliable as ever)
    CHECK(subsonic.heat > 1);
    CHECK(subsonic.heat < full.heat);
}
