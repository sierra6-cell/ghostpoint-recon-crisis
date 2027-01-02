#pragma once

// Ghost Recon voices on the radio: a soldier whose class lists Ghost Recon
// voices (grVoices[] = {"tm1", ...}) says the matching Ghost Recon line
// instead of the Cold War Assault sentence when there is one ("Moving",
// "In position", contact and casualty calls). The text shown stays the
// sentence's. Lines come from CfgGhostReconVoices >> voice >> category[],
// written by the Ghost Recon mod (PoseidonTools gr mod).

#include <Poseidon/Foundation/Strings/RString.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>

namespace Poseidon
{
class AIUnit;
class AIGroup;

namespace GhostReconVoice
{
// The sound file `sender` says for the radio sentence `sentence` (a
// RadioProtocol class name), or empty to say the sentence as usual, in radio
// words (which lines say what: GhostReconVoiceLines.hpp).
RString LineFor(const char* sentence, const AIUnit* sender);

// `sender`'s own recording of the campaign's radio call `call` (a CfgRadio class
// GP_*), or empty: the class's Cold War Assault recording then, if it has one.
// `title` gets the words he says, when they are known. A voice without the
// line hands it to one of its campaignVoices[] (the US squad's, which are Ghost
// Recon's, to the recorded US ones).
RString CampaignLineFor(const char* call, const AIUnit* sender, RString& title);

// `unit` says his recording of `call` aloud, heard at `at`; nothing without one.
void SayCampaignLine(const AIUnit* unit, Vector3Par at, const char* call);

// True for the player's own sentences when he is a Ghost Recon soldier: like
// in Ghost Recon he gives orders silently (the radio text still shows).
bool IsSilent(const AIUnit* sender);

// The sound file of one of `unit`'s lines of `category` ("roe_recon", ...),
// or empty when the unit has no Ghost Recon voice or no such line.
RString Line(const AIUnit* unit, const char* category);

// A soldier calling out, heard where he is (not over the radio), in his Ghost
// Recon voice (the Russians in theirs): under fire, pinned, hit, dying, a man
// of his down, a grenade thrown, the enemy spotted. A man says one every few
// seconds at most (dying always), and not two men at once.
enum class Bark
{
    UnderFire,
    Pinned,
    Wounded,
    Dying,
    ManDown,
    ManHurt, // a man of his down, not dead
    Grenade,
    Spotted,
    Detected, // the enemy has seen us: "We've been made" (SquadDetected)
};
void Say(const AIUnit* unit, Vector3Par at, Bark bark);

// The enemy has made out a man of `group` (the player's squad) at `where`:
// the man of it nearest him, not the player, says so in his Ghost Recon voice
// ("We've been made", <voice>_detected); once every 90 s at most a squad.
void SquadDetected(const AIGroup* group, Vector3Par where);

// A mission's opening, Ghost Recon's: `unit` says line `part` (1, or 2 the
// answer) of Ghost Recon mission `mission`'s pair (<voice>_start<N>-<part>,
// CfgGhostReconVoices >> voice >> startLines >> m<N>), heard where he is.
// Its length in seconds, or -1 when he has no such line.
float SayStart(const AIUnit* unit, Vector3Par at, int mission, int part);

// The unit's Ghost Recon voice ("tm1", ...), or empty.
RString VoiceName(const AIUnit* unit);

// The CfgVoice class with the radio words in the unit's Ghost Recon voice (its
// CfgGhostReconVoices "speaker": the recorded voices'), or empty: the stock
// speaker then.
RString RadioSpeaker(const AIUnit* unit);
} // namespace GhostReconVoice
} // namespace Poseidon
