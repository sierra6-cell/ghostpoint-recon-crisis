#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Poseidon/World/Entities/Infantry/ForearmTwist.hpp>
#include <Poseidon/World/Entities/Weapons/PalmRest.hpp>

using Catch::Approx;
using Poseidon::Foundation::Vector3;
using namespace Poseidon::ForearmTwist;

TEST_CASE("ForearmTwist: none at the elbow, all at the wrist, by the forearm's weight", "[infantry]")
{
    const Vector3 elbow(0.39f, 1.42f, -0.05f), wrist(0.64f, 1.42f, -0.07f);
    REQUIRE(Share(elbow, elbow, wrist, 1) == 0);
    REQUIRE(Share(wrist, elbow, wrist, 1) == Approx(1));
    REQUIRE(Share((elbow + wrist) * 0.5f, elbow, wrist, 1) == Approx(0.5f));
    REQUIRE(Share((elbow + wrist) * 0.5f, elbow, wrist, 0.5f) == Approx(0.25f));
    // (up the arm past the elbow, or out past the wrist: no more than either end)
    REQUIRE(Share(elbow * 2 - wrist, elbow, wrist, 1) == 0);
    REQUIRE(Share(wrist * 2 - elbow, elbow, wrist, 1) == Approx(1));
    REQUIRE(Share(wrist, elbow, wrist, 0) == 0);
}

TEST_CASE("ForearmTwist: the hand's turn about the arm, either way, and what the forearm takes of it", "[infantry]")
{
    const Vector3 axis(1, 0, 0), across(0, 1, 0);
    REQUIRE(Turn(axis, across, across) == Approx(0).margin(1e-6f));
    for (const float a : {0.5f, -0.5f, 2.3f, -2.3f})
    {
        const Vector3 hand = Rotate(across, axis, a);
        REQUIRE(Turn(axis, across, hand) == Approx(a).margin(1e-5f));
        // (the hand's line tilted along the arm as well: the same turn)
        REQUIRE(Turn(axis, across, hand + axis * 0.3f) == Approx(a).margin(1e-5f));
    }
    REQUIRE(AtWrist(2.3f) == Approx(2.3f * Part));
    REQUIRE(AtWrist(-1.0f) == Approx(-Part));
    // (a bare hand: nearly all of it in the forearm)
    REQUIRE(AtWrist(2.3f, BarePart) == Approx(2.3f * BarePart));
    REQUIRE(BarePart > Part);
    // (near half round, where the way it turns is a toss-up: none)
    REQUIRE(AtWrist(3.1f) == 0);
    REQUIRE(std::fabs(AtWrist(2.8f)) < 2.8f * Part);
}

TEST_CASE("ForearmTwist: a turn keeps lengths, a line across is across", "[infantry]")
{
    const Vector3 axis = Vector3(1, 0.2f, -0.1f).Normalized(), v(0.1f, 0.3f, 0.4f);
    REQUIRE(Rotate(v, axis, 1.1f).Size() == Approx(v.Size()));
    REQUIRE(Rotate(v, axis, 1.1f).DotProduct(axis) == Approx(v.DotProduct(axis)));
    for (const Vector3& arm : {Vector3(1, 0, 0), Vector3(0, 1, 0), Vector3(0.2f, -0.9f, 0.1f)})
    {
        const Vector3 a = Across(arm);
        REQUIRE(a.SquareSize() > 0.1f);
        REQUIRE(a.DotProduct(arm) == Approx(0).margin(1e-5f));
    }
}

TEST_CASE("PalmRest: an open glove goes up, and in toward the bore no further than it is out", "[weapons]")
{
    using namespace Poseidon::PalmRest;
    const Vector3 back(1, 0, 0); // right = back x up = +z
    const Vector3 out = GloveMove(Vector3(-0.09f, 0, -0.03f), back, -0.009f);
    REQUIRE(out.Y() == Approx(GloveUp));
    REQUIRE(out.Z() == Approx(GloveIn));
    REQUIRE(out.X() == Approx(0));
    const Vector3 near = GloveMove(Vector3(-0.09f, 0, -0.004f), back, -0.009f);
    REQUIRE(near.Z() == Approx(-0.005f));
}
