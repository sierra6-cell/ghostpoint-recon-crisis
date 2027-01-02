#include <catch2/catch_test_macros.hpp>

#include <Poseidon/World/Entities/Infantry/Casualty.hpp>

#include <random>

using namespace Poseidon::Casualty;

namespace
{
struct Dice : Rolls
{
    explicit Dice(unsigned seed) : gen(seed * 2654435761u) {}
    float Next() override { return std::uniform_real_distribution<float>(0, 0.9999f)(gen); }
    std::mt19937 gen;
};

State With(Region region, Side side, Kind kind, float minutes)
{
    State s;
    s.down = true;
    Injury i;
    i.place = {region, side};
    i.kind = kind;
    i.minutes = minutes;
    s.injuries.push_back(i);
    return s;
}

float Die(State s)
{
    float t = 0;
    while (Tick(s, 1) && t < 7200)
    {
        t += 1;
    }
    return t / 60;
}

// what a man at his side does, a step after another; whether he then keeps
bool Treat(State& s, bool bag)
{
    Tool tool;
    Place place;
    Kit his = SoldierKit(), mine = bag ? MedicKit() : SoldierKit();
    for (int n = 0; n < 40 && NextStep(s, his, mine, tool, place); n++)
    {
        REQUIRE(Has(his, mine, tool));
        Spend(his, mine, tool);
        const Result r = Use(s, tool, place);
        REQUIRE(r.helped);
        if (!Tick(s, r.seconds))
        {
            return false;
        }
    }
    return s.condition > 0;
}
} // namespace

TEST_CASE("Casualty: what kills at once", "[casualty]")
{
    Strike s;
    s.place = {Region::Head, Side::Middle};
    CHECK(KillsOutright(s));
    s.place = {Region::Chest, Side::Middle};
    CHECK_FALSE(KillsOutright(s));
    s.hit = 45;
    CHECK(KillsOutright(s));
    s.place = {Region::Thigh, Side::Left};
    CHECK_FALSE(KillsOutright(s));
    s.cause = Cause::Blast;
    s.nearness = 0.8f;
    CHECK(KillsOutright(s));
    s.nearness = 0.3f;
    CHECK_FALSE(KillsOutright(s));
}

TEST_CASE("Casualty: bones, rounds", "[casualty]")
{
    Place p;
    REQUIRE(RegionOfBone("PStehno", p));
    CHECK(p == Place{Region::Thigh, Side::Right});
    REQUIRE(RegionOfBone("LCalf", p));
    CHECK(p == Place{Region::Calf, Side::Left});
    CHECK_FALSE(RegionOfBone("zbran", p));
    CHECK_FALSE(RegionOfBone(nullptr, p));
    CHECK(Refine({Region::Head, Side::Middle}, false, 0.1f).region == Region::Head);
    CHECK(Refine({Region::Head, Side::Middle}, true, 0.1f).region == Region::Face);
    CHECK(CalibreOf("BulletSingleE", 8) == "5.45 mm");
    CHECK(CalibreOf("BulletSingleW", 8) == "5.56 mm");
    CHECK(CalibreOf("Bullet7_6E", 10) == "7.62 mm");
    CHECK(CalibreOf("GR_Bullet50", 45) == "12.7 mm");
    CHECK(CalibreOf("GR_9mmSubsonic", 7) == "9 mm");
}

TEST_CASE("Casualty: untreated times follow the plan", "[casualty]")
{
    const struct
    {
        Region region;
        float lo, hi;
    } rows[] = {{Region::Groin, 2, 4}, {Region::Chest, 8, 15}, {Region::Abdomen, 20, 40}, {Region::Face, 4, 8}};
    for (const auto& row : rows)
    {
        for (unsigned seed = 1; seed < 20; seed++)
        {
            Dice dice(seed);
            State s;
            AddInjuries(s, {Cause::Bullet, {row.region, Side::Middle}, 8, "5.45 mm", 0}, dice);
            REQUIRE(s.injuries.size() == 1);
            const float t = Die(s);
            CHECK(t >= row.lo - 0.1f);
            CHECK(t <= row.hi + 0.1f);
        }
    }
    // a limb: an artery in minutes, or the best part of an hour
    int arteries = 0;
    for (unsigned seed = 1; seed <= 200; seed++)
    {
        Dice dice(seed);
        State s;
        AddInjuries(s, {Cause::Bullet, {Region::Thigh, Side::Left}, 8, "", 0}, dice);
        const bool artery = s.injuries[0].kind == Kind::Artery;
        arteries += artery;
        CHECK((artery ? Die(s) <= 5.1f : Die(s) >= 29.9f));
    }
    CHECK(arteries > 70);
    CHECK(arteries < 130);
}

TEST_CASE("Casualty: a tourniquet saves a limb's artery, not the groin's", "[casualty]")
{
    State leg = With(Region::Thigh, Side::Left, Kind::Artery, 4);
    CHECK_FALSE(IsStable(leg));
    CHECK_FALSE(Use(leg, Tool::Tourniquet, {Region::Thigh, Side::Right}).helped);
    CHECK(Use(leg, Tool::Tourniquet, {Region::Thigh, Side::Left}).helped);
    CHECK(IsStable(leg));

    State groin = With(Region::Groin, Side::Middle, Kind::Junctional, 3);
    const Place g{Region::Groin, Side::Middle};
    CHECK_FALSE(Use(groin, Tool::Tourniquet, g).helped);
    CHECK(Use(groin, Tool::Dressing, g).helped);
    CHECK_FALSE(IsStable(groin));
    CHECK(Use(groin, Tool::Dressing, g).helped);
    CHECK(IsStable(groin));
}

TEST_CASE("Casualty: a sealed chest fills with air until it is let out", "[casualty]")
{
    const Place c{Region::Chest, Side::Left};
    State s = With(Region::Chest, Side::Left, Kind::Lung, 10);
    CHECK_FALSE(Use(s, Tool::Vent, c).helped);
    CHECK(Use(s, Tool::Dressing, c).helped);
    const float sealed = LossPerMinute(s);
    CHECK(Tick(s, 5 * 60));
    CHECK(s.injuries[0].pressure >= 1);
    CHECK(LossPerMinute(s) > sealed * 5);
    State left = s;
    CHECK(Die(left) < 6);
    CHECK(Use(s, Tool::Vent, c).helped);
    CHECK(LossPerMinute(s) < sealed * 1.1f);
    CHECK_FALSE(IsStable(s)); // (it comes back)
    CHECK(Use(s, Tool::ChestTube, c).helped);
    CHECK(IsStable(s));
}

TEST_CASE("Casualty: morphine in shock, adrenaline only when he is going", "[casualty]")
{
    State s = With(Region::Thigh, Side::Left, Kind::Flesh, 50);
    CHECK_FALSE(Use(s, Tool::Adrenaline, {}).helped);
    CHECK(Use(s, Tool::Morphine, {}).helped);
    State low = With(Region::Thigh, Side::Left, Kind::Flesh, 50);
    low.condition = 20;
    CHECK_FALSE(Use(low, Tool::Morphine, {}).helped);
    CHECK(low.condition < 10);
    CHECK(Use(low, Tool::Adrenaline, {}).helped);
}

TEST_CASE("Casualty: men with and without the bag", "[casualty]")
{
    int rifleman = 0, medic = 0, nobody = 0;
    for (unsigned seed = 1; seed <= 300; seed++)
    {
        Dice dice(seed);
        State s;
        s.down = true;
        Strike k;
        k.cause = seed % 3 ? Cause::Bullet : Cause::Blast;
        k.nearness = 0.35f;
        static const Region regions[] = {Region::Chest, Region::Abdomen, Region::Thigh, Region::UpperArm, Region::Groin,
                                         Region::Face,  Region::Calf,    Region::Neck};
        k.place = {regions[seed % 8], seed % 2 ? Side::Left : Side::Right};
        AddInjuries(s, k, dice);
        Tick(s, 45); // (reaching him)
        State one = s, two = s, none = s;
        // (fetched twenty minutes later)
        rifleman += Treat(one, false) && Tick(one, 20 * 60);
        medic += Treat(two, true) && Tick(two, 20 * 60);
        nobody += Tick(none, 20 * 60);
    }
    CHECK(nobody < rifleman);
    CHECK(rifleman < medic);
    CHECK(medic > 270);
    CHECK(rifleman > 150);
}

TEST_CASE("Casualty: who goes to him", "[casualty]")
{
    std::vector<Helper> men(4);
    men[0].distance = 20, men[0].heavy = true;
    men[1].distance = 60;
    men[2].distance = 40, men[2].leader = true;
    men[3].distance = 150, men[3].medic = true;
    CHECK(PickHelper(men, false, true) == 3);
    men[3].busy = true;
    CHECK(PickHelper(men, false, true) == 1);
    men[1].suppressed = 0.8f;
    CHECK(PickHelper(men, true, false) == 2);
    men[2].suppressed = 0.8f;
    CHECK(PickHelper(men, true, false) == -1); // (the machine gun stays in the fight)
    CHECK(PickHelper(men, false, false) == 0);
    men.resize(2);
    men[1].suppressed = 0;
    CHECK(PickHelper(men, true, false) == -1); // (a pair: both are needed)
    CHECK(PickHelper({}, false, true) == -1);
}

TEST_CASE("Casualty: the kit runs out", "[casualty]")
{
    Kit his = SoldierKit(), mine = SoldierKit();
    CHECK(Has(his, mine, Tool::Sling));
    CHECK_FALSE(Has(his, mine, Tool::ChestTube));
    Spend(his, mine, Tool::Tourniquet);
    CHECK(Left(his, Tool::Tourniquet) == 0);
    CHECK(Left(mine, Tool::Tourniquet) == 1);
    Spend(his, mine, Tool::Tourniquet);
    CHECK_FALSE(Has(his, mine, Tool::Tourniquet));
    // an artery then: packed, for what it holds
    State s = With(Region::Thigh, Side::Left, Kind::Artery, 4);
    Tool tool;
    Place place;
    REQUIRE(NextStep(s, his, mine, tool, place));
    CHECK(tool == Tool::Dressing);
}

TEST_CASE("Casualty: precedence and hospital", "[casualty]")
{
    State s = With(Region::Thigh, Side::Left, Kind::Artery, 4);
    CHECK(PrecedenceOf(s) == Precedence::Alpha);
    CHECK_FALSE(Hospital(s, 20, false, 0.9f).lives);
    Use(s, Tool::Tourniquet, {Region::Thigh, Side::Left});
    CHECK(PrecedenceOf(s) == Precedence::Charlie);
    const Recovery field = Hospital(s, 20, false, 0.9f), held = Hospital(s, 20, true, 0.9f);
    CHECK(field.lives);
    CHECK(field.returns);
    CHECK(held.days < field.days);
    CHECK_FALSE(Hospital(s, 20, false, 0.0f).returns);
    s.condition = 5;
    s.injuries[0].tourniquet = false;
    CHECK(PrecedenceOf(s) == Precedence::Delta);
    State chest = With(Region::Chest, Side::Left, Kind::Lung, 10);
    Use(chest, Tool::ChestTube, {Region::Chest, Side::Left});
    CHECK(Hospital(chest, 20, false, 0.9f).days > field.days);
}

TEST_CASE("Casualty: saved and read back", "[casualty]")
{
    Dice dice(7);
    State s;
    s.down = true;
    AddInjuries(s, {Cause::Bullet, {Region::Chest, Side::Right}, 8, "9 x 39 mm", 0}, dice);
    AddInjuries(s, {Cause::Blast, {}, 20, "", 0.4f}, dice);
    Use(s, Tool::Dressing, {Region::Chest, Side::Right});
    Tick(s, 30);
    State b;
    REQUIRE(Load(b, Save(s)));
    CHECK(Save(b) == Save(s));
    CHECK(b.injuries[0].round == "9 x 39 mm");
    CHECK_FALSE(Load(b, ""));
    CHECK_FALSE(Load(b, "1 1 50 0 0 0 0 0 1 99 0 0 0 - 5 0 0 0 0 0 0 0 0"));
}

TEST_CASE("Casualty: the words", "[casualty]")
{
    State s = With(Region::Thigh, Side::Left, Kind::Artery, 4);
    s.injuries[0].round = "5.45 mm";
    CHECK(CauseText(s.injuries[0]) == "Gunshot wound, 5.45 mm");
    CHECK(PlaceText(s.injuries[0]) == "left thigh, artery");
    CHECK(EffectsText(s, s.injuries[0]) == "heavy blood loss, pain");
    s.condition = 30;
    CHECK(EffectsText(s, s.injuries[0]) == "heavy blood loss, shock, pain");
}
