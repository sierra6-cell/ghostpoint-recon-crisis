#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/ScopeEyepiece.hpp>

#include <cmath>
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
        const Matrix4 frame = ScopeEyepiece::Frame(camera, eyepiece, back, 0.04f, -0.02f);
        // the bore along the view, its top up, the right side on the right
        CHECK(frame.Rotate(back * -1.0f).DotProduct(camera.Direction()) == Approx(1).margin(1e-4));
        CHECK(frame.Rotate(Vector3(0, 1, 0)).DotProduct(camera.DirectionUp()) == Approx(1).margin(1e-4));
        CHECK(frame.Rotate(Vector3(0, 0, way)).DotProduct(camera.DirectionAside()) == Approx(1).margin(1e-4));
        // on the screen: the middle and the size asked for
        const float half = ScopeEyepiece::ViewHalfHeight(eyepiece.radius);
        const Vector3 at = frame.FastTransform(eyepiece.centre) - camera.Position();
        const float depth = at.DotProduct(camera.Direction());
        CHECK(at.DotProduct(camera.DirectionAside()) / depth / (2 * half) == Approx(0.04f).margin(1e-3));
        CHECK(at.DotProduct(camera.DirectionUp()) / depth / (2 * half) == Approx(-0.02f).margin(1e-3));
        CHECK(eyepiece.radius / depth / (2 * half) == Approx(ScopeEyepiece::Ring).margin(1e-3));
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
        CHECK(std::abs(lag + 0.012f) < 0.001f);
        return most;
    };
    CHECK(shake(true) < 0.2f * shake(false));
    CHECK(shake(true) < 0.0002f); // (a fifth of a pixel of 1080)
}
