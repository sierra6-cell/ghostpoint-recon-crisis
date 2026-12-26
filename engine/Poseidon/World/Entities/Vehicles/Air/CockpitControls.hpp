#pragma once

// A cockpit's stick, collective, pedals and throttle moving with the inputs.
// The models have none of these as parts of their own (no named selections), so
// where they are is listed here: a box round each in the model's cockpit, and
// what they turn about. Places are in the model file's own frame, metres: +X
// the pilot's left, +Y up, -Z forward; `ToModel` gives the game's.

#include <Poseidon/Foundation/Math/Math3D.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace Poseidon::CockpitControls
{
enum class Kind
{
    Stick,      // leans forward and back, left and right about its foot
    Yoke,       // a light aircraft's: in and out, turned like a wheel
    Collective, // a lever hinged behind, its grip raised
    PedalLeft,  // forward and back
    PedalRight,
    PedalBar, // both feet's in one: turned about its middle
    Throttle  // a lever hinged under it, pushed forward
};

struct Control
{
    Kind kind;
    float lo[3], hi[3]; // the box: the faces wholly in it move
    float pivot[3];
};

// What the pilot does, or is made to by the flight model's helpers
struct Inputs
{
    float forward = 0; // the stick: -1 to 1
    float right = 0;
    float yaw = 0;   // the right pedal in: -1 to 1
    float power = 0; // the collective, the throttle: 0 to 1

    // the hand's pace: no jumps from one step of the simulation to the next
    void Follow(const Inputs& wanted, float deltaT)
    {
        const float most = 3.5f * deltaT, part = 1 - std::exp(-10 * deltaT);
        auto go = [&](float& at, float to, float lo)
        { at += std::clamp((std::clamp(to, lo, 1.0f) - at) * part, -most, most); };
        go(forward, wanted.forward, -1);
        go(right, wanted.right, -1);
        go(yaw, wanted.yaw, -1);
        go(power, wanted.power, 0);
    }
};

constexpr float Degree = 0.01745329f;
constexpr float StickLean = 11 * Degree, YokeTurn = 20 * Degree, YokeTravel = 0.05f;
constexpr float CollectiveRaise = 16 * Degree, CollectiveRest = 0.35f; // (the models' levers stand part raised)
constexpr float PedalTravel = 0.05f, PedalBarTurn = 12 * Degree, ThrottleLean = 24 * Degree;

inline Vector3 ToModel(const float (&at)[3], const Vector3& boundingCenter)
{
    return Vector3(-at[0], at[1], -at[2]) - boundingCenter;
}

// Turned about `pivot`: first `forward` (what is over it goes to +Z), then `right`
// (what is over it goes to +X)
inline Matrix4 Leaned(const Vector3& pivot, float forward, float right)
{
    const float cf = std::cos(forward), sf = std::sin(forward), cr = std::cos(right), sr = std::sin(right);
    Matrix3 turn;
    turn.SetDirectionAside(Vector3(cr, -sr, 0));
    turn.SetDirectionUp(Vector3(sr * cf, cr * cf, sf));
    turn.SetDirection(Vector3(-sr * sf, -cr * sf, cf));
    Matrix4 out;
    out.SetOrientation(turn);
    out.SetPosition(pivot - turn * pivot);
    return out;
}
inline Matrix4 Shifted(const Vector3& by)
{
    Matrix4 out;
    out.SetIdentity();
    out.SetPosition(by);
    return out;
}

// How `control` stands with these inputs, in the game's model frame (+X right,
// +Y up, +Z forward)
inline Matrix4 Placed(const Control& control, const Inputs& in, const Vector3& boundingCenter)
{
    const Vector3 pivot = ToModel(control.pivot, boundingCenter);
    switch (control.kind)
    {
        case Kind::Stick:
            return Leaned(pivot, in.forward * StickLean, in.right * StickLean);
        case Kind::Yoke:
        {
            Matrix4 out = Leaned(pivot, 0, in.right * YokeTurn);
            out.SetPosition(out.Position() + Vector3(0, 0, in.forward * YokeTravel));
            return out;
        }
        case Kind::Collective: // (its grip ahead of the hinge: up is a lean back)
            return Leaned(pivot, -(in.power - CollectiveRest) * CollectiveRaise, 0);
        case Kind::PedalLeft:
            return Shifted(Vector3(0, 0, -in.yaw * PedalTravel));
        case Kind::PedalRight:
            return Shifted(Vector3(0, 0, in.yaw * PedalTravel));
        case Kind::PedalBar:
        {
            // (the right side forward)
            const float a = in.yaw * PedalBarTurn, c = std::cos(a), s = std::sin(a);
            Matrix3 turn;
            turn.SetDirectionAside(Vector3(c, 0, s));
            turn.SetDirectionUp(VUp);
            turn.SetDirection(Vector3(-s, 0, c));
            Matrix4 out;
            out.SetOrientation(turn);
            out.SetPosition(pivot - turn * pivot);
            return out;
        }
        case Kind::Throttle:
            return Leaned(pivot, (in.power - 0.5f) * ThrottleLean, 0);
    }
    return Shifted(VZero);
}

// clang-format off
inline constexpr Control Uh60[] = {
    {Kind::Stick,      {-0.63f, -1.69f, -5.47f}, {-0.49f, -1.20f, -5.27f}, {-0.56f, -1.68f, -5.38f}},
    {Kind::Stick,      { 0.48f, -1.69f, -5.47f}, { 0.62f, -1.20f, -5.27f}, { 0.55f, -1.68f, -5.38f}},
    {Kind::Collective, {-0.37f, -1.70f, -5.27f}, {-0.25f, -1.38f, -4.63f}, {-0.31f, -1.67f, -4.65f}},
    {Kind::Collective, { 0.74f, -1.70f, -5.27f}, { 0.86f, -1.38f, -4.63f}, { 0.80f, -1.67f, -4.65f}},
    {Kind::PedalLeft,  {-0.49f, -1.68f, -5.80f}, {-0.30f, -1.38f, -5.78f}, {}},
    {Kind::PedalRight, {-0.86f, -1.68f, -5.80f}, {-0.67f, -1.38f, -5.78f}, {}},
    {Kind::PedalLeft,  { 0.62f, -1.68f, -5.80f}, { 0.81f, -1.38f, -5.78f}, {}},
    {Kind::PedalRight, { 0.25f, -1.68f, -5.80f}, { 0.44f, -1.38f, -5.78f}, {}}};
inline constexpr Control Ch47[] = {
    {Kind::Stick,      {-0.76f,  0.00f, -7.92f}, {-0.62f,  0.50f, -7.72f}, {-0.69f,  0.02f, -7.83f}},
    {Kind::Stick,      { 0.64f,  0.00f, -7.92f}, { 0.77f,  0.50f, -7.72f}, { 0.71f,  0.02f, -7.83f}},
    {Kind::Collective, {-0.51f,  0.01f, -7.74f}, {-0.38f,  0.32f, -7.11f}, {-0.44f,  0.03f, -7.13f}},
    {Kind::Collective, { 0.89f,  0.01f, -7.74f}, { 1.02f,  0.32f, -7.11f}, { 0.96f,  0.03f, -7.13f}},
    {Kind::PedalLeft,  {-0.62f,  0.01f, -8.28f}, {-0.43f,  0.31f, -8.26f}, {}},
    {Kind::PedalRight, {-1.00f,  0.01f, -8.28f}, {-0.80f,  0.31f, -8.26f}, {}},
    {Kind::PedalLeft,  { 0.77f,  0.01f, -8.28f}, { 0.97f,  0.31f, -8.26f}, {}},
    {Kind::PedalRight, { 0.40f,  0.01f, -8.28f}, { 0.59f,  0.31f, -8.26f}, {}}};
inline constexpr Control Oh58[] = {
    {Kind::Stick,      {-0.45f, -1.82f, -3.51f}, {-0.29f, -1.15f, -3.26f}, {-0.37f, -1.80f, -3.41f}},
    {Kind::Stick,      { 0.25f, -1.82f, -3.51f}, { 0.41f, -1.15f, -3.26f}, { 0.33f, -1.80f, -3.41f}},
    {Kind::Collective, {-0.18f, -1.65f, -3.28f}, {-0.05f, -1.36f, -2.65f}, {-0.11f, -1.62f, -2.68f}}};
// (the gunner's in his own view of the cockpit)
inline constexpr Control Ah1[] = {
    {Kind::Stick,      {-0.57f,  1.15f, -5.73f}, {-0.42f,  1.74f, -5.50f}, {-0.50f,  1.17f, -5.64f}},
    {Kind::Collective, {-0.30f,  1.29f, -5.54f}, {-0.17f,  1.69f, -4.90f}, {-0.23f,  1.32f, -4.93f}},
    {Kind::Stick,      {-0.87f,  1.43f, -6.80f}, {-0.74f,  1.69f, -6.67f}, {-0.80f,  1.44f, -6.73f}},
    {Kind::Collective, {-0.29f,  1.20f, -6.82f}, {-0.16f,  1.65f, -6.18f}, {-0.22f,  1.28f, -6.20f}}};
inline constexpr Control Ah64[] = {
    {Kind::Stick,      {-0.64f,  1.65f,  0.08f}, {-0.50f,  2.13f,  0.24f}, {-0.57f,  1.66f,  0.12f}},
    {Kind::Collective, {-0.35f,  1.93f,  0.04f}, {-0.24f,  2.09f,  0.30f}, {-0.29f,  1.80f,  0.70f}},
    {Kind::Stick,      {-0.64f,  1.23f, -1.34f}, {-0.51f,  1.69f, -1.14f}, {-0.57f,  1.25f, -1.28f}},
    {Kind::Collective, {-0.41f,  1.55f, -1.23f}, {-0.30f,  1.72f, -0.90f}, {-0.35f,  1.45f, -0.55f}}};
inline constexpr Control Mi17[] = {
    {Kind::Stick,      {-0.28f,  2.63f, -6.35f}, {-0.17f,  3.29f, -6.21f}, {-0.22f,  2.65f, -6.33f}},
    {Kind::Stick,      {-1.67f,  2.63f, -6.35f}, {-1.56f,  3.29f, -6.21f}, {-1.61f,  2.65f, -6.33f}},
    {Kind::Collective, { 0.06f,  2.64f, -6.24f}, { 0.16f,  3.15f, -5.80f}, { 0.10f,  2.67f, -5.82f}},
    {Kind::Collective, {-1.32f,  2.64f, -6.24f}, {-1.21f,  3.15f, -5.80f}, {-1.27f,  2.67f, -5.82f}},
    {Kind::PedalBar,   {-0.50f,  2.64f, -6.66f}, { 0.17f,  2.83f, -6.54f}, {-0.16f,  2.73f, -6.60f}},
    {Kind::PedalBar,   {-1.88f,  2.64f, -6.66f}, {-1.21f,  2.83f, -6.54f}, {-1.54f,  2.73f, -6.60f}}};
inline constexpr Control Mi24[] = {
    {Kind::Stick,      {-5.84f, -2.91f, -16.72f}, {-5.74f, -2.36f, -16.53f}, {-5.78f, -2.89f, -16.70f}},
    {Kind::Collective, {-5.58f, -2.92f, -16.54f}, {-5.49f, -2.45f, -16.20f}, {-5.54f, -2.90f, -16.24f}},
    {Kind::PedalLeft,  {-5.73f, -2.82f, -17.12f}, {-5.57f, -2.54f, -16.97f}, {}},
    {Kind::PedalRight, {-5.97f, -2.82f, -17.12f}, {-5.81f, -2.54f, -16.97f}, {}},
    {Kind::Stick,      {-5.84f, -3.75f, -18.10f}, {-5.73f, -3.09f, -17.80f}, {-5.78f, -3.62f, -17.95f}}};
inline constexpr Control Mh60k[] = {
    {Kind::Stick,      {-0.72f, -1.33f, -6.68f}, {-0.64f, -0.70f, -6.38f}, {-0.68f, -1.31f, -6.50f}},
    {Kind::Stick,      { 0.60f, -1.33f, -6.68f}, { 0.68f, -0.70f, -6.38f}, { 0.64f, -1.31f, -6.50f}},
    {Kind::Collective, {-0.39f, -1.45f, -6.33f}, {-0.26f, -0.91f, -5.60f}, {-0.33f, -1.40f, -5.70f}}};
inline constexpr Control A10[] = {
    {Kind::Stick,      {-0.26f,  0.13f, -1.36f}, {-0.17f,  0.79f, -1.28f}, {-0.21f,  0.15f, -1.32f}}};
inline constexpr Control Su25[] = {
    {Kind::Stick,      {-0.05f,  1.32f, -3.45f}, { 0.06f,  1.93f, -3.34f}, { 0.01f,  1.34f, -3.43f}},
    {Kind::Throttle,   { 0.22f,  1.75f, -3.35f}, { 0.36f,  1.84f, -3.25f}, { 0.29f,  1.60f, -3.30f}}};
inline constexpr Control Cessna[] = {
    {Kind::Yoke,       { 0.08f,  0.80f, -1.625f}, { 0.54f, 1.06f, -1.54f}, { 0.303f, 0.923f, -1.60f}},
    {Kind::Yoke,       {-0.52f,  0.80f, -1.625f}, {-0.06f, 1.06f, -1.54f}, {-0.283f, 0.923f, -1.60f}}};
// clang-format on

// What the pilot has in his hands: the middle of the stick's grip and of the
// collective's or throttle's, which way each goes from there (his thumb's end),
// and which of the model's controls they are (from 0; -1: as his animation has
// that hand). His feet go on the first left and right pedals of the list.
struct Held
{
    int control = -1;
    float at[3] = {0, 0, 0}, along[3] = {0, 1, 0};
};
struct PilotHands
{
    Held right, left;
};

// clang-format off
inline constexpr PilotHands Uh60Hands {{0, {-0.560f, -1.262f, -5.303f}, {0, 1, -0.10f}}, {2, {-0.305f, -1.487f, -5.085f}, {0, 0.45f, -0.89f}}};
inline constexpr PilotHands Mh60kHands{{0, {-0.676f, -0.800f, -6.434f}, {0, 1, 0}},      {2, {-0.325f, -1.055f, -6.155f}, {0, 0.61f, -0.79f}}};
inline constexpr PilotHands Ch47Hands {{0, {-0.691f,  0.425f, -7.752f}, {0, 1, -0.10f}}, {2, {-0.438f,  0.196f, -7.545f}, {0, 0.42f, -0.90f}}};
inline constexpr PilotHands Oh58Hands {{0, {-0.371f, -1.235f, -3.300f}, {0, 1, -0.05f}}, {2, {-0.111f, -1.448f, -3.120f}, {0, 0.45f, -0.89f}}};
inline constexpr PilotHands Ah1Hands  {{0, {-0.496f,  1.655f, -5.538f}, {0, 1, -0.05f}}, {1, {-0.232f,  1.600f, -5.385f}, {0, 0.43f, -0.90f}}};
inline constexpr PilotHands Ah64Hands {{0, {-0.575f,  2.060f,  0.200f}, {0, 1, -0.08f}}, {1, {-0.291f,  2.015f,  0.165f}, {0, 0.46f, -0.89f}}};
inline constexpr PilotHands Mi17Hands {{0, {-0.222f,  3.180f, -6.247f}, {0, 1, 0}},      {2, { 0.108f,  3.010f, -6.120f}, {0, 0.76f, -0.65f}}};
inline constexpr PilotHands Mi24Hands {{0, {-5.790f, -2.460f, -16.570f}, {0, 1, 0.13f}}, {1, {-5.543f, -2.585f, -16.435f}, {0, 0.82f, -0.57f}}};
inline constexpr PilotHands A10Hands  {{0, {-0.220f,  0.695f, -1.320f}, {0, 1, 0}},      {}};
// (the left palm down on the throttle's bar)
inline constexpr PilotHands Su25Hands {{0, { 0.005f,  1.830f, -3.368f}, {0, 1, 0.08f}},  {1, { 0.290f,  1.800f, -3.300f}, {-1, 0, 0}}};
// (both on the horns of his yoke)
inline constexpr PilotHands CessnaHands{{0, {0.131f,  0.940f, -1.585f}, {0, 1, -0.13f}}, {0, { 0.475f,  0.940f, -1.585f}, {0, 1, -0.13f}}};
// clang-format on

struct List
{
    const Control* first = nullptr;
    size_t count = 0;
    constexpr List() = default;
    template <size_t N>
    constexpr List(const Control (&all)[N]) : first(all), count(N)
    {
    }
    const Control* begin() const { return first; }
    const Control* end() const { return first + count; }
    bool empty() const { return count == 0; }
};

// Those of the model of this name (its file's, without folder or ending, lower case)
struct Known
{
    std::string_view model;
    List controls;
    const PilotHands* hands;
};
inline constexpr Known Models[] = {
    {"uh-60", Uh60, &Uh60Hands},        {"uh-60mg", Uh60, &Uh60Hands},     {"gr_uh60", Uh60, &Uh60Hands},
    {"gr_uh60mg", Uh60, &Uh60Hands},    {"gr_mh60k", Mh60k, &Mh60kHands},  {"gr_mh60k_grey", Mh60k, &Mh60kHands}, {"ch-47d", Ch47, &Ch47Hands},
    {"kiowa", Oh58, &Oh58Hands},        {"gr_oh58", Oh58, &Oh58Hands},     {"ah1_cobra", Ah1, &Ah1Hands},
    {"gr_ah1", Ah1, &Ah1Hands},         {"apac", Ah64, &Ah64Hands},        {"gr_ah64a", Ah64, &Ah64Hands},
    {"gr_ah64d", Ah64, &Ah64Hands},     {"gr_ah64d_cpg", Ah64, &Ah64Hands}, {"gr_ah64d_lb", Ah64, &Ah64Hands},
    {"mi17_hip", Mi17, &Mi17Hands},     {"gr_mi17", Mi17, &Mi17Hands},     {"gr_mi8", Mi17, &Mi17Hands},
    {"mi24_hind", Mi24, &Mi24Hands},    {"gr_mi24p", Mi24, &Mi24Hands},    {"gr_mi24v", Mi24, &Mi24Hands},
    {"a10", A10, &A10Hands},            {"su25", Su25, &Su25Hands},        {"cessna182", Cessna, &CessnaHands}};
inline const Known* Find(std::string_view model)
{
    for (const Known& known : Models)
    {
        if (known.model == model)
        {
            return &known;
        }
    }
    return nullptr;
}
inline List Of(std::string_view model)
{
    const Known* known = Find(model);
    return known ? known->controls : List();
}

// Where the ball of the pilot's foot goes: over the middle of its pedal, his
// sole's thickness nearer him (`at`, the file's frame), and how far in it is
// pushed. False: that model has no pedals, `by` alone.
constexpr float SoleThick = 0.045f, BarFeet = 0.20f;
inline bool OnPedal(const List& controls, bool right, float (&at)[3])
{
    for (const Control& control : controls)
    {
        const bool bar = control.kind == Kind::PedalBar;
        if (!bar && control.kind != (right ? Kind::PedalRight : Kind::PedalLeft))
        {
            continue;
        }
        const float up = bar ? 0.9f : 0.6f;
        at[0] = (control.lo[0] + control.hi[0]) / 2 + (bar ? (right ? -BarFeet : BarFeet) : 0);
        at[1] = control.lo[1] + (control.hi[1] - control.lo[1]) * up;
        at[2] = (control.lo[2] + control.hi[2]) / 2 + SoleThick;
        return true;
    }
    return false;
}

// Whether a face of this texture can be part of one: not the seats and boxes beside them
inline bool MayMove(std::string_view texture)
{
    for (const std::string_view other : {"sedack", "sedadl", "cargo", "podruck", "podlaha"})
    {
        if (texture.find(other) != std::string_view::npos)
        {
            return false;
        }
    }
    return true;
}
} // namespace Poseidon::CockpitControls
