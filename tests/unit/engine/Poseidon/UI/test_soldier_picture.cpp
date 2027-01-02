// The casualty's picture on the treatment screen (UI/SoldierPicture.hpp).
#include <catch2/catch_test_macros.hpp>

#include <Poseidon/UI/SoldierPicture.hpp>

#include <cmath>

using namespace Poseidon;
using namespace Poseidon::Casualty;
using namespace Poseidon::SoldierPicture;

namespace
{
const Region All[] = {Region::Head, Region::Face, Region::Neck, Region::Chest, Region::Abdomen, Region::Groin, Region::Shoulder,
                      Region::UpperArm, Region::Forearm, Region::Hand, Region::Thigh, Region::Calf, Region::Foot};

bool Sided(Region r)
{
    return r >= Region::Shoulder || r == Region::Chest;
}

Mesh Figure()
{
    Mesh mesh = PlainFigure();
    REQUIRE(Normalize(mesh));
    return mesh;
}

Vec HandOf(const Mesh& mesh, Side side)
{
    Vec sum;
    int n = 0;
    for (const auto& v : mesh.vertices)
    {
        if (v.place.region == Region::Hand && v.place.side == side)
        {
            sum.x += v.at.x, sum.y += v.at.y, sum.z += v.at.z, n++;
        }
    }
    return {sum.x / n, sum.y / n, sum.z / n};
}
} // namespace

TEST_CASE("a click on a place of the soldier's picture gives that place", "[casualty][soldierpicture]")
{
    const Picture picture = Render(Figure(), 600);
    REQUIRE(picture.Valid());
    for (const Region region : All)
    {
        for (const Side side : {Side::Left, Side::Right})
        {
            const Place place{region, Sided(region) ? side : Side::Middle};
            const Point p = PointOf(picture, place);
            Place clicked;
            CAPTURE(int(region), int(side), p.x, p.y);
            REQUIRE(PlaceAt(picture, p, clicked));
            CHECK(clicked.region == region);
            if (Sided(region))
            {
                CHECK(clicked.side == side);
                CHECK((side == Side::Left ? p.x > 0 : p.x < 0));
            }
        }
    }
    Place beside;
    CHECK_FALSE(PlaceAt(picture, {0.2f, 0.9f}, beside));
}

TEST_CASE("his head is at the left of the picture and his left side up", "[casualty][soldierpicture]")
{
    const Picture picture = Render(Figure(), 600);
    const auto x = [&](Point p) { return picture.headX + p.y * picture.length; };
    const auto y = [&](Point p) { return picture.midY - p.x * picture.length; };
    CHECK(x(PointOf(picture, {Region::Head, Side::Middle})) < x(PointOf(picture, {Region::Foot, Side::Left})));
    CHECK(y(PointOf(picture, {Region::Hand, Side::Left})) < y(PointOf(picture, {Region::Hand, Side::Right})));
}

TEST_CASE("arms held out or forward are laid beside him", "[casualty][soldierpicture]")
{
    for (const bool forward : {false, true})
    {
        Mesh mesh = PlainFigure();
        for (auto& v : mesh.vertices)
        {
            if (v.arm > 0)
            {
                // straight out from the shoulder, or straight ahead
                const float side = v.at.x > 0 ? 1.0f : -1.0f, along = v.at.y - 0.2f;
                v.at = forward ? Vec{v.at.x * 0.3f + side * 0.08f, 0.2f + v.at.z, along} : Vec{side * (0.1f + along), 0.2f + v.at.z, 0};
            }
        }
        REQUIRE(Normalize(mesh));
        LayArms(mesh);
        for (const Side side : {Side::Left, Side::Right})
        {
            const Vec hand = HandOf(mesh, side);
            CAPTURE(forward, int(side), hand.x, hand.y, hand.z);
            CHECK(hand.y > 0.4f);
            CHECK(std::fabs(hand.x) < 0.33f);
            CHECK((side == Side::Left ? hand.x > 0.08f : hand.x < -0.08f));
            CHECK(std::fabs(hand.z) < 0.1f);
        }
    }
}

TEST_CASE("a model in metres with other places missing still has every wound on him", "[casualty][soldierpicture]")
{
    // (Ghost Recon's soldiers have no shoulder of their own)
    Mesh mesh = PlainFigure();
    for (auto& v : mesh.vertices)
    {
        v.at = {v.at.x * 1.8f + 3, v.at.y * 1.8f - 1.8f, v.at.z * 1.8f};
        v.place.region = v.place.region == Region::Shoulder ? Region::UpperArm : v.place.region;
    }
    REQUIRE(Normalize(mesh));
    const Picture picture = Render(mesh, 600);
    Place clicked;
    const Point shoulder = PointOf(picture, {Region::Shoulder, Side::Right});
    REQUIRE(PlaceAt(picture, shoulder, clicked));
    CHECK(clicked.region == Region::UpperArm);
    CHECK(clicked.side == Side::Right);
    CHECK(shoulder.y < PointOf(picture, {Region::UpperArm, Side::Right}).y);

    Mesh none;
    CHECK_FALSE(Normalize(none));
    CHECK_FALSE(Render(none, 600).Valid());
}

TEST_CASE("blood and a tourniquet show on his picture, and it is painted again for them", "[casualty][soldierpicture]")
{
    const Picture picture = Render(Figure(), 600);
    State state;
    const uint32_t whole = PaintKey(state, false);
    Injury injury;
    injury.place = {Region::Thigh, Side::Left};
    injury.kind = Kind::Artery;
    injury.minutes = 4;
    state.injuries.push_back(injury);
    const uint32_t hit = PaintKey(state, false);
    CHECK(hit != whole);
    state.injuries[0].found = true; // (only a ring over it)
    CHECK(PaintKey(state, false) == hit);

    const auto pixel = [&](const std::vector<uint8_t>& rgba, Point p)
    {
        const int x = int(picture.headX + p.y * picture.length), y = int(picture.midY - p.x * picture.length);
        return &rgba[(size_t(y) * picture.width + x) * 4];
    };
    const Point p = WoundPoint(picture, state, 0);
    const Point beside{p.x, p.y + 0.012f};
    const std::vector<uint8_t> bloody = Paint(picture, state, false);
    CHECK(pixel(bloody, beside)[0] > 2 * pixel(bloody, beside)[1]);
    state.injuries[0].tourniquet = true;
    CHECK(PaintKey(state, false) != hit);
    CHECK(Paint(picture, state, false) != bloody);
    // nothing is painted beside him
    CHECK(pixel(bloody, {0.2f, 0.9f})[3] == 0);

    // two in one place lie apart
    state.injuries.push_back(injury);
    CHECK(Away(WoundPoint(picture, state, 0), WoundPoint(picture, state, 1)) > 0.02f);
}
