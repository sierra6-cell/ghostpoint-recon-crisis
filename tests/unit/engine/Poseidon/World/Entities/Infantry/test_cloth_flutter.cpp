#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Infantry/ClothFlutter.hpp>

using namespace Poseidon;
using namespace Poseidon::ClothFlutter;
using Catch::Approx;

TEST_CASE("clothes hang still in calm air and move more the harder it blows", "[cloth]")
{
    CHECK(Strength(0) == 0);
    CHECK(Strength(Calm) == 0);
    CHECK(Strength(5) > 0.2f);
    CHECK(Strength(10) > Strength(5));
    CHECK(Strength(40) == Approx(1));
    CHECK(Wash(10) == Approx(1)); // (a rotor's, harder and quicker)
    CHECK(Wash(25) > 2);
    CHECK(Quick(5) == 0);
    CHECK(Quick(20) == Approx(1));
    CHECK(Seen(5) == Approx(1));
    CHECK(Seen(60) == 0);
}

TEST_CASE("a ripple stays within its size, smooth in time and along the cloth", "[cloth]")
{
    const Vector3 air(0, 0, 1);
    for (double t = 3600; t < 3602; t += 0.01)
    {
        for (float along = -6; along < 6; along += 0.5f)
        {
            const float r = Ripple(along, t, 1);
            REQUIRE(std::fabs(r) <= 1.0001f);
            REQUIRE(std::fabs(Ripple(along, t + 0.01, 1) - r) < 0.3f);
            REQUIRE(std::fabs(Ripple(along, t, 1, 0.7f)) <= 1.0001f);
            REQUIRE(std::fabs(Ripple(along + 0.1f, t, 1) - r) < 0.15f);
            REQUIRE(std::fabs(Limb(Vector3(0, 0, 1), air, 1, r)) <= Most * 1.0001f);
            REQUIRE(std::fabs(Limb(Vector3(0, 0, -1), air, 1, r)) <= Most * 0.31f);
            REQUIRE(std::fabs(Brim(Vector3(0, 0, -1), air, 1, r)) <= BrimMost * 1.0001f);
        }
    }
}

TEST_CASE("only a boonie's brim flaps, not its crown or the face under it", "[cloth]")
{
    CHECK(BrimShare(0.12f, -0.03f, 0.12f) > 0.9f);
    CHECK(BrimShare(0, 0.154f, 0.112f) > 0.9f);
    CHECK(BrimShare(0, 0.10f, 0.12f) == 0);   // the neck
    CHECK(BrimShare(0, -0.125f, 0.137f) < 0.02f); // the nose
    CHECK(BrimShare(0.06f, 0.08f, 0.09f) == 0); // the crown
    CHECK(BrimShare(0.12f, 0, 0.05f) == 0);
    CHECK(BrimShare(0.12f, 0, 0.20f) == 0);
}
