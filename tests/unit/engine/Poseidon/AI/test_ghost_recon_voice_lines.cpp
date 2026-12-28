#include <catch2/catch_test_macros.hpp>
#include <Poseidon/AI/GhostReconVoiceLines.hpp>

#include <string>

using namespace Poseidon::GhostReconVoice;

namespace
{
// the first category tried for a sentence, "" for its radio words
std::string First(const char* sentence, bool player, bool ownWords = false)
{
    for (const SentenceLines* lines : LinesFor(sentence, player, ownWords))
    {
        if (lines)
        {
            return lines->categories[0];
        }
    }
    return "";
}
} // namespace

TEST_CASE("radio lines: a kill is reported as one, by the player's man too", "[voice]")
{
    for (const char* sentence : {"SentObjectDestroyed", "SentObjectDestroyedUnknown"})
    {
        CHECK(First(sentence, false) == "enemy_killed_generic");
        CHECK(First(sentence, true) == "enemy_killed_generic");
        CHECK(LinesFor(sentence, true, false)[1] == nullptr);
    }
}

TEST_CASE("radio lines: nothing the player reports falls back on an acknowledgement", "[voice]")
{
    for (const SentenceLines& entry : ReportTable)
    {
        CHECK(First(entry.sentence, true) == entry.categories[0]);
        CHECK(LinesFor(entry.sentence, true, false)[1] == nullptr);
    }
    for (const char* sentence : {"SentAmmoLow", "SentFuelCritical", "SentReportPosition", "SentWhereAreYou",
                                 "SentRepeatCommand", "SentFireNegative", "SentNotifySupport", "SentSupportAskHeal"})
    {
        CHECK(First(sentence, true) == "");
    }
}

TEST_CASE("radio lines: acknowledgements only answer orders", "[voice]")
{
    for (const SentenceLines& entry : ReportTable)
    {
        const std::string sentence = entry.sentence;
        if (std::string(entry.categories[0]) == "orders_generic")
        {
            CHECK(sentence.find("Confirm") != std::string::npos);
        }
    }
}

TEST_CASE("radio lines: the player's orders", "[voice]")
{
    CHECK(First("SentCmdMove", true) == "path_new");
    CHECK(First("SentCmdAttack", true) == "roe_suppress");
    CHECK(First("SentHoldFire", true) == "roe_hold");
    CHECK(First("SentCmdStop", true) == "holding");
    // an order with no line: "Roger" from a Ghost Recon voice, itself from a
    // voice with radio words of its own
    CHECK(First("SentWatchDir", true, false) == "orders_generic");
    CHECK(First("SentWatchDir", true, true) == "");
    // other radio classes keep their sound
    CHECK(First("GP_MoveOut", true) == "");
}
