#pragma once

// Ghost Recon voices on the radio: a soldier whose class lists Ghost Recon
// voices (grVoices[] = {"tm1", ...}) says the matching Ghost Recon line
// instead of the Cold War Assault sentence when there is one ("Moving",
// "In position", contact and casualty calls). The text shown stays the
// sentence's. Lines come from CfgGhostReconVoices >> voice >> category[],
// written by the Ghost Recon mod (PoseidonTools gr mod).

#include <Poseidon/Foundation/Strings/RString.hpp>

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
} // namespace GhostReconVoice
} // namespace Poseidon
