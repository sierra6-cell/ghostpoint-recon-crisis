#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/PalmRest.hpp>

using namespace Poseidon;
using Catch::Approx;

namespace
{
// A box, its faces as rings: from `lo` to `hi`.
std::vector<std::vector<Vector3>> Box(const Vector3& lo, const Vector3& hi)
{
    const auto p = [&](int i) { return Vector3(i & 1 ? hi.X() : lo.X(), i & 2 ? hi.Y() : lo.Y(), i & 4 ? hi.Z() : lo.Z()); };
    return {{p(0), p(1), p(3), p(2)}, {p(4), p(5), p(7), p(6)}, {p(0), p(1), p(5), p(4)},
            {p(2), p(3), p(7), p(6)}, {p(0), p(2), p(6), p(4)}, {p(1), p(3), p(7), p(5)}};
}
} // namespace

TEST_CASE("a fore-end's underside is found under the hand, either way the model is turned", "[palmrest]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Vector3 back(turned, 0, 0);
        // a fore-end from 5 to 30 cm ahead, its underside 3 cm up
        auto parts = Box(Vector3(-0.30f, 0.03f, -0.02f), Vector3(-0.05f, 0.09f, 0.02f));
        for (auto& ring : parts)
        {
            for (auto& v : ring)
            {
                v = Vector3(v.X() * turned, v.Y(), v.Z());
            }
        }
        const float ahead = -0.15f; // 15 cm ahead (along `back`, whichever way the model is)
        CHECK(PalmRest::Underside(parts, back, 0, ahead) == Approx(0.03f));
        CHECK(PalmRest::Underside(parts, back, 0, 0.10f) == PalmRest::None); // behind it
        CHECK(PalmRest::Underside(parts, back, 0.05f, ahead) == PalmRest::None);      // off to the side
        const auto profile = PalmRest::Make(parts, back, 0, -0.4f, 0.2f);
        CHECK(profile.At(-0.2f) == Approx(0.03f));
        CHECK(profile.At(0.15f) == PalmRest::None);
    }
}

TEST_CASE("the palm goes up to the underside, to a launcher no further down than its most", "[palmrest]")
{
    // the palm 2 cm under where it should be: up 2 cm
    CHECK(PalmRest::Lift(0.03f - PalmRest::Gap - 0.02f, 0.03f, 0.03f) == Approx(0.02f));
    // a shallow launcher 2 cm under the fore-end: down to it
    CHECK(PalmRest::Lift(0.03f - PalmRest::Gap, 0.03f, 0.01f) == Approx(-0.02f));
    // a deep one: only LauncherMost down
    CHECK(PalmRest::Lift(0.03f - PalmRest::Gap, 0.03f, -0.10f) == Approx(-PalmRest::LauncherMost));
    // nothing there: left as it is; never further than Most
    CHECK(PalmRest::Lift(0.0f, PalmRest::None, PalmRest::None) == 0);
    CHECK(PalmRest::Lift(-0.5f, 0.03f, 0.03f) == Approx(PalmRest::Most));
}
