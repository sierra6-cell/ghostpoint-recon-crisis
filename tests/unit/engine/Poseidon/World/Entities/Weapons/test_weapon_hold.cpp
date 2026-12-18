#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/WeaponHold.hpp>

#include <vector>

using namespace Poseidon;
using namespace Poseidon::WeaponHold;
using Catch::Approx;

TEST_CASE("a stock is held from below, ahead of its end", "[weapons][hold]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Vector3 back(turned, 0, 0);
        std::vector<Vector3> points;
        for (int i = 0; i <= 30; i++) // the gun, then its stock, lower to the end
        {
            const float x = -0.6f + i * 0.035f;
            for (const float z : {-0.02f, 0.02f})
            {
                points.push_back(Vector3(turned * x, 0.06f, z));
                points.push_back(Vector3(turned * x, x > 0.2f ? -0.02f : 0.0f, z));
            }
        }
        points.push_back(Vector3(turned * 0.37f, -0.2f, 0.09f)); // (something off to its side)
        const Stock stock = FindStock(points.data(), static_cast<int>(points.size()), back);
        REQUIRE(stock.found);
        CHECK(stock.under.DotProduct(back) == Approx(0.45f - FromEnd).margin(1e-4));
        CHECK(stock.under.Y() == Approx(-0.02f));

        const Vector3 wrist(0.638f, 1.42f, 0.071f);
        const Matrix4 hand = UnderStock(stock.under, back, MIdentity, wrist);
        const Vector3 right = back.CrossProduct(Vector3(0, 1, 0)), at = hand.FastTransform(wrist);
        CHECK(at.Y() < stock.under.Y());         // under it
        CHECK(at.DotProduct(right) < -0.05f);    // from his left
        CHECK(at.Distance(stock.under) < 0.13f); // and on it
    }
    CHECK_FALSE(FindStock(nullptr, 0, Vector3(1, 0, 0)).found);
}

TEST_CASE("the box is held from below", "[weapons][hold]")
{
    BeltReload::Place at;
    at.back = Vector3(1, 0, 0);
    at.box = Vector3(-0.04f, -0.035f, 0);
    at.boxLow = -0.09f;
    const Vector3 wrist(-0.638f, 1.42f, 0.071f);
    const Vector3 held = UnderBox(at, MIdentity, wrist).FastTransform(wrist);
    CHECK(held.Y() < at.boxLow);
    CHECK(held.Distance(Vector3(at.box.X(), at.boxLow, 0)) < 0.13f);
}

TEST_CASE("a hold is taken up and left again in its time", "[weapons][hold]")
{
    float share = 0;
    for (int i = 0; i < 20; i++)
    {
        share = Step(share, true, 0.02f);
    }
    CHECK(share == 1);
    share = Step(share, false, 0.035f);
    CHECK(share == Approx(0.9f));
}
