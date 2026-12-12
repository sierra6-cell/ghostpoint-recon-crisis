#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/DoubleMagazine.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace Poseidon;
using Catch::Approx;
using Foundation::Matrix4;
using Foundation::Vector3;

// a lopsided magazine, some points double as where a model's UVs split
static std::vector<Vector3> Pair()
{
    return {Vector3(-0.09f, -0.17f, -0.02f), Vector3(-0.05f, -0.18f, 0.0f), Vector3(0.027f, 0.04f, -0.02f),
            Vector3(-0.02f, 0.037f, 0.0f),   Vector3(-0.09f, -0.17f, -0.02f), Vector3(0.04f, 0.01f, -0.04f),
            Vector3(-0.03f, -0.09f, 0.004f)};
}

static void CheckLands(const DoubleMagazine::Move& move, const std::vector<Vector3>& first,
                       const std::vector<Vector3>& second, float sign)
{
    const Matrix4 there = move.At(1, sign);
    for (const Vector3& p : first)
    {
        float nearest = 1;
        for (const Vector3& q : second)
        {
            nearest = std::min(nearest, there.FastTransform(p).Distance2(q));
        }
        CHECK(std::sqrt(nearest) < 1e-3f);
        CHECK(move.At(0, sign).FastTransform(p).Distance2(p) < 1e-9f);
    }
}

TEST_CASE("A double magazine moved across is found as a move", "[weapon][doublemag]")
{
    const auto first = Pair();
    std::vector<Vector3> second;
    for (const Vector3& p : first)
    {
        second.push_back(p + Vector3(0, -0.011f, 0.023f));
    }
    std::reverse(second.begin(), second.end()); // (in any order)
    const DoubleMagazine::Move move = DoubleMagazine::Find(first, second);
    REQUIRE(move.found);
    CHECK_FALSE(move.turns);
    CHECK((move.to - move.from).Z() == Approx(0.023f).margin(1e-5));
    CheckLands(move, first, second, 1);
}

TEST_CASE("A double magazine taped the other way up is found as a half turn", "[weapon][doublemag]")
{
    const auto first = Pair();
    // the AK-74's: half round an axis forward and up
    const Vector3 axis(-0.918f, 0.397f, 0), middle(-0.03f, -0.06f, -0.01f), shift(0.002f, -0.002f, 0.001f);
    const Vector3 a = axis * (1 / std::sqrt(axis.SquareSize()));
    std::vector<Vector3> second;
    for (const Vector3& p : first)
    {
        const Vector3 d = p - middle;
        second.push_back(a * (2 * a.DotProduct(d)) - d + middle + shift);
    }
    std::rotate(second.begin(), second.begin() + 3, second.end());
    const DoubleMagazine::Move move = DoubleMagazine::Find(first, second);
    REQUIRE(move.found);
    REQUIRE(move.turns);
    CHECK(move.angle == Approx(3.14159f).margin(0.01));
    CHECK(std::fabs(move.axis.DotProduct(a)) == Approx(1).margin(1e-3));
    CheckLands(move, first, second, 1);
    CheckLands(move, first, second, -1); // (either way round ends the same)
}

TEST_CASE("A turn short of half goes its own way round", "[weapon][doublemag]")
{
    const auto first = Pair();
    DoubleMagazine::Move made;
    made.turns = true;
    made.axis = Vector3(0, 0, 1);
    made.angle = 1.2f;
    made.from = Vector3(0, 0, 0);
    made.to = Vector3(0.01f, 0, 0);
    std::vector<Vector3> second;
    for (const Vector3& p : first)
    {
        second.push_back(made.At(1).FastTransform(p));
    }
    const DoubleMagazine::Move move = DoubleMagazine::Find(first, second);
    REQUIRE(move.turns);
    CHECK(move.angle == Approx(1.2f).margin(1e-3));
    CheckLands(move, first, second, 1);
}

TEST_CASE("Without two positions there is no move", "[weapon][doublemag]")
{
    CHECK_FALSE(DoubleMagazine::Find({}, Pair()).found);
    CHECK_FALSE(DoubleMagazine::Find(Pair(), {}).found);
}
