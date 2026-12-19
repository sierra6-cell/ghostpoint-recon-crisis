#include <catch2/catch_test_macros.hpp>

#include <Poseidon/World/EarlyLoad.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

using namespace Poseidon::EarlyLoad;

TEST_CASE("Early loading: each part can be left out to compare", "[world][earlyload]")
{
    CHECK(Enabled(What::Wrecks, ""));
    CHECK_FALSE(Enabled(What::Wrecks, "textures,WRECKS"));
    CHECK(Enabled(What::Ground, "textures,wrecks"));
    CHECK_FALSE(Enabled(What::Ground, "all"));
}

TEST_CASE("Early loading: a wreck's parts are found by its model's name", "[world][earlyload]")
{
    CHECK(ModelKey("gr\\w\\M2A2.p3d") == "m2a2");
    CHECK(ModelKey("t72") == "t72");
    const std::vector<std::string> keys = {"t72", "m2a2"};
    CHECK(IsWreckPartOf("GR_Wreck_t72_Turret", keys));
    CHECK(IsWreckPartOf("GR_Wreck_M2A2_P_door", keys));
    CHECK_FALSE(IsWreckPartOf("GR_Wreck_t72b_Turret", keys));
    CHECK_FALSE(IsWreckPartOf("GR_Wreck_t72", keys));
    CHECK_FALSE(IsWreckPartOf("T72", keys));
}

TEST_CASE("Early loading: the ground round the camera and where it goes, nearest first", "[world][earlyload]")
{
    std::vector<Cell> cells;
    GroundWanted(cells, 1000, 1000, 1500, 1000, 800, 400);
    REQUIRE_FALSE(cells.empty());
    CHECK(cells[0].x == 3); // (the cell 1500 is in)
    CHECK(cells[0].z == 2);
    CHECK(std::is_sorted(cells.begin(), cells.end(),
                         [](const Cell& a, const Cell& b) { return a.distance2 < b.distance2; }));
    // every point seen from either place lies in one
    for (const float from : {1000.0f, 1500.0f})
    {
        for (const auto& [dx, dz] : {std::pair{799.0f, 0.0f}, {-799.0f, 0.0f}, {0.0f, 799.0f}, {560.0f, -560.0f}})
        {
            const int x = static_cast<int>(std::floor((from + dx) / 400)), z = static_cast<int>(std::floor((1000 + dz) / 400));
            CHECK(std::any_of(cells.begin(), cells.end(), [&](const Cell& c) { return c.x == x && c.z == z; }));
        }
    }
}

TEST_CASE("Early loading: looks no further ahead than its limit", "[world][earlyload]")
{
    float x = 0, z = 0;
    Ahead(x, z, 10, 0, 5, 500);
    CHECK(x == 50);
    x = z = 0;
    Ahead(x, z, 0, -300, 5, 500);
    CHECK(std::abs(z + 500) < 0.1f);
    CHECK(x == 0);
}
