#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/HandlingMotion.hpp>
#include <Poseidon/World/Entities/Weapons/ScopeEyepiece.hpp>
#include <Poseidon/World/Entities/Weapons/SightRaise.hpp>
#include <Poseidon/World/Entities/Weapons/WeaponHandling.hpp>

#include <cmath>
#include <string>
#include <vector>

using namespace Poseidon;
using Catch::Approx;
using Foundation::Matrix4;
using Foundation::Vector3;

namespace
{
// A scope along the bore, its eyepiece an eight-cornered ring; `turned`: the
// model half round, as the engine turns it when it loads it.
std::vector<Vector3> Scope(bool turned)
{
    std::vector<Vector3> points;
    for (int i = 0; i < 8; i++)
    {
        const float a = 0.7853982f * i;
        for (const Vector3& p : {Vector3(0.2f, 0.12f + 0.024f * std::cos(a), -0.02f + 0.024f * std::sin(a)),
                                 Vector3(-0.1f, 0.12f + 0.03f * std::cos(a), -0.02f + 0.03f * std::sin(a))})
        {
            points.push_back(turned ? Vector3(-p.X(), p.Y(), -p.Z()) : p);
        }
    }
    return points;
}
} // namespace

TEST_CASE("a scope's eyepiece is its rear ring, and shows where the eye looks", "[weapons][scope]")
{
    for (const bool turned : {false, true})
    {
        const float way = turned ? -1.0f : 1.0f;
        const Vector3 back(way, 0, 0);
        const auto points = Scope(turned);
        const auto eyepiece = ScopeEyepiece::Find(points.data(), static_cast<int>(points.size()), back);
        CHECK(eyepiece.radius == Approx(0.024f).margin(1e-4));
        CHECK(eyepiece.centre.Distance(Vector3(way * 0.2f, 0.12f, way * -0.02f)) < 1e-4f);

        Matrix4 camera;
        camera.SetIdentity();
        camera.SetDirectionAndUp(Vector3(0.3f, 0.1f, -0.9f), Vector3(0, 1, 0));
        camera.SetPosition(Vector3(100, 20, 300));
        const Matrix4 frame = ScopeEyepiece::Frame(camera, eyepiece, back, 0.04f, -0.02f, 0.38f);
        // the bore along the view, its top up, the right side on the right
        CHECK(frame.Rotate(back * -1.0f).DotProduct(camera.Direction()) == Approx(1).margin(1e-4));
        CHECK(frame.Rotate(Vector3(0, 1, 0)).DotProduct(camera.DirectionUp()) == Approx(1).margin(1e-4));
        CHECK(frame.Rotate(Vector3(0, 0, way)).DotProduct(camera.DirectionAside()) == Approx(1).margin(1e-4));
        // on the screen: the middle and the size asked for
        const float half = ScopeEyepiece::ViewHalfHeight(eyepiece.radius, 0.38f);
        const Vector3 at = frame.FastTransform(eyepiece.centre) - camera.Position();
        const float depth = at.DotProduct(camera.Direction());
        CHECK(at.DotProduct(camera.DirectionAside()) / depth / (2 * half) == Approx(0.04f).margin(1e-3));
        CHECK(at.DotProduct(camera.DirectionUp()) / depth / (2 * half) == Approx(-0.02f).margin(1e-3));
        CHECK(eyepiece.radius / depth / (2 * half) == Approx(0.38f).margin(1e-3));
    }
}

TEST_CASE("only a magnified scope's own part has the eyepiece", "[weapons][scope]")
{
    for (const char* name :
         {"scope", "pso-1", "sight_pso-1", "sight_1p78", "sight_1pn58", "att_optic_acog", "att_optic_anpvs4"})
    {
        CHECK(ScopeEyepiece::IsScope(name));
    }
    for (const char* name : {"scopecover", "scopemount", "sight_okp-7", "att_optic_cco", "att_optic_reflex", "magazine"})
    {
        CHECK_FALSE(ScopeEyepiece::IsScope(name));
    }
}

TEST_CASE("a scope left behind by a turn stays near the middle and comes back", "[weapons][scope]")
{
    float lag = 0;
    for (int i = 0; i < 60; i++)
    {
        lag = ScopeEyepiece::Lag(lag, 8, 1 / 60.0f);
    }
    CHECK(std::abs(lag + ScopeEyepiece::LagMost) < 1e-3f);
    for (int i = 0; i < 60; i++)
    {
        lag = ScopeEyepiece::Lag(lag, 0, 1 / 60.0f);
    }
    CHECK(std::abs(lag) < 1e-3f);
}

TEST_CASE("the gun before the eye holds still far out in the world", "[weapons][scope]")
{
    // a man 9 km out, his view and his gun swaying together by less than the
    // world's places are kept to: the gun stays where it is before his eye
    float most = 0, uncorrected = 0;
    for (int i = 0; i < 400; i++)
    {
        Matrix4 body;
        body.SetIdentity();
        body.SetDirectionAndUp(Vector3(0.6f, 0, 0.8f), Vector3(0, 1, 0));
        body.SetPosition(Vector3(9123.37f, 41.2f, 8877.71f));
        const Vector3 sway(0.002f * std::sin(i * 0.05f), 0.0015f * std::cos(i * 0.031f), 0);
        const Vector3 eye = Vector3(0.03f, 1.62f, 0.05f) + sway, gun = Vector3(0.05f, 1.45f, 0.35f) + sway;
        const Vector3 placed = body.FastTransform(gun), camera = body.FastTransform(eye);
        const Vector3 truly = body.Rotate(Vector3(0.02f, -0.17f, 0.30f));
        const Vector3 off = ScopeEyepiece::ViewCorrection(body, gun, eye, placed, camera);
        most = std::max(most, ((placed - camera) + off).Distance(truly));
        uncorrected = std::max(uncorrected, (placed - camera).Distance(truly));
    }
    CHECK(uncorrected > 0.0003f);
    CHECK(most < 0.00001f);
    // another view than his: left alone
    CHECK(ScopeEyepiece::ViewCorrection(Matrix4(MIdentity), Vector3(0, 1, 0), Vector3(0, 0, 0),
                                        Vector3(5, 5, 5), Vector3(0, 0, 0)).Size() == 0);
}

TEST_CASE("the scope does not shake with the mouse's uneven steps", "[weapons][scope]")
{
    // a steady turn, the mouse's step each frame half as much again or half
    auto shake = [](bool smoothed)
    {
        const float dt = 1 / 60.0f;
        float lag = 0, rate = 0, last = 0, most = 0;
        for (int i = 0; i < 240; i++)
        {
            const float turned = 0.6f * dt * (i % 2 ? 1.5f : 0.5f);
            rate = ScopeEyepiece::TurnRate(rate, turned, dt);
            lag = ScopeEyepiece::Lag(lag, smoothed ? rate : turned / dt, dt);
            if (i > 120)
                most = std::max(most, std::abs(lag - last));
            last = lag;
        }
        CHECK(std::abs(lag + 0.018f) < 0.001f);
        return most;
    };
    CHECK(shake(true) < 0.2f * shake(false));
    CHECK(shake(true) < 0.0002f); // (a fifth of a pixel of 1080)
}

TEST_CASE("the picture fits the lens in a scope's eyecup or its tube", "[weapons][scope]")
{
    for (const bool turned : {false, true})
    {
        const float way = turned ? -1.0f : 1.0f;
        const Vector3 back(way, 0, 0);
        auto points = Scope(turned);
        const auto bare = ScopeEyepiece::Find(points.data(), static_cast<int>(points.size()), back);
        CHECK(bare.lens == 0);
        const float glass = ScopeEyepiece::GlassOf("pso-1");
        CHECK(ScopeEyepiece::Ring(glass, bare) * 0.9239f >= glass); // (its eight sides outside)
        // a tube, 2 mm thick, the lens 19 mm in
        auto tube = points;
        for (int i = 0; i < 16; i++)
        {
            const float a = 0.7853982f * i;
            const Vector3 p(i < 8 ? 0.2f : 0.181f, 0.12f + 0.022f * std::cos(a), -0.02f + 0.022f * std::sin(a));
            tube.push_back(turned ? Vector3(-p.X(), p.Y(), -p.Z()) : p);
        }
        const auto metal = ScopeEyepiece::Find(tube.data(), static_cast<int>(tube.size()), back);
        CHECK(metal.radius == Approx(0.024f).margin(1e-4));
        CHECK(metal.lens == Approx(0.022f).margin(1e-4));
        CHECK(metal.depth == Approx(0.019f).margin(1e-4));
        // drawn so, the lens (further off) is as large as the picture
        const float half = ScopeEyepiece::ViewHalfHeight(metal.radius, ScopeEyepiece::Ring(glass, metal));
        CHECK(metal.lens / (ScopeEyepiece::EyeRelief + metal.depth) / (2 * half) == Approx(glass).margin(1e-3));
        // its edge, and the lens half as large 8 mm in; a lever sticking out near it
        for (int i = 0; i < 8; i++)
        {
            const float a = 0.7853982f * i;
            const Vector3 p(0.192f, 0.12f + 0.012f * std::cos(a), -0.02f + 0.012f * std::sin(a));
            points.push_back(turned ? Vector3(-p.X(), p.Y(), -p.Z()) : p);
        }
        points.push_back(Vector3(way * 0.196f, 0.16f, way * -0.02f));
        const auto cup = ScopeEyepiece::Find(points.data(), static_cast<int>(points.size()), back);
        CHECK(cup.radius == Approx(0.024f).margin(1e-4));
        CHECK(cup.centre.Distance(Vector3(way * 0.2f, 0.12f, way * -0.02f)) < 1e-4f);
        CHECK(cup.lens == Approx(0.012f).margin(1e-4));
        // the cup round the picture, all of it on the screen, the widest one's too
        for (const float shown : {glass, ScopeEyepiece::GlassOf("scope")})
        {
            CHECK(ScopeEyepiece::Ring(shown, cup) * 0.9239f > shown + ScopeEyepiece::Edge);
            CHECK(ScopeEyepiece::Ring(shown, cup) < 0.5f);
        }
    }
}

TEST_CASE("a scope that is no part of its own is found above the bore", "[weapons][scope]")
{
    const Vector3 back(1, 0, 0);
    std::vector<Vector3> points;
    for (int i = 0; i < 20; i++)
    {
        const float a = 0.3141593f * i;
        points.push_back(Vector3(0.26f, 0.107f + 0.019f * std::cos(a), 0.019f * std::sin(a)));
        points.push_back(Vector3(0.10f, 0.107f + 0.016f * std::cos(a), 0.016f * std::sin(a)));
        points.push_back(Vector3(0.50f, -0.05f + 0.03f * std::cos(a), 0.02f * std::sin(a))); // (the stock)
    }
    const auto found = ScopeEyepiece::FindFixed(points.data(), static_cast<int>(points.size()), back, 0.07f);
    CHECK(found.radius == Approx(0.019f).margin(3e-4));
    CHECK(found.centre.Distance(Vector3(0.26f, 0.107f, 0)) < 4e-4f);
    // a carrying handle's corner or two: none
    const Vector3 handle[] = {Vector3(0.5f, 0.1f, -0.03f), Vector3(0.5f, 0.1f, 0.01f), Vector3(0.4f, 0.12f, 0)};
    CHECK(ScopeEyepiece::FindFixed(handle, 3, back, 0.07f).radius == 0);
}

TEST_CASE("only the long-range scopes show more", "[weapons][scope]")
{
    const float usual = ScopeEyepiece::GlassOf("");
    for (const char* name : {"att_optic_acog", "att_optic_anpvs4", "pso-1", "sight_pso-1", "sight_1pn58", "sight_1p78"})
    {
        CHECK(ScopeEyepiece::GlassOf(name) == usual);
    }
    CHECK(ScopeEyepiece::GlassOf("scope") > 1.1f * usual);
    CHECK(ScopeEyepiece::GlassOf("scope") < 0.42f); // (the pictures' painted rings)
}

TEST_CASE("the view moves as the weapon is worked and comes back to the aim", "[weapons][scope]")
{
    using namespace HandlingMotion;
    auto run = [](float seconds, float dt, auto&& push)
    {
        Spring spring;
        float most = 0;
        for (float t = 0; t < seconds; t += dt)
        {
            spring.Step(push(t), dt);
            most = std::max(most, std::hypot(spring.At().right, spring.At().up));
        }
        const float end = std::hypot(spring.At().right, spring.At().up) + std::abs(spring.At().roll);
        CHECK(end < 0.002f);
        return most;
    };
    for (const float dt : {1 / 30.0f, 1 / 60.0f, 1 / 144.0f})
    {
        const float bolt = run(BoltAction::Cycle + 0.4f, dt, [](float t) { return Bolt(BoltAction::AfterShot(t)); });
        const float racked = run(1.2f, dt,
                                 [](float t) {
                                     return Handle(MagazineGripping::BoltHandle::Pulled(t) /
                                                   MagazineGripping::BoltHandle::Travel);
                                 });
        const float flip = run(1.35f + 0.4f, dt, [](float t) { return Flip(t / 1.35f, 0.22f, 0.42f, 0.76f); });
        const float slap = run(1.0f, dt, [](float t) { return Slap(t); });
        for (const float most : {bolt, racked, flip, slap})
        {
            CHECK(most > 0.008f);
            CHECK(most < 0.08f);
        }
    }
}

TEST_CASE("the eye goes to the weapon before the sights, and the zoom waits", "[weapons][scope]")
{
    const float dt = 1 / 60.0f;
    SightRaise raise;
    CHECK_FALSE(raise.Update(false, true, dt));
    int frames = 0, entered = 0;
    float share = 0;
    while (!raise.Update(true, true, dt) && frames < 100)
    {
        CHECK(raise.Share() > share);
        share = raise.Share();
        frames++;
    }
    CHECK(frames * dt == Approx(SightRaise::Time).margin(1.5f * dt));
    entered += raise.Entered();
    float waited = 0;
    while (!raise.MayZoom() && waited < 2)
    {
        raise.Update(true, true, dt);
        entered += raise.Entered();
        waited += dt;
    }
    CHECK(entered == 1);
    CHECK(waited == Approx(SightRaise::ZoomAfter).margin(1.5f * dt));
    // off them: at once, the eye coming back
    CHECK_FALSE(raise.Update(false, true, dt));
    CHECK_FALSE(raise.MayZoom());
    CHECK(raise.Share() > 0.8f);
    // not from his own eyes on foot: at once
    SightRaise direct;
    CHECK(direct.Update(true, false, dt));
    CHECK(direct.Entered());
    CHECK_FALSE(direct.Update(false, false, dt));
    CHECK(direct.Share() == 0);
}

TEST_CASE("a lens cap swung up behind the eyepiece is not taken for it", "[weapons][scope]")
{
    const Vector3 back(1, 0, 0);
    std::vector<Vector3> points;
    for (int i = 0; i < 20; i++)
    {
        const float a = 0.31415927f * i;
        const float x = 0.02f * std::cos(a), y = 0.02f * std::sin(a);
        points.push_back(Vector3(0.200f, 0.15f + y, x));              // the eyepiece's rim
        points.push_back(Vector3(0.100f, 0.15f + 0.9f * y, 0.9f * x)); // the tube
        points.push_back(Vector3(0.198f - 0.4f * y, 0.19f + y, x));    // the cap, leaning over it
    }
    points.push_back(Vector3(0.200f, 0.171f, 0.004f)); // its hinge
    points.push_back(Vector3(0.200f, 0.174f, -0.004f));
    const auto eyepiece = ScopeEyepiece::Find(points.data(), static_cast<int>(points.size()), back);
    CHECK(eyepiece.radius == Approx(0.02f).margin(2e-4));
    CHECK(eyepiece.centre.Distance(Vector3(0.2f, 0.15f, 0)) < 5e-4f);
}

TEST_CASE("the thick rubber eyecups show a little more than the others", "[weapons][scope]")
{
    ScopeEyepiece::Eyepiece cup;
    cup.radius = 0.026f, cup.lens = 0.013f, cup.depth = 0.009f;
    cup.shown = ScopeEyepiece::CupOf("sight_1pn58");
    const float other = ScopeEyepiece::Ring(0.36f, cup);
    CHECK(other == Approx(0.36f + ScopeEyepiece::CupShown));
    for (const char* name : {"pso-1", "sight_pso-1", "att_optic_anpvs4"})
    {
        cup.shown = ScopeEyepiece::CupOf(name);
        CHECK(ScopeEyepiece::Ring(0.36f, cup) == Approx(0.36f + ScopeEyepiece::ThickCupShown));
        CHECK(ScopeEyepiece::Ring(0.36f, cup) < 0.5f); // (all of it on the screen)
    }
}

TEST_CASE("the scope's shadow shows with an ordinary turn and at a walk, never all of it", "[weapons][scope]")
{
    using namespace ScopeEyepiece;
    constexpr float Height = 0.16f, dt = 1.0f / 60; // (a 4x scope's view)
    const auto after = [&](float rate)
    {
        float drift = 0;
        for (int i = 0; i < 60; i++)
        {
            drift = EyeDrift(drift, rate, Height, dt);
        }
        return ShadowOff(ScopeShare * drift, drift);
    };
    // (what it must be off for some of the picture to go dark)
    constexpr float Glass = 0.36f, Shows = Glass - ShadowFrom * Glass;
    CHECK(std::fabs(after(0.06f)) > Shows);
    CHECK(after(0.06f) < 0); // left behind
    CHECK(after(-0.06f) == Approx(-after(0.06f)));
    CHECK(std::fabs(after(0.2f)) > 2 * Shows);
    CHECK(std::fabs(after(20)) < ShadowMost);
    CHECK(std::fabs(after(0.002f)) < Shows); // (steady aim: none)
    CHECK(std::fabs(ShadowOff(KickMost, EyeMost)) < ShadowMost);
    // it settles as he holds still
    float first = EyeFirst[1];
    CHECK(std::fabs(ShadowOff(ScopeShare * first, first)) > 2 * Shows);
    for (int i = 0; i < 36; i++)
    {
        first = EyeDrift(first, 0, Height, dt);
    }
    CHECK(std::fabs(ShadowOff(ScopeShare * first, first)) < Shows);
    // a strong scope (a view 3.4 degrees high) goes about with a slow turn, and stays on the
    // screen with a quick one; held still it wanders a little, with hardly a shadow
    float still = 0, slow = 0, quick = 0;
    for (int i = 0; i < 60; i++)
    {
        slow = EyeDrift(slow, 0.02f, 0.06f, dt);
        quick = EyeDrift(quick, 3, 0.06f, dt);
    }
    for (int i = 0; i < 2000; i++)
    {
        const auto at = Wander(3600 + i * 0.05);
        still = std::max({still, std::fabs(at.first), std::fabs(at.second)});
    }
    CHECK(std::fabs(ScopeShare * slow) > 0.012f);
    CHECK(std::fabs(ScopeShare * quick) < 0.07f);
    CHECK(still > 0.009f);
    CHECK(still < 0.015f);
    float most = 0;
    for (int i = 0; i < 100; i++)
    {
        most = std::max(most, std::fabs(ShadowOff(Stride(0.5f, i / 100.0f).first, 0)));
    }
    CHECK(most > 0.9f * Shows);
    CHECK(Stride(0, 0.2f).first == 0);
}

TEST_CASE("the aim down a narrow scope has the room it has down a wide one", "[weapons][scope]")
{
    // the gun lies 0.021 rad above its aim in the pose, and breathes about it: held to
    // the view, the aim was pushed up by each breath's top and never came back
    constexpr float Off = 0.021f, Half = 0.75f; // (a view's half height, of its field)
    for (const float fov : {0.035f, 0.0875f, 0.125f, 0.25f})
    {
        for (const float breath : {0.006f, 0.030f}) // rested, and winded with a heavy one
        {
            float aim = 0, sum = 0;
            for (int i = 0; i < 4000; i++)
            {
                const float view = aim + Off + breath * std::sin(0.0157079633f * i);
                const float most = fov * Half * WeaponHandling::SightAimRoom(fov);
                aim = view + std::clamp(aim - view, -most, most);
                sum += view - Off;
            }
            CHECK(aim == Approx(0).margin(1e-5));
            CHECK(sum / 4000 == Approx(0).margin(1e-4)); // (it averages out on the aim)
        }
    }
    CHECK(WeaponHandling::SightAimRoom(0.35f) == 1);
    CHECK(WeaponHandling::SightAimRoom(0) == 1);
}

TEST_CASE("a scope with a small exit pupil is dark sooner, a near eyepiece goes about more", "[weapons][scope]")
{
    using namespace ScopeEyepiece;
    const Look sniper = LookOf("scope"), pso = LookOf("sight_pso-1"), acog = LookOf("att_optic_acog");
    CHECK(ShadowBy(sniper) > ShadowBy(pso));
    CHECK(ShadowBy(pso) == Approx(1));
    CHECK(ShadowBy(acog) < ShadowBy(pso));
    CHECK(MoveBy(acog) > MoveBy(pso));
    CHECK(MoveBy(sniper) < MoveBy(pso));
    for (const float drift : {-10.0f, 10.0f}) // some of the picture is always left
    {
        CHECK(std::fabs(ShadowOff(KickMost, drift, ShadowBy(sniper))) <= ShadowMost);
    }
    CHECK(FieldFrom > 1); // (the field's edge out of sight while the eyepiece is in the middle)
}

TEST_CASE("what a scope's lens shows at its rim is all drawn", "[weapons][scope]")
{
    using namespace ScopeEyepiece;
    // (the lens shader's furthest look: its red, bent the most, and the blur's taps)
    const auto furthest = [](float radius, float bend, float blur) { return radius * (1 + bend * 1.4f + 0.004f) + blur; };
    for (const float radius : {0.36f, 0.415f, 0.51f})
    {
        CHECK(SeenRadius(radius, -1, 0) > furthest(radius, 0.08f, 0));
        CHECK(SeenRadius(radius, 0.04f, 0.003f) > furthest(radius, 0.04f * 1.35f, 0.003f));
        CHECK(SeenRadius(radius, 0, 0) > radius);
    }
    // and most of a wide screen is left out
    const float seen = SeenRadius(GlassOf("sight_pso-1") * 1.012f, 0.05f, 0.002f);
    CHECK(H_PI * seen * seen < 0.45f * 16 / 9);
}

TEST_CASE("ScopeEyepiece: binoculars' rear is their rearmost points, the eyepieces", "[weapons][scope]")
{
    // two eyepiece tubes' ends at z -0.09 (x +-0.035, 2 cm round), objectives wider ahead
    std::vector<Vector3> points;
    for (float side : {-1.0f, 1.0f})
    {
        for (int i = 0; i < 8; i++)
        {
            const float a = 6.2831853f * i / 8;
            points.emplace_back(side * 0.035f + 0.01f * std::cos(a), 0.01f * std::sin(a), -0.09f);
            points.emplace_back(side * 0.06f + 0.025f * std::cos(a), 0.025f * std::sin(a), 0.1f);
        }
    }
    const ScopeEyepiece::BinocularRear rear =
        ScopeEyepiece::FindBinocularRear(points.data(), static_cast<int>(points.size()));
    CHECK(rear.centre.X() == Approx(0).margin(1e-5));
    CHECK(rear.centre.Z() == Approx(-0.09f));
    CHECK(rear.across == Approx(0.045f));
    CHECK(rear.up == Approx(0.01f).margin(1e-4));
    CHECK(ScopeEyepiece::FindBinocularRear(nullptr, 0).across == 0);
    // (their eyepieces' outer edges just outside the two rounds; a monocular's round its glass)
    const float metres = ScopeEyepiece::BinocularMetres(rear.across, false, 0.36f);
    CHECK(rear.across / metres > ScopeEyepiece::BinocularApart + ScopeEyepiece::BinocularRound);
    CHECK(rear.across / ScopeEyepiece::BinocularMetres(rear.across, true, 0.36f) == Approx(0.36f * 1.15f));
}

TEST_CASE("ScopeEyepiece: a rangefinder reads whole metres, dashes with nothing in reach", "[weapons][scope]")
{
    char text[8];
    ScopeEyepiece::RangeText(text, 437.6f, 10000);
    CHECK(std::string(text) == " 438");
    ScopeEyepiece::RangeText(text, 9995.2f, 9995);
    CHECK(std::string(text) == "----");
    ScopeEyepiece::RangeText(text, -1, 10000);
    CHECK(std::string(text) == "----");
    ScopeEyepiece::RangeText(text, 9999.4f, 10000);
    CHECK(std::string(text) == "9999");
}
