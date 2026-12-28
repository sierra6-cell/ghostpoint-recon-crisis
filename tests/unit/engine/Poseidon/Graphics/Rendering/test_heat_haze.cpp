#include <catch2/catch_test_macros.hpp>

#include <Poseidon/Graphics/Rendering/Effects/HeatHaze.hpp>
#include <Poseidon/World/Entities/Weapons/BarrelTemperature.hpp>

using Poseidon::HeatHaze::BarrelShimmer;
using Poseidon::HeatHaze::Select;
using Poseidon::HeatHaze::Source;

namespace
{
Source At(float x, float y, float z, float radius, float strength)
{
    Source s;
    s.pos[0] = x, s.pos[1] = y, s.pos[2] = z;
    s.radius = radius;
    s.strength = strength;
    return s;
}
} // namespace

TEST_CASE("Heat haze: a fire's flames close together are one column", "[graphics][heathaze]")
{
    const float cam[3] = {0, 0, 0};
    std::vector<Source> in = {At(10, 0, 0, 1, 0.8f), At(10.3f, 0.2f, 0, 1, 0.6f), At(10, 0.4f, 0.1f, 0.8f, 0.9f)};
    const std::vector<Source> out = Select(in, cam, 16);
    REQUIRE(out.size() == 1);
    CHECK(out[0].radius >= 1.0f);
    CHECK(out[0].strength >= 0.9f);
    CHECK(out[0].strength <= 1.0f);
}

TEST_CASE("Heat haze: apart, far, weak or none are kept apart or dropped", "[graphics][heathaze]")
{
    const float cam[3] = {0, 0, 0};
    std::vector<Source> in = {At(10, 0, 0, 1, 0.8f), At(20, 0, 0, 1, 0.8f), At(1000, 0, 0, 5, 1),
                              At(5, 0, 0, 1, 0.001f), At(6, 0, 0, 0, 1)};
    const std::vector<Source> out = Select(in, cam, 16);
    REQUIRE(out.size() == 2);
    // (the nearer first)
    CHECK(out[0].pos[0] == 10);
}

TEST_CASE("Heat haze: only the ones that matter most, when too many", "[graphics][heathaze]")
{
    const float cam[3] = {0, 0, 0};
    std::vector<Source> in;
    for (int i = 0; i < 20; i++)
    {
        in.push_back(At(10.0f + 10.0f * i, 0, 0, 1, 0.8f));
    }
    const std::vector<Source> out = Select(in, cam, 4);
    REQUIRE(out.size() == 4);
    CHECK(out[3].pos[0] == 40);
}

TEST_CASE("Heat haze: a barrel under a heat shield shimmers less, its muzzle not", "[graphics][heathaze]")
{
    CHECK(BarrelShimmer(0, false, false) == 0);
    CHECK(BarrelShimmer(1.0f, false, false) == 1);
    CHECK(BarrelShimmer(1.0f, true, false) < 0.5f);
    CHECK(BarrelShimmer(1.0f, true, true) == 1);
}

TEST_CASE("Barrel temperature: a machine gun takes longer than a rifle to shimmer", "[graphics][heathaze]")
{
    namespace BT = Poseidon::BarrelTemperature;
    const float air = 15;
    auto roundsToShimmer = [&](float hit, BT::Barrel barrel)
    {
        float t = air;
        for (int n = 1; n < 2000; n++)
        {
            t += BT::PerRound(hit, barrel);
            if (BT::Shimmer(t, air) > 0)
                return n;
        }
        return 2000;
    };
    const int rifle = roundsToShimmer(8, BT::Barrel::Rifle);
    const int mg = roundsToShimmer(11, BT::Barrel::MachineGun);
    CHECK(rifle >= 12);
    CHECK(rifle <= 30);
    CHECK(mg >= 30);
    CHECK(mg > rifle);
    CHECK(roundsToShimmer(500, BT::Barrel::TankGun) <= 7);
}

TEST_CASE("Barrel temperature: cools toward the air, quicker in the rain", "[graphics][heathaze]")
{
    namespace BT = Poseidon::BarrelTemperature;
    const float dry = BT::Cooled(300, 15, 300, BT::CoolingTime(BT::Barrel::MachineGun, 0));
    const float wet = BT::Cooled(300, 15, 300, BT::CoolingTime(BT::Barrel::MachineGun, 1));
    CHECK(dry < 300);
    CHECK(dry > 15);
    CHECK(wet < dry);
    CHECK(BT::Cooled(300, -10, 1e5f, 480) < -9);
    CHECK(BT::Shimmer(15, 15) == 0);
    CHECK(BT::Shimmer(400, 15) == 1);
}

TEST_CASE("Barrel temperature: a rocket launcher's tube shimmers a few seconds after one round", "[graphics][heathaze]")
{
    namespace BT = Poseidon::BarrelTemperature;
    const float tau = BT::CoolingTime(BT::Barrel::Launcher, 0);
    const float hot = 15 + BT::PerRound(300, BT::Barrel::Launcher);
    CHECK(BT::Shimmer(hot, 15) > 0.95f);
    CHECK(BT::Shimmer(BT::Cooled(hot, 15, 2, tau), 15) > 0.3f);
    CHECK(BT::Shimmer(BT::Cooled(hot, 15, 8, tau), 15) == 0);
}

TEST_CASE("Heat haze: a shockwave swells fast then slows, and stays its own sphere", "[graphics][heathaze]")
{
    using Poseidon::HeatHaze::ShockRadius;
    CHECK(ShockRadius(30, 0) == 0);
    CHECK(ShockRadius(30, 1) == 30);
    CHECK(ShockRadius(30, 0.25f) > 30 * 0.4f); // (more than its share of the run early on)
    CHECK(ShockRadius(30, 0.5f) < ShockRadius(30, 0.75f));
    Source fire;
    fire.radius = 3;
    fire.strength = 1;
    Source shock = fire;
    shock.shock = 0.2f;
    shock.radius = 10;
    const float cam[3] = {0, 0, -20};
    const auto out = Select({fire, shock}, cam, 8);
    CHECK(out.size() == 2);
}

TEST_CASE("Heat haze: a far shockwave is kept when hot air that far is not, and goes first", "[graphics][heathaze]")
{
    Source fire;
    fire.radius = 3;
    fire.strength = 1;
    fire.pos[2] = 1500;
    Source shock = fire;
    shock.shock = 0.3f;
    shock.radius = 20;
    const float cam[3] = {0, 0, 0};
    auto out = Select({fire, shock}, cam, 8);
    REQUIRE(out.size() == 1);
    CHECK(out[0].shock >= 0);
    Source nearFire;
    nearFire.radius = 3;
    nearFire.strength = 1;
    nearFire.pos[2] = 10;
    out = Select({nearFire, shock}, cam, 1);
    REQUIRE(out.size() == 1);
    CHECK(out[0].shock >= 0);
}

TEST_CASE("heat haze: a barrel near to cooking its rounds off softens the view a little", "[heathaze]")
{
    using namespace Poseidon::HeatHaze;
    CHECK(CookOffBlur(0) == 0);
    CHECK(CookOffBlur(0.5f) > 0);
    CHECK(CookOffBlur(1) < 0.45f); // (less than over a fire)

    BeginFrame(0);
    const float at[3] = {0, 1, 1}, cam[3] = {0, 1, 0};
    AddFrame(at, 0.11f, 1, 3.5f, CookOffBlur(1));
    const std::vector<Source> spots = Take(cam, 0, 64);
    REQUIRE(spots.size() == 1);
    CHECK(spots[0].blur == CookOffBlur(1));
    BeginFrame(0);
}
