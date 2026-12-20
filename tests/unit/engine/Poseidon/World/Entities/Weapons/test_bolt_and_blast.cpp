#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Poseidon/World/Entities/Weapons/MagazineGrip.hpp>

using namespace Poseidon;
using Catch::Approx;

TEST_CASE("a bolt held back by an empty magazine stays until it is let go, then is home", "[bolt][weapon]")
{
    using namespace Poseidon::MagazineGripping::BoltHandle;
    const float travel = 0.041f;
    for (float t = 0; t < Release; t += 0.02f)
    {
        CHECK(Held(t, travel) == Approx(travel));
    }
    CHECK(Held(Release + Home / 2, travel) == Approx(travel / 2).margin(0.001));
    CHECK(Held(Release + Home, travel) == Approx(0).margin(1e-6));
    CHECK(Held(Time, travel) == 0);
    // (never ahead of where a racked one is at the end)
    for (float t = Release; t < Time; t += 0.01f)
    {
        CHECK(Held(t, travel) == Approx(Pulled(t, travel)).margin(1e-6));
    }
}

TEST_CASE("only an armed vehicle's ammunition goes off as it burns", "[explosion][effects]")
{
    using namespace Poseidon::EffectTuning;
    CHECK(PopsOf(0, 0) == 0);      // a horn
    CHECK(PopsOf(8, 0) == 1);      // a machine gun's
    CHECK(PopsOf(13, 0) == 1);     // a .50's
    CHECK(PopsOf(60, 1) == 2);     // an autocannon's
    CHECK(PopsOf(300, 40) == 2);   // a tank's shells
    CHECK(PopsOf(20, 18) == 2);    // grenades, small rockets
    float least = 1e6f, most = 0, sum = 0;
    for (int i = 0; i < 100; i++)
    {
        for (int k = 0; k < 100; k++)
        {
            const float s = PopInterval(i / 100.0f, k / 100.0f);
            least = std::min(least, s), most = std::max(most, s), sum += s;
        }
    }
    CHECK(least > 0.1f);
    CHECK(most < 6.0f);
    CHECK(sum / 10000 == Approx(1.85f).margin(0.3f));
}

TEST_CASE("the ground round a vehicle blown up is scorched well past its ends", "[explosion][effects]")
{
    using namespace Poseidon::EffectTuning;
    for (const float radius : {2.0f, 3.0f, 4.5f, 6.0f, 9.0f})
    {
        const float size = VehicleScorchSize(80, 8, radius);
        CHECK(size >= 2 * radius * 1.5f);
        CHECK(size >= ScorchSize(80, 8));
        CHECK(size <= 30.0f);
    }
    CHECK(VehicleScorchSize(400, 8, 4) > VehicleScorchSize(40, 8, 4));
}

TEST_CASE("rounds below .50 calibre never break a helicopter's parts off", "[helicopter][effects]")
{
    using namespace Poseidon::EffectTuning;
    for (const float hit : {8.0f, 9.0f, 10.0f, 10.5f, 12.0f}) // 5.56, 7.62, the 9x39s
    {
        CHECK(hit < HeliBreaksHit);
    }
    for (const float hit : {13.0f, 30.0f, 45.0f}) // 12.7 mm, 14.5 mm, the M82's
    {
        CHECK(hit >= HeliBreaksHit);
    }
}
