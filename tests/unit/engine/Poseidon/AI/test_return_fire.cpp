#include <catch2/catch_test_macros.hpp>
#include <Poseidon/AI/UnderFire.hpp>

using namespace Poseidon::UnderFire;

TEST_CASE("Return fire: only at those who fired, and the men with them", "[ai][underfire]")
{
    GroupState gs;
    int shooter = 0, mate = 0, other = 0, theirGroup = 0, otherGroup = 0;
    CHECK_FALSE(InContact(gs, 100));
    CHECK_FALSE(FiredAtUs(gs, &shooter, &theirGroup, 100));

    NoteShooter(gs, &shooter, &theirGroup, 100);
    CHECK(InContact(gs, 101));
    CHECK(FiredAtUs(gs, &shooter, &theirGroup, 101));
    CHECK(FiredAtUs(gs, &mate, &theirGroup, 101));
    CHECK_FALSE(FiredAtUs(gs, &other, &otherGroup, 101));
    // men of no known group are not one group
    CHECK_FALSE(FiredAtUs(gs, &other, nullptr, 101));
    CHECK_FALSE(FiredAtUs(gs, nullptr, nullptr, 101));
}

TEST_CASE("Return fire: holds again once they have been quiet", "[ai][underfire]")
{
    GroupState gs;
    int shooter = 0, group = 0;
    NoteShooter(gs, &shooter, &group, 100);
    NoteShooter(gs, &shooter, &group, 120);
    CHECK(InContact(gs, 120 + ReturnFireMemory - 1));
    CHECK_FALSE(InContact(gs, 120 + ReturnFireMemory + 1));
    CHECK_FALSE(FiredAtUs(gs, &shooter, &group, 120 + ReturnFireMemory + 1));
}

TEST_CASE("Return fire: the oldest shooter gives way to a new one", "[ai][underfire]")
{
    GroupState gs;
    int men[9] = {}, groups[9] = {};
    for (int i = 0; i < 9; i++)
    {
        NoteShooter(gs, &men[i], &groups[i], 100.0f + i);
    }
    CHECK_FALSE(FiredAtUs(gs, &men[0], &groups[0], 109));
    for (int i = 1; i < 9; i++)
    {
        CHECK(FiredAtUs(gs, &men[i], &groups[i], 109));
    }
}
