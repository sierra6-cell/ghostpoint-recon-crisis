#include <Poseidon/AI/GhostReconVoice.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/IO/ParamFile/ParamFile.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/World/World.hpp>
#include <Random/randomGen.hpp>

#include <cstring>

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
};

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

bool IsSilent(const AIUnit* sender)
{
    return sender && sender->IsAnyPlayer() && VoicesOf(sender);
}

RString LineFor(const char* sentence, const AIUnit* sender)
{
    if (!sentence || !sender || sender->IsAnyPlayer() || !VoicesOf(sender))
    {
        return RString();
    }
    for (const SentenceLines& entry : Table)
    {
        if (std::strcmp(entry.sentence, sentence) != 0)
        {
            continue;
        }
        // the categories this voice has, one at random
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
    return RString();
}
} // namespace GhostReconVoice
} // namespace Poseidon
