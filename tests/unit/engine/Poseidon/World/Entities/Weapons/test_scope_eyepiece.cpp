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
