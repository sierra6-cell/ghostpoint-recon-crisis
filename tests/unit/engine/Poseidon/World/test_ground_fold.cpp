#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Scene/GroundFold.hpp>

#include <random>

using namespace Poseidon;

namespace
{
// the ground as ForestPlain::Animate bent each point to it
double Ground(double x, double z, double y00, double y01, double y10, double y11)
{
    return x <= 1 - z ? y00 + (y10 - y00) * z + (y01 - y00) * x : y10 + (y01 - y11) - (y10 - y11) * x - z * (y01 - y11);
}
} // namespace

TEST_CASE("A folded forest block stands where bending every point put it", "[scene][forest]")
{
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> height(0, 25), off(-3, 3), inside(-30, 30), up(-8, 12);
    constexpr float cell = 50, centre = 7.5f;
    for (int n = 0; n < 200; n++)
    {
        const int cx = static_cast<int>(rng() % 500), cz = static_cast<int>(rng() % 500);
        const float y00 = height(rng), y01 = height(rng), y10 = height(rng), y11 = height(rng);
        // (turned by quarters as well: some blocks are)
        Matrix4 at = MIdentity;
        const int turn = n % 4;
        const float c = turn == 0 ? 1.0f : turn == 2 ? -1.0f : 0.0f, s = turn == 1 ? 1.0f : turn == 3 ? -1.0f : 0.0f;
        at(0, 0) = c, at(0, 2) = s, at(2, 0) = -s, at(2, 2) = c;
        at.SetPosition(Vector3(cx * cell + 25 + off(rng), 100 + off(rng), cz * cell + 25 + off(rng)));
        const GroundFold fold = GroundFold::Make(at, y00, y01, y10, y11, cx, cz, cell, centre);
        for (int i = 0; i < 50; i++)
        {
            const Vector3 p(inside(rng), up(rng), inside(rng));
            const Vector3 was = at.FastTransform(p), is = fold.Place(p);
            const double want = p.Y() + centre + Ground(was.X() / cell - cx, was.Z() / cell - cz, y00, y01, y10, y11);
            REQUIRE(std::fabs(is.X() - was.X()) < 0.01);
            REQUIRE(std::fabs(is.Z() - was.Z()) < 0.01);
            REQUIRE(std::fabs(is.Y() - want) < 0.02);
        }
    }
}
