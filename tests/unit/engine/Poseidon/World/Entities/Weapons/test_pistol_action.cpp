#include <catch2/catch_test_macros.hpp>

#include <Poseidon/World/Entities/Weapons/HandlingMotion.hpp>
#include <Poseidon/World/Entities/Weapons/PistolAction.hpp>

using Poseidon::Foundation::Matrix4;
using Poseidon::Foundation::Vector3;
using namespace Poseidon::PistolAction;

namespace
{
bool Near(const Vector3& a, const Vector3& b, float by = 1e-4f)
{
    return (a - b).Size() < by;
}
} // namespace

TEST_CASE("PistolAction: the hammer falls, the slide cocks it and goes home", "[weapons]")
{
    // ready
    CHECK(Slide(-1, false) == 0.0f);
    CHECK(Hammer(-1) == 1.0f);
    // the shot
    CHECK(Hammer(0) == 0.0f);
    CHECK(Slide(0, false) == 0.0f);
    // the slide has it cocked before it is all the way back
    CHECK(Hammer((Fall + Open) / 2) == 1.0f);
    CHECK(Slide((Fall + Open) / 2, false) < 0.6f);
    CHECK(Slide(Open, false) == 1.0f);
    CHECK(Slide(Home, false) == 0.0f);
    CHECK(Hammer(Home) == 1.0f);
    // (a frame at 60 a second sees the hammer down and the slide back)
    CHECK(Hammer(0.0f) < 0.5f);
    CHECK(Slide(2 / 60.0f, false) > 0.5f);
}

TEST_CASE("PistolAction: the last round's slide stays back until it is let go", "[weapons]")
{
    CHECK(Slide(0, true) == 0.0f);
    CHECK(Slide(Open, true) == 1.0f);
    CHECK(Slide(10, true) == 1.0f);
    CHECK(Slide(-1, true) == 1.0f);
    CHECK(Released(-0.1f) == 1.0f);
    CHECK(Released(LetGo / 2) > 0.4f);
    CHECK(Released(LetGo) == 0.0f);
}

TEST_CASE("PistolAction: a hammer turns back, a lever's front end up", "[weapons]")
{
    for (const Vector3& back : {Vector3(0, 0, -1), Vector3(1, 0, 0), Vector3(-1, 0, 0)})
    {
        const Vector3 pivot(0.1f, 0.2f, 0.3f), up(0, 1, 0);
        const Matrix4 turn = Turn(back, pivot, 0.7f);
        CHECK(Near(turn.FastTransform(pivot), pivot));
        const Vector3 hammer = turn.FastTransform(pivot + up * 0.03f) - pivot;
        CHECK(hammer.DotProduct(back) > 0.015f);
        const Vector3 lever = turn.FastTransform(pivot - back * 0.1f) - pivot;
        CHECK(lever.Y() > 0.05f);
        CHECK(std::fabs(lever.Size() - 0.1f) < 1e-4f);
        // (across the weapon it stays)
        const Vector3 side = back.CrossProduct(up);
        CHECK(Near(turn.Rotate(side), side));
    }
}

TEST_CASE("PistolAction: the magazine leaves the grip straight, then with the hand", "[weapons]")
{
    Matrix4 held = MIdentity;
    held.SetPosition(Vector3(0.1f, -0.2f, 0.3f));
    const Vector3 along = Vector3(0, -1, -0.3f).Normalized();
    CHECK(Near(Magazine(held, along, 0).Position(), Vector3(0, 0, 0)));
    const Vector3 half = Magazine(held, along, Straight / 2).Position();
    CHECK(Near(half.Normalized(), along));
    CHECK(Near(Magazine(held, along, Straight).Position(), along * Drop));
    CHECK(Near(Magazine(held, along, Straight + Join).Position(), held.Position()));
    for (const Pouch& p : AtPouch)
    {
        CHECK(p.from < p.to);
    }
}

TEST_CASE("PistolAction: a spent case tumbles, a long one slower", "[weapons]")
{
    const auto across = [](const Vector3& t) { return std::sqrt(t.X() * t.X() + t.Y() * t.Y()); };
    for (float a : {0.0f, 0.5f, 1.0f})
    {
        const Vector3 turn = Tumble(a, 0.3f, 0.5f, CaseLength);
        CHECK(across(turn) > 25);
        CHECK(across(turn) < 55);
        CHECK(across(Tumble(a, 0.3f, 0.5f, 0.099f)) < across(turn));
    }
    CHECK(Tumble(0, 0.0f, 0.5f, CaseLength).X() != Tumble(0, 0.4f, 0.5f, CaseLength).X());
}

TEST_CASE("PistolAction: the selector turns to its place, with a small nudge", "[weapons]")
{
    CHECK(Toward(0, 1, 0.2f) == 0.2f);
    CHECK(Toward(0, 0.1f, 0.2f) == 0.1f);
    CHECK(Toward(0, -1, 0.2f) == -0.2f);
    using namespace Poseidon;
    CHECK(HandlingMotion::Click(-1).right == 0.0f);
    CHECK(HandlingMotion::Click(1).right == 0.0f);
    // (less than a bolt catch struck)
    const float click = std::fabs(HandlingMotion::Click(0.05f).right);
    CHECK(click > 0.004f);
    CHECK(click < std::fabs(HandlingMotion::Slap(MagazineGripping::BoltCatch::Slap).right));
}

TEST_CASE("PistolAction: a Browning barrel goes back locked, then its rear drops", "[weapons]")
{
    // back along -z (the engine's half turn), the barrel's front (its pivot) 10 cm ahead
    const Vector3 back(0, 0, -1), pivot(0, 0.03f, 0.10f), breech(0, 0.03f, -0.02f);
    REQUIRE(Near(Barrel(back, pivot, 0).FastTransform(breech), breech));
    // locked: all of it back with the slide
    const Matrix4 locked = Barrel(back, pivot, Locked);
    REQUIRE(Near(locked.FastTransform(breech), breech + back * Locked));
    REQUIRE(Near(locked.FastTransform(pivot), pivot + back * Locked));
    // unlocked: no further back, the front where it was, the rear down
    const Matrix4 open = Barrel(back, pivot, 0.05f);
    REQUIRE(Near(open.FastTransform(pivot), pivot + back * Locked));
    const Vector3 rear = open.FastTransform(breech);
    REQUIRE(rear.Y() < breech.Y() - 0.003f);
    REQUIRE(rear.Y() > breech.Y() - 0.005f);
    // the same however far the slide is past it
    REQUIRE(Near(Barrel(back, pivot, 0.03f).FastTransform(breech), rear));
}
