#pragma once
#include <Poseidon/AI/FieldRepairRules.hpp>
#include <Poseidon/Foundation/Strings/RString.hpp>
// Engineers mending vehicles: the player's, or one of his squad sent to it.

class UIAction;
class UIActions;

namespace Poseidon
{
class AIGroup;
class AIUnit;
class EntityAI;
class Font;
class Man;
class Transport;

namespace FieldRepair
{
// From Squad::Update, every frame.
void Update();
// The engineer's actions at `vehicle` (Transport::GetActions), and a man's who
// has an engineer in his squad.
void AddActions(Transport* vehicle, UIActions& actions, AIUnit* unit, bool now);
RString ActionName(const UIAction& action);
// He does it (Man::StartActionProcessing).
void Perform(Man* man, const UIAction& action);
// Is there work on it, and an engineer in `group` (the player's) to send?
bool CanSend(AIGroup* group, const EntityAI* vehicle);
bool Send(AIGroup* group, EntityAI* vehicle);
// The player's own work: what at, how far along.
void Draw(Font* font);
} // namespace FieldRepair
} // namespace Poseidon
