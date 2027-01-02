#pragma once

// Which of a Ghost Recon voice's lines say which radio sentence
// (GhostReconVoice::LineFor): the rules alone, apart from the running game so
// that unit tests cover them. The categories are those of CfgGhostReconVoices,
// written by the Ghost Recon mod (PoseidonTools gr mod, BuildVoices, which also
// files the recordings that say something else than their name does).

#include <array>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <string>

namespace Poseidon
{
namespace GhostReconVoice
{
// A radio sentence and the line categories that say it (one of those the voice
// has, picked at random).
struct SentenceLines
{
    const char* sentence;
    const char* categories[3];
};

// What a man reports or answers. Sentences not listed keep their radio words.
inline constexpr SentenceLines ReportTable[] = {
    {"SentConfirmMove", {"path_new"}},
    {"SentConfirmAttack", {"orders_generic"}},
    {"SentConfirmOther", {"orders_generic"}},
    {"SentConfirmPrivate", {"orders_generic"}},
    {"SentSupportConfirm", {"orders_generic"}},
    {"SentCommandCompleted", {"path_end"}},
    {"SentJoinCompleted", {"path_end"}},
    {"SentCommandFailed", {"path_off"}},
    // (not blocked_water, "Too deep": the way is seldom barred by water)
    {"SentDestinationUnreacheable", {"path_off"}},
    // (our men seeing the enemy: detect_generic, "Enemy sighted", "Contact";
    // "detected", "We've been made", is for the enemy seeing us: SquadDetected)
    {"SentEnemyDetected", {"detect_generic"}},
    {"SentEnemyDetectedFar", {"detect_generic"}},
    {"SentEnemyDetectedSimple", {"detect_generic"}},
    {"SentEnemyDetectedSimpleFar", {"detect_generic"}},
    {"SentContact", {"detect_generic"}},
    {"SentUnderFire", {"underfire_light", "underfire_heavy", "curse"}},
    {"SentObjectDestroyed", {"enemy_killed_generic"}},
    {"SentObjectDestroyedUnknown", {"enemy_killed_generic"}},
    {"SentUnitKilled", {"killed_team", "curse"}},
    {"SentUnitInjured", {"wounded_team", "curse"}},
    {"SentHealthCritical", {"wounded_self", "wounded"}},
    {"SentDammageCritical", {"wounded_self", "wounded"}},
    {"SentClear", {"enemy_killed_all", "enemy_killed_generic"}},
    {"SentSupportDone", {"path_end"}},
    {"SentSupportReady", {"path_end"}},
    // (a man with an enemy in his sights, waiting for the word to fire: said
    // as he sees one, so the enemy report's lines, not "Orders received";
    // the owner 12-10)
    {"SentFireReady", {"detect_generic"}},
};

// The player's own sentences with a Ghost Recon line of their own: the rules
// of engagement, "go", "stop", "follow me". His other orders take the nearest
// thing Ghost Recon has (OrderFallback): it has no lines naming a place or a team.
inline constexpr SentenceLines CommanderTable[] = {
    {"SentBehaviourStealth", {"roe_recon"}},
    {"SentBehaviourAware", {"roe_acc"}},
    {"SentBehaviourCombat", {"roe_suppress"}},
    {"SentHoldFire", {"roe_hold"}},
    {"SentHoldFireInCombat", {"roe_hold"}},
    {"SentCeaseFire", {"roe_hold"}},
    {"SentCeaseFireInsideGroup", {"roe_hold"}},
    {"SentOpenFire", {"roe_suppress"}},
    {"SentOpenFireInCombat", {"roe_suppress"}},
    {"SentEngageNoTarget", {"rock_and_roll", "lock_and_load"}},
    {"SentNotifyAttack", {"rock_and_roll", "lock_and_load"}},
    {"SentCmdStop", {"holding"}},
    {"SentCmdFollow", {"follow_me"}},
    {"SentCmdFollowMe", {"follow_me"}},
    {"SentReturnToFormation", {"follow_me"}},
    // (the campaign's scripted calls, GP_*: CampaignCategory)
};

namespace Detail
{
inline bool StartsWithAny(const char* text, std::initializer_list<const char*> prefixes)
{
    for (const char* prefix : prefixes)
    {
        if (std::strncmp(text, prefix, std::strlen(prefix)) == 0)
        {
            return true;
        }
    }
    return false;
}

template <size_t N>
const SentenceLines* Find(const SentenceLines (&table)[N], const char* sentence)
{
    for (const SentenceLines& entry : table)
    {
        if (std::strcmp(entry.sentence, sentence) == 0)
        {
            return &entry;
        }
    }
    return nullptr;
}

// What the player tells or asks, with no line for it: "Roger" says nothing of
// it, so the radio words do.
inline bool IsReportOrQuestion(const char* sentence)
{
    return StartsWithAny(sentence,
                         {"SentNotify", "SentFuel", "SentAmmo", "SentReport", "SentIsLeader", "SentWhereAreYou",
                          "SentRepeatCommand", "SentFireNegative", "SentFireReady", "SentSupport"});
}

// The lines for one of the player's orders with none of its own.
inline const SentenceLines* OrderFallback(const char* sentence, bool ownWords)
{
    static constexpr SentenceLines Moving = {"", {"path_new"}};
    static constexpr SentenceLines Fight = {"", {"roe_suppress", "rock_and_roll", "lock_and_load"}};
    static constexpr SentenceLines Other = {"", {"orders_generic"}};
    if (StartsWithAny(sentence, {"SentCmdMove", "SentCmdFollow", "SentCmdGetIn", "SentCmdGetOut", "SentForm",
                                 "SentReturnToFormation", "SentKeepFormation", "SentLooseFormation"}))
    {
        return &Moving;
    }
    if (StartsWithAny(sentence, {"SentCmdAttack", "SentCmdFire", "SentEngage", "SentFire", "SentAttack"}))
    {
        return &Fight;
    }
    // a voice with radio words of its own gives the order itself in them;
    // Ghost Recon's have only "Roger"
    return ownWords ? nullptr : &Other;
}
} // namespace Detail

// The campaign's radio calls (CfgRadio classes GP_*) keep their Cold War Assault
// recordings (the owner 12-07), but a recorded voice with a line of its own for
// one says that instead (the British and the Germans; the owner 12-28). Calls
// that mean the same share a category, so it is recorded once.
struct CampaignCall
{
    const char* call; // in lower case
    const char* category;
};
inline constexpr CampaignCall CampaignCalls[] = {
    {"gp_alphaawaiting", "gp_inposition"},
    {"gp_engagewhenready", "gp_assault"},
    {"gp_weaponsfree", "gp_assault"},
    {"gp_moveout", "gp_assault"},
    {"gp_bravoinposition", "gp_squadready"},
    {"gp_bravoawaiting", "gp_squadready"},
    {"gp_bravoready", "gp_squadready"},
    {"gp_charlieready", "gp_squadready"},
    {"gp_charlieinplace", "gp_squadready"},
    {"gp_bravoattacking", "gp_attacking"},
    {"gp_bravocontacts", "gp_contact"},
    {"gp_bravocampahead", "gp_contact"},
    {"gp_patrolcontact", "gp_contact"},
    {"gp_ruskies", "gp_moreenemy"},
    {"gp_morerussians", "gp_moreenemy"},
    {"gp_wilcoonway", "gp_wilco"},
    {"gp_roger", "gp_wilco"},
    {"gp_yessir", "gp_wilco"},
    {"gp_acknowledged", "gp_wilco"},
};

// The category with a voice's own recording of a campaign call: the call's
// name in lower case without a number at its end, or the one it shares. Empty
// for any other radio class.
inline std::string CampaignCategory(const char* call)
{
    std::string name = call ? call : "";
    for (char& c : name)
    {
        c = c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
    }
    if (name.rfind("gp_", 0) != 0)
    {
        return std::string();
    }
    while (name.back() >= '0' && name.back() <= '9')
    {
        name.pop_back();
    }
    for (const CampaignCall& shared : CampaignCalls)
    {
        if (name == shared.call)
        {
            return shared.category;
        }
    }
    return name;
}

// The lines for `sentence` said by a squad man or by the player: those to try,
// in order (null: none). With none, or none his voice has, the radio words say
// it. `ownWords`: his voice has radio words of its own.
inline std::array<const SentenceLines*, 2> LinesFor(const char* sentence, bool player, bool ownWords)
{
    if (!player)
    {
        return {Detail::Find(ReportTable, sentence), nullptr};
    }
    // (radio classes other than his own calls keep their sound)
    if (!Detail::StartsWithAny(sentence, {"Sent"}))
    {
        return {nullptr, nullptr};
    }
    // his reports are a squad man's: an enemy he killed is "Got him", not the
    // "Orders received" his orders without a line fall back on (the owner 12-28)
    if (const SentenceLines* report = Detail::Find(ReportTable, sentence))
    {
        return {report, nullptr};
    }
    const SentenceLines* own = Detail::Find(CommanderTable, sentence);
    return {own, Detail::IsReportOrQuestion(sentence) ? nullptr : Detail::OrderFallback(sentence, ownWords)};
}
} // namespace GhostReconVoice
} // namespace Poseidon
