#pragma once
// The casualty on the treatment screen: a picture of the soldier himself,
// drawn from his own model the way the weapon pictures of the gear screen are
// (greys with a bright edge, in the screen's green; the owner 01-02), lying
// with his head to the left and his left side up. It remembers which part of
// him every pixel is, so that a click and a wound go by his real body. Kept
// apart from the game, so that the tests cover it.

#include <Poseidon/World/Entities/Infantry/Casualty.hpp>

#include <cstdint>
#include <vector>

namespace Poseidon::SoldierPicture
{
// On him standing, seen from the front: y from 0 (the top of his head) to 1
// (his soles), x from the middle, his left side positive.
struct Point
{
    float x = 0, y = 0;
};
float Away(Point a, Point b);

struct Vec
{
    float x = 0, y = 0, z = 0; // x and y as Point, z towards who looks at him
};
struct Vertex
{
    Vec at, normal;
    float u = 0, v = 0;
    bool known = false; // the part of the body it moves with
    Casualty::Place place;
    float arm = 0; // how much of it moves with his arm, 0..1
};
struct Triangle
{
    int corner[3] = {0, 0, 0};
    int skin = -1; // in Mesh::skins; -1: plain
};
struct Skin
{
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
};
struct Mesh
{
    std::vector<Vertex> vertices;
    std::vector<Triangle> triangles;
    std::vector<Skin> skins;
};
// His size made 1 from head to soles, x from his middle. False: no body in it.
bool Normalize(Mesh& mesh);
// Arms held out or forward (models differ) laid beside him, a little away.
void LayArms(Mesh& mesh);
// A plain figure, for a soldier whose model can't be drawn.
Mesh PlainFigure();

struct Picture
{
    int width = 0, height = 0;
    float length = 1;       // pixels from the top of his head to his soles
    float headX = 0, midY = 0; // the pixel of Point{0, 0}
    std::vector<float> value;  // grey, 0..1
    std::vector<float> cover;  // 0..1
    std::vector<uint8_t> part; // 0: beside him, else the place
    float chin = 0;            // the head's lower end (a Point's y)
    bool Valid() const { return width > 0 && height > 0; }
};
Picture Render(const Mesh& mesh, int length);

// Where a place is on him.
Point PointOf(const Picture& picture, Casualty::Place place);
// Wound `i`'s own (several in one place a little apart).
Point WoundPoint(const Picture& picture, const Casualty::State& state, size_t i);
// The part of him at `p`; false: beside him.
bool PlaceAt(const Picture& picture, Point p, Casualty::Place& place);

// The picture in colour (RGBA): him, his blood, and what was done for him.
std::vector<uint8_t> Paint(const Picture& picture, const Casualty::State& state, bool dead);
// What Paint shows of his state (painted again only when it changes).
uint32_t PaintKey(const Casualty::State& state, bool dead);
} // namespace Poseidon::SoldierPicture
