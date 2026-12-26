#include <Poseidon/Asset/Formats/GhostRecon/GhostReconConvert.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <stdexcept>

namespace Poseidon::Asset::Formats::GhostRecon
{
namespace
{
bool EqualsIgnoreCase(const std::string& a, const char* b)
{
    size_t n = std::strlen(b);
    if (a.size() != n)
    {
        return false;
    }
    for (size_t i = 0; i < n; i++)
    {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
        {
            return false;
        }
    }
    return true;
}

// Column c, row r of the 3x3 part.
float& At(Affine& a, int r, int c)
{
    return a.m[c * 3 + r];
}

float At(const Affine& a, int r, int c)
{
    return a.m[c * 3 + r];
}

Affine Multiply(const Affine& a, const Affine& b)
{
    Affine out;
    for (int r = 0; r < 3; r++)
    {
        for (int c = 0; c < 3; c++)
        {
            At(out, r, c) = At(a, r, 0) * At(b, 0, c) + At(a, r, 1) * At(b, 1, c) + At(a, r, 2) * At(b, 2, c);
        }
        out.m[9 + r] = At(a, r, 0) * b.m[9] + At(a, r, 1) * b.m[10] + At(a, r, 2) * b.m[11] + a.m[9 + r];
    }
    return out;
}

// Inverse of a rotation + translation.
Affine InverseRigid(const Affine& a)
{
    Affine out;
    for (int r = 0; r < 3; r++)
    {
        for (int c = 0; c < 3; c++)
        {
            At(out, r, c) = At(a, c, r);
        }
    }
    for (int r = 0; r < 3; r++)
    {
        out.m[9 + r] = -(At(out, r, 0) * a.m[9] + At(out, r, 1) * a.m[10] + At(out, r, 2) * a.m[11]);
    }
    return out;
}

// Bone pose from a position and a unit quaternion (x, y, z, w).
Affine FromPose(const Vec3& p, Quat q)
{
    float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (len > 0)
    {
        q.x /= len, q.y /= len, q.z /= len, q.w /= len;
    }
    Affine a;
    At(a, 0, 0) = 1 - 2 * (q.y * q.y + q.z * q.z);
    At(a, 0, 1) = 2 * (q.x * q.y - q.z * q.w);
    At(a, 0, 2) = 2 * (q.x * q.z + q.y * q.w);
    At(a, 1, 0) = 2 * (q.x * q.y + q.z * q.w);
    At(a, 1, 1) = 1 - 2 * (q.x * q.x + q.z * q.z);
    At(a, 1, 2) = 2 * (q.y * q.z - q.x * q.w);
    At(a, 2, 0) = 2 * (q.x * q.z - q.y * q.w);
    At(a, 2, 1) = 2 * (q.y * q.z + q.x * q.w);
    At(a, 2, 2) = 1 - 2 * (q.x * q.x + q.y * q.y);
    a.m[9] = p.x, a.m[10] = p.y, a.m[11] = p.z;
    return a;
}

// Engine axis i is Ghost Recon axis AxisSource[i] times AxisSign[i] (see ToEngine).
constexpr int AxisSource[3] = {0, 2, 1};
constexpr float AxisSign[3] = {1, 1, 1};
// The sole of a character's boot below its toe bones, centimetres.
constexpr float SoleBelowToes = 3;

// Ghost Recon space -> engine space for a transform: C a C^-1, positions scaled.
Affine ToEngineSpace(const Affine& a, float scale)
{
    Affine out;
    for (int r = 0; r < 3; r++)
    {
        for (int c = 0; c < 3; c++)
        {
            At(out, r, c) = AxisSign[r] * AxisSign[c] * At(a, AxisSource[r], AxisSource[c]);
        }
        out.m[9 + r] = AxisSign[r] * a.m[9 + AxisSource[r]] * scale;
    }
    return out;
}

Vec3 SamplePosition(const std::vector<BoneTrack::PositionKey>& keys, uint32_t tick, const Vec3& fallback)
{
    if (keys.empty())
    {
        return fallback;
    }
    if (tick <= keys.front().tick)
    {
        return keys.front().position;
    }
    for (size_t i = 1; i < keys.size(); i++)
    {
        if (tick <= keys[i].tick)
        {
            const auto& a = keys[i - 1];
            const auto& b = keys[i];
            float t = b.tick > a.tick ? float(tick - a.tick) / float(b.tick - a.tick) : 0;
            return {a.position.x + (b.position.x - a.position.x) * t, a.position.y + (b.position.y - a.position.y) * t,
                    a.position.z + (b.position.z - a.position.z) * t};
        }
    }
    return keys.back().position;
}

Quat SampleRotation(const std::vector<BoneTrack::RotationKey>& keys, uint32_t tick, const Quat& fallback)
{
    if (keys.empty())
    {
        return fallback;
    }
    if (tick <= keys.front().tick)
    {
        return keys.front().rotation;
    }
    for (size_t i = 1; i < keys.size(); i++)
    {
        if (tick <= keys[i].tick)
        {
            const auto& a = keys[i - 1].rotation;
            Quat b = keys[i].rotation;
            float t = keys[i].tick > keys[i - 1].tick
                          ? float(tick - keys[i - 1].tick) / float(keys[i].tick - keys[i - 1].tick)
                          : 0;
            if (a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0)
            {
                b = {-b.x, -b.y, -b.z, -b.w};
            }
            // normalised lerp; keys are dense enough for it to match slerp
            Quat q{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t};
            return q;
        }
    }
    return keys.back().rotation;
}

// a towards b by t (normalised lerp, the shorter way round)
Quat Blend(const Quat& a, Quat b, float t)
{
    if (a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0)
    {
        b = {-b.x, -b.y, -b.z, -b.w};
    }
    Quat q{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t};
    const float len = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return len > 0 ? Quat{q.x / len, q.y / len, q.z / len, q.w / len} : a;
}
} // namespace

std::vector<Affine> AnimatedPose(const Model& model, const Animation& anim, uint32_t tick)
{
    std::vector<Affine> world(model.bones.size());
    for (size_t i = 0; i < model.bones.size(); i++)
    {
        const Bone& b = model.bones[i];
        Vec3 p = b.position;
        Quat q = b.rotation;
        for (const auto& t : anim.tracks)
        {
            if (t.bone == b.name)
            {
                p = SamplePosition(t.positions, tick, p);
                q = SampleRotation(t.rotations, tick, q);
            }
        }
        Affine local = FromPose(p, q);
        world[i] = b.parent >= 0 ? Multiply(world[b.parent], local) : local;
    }
    return world;
}

Vec3 ToBoneLocal(const Affine& bone, const Vec3& worldDirection)
{
    Affine inv = InverseRigid(bone);
    return {At(inv, 0, 0) * worldDirection.x + At(inv, 0, 1) * worldDirection.y + At(inv, 0, 2) * worldDirection.z,
            At(inv, 1, 0) * worldDirection.x + At(inv, 1, 1) * worldDirection.y + At(inv, 1, 2) * worldDirection.z,
            At(inv, 2, 0) * worldDirection.x + At(inv, 2, 1) * worldDirection.y + At(inv, 2, 2) * worldDirection.z};
}

std::vector<Affine> BindPose(const Model& model)
{
    std::vector<Affine> world(model.bones.size());
    for (size_t i = 0; i < model.bones.size(); i++)
    {
        const Bone& b = model.bones[i];
        Affine local = FromPose(b.position, b.rotation);
        world[i] = b.parent >= 0 ? Multiply(world[b.parent], local) : local;
    }
    return world;
}

namespace
{
struct TrackSet
{
    std::vector<const BoneTrack*> tracks;
    uint32_t first = 0, last = 0;
};

TrackSet MatchTracks(const Model& skeleton, const Animation& anim, std::set<uint32_t>* ticks)
{
    TrackSet set;
    set.tracks.assign(skeleton.bones.size(), nullptr);
    std::set<uint32_t> local;
    for (const auto& t : anim.tracks)
    {
        for (size_t b = 0; b < skeleton.bones.size(); b++)
        {
            if (skeleton.bones[b].name == t.bone)
            {
                set.tracks[b] = &t;
            }
        }
        for (const auto& k : t.positions)
        {
            local.insert(k.tick);
        }
        for (const auto& k : t.rotations)
        {
            local.insert(k.tick);
        }
    }
    if (local.empty())
    {
        local.insert(0);
    }
    set.first = *local.begin();
    set.last = *local.rbegin();
    if (ticks)
    {
        ticks->insert(local.begin(), local.end());
    }
    return set;
}

// World pose of every bone at one tick of a matched animation; the root is
// turned by `rootTurn` when the animation keys its rotation (see ToRtm).
std::vector<Affine> PoseAt(const Model& skeleton, const TrackSet& tracks, uint32_t tick, int root,
                           const Affine* rootTurn)
{
    std::vector<Affine> world(skeleton.bones.size());
    for (size_t b = 0; b < skeleton.bones.size(); b++)
    {
        const Bone& bone = skeleton.bones[b];
        Vec3 p = bone.position;
        Quat q = bone.rotation;
        if (const BoneTrack* track = tracks.tracks[b])
        {
            p = SamplePosition(track->positions, tick, p);
            q = SampleRotation(track->rotations, tick, q);
        }
        Affine local = FromPose(p, q);
        if (static_cast<int>(b) == root && rootTurn && tracks.tracks[b] && !tracks.tracks[b]->rotations.empty())
        {
            local = Multiply(*rootTurn, local);
        }
        world[b] = bone.parent >= 0 ? Multiply(world[bone.parent], local) : local;
    }
    return world;
}
} // namespace

bool IsUpperBody(const std::string& grBone)
{
    static const char* upper[] = {"SpineMid", "SpineTop", "Neck2",  "Neck",     "Head", "RBicep",
                                  "RForearm", "RHand",    "LBicep", "LForearm", "LHand"};
    for (const char* name : upper)
    {
        if (grBone == name)
        {
            return true;
        }
    }
    return false;
}

std::string EngineBoneName(const std::string& grBone)
{
    if (grBone == "Head")
    {
        return "hlava";
    }
    if (grBone == "Neck")
    {
        return "krk";
    }
    if (grBone == "RHand")
    {
        return "pruka";
    }
    if (grBone == "LHand")
    {
        return "lruka";
    }
    return grBone;
}

float SoldierLift(const Model& skeleton, float scale)
{
    const std::vector<Affine> bind = BindPose(skeleton);
    float toes = 1e9f;
    for (size_t b = 0; b < skeleton.bones.size(); b++)
    {
        if (skeleton.bones[b].name == "LToe" || skeleton.bones[b].name == "RToe")
        {
            toes = std::min(toes, bind[b].m[11]);
        }
    }
    if (toes >= 1e9f)
    {
        return 0;
    }
    return -(toes * scale - SoleBelowToes * 0.01f);
}

namespace
{
Vec3 Sub(const Vec3& a, const Vec3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
Vec3 Plus(const Vec3& a, const Vec3& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
float Dot(const Vec3& a, const Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Cross(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 Scaled(const Vec3& a, float s)
{
    return {a.x * s, a.y * s, a.z * s};
}
Vec3 Unit(const Vec3& a)
{
    const float l = std::sqrt(Dot(a, a));
    return l > 1e-9f ? Scaled(a, 1 / l) : Vec3{0, 0, 0};
}
Vec3 Origin(const Affine& a)
{
    return {a.m[9], a.m[10], a.m[11]};
}

// The rotation turning direction `from` onto `to` (shortest arc).
Affine RotationBetween(const Vec3& from, const Vec3& to)
{
    const Vec3 f = Unit(from), t = Unit(to);
    const Vec3 axis = Cross(f, t);
    const float s = std::sqrt(Dot(axis, axis)), c = Dot(f, t);
    Affine r;
    if (s < 1e-7f)
    {
        return r;
    }
    const Vec3 k = Scaled(axis, 1 / s);
    const float kv[3] = {k.x, k.y, k.z};
    for (int i = 0; i < 3; i++)
    {
        for (int j = 0; j < 3; j++)
        {
            float v = (1 - c) * kv[i] * kv[j];
            if (i == j)
            {
                v += c;
            }
            else
            {
                const int sign = ((j - i + 3) % 3 == 1) ? -1 : 1;
                v += sign * s * kv[3 - i - j];
            }
            At(r, i, j) = v;
        }
    }
    return r;
}

// `w` turned by rotation `r` about point `p`.
Affine RotatedAbout(const Affine& r, const Vec3& p, const Affine& w)
{
    Affine out = Multiply(r, w);
    const Vec3 d = Sub(Origin(w), p);
    out.m[9] = At(r, 0, 0) * d.x + At(r, 0, 1) * d.y + At(r, 0, 2) * d.z + p.x;
    out.m[10] = At(r, 1, 0) * d.x + At(r, 1, 1) * d.y + At(r, 1, 2) * d.z + p.y;
    out.m[11] = At(r, 2, 0) * d.x + At(r, 2, 1) * d.y + At(r, 2, 2) * d.z + p.z;
    return out;
}

// Two-bone reach: the arm (upper arm, forearm, hand bones, world transforms)
// bent at the shoulder and elbow so the hand is at `goal` (position and
// orientation); the elbow stays on the side it bends to, the bones keep their
// lengths (out of reach, the arm points at the goal as far as it goes).
void ReachLeftHand(std::vector<Affine>& world, const int arm[3], const Affine& goal)
{
    const Vec3 s = Origin(world[arm[0]]), e = Origin(world[arm[1]]), h = Origin(world[arm[2]]);
    const Vec3 t = Origin(goal);
    const float a = std::sqrt(Dot(Sub(e, s), Sub(e, s))), b = std::sqrt(Dot(Sub(h, e), Sub(h, e)));
    const Vec3 toGoal = Sub(t, s);
    float d = std::sqrt(Dot(toGoal, toGoal));
    if (a < 1e-6f || b < 1e-6f || d < 1e-6f)
    {
        return;
    }
    d = std::clamp(d, std::fabs(a - b) + 1e-4f, a + b - 1e-4f);
    const Vec3 u = Unit(toGoal);
    // the elbow's side: its old offset from the shoulder-goal line
    Vec3 side = Sub(Sub(e, s), Scaled(u, Dot(Sub(e, s), u)));
    if (Dot(side, side) < 1e-12f)
    {
        side = Cross(u, Vec3{0, 0, 1});
    }
    side = Unit(side);
    const float cosA = std::clamp((a * a + d * d - b * b) / (2 * a * d), -1.0f, 1.0f);
    const float sinA = std::sqrt(1 - cosA * cosA);
    const Vec3 elbow{s.x + a * (u.x * cosA + side.x * sinA), s.y + a * (u.y * cosA + side.y * sinA),
                     s.z + a * (u.z * cosA + side.z * sinA)};
    const Vec3 hand{s.x + u.x * d, s.y + u.y * d, s.z + u.z * d};

    const Affine r1 = RotationBetween(Sub(e, s), Sub(elbow, s));
    world[arm[0]] = RotatedAbout(r1, s, world[arm[0]]);
    Affine fore = RotatedAbout(r1, s, world[arm[1]]);
    const Vec3 handAfter = Origin(RotatedAbout(r1, s, world[arm[2]]));
    const Affine r2 = RotationBetween(Sub(handAfter, elbow), Sub(hand, elbow));
    world[arm[1]] = RotatedAbout(r2, elbow, fore);
    Affine handPose = goal;
    handPose.m[9] = hand.x, handPose.m[10] = hand.y, handPose.m[11] = hand.z;
    world[arm[2]] = handPose;
}
} // namespace

// The transform from the right hand's bind frame to a weapon slung on the
// back (the launcher, or the rifle) or the rifle across the chest, in the bind
// pose, Ghost Recon space (the character faces -Y, so +Y is behind him and -X
// his right): diagonally across the back, the rifle's muzzle over the left
// shoulder and the launcher's over the right. Identity without the bones.
static Affine SlungWeapon(const Model& skeleton, float scale, bool launcher, bool onChest)
{
    const std::vector<Affine> bind = BindPose(skeleton);
    std::vector<Affine> bindInverse = bind;
    for (auto& a : bindInverse)
    {
        a = InverseRigid(a);
    }
    int spine = -1, rightHand = -1;
    for (size_t b = 0; b < skeleton.bones.size(); b++)
    {
        if (skeleton.bones[b].name == "SpineTop")
        {
            spine = static_cast<int>(b);
        }
        if (skeleton.bones[b].name == "RHand")
        {
            rightHand = static_cast<int>(b);
        }
    }
    // `up` +1: the muzzle up (on the back, the gun's top facing out behind him);
    // -1: the muzzle down (across the chest, the top facing out in front).
    // `rolled`: turned a quarter clockwise about the barrel (seen from the butt),
    // the top to the gun's right, so a magazine lies along the back, not in it.
    auto slung = [&](float side, float behind, float gripBack, float up = 1, bool rolled = false) -> Affine
    {
        if (spine < 0 || rightHand < 0)
        {
            return {};
        }
        const float unit = 0.01f / scale; // centimetres in the skeleton's units
        Vec3 barrel{side, 0, up};
        float len = std::sqrt(barrel.x * barrel.x + barrel.z * barrel.z);
        barrel = {barrel.x / len, 0, barrel.z / len};
        auto cross = [](const Vec3& a, const Vec3& b)
        { return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
        Vec3 top{0, up, 0};
        if (rolled)
        {
            top = cross(barrel, top);
        }
        const Vec3 aside = cross(barrel, top);
        const Affine& s = bind[spine];
        Affine frame;
        for (int r = 0; r < 3; r++)
        {
            const float a[3] = {aside.x, aside.y, aside.z}, f[3] = {barrel.x, barrel.y, barrel.z},
                        t[3] = {top.x, top.y, top.z};
            At(frame, r, 0) = a[r];
            At(frame, r, 1) = f[r];
            At(frame, r, 2) = t[r];
        }
        frame.m[9] = s.m[9] - barrel.x * gripBack * unit;
        frame.m[10] = s.m[10] + behind * unit;
        frame.m[11] = s.m[11] - barrel.z * gripBack * unit;
        return Multiply(frame, bindInverse[rightHand]);
    };
    if (launcher)
    {
        return slung(-0.45f, 8, 5); // close to the back
    }
    // across the chest instead (WeaponPlacement::rifleOnChest): hanging on its
    // sling in front, the muzzle down to his right, the grip at the stomach
    return onChest ? slung(-0.6f, -22, -12, -1) : slung(0.45f, 14, 20, 1, true);
}

RtmAnimation ToRtm(const Model& skeleton, const Animation& anim, float scale, bool inPlace, const Animation* upper,
                   WeaponPlacement weapons, const Animation* upper2, float upperMix)
{
    RtmAnimation rtm;
    const size_t nBones = skeleton.bones.size();
    if (nBones == 0)
    {
        throw std::runtime_error("the skeleton model has no bones");
    }
    int rightHand = -1;
    for (size_t b = 0; b < nBones; b++)
    {
        rtm.bones.push_back(EngineBoneName(skeleton.bones[b].name));
        if (skeleton.bones[b].name == "RHand")
        {
            rightHand = static_cast<int>(b);
        }
    }
    // Weapon bones the engine drives weapons and launchers with; they follow the right hand.
    if (rightHand >= 0)
    {
        rtm.bones.push_back(WeaponBone);
        rtm.bones.push_back(LauncherBone);
    }

    int leftArm[3] = {-1, -1, -1}; // upper arm, forearm, hand
    for (size_t b = 0; b < nBones; b++)
    {
        const std::string& n = skeleton.bones[b].name;
        const int i = n == "LBicep" ? 0 : n == "LForearm" ? 1 : n == "LHand" ? 2 : -1;
        if (i >= 0)
        {
            leftArm[i] = static_cast<int>(b);
        }
    }
    if (leftArm[1] < 0 || leftArm[2] < 0)
    {
        leftArm[0] = -1;
    }

    std::set<uint32_t> ticks;
    TrackSet main = MatchTracks(skeleton, anim, &ticks);
    TrackSet top, top2;
    if (upper)
    {
        top = MatchTracks(skeleton, *upper, nullptr);
    }
    if (upper && upper2)
    {
        top2 = MatchTracks(skeleton, *upper2, nullptr);
    }

    const std::vector<Affine> bind = BindPose(skeleton);
    std::vector<Affine> bindInverse = bind;
    for (auto& a : bindInverse)
    {
        a = InverseRigid(a);
    }

    // Slung weapons, in the bind pose (Ghost Recon space: the character faces
    // -Y, so +Y is behind him and -X his right): diagonally across the back,
    // the rifle's muzzle over the left shoulder and the launcher's over the
    // right; the launcher's top facing out, the rifle on its side (its magazine
    // along the back). A weapon's frame is the right hand's (grip at the origin, barrel along +Y, top along +Z), so each is given as
    // the transform from the hand's bind frame to the slung frame.
    int spine = -1;
    for (size_t b = 0; b < nBones; b++)
    {
        if (skeleton.bones[b].name == "SpineTop")
        {
            spine = static_cast<int>(b);
        }
    }
    const Affine rifleSlung = SlungWeapon(skeleton, scale, false, weapons.rifleOnChest);
    const Affine launcherSlung = SlungWeapon(skeleton, scale, true, false);

    const uint32_t first = main.first;
    const uint32_t last = main.last;
    int root = -1;
    for (size_t b = 0; b < nBones; b++)
    {
        if (skeleton.bones[b].parent < 0)
        {
            root = static_cast<int>(b);
            break;
        }
    }

    // Horizontal root travel over the cycle (Ghost Recon X/Y; Z is up). The
    // engine moves soldiers by their moves' speed and plays their animations in
    // place (it never takes the step out of a soldier's animation, as the stock
    // ones have none), so the travel is taken out of the root here: otherwise the
    // body would slide ahead through each cycle and jump back when it loops. The
    // step is still written (the travel of the bones as the engine has them).
    // Ghost Recon animates characters facing +X, while the meshes face -Y in
    // their bind pose: an animated root is turned a quarter round about the
    // vertical to match the mesh.
    const bool turnRoot = root >= 0 && main.tracks[root] && !main.tracks[root]->rotations.empty();
    Affine quarterTurn; // +X -> -Y, +Y -> +X
    At(quarterTurn, 0, 0) = 0, At(quarterTurn, 1, 0) = -1;
    At(quarterTurn, 0, 1) = 1, At(quarterTurn, 1, 1) = 0;

    Vec3 rootTravel{0, 0, 0};
    if (inPlace && root >= 0 && main.tracks[root])
    {
        Vec3 a = SamplePosition(main.tracks[root]->positions, first, skeleton.bones[root].position);
        Vec3 b = SamplePosition(main.tracks[root]->positions, last, skeleton.bones[root].position);
        Vec3 d{b.x - a.x, b.y - a.y, 0};
        if (turnRoot)
        {
            d = {d.y, -d.x, 0};
        }
        Vec3 travel = ToEngine(d, scale);
        rtm.stepX = travel.x;
        rtm.stepZ = travel.z;
        rootTravel = {b.x - a.x, b.y - a.y, 0};
    }

    // Ghost Recon animates with the ground at height 0, while the characters'
    // bind pose has its origin at the hips; the converted soldier is raised so
    // its feet are at the origin, like the stock soldiers (see SoldierLift),
    // which is the animations' ground: each bone's transform takes the raised
    // bind pose (rather than the original) to the animated pose.
    const float lift = SoldierLift(skeleton, scale);
    auto lifted = [lift](Affine m)
    {
        // m * T(lift down)
        m.m[9] -= lift * m.m[3];
        m.m[10] -= lift * m.m[4];
        m.m[11] -= lift * m.m[5];
        return m;
    };

    for (uint32_t tick : ticks)
    {
        float time = last > first ? float(tick - first) / float(last - first) : 0;
        uint32_t topTick = top.first + static_cast<uint32_t>((top.last - top.first) * time);
        uint32_t top2Tick = top2.first + static_cast<uint32_t>((top2.last - top2.first) * time);
        // The equipment (upper) animation's own pose, for the upper body's facing.
        std::vector<Affine> topWorld;
        if (upper)
        {
            topWorld = PoseAt(skeleton, top, topTick, root, &quarterTurn);
        }
        std::vector<Affine> world(nBones);
        for (size_t b = 0; b < nBones; b++)
        {
            const Bone& bone = skeleton.bones[b];
            Vec3 p = bone.position;
            Quat q = bone.rotation;
            bool fromTop = upper && top.tracks[b] && IsUpperBody(bone.name);
            const BoneTrack* track = fromTop ? top.tracks[b] : main.tracks[b];
            uint32_t at = fromTop ? topTick : tick;
            if (track)
            {
                p = SamplePosition(track->positions, at, p);
                q = SampleRotation(track->rotations, at, q);
            }
            // a second upper-body animation mixed in (e.g. the rifle a little lowered)
            if (fromTop && upper2 && top2.tracks[b])
            {
                q = Blend(q, SampleRotation(top2.tracks[b]->rotations, top2Tick, q), upperMix);
            }
            if (static_cast<int>(b) == root)
            {
                p = {p.x - rootTravel.x * time, p.y - rootTravel.y * time, p.z};
            }
            Affine local = FromPose(p, q);
            if (static_cast<int>(b) == root && turnRoot)
            {
                local = Multiply(quarterTurn, local);
            }

            world[b] = bone.parent >= 0 ? Multiply(world[bone.parent], local) : local;
            // Where the upper body joins the legs, keep the equipment animation's
            // facing: its hips are often turned (a bladed stance) with the spine
            // twisted back to aim ahead, so on the movement animation's square
            // hips the inherited twist would turn the whole upper body away.
            const bool parentFromTop =
                bone.parent >= 0 && upper && top.tracks[bone.parent] && IsUpperBody(skeleton.bones[bone.parent].name);
            if (fromTop && !parentFromTop && bone.parent >= 0)
            {
                for (int k = 0; k < 9; k++)
                {
                    world[b].m[k] = topWorld[b].m[k];
                }
            }
        }
        // A second upper-body animation mixed in (the jog's lowered rifle) turns
        // both arms part of the way, which moves the hands apart: the rifle
        // follows the right hand and the left one comes off it. The left arm is
        // bent back (shoulder and elbow, the elbow kept on its side) so the left
        // hand holds the rifle where the main animation has it, relative to the
        // right hand.
        // arms swung forward about the line through both shoulders (a rigid turn
        // of both arms, so the hands keep their hold), toward where the hands are
        int rightArm0 = -1;
        for (size_t b = 0; b < nBones; b++)
        {
            if (skeleton.bones[b].name == "RBicep")
            {
                rightArm0 = static_cast<int>(b);
            }
        }
        if (weapons.armsForward != 0 && leftArm[0] >= 0 && rightArm0 >= 0 && spine >= 0)
        {
            const Vec3 ls = Origin(world[leftArm[0]]), rs = Origin(world[rightArm0]);
            const Vec3 axis = Unit(Sub(ls, rs));
            const Vec3 mid = Scaled(Vec3{ls.x + rs.x, ls.y + rs.y, ls.z + rs.z}, 0.5f);
            const Vec3 hands = Scaled(Plus(Origin(world[leftArm[2]]), Origin(world[rightHand])), 0.5f);
            // ahead: where the hands are from the shoulders, level (Ghost Recon: Z up)
            Vec3 ahead = Sub(hands, mid);
            ahead.z = 0;
            auto turn = [&](float angle)
            {
                // rotation about `axis` by angle (Rodrigues)
                const float c = std::cos(angle), s = std::sin(angle), t = 1 - c;
                const float k[3] = {axis.x, axis.y, axis.z};
                Affine r;
                for (int i = 0; i < 3; i++)
                {
                    for (int j = 0; j < 3; j++)
                    {
                        float v = t * k[i] * k[j] + (i == j ? c : 0);
                        if (i != j)
                        {
                            const int sign = ((j - i + 3) % 3 == 1) ? -1 : 1;
                            v += sign * s * k[3 - i - j];
                        }
                        At(r, i, j) = v;
                    }
                }
                return r;
            };
            // the sign that moves the hands further ahead (and up, not down)
            Affine r = turn(weapons.armsForward);
            const Vec3 moved = Sub(Origin(RotatedAbout(r, mid, world[rightHand])), Origin(world[rightHand]));
            if (Dot(moved, ahead) < 0)
            {
                r = turn(-weapons.armsForward);
            }
            for (int b : {leftArm[0], leftArm[1], leftArm[2], rightArm0})
            {
                world[b] = RotatedAbout(r, mid, world[b]);
            }
            for (size_t b = 0; b < nBones; b++)
            {
                const std::string& n = skeleton.bones[b].name;
                if (n == "RForearm" || n == "RHand")
                {
                    world[b] = RotatedAbout(r, mid, world[b]);
                }
            }
        }
        if (upper && upper2 && leftArm[0] >= 0 && rightHand >= 0)
        {
            const Affine rel = Multiply(InverseRigid(topWorld[rightHand]), topWorld[leftArm[2]]);
            const Affine goal = Multiply(world[rightHand], rel);
            ReachLeftHand(world, leftArm, goal);
        }
        RtmPhase phase;
        phase.time = time;
        for (size_t b = 0; b < nBones; b++)
        {
            phase.matrices.push_back(ToEngineSpace(Multiply(world[b], bindInverse[b]), scale));
        }
        if (rightHand >= 0)
        {
            auto place = [&](bool inHands, const Affine& slung)
            {
                if (inHands || spine < 0)
                {
                    return phase.matrices[rightHand];
                }
                // the weapon's bind frame (on the hand) -> slung on the back, carried by the spine
                return ToEngineSpace(Multiply(Multiply(world[spine], bindInverse[spine]), slung), scale);
            };
            phase.matrices.push_back(place(weapons.rifleInHands, rifleSlung));
            phase.matrices.push_back(place(weapons.launcherInHands, launcherSlung));
        }
        for (auto& m : phase.matrices)
        {
            m = lifted(m);
        }
        rtm.phases.push_back(std::move(phase));
    }
    return rtm;
}

namespace
{
// A frame: origin, the Z axis along `forward`, Y along `up` (made square to
// it), X across them.
Affine FrameAlong(const Vec3& origin, const Vec3& forward, const Vec3& up)
{
    auto norm = [](Vec3 v)
    {
        const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        return l > 0 ? Vec3{v.x / l, v.y / l, v.z / l} : Vec3{0, 0, 1};
    };
    const Vec3 z = norm(forward);
    const float d = up.x * z.x + up.y * z.y + up.z * z.z;
    const Vec3 y = norm({up.x - z.x * d, up.y - z.y * d, up.z - z.z * d});
    const Vec3 x{y.y * z.z - y.z * z.y, y.z * z.x - y.x * z.z, y.x * z.y - y.y * z.x};
    Affine f;
    f.m[0] = x.x, f.m[1] = x.y, f.m[2] = x.z;
    f.m[3] = y.x, f.m[4] = y.y, f.m[5] = y.z;
    f.m[6] = z.x, f.m[7] = z.y, f.m[8] = z.z;
    f.m[9] = origin.x, f.m[10] = origin.y, f.m[11] = origin.z;
    return f;
}

// The converted soldier's rifle proxy (ToSoldierLods puts it there), in his
// file space (raised).
Affine RifleProxyFile(const Model& character, float scale)
{
    const std::vector<Affine> world = BindPose(character);
    for (size_t b = 0; b < character.bones.size(); b++)
    {
        if (character.bones[b].name != "RHand")
        {
            continue;
        }
        const Affine& hand = world[b];
        const Vec3 handPos = ToEngine({hand.m[9], hand.m[10], hand.m[11]}, scale);
        const Vec3 handForward = ToEngine({hand.m[3], hand.m[4], hand.m[5]}, 1);
        const Vec3 handUp = ToEngine({hand.m[6], hand.m[7], hand.m[8]}, 1);
        const Vec3 dir{-(handForward.y * handUp.z - handForward.z * handUp.y),
                       -(handForward.z * handUp.x - handForward.x * handUp.z),
                       -(handForward.x * handUp.y - handForward.y * handUp.x)};
        const Vec3 grip{-handForward.x * StockRifleGrip[0] + handUp.x * StockRifleGrip[1] + dir.x * StockRifleGrip[2],
                        -handForward.y * StockRifleGrip[0] + handUp.y * StockRifleGrip[1] + dir.y * StockRifleGrip[2],
                        -handForward.z * StockRifleGrip[0] + handUp.z * StockRifleGrip[1] + dir.z * StockRifleGrip[2]};
        const Vec3 origin{handPos.x - grip.x, handPos.y - grip.y + SoldierLift(character, scale), handPos.z - grip.z};
        return FrameAlong(origin, dir, handUp);
    }
    return Affine{};
}
} // namespace

Affine ProxyFrame(const Vec3& a, const Vec3& b, const Vec3& c)
{
    const Vec3 p[3] = {a, b, c};
    auto len2 = [&](int i, int j)
    {
        const float dx = p[i].x - p[j].x, dy = p[i].y - p[j].y, dz = p[i].z - p[j].z;
        return dx * dx + dy * dy + dz * dz;
    };
    // edges 01, 12, 20: the origin is the corner shared by the two shortest
    const float e[3] = {len2(0, 1), len2(1, 2), len2(2, 0)};
    int longest = 0;
    for (int i = 1; i < 3; i++)
    {
        if (e[i] > e[longest])
        {
            longest = i;
        }
    }
    const int origin = (longest + 2) % 3; // the corner opposite the longest edge
    const int n1 = (origin + 1) % 3, n2 = (origin + 2) % 3;
    const int forward = len2(origin, n1) <= len2(origin, n2) ? n1 : n2;
    const int up = forward == n1 ? n2 : n1;
    return FrameAlong(p[origin], Vec3{p[forward].x - p[origin].x, p[forward].y - p[origin].y, p[forward].z - p[origin].z},
                      Vec3{p[up].x - p[origin].x, p[up].y - p[origin].y, p[up].z - p[origin].z});
}

// The quarter turn each forearm (and hand) is twisted by in the stock poses
// (RetargetRtm), radians: the right one this way, the left one mirrored.
constexpr float ForearmTwist = 1.5707963f;

RtmAnimation RetargetRtm(const Model& character, float scale, const StockAnimation& stock, const StockRig& rig,
                         WeaponPlacement weapons)
{
    // Ghost Recon bone -> stock bone; the Ghost Recon bones under it in the
    // chain the bind-pose turn is measured along (child), "" = none
    struct Match
    {
        const char* gr;
        const char* stock;
        const char* child;      // Ghost Recon child the bone points at
        const char* stockChild; // its stock counterpart
    };
    static const Match matches[] = {
        {"SpineRoot01", "bricho", "", ""},     {"SpineLow", "bricho", "", ""},
        {"SpineMid", "zebra", "", ""},         {"SpineTop", "hrudnik", "", ""},
        {"Neck2", "krk", "", ""},              {"Neck", "krk", "", ""},
        {"Head", "hlava", "", ""},             {"RBicep", "pbiceps", "RForearm", "ploket"},
        {"RForearm", "ploket", "RHand", "pruka"}, {"RHand", "pruka", "", ""},
        {"LBicep", "lbiceps", "LForearm", "lloket"}, {"LForearm", "lloket", "LHand", "lruka"},
        {"LHand", "lruka", "", ""},            {"RThigh", "pstehno", "RCalf", "pholen"},
        {"RCalf", "pholen", "RFoot", "pchodidlo"}, {"RFoot", "pchodidlo", "", ""},
        {"RToe", "pprsty", "", ""},            {"LThigh", "lstehno", "LCalf", "lholen"},
        {"LCalf", "lholen", "LFoot", "lchodidlo"}, {"LFoot", "lchodidlo", "", ""},
        {"LToe", "lprsty", "", ""},
    };
    const size_t nBones = character.bones.size();
    auto boneIndex = [&](const std::string& name)
    {
        for (size_t b = 0; b < nBones; b++)
        {
            if (character.bones[b].name == name)
            {
                return static_cast<int>(b);
            }
        }
        return -1;
    };
    const float lift = SoldierLift(character, scale);
    auto toFile = [&](const Vec3& v)
    {
        Vec3 e = ToEngine(v, scale);
        e.y += lift;
        return e;
    };
    auto sub = [](const Vec3& a, const Vec3& b) { return Vec3{a.x - b.x, a.y - b.y, a.z - b.z}; };
    auto apply = [](const Affine& m, const Vec3& v)
    {
        return Vec3{At(m, 0, 0) * v.x + At(m, 0, 1) * v.y + At(m, 0, 2) * v.z + m.m[9],
                    At(m, 1, 0) * v.x + At(m, 1, 1) * v.y + At(m, 1, 2) * v.z + m.m[10],
                    At(m, 2, 0) * v.x + At(m, 2, 1) * v.y + At(m, 2, 2) * v.z + m.m[11]};
    };

    // bind pose, file space: joints, and the centre of each bone's vertices
    const std::vector<Affine> bind = BindPose(character);
    std::vector<Vec3> joint(nBones);
    for (size_t b = 0; b < nBones; b++)
    {
        joint[b] = toFile({bind[b].m[9], bind[b].m[10], bind[b].m[11]});
    }
    std::vector<Vec3> centre(nBones, Vec3{});
    std::vector<float> weight(nBones, 0);
    {
        std::vector<Vec3> positions;
        for (const auto& object : character.objects)
        {
            positions.insert(positions.end(), object.positions.begin(), object.positions.end());
        }
        for (const auto& [vertex, influences] : character.skin)
        {
            if (vertex >= positions.size())
            {
                continue;
            }
            const Vec3 p = toFile(positions[vertex]);
            for (const auto& inf : influences)
            {
                if (inf.bone >= 0 && static_cast<size_t>(inf.bone) < nBones && inf.weight > 0)
                {
                    centre[inf.bone].x += p.x * inf.weight;
                    centre[inf.bone].y += p.y * inf.weight;
                    centre[inf.bone].z += p.z * inf.weight;
                    weight[inf.bone] += inf.weight;
                }
            }
        }
        for (size_t b = 0; b < nBones; b++)
        {
            if (weight[b] > 0)
            {
                centre[b] = {centre[b].x / weight[b], centre[b].y / weight[b], centre[b].z / weight[b]};
            }
            else
            {
                centre[b] = joint[b];
            }
        }
    }

    // The Ghost Recon soldier into the stock soldier's bind frame, which the
    // stock animations start from: the stock soldier faces +X there (his left
    // +Z), the converted one -Z (his left +X), a quarter turn about the
    // vertical; then his feet at the stock soldier's feet and his hips over the
    // stock hips.
    Affine toStock;
    At(toStock, 0, 0) = 0, At(toStock, 0, 2) = -1;
    At(toStock, 2, 0) = 1, At(toStock, 2, 2) = 0;
    {
        auto centreOf = [&](const char* name)
        {
            const int b = boneIndex(name);
            return b >= 0 ? apply(toStock, centre[b]) : Vec3{};
        };
        auto stockAt = [&](const char* name)
        {
            auto it = rig.bones.find(name);
            return it == rig.bones.end() ? Vec3{} : it->second;
        };
        const Vec3 hips = centreOf("SpineRoot01");
        const float feet = (centreOf("LFoot").y + centreOf("RFoot").y) / 2;
        const float stockFeet = (stockAt("lchodidlo").y + stockAt("pchodidlo").y) / 2;
        toStock.m[9] = stockAt("bricho").x - hips.x;
        toStock.m[10] = stockFeet - feet;
        toStock.m[11] = stockAt("bricho").z - hips.z;
    }
    for (size_t b = 0; b < nBones; b++)
    {
        joint[b] = apply(toStock, joint[b]);
        centre[b] = apply(toStock, centre[b]);
    }

    // the turn laying each Ghost Recon limb bone along its stock counterpart
    // (shortest arc between the directions to the next bone's vertices); hands,
    // feet and toes take their parent's
    auto shortestArc = [](Vec3 from, Vec3 to)
    {
        auto norm = [](Vec3 v)
        {
            const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
            return l > 0 ? Vec3{v.x / l, v.y / l, v.z / l} : Vec3{0, 1, 0};
        };
        from = norm(from), to = norm(to);
        const Vec3 axis{from.y * to.z - from.z * to.y, from.z * to.x - from.x * to.z, from.x * to.y - from.y * to.x};
        const float c = from.x * to.x + from.y * to.y + from.z * to.z;
        const float s = std::sqrt(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
        Affine r;
        if (s < 1e-6f)
        {
            return r;
        }
        const Vec3 k{axis.x / s, axis.y / s, axis.z / s};
        const float t = 1 - c;
        const float kv[3] = {k.x, k.y, k.z};
        for (int i = 0; i < 3; i++)
        {
            for (int j = 0; j < 3; j++)
            {
                float v = t * kv[i] * kv[j];
                if (i == j)
                {
                    v += c;
                }
                else
                {
                    const int sign = ((j - i + 3) % 3 == 1) ? -1 : 1; // R = cI + s[k]x + t kk^T
                    v += sign * s * kv[3 - i - j];
                }
                At(r, i, j) = v;
            }
        }
        return r;
    };
    // the turn by `angle` (radians) about `axis`
    auto turnAbout = [](Vec3 axis, float angle)
    {
        const float l = std::sqrt(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
        Affine r;
        if (l <= 0)
        {
            return r;
        }
        const float kv[3] = {axis.x / l, axis.y / l, axis.z / l};
        const float c = std::cos(angle), s = std::sin(angle), t = 1 - c;
        for (int i = 0; i < 3; i++)
        {
            for (int j = 0; j < 3; j++)
            {
                float v = t * kv[i] * kv[j];
                if (i == j)
                {
                    v += c;
                }
                else
                {
                    const int sign = ((j - i + 3) % 3 == 1) ? -1 : 1; // as shortestArc's
                    v += sign * s * kv[3 - i - j];
                }
                At(r, i, j) = v;
            }
        }
        return r;
    };
    std::vector<int> match(nBones, -1);
    std::vector<Affine> lay(nBones);
    for (size_t b = 0; b < nBones; b++)
    {
        for (int m = 0; m < static_cast<int>(sizeof(matches) / sizeof(matches[0])); m++)
        {
            if (character.bones[b].name == matches[m].gr)
            {
                match[b] = m;
            }
        }
    }
    for (size_t b = 0; b < nBones; b++)
    {
        const int parent = character.bones[b].parent;
        if (match[b] < 0)
        {
            continue;
        }
        const Match& m = matches[match[b]];
        const int child = *m.child ? boneIndex(m.child) : -1;
        auto s0 = rig.bones.find(m.stock);
        auto s1 = *m.stockChild ? rig.bones.find(m.stockChild) : rig.bones.end();
        if (child >= 0 && s0 != rig.bones.end() && s1 != rig.bones.end())
        {
            lay[b] = shortestArc(sub(centre[child], centre[b]), sub(s1->second, s0->second));
            // the forearms also turned about their own length: the shortest arc
            // leaves their twist as the bind poses have it (Ghost Recon's arms
            // straight out, the stock soldier's down his sides), the hands a
            // quarter turn outward on the grips and wheels; the hands take it
            const std::string gr = m.gr;
            if (weapons.forearmTwist && (gr == "RForearm" || gr == "LForearm"))
            {
                const float angle = (gr[0] == 'R' ? 1.0f : -1.0f) * ForearmTwist;
                lay[b] = Multiply(lay[b], turnAbout(sub(centre[child], centre[b]), angle));
            }
        }
        else if (parent >= 0 && *m.child == 0 && std::string(m.gr).find("Spine") == std::string::npos &&
                 std::string(m.gr).find("Neck") == std::string::npos && std::string(m.gr) != "Head")
        {
            lay[b] = lay[parent]; // hand, foot, toe
        }
    }

    // stock bone index per Ghost Recon bone
    std::vector<int> source(nBones, -1);
    for (size_t b = 0; b < nBones; b++)
    {
        const char* name = match[b] >= 0 ? matches[match[b]].stock : nullptr;
        for (size_t s = 0; name && s < stock.bones.size(); s++)
        {
            std::string lower = stock.bones[s];
            for (auto& ch : lower)
            {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            if (lower == name)
            {
                source[b] = static_cast<int>(s);
            }
        }
    }

    RtmAnimation rtm;
    int rightHand = boneIndex("RHand");
    // weapons not in the hands slung on the spine, as ToRtm slings them: its
    // slung frame in file space (engine axes, the soldier lifted)
    const int spine = boneIndex("SpineTop");
    auto inFileSpace = [&](const Affine& gr)
    {
        Affine up, down;
        up.m[10] = lift;
        down.m[10] = -lift;
        return Multiply(Multiply(up, ToEngineSpace(gr, scale)), down);
    };
    const Affine rifleSlung = inFileSpace(SlungWeapon(character, scale, false, weapons.rifleOnChest));
    const Affine launcherSlung = inFileSpace(SlungWeapon(character, scale, true, false));
    for (size_t b = 0; b < nBones; b++)
    {
        rtm.bones.push_back(EngineBoneName(character.bones[b].name));
    }
    rtm.bones.push_back(WeaponBone);
    rtm.bones.push_back(LauncherBone);
    // the rifle where the stock soldier holds his (WeaponPlacement::rifleAsStock)
    int stockWeaponBone = -1;
    for (size_t s = 0; s < stock.bones.size(); s++)
    {
        std::string lower = stock.bones[s];
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower == "zbran")
        {
            stockWeaponBone = static_cast<int>(s);
        }
    }
    const bool rifleAsStock = weapons.rifleAsStock && rig.hasRifleProxy && stockWeaponBone >= 0;
    const Affine rifleProxyFile = rifleAsStock ? RifleProxyFile(character, scale) : Affine{};
    rtm.stepX = stock.stepX;
    rtm.stepZ = stock.stepZ;
    for (const auto& phase : stock.phases)
    {
        RtmPhase out;
        out.time = phase.time;
        const std::vector<Affine>& moved = phase.matrices;
        std::vector<Affine> skin(nBones);
        for (size_t b = 0; b < nBones; b++) // parents come first
        {
            const int parent = character.bones[b].parent;
            int s = source[b];
            Affine rotation;
            if (s >= 0 && static_cast<size_t>(s) < moved.size())
            {
                rotation = moved[s];
                rotation.m[9] = rotation.m[10] = rotation.m[11] = 0;
            }
            else if (parent >= 0)
            {
                rotation = skin[parent];
                rotation.m[9] = rotation.m[10] = rotation.m[11] = 0;
            }
            Affine m = Multiply(rotation, lay[b]);
            // the joint goes where its parent takes it; the hips where the stock
            // hips take them
            Vec3 to;
            if (parent >= 0)
            {
                to = apply(skin[parent], joint[b]);
            }
            else if (s >= 0 && static_cast<size_t>(s) < moved.size())
            {
                to = apply(moved[s], joint[b]);
            }
            else
            {
                to = joint[b];
            }
            const Vec3 turned = apply(m, joint[b]);
            m.m[9] = to.x - turned.x;
            m.m[10] = to.y - turned.y;
            m.m[11] = to.z - turned.z;
            skin[b] = m;
        }
        // the head where the stock head goes (the vehicle's view is the stock
        // soldier's eye): the whole pose moved by the difference
        const int head = boneIndex("Head");
        auto stockHead = rig.bones.find("hlava");
        int stockHeadBone = -1;
        for (size_t s = 0; s < stock.bones.size(); s++)
        {
            std::string lower = stock.bones[s];
            for (auto& ch : lower)
            {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            if (lower == "hlava")
            {
                stockHeadBone = static_cast<int>(s);
            }
        }
        Vec3 shift{};
        if (head >= 0 && stockHead != rig.bones.end() && stockHeadBone >= 0 &&
            static_cast<size_t>(stockHeadBone) < moved.size())
        {
            const Vec3 want = apply(moved[stockHeadBone], stockHead->second);
            const Vec3 have = apply(skin[head], centre[head]);
            shift = sub(want, have);
            for (auto& m : skin)
            {
                m.m[9] += shift.x;
                m.m[10] += shift.y;
                m.m[11] += shift.z;
            }
        }
        // from the Ghost Recon soldier's file space
        for (auto& m : skin)
        {
            m = Multiply(m, toStock);
        }
        out.matrices = skin;
        Affine hand = rightHand >= 0 ? skin[rightHand] : Affine{};
        if (rifleAsStock && static_cast<size_t>(stockWeaponBone) < moved.size())
        {
            // the rifle where the stock one goes: its proxy carried by the
            // stock weapon bone, the converted soldier's proxy put on it
            hand = Multiply(Multiply(moved[stockWeaponBone], rig.rifleProxy), InverseRigid(rifleProxyFile));
            hand.m[9] += shift.x;
            hand.m[10] += shift.y;
            hand.m[11] += shift.z;
        }
        out.matrices.push_back(weapons.rifleInHands || spine < 0 ? hand : Multiply(skin[spine], rifleSlung));
        out.matrices.push_back(weapons.launcherInHands || spine < 0 ? hand : Multiply(skin[spine], launcherSlung));
        rtm.phases.push_back(std::move(out));
    }
    return rtm;
}

std::vector<uint8_t> WriteRtm(const RtmAnimation& rtm)
{
    std::vector<uint8_t> out;
    auto put = [&](const void* p, size_t n)
    {
        const auto* b = static_cast<const uint8_t*>(p);
        out.insert(out.end(), b, b + n);
    };
    auto putName = [&](const std::string& name)
    {
        if (name.size() >= 32)
        {
            throw std::runtime_error("bone name too long: " + name);
        }
        char buf[32] = {};
        std::memcpy(buf, name.data(), name.size());
        put(buf, 32);
    };
    put("RTM_0101", 8);
    float step[3] = {rtm.stepX, 0, rtm.stepZ};
    put(step, sizeof(step));
    int32_t nPhases = static_cast<int32_t>(rtm.phases.size());
    int32_t nBones = static_cast<int32_t>(rtm.bones.size());
    put(&nPhases, 4);
    put(&nBones, 4);
    for (const auto& b : rtm.bones)
    {
        putName(b);
    }
    for (const auto& phase : rtm.phases)
    {
        put(&phase.time, 4);
        for (size_t b = 0; b < rtm.bones.size(); b++)
        {
            putName(rtm.bones[b]);
            put(phase.matrices[b].m, sizeof(phase.matrices[b].m));
        }
    }
    return out;
}
Vec3 ToEngine(const Vec3& v, float scale)
{
    const float g[3] = {v.x, v.y, v.z};
    return {AxisSign[0] * g[AxisSource[0]] * scale, AxisSign[1] * g[AxisSource[1]] * scale,
            AxisSign[2] * g[AxisSource[2]] * scale};
}

Vec3 ToFile(const Vec3& v, const ConvertOptions& options, float scale)
{
    if (options.weaponFrame)
    {
        return {-v.y * scale, v.z * scale, v.x * scale};
    }
    return ToEngine(v, scale);
}

MLOD::WriterLod ToVisualLod(const Model& model, const ConvertOptions& options)
{
    MLOD::WriterLod lod;
    lod.resolution = 1;
    // Keep the Ghost Recon origin: animations (and weapon grips) are relative to it.
    lod.properties.push_back({"autocenter", "0"});

    std::vector<std::string> texturePaths;
    for (const auto& t : model.textures)
    {
        texturePaths.push_back(options.texturePath ? options.texturePath(t.name) : std::string());
    }

    std::vector<size_t> objectStart;
    for (const auto& obj : model.objects)
    {
        objectStart.push_back(lod.points.size());
        for (const auto& p : obj.positions)
        {
            Vec3 e = ToFile(p, options, options.scale);
            lod.points.push_back({e.x, e.y, e.z, 0});
        }
    }

    // Faces with see-through textures (a ghillie cover's, foliage) come after the
    // solid ones: drawn first, they would hide what is behind them.
    auto seeThrough = [&](const Mesh& mesh)
    {
        return mesh.textureIndex >= 0 && mesh.textureIndex < static_cast<int>(options.textureHasAlpha.size()) &&
               options.textureHasAlpha[mesh.textureIndex];
    };
    for (bool alphaPass : {false, true})
    for (size_t o = 0; o < model.objects.size(); o++)
    {
        const auto& obj = model.objects[o];
        for (const auto& mesh : obj.meshes)
        {
            if (seeThrough(mesh) != alphaPass)
            {
                continue;
            }
            size_t normalStart = lod.normals.size();
            for (const auto& n : mesh.normals)
            {
                Vec3 e = ToFile(n, options, 1);
                lod.normals.push_back({e.x, e.y, e.z});
            }
            std::string texture;
            if (mesh.textureIndex >= 0 && mesh.textureIndex < static_cast<int>(texturePaths.size()))
            {
                texture = texturePaths[mesh.textureIndex];
            }
            for (const auto& f : mesh.faces)
            {
                MLOD::WriterFace face;
                face.texture = texture;
                // Winding: Ghost Recon's faces already come out the right way round for the
                // engine after the handedness change (reversing them turned models inside out)
                for (int c : {0, 1, 2})
                {
                    MLOD::WriterVertex v;
                    v.point = static_cast<int>(objectStart[o] + f.position[c]);
                    v.normal = static_cast<int>(normalStart + f.corner[c]);
                    v.u = mesh.uvs[f.corner[c]].x;
                    v.v = mesh.uvs[f.corner[c]].y;
                    face.vertices.push_back(v);
                }
                lod.faces.push_back(std::move(face));
            }
        }
    }

    if (options.objectSelections)
    {
        // faces were written by mesh, not object: found again by their points
        for (size_t o = 0; o < model.objects.size(); o++)
        {
            const size_t begin = objectStart[o], end = begin + model.objects[o].positions.size();
            MLOD::WriterSelection sel;
            sel.name = model.objects[o].name;
            std::transform(sel.name.begin(), sel.name.end(), sel.name.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            sel.pointWeights.assign(lod.points.size(), 0.0f);
            sel.faces.assign(lod.faces.size(), false);
            for (size_t p = begin; p < end; p++)
            {
                sel.pointWeights[p] = 1;
            }
            for (size_t f = 0; f < lod.faces.size(); f++)
            {
                const int p = lod.faces[f].vertices.front().point;
                sel.faces[f] = static_cast<size_t>(p) >= begin && static_cast<size_t>(p) < end;
            }
            lod.selections.push_back(std::move(sel));
        }
    }

    // Skin: one selection per bone with its vertex weights.
    if (!model.bones.empty())
    {
        std::vector<MLOD::WriterSelection> bones(model.bones.size());
        for (size_t b = 0; b < bones.size(); b++)
        {
            bones[b].name = EngineBoneName(model.bones[b].name);
            bones[b].pointWeights.assign(lod.points.size(), 0.0f);
            bones[b].faces.assign(lod.faces.size(), false);
        }
        for (const auto& [vertex, influences] : model.skin)
        {
            if (vertex >= lod.points.size())
            {
                throw std::runtime_error("skin vertex out of range");
            }
            for (const auto& inf : influences)
            {
                if (inf.weight > 0)
                {
                    bones[inf.bone].pointWeights[vertex] = inf.weight;
                }
            }
        }
        // A vertex no bone moves (no influence, or only ones below the engine's
        // 1/128 weight step, which it rounds down) would stay at its bind
        // position while the rest of the body animates, dragging its faces along
        // like caught cloth: it is given the weights of the nearest vertex that
        // has some. Every vertex's weights are then made to add up to 1.
        constexpr float MinWeight = 1.0f / 128;
        auto weighted = [&](size_t p)
        {
            float total = 0;
            for (const auto& sel : bones)
            {
                total += sel.pointWeights[p] >= MinWeight ? sel.pointWeights[p] : 0;
            }
            return total > 0;
        };
        std::vector<size_t> loose, anchored;
        for (size_t p = 0; p < lod.points.size(); p++)
        {
            (weighted(p) ? anchored : loose).push_back(p);
        }
        for (size_t p : loose)
        {
            size_t best = SIZE_MAX;
            float bestD = 1e30f;
            for (size_t q : anchored)
            {
                const float dx = lod.points[p].x - lod.points[q].x, dy = lod.points[p].y - lod.points[q].y,
                            dz = lod.points[p].z - lod.points[q].z;
                const float d = dx * dx + dy * dy + dz * dz;
                if (d < bestD)
                {
                    bestD = d;
                    best = q;
                }
            }
            if (best == SIZE_MAX)
            {
                break;
            }
            for (auto& sel : bones)
            {
                sel.pointWeights[p] = sel.pointWeights[best];
            }
        }
        for (size_t p = 0; p < lod.points.size(); p++)
        {
            float total = 0;
            for (auto& sel : bones)
            {
                if (sel.pointWeights[p] < MinWeight)
                {
                    sel.pointWeights[p] = 0;
                }
                total += sel.pointWeights[p];
            }
            for (auto& sel : bones)
            {
                sel.pointWeights[p] = total > 0 ? sel.pointWeights[p] / total : 0;
            }
        }
        for (auto& sel : bones)
        {
            lod.selections.push_back(std::move(sel));
        }
    }
    return lod;
}

MLOD::WriterLod ToMemoryLod(const Model& model, const ConvertOptions& options)
{
    MLOD::WriterLod lod;
    lod.resolution = MLOD::LodMemory;
    for (const auto& p : model.points)
    {
        Vec3 e = ToFile(p.position, options, options.scale);
        lod.points.push_back({e.x, e.y, e.z, 0});
    }
    for (size_t i = 0; i < model.points.size(); i++)
    {
        MLOD::WriterSelection sel;
        sel.name = model.points[i].name;
        sel.pointWeights.assign(lod.points.size(), 0.0f);
        sel.pointWeights[i] = 1;
        lod.selections.push_back(std::move(sel));
    }
    return lod;
}

WeaponPoints EstimateWeaponPoints(const Model& weapon, float scale)
{
    // In Ghost Recon space: grip at the origin, barrel along +Y, up +Z.
    auto point = [&](const char* name, Vec3& out)
    {
        for (const auto& p : weapon.points)
        {
            if (EqualsIgnoreCase(p.name, name))
            {
                out = p.position;
                return true;
            }
        }
        return false;
    };
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (const auto& obj : weapon.objects)
    {
        for (const auto& p : obj.positions)
        {
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
    }
    if (weapon.objects.empty())
    {
        throw std::runtime_error("the weapon has no geometry");
    }

    Vec3 muzzle;
    if (!point("MuzzleFlashPoint", muzzle))
    {
        muzzle = {(lo.x + hi.x) / 2, hi.y, (lo.z + hi.z) / 2};
    }
    Vec3 eject;
    if (!point("BrassEjectionPoint", eject))
    {
        eject = {hi.x, muzzle.y * 0.25f, muzzle.z};
    }
    Vec3 ejectEnd;
    if (!point("BrassEjectionEnd", ejectEnd))
    {
        ejectEnd = {eject.x + 0.02f / scale, eject.y, eject.z + 0.005f / scale};
    }
    // Sight line: level with the tip of the front sight, the highest point near
    // the bore's vertical plane on the front part of the weapon, with the eye
    // behind the receiver where the cheek rests.
    float sightTop = muzzle.z;
    for (const auto& obj : weapon.objects)
    {
        for (const auto& p : obj.positions)
        {
            if (std::fabs(p.x - muzzle.x) < 0.012f / scale && p.y > muzzle.y * 0.55f && p.y < muzzle.y)
            {
                sightTop = std::max(sightTop, p.z);
            }
        }
    }
    // a pistol is held at arm's length; a long gun against the cheek
    const bool pistol = muzzle.y * scale < 0.3f;
    const Vec3 eye{muzzle.x, (pistol ? -0.5f : -0.15f) / scale, sightTop};
    return {muzzle, eject, eye, ejectEnd};
}

std::vector<MLOD::WriterLod> ToWeaponLods(const Model& weapon, ConvertOptions options)
{
    options.weaponFrame = true;
    const float scale = options.scale;

    const WeaponPoints points = EstimateWeaponPoints(options.pointsFrom ? *options.pointsFrom : weapon, scale);
    const Vec3 muzzle = points.muzzle, eject = points.eject, eye = points.eye;

    std::vector<MLOD::WriterLod> lods;
    lods.push_back(ToVisualLod(weapon, options));

    MLOD::WriterLod mem = ToMemoryLod(weapon, options);
    auto add = [&](const char* name, const Vec3& gr)
    {
        Vec3 e = ToFile(gr, options, scale);
        mem.points.push_back({e.x, e.y, e.z, 0});
        for (auto& sel : mem.selections)
        {
            sel.pointWeights.push_back(0);
        }
        MLOD::WriterSelection sel;
        sel.name = name;
        sel.pointWeights.assign(mem.points.size(), 0.0f);
        sel.pointWeights.back() = 1;
        mem.selections.push_back(std::move(sel));
    };
    add("usti hlavne", muzzle);
    add("konec hlavne", {muzzle.x, muzzle.y - 0.4f / scale, muzzle.z});
    add("nabojnicestart", eject);
    add("nabojniceend", points.ejectEnd);
    add("pilot", eye);
    lods.push_back(std::move(mem));

    // Lay the weapon out like the stock weapons of its kind (see WeaponLayout).
    for (auto& lod : lods)
    {
        for (auto& p : lod.points)
        {
            if (options.layout == WeaponLayout::Rifle)
            {
                p = {p.x + StockRifleGrip[0], p.y + StockRifleGrip[1], p.z + StockRifleGrip[2], p.flags};
            }
            else if (options.layout == WeaponLayout::Pistol)
            {
                p = {p.x + StockPistolGrip[0], p.y + StockPistolGrip[1], p.z + StockPistolGrip[2], p.flags};
            }
            else if (options.layout == WeaponLayout::Launcher)
            {
                // barrel -X -> -Z (a quarter turn about Y)
                p = {-p.z + StockLauncherGrip[0], p.y + StockLauncherGrip[1], p.x + StockLauncherGrip[2], p.flags};
            }
        }
        if (options.layout == WeaponLayout::Launcher)
        {
            for (auto& n : lod.normals)
            {
                n = {-n.z, n.y, n.x};
            }
        }
    }
    return lods;
}

namespace
{
// Collects points, faces and weighted selections, then sizes the selection
// arrays to the finished LOD.
class LodBuilder
{
  public:
    explicit LodBuilder(float resolution) { _lod.resolution = resolution; }

    int Point(const Vec3& engine, std::initializer_list<std::pair<const char*, float>> selections)
    {
        int index = static_cast<int>(_lod.points.size());
        _lod.points.push_back({engine.x, engine.y, engine.z, 0});
        for (const auto& [name, weight] : selections)
        {
            _points[name][index] = weight;
        }
        return index;
    }

    void Select(const std::string& name, int point, float weight = 1) { _points[name][point] = weight; }

    int Face(const std::vector<int>& points, std::initializer_list<const char*> selections)
    {
        MLOD::WriterFace face;
        for (int p : points)
        {
            face.vertices.push_back({p, 0, 0, 0});
        }
        int index = static_cast<int>(_lod.faces.size());
        _lod.faces.push_back(std::move(face));
        for (const char* name : selections)
        {
            _faces[name].push_back(index);
        }
        return index;
    }

    MLOD::WriterLod Finish()
    {
        if (_lod.normals.empty())
        {
            _lod.normals.push_back({0, 1, 0});
        }
        std::set<std::string> names;
        for (const auto& entry : _points)
        {
            names.insert(entry.first);
        }
        for (const auto& entry : _faces)
        {
            names.insert(entry.first);
        }
        for (const auto& name : names)
        {
            MLOD::WriterSelection sel;
            sel.name = name;
            sel.pointWeights.assign(_lod.points.size(), 0.0f);
            sel.faces.assign(_lod.faces.size(), false);
            for (const auto& [point, weight] : _points[name])
            {
                sel.pointWeights[point] = weight;
            }
            for (int f : _faces[name])
            {
                sel.faces[f] = true;
                for (const auto& v : _lod.faces[f].vertices)
                {
                    if (sel.pointWeights[v.point] <= 0)
                    {
                        sel.pointWeights[v.point] = 1;
                    }
                }
            }
            _lod.selections.push_back(std::move(sel));
        }
        return std::move(_lod);
    }

  private:
    MLOD::WriterLod _lod;
    std::map<std::string, std::map<int, float>> _points;
    std::map<std::string, std::vector<int>> _faces;
};

Vec3 Position(const Affine& a)
{
    return {a.m[9], a.m[10], a.m[11]};
}

Vec3 Column(const Affine& a, int c)
{
    return {a.m[c * 3], a.m[c * 3 + 1], a.m[c * 3 + 2]};
}

Vec3 Add(const Vec3& a, const Vec3& b, float s = 1)
{
    return {a.x + b.x * s, a.y + b.y * s, a.z + b.z * s};
}

Vec3 Scale(const Vec3& v, float s)
{
    return {v.x * s, v.y * s, v.z * s};
}

Vec3 Normalized(const Vec3& v)
{
    float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    return len > 0 ? Vec3{v.x / len, v.y / len, v.z / len} : Vec3{0, 0, 1};
}

// Proxy triangle the engine reads a frame from: p0 origin, p0->p1 (shortest
// edge) forward, p0->p2 (second shortest) up.
void AddProxy(LodBuilder& lod, const char* name, const char* bone, const Vec3& origin, const Vec3& forward,
              const Vec3& up)
{
    int p0 = lod.Point(origin, {{bone, 1.0f}});
    int p1 = lod.Point(Add(origin, Normalized(forward), 0.02f), {{bone, 1.0f}});
    int p2 = lod.Point(Add(origin, Normalized(up), 0.05f), {{bone, 1.0f}});
    lod.Face({p0, p1, p2}, {name});
}

// Axis-aligned box (engine space): 8 points, 6 quads, one convex component
// moved by one bone.
void AddBox(LodBuilder& lod, const Vec3& lo, const Vec3& hi, const std::string& bone, const char* hitZone,
            int component, std::vector<float>* mass, float boxMass)
{
    char componentName[32];
    std::snprintf(componentName, sizeof(componentName), "Component%02d", component);
    int c[8];
    for (int i = 0; i < 8; i++)
    {
        Vec3 p{(i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z};
        c[i] = lod.Point(p, {});
        lod.Select(bone, c[i]);
        lod.Select(componentName, c[i]);
        if (hitZone)
        {
            lod.Select(hitZone, c[i]);
        }
        if (mass)
        {
            mass->push_back(boxMass / 8);
        }
    }
    // Wound so the engine's planes face outward (the inside of every plane is the box).
    static const int quads[6][4] = {{1, 3, 2, 0}, {6, 7, 5, 4}, {4, 5, 1, 0}, {3, 7, 6, 2}, {2, 6, 4, 0}, {5, 7, 3, 1}};
    for (const auto& q : quads)
    {
        lod.Face({c[q[0]], c[q[1]], c[q[2]], c[q[3]]}, {componentName});
    }
}

void AppendLod(MLOD::WriterLod& target, const MLOD::WriterLod& extra)
{
    const int pointBase = static_cast<int>(target.points.size());
    const int faceBase = static_cast<int>(target.faces.size());
    const int normalBase = static_cast<int>(target.normals.size());
    target.points.insert(target.points.end(), extra.points.begin(), extra.points.end());
    target.normals.insert(target.normals.end(), extra.normals.begin(), extra.normals.end());
    for (auto f : extra.faces)
    {
        for (auto& v : f.vertices)
        {
            v.point += pointBase;
            v.normal += normalBase;
        }
        target.faces.push_back(std::move(f));
    }
    for (auto& sel : target.selections)
    {
        sel.pointWeights.resize(target.points.size(), 0.0f);
        sel.faces.resize(target.faces.size(), false);
    }
    for (const auto& sel : extra.selections)
    {
        MLOD::WriterSelection* merged = nullptr;
        for (auto& existing : target.selections)
        {
            if (existing.name == sel.name)
            {
                merged = &existing;
            }
        }
        if (!merged)
        {
            MLOD::WriterSelection created;
            created.name = sel.name;
            created.pointWeights.assign(target.points.size(), 0.0f);
            created.faces.assign(target.faces.size(), false);
            target.selections.push_back(std::move(created));
            merged = &target.selections.back();
        }
        for (size_t p = 0; p < sel.pointWeights.size(); p++)
        {
            if (sel.pointWeights[p] > 0)
            {
                merged->pointWeights[pointBase + p] = sel.pointWeights[p];
            }
        }
        for (size_t f = 0; f < sel.faces.size(); f++)
        {
            if (sel.faces[f])
            {
                merged->faces[faceBase + f] = true;
            }
        }
    }
}

namespace
{
// A soldier's visual LOD without his head, for his own eyes: the faces mostly
// his head's left out (not every one that touches his neck: that took his collar
// and the tops of his shoulders too, and he looked down through himself at the
// ground; the owner 12-12), and what they leave open closed with a lid. A collar
// standing higher than `collarTop` (the British regular's, 12-22) is cut down to
// it, or the eye turned aside looks into it; and his shoulders and chest are seen
// from inside as well, where a turned eye can be.
MLOD::WriterLod WithoutHead(const MLOD::WriterLod& lod, float collarTop)
{
    MLOD::WriterLod whole = lod;
    const MLOD::WriterSelection* head = nullptr;
    for (const auto& sel : whole.selections)
    {
        head = sel.name == "hlava" ? &sel : head;
    }
    if (!head)
    {
        return whole;
    }
    for (size_t p = 0; p < whole.points.size(); p++)
    {
        if (head->pointWeights[p] < 0.5f && whole.points[p].y > collarTop)
        {
            whole.points[p].y = collarTop;
        }
    }
    std::vector<size_t> kept, gone;
    for (size_t f = 0; f < whole.faces.size(); f++)
    {
        float weight = 0;
        for (const auto& v : whole.faces[f].vertices)
        {
            weight += head->pointWeights[v.point];
        }
        (weight >= 0.5f * whole.faces[f].vertices.size() ? gone : kept).push_back(f);
    }

    // the edges the two share (by place: a point may be there twice)
    using Place = std::array<long, 3>;
    auto place = [&](int point)
    {
        const auto& p = whole.points[point];
        return Place{std::lround(p.x * 10000), std::lround(p.y * 10000), std::lround(p.z * 10000)};
    };
    std::set<std::pair<Place, Place>> open;
    for (size_t f : gone)
    {
        const auto& v = whole.faces[f].vertices;
        for (size_t i = 0; i < v.size(); i++)
        {
            open.insert({place(v[i].point), place(v[(i + 1) % v.size()].point)});
        }
    }
    struct Edge
    {
        MLOD::WriterVertex a, b; // as the face that stays has them
        size_t face;
    };
    std::vector<Edge> edges;
    for (size_t f : kept)
    {
        const auto& v = whole.faces[f].vertices;
        for (size_t i = 0; i < v.size(); i++)
        {
            const auto &a = v[i], &b = v[(i + 1) % v.size()];
            if (place(a.point) != place(b.point) && open.count({place(b.point), place(a.point)}))
            {
                edges.push_back({a, b, f});
            }
        }
    }

    MLOD::WriterLod out = whole;
    out.faces.clear();
    std::vector<size_t> like; // each face's selections are this one's
    for (size_t f : kept)
    {
        out.faces.push_back(whole.faces[f]);
        like.push_back(f);
    }
    // the rims (edges joined end to end), each closed to its middle
    std::vector<int> rim(edges.size(), -1);
    int rims = 0;
    for (size_t first = 0; first < edges.size(); first++)
    {
        if (rim[first] >= 0)
        {
            continue;
        }
        rim[first] = rims;
        for (bool more = true; more;)
        {
            more = false;
            for (size_t i = 0; i < edges.size(); i++)
            {
                for (size_t k = 0; rim[i] < 0 && k < edges.size(); k++)
                {
                    if (rim[k] == rims && (place(edges[k].b.point) == place(edges[i].a.point) ||
                                           place(edges[k].a.point) == place(edges[i].b.point)))
                    {
                        rim[i] = rims;
                        more = true;
                    }
                }
            }
        }
        std::vector<size_t> own;
        for (size_t i = 0; i < edges.size(); i++)
        {
            if (rim[i] == rims)
            {
                own.push_back(i);
            }
        }
        rims++;
        if (own.size() < 3)
        {
            continue;
        }
        const int middle = static_cast<int>(out.points.size());
        const float share = 1.0f / own.size();
        MLOD::WriterLod::Point at;
        MLOD::WriterLod::Normal normal{0, 0, 0};
        for (size_t i : own)
        {
            const auto& p = whole.points[edges[i].a.point];
            const auto& n = whole.normals[edges[i].a.normal];
            at.x += p.x * share, at.y += p.y * share, at.z += p.z * share;
            normal.x += n.x * share, normal.y += n.y * share, normal.z += n.z * share;
        }
        out.points.push_back(at);
        for (auto& sel : out.selections)
        {
            float weight = 0;
            for (size_t i : own)
            {
                weight += sel.pointWeights[edges[i].a.point] * share;
            }
            sel.pointWeights.push_back(weight);
        }
        // (shaded as the rim is; straight up if that comes to nothing. The
        // model's normals point in)
        const float length = std::sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
        normal = length > 0.2f ? MLOD::WriterLod::Normal{normal.x / length, normal.y / length, normal.z / length}
                               : MLOD::WriterLod::Normal{0, -1, 0};
        const int middleNormal = static_cast<int>(out.normals.size());
        out.normals.push_back(normal);
        for (size_t i : own)
        {
            const Edge& e = edges[i];
            MLOD::WriterFace lid = whole.faces[e.face];
            lid.vertices = {e.b, e.a, {middle, middleNormal, (e.a.u + e.b.u) / 2, (e.a.v + e.b.v) / 2}};
            out.faces.push_back(std::move(lid));
            like.push_back(e.face);
        }
    }
    // (the inside of what is about his neck, a hand below it and up: each face again,
    // turned about, with its normals turned too)
    const float insideFrom = collarTop - 0.15f;
    std::map<int, int> turned; // normal -> its opposite
    for (size_t f : kept)
    {
        const MLOD::WriterFace& face = whole.faces[f];
        bool high = true;
        for (const auto& v : face.vertices)
        {
            high = high && whole.points[v.point].y > insideFrom;
        }
        if (!high)
        {
            continue;
        }
        MLOD::WriterFace inside = face;
        std::reverse(inside.vertices.begin(), inside.vertices.end());
        for (auto& v : inside.vertices)
        {
            auto [it, added] = turned.try_emplace(v.normal, static_cast<int>(out.normals.size()));
            if (added)
            {
                const auto& n = whole.normals[v.normal];
                out.normals.push_back({-n.x, -n.y, -n.z});
            }
            v.normal = it->second;
        }
        out.faces.push_back(std::move(inside));
        like.push_back(f);
    }
    for (size_t s = 0; s < out.selections.size(); s++)
    {
        std::vector<bool> faces;
        for (size_t f : like)
        {
            faces.push_back(whole.selections[s].faces[f]);
        }
        out.selections[s].faces = std::move(faces);
    }
    return out;
}
} // namespace

} // namespace

std::vector<MLOD::WriterLod> ToSoldierLods(const std::vector<const Model*>& visualLods, const ConvertOptions& options)
{
    if (visualLods.empty() || visualLods[0]->bones.empty())
    {
        throw std::runtime_error("a soldier needs a CHR character with a skeleton");
    }
    const Model& main = *visualLods[0];
    const float scale = options.scale;
    const std::vector<Affine> world = BindPose(main);
    auto bone = [&](const char* name) -> const Affine&
    {
        for (size_t i = 0; i < main.bones.size(); i++)
        {
            if (main.bones[i].name == name)
            {
                return world[i];
            }
        }
        throw std::runtime_error(std::string("the skeleton has no bone ") + name);
    };
    auto at = [&](const Vec3& gr) { return ToEngine(gr, scale); };
    auto pos = [&](const char* name) { return Position(bone(name)); };

    // Weapons hang off the right hand in its own frame: barrel along the hand's
    // Y axis, up along its Z axis.
    const Affine& hand = bone("RHand");
    const Vec3 handPos = at(Position(hand));
    const Vec3 handForward = ToEngine(Column(hand, 1), 1);
    const Vec3 handUp = ToEngine(Column(hand, 2), 1);
    // Cold War Assault weapon models lie along their X axis, so the proxy frame
    // puts model X on the barrel: proxy direction (model Z) = forward x up.
    // (The engine frame flips handedness, so the cross product of the engine
    // vectors is the negated engine image of the Ghost Recon one; negating it
    // back puts model X along the barrel rather than behind the hand.)
    const Vec3 proxyDirection{-(handForward.y * handUp.z - handForward.z * handUp.y),
                              -(handForward.z * handUp.x - handForward.x * handUp.z),
                              -(handForward.x * handUp.y - handForward.y * handUp.x)};
    // Rifles, pistols and launchers are laid out like the stock ones (WeaponLayout): the
    // proxy origin is where the hand's grip is in such a model. Rifle model axes:
    // X back along the barrel, Y up, Z = proxyDirection (pistols too); launchers: Z back along
    // the tube, Y up, X = -proxyDirection.
    const Vec3 rifleGrip = Add(Add(Scale(handForward, -StockRifleGrip[0]), Scale(handUp, StockRifleGrip[1])),
                               Scale(proxyDirection, StockRifleGrip[2]));
    const Vec3 launcherGrip =
        Add(Add(Scale(proxyDirection, -StockLauncherGrip[0]), Scale(handUp, StockLauncherGrip[1])),
            Scale(handForward, -StockLauncherGrip[2]));
    const Vec3 pistolGrip = Add(Add(Scale(handForward, PistolHoldForward - StockPistolGrip[0]), Scale(handUp, StockPistolGrip[1])),
                                Scale(proxyDirection, StockPistolGrip[2]));
    const Vec3 tubeBack = Scale(handForward, -1);
    // Night vision goggles (the engine's nvg_proxy: the goggles' own centre,
    // their eyepieces 5 cm behind it): just before the eyes, on the head.
    // Ghost Recon's soldier looks along -Y, up +Z.
    const Affine& head = bone("Head");
    const Vec3 grForward{0, -1, 0}, grUp{0, 0, 1};
    const Vec3 eyes = Add(Position(head), {0, -9, 3}); // (centimetres before and above the head bone)
    const Vec3 gogglesAt = at(Add(eyes, grForward, 2));
    // Binoculars, on the left hand (the engine shows the binoculars on a proxy
    // the left hand moves, while they are out): where the hand holds them in
    // Ghost Recon's pose looking through them, before the eyes, looking ahead.
    bool binoculars = false;
    Vec3 binocularsAt{}, binocularsForward{}, binocularsUp{};
    if (options.binocularPose)
    {
        const std::vector<Affine> pose = AnimatedPose(main, *options.binocularPose, 0);
        int headIndex = -1, handIndex = -1;
        for (size_t i = 0; i < main.bones.size(); i++)
        {
            headIndex = main.bones[i].name == "Head" ? static_cast<int>(i) : headIndex;
            handIndex = main.bones[i].name == "LHand" ? static_cast<int>(i) : handIndex;
        }
        if (headIndex >= 0 && handIndex >= 0)
        {
            // the binoculars' frame in the pose: the head's, before its eyes
            Affine frame = Multiply(pose[headIndex], InverseRigid(head));
            const Affine eyesFrame = [&]
            {
                Affine a;
                a.m[9] = eyes.x;
                a.m[10] = eyes.y;
                a.m[11] = eyes.z;
                return a;
            }();
            frame = Multiply(frame, eyesFrame);
            const Vec3 ahead = Column(frame, 1);
            frame.m[9] -= ahead.x * 7;
            frame.m[10] -= ahead.y * 7;
            frame.m[11] -= ahead.z * 7;
            // the same place relative to the hand, in the bind pose
            const Affine bind =
                Multiply(world[handIndex], Multiply(InverseRigid(pose[handIndex]), frame));
            binocularsAt = at(Position(bind));
            binocularsForward = ToEngine(Scale(Column(bind, 1), -1), 1);
            binocularsUp = ToEngine(Column(bind, 2), 1);
            binoculars = true;
        }
    }
    auto addWeaponProxies = [&](LodBuilder& lod)
    {
        AddProxy(lod, "proxy:ak_47_v58_proxy.01", WeaponBone, Add(handPos, rifleGrip, -1), proxyDirection, handUp);
        AddProxy(lod, "proxy:rpg7_proxy.01", LauncherBone, Add(handPos, launcherGrip, -1), tubeBack, handUp);
        AddProxy(lod, "proxy:beretta.01", "pruka", Add(handPos, pistolGrip, -1), proxyDirection, handUp);
        AddProxy(lod, "proxy:nvg_proxy.01", "hlava", gogglesAt, ToEngine(grForward, 1), ToEngine(grUp, 1));
        if (binoculars)
        {
            AddProxy(lod, "proxy:dalekohled_proxy.01", "lruka", binocularsAt, binocularsForward, binocularsUp);
        }
    };

    std::vector<MLOD::WriterLod> lods;

    // Visual LODs, most detailed first, each with the weapon proxies.
    static const float visualResolution[] = {1, 3, 10};
    for (size_t i = 0; i < visualLods.size() && i < 3; i++)
    {
        MLOD::WriterLod visual = ToVisualLod(*visualLods[i], options);
        visual.resolution = visualResolution[i];
        LodBuilder proxies(visual.resolution);
        addWeaponProxies(proxies);
        AppendLod(visual, proxies.Finish());
        lods.push_back(std::move(visual));
    }

    // First-person view: the detailed model without the head (the camera sits in
    // it), closed over where it was. The soldier class's cameraOffset[] moves the
    // camera clear of the rifle Ghost Recon's weapon-ready poses hold shouldered
    // under the eye.
    {
        // (a collar no higher than 5 cm over the neck's joint)
        MLOD::WriterLod pilot = WithoutHead(lods.front(), at(pos("Neck")).y + 0.05f);
        pilot.resolution = MLOD::LodViewPilot;
        lods.push_back(std::move(pilot));
    }

    // Collision and fire geometry: boxes around the bones (bind pose, Ghost
    // Recon centimetres), each moved by its bone.
    struct Segment
    {
        const char* bone;
        const char* from;
        const char* to; // nullptr: reach `extend` cm up from `from`
        float radius;
        float extend;
        const char* hit;
        float mass;
    };
    static const Segment segments[] = {
        {"SpineMid", "SpineRoot01", "Neck2", 16, 0, "telo", 35},
        {"Head", "Head", nullptr, 11, 22, "hlava", 5},
        {"RBicep", "RBicep", "RForearm", 6, 0, "ruce", 3},
        {"RForearm", "RForearm", "RHand", 5, 0, "ruce", 2},
        {"LBicep", "LBicep", "LForearm", 6, 0, "ruce", 3},
        {"LForearm", "LForearm", "LHand", 5, 0, "ruce", 2},
        {"RThigh", "RThigh", "RCalf", 9, 0, "nohy", 9},
        {"RCalf", "RCalf", "RFoot", 7, 0, "nohy", 5},
        {"RFoot", "RFoot", "RToe", 6, 0, "nohy", 1},
        {"LThigh", "LThigh", "LCalf", 9, 0, "nohy", 9},
        {"LCalf", "LCalf", "LFoot", 7, 0, "nohy", 5},
        {"LFoot", "LFoot", "LToe", 6, 0, "nohy", 1},
    };
    auto boxes = [&](float resolution, bool hitZones, bool withMass)
    {
        LodBuilder lod(resolution);
        std::vector<float> mass;
        int component = 1;
        for (const auto& s : segments)
        {
            Vec3 a = pos(s.from);
            Vec3 b = s.to ? pos(s.to) : Add(a, {0, 0, s.extend});
            Vec3 lo = at({std::min(a.x, b.x) - s.radius, std::min(a.y, b.y) - s.radius, std::min(a.z, b.z) - s.radius});
            Vec3 hi = at({std::max(a.x, b.x) + s.radius, std::max(a.y, b.y) + s.radius, std::max(a.z, b.z) + s.radius});
            Vec3 mn{std::min(lo.x, hi.x), std::min(lo.y, hi.y), std::min(lo.z, hi.z)};
            Vec3 mx{std::max(lo.x, hi.x), std::max(lo.y, hi.y), std::max(lo.z, hi.z)};
            AddBox(lod, mn, mx, EngineBoneName(s.bone), hitZones ? s.hit : nullptr, component++,
                   withMass ? &mass : nullptr, s.mass);
        }
        MLOD::WriterLod out = lod.Finish();
        out.properties.push_back({"autocenter", "0"});
        if (withMass)
        {
            out.mass = mass;
        }
        return out;
    };
    lods.push_back(boxes(MLOD::LodGeometry, false, true));

    // Memory points the engine looks up by name.
    {
        LodBuilder mem(MLOD::LodMemory);
        const Vec3 head = pos("Head");
        const Vec3 eyes = Add(head, {0, -9, 9});
        const Vec3 shoulders = Add(pos("RBicep"), Add(pos("LBicep"), pos("RBicep"), -1), 0.5f);
        mem.Point(at(eyes), {{"zamerny", 1.0f}, {"hlava", 1.0f}});
        mem.Point(at(eyes), {{"pilot", 1.0f}, {"hlava", 1.0f}});
        mem.Point(at(shoulders), {{"osa mireni", 1.0f}, {"SpineTop", 1.0f}});
        mem.Point(at(pos("Neck")), {{"osa otaceni", 1.0f}, {"krk", 1.0f}});
        mem.Point(at(pos("LToe")), {{"stopaL", 1.0f}, {"LFoot", 1.0f}});
        mem.Point(at(pos("RToe")), {{"stopaP", 1.0f}, {"RFoot", 1.0f}});
        mem.Point(handPos, {{"granat", 1.0f}, {"pruka", 1.0f}});
        mem.Point(at(pos("LHand")), {{"granat2", 1.0f}, {"lruka", 1.0f}});
        mem.Point(at(pos("SpineRoot01")), {{"doplnovani", 1.0f}, {"SpineRoot01", 1.0f}});
        mem.Point(at(pos("SpineTop")), {{"doplnovani2", 1.0f}, {"SpineTop", 1.0f}});
        addWeaponProxies(mem);
        lods.push_back(mem.Finish());
    }

    // Land contact: one point under the feet.
    {
        LodBuilder land(2e15f);
        const float sole = std::min(pos("LToe").z, pos("RToe").z) - SoleBelowToes;
        land.Point(at({0, 0, sole}), {});
        lods.push_back(land.Finish());
    }

    // Hit points: where damage to each zone is measured.
    {
        LodBuilder hits(5e15f);
        hits.Point(at(pos("Head")), {{"hlava", 1.0f}});
        hits.Point(at(pos("SpineMid")), {{"telo", 1.0f}, {"SpineMid", 1.0f}});
        for (const char* b : {"RForearm", "LForearm", "RBicep", "LBicep"})
        {
            int p = hits.Point(at(pos(b)), {{"ruce", 1.0f}});
            hits.Select(b, p);
        }
        for (const char* b : {"RThigh", "LThigh", "RCalf", "LCalf", "RFoot", "LFoot"})
        {
            int p = hits.Point(at(pos(b)), {{"nohy", 1.0f}});
            hits.Select(b, p);
        }
        lods.push_back(hits.Finish());
    }

    // Fire geometry: the same boxes, tagged with the engine's hit zones.
    lods.push_back(boxes(MLOD::LodFireGeometry, true, false));

    // Raise the soldier so his boot soles are at the origin, as the stock
    // soldiers' are (Ghost Recon characters have theirs at the hips).
    const float lift = SoldierLift(main, scale);
    for (auto& lod : lods)
    {
        for (auto& p : lod.points)
        {
            p.y += lift;
        }
    }
    return lods;
}

std::vector<MLOD::WriterLod> ToFoliageLods(const Model& level, const GeometryObject& full,
                                           const GeometryObject* distant, const ConvertOptions& options,
                                           const FoliageFit& fit)
{
    auto visual = [&](const GeometryObject& object, float resolution)
    {
        Model one;
        one.materials = level.materials;
        one.textures = level.textures;
        one.objects = {object};
        MLOD::WriterLod lod = ToVisualLod(one, options);
        lod.resolution = resolution;
        return lod;
    };
    std::vector<MLOD::WriterLod> lods;
    lods.push_back(visual(full, 1));
    if (distant)
    {
        lods.push_back(visual(*distant, 4));
    }

    // Fit to the model it replaces: the same height, standing on the same base,
    // centred where it was (the map places that model's origin).
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (const auto& p : lods[0].points)
    {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    const float height = std::max(hi.y - lo.y, 0.01f);
    const float s = fit.height > 0 ? fit.height / height : 1;
    const float cx = (lo.x + hi.x) / 2, cz = (lo.z + hi.z) / 2;
    for (auto& lod : lods)
    {
        for (auto& p : lod.points)
        {
            p.x = (p.x - cx) * s + fit.centerX;
            p.y = (p.y - lo.y) * s + fit.baseY;
            p.z = (p.z - cz) * s + fit.centerZ;
        }
        // foliage cards are seen from both sides: each face's back right after
        // it, so the see-through faces (ToVisualLod writes them last) stay
        // after all the solid ones
        std::vector<MLOD::WriterFace> twoSided;
        twoSided.reserve(lod.faces.size() * 2);
        for (const auto& face : lod.faces)
        {
            twoSided.push_back(face);
            MLOD::WriterFace back = face;
            std::reverse(back.vertices.begin(), back.vertices.end());
            twoSided.push_back(std::move(back));
        }
        for (auto& sel : lod.selections)
        {
            if (!sel.faces.empty())
            {
                std::vector<bool> doubled;
                doubled.reserve(sel.faces.size() * 2);
                for (bool in : sel.faces)
                {
                    doubled.push_back(in);
                    doubled.push_back(in);
                }
                sel.faces = std::move(doubled);
            }
        }
        lod.faces = std::move(twoSided);
    }
    const float h = height * s;
    const float halfX = (hi.x - lo.x) / 2 * s, halfZ = (hi.z - lo.z) / 2 * s;

    // Collision, view and fire geometry: boxes. A tree's trunk stops vehicles
    // and bullets and its crown blocks the view; a bush only hides what is
    // behind it and is pushed over.
    auto box = [&](float resolution, const Vec3& boxLo, const Vec3& boxHi, float mass, bool withProperties)
    {
        LodBuilder lod(resolution);
        std::vector<float> masses;
        AddBox(lod, boxLo, boxHi, "foliage", nullptr, 1, mass > 0 ? &masses : nullptr, mass);
        MLOD::WriterLod out = lod.Finish();
        if (mass > 0)
        {
            out.mass = masses;
        }
        if (withProperties)
        {
            out.properties = fit.geometryProperties;
            out.properties.push_back({"autocenter", "0"});
        }
        return out;
    };
    const Vec3 base{fit.centerX, fit.baseY, fit.centerZ};
    if (fit.bush)
    {
        const float rx = halfX * 0.6f, rz = halfZ * 0.6f;
        lods.push_back(box(MLOD::LodGeometry, {base.x - rx, base.y, base.z - rz},
                           {base.x + rx, base.y + h * 0.6f, base.z + rz}, 100, true));
        lods.push_back(box(MLOD::LodViewGeometry, {base.x - rx, base.y, base.z - rz},
                           {base.x + rx, base.y + h * 0.8f, base.z + rz}, 0, false));
    }
    else
    {
        const float trunk = std::clamp(std::min(halfX, halfZ) * 0.08f, 0.12f, 0.4f);
        const Vec3 trunkLo{base.x - trunk, base.y, base.z - trunk};
        const Vec3 trunkHi{base.x + trunk, base.y + h * 0.7f, base.z + trunk};
        lods.push_back(box(MLOD::LodGeometry, trunkLo, trunkHi, 3000, true));
        const float rx = halfX * 0.5f, rz = halfZ * 0.5f;
        lods.push_back(box(MLOD::LodViewGeometry, {base.x - rx, base.y + h * 0.25f, base.z - rz},
                           {base.x + rx, base.y + h * 0.9f, base.z + rz}, 0, false));
        lods.push_back(box(MLOD::LodFireGeometry, trunkLo, trunkHi, 0, false));
    }
    return lods;
}

namespace
{
Vec3 Minus(const Vec3& a, const Vec3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

float DotOf(const Vec3& a, const Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// A face's unit normal and its area (twice it); area 0 for a degenerate one.
Vec3 FaceNormal(const GeometryObject& object, const Mesh::Face& face, float& area)
{
    const Vec3& p = object.positions[face.position[0]];
    const Vec3 a = Minus(object.positions[face.position[1]], p), b = Minus(object.positions[face.position[2]], p);
    const Vec3 n{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    area = std::sqrt(DotOf(n, n));
    if (area < 1e-12f)
    {
        area = 0;
        return {0, 0, 0};
    }
    return {n.x / area, n.y / area, n.z / area};
}
} // namespace

float MisshadedShare(const std::vector<const GeometryObject*>& objects)
{
    double total = 0, off = 0;
    for (const GeometryObject* object : objects)
    {
        for (const Mesh& mesh : object->meshes)
        {
            for (const Mesh::Face& face : mesh.faces)
            {
                float area = 0;
                const Vec3 n = FaceNormal(*object, face, area);
                total += area;
                for (const uint16_t corner : face.corner)
                {
                    off += DotOf(mesh.normals[corner], n) < 0.5f ? area / 3 : 0;
                }
            }
        }
    }
    return total > 0 ? static_cast<float>(off / total) : 0.0f;
}

void SplitNormalsAtEdges(GeometryObject& object, float degrees)
{
    const float limit = std::cos(degrees * 3.14159265f / 180);
    // (points split for their UVs are one here: by place, to 0.01 mm)
    std::map<std::array<long, 3>, int> places;
    std::vector<int> placeOf;
    for (const Vec3& p : object.positions)
    {
        const std::array<long, 3> key = {std::lround(p.x * 1e5f), std::lround(p.y * 1e5f), std::lround(p.z * 1e5f)};
        placeOf.push_back(places.emplace(key, static_cast<int>(places.size())).first->second);
    }
    struct Triangle
    {
        int place[3];
        Vec3 normal;
        float area = 0;
        float angle[3] = {0, 0, 0};
        Vec3 shaded[3];
    };
    std::vector<Triangle> triangles; // (every mesh's, in order)
    std::vector<std::vector<std::pair<int, int>>> around(places.size()); // a place's corners: triangle, corner
    for (const Mesh& mesh : object.meshes)
    {
        for (const Mesh::Face& face : mesh.faces)
        {
            Triangle t;
            t.normal = FaceNormal(object, face, t.area);
            for (int k = 0; k < 3; k++)
            {
                t.place[k] = placeOf[face.position[k]];
                t.shaded[k] = mesh.normals[face.corner[k]];
                const Vec3& p = object.positions[face.position[k]];
                const Vec3 a = Minus(object.positions[face.position[(k + 1) % 3]], p);
                const Vec3 b = Minus(object.positions[face.position[(k + 2) % 3]], p);
                const float length = std::sqrt(DotOf(a, a) * DotOf(b, b));
                t.angle[k] = length > 0 ? std::acos(std::clamp(DotOf(a, b) / length, -1.0f, 1.0f)) : 0;
                if (t.area > 0)
                {
                    around[t.place[k]].push_back({static_cast<int>(triangles.size()), k});
                }
            }
            triangles.push_back(t);
        }
    }
    for (size_t place = 0; place < around.size(); place++)
    {
        auto joined = [&](const Triangle& a, const Triangle& b)
        {
            for (const int p : a.place)
            {
                if (p != static_cast<int>(place) && std::find(b.place, b.place + 3, p) != b.place + 3)
                {
                    return DotOf(a.normal, b.normal) > limit;
                }
            }
            return false;
        };
        auto& left = around[place];
        while (!left.empty())
        {
            std::vector<std::pair<int, int>> fan = {left.back()};
            left.pop_back();
            for (size_t i = 0; i < fan.size(); i++)
            {
                for (size_t j = 0; j < left.size();)
                {
                    if (joined(triangles[fan[i].first], triangles[left[j].first]))
                    {
                        fan.push_back(left[j]);
                        left.erase(left.begin() + static_cast<std::ptrdiff_t>(j));
                    }
                    else
                    {
                        j++;
                    }
                }
            }
            Vec3 sum;
            for (const auto& [t, k] : fan)
            {
                const float w = triangles[t].area * triangles[t].angle[k];
                sum.x += triangles[t].normal.x * w, sum.y += triangles[t].normal.y * w,
                    sum.z += triangles[t].normal.z * w;
            }
            const float length = std::sqrt(DotOf(sum, sum));
            for (const auto& [t, k] : fan)
            {
                triangles[t].shaded[k] =
                    length > 0 ? Vec3{sum.x / length, sum.y / length, sum.z / length} : triangles[t].normal;
            }
        }
    }
    // (each corner its own normal and UV from here: a shared one may now differ)
    size_t at = 0;
    for (Mesh& mesh : object.meshes)
    {
        if (mesh.faces.size() * 3 > 65535)
        {
            throw std::runtime_error("too many faces to shade again in " + object.name);
        }
        std::vector<Vec3> normals;
        std::vector<Vec2> uvs;
        for (Mesh::Face& face : mesh.faces)
        {
            const Triangle& t = triangles[at++];
            for (int k = 0; k < 3; k++)
            {
                const uint16_t old = face.corner[k];
                face.corner[k] = static_cast<uint16_t>(normals.size());
                normals.push_back(t.shaded[k]);
                uvs.push_back(old < mesh.uvs.size() ? mesh.uvs[old] : Vec2{});
            }
        }
        mesh.normals = std::move(normals);
        mesh.uvs = std::move(uvs);
    }
}
} // namespace Poseidon::Asset::Formats::GhostRecon