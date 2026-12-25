#include <Poseidon/World/Entities/Vehicles/Air/CockpitControls.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <initializer_list>

using namespace Poseidon;
using namespace Poseidon::CockpitControls;
using Catch::Approx;

namespace
{
constexpr Control At(Kind kind)
{
    return {kind, {-0.1f, 0, -5.1f}, {0.1f, 1, -4.9f}, {0, 0, -5}};
}

// where a point `up` over, `ahead` of the control's pivot goes (+X right, +Y up, +Z forward)
Vector3 Moved(const Control& control, const Inputs& in, const Vector3& from)
{
    const Vector3 center(0.3f, -1, 2), pivot = ToModel(control.pivot, center);
    return Placed(control, in, center) * (pivot + from) - pivot;
}
} // namespace

TEST_CASE("A cockpit's place in the file and in the game", "[cockpit]")
{
    // the pilot's left, up, forward: -X, +Y, +Z in the game
    const float at[3] = {0.5f, 1, -5};
    const Vector3 p = ToModel(at, Vector3(0, 0, 1));
    CHECK(p.X() == Approx(-0.5f));
    CHECK(p.Y() == Approx(1));
    CHECK(p.Z() == Approx(4));
}

TEST_CASE("The stick leans the way it is pushed", "[cockpit]")
{
    const Vector3 grip(0, 0.4f, 0);
    const Vector3 rest = Moved(At(Kind::Stick), {}, grip);
    CHECK((rest - grip).Size() < 1e-5f);
    const Vector3 ahead = Moved(At(Kind::Stick), {1, 0, 0, 0}, grip);
    CHECK(ahead.Z() > 0.05f);
    CHECK(std::fabs(ahead.X()) < 1e-5f);
    CHECK(ahead.Size() == Approx(0.4f));
    const Vector3 right = Moved(At(Kind::Stick), {0, 1, 0, 0}, grip);
    CHECK(right.X() > 0.05f);
    CHECK(std::fabs(right.Z()) < 1e-5f);
    const Vector3 corner = Moved(At(Kind::Stick), {-1, -1, 0, 0}, grip);
    CHECK(corner.X() < -0.05f);
    CHECK(corner.Z() < -0.05f);
    CHECK(corner.Size() == Approx(0.4f));
}

TEST_CASE("The collective's grip goes up with the power", "[cockpit]")
{
    const Vector3 grip(0, 0.1f, 0.5f); // (ahead of its hinge)
    CHECK(Moved(At(Kind::Collective), {0, 0, 0, 1}, grip).Y() > 0.1f + 0.05f);
    CHECK(Moved(At(Kind::Collective), {0, 0, 0, 0}, grip).Y() < 0.1f - 0.02f);
}

TEST_CASE("Pedals go against each other, a throttle and a yoke with the hand", "[cockpit]")
{
    const Vector3 at(0, 0.1f, 0);
    const Inputs right{0, 0, 1, 0};
    CHECK(Moved(At(Kind::PedalRight), right, at).Z() == Approx(PedalTravel));
    CHECK(Moved(At(Kind::PedalLeft), right, at).Z() == Approx(-PedalTravel));
    // (one piece for both feet: its right side forward)
    CHECK(Moved(At(Kind::PedalBar), right, Vector3(0.3f, 0, 0)).Z() > 0.03f);
    CHECK(Moved(At(Kind::PedalBar), right, Vector3(-0.3f, 0, 0)).Z() < -0.03f);
    CHECK(Moved(At(Kind::Throttle), {0, 0, 0, 1}, at).Z() > Moved(At(Kind::Throttle), {0, 0, 0, 0}, at).Z() + 0.02f);
    CHECK(Moved(At(Kind::Yoke), {1, 0, 0, 0}, at).Z() == Approx(YokeTravel));
    CHECK(Moved(At(Kind::Yoke), {0, 1, 0, 0}, at).X() > 0.03f);
}

TEST_CASE("The hand follows without jumps, and stays within the travel", "[cockpit]")
{
    Inputs hand;
    float last = 0;
    for (int i = 0; i < 100; i++)
    {
        hand.Follow({5, -5, 0, -3}, 0.02f);
        CHECK(hand.forward >= last);
        CHECK(hand.forward - last <= 0.0701f);
        last = hand.forward;
    }
    CHECK(hand.forward == Approx(1).margin(0.01));
    CHECK(hand.right == Approx(-1).margin(0.01));
    CHECK(hand.power == Approx(0).margin(0.001));
}

TEST_CASE("Every known model's controls have a box with their pivot by it", "[cockpit]")
{
    CHECK(Of("nothing").empty());
    for (const char* model : {"uh-60", "gr_uh60mg", "gr_mh60k", "ch-47d", "gr_oh58", "gr_ah1", "gr_ah64d", "gr_mi8",
                              "gr_mi24v", "a10", "su25", "cessna182"})
    {
        INFO(model);
        CHECK_FALSE(Of(model).empty());
        for (const Control& c : Of(model))
        {
            for (int k = 0; k < 3; k++)
            {
                CHECK(c.lo[k] < c.hi[k]);
                if (c.kind != Kind::PedalLeft && c.kind != Kind::PedalRight)
                {
                    CHECK(c.pivot[k] > c.lo[k] - 0.75f);
                    CHECK(c.pivot[k] < c.hi[k] + 0.75f);
                }
            }
        }
    }
    CHECK(MayMove("uh60_knipl2.pac"));
    CHECK_FALSE(MayMove("ah-1_sedacka.pac"));
}
