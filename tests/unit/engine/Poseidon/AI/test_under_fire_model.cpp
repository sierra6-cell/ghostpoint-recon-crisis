#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/AI/UnderFireModel.hpp>

#include <cmath>

using namespace Poseidon::UnderFire;
using Catch::Approx;

TEST_CASE("Suppression builds with near misses and wears off", "[ai][underfire]")
{
    Stress s;
    CHECK(Suppression(s, 0) == Approx(0).margin(1e-6));

    // a round right past the head
    AddStress(s, NearMissAmount(0.5f, 0.5f), 10, true);
    const float one = Suppression(s, 10);
    CHECK(one > ReactAt);
    CHECK(one < PinnedSuppression);

    // a burst pins him
    for (int i = 0; i < 3; i++)
    {
        AddStress(s, NearMissAmount(1.0f, 0.5f), 10.2f + i * 0.1f, true);
    }
    CHECK(Suppression(s, 10.5f) >= PinnedSuppression);
    CHECK(s.lastNearMiss == Approx(10.4f));

    // half gone after the half-life, nearly all after 20 s
    const float pinned = Suppression(s, 10.5f);
    CHECK(Suppression(s, 10.5f + StressHalfLife) == Approx(pinned / 2).epsilon(0.01));
    CHECK(Suppression(s, 30.5f) < 0.05f);

    // capped at 1
    for (int i = 0; i < 20; i++)
    {
        AddStress(s, 1, 40, true);
    }
    CHECK(Suppression(s, 40) == Approx(1));
}

TEST_CASE("Closer passes stress more; far ones not at all; the brave less", "[ai][underfire]")
{
    CHECK(NearMissAmount(1, 0.5f) > NearMissAmount(4, 0.5f));
    CHECK(NearMissAmount(NearMissRadius, 0.5f) == 0);
    CHECK(NearMissAmount(20, 0.5f) == 0);
    CHECK(NearMissAmount(1, 1.0f) < NearMissAmount(1, 0.2f));
}

TEST_CASE("The shooter is guessed back along the round's flight", "[ai][underfire]")
{
    // fired from (0, 0, 300) towards a man near the origin
    const Vec pass{0, 1, 0};
    const Vec flight{0, 0, -900};
    // middle random numbers: no error
    Vec e = EstimateOrigin(pass, flight, 300, 0.5f, 0.5f, 0.5f, 0.5f);
    CHECK(e.x == Approx(0).margin(0.01));
    CHECK(e.z == Approx(300).margin(0.01));

    // worst case range error: +-50% unskilled, +-15% skilled
    CHECK(EstimateOrigin(pass, flight, 300, 0, 0.0f, 0.5f, 0.5f).z == Approx(150).margin(0.5));
    CHECK(EstimateOrigin(pass, flight, 300, 1, 0.0f, 0.5f, 0.5f).z == Approx(255).margin(0.5));

    // side error: 10 degrees unskilled at most, 3 skilled
    const Vec wide = EstimateOrigin(pass, flight, 300, 0, 0.5f, 0.0f, 0.5f);
    const Vec tight = EstimateOrigin(pass, flight, 300, 1, 0.5f, 0.0f, 0.5f);
    CHECK(std::fabs(wide.x) == Approx(300 * std::sin(10 * 3.14159265f / 180)).margin(0.5));
    CHECK(std::fabs(tight.x) == Approx(300 * std::sin(3 * 3.14159265f / 180)).margin(0.5));

    // no flight direction: nothing better than where it passed
    const Vec none = EstimateOrigin(pass, Vec{0, -5, 0}, 300, 0.5f, 0.5f, 0.5f, 0.5f);
    CHECK(none.x == Approx(pass.x));
    CHECK(none.z == Approx(pass.z));
}

TEST_CASE("Return fire may be off by more at longer range, within limits", "[ai][underfire]")
{
    CHECK(ReturnFireTolerance(30) == Approx(15));
    CHECK(ReturnFireTolerance(200) == Approx(40));
    CHECK(ReturnFireTolerance(1000) == Approx(60));
}

TEST_CASE("Cover sets the ducking and firing stances", "[ai][underfire]")
{
    CHECK(DownStance(Cover::Kneel) == Stance::Kneel);
    CHECK(UpStance(Cover::Kneel) == Stance::Up);
    CHECK(DownStance(Cover::Prone) == Stance::Prone);
    CHECK(UpStance(Cover::Prone) == Stance::Kneel);
    CHECK(DownStance(Cover::None) == Stance::Prone);
    CHECK(UpStance(Cover::None) == Stance::Prone);
}

TEST_CASE("Cover nearby beats cover far; no running at the enemy", "[ai][underfire]")
{
    CHECK(CoverScore(Cover::None, 2, 0) < 0);
    CHECK(CoverScore(Cover::Kneel, 2, 0) < CoverScore(Cover::Kneel, 10, 0));
    CHECK(CoverScore(Cover::Kneel, 5, 0) < CoverScore(Cover::Prone, 5, 0));
    CHECK(CoverScore(Cover::Kneel, 5, -3) < CoverScore(Cover::Kneel, 5, 3));
    CHECK(CoverScore(Cover::Kneel, 10, 9) < 0);
    CHECK(CoverScore(Cover::Kneel, CoverSearchRadius + 1, 0) < 0);
}

TEST_CASE("Under fire: to cover, then duck and fire in turns, then carry on", "[ai][underfire]")
{
    Reaction r;
    // calm and nothing close: stays calm
    CHECK(NextPhase(r, 0.05f, 100, 0, false, true) == Phase::Calm);
    // shot at with cover nearby: runs for it
    CHECK(NextPhase(r, 0.3f, 0, 0, false, true) == Phase::ToCover);
    // with no cover: down where he is
    CHECK(NextPhase(r, 0.5f, 0, 0, false, false) == Phase::Down);

    r.phase = Phase::ToCover;
    r.phaseUntil = 15;
    CHECK(NextPhase(r, 0.3f, 1, 5, false, true) == Phase::ToCover);
    CHECK(NextPhase(r, 0.3f, 1, 5, true, true) == Phase::Down);
    CHECK(NextPhase(r, 0.3f, 1, 16, false, true) == Phase::Down); // gave up getting there

    r.phase = Phase::Down;
    r.phaseUntil = 20;
    CHECK(NextPhase(r, 0.5f, 2, 18, true, true) == Phase::Down);
    CHECK(NextPhase(r, 0.5f, 2, 21, true, true) == Phase::Up);

    r.phase = Phase::Up;
    r.phaseUntil = 30;
    CHECK(NextPhase(r, 0.4f, 3, 25, true, true) == Phase::Up);
    // pinned and a round just snapped past: ducks at once
    CHECK(NextPhase(r, 0.8f, 0.2f, 25, true, true) == Phase::Down);
    CHECK(NextPhase(r, 0.4f, 3, 31, true, true) == Phase::Down);
    // quiet for a while: carries on
    CHECK(NextPhase(r, 0.01f, CalmAfter + 1, 26, true, true) == Phase::Calm);

    // harder suppression keeps him down longer and up shorter
    CHECK(DownTime(0.9f, 0.5f) > DownTime(0.2f, 0.5f));
    CHECK(UpTime(0.9f, 0.5f) < UpTime(0.2f, 0.5f));
}

TEST_CASE("A group falls back when losing, or pinned with a man down", "[ai][underfire]")
{
    GroupPicture g;
    g.men = 6;
    g.hasThreat = true;
    CHECK_FALSE(ShouldRetreat(g));

    g.wouldFlee = true;
    CHECK(ShouldRetreat(g));

    g.wouldFlee = false;
    g.pinned = 3;
    CHECK_FALSE(ShouldRetreat(g)); // pinned, but nobody lost yet
    g.lost = 1;
    CHECK(ShouldRetreat(g));
    g.pinned = 2;
    CHECK_FALSE(ShouldRetreat(g));

    // no idea where the enemy is, or one man left: no retreat to make
    g.wouldFlee = true;
    g.hasThreat = false;
    CHECK_FALSE(ShouldRetreat(g));
    g.hasThreat = true;
    g.men = 1;
    CHECK_FALSE(ShouldRetreat(g));
}

TEST_CASE("Half the men falling back throw smoke; a man alone throws his", "[ai][underfire]")
{
    CHECK(SmokeThrowerCount(0) == 0);
    CHECK(SmokeThrowerCount(1) == 1);
    CHECK(SmokeThrowerCount(2) == 1);
    CHECK(SmokeThrowerCount(3) == 2);
    CHECK(SmokeThrowerCount(4) == 2);
    CHECK(SmokeThrowerCount(6) == 3);
}

TEST_CASE("Suppression throws a man's aim wider, less for the skilled", "[ai][underfire]")
{
    CHECK(AimSpread(0, 0.5f) == Approx(1));
    CHECK(AimSpread(1, 0) == Approx(1 + SuppressedSpread));
    CHECK(AimSpread(1, 1) == Approx(1 + SuppressedSpread * 0.5f));
    // more suppressed, wider; more skilled, steadier
    CHECK(AimSpread(0.7f, 0.5f) > AimSpread(0.3f, 0.5f));
    CHECK(AimSpread(0.7f, 0.9f) < AimSpread(0.7f, 0.3f));
    // out of range values clamped
    CHECK(AimSpread(2, -1) == Approx(1 + SuppressedSpread));
}

TEST_CASE("Fire from one way draws attention that way, from the rest", "[ai][underfire]")
{
    CHECK(AttentionFactor(0, 1) == Approx(1));
    CHECK(AttentionFactor(0, -1) == Approx(1));
    CHECK(AttentionFactor(1, 1) == Approx(1 + AttentionToward));
    CHECK(AttentionFactor(1, 0) == Approx(1 - AttentionAway));
    // half the suppression, half the shift
    CHECK(AttentionFactor(0.5f, 0.9f) == Approx(1 + AttentionToward * 0.5f));
    CHECK(AttentionFactor(0.5f, 0.5f) == Approx(1 - AttentionAway * 0.5f));
    // never blind the other way
    CHECK(AttentionFactor(5, -1) > 0);
}

TEST_CASE("Heavier rounds suppress and shake more", "[ai][underfire]")
{
    CHECK(CaliberScale(9) == Approx(1));
    CHECK(CaliberScale(36) == Approx(2));
    CHECK(CaliberScale(1) == Approx(0.7f));   // pistols: at the floor
    CHECK(CaliberScale(500) == Approx(2.2f)); // at the ceiling
    CHECK(FlinchStrength(FlinchRadius, 1) == Approx(0));
    CHECK(FlinchStrength(0, 1) == Approx(1));
    CHECK(FlinchStrength(FlinchRadius * 0.5f, 2) == Approx(1));
    CHECK(FlinchStrength(FlinchRadius + 1, 2) == Approx(0));
}

TEST_CASE("A group falls back as the situation calls for", "[ai][underfire]")
{
    GroupPicture g;
    g.men = 6;
    g.pinned = 3;
    g.lost = 1;
    g.hasThreat = true;
    // a big group: by bounds; a few men close to the enemy: a peel
    CHECK(ChooseRetreat(g, 100) == RetreatMode::Bound);
    g.men = 4;
    CHECK(ChooseRetreat(g, 100) == RetreatMode::Peel);
    CHECK(ChooseRetreat(g, PeelMaxRange + 50) == RetreatMode::Bound);
    // pinned and badly hurt: panic
    g.men = 3;
    g.pinned = 2;
    g.lost = 3;
    CHECK(ChooseRetreat(g, 100) == RetreatMode::Panic);
    // told to flee by the stock check, with a man lost and half pinned
    g.men = 4;
    g.pinned = 2;
    g.lost = 1;
    g.wouldFlee = true;
    CHECK(ChooseRetreat(g, 300) == RetreatMode::Panic);
}

TEST_CASE("UnderFire: a group falls back when it is outmatched", "[underfire]")
{
    GroupPicture g;
    g.men = 6;
    g.hasThreat = true;
    CHECK_FALSE(ShouldRetreat(g));
    // twice its number against it
    g.enemies = 12;
    CHECK(ShouldRetreat(g));
    g.enemies = 4;
    CHECK_FALSE(ShouldRetreat(g));
    // losing men twice as fast as it kills
    g.lost = 3;
    g.enemyLost = 1;
    CHECK(ShouldRetreat(g));
    g.enemyLost = 2;
    CHECK_FALSE(ShouldRetreat(g));
    // nothing to fight an aircraft or armour with: off, threat known or not
    GroupPicture h;
    h.men = 1;
    h.helplessVsAir = true;
    CHECK(ShouldRetreat(h));
    h.helplessVsAir = false;
    h.helplessVsArmour = true;
    CHECK(ShouldRetreat(h));
}

TEST_CASE("A squad does not fall back from a much smaller number firing on it", "[ai][underfire]")
{
    GroupPicture g;
    g.men = 8;
    g.hasThreat = true;
    g.pinned = 5;
    g.lost = 1;
    g.wouldFlee = true;
    g.enemies = 1;
    g.shooters = 1; // one man's fire, however heavy
    CHECK_FALSE(ShouldRetreat(g));
    g.shooters = 5; // as many as half of it: it may go
    CHECK(ShouldRetreat(g));
    g.shooters = 1;
    g.enemies = 9; // but known to be outnumbered: it goes
    CHECK(ShouldRetreat(g));
    g.enemies = 1;
    g.helplessVsAir = true; // and an aircraft it cannot fight: it goes
    CHECK(ShouldRetreat(g));
}
