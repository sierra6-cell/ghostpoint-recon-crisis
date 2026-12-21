#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Terrain/OvercastTone.hpp>

using namespace Poseidon;

namespace
{
struct Shade
{
    float r = 0, g = 0, b = 0, a = 1;
    Shade(float r_, float g_, float b_, float a_ = 1) : r(r_), g(g_), b(b_), a(a_) {}
    float R() const { return r; }
    float G() const { return g; }
    float B() const { return b; }
    float A() const { return a; }
};

// the horizon under it by day, the overcast picture's own colour there 165 165 156
Shade Horizon(const OvercastTone& t, const Shade& sun)
{
    const float pic[3] = {165 / 255.0f, 165 / 255.0f, 156 / 255.0f};
    const Shade light = Overcast::Light(t, sun);
    const Shade m = Overcast::Mul(t, light), a = Overcast::Add(t, light);
    return Shade(pic[0] * m.r + a.r, pic[1] * m.g + a.g, pic[2] * m.b + a.b);
}
const Shade Noon(0.975f, 0.975f, 1.0f);
} // namespace

TEST_CASE("A clear or partly clouded sky keeps its colours, winter or summer", "[overcast-tone]")
{
    for (float overcast : {-1.0f, 0.0f, 0.3f, 0.5f})
    {
        for (float snow : {0.0f, 1.0f})
        {
            const OvercastTone t = Overcast::Tone(overcast, snow, snow);
            const Shade light = Overcast::Light(t, Noon);
            CHECK(light.r == Noon.r);
            CHECK(light.b == Noon.b);
            for (int i = 0; i < 3; i++)
            {
                CHECK(t.mul[i] == 1);
                CHECK(t.add[i] == 0);
            }
        }
    }
}

TEST_CASE("A rain sky is a cool grey, whiter with snow about", "[overcast-tone]")
{
    const Shade rain = Horizon(Overcast::Tone(0.9f, 0, 0), Noon);
    CHECK(rain.b > rain.g);
    CHECK(rain.g > rain.r);
    CHECK(rain.b - rain.r < 0.1f); // (grey still, not blue)
    const Shade winter = Horizon(Overcast::Tone(0.9f, 1, 0), Noon);
    CHECK(winter.r > rain.r + 0.1f);
    CHECK(winter.b > winter.r);
    CHECK(winter.b - winter.r < rain.b - rain.r + 0.01f);
    CHECK(winter.b < 0.9f);
    // (snow falling on bare ground whitens it as well)
    CHECK(Horizon(Overcast::Tone(0.9f, 0, 1), Noon).r > rain.r + 0.1f);
}

TEST_CASE("A closed sky loses most of a low sun's red, and is dark at night", "[overcast-tone]")
{
    const OvercastTone t = Overcast::Tone(1, 1, 1);
    const Shade red = Overcast::Light(t, Shade(0.6f, 0.3f, 0.2f));
    CHECK(red.r - red.b < 0.2f);
    CHECK(red.r > red.b);
    CHECK(Horizon(t, Shade(0.02f, 0.02f, 0.03f)).b < 0.05f);
}
