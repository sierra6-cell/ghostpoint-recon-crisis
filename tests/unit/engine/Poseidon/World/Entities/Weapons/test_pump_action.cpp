#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/PumpAction.hpp>

using namespace Poseidon;
using namespace Poseidon::PumpAction;
using Catch::Approx;

TEST_CASE("the pump comes back and goes forward once, between two shots", "[pump][weapon]")
{
    CHECK(Back(0) == 0);
    CHECK(Back(-1) == 0);
    CHECK(Back(Drawn) == Approx(1));
    CHECK(Back(Shut) == Approx(0).margin(1e-6));
    CHECK(Shut < Cycle);
    CHECK(BackSound > Draw);
    CHECK(ForwardSound > Push);
    for (float t = 0.01f; t < Cycle; t += 0.01f)
    {
        CHECK(std::abs(Back(t) - Back(t - 0.01f)) * Travel < 0.01f); // (under 1 m/s)
    }
}

TEST_CASE("the weapon is ready to fire no sooner than the pump is shut", "[pump][weapon]")
{
    // (as Man::SimulatePump and the magazine's countdown have it, for any skill)
    for (const float reload : {0.8f, 0.9f, 1.7f})
    {
        float left = reload, t = 0;
        while (left > 0)
        {
            CHECK(t < Cycle);
            left -= 0.016f;
            t = Next(t, 0.016f, left);
        }
        CHECK(t >= Cycle - 0.02f);
        CHECK(Back(t) == Approx(0).margin(1e-6));
    }
    // the last round's too, nothing left to count down
    CHECK(Next(0.1f, 0.1f, 0) == Approx(0.2f));
}

TEST_CASE("the hand's hollow is round the pump, turned as it was", "[pump][weapon]")
{
    for (const float side : {1.0f, -1.0f})
    {
        const Vector3 wrist(0.638f * side, 1.42f, -0.071f), spot(0.1f, 0.2f, 0.6f);
        const Matrix4 hand = Hand(MIdentity, wrist, spot, 0.013f);
        const Vector3 at = hand.FastTransform(wrist);
        CHECK((spot - at).X() * side == Approx(MagazineGripping::Foregrip::Along));
        CHECK((at - spot).Y() == Approx(MagazineGripping::Foregrip::Thick + 0.013f));
        CHECK(hand.DirectionUp().Distance(Vector3(0, 1, 0)) < 1e-5f);
    }
}
