#include <catch2/catch_test_macros.hpp>

#include <Poseidon/Graphics/Rendering/Effects/BlastHalo.hpp>

using namespace Poseidon::BlastHalo;

TEST_CASE("A blast's halo spreads and is gone at the end of its run", "[effects][blasthalo]")
{
    float last = -1;
    for (int i = 0; i <= 10; i++)
    {
        const float r = Radius(30, i * 0.1f);
        CHECK(r > last);
        last = r;
    }
    CHECK(Radius(30, 0) == 0);
    CHECK(Radius(30, 1) == 30);
    CHECK(Radius(30, 0.5f) > 15); // (fast at first)
    CHECK(Fade(0) == 1);
    CHECK(Fade(0.5f) < 0.5f);
    CHECK(Fade(1) == 0);
}

TEST_CASE("A blast's halo does not show from inside it", "[effects][blasthalo]")
{
    CHECK(Outside(10, 20) == 0);
    CHECK(Outside(20, 20) == 0);
    CHECK(Outside(100, 20) == 1);
    CHECK(Outside(5, 0) == 0);
}

TEST_CASE("Halos over, or from after a loaded save, are taken off the list", "[effects][blasthalo]")
{
    const float eye[3] = {0, 2, 0};
    const auto at = [](float start)
    {
        Halo h;
        h.pos[0] = 200;
        h.radius = 30;
        h.seconds = 0.8f;
        h.start = start;
        return h;
    };
    std::vector<Halo> halos = {at(10), at(5), at(90)};
    const auto day = Draw(halos, eye, 10.2f, 0);
    REQUIRE(day.size() == 1);
    CHECK(halos.size() == 1);
    CHECK(day[0].radius > 0);
    CHECK(day[0].alpha < DayAlpha);
    const auto night = Draw(halos, eye, 10.2f, 1);
    REQUIRE(night.size() == 1);
    CHECK(night[0].alpha < day[0].alpha);
    CHECK(Draw(halos, eye, 11, 0).empty());
    CHECK(halos.empty());
}
