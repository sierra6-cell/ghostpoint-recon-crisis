#pragma once

// A man's breath showing in the cold: a thin puff from his mouth as he
// breathes out, quicker as he runs, thicker the colder the air (the owner 12-01).
// Men near the camera only; not the camera's own man up close.
// GHOSTPOINT_NO_BREATH turns it off; GHOSTPOINT_BREATH_TEMP=<C> holds the air.
namespace Poseidon
{
class Man;
void SimulateBreath(Man* man, float deltaT);
} // namespace Poseidon
