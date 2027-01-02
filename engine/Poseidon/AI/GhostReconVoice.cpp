#include <Poseidon/AI/GhostReconVoice.hpp>
#include <Poseidon/AI/GhostReconVoiceLines.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/AI/AIGroup.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/IO/ParamFile/ParamFile.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/World/World.hpp>
#include <Random/randomGen.hpp>
#include <Poseidon/Audio/SoundScene.hpp>

#include <algorithm>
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

// A number of the unit's group, the same each time (its name's).
unsigned GroupShuffle(const AIUnit* unit)
{
    const AIGroup* group = unit->GetGroup();
    const char* name = group ? group->GetName() : nullptr;
    unsigned hash = 2166136261u;
    for (const char* c = name ? name : ""; *c; c++)
    {
        hash = (hash ^ static_cast<unsigned char>(*c)) * 16777619u;
    }
    return hash;
}

// The unit's voice: one of its class's, by squad slot, so a squad of the same
// kit still sounds like different men. A class with leaders' voices of its own
// (grLeaderVoices: the British officers') gives its leader one of those, and
// its men theirs shuffled by group, each squad different.
RString VoiceOf(const AIUnit* unit)
{
    const ParamEntry* voices = VoicesOf(unit);
    if (!voices)
    {
        return RString();
    }
    const int n = voices->GetSize();
    const int slot = unit->ID() > 0 ? unit->ID() - 1 : 0;
    const ParamEntry* leaders = unit->GetVehicle()->GetType()->GetParamEntry().FindEntry("grLeaderVoices");
    if (leaders && leaders->GetSize() > 0)
    {
        const unsigned shuffle = GroupShuffle(unit);
        if (unit->IsGroupLeader())
        {
            return (*leaders)[static_cast<int>(shuffle % static_cast<unsigned>(leaders->GetSize()))].GetValue();
        }
        return (*voices)[static_cast<int>((static_cast<unsigned>(slot) + shuffle) % static_cast<unsigned>(n))]
            .GetValue();
    }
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

RString RadioSpeaker(const AIUnit* unit)
{
    RString voice = VoiceOf(unit);
    if (voice.GetLength() == 0)
    {
        return RString();
    }
    const ParamEntry* voices = (Pars >> "CfgGhostReconVoices").FindEntry(voice);
    const ParamEntry* speaker = voices ? voices->FindEntry("speaker") : nullptr;
    if (!speaker)
    {
        return RString();
    }
    RString name = *speaker;
    return name;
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
    static const char* const ManHurtLines[] = {"wounded_team", "curse", nullptr};
    static const char* const GrenadeLines[] = {"grenade", nullptr};
    static const char* const SpottedLines[] = {"detect_generic", "detect_guard", nullptr};
    static const char* const DetectedLines[] = {"detected", nullptr};
    const char* const* lines = bark == Bark::UnderFire ? UnderFireLines
                               : bark == Bark::Pinned  ? PinnedLines
                               : bark == Bark::Wounded ? WoundedLines
                               : bark == Bark::Dying   ? DyingLines
                               : bark == Bark::ManDown ? ManDownLines
                               : bark == Bark::ManHurt ? ManHurtLines
                               : bark == Bark::Grenade ? GrenadeLines
                               : bark == Bark::Detected ? DetectedLines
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

void SquadDetected(const AIGroup* group, Vector3Par where)
{
    if (!group)
    {
        return;
    }
    // once a minute and a half at most for a squad (he makes out its men one
    // by one: one call for all of them)
    static std::unordered_map<const AIGroup*, float> last;
    const float now = Glob.time.toFloat();
    auto it = last.find(group);
    if (it != last.end() && now - it->second < 90.0f)
    {
        return;
    }
    if (last.size() > 256)
    {
        last.clear();
    }
    // the man of his nearest the one seen (not the player: he says nothing)
    const AIUnit* speaker = nullptr;
    float best = Square(150.0f);
    for (int i = 1; i <= MAX_UNITS_PER_GROUP; i++)
    {
        const AIUnit* unit = group->UnitWithID(i);
        if (unit && !unit->IsAnyPlayer() && unit->GetLifeState() == AIUnit::LSAlive && VoicesOf(unit) &&
            unit->Position().Distance2(where) < best)
        {
            best = unit->Position().Distance2(where);
            speaker = unit;
        }
    }
    if (speaker && Line(speaker, "detected").GetLength() > 0)
    {
        last[group] = now;
        Say(speaker, speaker->Position() + VUp * 1.6f, Bark::Detected);
    }
}

bool IsSilent(const AIUnit* sender)
{
    // (the player's own orders are spoken too now, as the owner asked: with no Ghost
    // Recon line for them, the radio words say them)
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

RString CampaignLineFor(const char* call, const AIUnit* sender, RString& title)
{
    const std::string category = CampaignCategory(call);
    const RString own = category.empty() ? RString() : VoiceOf(sender);
    if (own.GetLength() == 0)
    {
        return RString();
    }
    const ParamEntry* voice = (Pars >> "CfgGhostReconVoices").FindEntry(own);
    const ParamEntry* lines = voice ? voice->FindEntry(category.c_str()) : nullptr;
    if (const ParamEntry* others = voice && !lines ? voice->FindEntry("campaignVoices") : nullptr;
        others && others->GetSize() > 0)
    {
        // (a squad's always the same one)
        const unsigned pick = GroupShuffle(sender) % static_cast<unsigned>(others->GetSize());
        voice = (Pars >> "CfgGhostReconVoices").FindEntry(RString((*others)[static_cast<int>(pick)].GetValue()));
        lines = voice ? voice->FindEntry(category.c_str()) : nullptr;
    }
    if (!lines || lines->GetSize() == 0)
    {
        return RString();
    }
    const int n = lines->GetSize();
    const int pick = std::min(toIntFloor(GRandGen.RandomValue() * n), n - 1);
    const ParamEntry* titles = voice->FindEntry((category + "_titles").c_str());
    if (titles && titles->GetSize() == n)
    {
        title = (*titles)[pick].GetValue();
    }
    return GetSoundName((*lines)[pick].GetValue());
}

void SayCampaignLine(const AIUnit* unit, Vector3Par at, const char* call)
{
    RString words;
    RString line = unit ? CampaignLineFor(call, unit, words) : RString();
    if (line.GetLength() > 0 && GSoundScene)
    {
        GSoundScene->OpenAndPlayOnce(line, at, VZero, 1.0f, 1.0f);
    }
}

RString LineFor(const char* sentence, const AIUnit* sender)
{
    if (!sentence || !sender || !VoicesOf(sender))
    {
        return RString();
    }
    const bool ownWords = RadioSpeaker(sender).GetLength() > 0;
    for (const SentenceLines* lines : LinesFor(sentence, sender->IsAnyPlayer(), ownWords))
    {
        if (lines)
        {
            RString line = PickLine(*lines, sender);
            if (line.GetLength() > 0)
            {
                return line;
            }
        }
    }
    return RString();
}
} // namespace GhostReconVoice
} // namespace Poseidon
