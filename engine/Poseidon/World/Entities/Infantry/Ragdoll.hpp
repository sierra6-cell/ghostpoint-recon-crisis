#pragma once

// A soldier's body once he is dead: a ragdoll of point masses at his joints,
// held together by rods (his bones) and looser limits (how far a knee, an
// elbow, the spine and the neck can bend), falling under gravity onto the
// ground and the floors under him. For its first moments it is pulled along
// his death animation (powered), so the fall starts as the animation has it,
// then it goes limp and settles where the ground lets it. His bone matrices
// are made from it, so every LOD, his shadow, his gear and hit points follow.
// GHOSTPOINT_NO_RAGDOLL: the death animations alone, as before.

#include <Poseidon/World/Simulation/Animation/RtAnimation.hpp>

#include <memory>
#include <vector>

namespace Poseidon
{
class Ragdoll
{
  public:
    // From the skeleton and his pose now (bone matrices, model space); null when
    // his skeleton lacks a bone it needs (he then falls by the animation alone).
    // toWorld: his model-to-world transform now; speed: his world velocity.
    static std::shared_ptr<Ragdoll> Create(const Skeleton* skeleton, LODShape* shape, const WeightInfo& weights,
                                           const Matrix4Array& pose, const Matrix4& toWorld, Vector3Par speed);

    // a push: the particles within `radius` of a world point get velocity `vel`,
    // fading with distance, and the whole body `whole` of it
    void Kick(Vector3Par worldPoint, Vector3Par vel, float radius, float whole);
    // one step: `target` the animation's pose now (model space) to be pulled
    // along by `drive` (1 = follows it, 0 = limp); `tone` keeps the animation's
    // shape about the pelvis and the chest wherever the body is (muscle tone,
    // 0 = none); toWorld his transform now
    void Step(float deltaT, const Matrix4& toWorld, const Matrix4Array* target, float drive, float tone = 0);
    // his bone matrices (model space) from the ragdoll; toModel his inverse transform now
    void Pose(Matrix4Array& matrix, const Matrix4& toModel) const;

    // the rifle's barrel direction now (world), as it is drawn
    // (up: the rifle's own up as he died, world; zero if unknown)
    void SetRifleAxis(Vector3Par dir, Vector3Par up = Vector3(0, 0, 0));
    // the rifle's grip and muzzle (world), whether still in his hand; false: none
    bool Rifle(Vector3& grip, Vector3& muzzle, bool& held) const
    {
        grip = _rifleG, muzzle = _rifleM, held = _rifleHeld;
        return _rifle;
    }
    // his rifle is slung on his back, not in his hand: it stays on his back
    // with his chest, no rifle of its own falls
    void RifleOnBack()
    {
        _rifle = false;
        _rifleOnBack = true;
    }
    // no particle faster than this (m/s)
    void LimitSpeed(float maxSpeed);
    // why the last Create gave none (for the log)
    static const char* LastFailure();

    float Age() const { return _age; }
    bool Settled() const { return _settled; }
    // where the body lies (world), for whoever wants it
    Vector3 Centre() const;
    // (for the log) the fastest joint's speed (m/s) and index, the lowest/highest joint heights
    float Trace(int& fastest, float& lowY, float& highY) const;

    struct Joints; // the joints' bind positions, per model

  private:
    struct Rod
    {
        int a, b;
        float minL, maxL;
        float stiff;
    };
    struct BoneFrame
    {
        int bone;        // skeleton index
        int kind;        // 0 torso (axis and side), 1 swing from its parent
        int origin;      // particle moving with it
        int a0, a1;      // axis from a0 to a1 (a0 < 0: between the hips)
        int s0, s1;      // side (torso kind)
        int parent;      // frame index (swing kind)
        int c = -1;      // (swing kind with twist: the joint after a1, its bend's plane setting the bone's turn about itself)
    };

    std::vector<Vector3> _x, _xp;     // world positions, the step before
    std::vector<float> _radius;
    std::vector<float> _ground;       // the surface under each, found once a frame
    std::vector<Vector3> _bindJoint;  // model space, bind pose
    std::vector<int> _jointBone;      // the bone each joint moves with
    std::vector<Rod> _rods;
    std::vector<BoneFrame> _frames;
    std::vector<Vector3> _x0;         // world positions when he died
    std::vector<Matrix3> _basis0;     // each frame's basis when he died (world)
    std::vector<Matrix4> _pose0;      // his bone matrices when he died
    Matrix4 _toWorld0;
    int _nBones = 0;
    int _chestFrame = -1;
    bool _rifleOnBack = false;
    int _handFrame = -1;          // the right hand's (the rifle goes with it)
    std::vector<int> _gunBones;   // the weapon's bone(s), skeleton index
    std::vector<int> _follow;     // a bone without a frame: the mapped bone it goes with (-1 the chest)
    // the rifle: grip and muzzle points (world), the step before; its grip and
    // barrel direction when he died
    bool _rifle = false, _rifleHeld = false;
    Vector3 _rifleG, _rifleM, _rifleGp, _rifleMp, _rifleG0, _rifleU0;
    Vector3 _rifleUpW0 = Vector3(0, 0, 0); // (its up as he died, world)
    Vector3 _rifleUp = Vector3(0, 0, 0);   // (its up now, once let go)
    mutable Vector3 _rifleUpSeen = Vector3(0, 0, 0); // (its up as last drawn in his hand)
    float _rifleGroundG = -1e9f, _rifleGroundM = -1e9f, _rifleGroundMid = -1e9f;
    Vector3 _xsRifle[2];
    float _age = 0;
    float _hPrev = 1.0f / 90; // (the last step's length)
    // (self-collision: each pair's reach, no more than in the pose he died
    // in, so parts that overlap there aren't flung apart)
    std::vector<float> _selfR;
    bool _selfInit = false;
    // (each hip's limit backwards: about 10 degrees, or further where his
    // model already stands with the thigh further back of his pelvis' line)
    float _hipBackMin[2] = {-0.17f, -0.17f};
    std::vector<float> _selfDepth; // (for the log: each pair's deepest push in the first 2 s)
    bool _selfLogged = false;
    std::vector<Vector3> _tPrev;      // the animation's joints the step before (while driven)
    float _stillFor = 0;
    std::vector<Vector3> _xs;         // the joints half a second ago (settling)
    float _snapAge = 0;
    bool _settled = false;

    Vector3 Mid(int a0) const;
    void Solve();
    void Collide(float h);
    void SelfCollide();
    void SolveRifle();
    bool RifleDown() const;
};
// A man's model, each graphic LOD: where lying and kneeling in the snow or mud
// dirties him (Shape::_snowBody), from his skeleton's knees, elbows and hips.
void ComputeSnowBody(LODShape* lShape, const Skeleton* skeleton, const WeightInfo& weights);
} // namespace Poseidon
