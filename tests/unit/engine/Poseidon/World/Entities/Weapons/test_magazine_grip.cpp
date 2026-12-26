#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Infantry/GloveCuff.hpp>
#include <Poseidon/World/Entities/Weapons/MagazineGrip.hpp>

using namespace Poseidon;
using Catch::Approx;
using Foundation::Matrix4;
using Foundation::Vector3;

namespace
{
// The left hand in Ghost Recon's reload on the gun, and the M4's magazine there,
// as the files have them: the gun's muzzle to -x, its upright -z. `x` and `z`
// -1: as the engine turns them half round when it loads them.
struct Reload
{
    Matrix4 hold;
    Vector3 wrist, up, magazine;
    Vector3 back; // the way from the muzzle to the stock
    Vector3 left; // the soldier's
};

Reload Loaded(float turned)
{
    auto v = [&](float x, float y, float z) { return Vector3(x * turned, y, z * turned); };
    Reload r;
    r.hold = Matrix4(MIdentity);
    r.hold.SetDirectionAside(v(-0.8604f, 0.5032f, 0.0810f) * turned);
    r.hold.SetDirectionUp(v(-0.5070f, -0.8612f, -0.0353f));
    r.hold.SetDirection(v(0.0519f, -0.0715f, 0.9961f) * turned);
    r.wrist = v(0.6382f, 1.4202f, -0.0711f);
    r.up = v(0, 0, -1);
    r.magazine = v(-0.876f, 1.410f, 0.05f);
    r.back = v(1, 0, 0);
    r.left = v(0, -1, 0);
    return r;
}
} // namespace

TEST_CASE("the hand's wrist is behind the magazine it holds, to its left", "[magazinegrip][weapon]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Reload r = Loaded(turned);
        const Matrix4 hand = MagazineGripping::Grip(r.hold, r.wrist, r.up, r.magazine, 0.009f);
        const Vector3 wrist = hand.FastTransform(r.wrist) - r.magazine;
        INFO("turned " << turned << ": back " << wrist.DotProduct(r.back) << ", left " << wrist.DotProduct(r.left));
        CHECK(wrist.DotProduct(r.back) > 0.08f);
        CHECK(wrist.DotProduct(r.back) < 0.16f);
        CHECK(std::fabs(wrist.DotProduct(r.left)) > 0.03f);
        // a point of the hand where the fingers close, 13.5 cm out from the wrist
        // and under it: on the magazine
        const Vector3 closed = r.wrist + Vector3(0.135f * turned, -0.051f, 0);
        CHECK(hand.FastTransform(closed).Distance(r.magazine) < 0.001f);
    }
}

TEST_CASE("a glove's cuff lies along the forearm and turns with the hand", "[magazinegrip][glovecuff]")
{
    CHECK(GloveCuff::Share(-0.05f) > 0.9f);
    CHECK(GloveCuff::Share(0) == Approx(0.5f));
    CHECK(GloveCuff::Share(0.06f) == 0.0f);

    const Vector3 elbow(0.4f, 1.4f, 0), wrist(0.65f, 1.4f, 0), out(1, 0, 0);
    const Matrix4 forearm(MIdentity);
    // the hand bent up 40 degrees, then turned 130 about the arm: about the wrist
    const float bend = 0.7f, roll = 2.27f;
    const Matrix4 turned = Matrix4(MRotationZ, bend) * Matrix4(MRotationX, roll);
    Matrix4 hand = turned;
    hand.SetPosition(wrist - turned.Rotate(wrist));
    const Matrix4 cuff = GloveCuff::Bone(hand, forearm, elbow, wrist);
    CHECK(cuff.FastTransform(wrist).Distance(wrist) < 1e-4f);
    CHECK(cuff.Rotate(out).Distance(out) < 1e-3f); // along the forearm
    // not wrung: half way between the cuff and the hand the glove keeps its width
    const Vector3 side(0, 0.04f, 0);
    const Vector3 half = (cuff.Rotate(side) + hand.Rotate(side)) * 0.5f;
    CHECK(half.Size() > 0.037f);
    // the hand in line with the arm: the cuff is the hand's
    Matrix4 straight = Matrix4(MRotationX, roll);
    straight.SetPosition(wrist - straight.Rotate(wrist));
    CHECK(GloveCuff::Bone(straight, forearm, elbow, wrist).Rotate(side).Distance(straight.Rotate(side)) < 1e-4f);
}

TEST_CASE("the hand is round a foregrip, in line with the forearm", "[magazinegrip][weapon]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Reload r = Loaded(turned);
        const Vector3 wristOn = r.wrist, front = -r.back, right = -r.left, spot(0, 0, 0);
        for (const float far_ : {0.30f, 0.42f, 0.60f})
        {
            // (his shoulder behind it, to the left and a little lower)
            MagazineGripping::Wrist::Arm arm{spot + r.back * far_ + r.left * 0.12f - r.up * 0.06f, Vector3(0, 0, 0), 0.25f, 0.25f};
            arm.elbow = arm.shoulder + front * 0.2f - r.up * 0.15f;
            const Matrix4 hand = MagazineGripping::Foregrip::Hand(r.hold, wristOn, arm, spot, r.up, front, right);
            const Vector3 wrist = hand.FastTransform(wristOn), fingers = MagazineGripping::Wrist::Fingers(hand, wristOn);
            INFO("turned " << turned << " far " << far_);
            // the grip in the hollow of the hand, the palm on its left
            const Vector3 hollow = wristOn + Vector3(0.114f * turned, -0.021f, 0);
            CHECK(hand.FastTransform(hollow).Distance(spot) < 0.001f);
            CHECK(-hand.DirectionUp().DotProduct(right) > 0.5f);
            CHECK(wrist.DotProduct(r.back) > 0.05f);
            CHECK(fingers.DotProduct(front) > 0.5f);
            CHECK(std::fabs(fingers.DotProduct(r.up)) < std::sin(MagazineGripping::Foregrip::Lean) + 0.01f);
            // not turned inside out
            const auto way = [](const Matrix4& m) { return m.DirectionAside().DotProduct(m.DirectionUp().CrossProduct(m.Direction())); };
            CHECK(way(hand) * way(r.hold) > 0.9f);
            const Vector3 ahead = MagazineGripping::Foregrip::Shoulder(arm, wrist);
            CHECK(ahead.Size() <= MagazineGripping::Foregrip::ShoulderAhead + 1e-5f);
            CHECK((arm.shoulder + ahead).Distance(wrist) <= std::max(0.5f, arm.shoulder.Distance(wrist) - ahead.Size() + 1e-4f));
        }
    }
}

TEST_CASE("the hand is along a slanted foregrip", "[magazinegrip][weapon]")
{
    const Reload r = Loaded(1);
    const Vector3 front = -r.back, right = -r.left, spot(0, 0, 0);
    const float lean = 0.31f;
    const Vector3 up = MagazineGripping::Foregrip::Axis(r.up, front, lean), ahead = MagazineGripping::Foregrip::Axis(front, -r.up, lean);
    CHECK(up.DotProduct(ahead) == Approx(0.0f).margin(1e-4));
    CHECK(up.DotProduct(front) == Approx(std::sin(lean)).margin(1e-3));
    MagazineGripping::Wrist::Arm arm{spot + r.back * 0.42f + r.left * 0.12f - r.up * 0.06f, Vector3(0, 0, 0), 0.25f, 0.25f};
    arm.elbow = arm.shoulder + front * 0.2f - r.up * 0.15f;
    const Matrix4 hand = MagazineGripping::Foregrip::Hand(r.hold, r.wrist, arm, spot, up, ahead, right);
    CHECK(hand.FastTransform(r.wrist + Vector3(0.114f, -0.021f, 0)).Distance(spot) < 0.001f);
    const Vector3 fingers = MagazineGripping::Wrist::Fingers(hand, r.wrist);
    CHECK(std::fabs(fingers.DotProduct(up)) < std::sin(MagazineGripping::Foregrip::Lean) + 0.01f);
}

TEST_CASE("the hand holds the same with the animation turned half round", "[magazinegrip][weapon]")
{
    const Reload file = Loaded(1), engine = Loaded(-1);
    const Matrix4 a = MagazineGripping::Grip(file.hold, file.wrist, file.up, file.magazine, 0.009f);
    const Matrix4 b = MagazineGripping::Grip(engine.hold, engine.wrist, engine.up, engine.magazine, 0.009f);
    const Vector3 p(0.75f, 1.38f, -0.09f), q(-0.75f, 1.38f, 0.09f);
    const Vector3 at = a.FastTransform(p), turned = b.FastTransform(q);
    CHECK(turned.X() == Approx(-at.X()).margin(1e-4));
    CHECK(turned.Y() == Approx(at.Y()).margin(1e-4));
    CHECK(turned.Z() == Approx(-at.Z()).margin(1e-4));
}

TEST_CASE("the hand goes from the magazine to the bolt catch clear of the receiver, and strikes it", "[magazinegrip][weapon]")
{
    using namespace MagazineGripping::BoltCatch;
    for (const float turned : {1.0f, -1.0f})
    {
        const Reload r = Loaded(turned);
        const Matrix4 grip = MagazineGripping::Grip(r.hold, r.wrist, r.up, r.magazine, 0.009f);
        // up the gun and a little back, as the M4's catch from where its magazine is held
        const Vector3 at = r.magazine + r.up * 0.124f + r.back * 0.052f;
        CHECK(Hand(r.hold, r.wrist, r.up, grip, at, 0).Position().Distance(grip.Position()) < 1e-5f);
        const Vector3 knuckles = r.wrist + Vector3(KnucklesAlong * turned, -KnucklesThick, 0);
        for (const float t : {Slap, Time})
        {
            CHECK(Hand(r.hold, r.wrist, r.up, grip, at, t).FastTransform(knuckles).Distance(at) < 0.001f);
        }
        const Matrix4 beside = Hand(r.hold, r.wrist, r.up, grip, at, Beside);
        CHECK(beside.FastTransform(knuckles).Distance(at) == Approx(Clear).margin(1e-3));
        // off to the side his hand is on, away from the gun
        const float side = (grip.FastTransform(r.wrist) - r.magazine).DotProduct(r.left);
        CHECK((beside.FastTransform(knuckles) - at).DotProduct(r.left) * side > 0);
    }
}

TEST_CASE("the right hand racks the bolt handle and takes the grip again", "[magazinegrip][weapon]")
{
    using namespace MagazineGripping::BoltHandle;
    for (const float turned : {1.0f, -1.0f}) // (-1: a model turned half round)
    {
        auto v = [&](float x, float y, float z) { return Vector3(x * turned, y, z * turned); };
        const Vector3 back = v(1, 0, 0), tip = v(-0.063f, 0.0635f, 0.029f), fist = v(Fist, 0, 0);
        Matrix4 rest = MIdentity;
        rest.SetPosition(v(0.25f, -0.03f, 0));
        const Vector3 held = rest.InverseGeneral().FastTransform(fist);
        const Vector3 under = rest.InverseGeneral().FastTransform(fist + v(0, 0, -0.04f)); // (the fingers, to the left)
        CHECK(Hand(rest, tip, back, 0).Position().Distance(rest.Position()) < 1e-5f);
        CHECK(Hand(rest, tip, back, Time).Position().Distance(rest.Position()) < 1e-5f);
        const Matrix4 grab = Hand(rest, tip, back, Grab);
        CHECK(grab.FastTransform(held).Distance(tip + v(0, 0, PastTip)) < 1e-4f);
        // palm down: what was to the left under the hand now, his wrist still behind it
        CHECK((grab.FastTransform(under) - grab.FastTransform(held)).Distance(Vector3(0, -0.04f, 0)) < 1e-4f);
        CHECK((grab.Position() - tip).DotProduct(back) > 0.08f);
        const Matrix4 pulled = Hand(rest, tip, back, Back);
        CHECK((pulled.Position() - grab.Position()).Distance(back * Travel) < 1e-4f);
        // out to the right on the way, not through the receiver
        CHECK(Hand(rest, tip, back, Grab / 2).FastTransform(held).DotProduct(v(0, 0, 1)) > 0.06f);
    }
    CHECK(Pulled(Pull) == 0);
    CHECK(Pulled(Back) == Approx(Travel));
    CHECK(Pulled(Release + Home) == Approx(0).margin(1e-5));
}

TEST_CASE("the MP5's cocking handle: drawn back, up into its notch, slapped down", "[magazinegrip][weapon]")
{
    using namespace Poseidon::MagazineGripping;
    for (const float turned : {1.0f, -1.0f}) // (-1: turned half round, as the engine has the animations)
    {
        auto v = [&](float x, float y, float z) { return Vector3(x * turned, y, z * turned); };
        const CockingHandle::Place at{v(-0.109f, 0.072f, -0.027f), v(-0.033f, 0.092f, -0.016f), v(1, 0, 0)};
        Matrix4 hold = MIdentity;
        const Vector3 wrist(turned * -0.3f, 0, 0), up(0, 1, 0);
        CHECK(CockingHandle::Drawn(at, CockingHandle::Pull) == Catch::Approx(0).margin(1e-5));
        CHECK(CockingHandle::Drawn(at, CockingHandle::Back) == Catch::Approx(0.076f).margin(1e-4));
        CHECK(CockingHandle::Weight(0) == 0);
        CHECK(CockingHandle::Weight(CockingHandle::Back) == Catch::Approx(1));
        CHECK(CockingHandle::Weight(CockingHandle::Time) == Catch::Approx(0).margin(1e-5));
        // the hand goes back with the handle, then up with it
        auto draw = [&](float t) { return CockingHandle::Draw(hold, wrist, up, at, t).FastTransform(wrist); };
        const Vector3 back = draw(CockingHandle::Back) - draw(CockingHandle::Pull);
        CHECK(back.Distance(v(0.076f, 0, 0)) < 1e-3f);
        const Vector3 lifted = draw(CockingHandle::Up) - draw(CockingHandle::Back);
        CHECK(lifted.Y() == Catch::Approx(0.02f).margin(1e-3));
        // the slap comes down on it, and through
        auto slap = [&](float t) { return CockingHandle::Slap(hold, wrist, up, hold, at, t).FastTransform(wrist); };
        CHECK(slap(BoltCatch::Beside).Y() - slap(BoltCatch::Slap + 0.04f).Y() > 0.07f);
    }
}

TEST_CASE("a handle over the top is pulled back and let go, the weapon canted left", "[magazinegrip]")
{
    using namespace Poseidon::MagazineGripping;
    CHECK(OverTop::Pulled(0) == 0);
    CHECK(std::fabs(OverTop::Pulled(OverTop::Release - 0.001f) - OverTop::Travel) < 1e-4f);
    CHECK(OverTop::Pulled(OverTop::Time) < 1e-4f);

    // muzzle to -x, so right is back x up = +z
    const Vector3 back(1, 0, 0), up(0, 1, 0), pivot(0.1f, 0.2f, 0.3f);
    const Matrix4 roll = OverTop::Roll(back, up, pivot, OverTop::Cant);
    CHECK(roll.FastTransform(pivot).Distance(pivot) < 1e-5f);
    const Vector3 top = roll.Rotate(up);
    CHECK(top.DotProduct(back.CrossProduct(up)) < -0.2f); // to the left
    CHECK(std::fabs(top.Size() - 1) < 1e-5f);

    // the left hand a short weapon holds further back; not at the pouch
    const Vector3 rest(ShortFront::RestBack, ShortFront::RestUp, ShortFront::RestRight);
    CHECK(ShortFront::Weight(rest, back) == 1);
    CHECK(ShortFront::Weight(rest + Vector3(0.1f, -0.3f, 0), back) == 0);
}

TEST_CASE("with an optic the hand goes round it to the handle", "[magazinegrip]")
{
    using namespace Poseidon::MagazineGripping;
    Vector3 first[2];
    for (const float turned : {1.0f, -1.0f})
    {
        const Reload r = Loaded(turned);
        const Vector3 right = r.back.CrossProduct(r.up);
        // the 9A-91's: above the magazine and a little ahead, on the right
        const Vector3 handle = r.magazine - r.back * 0.024f + r.up * 0.154f + right * 0.016f;
        const Matrix4 grip = Grip(r.hold, r.wrist, r.up, r.magazine, 0.01f);
        auto hand = [&](float since)
        { return OverTop::HandRound(r.hold, r.wrist, r.up, grip, handle, r.back, since); };
        // from the magazine on
        CHECK(hand(0).FastTransform(r.wrist).Distance(grip.FastTransform(r.wrist)) < 0.001f);
        // clear of the optic: no nearer than 13 cm while it passes over the top
        float nearest = 1;
        for (float t = 0; t < OverTop::Round::Grab; t += 0.01f)
        {
            const Vector3 w = hand(t).FastTransform(r.wrist) - handle;
            if (std::fabs(w.DotProduct(right)) < 0.06f && w.DotProduct(r.up) > 0)
            {
                nearest = std::min(nearest, w.DotProduct(r.up));
            }
        }
        CHECK(nearest > 0.17f);
        CHECK(nearest < 1);
        // at the handle: above it and out to the right of it
        const Vector3 at = hand(OverTop::Round::Grab).FastTransform(r.wrist) - handle;
        CHECK(at.DotProduct(right) > 0.06f);
        CHECK(at.DotProduct(r.up) > 0.06f);
        // back with it
        const Vector3 back = hand(OverTop::Round::Back).FastTransform(r.wrist) - handle;
        CHECK((back - at).DotProduct(r.back) == Approx(OverTop::Travel).margin(0.002f));
        // and round the optic again, to the left
        CHECK((hand(OverTop::Round::Time).FastTransform(r.wrist) - handle).DotProduct(right) < -0.05f);
        first[turned > 0 ? 0 : 1] = Vector3(at.DotProduct(r.back), at.DotProduct(r.up), at.DotProduct(right));
    }
    CHECK(first[0].Distance(first[1]) < 0.002f);
    CHECK(OverTop::Pulled(OverTop::Round::Back, true) == Approx(OverTop::Travel));
    CHECK(OverTop::Pulled(OverTop::Round::Time, true) < 1e-4f);
    CHECK(OverTop::TimesOf(false).time == OverTop::Time);
}

TEST_CASE("the wrist bends only so far, the fingers stay on what they hold", "[magazinegrip][weapon]")
{
    using namespace Poseidon::MagazineGripping;
    for (const float turned : {1.0f, -1.0f}) // (-1: turned half round, as the engine has the animations)
    {
        const Vector3 wrist(0.638f * turned, 1.42f, -0.07f * turned);
        // the weapon up at his eyes, the elbow under it: the hand flat, the forearm steep
        const Wrist::Arm arm{Vector3(0, 0, 0), Vector3(0.05f, -0.24f, 0.05f), 0.25f, 0.25f};
        Matrix4 hand = MIdentity;
        hand.SetPosition(Vector3(0.1f, 0.15f, 0.2f) - hand.Rotate(wrist));
        auto bend = [&](const Matrix4& h)
        { return std::acos(Wrist::Fingers(h, wrist).DotProduct(Wrist::Forearm(arm, h.FastTransform(wrist)))); };
        REQUIRE(bend(hand) > 2 * Wrist::Bend);
        const Matrix4 eased = Wrist::Eased(hand, wrist, arm);
        CHECK(bend(eased) < Wrist::Bend + 0.03f);
        const Vector3 closed = wrist + Vector3(Wrist::Along * turned, -Wrist::Thick, 0);
        CHECK(eased.FastTransform(closed).Distance(hand.FastTransform(closed)) < 1e-4f);
        CHECK(std::fabs(eased.DirectionUp().Size() - 1) < 1e-4f);
        CHECK(std::fabs(eased.DirectionUp().DotProduct(eased.DirectionAside())) < 1e-4f);
        // one that bends little is left as it is
        const Matrix4 again = Wrist::Eased(eased, wrist, arm, Wrist::Bend + 0.03f);
        CHECK(again.FastTransform(wrist).Distance(eased.FastTransform(wrist)) < 1e-6f);
        // or turned about the heel of the hand: that stays where it was, the wrist near it
        const Matrix4 heeled = Wrist::Eased(hand, wrist, arm, Wrist::Bend, Wrist::HeelAlong, Wrist::HeelThick);
        CHECK(bend(heeled) < Wrist::Bend + 0.03f);
        const Vector3 heel = wrist + Vector3(Wrist::HeelAlong * turned, -Wrist::HeelThick, 0);
        CHECK(heeled.FastTransform(heel).Distance(hand.FastTransform(heel)) < 1e-4f);
        CHECK(heeled.FastTransform(wrist).Distance(hand.FastTransform(wrist)) < 0.05f);
    }
}

TEST_CASE("a glove's cuff stays over the sleeve, the sleeve's end in under it", "[glovecuff]")
{
    using Poseidon::GloveCuff::Overlap;
    using Poseidon::GloveCuff::Over;
    // along +x, the wrist at 0: a sleeve tube r 5 cm from -0.15 to -0.02, the
    // glove from 0.08 up to its end at -0.05, r 4.5 cm there (inside the sleeve)
    std::vector<Vector3> pos;
    std::vector<float> hand, arm;
    std::vector<std::vector<int>> faces;
    const auto ring = [&](float x, float r, float h, float f)
    {
        const int at = static_cast<int>(pos.size());
        for (int k = 0; k < 8; k++)
        {
            const float a = k * 0.785398f;
            pos.emplace_back(x, r * std::cos(a), r * std::sin(a));
            hand.push_back(h);
            arm.push_back(f);
        }
        return at;
    };
    const int s0 = ring(-0.15f, 0.05f, 0, 1), s1 = ring(-0.08f, 0.05f, 0, 1), s2 = ring(-0.03f, 0.05f, 0, 1);
    const int g0 = ring(-0.05f, 0.045f, 1, 0), g1 = ring(0.08f, 0.04f, 1, 0);
    for (const auto& [a, b] : {std::pair{s0, s1}, std::pair{s1, s2}, std::pair{g0, g1}})
    {
        for (int k = 0; k < 8; k++)
        {
            faces.push_back({a + k, a + (k + 1) % 8, b + (k + 1) % 8, b + k});
        }
    }
    const std::vector<Vector3> out = Overlap(pos, hand, arm, faces, Vector3(0, 0, 0), Vector3(1, 0, 0));
    for (int k = 0; k < 8; k++)
    {
        const Vector3 cuff = pos[g0 + k] + out[g0 + k];
        CHECK(std::hypot(cuff.Y(), cuff.Z()) == Approx(0.05f + Over).margin(1e-4));
        CHECK(out[g1 + k].Size() == 0);
        CHECK(out[s0 + k].Size() == 0);
        for (const int s : {s1, s2})
        {
            const Vector3 in = pos[s + k] + out[s + k];
            // (inside its flat sides too: an eighth of the way round between two corners)
            CHECK(std::hypot(in.Y(), in.Z()) <= (s == s2 ? (0.05f + Over) * std::cos(0.3927f) : 0.05f) + 1e-4f);
            CHECK((s == s1 || in.X() > -0.05f));
        }
    }
    // the sleeve's end: drawn back to just inside the glove's
    CHECK((pos[s2] + out[s2]).X() < -0.04f);

    // a glove that ends inside the sleeve stays in there
    for (int k = 0; k < 8; k++)
    {
        pos[g0 + k] = Vector3(-0.05f, 0.035f * std::cos(k * 0.785398f), 0.035f * std::sin(k * 0.785398f));
        pos[g1 + k] = Vector3(-0.035f, 0.048f * std::cos(k * 0.785398f), 0.048f * std::sin(k * 0.785398f));
    }
    const std::vector<Vector3> under = Overlap(pos, hand, arm, faces, Vector3(0, 0, 0), Vector3(1, 0, 0));
    for (int k = 0; k < 8; k++)
    {
        const Vector3 in = pos[g1 + k] + under[g1 + k];
        CHECK(std::hypot(in.Y(), in.Z()) < 0.045f);
        CHECK(under[s2 + k].Size() == 0);
    }
}

TEST_CASE("the belt-fed gun's hand is further right and lower", "[magazinegrip][beltreload]")
{
    // the model's axes: back +x, up +y, right +z
    const Vector3 by = MagazineGripping::BeltFront::Aside(Vector3(1, 0, 0));
    CHECK(by.X() == Approx(0).margin(1e-6));
    CHECK(by.Y() < -0.01f);
    CHECK(by.Z() > 0.01f);
}

TEST_CASE("a hung elbow stays down and out wherever the hand goes", "[magazinegrip]")
{
    using namespace MagazineGripping;
    const Vector3 out(1, 0, 0);
    // the hand from ahead down to the vest, across the body and up over the weapon
    const Vector3 way[] = {{0, 0, 1}, {0.1f, -0.9f, 0.3f}, {-0.4f, -0.8f, 0.2f}, {-0.7f, -0.2f, 0.5f}, {-0.5f, 0.5f, 0.6f}, {0.1f, 0.1f, 1}};
    Vector3 was(0, 0, 0);
    for (int leg = 0; leg + 1 < 6; leg++)
    {
        for (float f = 0; f < 1; f += 0.02f)
        {
            const Vector3 reach = (way[leg] * (1 - f) + way[leg + 1] * f).Normalized();
            const Vector3 side = Wrist::Hung(Vector3(0, 0, 0), reach, out, 1);
            INFO("leg " << leg << " at " << f);
            CHECK(side.Size() == Approx(1).margin(1e-3));
            CHECK(std::fabs(side.DotProduct(reach)) < 1e-3f);
            CHECK(side.DotProduct(out) - side.Y() > 0.3f);
            if (leg + f > 0)
            {
                CHECK(side.DotProduct(was) > 0.97f); // (no more than 14 degrees in a step)
            }
            was = side;
        }
    }
    const Vector3 up(0, 1, 0);
    CHECK(Wrist::Hung(up, Vector3(0, 0, 1), out, 0).Distance(up) < 1e-6f);
}
