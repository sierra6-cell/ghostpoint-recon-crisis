#include <Poseidon/World/Entities/Vehicles/Air/MfdPages.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <fstream>

using namespace Poseidon::MfdPages;
using Catch::Approx;

namespace
{
Flight Cruise()
{
    Flight f;
    f.pitch = -4, f.roll = 12, f.heading = 352, f.knots = 118, f.radarFeet = 164, f.baroFeet = 742, f.climb = 420;
    f.torque = 0.71f, f.rotor = 1, f.fuel = 0.83f, f.rounds = 1840, f.aboard = 8, f.seats = 13;
    return f;
}

bool Has(const Page& page, Ink ink)
{
    return std::any_of(page.begin(), page.end(), [&](const Patch& s) { return s.ink == ink; });
}

// how much of the page's attitude window a colour fills
float Area(const Page& page, Ink ink)
{
    float sum = 0;
    for (const Patch& s : page)
    {
        for (size_t i = 0; s.ink == ink && i < s.points.size(); i++)
        {
            const Pt a = s.points[i], b = s.points[(i + 1) % s.points.size()];
            sum += (a.x * b.y - b.x * a.y) / 2;
        }
    }
    return std::fabs(sum);
}
} // namespace

TEST_CASE("MFD pages: the horizon falls as the nose rises and turns against the roll", "[mfd]")
{
    Flight f;
    CHECK(OnAttitude(f, 0, 0).y == Approx(AttY));
    f.pitch = 10;
    CHECK(OnAttitude(f, 0, 0).y == Approx(AttY + 10 * PerDegree));
    CHECK(OnAttitude(f, 0, 10).y == Approx(AttY)); // (the mark ten degrees up at the aircraft)
    f.pitch = 0;
    f.roll = 30; // (the right side down: the horizon's right end up)
    CHECK(OnAttitude(f, 40, 0).y < AttY - 15);
    CHECK(OnAttitude(f, -40, 0).y > AttY + 15);
}

TEST_CASE("MFD pages: sky over the horizon, ground under it, the window full", "[mfd]")
{
    const float window = (AttX1 - AttX0) * (AttY1 - AttY0);
    Flight f;
    CHECK(Area(FlightPage(f), Ink::Sky) == Approx(window / 2).margin(1));
    CHECK(Area(FlightPage(f), Ink::Ground) == Approx(window / 2).margin(1));
    f.pitch = 60; // (nothing but sky; nose down, nothing but ground)
    CHECK(Area(FlightPage(f), Ink::Sky) == Approx(window).margin(1));
    CHECK_FALSE(Has(FlightPage(f), Ink::Ground));
    f.pitch = -60;
    CHECK(Area(FlightPage(f), Ink::Ground) == Approx(window).margin(1));
    f.pitch = 5, f.roll = 180; // (upside down: the sky below)
    CHECK(Area(FlightPage(f), Ink::Sky) + Area(FlightPage(f), Ink::Ground) == Approx(window).margin(1));
}

TEST_CASE("MFD pages: everything stays on its page", "[mfd]")
{
    Flight f = Cruise();
    for (const float extreme : {-1.0f, 0.0f, 1.0f})
    {
        f.pitch = 89 * extreme, f.roll = 179 * extreme, f.heading = 180 * extreme, f.climb = 9000 * extreme;
        f.knots = 199, f.torque = 1.6f, f.rounds = 4000, f.radarFeet = 1499, f.baroFeet = 9990;
        for (const Page& page : {FlightPage(f), SystemsPage(f)})
        {
            for (const Patch& s : page)
            {
                CHECK(s.points.size() >= 3);
                for (const Pt& p : s.points)
                {
                    CHECK((p.x >= -0.5f && p.x <= Width + 0.5f && p.y >= -0.5f && p.y <= Height + 0.5f));
                }
            }
        }
    }
}

TEST_CASE("MFD pages: figures and warnings", "[mfd]")
{
    CHECK(HeadingOf(359.7f) == 0);
    CHECK(HeadingOf(-10) == 350);
    CHECK(TorqueInk(0.7f) == Ink::Green);
    CHECK(TorqueInk(1.2f) == Ink::Red);
    CHECK(FuelInk(0.05f) == Ink::Red);
    CHECK(std::string(StateText(0)) == "OK");
    CHECK(std::string(StateText(0.95f)) == "FAIL");
    Flight f = Cruise();
    CHECK(StateInk(f.engineHit) == Ink::Green);
    const Page whole = SystemsPage(f);
    CHECK_FALSE(Has(whole, Ink::Yellow));
    f.tailRotorHit = 0.5f;
    CHECK(Has(SystemsPage(f), Ink::Yellow));
    // (every character used has strokes)
    for (const char c : std::string("0123456789-%/ABCDEFGIKLMNOPQRSTUVWXY"))
    {
        CAPTURE(c);
        CHECK(Glyph(c)[0] != 0);
    }
}

// (MFD_DUMP=<file>: the pages' shapes, to look at them drawn)
TEST_CASE("MFD pages: written out", "[mfd]")
{
    const char* path = std::getenv("MFD_DUMP");
    if (!path)
    {
        return;
    }
    std::ofstream out(path);
    Flight hurt = Cruise();
    hurt.pitch = 9, hurt.roll = -28, hurt.radarFeet = 38, hurt.climb = -1700, hurt.fuel = 0.18f, hurt.tailRotorHit = 0.5f;
    hurt.engineOut = true, hurt.torque = 1.05f, hurt.rounds = 0;
    int n = 0;
    for (const Page& page : {FlightPage(Cruise()), SystemsPage(Cruise()), FlightPage(hurt), SystemsPage(hurt)})
    {
        for (const Patch& s : page)
        {
            out << n << ' ' << static_cast<int>(s.ink);
            for (const Pt& p : s.points)
            {
                out << ' ' << p.x << ' ' << p.y;
            }
            out << '\n';
        }
        n++;
    }
    CHECK(out.good());
}
