#pragma once
// The body on the treatment screen: our own drawing, lying with its head to
// the left (a standing figure turned 90 degrees counterclockwise, the owner
// 12-12), its bones, big vessels and organs in outline. Kept apart from the
// game so that it can be looked at alone. (Include imgui.h before this.)

#include <Poseidon/World/Entities/Infantry/Casualty.hpp>

namespace Poseidon::TreatDiagram
{
// On the standing figure seen from the front: y from 0 (the top of his head)
// to 1 (his soles), x from the middle, his left side positive.
struct Point
{
    float x = 0, y = 0;
};
float Away(Point a, Point b);
Point PointOf(Casualty::Place place);
// Wound `i`'s own (several in one place a little apart).
Point WoundPoint(const Casualty::State& state, size_t i);
// The part of the body at `p`; false: beside him.
bool PlaceAt(Point p, Casualty::Place& place);

struct View
{
    ImVec2 head;     // the top of his head on the screen
    float length = 1; // pixels from there to his soles
};
View Fit(ImVec2 at, ImVec2 room);
ImVec2 ToScreen(const View& view, Point p);
Point FromScreen(const View& view, ImVec2 s);
void Draw(ImDrawList* list, const View& view, const Casualty::State& state, int picked, float time, bool dead);
} // namespace Poseidon::TreatDiagram
