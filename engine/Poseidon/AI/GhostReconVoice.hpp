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

namespace GhostReconVoice
{
// The sound file `sender` says for the radio sentence `sentence` (a
// RadioProtocol class name), or empty to say the sentence as usual. The
// player never gets one (see IsSilent).
RString LineFor(const char* sentence, const AIUnit* sender);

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
    Grenade,
    Spotted,
};
void Say(const AIUnit* unit, Vector3Par at, Bark bark);

// A mission's opening, Ghost Recon's: `unit` says line `part` (1, or 2 the
// answer) of Ghost Recon mission `mission`'s pair (<voice>_start<N>-<part>,
// CfgGhostReconVoices >> voice >> startLines >> m<N>), heard where he is.
// Its length in seconds, or -1 when he has no such line.
float SayStart(const AIUnit* unit, Vector3Par at, int mission, int part);

// The unit's Ghost Recon voice ("tm1", ...), or empty.
RString VoiceName(const AIUnit* unit);
} // namespace GhostReconVoice
} // namespace Poseidon
