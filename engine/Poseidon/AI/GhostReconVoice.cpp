#include <Poseidon/AI/GhostReconVoice.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/IO/ParamFile/ParamFile.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/World/World.hpp>
#include <Random/randomGen.hpp>
#include <Poseidon/Audio/SoundScene.hpp>

#include <cstring>
#include <string>
#include <iterator>
#include <unordered_map>

namespace Poseidon
{
namespace GhostReconVoice
{
namespace
{
// Radio sentences and the Ghost Recon line categories that say them (one
// picked at random). Sentences not listed keep their stock voice.
struct SentenceLines
{
    const char* sentence;
    const char* categories[3];
};

const SentenceLines Table[] = {
    {"SentConfirmMove", {"path_new"}},
    {"SentConfirmAttack", {"orders_generic"}},
    {"SentConfirmOther", {"orders_generic"}},
    {"SentConfirmPrivate", {"orders_generic"}},
    {"SentSupportConfirm", {"orders_generic"}},
    {"SentCommandCompleted", {"path_end"}},
    {"SentJoinCompleted", {"path_end"}},
    {"SentCommandFailed", {"path_off"}},
    {"SentDestinationUnreacheable", {"path_off", "blocked_water"}},
    {"SentEnemyDetected", {"detect_generic", "detected"}},
    {"SentEnemyDetectedFar", {"detect_generic", "detected"}},
    {"SentEnemyDetectedSimple", {"detect_generic", "detected"}},
    {"SentEnemyDetectedSimpleFar", {"detect_generic", "detected"}},
    {"SentContact", {"detected", "detect_generic"}},
    {"SentUnderFire", {"underfire_light", "underfire_heavy", "curse"}},
    {"SentObjectDestroyed", {"enemy_killed_generic"}},
    {"SentObjectDestroyedUnknown", {"enemy_killed_generic"}},
    {"SentUnitKilled", {"killed_team", "curse"}},
    {"SentHealthCritical", {"wounded_self", "wounded"}},
    {"SentDammageCritical", {"wounded_self", "wounded"}},
    {"SentClear", {"enemy_killed_all", "enemy_killed_generic"}},
    {"SentSupportDone", {"path_end"}},
    {"SentSupportReady", {"orders_generic"}},
    {"SentFireReady", {"orders_generic"}},
};

// The player's own sentences with a Ghost Recon line of their own: the rules
// of engagement and "go". The
// other orders take the nearest thing Ghost Recon has (PlayerFallback):
// Ghost Recon has no lines naming a place or a team.
const SentenceLines CommanderTable[] = {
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
    // (the campaign's scripted calls, GP_*, keep their Cold War Assault
    // recordings: the blue radio lines in ArmA voices; Yev 12-07)
};

bool StartsWith(const char* text, const char* prefix)
{
    return std::strncmp(text, prefix, std::strlen(prefix)) == 0;
}

// The categories for one of the player's orders with no line of its own: so
// none of his orders is in the stock voice.
const SentenceLines& PlayerFallback(const char* sentence)
{
    static const SentenceLines Moving = {"", {"path_new"}};
    static const SentenceLines Fight = {"", {"roe_suppress", "rock_and_roll", "lock_and_load"}};
    static const SentenceLines Other = {"", {"orders_generic"}};
    for (const char* prefix : {"SentCmdMove", "SentCmdFollow", "SentCmdGetIn", "SentCmdGetOut", "SentForm",
                               "SentReturnToFormation", "SentKeepFormation", "SentLooseFormation"})
    {
        if (StartsWith(sentence, prefix))
        {
            return Moving;
        }
    }
    for (const char* prefix : {"SentCmdAttack", "SentCmdFire", "SentEngage", "SentFire", "SentAttack"})
    {
        if (StartsWith(sentence, prefix))
        {
            return Fight;
        }
    }
    return Other;
}

// A line from one of these categories, those this voice has, at random.
RString PickLine(const SentenceLines& entry, const AIUnit* sender);

const ParamEntry* VoicesOf(const AIUnit* unit)
{
    const EntityAI* vehicle = unit ? unit->GetVehicle() : nullptr;
    if (!vehicle)
    {
        return nullptr;
    }
    const ParamEntry* voices = vehicle->GetType()->GetParamEntry().FindEntry("grVoices");
    return voices && voices->GetSize() > 0 ? voices : nullptr;
}

// The unit's voice: one of its class's, by squad slot, so a squad of the same
// kit still sounds like different men.
RString VoiceOf(const AIUnit* unit)
{
    const ParamEntry* voices = VoicesOf(unit);
    if (!voices)
    {
        return RString();
    }
    const int n = voices->GetSize();
    const int slot = unit->ID() > 0 ? unit->ID() - 1 : 0;
    return (*voices)[slot % n].GetValue();
}
} // namespace

RString Line(const AIUnit* unit, const char* category)
{
    RString voice = VoiceOf(unit);
    if (voice.GetLength() == 0)
    {
        return RString();
    }
    const ParamEntry* voices = (Pars >> "CfgGhostReconVoices").FindEntry(voice);
    const ParamEntry* lines = voices ? voices->FindEntry(category) : nullptr;
    if (!lines || lines->GetSize() == 0)
    {
        return RString();
    }
    const int pick = toIntFloor(GRandGen.RandomValue() * lines->GetSize());
    return GetSoundName((*lines)[pick < lines->GetSize() ? pick : lines->GetSize() - 1].GetValue());
}

RString VoiceName(const AIUnit* unit)
{
    return VoiceOf(unit);
}

float SayStart(const AIUnit* unit, Vector3Par at, int mission, int part)
{
    if (!unit || !GSoundScene || part < 1 || part > 2)
    {
        return -1;
    }
    RString voice = VoiceOf(unit);
    if (voice.GetLength() == 0)
    {
        return -1;
    }
    const ParamEntry* voices = (Pars >> "CfgGhostReconVoices").FindEntry(voice);
    const ParamEntry* starts = voices ? voices->FindEntry("startLines") : nullptr;
    const ParamEntry* pair = starts ? starts->FindEntry(("m" + std::to_string(mission)).c_str()) : nullptr;
    if (!pair || pair->GetSize() < 4)
    {
        return -1;
    }
    const int i = (part - 1) * 2;
    GSoundScene->OpenAndPlayOnce(GetSoundName((*pair)[i].GetValue()), at, VZero, 1.0f, 1.0f);
    return float((*pair)[i + 1]);
}

void Say(const AIUnit* unit, Vector3Par at, Bark bark)
{
    if (!unit || unit->IsAnyPlayer() || !VoicesOf(unit) || !GSoundScene)
    {
        return;
    }
    // the categories for it, the first his voice has (the Russians' are
    // fewer: curses for most)
    static const char* const UnderFireLines[] = {"underfire_light", "curse", nullptr};
    static const char* const PinnedLines[] = {"suppressed", "underfire_heavy", "curse", nullptr};
    static const char* const WoundedLines[] = {"wounded_self", "wounded", nullptr};
    static const char* const DyingLines[] = {"killed_self", "killed", nullptr};
    static const char* const ManDownLines[] = {"killed_team", "curse", nullptr};
    static const char* const GrenadeLines[] = {"grenade", nullptr};
    static const char* const SpottedLines[] = {"detect_generic", "detected", "detect_guard", nullptr};
    const char* const* lines = bark == Bark::UnderFire ? UnderFireLines
                               : bark == Bark::Pinned  ? PinnedLines
                               : bark == Bark::Wounded ? WoundedLines
                               : bark == Bark::Dying   ? DyingLines
                               : bark == Bark::ManDown ? ManDownLines
                               : bark == Bark::Grenade ? GrenadeLines
                                                       : SpottedLines;
    // a man every few seconds at most, and one man at a time (his dying
    // breath always)
    static std::unordered_map<const AIUnit*, float> last;
    static float anyone = -1e9f;
    const float now = Glob.time.toFloat();
    if (bark != Bark::Dying)
    {
        auto it = last.find(unit);
        if ((it != last.end() && now - it->second < 6.0f) || now - anyone < 1.2f)
        {
            return;
        }
    }
    if (last.size() > 512)
    {
        last.clear();
    }
    for (int i = 0; lines[i]; i++)
    {
        RString file = Line(unit, lines[i]);
        if (file.GetLength() == 0)
        {
            continue;
        }
        last[unit] = now;
        anyone = now;
        GSoundScene->OpenAndPlayOnce(file, at, VZero, 1.0f, GRandGen.PlusMinus(1, 0.03f));
        return;
    }
}

bool IsSilent(const AIUnit* sender)
{
    // (the player's own orders are spoken too now, as Yev asked: with no Ghost
    // Recon line for them, the stock radio voice says them)
    return false;
}

namespace
{
RString PickLine(const SentenceLines& entry, const AIUnit* sender)
{
    RString found[3];
    int n = 0;
    for (const char* category : entry.categories)
    {
        if (category)
        {
            RString line = Line(sender, category);
            if (line.GetLength() > 0)
            {
                found[n++] = line;
            }
        }
    }
    if (n == 0)
    {
        return RString();
    }
    const int pick = toIntFloor(GRandGen.RandomValue() * n);
    return found[pick < n ? pick : n - 1];
}
} // namespace

RString LineFor(const char* sentence, const AIUnit* sender)
{
    if (!sentence || !sender || !VoicesOf(sender))
    {
        return RString();
    }
    const bool player = sender->IsAnyPlayer();
    const SentenceLines* begin = player ? std::begin(CommanderTable) : std::begin(Table);
    const SentenceLines* end = player ? std::end(CommanderTable) : std::end(Table);
    for (const SentenceLines* it = begin; it != end; ++it)
    {
        if (std::strcmp(it->sentence, sentence) == 0)
        {
            return PickLine(*it, sender);
        }
    }
    // (radio classes other than his own calls keep their sound)
    return player && StartsWith(sentence, "Sent") ? PickLine(PlayerFallback(sentence), sender) : RString();
}
} // namespace GhostReconVoice
} // namespace Poseidon
