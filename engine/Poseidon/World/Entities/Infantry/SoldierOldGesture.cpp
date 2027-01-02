// Gestures made of the moves' own animations: the pistol's reload, weapons taken
// out and put away while walking on, and a double magazine turned over by the
// left hand alone (ExtraGesture). The gestures of the config, and playing them:
// SoldierOldSimProxy.cpp.

#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Poseidon/Input/InputSubsystem.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOldCommon.hpp>
#include <Poseidon/World/Entities/Infantry/ClothFlutter.hpp>
#include <Poseidon/World/Entities/Infantry/ForearmTwist.hpp>
#include <Poseidon/World/Entities/Infantry/GloveCuff.hpp>
#include <Poseidon/Graphics/Rendering/Effects/AirMoves.hpp>
#include <Poseidon/World/Entities/Weapons/MagazineGrip.hpp>
#include <Poseidon/World/Entities/Weapons/ReloadHeight.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/World/Entities/Vehicles/Air/Helicopter.hpp>
#include <Poseidon/World/Scene/Thing.hpp>
#include <Poseidon/Foundation/Containers/StaticArray.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace Poseidon
{
using namespace Foundation;

void MovesType::LoadMoveGestures()
{
    // (the bones a gesture moves: as the reload's)
    const GestureInfo reload = _gestures[ManActReloadMagazine];
    if (!reload.IsValid())
    {
        return;
    }
    auto make = [&](int gesture, const char* standing, const char* kneeling, const char* prone, int next)
    {
        GestureInfo& g = _gestures[gesture];
        g.mask = reload.mask;
        g.attach = reload.attach;
        g.next = next;
        const char* names[3] = {standing, kneeling, prone};
        for (int s = 0; s < 3; s++)
        {
            const MoveId id = names[s] ? _name.motionType->GetMoveId(names[s]) : MoveId(MoveIdNone);
            const MoveInfo* info = id != MoveIdNone ? GetMoveInfo(id) : nullptr;
            g.anim[s] = info ? GetAnimation(id) : nullptr;
            if (g.anim[s])
            {
                g.move[s] = id;
                g.stanceSpeed[s] = info->GetSpeed();
            }
        }
        g.switching = gesture >= GestureRifleAway;
    };
    make(GestureHandGunReload, "HandGunStandReloadMagazine", "HandGunCrouchReloadMagazine",
         "HandGunLyingReloadMagazine", -1);
    make(GestureRifleAway, "CombatToHandGunStand", "CrouchToHandGunCrouch", "LyingToHandGunLying", GestureHandGunDraw);
    make(GestureHandGunDraw, "CombatToHandGunStandDraw", "CrouchToHandGunCrouchDraw", "LyingToHandGunLyingDraw", -1);
    make(GestureHandGunAway, "HandGunStandToCombat", "HandGunCrouchToCrouch", "HandGunLyingToLying", GestureRifleDraw);
    make(GestureRifleDraw, "HandGunStandToCombatDraw", "HandGunCrouchToCrouchDraw", "HandGunLyingToLyingDraw", -1);
    make(GestureLauncherDraw, "CombatToWeaponStand", "CombatToWeapon", nullptr, -1);
    make(GestureLauncherAway, "WeaponStandToCombat", "WeaponToCombat", nullptr, -1);
    make(GestureBinocDraw, "CombatToBinoc", "CrouchToBinocCrouch", "LyingToBinocLying", -1);
    make(GestureBinocAway, "BinocToCombat", "BinocCrouchToCrouch", "BinocLyingToLying", -1);

    GestureInfo& flip = _gestures[GestureMagFlip];
    flip = reload;
    flip.speed = 1 / EntityAI::DoubleMagazineFlipTime;
    _gestures[GestureClearStoppage] = reload; // (its own time and pose: SimulateClearing, PoseClearing)
}

namespace
{
// The point two bones share (the joint between them), from how they lie in many
// poses: both take it to the same place. Least squares of (A - B) p = b - a.
bool JointOf(const std::vector<std::pair<Matrix4, Matrix4>>& poses, Vector3& joint, float within = 0.01f)
{
    double m[3][3] = {}, r[3] = {};
    for (const auto& [a, b] : poses)
    {
        for (int row = 0; row < 3; row++)
        {
            double d[3];
            for (int c = 0; c < 3; c++)
            {
                d[c] = double(a(row, c)) - double(b(row, c));
            }
            const double rhs = double(b.Position()[row]) - double(a.Position()[row]);
            for (int i = 0; i < 3; i++)
            {
                for (int k = 0; k < 3; k++)
                {
                    m[i][k] += d[i] * d[k];
                }
                r[i] += d[i] * rhs;
            }
        }
    }
    auto det = [](const double n[3][3])
    {
        return n[0][0] * (n[1][1] * n[2][2] - n[1][2] * n[2][1]) - n[0][1] * (n[1][0] * n[2][2] - n[1][2] * n[2][0]) +
               n[0][2] * (n[1][0] * n[2][1] - n[1][1] * n[2][0]);
    };
    const double whole = det(m);
    if (std::fabs(whole) < 1e-9)
    {
        return false;
    }
    for (int c = 0; c < 3; c++)
    {
        double n[3][3];
        for (int i = 0; i < 3; i++)
        {
            for (int k = 0; k < 3; k++)
            {
                n[i][k] = k == c ? r[i] : m[i][k];
            }
        }
        joint[c] = static_cast<float>(det(n) / whole);
    }
    // (really shared: within a centimetre in every pose)
    for (const auto& [a, b] : poses)
    {
        if (a.FastTransform(joint).Distance2(b.FastTransform(joint)) > within * within)
        {
            return false;
        }
    }
    return true;
}

using GloveCuff::Swing;

// (a hand's breadth of an elbow's bend left: never locked straight)
constexpr float ReachAtMost = 0.975f;

float SmoothStep(float from, float to, float t)
{
    const float x = std::clamp((t - from) / (to - from), 0.0f, 1.0f);
    return x * x * (3 - 2 * x);
}
} // namespace

const LeftArmRig& MovesType::SolveArm(LeftArmRig& arm, const char* bicep, const char* forearm, const char* hand) const
{
    if (arm.solved)
    {
        return arm;
    }
    arm.solved = true;
    const GestureInfo& reload = _gestures[GestureMagFlip];
    Skeleton* skeleton = GetSkeleton();
    if (!reload.IsValid() || !skeleton)
    {
        return arm;
    }
    const int chest = skeleton->FindBone("SpineTop");
    arm.bicep = skeleton->FindBone(bicep);
    arm.forearm = skeleton->FindBone(forearm);
    arm.hand = skeleton->FindBone(hand);
    arm.gun = skeleton->FindBone("zbran");
    if (chest < 0 || arm.bicep < 0 || arm.forearm < 0 || arm.hand < 0 || arm.gun < 0)
    {
        return arm;
    }
    std::vector<std::pair<Matrix4, Matrix4>> joints[3];
    for (int i = 0; i < 20; i++)
    {
        MATRIX_4_ARRAY(pose, 128);
        reload.anim[0]->PrepareMatrices(pose, i / 20.0f, 1);
        if (pose.Size() <= std::max({chest, arm.bicep, arm.forearm, arm.hand, arm.gun}))
        {
            return arm;
        }
        joints[0].push_back({pose[chest], pose[arm.bicep]});
        joints[1].push_back({pose[arm.bicep], pose[arm.forearm]});
        joints[2].push_back({pose[arm.forearm], pose[arm.hand]});
        // (the new magazine going into the well: 0.6 of the standing reload)
        if (i == 12)
        {
            arm.hold = pose[arm.gun].InverseGeneral() * pose[arm.hand];
        }
        if (i == 0)
        {
            arm.rest = pose[arm.gun].InverseGeneral() * pose[arm.hand];
        }
    }
    arm.valid = JointOf(joints[0], arm.shoulder) && JointOf(joints[1], arm.elbow) && JointOf(joints[2], arm.wrist);
    LOG_DEBUG(Physics, "{} {}: shoulder {:.3f} {:.3f} {:.3f}, elbow {:.3f} {:.3f} {:.3f}, wrist {:.3f} {:.3f} {:.3f}",
              bicep, arm.valid ? "found" : "not found", arm.shoulder.X(), arm.shoulder.Y(), arm.shoulder.Z(), arm.elbow.X(),
              arm.elbow.Y(), arm.elbow.Z(), arm.wrist.X(), arm.wrist.Y(), arm.wrist.Z());
    return arm;
}

const LegRig& MovesType::GetLeg(bool right) const
{
    LegRig& leg = right ? _rightLeg : _leftLeg;
    Skeleton* skeleton = GetSkeleton();
    if (leg.solved || !skeleton)
    {
        return leg;
    }
    leg.solved = true;
    const int hips = skeleton->FindBone("SpineRoot01");
    leg.bicep = skeleton->FindBone(right ? "RThigh" : "LThigh");
    leg.forearm = skeleton->FindBone(right ? "RCalf" : "LCalf");
    leg.hand = skeleton->FindBone(right ? "RFoot" : "LFoot");
    leg.toe = skeleton->FindBone(right ? "RToe" : "LToe");
    const int bones[5] = {hips, leg.bicep, leg.forearm, leg.hand, leg.toe};
    if (*std::min_element(bones, bones + 5) < 0)
    {
        return leg;
    }
    // (from as many of his moves as tell: standing, kneeling, lying, seated)
    std::vector<std::pair<Matrix4, Matrix4>> joints[4];
    const int every = std::max(_moves.Size() / 60, 1);
    for (int i = 0; i < _moves.Size(); i += every)
    {
        AnimationRT* move = _moves[i];
        MATRIX_4_ARRAY(pose, 128);
        if (move)
        {
            move->PrepareMatrices(pose, 0, 1);
        }
        if (pose.Size() <= *std::max_element(bones, bones + 5))
        {
            continue;
        }
        for (int k = 0; k < 4; k++)
        {
            joints[k].push_back({pose[bones[k]], pose[bones[k + 1]]});
        }
    }
    leg.valid = JointOf(joints[0], leg.shoulder, 0.04f) && JointOf(joints[1], leg.elbow, 0.04f) && JointOf(joints[2], leg.wrist, 0.04f) &&
                JointOf(joints[3], leg.ball, 0.04f);
    LOG_INFO(Physics, "{} leg {} in {} moves: hip {:.3f} {:.3f} {:.3f}, ankle {:.3f} {:.3f} {:.3f}, ball {:.3f} {:.3f} {:.3f}",
             right ? "right" : "left", leg.valid ? "found" : "not found", joints[0].size(), leg.shoulder.X(),
             leg.shoulder.Y(), leg.shoulder.Z(), leg.wrist.X(), leg.wrist.Y(), leg.wrist.Z(), leg.ball.X(),
             leg.ball.Y(), leg.ball.Z());
    return leg;
}

const std::vector<ManType::CuffPoint>& ManType::CuffPoints(int level) const
{
    if (static_cast<int>(_cuffs.size()) <= level)
    {
        _cuffs.resize(level + 1);
    }
    LevelCuffs& cuffs = _cuffs[level];
    if (cuffs.found)
    {
        return cuffs.points;
    }
    cuffs.found = true;
    Shape* shape = _shape->Level(level);
    const AnimationRTWeights& weights = GetWeights()[level];
    // (what is seen, his own view of himself too; not what is shot at or stands on the ground)
    if (!shape || (_shape->Resolution(level) >= 1000 && level != _insideView))
    {
        return cuffs.points;
    }
    shape->SaveOriginalPos();
    for (const bool right : {false, true})
    {
        const LeftArmRig& arm = right ? _moveType->GetRightArm() : _moveType->GetLeftArm();
        if (!arm.valid)
        {
            continue;
        }
        const Vector3 along = (arm.wrist - arm.elbow).Normalized();
        std::vector<Vector3> pos(shape->NPos());
        std::vector<float> hands(shape->NPos(), 0), forearms(shape->NPos(), 0);
        for (int i = 0; i < shape->NPos(); i++)
        {
            pos[i] = shape->OrigPos(i);
            for (int k = 0; k < weights[i].Size(); k++)
            {
                hands[i] += weights[i][k].GetSel() == arm.hand ? weights[i][k].GetWeight() : 0;
                forearms[i] += weights[i][k].GetSel() == arm.forearm ? weights[i][k].GetWeight() : 0;
            }
        }
        std::vector<std::vector<int>> faces;
        for (Offset o = shape->BeginFaces(); o < shape->EndFaces(); shape->NextFace(o))
        {
            const Poly& face = shape->Face(o);
            std::vector<int>& f = faces.emplace_back();
            for (int k = 0; k < face.N(); k++)
            {
                f.push_back(face.GetVertex(k));
            }
        }
        const std::vector<Vector3> over = GloveCuff::Overlap(pos, hands, forearms, faces, arm.wrist, along);
        for (int i = 0; i < shape->NPos(); i++)
        {
            const float share = GloveCuff::Share((pos[i] - arm.wrist).DotProduct(along)) * hands[i];
            if (share > 0.004f || over[i].SquareSize() > 0)
            {
                cuffs.points.push_back({i, share > 0.004f ? share : 0, right, over[i]});
            }
        }
    }
    return cuffs.points;
}

bool ManType::Gloved(bool right) const
{
    for (const CuffPoint& p : CuffPoints(0))
    {
        if (p.right == right && p.share > 0)
        {
            return true;
        }
    }
    return false;
}

bool ManType::BareOpen(bool right) const
{
    // (the US gloves are modelled with 130 to 180 faces on the hand, the Russians' bare hands
    // with 50 to 60, the fists with 40)
    constexpr int GloveFaces = 100;
    if (!Gloved(right))
    {
        return false;
    }
    int& faces = _handFaces[right];
    if (faces < 0)
    {
        faces = 0;
        const LeftArmRig& arm = right ? _moveType->GetRightArm() : _moveType->GetLeftArm();
        Shape* shape = _shape->NLevels() > 0 ? _shape->Level(0) : nullptr;
        if (shape && arm.valid)
        {
            const AnimationRTWeights& weights = GetWeights()[0];
            for (Offset o = shape->BeginFaces(); o < shape->EndFaces(); shape->NextFace(o))
            {
                const Poly& face = shape->Face(o);
                bool hand = face.N() > 0;
                for (int k = 0; k < face.N() && hand; k++)
                {
                    const int v = face.GetVertex(k);
                    float w = 0;
                    for (int j = 0; j < weights[v].Size(); j++)
                    {
                        w += weights[v][j].GetSel() == arm.hand ? weights[v][j].GetWeight() : 0;
                    }
                    hand = w > 0.5f;
                }
                faces += hand ? 1 : 0;
            }
        }
    }
    return faces < GloveFaces;
}

const std::vector<ManType::TwistPoint>& ManType::TwistPoints(int level) const
{
    if (static_cast<int>(_twists.size()) <= level)
    {
        _twists.resize(level + 1);
    }
    LevelTwists& twists = _twists[level];
    if (twists.found)
    {
        return twists.points;
    }
    twists.found = true;
    Shape* shape = _shape->Level(level);
    // (what is seen, his own view of himself too)
    if (!shape || (_shape->Resolution(level) >= 1000 && level != _insideView))
    {
        return twists.points;
    }
    const AnimationRTWeights& weights = GetWeights()[level];
    shape->SaveOriginalPos();
    for (const bool right : {false, true})
    {
        const LeftArmRig& arm = right ? _moveType->GetRightArm() : _moveType->GetLeftArm();
        if (!arm.valid)
        {
            continue;
        }
        for (int i = 0; i < shape->NPos(); i++)
        {
            float forearm = 0;
            for (int k = 0; k < weights[i].Size(); k++)
            {
                forearm += weights[i][k].GetSel() == arm.forearm ? weights[i][k].GetWeight() : 0;
            }
            const float share = ForearmTwist::Share(shape->OrigPos(i), arm.elbow, arm.wrist, forearm);
            if (share > 0.004f)
            {
                twists.points.push_back({i, share, right});
            }
        }
    }
    return twists.points;
}

// The forearms turned along their length with the hands (ForearmTwist), the level's
// points already where the bones have them.
void Man::TwistForearms(int level, const Matrix4Array& matrix) const
{
    const std::vector<ManType::TwistPoint>& points = Type()->TwistPoints(level);
    if (points.empty())
    {
        return;
    }
    Shape* shape = _shape->Level(level);
    float angle[2] = {0, 0}, turn[2] = {0, 0};
    Vector3 elbow[2], axis[2];
    for (const bool right : {false, true})
    {
        const LeftArmRig& arm = right ? Type()->_moveType->GetRightArm() : Type()->_moveType->GetLeftArm();
        if (!arm.valid || matrix.Size() <= std::max(arm.hand, arm.forearm))
        {
            continue;
        }
        const Vector3 along = arm.wrist - arm.elbow, across = ForearmTwist::Across(along);
        const Vector3 line = matrix[arm.forearm].Rotate(along);
        if (line.SquareSize() < 1e-10f)
        {
            continue;
        }
        axis[right] = line.Normalized();
        elbow[right] = matrix[arm.forearm].FastTransform(arm.elbow);
        turn[right] = ForearmTwist::Turn(axis[right], matrix[arm.forearm].Rotate(across), matrix[arm.hand].Rotate(across));
        angle[right] = ForearmTwist::AtWrist(turn[right], Type()->Gloved(right) && !Type()->BareOpen(right)
                                                              ? ForearmTwist::Part
                                                              : ForearmTwist::BarePart);
    }
    if (static bool log = getenv("GR_HAND_LOG") != nullptr; log && level == 0)
    {
        static int n = 0;
        if (++n % 120 == 1)
        {
            LOG_INFO(Graphics, "forearm twist {:.1f} {:.1f} deg of {:.1f} {:.1f} (points {}, gloved {} {})", angle[0] * 57.3f,
                     angle[1] * 57.3f, turn[0] * 57.3f, turn[1] * 57.3f, points.size(),
                     Type()->Gloved(false) ? (Type()->BareOpen(false) ? 2 : 1) : 0,
                     Type()->Gloved(true) ? (Type()->BareOpen(true) ? 2 : 1) : 0);
        }
    }
    if ((angle[0] == 0 && angle[1] == 0) || getenv("GR_NO_TWIST"))
    {
        return;
    }
    for (const ManType::TwistPoint& p : points)
    {
        const float a = angle[p.right] * p.share;
        if (a == 0)
        {
            continue;
        }
        const Vector3 at = shape->Pos(p.point) - elbow[p.right];
        shape->SetPos(p.point) = elbow[p.right] + ForearmTwist::Rotate(at, axis[p.right], a);
        shape->SetNorm(p.point) = ForearmTwist::Rotate(shape->Norm(p.point), axis[p.right], a);
    }
}

// The gloves' ends brought from the hand's bone to the cuff's (GloveCuff), the
// level's points already where the bones have them.
void Man::BendCuffs(int level, const Matrix4Array& matrix) const
{
    const std::vector<ManType::CuffPoint>& points = Type()->CuffPoints(level);
    if (points.empty())
    {
        return;
    }
    Shape* shape = _shape->Level(level);
    const AnimationRTWeights& weights = Type()->GetWeights()[level];
    Matrix4 hands[2], cuffs[2];
    for (const bool right : {false, true})
    {
        const LeftArmRig& arm = right ? Type()->_moveType->GetRightArm() : Type()->_moveType->GetLeftArm();
        if (arm.valid && matrix.Size() > std::max(arm.hand, arm.forearm))
        {
            hands[right] = matrix[arm.hand];
            cuffs[right] = GloveCuff::Bone(matrix[arm.hand], matrix[arm.forearm], arm.elbow, arm.wrist);
        }
        else
        {
            hands[right] = cuffs[right] = MIdentity;
        }
    }
    for (const ManType::CuffPoint& p : points)
    {
        const Vector3 at = shape->OrigPos(p.point), normal = shape->OrigNorm(p.point);
        const Vector3 moved = cuffs[p.right].FastTransform(at) - hands[p.right].FastTransform(at);
        const Vector3 turned = cuffs[p.right].Rotate(normal) - hands[p.right].Rotate(normal);
        // (the offset turned as its bones are, the hand's share of it as the cuff)
        Vector3 offset = (cuffs[p.right].Rotate(p.offset) - hands[p.right].Rotate(p.offset)) * p.share;
        for (int k = 0; k < weights[p.point].Size(); k++)
        {
            offset += matrix[weights[p.point][k].GetSel()].Rotate(p.offset) * weights[p.point][k].GetWeight();
        }
        shape->SetPos(p.point) = shape->Pos(p.point) + moved * p.share + offset;
        shape->SetNorm(p.point) = shape->Norm(p.point) + turned * p.share;
    }
}

// Sleeves by the upper arms' and forearms' bones, trouser legs by the thighs' and the
// calves'; not a bare forearm, nor gloves, boots, a smock's body. The brims of the hats
// that have one: Island Thunder's boonies.
const std::vector<ManType::ClothPoint>& ManType::ClothPoints(int level) const
{
    if (static_cast<int>(_cloth.size()) <= level)
    {
        _cloth.resize(level + 1);
    }
    LevelCloth& cloth = _cloth[level];
    if (cloth.found)
    {
        return cloth.points;
    }
    cloth.found = true;
    Shape* shape = _shape->Level(level);
    const AnimationRTWeights& weights = GetWeights()[level];
    if (!shape || shape->NPos() < 2 || !weights.Data() || (_shape->Resolution(level) >= 1000 && level != _insideView))
    {
        return cloth.points;
    }
    shape->SaveOriginalPos();
    std::string name = static_cast<const char*>(_shape->GetName());
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    name.erase(0, name.find_last_of("\\/") + 1); // (npos + 1: 0)
    name.resize(std::min(name.size(), name.rfind(".p3d")));
    const bool boonie = name.size() > 3 && name.compare(name.size() - 3, 3, "_it") == 0;
    // (bare from the elbow down: Island Thunder's, the rebels' and the militia's, the US officer)
    const bool shortSleeves = boonie || name == "us_gordon" || name.rfind("rs_", 0) == 0 || name.rfind("res_rebel", 0) == 0;
    const auto shareOf = [&](int point, int bone)
    {
        float share = 0;
        for (int k = 0; k < weights[point].Size(); k++)
        {
            share += weights[point][k].GetSel() == bone ? weights[point][k].GetWeight() : 0;
        }
        return share;
    };
    const int n = shape->NPos();
    float ground = FLT_MAX;
    for (int i = 0; i < n; i++)
    {
        ground = std::min(ground, shape->OrigPos(i).Y());
    }
    // (Ghost Recon's soldiers' bones; the stock ones')
    for (const char* limb : {"LBicep", "RBicep", "LForearm", "RForearm", "LThigh", "RThigh", "LCalf", "RCalf", "lbiceps",
                             "pbiceps", "lloket", "ploket", "lstehno", "pstehno", "lholen", "pholen"})
    {
        const int bone = _moveType->GetSkeleton()->FindBone(limb);
        if (bone < 0 || (shortSleeves && (strstr(limb, "loket") || strstr(limb, "Forearm"))))
        {
            continue;
        }
        // (nor the skin just under a short sleeve's hem, that goes partly with the upper arm)
        int bare = -1;
        for (const auto& [upper, lower] : {std::pair{"LBicep", "LForearm"}, {"RBicep", "RForearm"}})
        {
            if (shortSleeves && strcmp(limb, upper) == 0)
            {
                bare = _moveType->GetSkeleton()->FindBone(lower);
            }
        }
        // its axis: the way its points are strung out
        Vector3 middle = VZero;
        float sum = 0;
        for (int i = 0; i < n; i++)
        {
            const float share = shareOf(i, bone);
            middle += shape->OrigPos(i) * share, sum += share;
        }
        if (sum < 3)
        {
            continue;
        }
        middle = middle * (1 / sum);
        Vector3 axis(0.3f, 1, 0.1f);
        for (int step = 0; step < 24; step++)
        {
            Vector3 next = VZero;
            for (int i = 0; i < n; i++)
            {
                if (const float share = shareOf(i, bone); share > 0)
                {
                    const Vector3 at = shape->OrigPos(i) - middle;
                    next += at * (at.DotProduct(axis) * share);
                }
            }
            if (next.SquareSize() < 1e-12f)
            {
                break;
            }
            axis = next.Normalized();
        }
        for (int i = 0; i < n; i++)
        {
            // (a calf's lower end is the boot's shaft)
            const float share = shareOf(i, bone) * SmoothStep(0.18f, 0.32f, shape->OrigPos(i).Y() - ground);
            const Vector3 at = shape->OrigPos(i) - middle;
            const float along = at.DotProduct(axis);
            const Vector3 out = at - axis * along;
            if (share > 0.05f && out.SquareSize() > 1e-6f && (bare < 0 || shareOf(i, bare) < 0.25f))
            {
                cloth.points.push_back({i, bone, share, out.Normalized(), axis, along, false});
            }
        }
    }
    const int head = _moveType->GetSkeleton()->FindBone("hlava");
    if (boonie && head >= 0)
    {
        float top = -FLT_MAX;
        for (int i = 0; i < n; i++)
        {
            top = shareOf(i, head) > 0.5f ? std::max(top, shape->OrigPos(i).Y()) : top;
        }
        Vector3 lo(FLT_MAX, 0, FLT_MAX), hi(-FLT_MAX, 0, -FLT_MAX); // (its crown)
        for (int i = 0; i < n; i++)
        {
            const Vector3 at = shape->OrigPos(i);
            if (shareOf(i, head) > 0.5f && at.Y() > top - 0.09f)
            {
                lo = Vector3(std::min(lo.X(), at.X()), 0, std::min(lo.Z(), at.Z()));
                hi = Vector3(std::max(hi.X(), at.X()), 0, std::max(hi.Z(), at.Z()));
            }
        }
        const Vector3 middle = (lo + hi) * 0.5f;
        for (int i = 0; i < n; i++)
        {
            const Vector3 at = shape->OrigPos(i);
            const Vector3 out(at.X() - middle.X(), 0, at.Z() - middle.Z());
            const float share = ClothFlutter::BrimShare(out.X(), out.Z(), top - at.Y()) * shareOf(i, head);
            if (share > 0.01f)
            {
                cloth.points.push_back({i, head, share, out.Normalized(), VUp, std::atan2(out.X(), out.Z()), true});
            }
        }
    }
    return cloth.points;
}

void Man::FlutterClothes(int level, const Matrix4Array& matrix) const
{
    // (in a vehicle only in an open helicopter's cabin, not at its controls)
    const Transport* in = Brain() ? Brain()->GetVehicleIn() : nullptr;
    const Helicopter* cabin = in ? dyn_cast<const Helicopter>(in) : nullptr;
    if (!GScene || !GScene->GetCamera() || !GLandscape || (in && (!cabin || !cabin->OpenCabin() || in->Driver() == this)))
    {
        return;
    }
    // (as near as it looks: a scope's view)
    const Camera& camera = *GScene->GetCamera();
    const float seen = ClothFlutter::Seen(camera.Position().Distance(Position()) * std::min(camera.Left(), 1.0f));
    if (seen <= 0)
    {
        return;
    }
    const float now = Glob.time.toFloat();
    if (now != _clothTime)
    {
        Vector3 air = AirMoves::At(Position() + VUp * 1.2f, GLandscape->GetWind(), now) - Speed();
        if (cabin)
        {
            const Vector3 outside = AirMoves::At(cabin->Position(), GLandscape->GetWind(), now) - cabin->Speed();
            air = ClothFlutter::InCabin(outside, cabin->Transform().DirectionUp(), cabin->Transform().DirectionAside(),
                                        cabin->RotorTurning(), now);
        }
        const float passed = now - _clothTime;
        // (taken at once by a blast, slower to settle)
        const float follows = air.SquareSize() > Square(_clothAir.Size() + 5) ? 14.0f : 4.0f;
        _clothAir += (air - _clothAir) * (passed > 0 && passed < 1 ? std::min(passed * follows, 1.0f) : 1.0f);
        _clothTime = now;
    }
    const float blowing = _clothAir.Size(), quick = ClothFlutter::Quick(blowing);
    const float strength = ClothFlutter::Strength(blowing) * ClothFlutter::Wash(blowing) * seen;
    if (strength <= 0.01f)
    {
        return;
    }
    const std::vector<ManType::ClothPoint>& points = Type()->ClothPoints(level);
    if (points.empty())
    {
        return;
    }
    Shape* shape = _shape->Level(level);
    const Vector3 blows = DirectionWorldToModel(_clothAir).Normalized();
    const float phase = static_cast<float>((reinterpret_cast<uintptr_t>(this) >> 6) % 64) * 0.1f; // (each man his own)
    for (const ManType::ClothPoint& p : points)
    {
        if (p.bone >= matrix.Size())
        {
            continue;
        }
        const Matrix4& bone = matrix[p.bone];
        const Vector3 out = bone.Rotate(p.out), axis = bone.Rotate(p.axis);
        constexpr float PerMetre = 6.2831853f / ClothFlutter::WaveLength;
        const float along = p.brim ? p.along : p.along * PerMetre;
        const float ripple = ClothFlutter::Ripple(along, now, phase, quick);
        if (p.brim)
        {
            shape->SetPos(p.point) =
                shape->Pos(p.point) + axis * (ClothFlutter::Brim(out, blows, strength, ripple) * p.share);
            continue;
        }
        shape->SetPos(p.point) = shape->Pos(p.point) + out * (ClothFlutter::Limb(out, blows, strength, ripple) * p.share);
        // (and the light on it: its slope along the limb)
        const float ahead = ClothFlutter::Limb(out, blows, strength, ClothFlutter::Ripple(along + 0.1f, now, phase, quick));
        const float behind = ClothFlutter::Limb(out, blows, strength, ClothFlutter::Ripple(along - 0.1f, now, phase, quick));
        shape->SetNorm(p.point) = shape->Norm(p.point) - axis * ((ahead - behind) / 0.2f * PerMetre * p.share);
    }
}

// Where the pair of magazines is as it is turned over (model space): down out of
// the well, over until the other one is under it, and up. (From the moment they
// change over the model shows the second position, so the move is in it.)
Matrix4 Man::MagazineFlipOffset(const WeaponType* weapon) const
{
    if (_gestureAction != GestureMagFlip || !weapon || _currentWeapon < 0 || _currentWeapon >= NMagazineSlots() ||
        GetMagazineSlot(_currentWeapon)._weapon != weapon)
    {
        return MIdentity;
    }
    const float t = _gestureTime;
    const DoubleMagazine::Move& move = weapon->DoubleMagazineMove();
    const float swap = MagFlip::SwapAt(move.turns), in = move.turns ? MagFlip::TurnIn : MagFlip::In;
    const float down = SmoothStep(MagFlip::Reach, MagFlip::Down, t) * (1 - SmoothStep(swap, in, t));
    Matrix4 offset = MIdentity;
    if (t < swap)
    {
        offset = move.At(SmoothStep(move.turns ? MagFlip::TurnFrom : MagFlip::Down, swap, t), MagazineFlipSign(weapon));
    }
    offset.SetPosition(offset.Position() - Vector3(0, (move.turns ? MagFlip::TurnDrop : MagFlip::Drop) * down, 0));
    return offset;
}

float Man::MagazineFlipSign(const WeaponType* weapon) const
{
    const DoubleMagazine::Move& move = weapon->DoubleMagazineMove();
    const LeftArmRig& arm = Type()->_moveType->GetLeftArm();
    if (!move.turns || move.angle < 3.0f || !arm.valid)
    {
        return 1; // (short of a half turn there is one way round)
    }
    // (his palm faces the magazine: its top goes the other way, over the hand)
    const Vector3 top = WeaponOnGun(weapon).Rotate(move.axis.CrossProduct(VUp));
    return top.DotProduct(arm.hold.DirectionUp()) >= 0 ? 1.0f : -1.0f;
}

// The left arm reached to the magazines and back over whatever pose he is in:
// the hand set where it belongs on the gun, the arm bent to it. Nothing else
// moves.
void Man::LeftArmFlip(Matrix4Array& matrix) const
{
    const LeftArmRig& arm = Type()->_moveType->GetLeftArm();
    if (!arm.valid || matrix.Size() <= std::max({arm.bicep, arm.forearm, arm.hand, arm.gun}) ||
        Type()->_priWeaponIndex < 0 || _currentWeapon < 0 || _currentWeapon >= NMagazineSlots())
    {
        return;
    }
    const float t = _gestureTime;
    // the magazines' way, from the weapon model's frame to the gun's bone's
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    if (!weapon || !weapon->_model)
    {
        return;
    }
    const DoubleMagazine::Move& move = weapon->DoubleMagazineMove();
    const float weight =
        SmoothStep(0, MagFlip::Reach, t) * (1 - SmoothStep(move.turns ? MagFlip::TurnIn : MagFlip::In, 1, t));
    if (weight <= 0.001f)
    {
        return;
    }
    const bool second = t >= MagFlip::SwapAt(move.turns);
    const Matrix4 pair = MagazineFlipOffset(weapon);
    WeaponType::MagazineHold hold = weapon->HoldOfMagazine(second, LoadedMagazineName(weapon));
    if (!move.turns)
    {
        ReachLeftArm(arm, matrix,
                     EasedHand(arm, matrix, weapon,
                               matrix[arm.gun] *
                                   HandOnBoltCatch(arm, weapon, MagazineGrip(arm, weapon, hold, pair.Position()))),
                     weight);
        return;
    }
    // turned right over: by its middle, the hand rolling with it as far as a
    // wrist goes, then back round to take it the other way up
    hold.spot = second ? move.to : move.from;
    const Vector3 middle = pair.FastTransform(hold.spot);
    Matrix4 grip = MagazineGrip(arm, weapon, hold, middle - hold.spot);
    const float over = SmoothStep(MagFlip::TurnFrom, MagFlip::TurnSwap, t);
    const float roll = MagFlip::Roll * SmoothStep(0, 0.5f, over) * (1 - SmoothStep(0.5f, 1, over));
    const Matrix4 on = WeaponOnGun(weapon);
    const Vector3 axis = on.Rotate(move.axis) * MagazineFlipSign(weapon), centre = on.FastTransform(middle);
    DoubleMagazine::Move wrist;
    wrist.turns = true;
    wrist.axis = axis.Normalized();
    wrist.angle = roll;
    wrist.from = wrist.to = centre;
    grip = wrist.At(1) * grip;
    ReachLeftArm(arm, matrix, EasedHand(arm, matrix, weapon, matrix[arm.gun] * HandOnBoltCatch(arm, weapon, grip)),
                 weight);
}

Matrix4 Man::WeaponOnGun(const WeaponType* weapon) const
{
    const ProxyObject& proxy = _shape->MemoryLevel()->Proxy(Type()->_priWeaponIndex);
    Matrix4 on = proxy.obj->Transform();
    on.SetPosition(on.FastTransform(proxy.obj->GetShape()->BoundingCenter()));
    if (weapon->_model->Remarks() & REM_REVERSED)
    {
        on = on * Matrix4(MScale, -1, +1, -1);
    }
    return on * HandForward(weapon->_model);
}

RString Man::LoadedMagazineName(const WeaponType* weapon) const
{
    if (_currentWeapon < 0 || _currentWeapon >= NMagazineSlots())
    {
        return RString();
    }
    const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
    if (slot._weapon != weapon || !slot._magazine)
    {
        return RString();
    }
    RString name = RString(slot._magazine->_type->GetName());
    name.Lower();
    return name;
}

Matrix4 Man::MagazineGrip(const LeftArmRig& arm, const WeaponType* weapon, const WeaponType::MagazineHold& hold,
                          const Vector3& moved) const
{
    const Matrix4 on = WeaponOnGun(weapon);
    return MagazineGripping::Grip(arm.hold, arm.wrist, on.Rotate(VUp), on.FastTransform(hold.spot + moved), hold.half);
}

bool Man::BoltHeldBack(int slot) const
{
    if (slot < 0 || slot >= NMagazineSlots())
    {
        return false;
    }
    const MagazineSlot& s = GetMagazineSlot(slot);
    const WeaponType* weapon = s._weapon;
    return weapon && weapon->_model && (weapon->_hasBoltCatch || weapon->_hasBoltHandle) && weapon->_muzzles.Size() > 0 &&
           s._muzzle == weapon->_muzzles[0] && (!s._magazine || s._magazine->_ammo <= 0);
}

float Man::StrikeBoltCatch(float deltaT, float speed, const ReloadPace::Pace& pace)
{
    using namespace MagazineGripping;
    const bool flip = _gestureAction == GestureMagFlip;
    if (_boltCatchTime < 0 || (!flip && _gestureAction != ManActReloadMagazine) ||
        _currentWeapon < 0 || _currentWeapon >= NMagazineSlots())
    {
        return deltaT;
    }
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    if (!weapon || (!weapon->_hasBoltCatch && !weapon->_hasBoltHandle))
    {
        return deltaT;
    }
    const bool over = weapon->_boltHandleOver; // (by the left hand, as it has put the magazine in)
    const bool rack = weapon->_hasBoltHandle && !over;
    const float time = over ? OverTop::TimesOf(weapon->_opticFitted).time : rack ? BoltHandle::Time : BoltCatch::Time;
    if (_boltCatchTime >= time)
    {
        return deltaT;
    }
    // (from the new magazine's being in; the right hand's, from the left one's
    // being back on the rifle)
    const MagReload::Times& at = MagReload::Of[std::clamp(_gestureStance, 0, 2)];
    const float in = rack   ? (flip ? MagFlip::Home : at.back)
                     : flip ? (weapon->DoubleMagazineMove().turns ? MagFlip::TurnIn : MagFlip::In)
                            : at.in;
    const float until = ReloadPace::Between(pace, speed, _gestureTime, in);
    if (until >= deltaT)
    {
        return deltaT;
    }
    const float was = _boltCatchTime;
    const float sound = over ? OverTop::TimesOf(weapon->_opticFitted).sound : rack ? BoltHandle::Sound : BoltCatch::Slap;
    _boltCatchTime = was + deltaT - std::max(until, 0.0f);
    if (was < sound && _boltCatchTime >= sound && weapon->_boltCatchSound.name.GetLength() > 0)
    {
        PlayBoltSound(weapon->_boltCatchSound);
    }
    const float left = _boltCatchTime - time;
    _boltCatchTime = std::min(_boltCatchTime, time);
    if (rack)
    {
        // (the left hand goes on back to the rifle; only the end of it waits)
        return std::min(deltaT, ReloadPace::Between(pace, speed, _gestureTime, BoltHandle::Until));
    }
    _gestureTime = std::max(_gestureTime, in);
    return std::max(left, 0.0f);
}

Matrix4 Man::EasedHand(const LeftArmRig& arm, const Matrix4Array& matrix, const WeaponType* weapon,
                       const Matrix4& hand, float hang, float out, bool heel) const
{
    using namespace MagazineGripping;
    // (the hand's own way round an optic to the handle is left to it)
    float most = Wrist::Bend;
    const float round = ClearingStoppage() ? _gestureElapsed - StoppageClear::Lead : _boltCatchTime;
    if (weapon->_boltHandleOver && weapon->_opticFitted && round > 0)
    {
        most += SmoothStep(0, OverTop::Round::Canted, round) * (H_PI - most);
    }
    const Vector3 shoulder = matrix[arm.bicep].FastTransform(arm.shoulder);
    Vector3 elbow = matrix[arm.bicep].FastTransform(arm.elbow);
    if (hang > 0)
    {
        const Vector3 reach = (hand.FastTransform(arm.wrist) - shoulder).Normalized();
        Vector3 side = elbow - shoulder;
        side = side - reach * side.DotProduct(reach);
        side = side.SquareSize() < 1e-6f ? Vector3(0, 0, 0) : side.Normalized();
        elbow = shoulder + Wrist::Hung(side, reach, LeftOut(matrix) * out, hang);
    }
    return Wrist::Eased(hand, arm.wrist,
                        {shoulder, elbow, arm.shoulder.Distance(arm.elbow), arm.elbow.Distance(arm.wrist)}, most,
                        heel ? Wrist::HeelAlong : Wrist::Along, heel ? Wrist::HeelThick : Wrist::Thick);
}

Matrix4 Man::HandOnBoltCatch(const LeftArmRig& arm, const WeaponType* weapon, const Matrix4& grip) const
{
    if (_boltCatchTime <= 0 || (!weapon->_hasBoltCatch && !weapon->_boltHandleOver))
    {
        return grip;
    }
    const Matrix4 on = WeaponOnGun(weapon);
    if (weapon->_boltHandleOver)
    {
        const auto hand = weapon->_opticFitted ? MagazineGripping::OverTop::HandRound : MagazineGripping::OverTop::Hand;
        return hand(arm.hold, arm.wrist, on.Rotate(VUp), grip, on.FastTransform(weapon->_boltHandleTip),
                    on.Rotate(weapon->_boltHandleBack), _boltCatchTime, weapon->_boltHandleTravel);
    }
    if (weapon->_hasCocking)
    {
        return MagazineGripping::CockingHandle::Slap(arm.hold, arm.wrist, on.Rotate(VUp), grip,
                                                     {on.FastTransform(weapon->_cockingFront),
                                                      on.FastTransform(weapon->_cockingRear),
                                                      on.Rotate(weapon->_boltHandleBack)},
                                                     _boltCatchTime);
    }
    return MagazineGripping::BoltCatch::Hand(arm.hold, arm.wrist, on.Rotate(VUp), grip,
                                             on.FastTransform(weapon->_boltCatch), _boltCatchTime);
}

const WeaponType* Man::CockingWeapon() const
{
    if (_cockTime < 0 || _gestureAction != ManActReloadMagazine || _currentWeapon < 0 ||
        _currentWeapon >= NMagazineSlots())
    {
        return nullptr;
    }
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    return weapon && weapon->_model && weapon->_hasCocking ? weapon : nullptr;
}

bool Man::SimulateCocking(float deltaT)
{
    using namespace MagazineGripping;
    const WeaponType* weapon = CockingWeapon();
    if (!weapon || _cockTime >= CockingHandle::Time)
    {
        return false;
    }
    const float was = _cockTime;
    _cockTime = std::min(was + deltaT, CockingHandle::Time);
    if (was < CockingHandle::Sound && _cockTime >= CockingHandle::Sound)
    {
        PlayBoltSound(weapon->_boltOpenSound);
    }
    if (was < CockingHandle::Held && _cockTime >= CockingHandle::Held)
    {
        // (the magazine's own sounds: from here on, Man::ReloadMagazine)
        PlayReloadMagazineSound(_currentWeapon, GetMagazineSlot(_currentWeapon)._muzzle);
    }
    return _cockTime < CockingHandle::Held;
}

void Man::LeftArmCock(Matrix4Array& matrix) const
{
    using namespace MagazineGripping;
    const WeaponType* weapon = CockingWeapon();
    const LeftArmRig& arm = Type()->_moveType->GetLeftArm();
    const float weight = weapon ? CockingHandle::Weight(_cockTime) : 0;
    if (weight <= 0.001f || !arm.valid || Type()->_priWeaponIndex < 0 ||
        matrix.Size() <= std::max({arm.bicep, arm.forearm, arm.hand, arm.gun}))
    {
        return;
    }
    const Matrix4 on = WeaponOnGun(weapon);
    const Matrix4 hand = matrix[arm.gun] * CockingHandle::Draw(arm.hold, arm.wrist, on.Rotate(VUp),
                                                               {on.FastTransform(weapon->_cockingFront),
                                                                on.FastTransform(weapon->_cockingRear),
                                                                on.Rotate(weapon->_boltHandleBack)},
                                                               _cockTime);
    ReachLeftArm(arm, matrix, EasedHand(arm, matrix, weapon, hand), weight);
}

void Man::PlayBoltSound(const SoundPars& pars)
{
    if (pars.name.GetLength() == 0)
    {
        return;
    }
    if (IWave* wave = GSoundScene->OpenAndPlayOnce(pars.name, WorldPosition(), Speed(), pars.vol, pars.freq))
    {
        GSoundScene->SimulateSpeedOfSound(wave);
        GSoundScene->AddSound(wave);
    }
}

const WeaponType* Man::BoltWeapon() const
{
    if (_currentWeapon < 0 || _currentWeapon >= NMagazineSlots())
    {
        return nullptr;
    }
    const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
    const WeaponType* weapon = slot._weapon;
    return weapon && weapon->_model && weapon->_hasBolt && weapon->_muzzles.Size() > 0 &&
                   slot._muzzle == weapon->_muzzles[0]
               ? weapon
               : nullptr;
}

bool Man::HoldsCartridge(int weapon) const
{
    return weapon == _currentWeapon && (BoltWeapon() || PumpWeapon());
}

// (a rifle without a reloadSound has its bolt in its shot's recording)
bool Man::BoltHeard(int weapon) const
{
    return weapon == _currentWeapon && BoltWeapon() && BoltWeapon()->_boltOpenSound.name.GetLength() > 0 &&
           GetMagazineSlot(weapon)._muzzle->_reloadSound.name.GetLength() > 0;
}

bool Man::BoltReloading() const
{
    return _gestureAction == ManActReloadMagazine && _gestureContext && _gestureContext->function == MFReload &&
           BoltWeapon() && !BoltWeapon()->_boltMagazine;
}

BoltAction::Motion Man::BoltNow(const WeaponType* weapon) const
{
    if (!weapon || weapon != BoltWeapon() || _isDead)
    {
        return {};
    }
    if (BoltReloading() && _boltTime < 0)
    {
        return BoltAction::Reload(_gestureTime * BoltAction::ReloadTime);
    }
    return _boltWeapon == _currentWeapon ? BoltAction::AfterShot(_boltTime) : BoltAction::Motion();
}

// The bolt worked after a shot. While there are rounds the time is told from the
// rifle's being ready again (its sound is, too, and a slower man's); then the
// case out as the bolt comes all the way back, of a reload's too.
void Man::SimulateBolt(float deltaT)
{
    const WeaponType* weapon = BoltWeapon();
    if (_isDead || !weapon || (_boltWeapon != _currentWeapon && !BoltReloading()))
    {
        _boltTime = -1;
        _boltCase = false;
        return;
    }
    if (_boltTime >= 0)
    {
        const Magazine* magazine = GetMagazineSlot(_currentWeapon)._magazine;
        const bool loaded = magazine && magazine->_ammo > 0;
        const float was = _boltTime;
        _boltTime = loaded && magazine->_reload > 0 ? std::max(_boltTime, BoltAction::Cycle - magazine->_reload)
                                                    : _boltTime + deltaT;
        // (heard as it moves, whatever rounds are left: BoltHeard keeps the
        // engine's reloadSound quiet)
        if (BoltHeard(_currentWeapon))
        {
            if (was < BoltAction::OpenSound && _boltTime >= BoltAction::OpenSound)
            {
                PlayBoltSound(weapon->_boltOpenSound);
            }
            if (was < BoltAction::ShotCloseSound && _boltTime >= BoltAction::ShotCloseSound)
            {
                PlayBoltSound(weapon->_boltCloseSound);
            }
        }
        if (_boltTime >= BoltAction::Cycle)
        {
            _boltTime = -1;
        }
    }
    if (_boltCase && BoltNow(weapon).back > 0.97f)
    {
        _boltCase = false;
        if (const WeaponModeType* mode = GetWeaponMode(_currentWeapon); mode && mode->_ammo)
        {
            ThrowCartridge(_currentWeapon, mode->_ammo);
        }
    }
}

const WeaponType* Man::PumpWeapon() const
{
    if (_currentWeapon < 0 || _currentWeapon >= NMagazineSlots() || Type()->_priWeaponIndex < 0)
    {
        return nullptr;
    }
    const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
    return slot._muzzle && slot._muzzle->_pumpAction && slot._weapon && slot._weapon->_model && slot._weapon->HasPump()
               ? slot._weapon.GetRef()
               : nullptr;
}

// The pump worked after a shot and after a reload; no shot until it is (the
// magazine's `_reload` kept up). Left while another muzzle is chosen, it is still
// to be done when this one is again.
void Man::SimulatePump(float deltaT)
{
    const WeaponType* weapon = _isDead ? nullptr : PumpWeapon();
    _pumpHold = std::clamp(_pumpHold + (weapon ? deltaT : -deltaT) / PumpAction::Take, 0.0f, 1.0f);
    if (!weapon)
    {
        _pumpTime = -1;
        return;
    }
    const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
    if (_pumpDue != slot._muzzle.GetRef())
    {
        _pumpTime = -1;
        _pumpCase = false;
        return;
    }
    Magazine* magazine = slot._magazine;
    const bool loaded = magazine && magazine->_ammo > 0;
    if (ActiveGesture() || _pumpHold < 1 || _pumpTime < 0)
    {
        _pumpTime = ActiveGesture() || _pumpHold < 1 ? -1.0f : 0.0f;
        if (loaded)
        {
            saturateMax(magazine->_reload, PumpAction::Cycle);
        }
        return;
    }
    const float was = _pumpTime;
    _pumpTime = PumpAction::Next(was, deltaT, loaded ? magazine->_reload : 0);
    const auto passed = [&](float at) { return was < at && _pumpTime >= at; };
    if (passed(PumpAction::BackSound))
    {
        PlayBoltSound(slot._muzzle->_pumpBackSound);
    }
    if (passed(PumpAction::ForwardSound))
    {
        PlayBoltSound(slot._muzzle->_pumpForwardSound);
    }
    if (passed(PumpAction::Drawn) && _pumpCase)
    {
        _pumpCase = false;
        if (const WeaponModeType* mode = GetWeaponMode(_currentWeapon); mode && mode->_ammo)
        {
            ThrowCartridge(_currentWeapon, mode->_ammo);
        }
    }
    if (_pumpTime >= PumpAction::Cycle)
    {
        _pumpTime = -1;
        _pumpDue = nullptr;
    }
}

// The left hand round the pump, wherever the animation has it at the fore-end.
float Man::LeftArmPump(Matrix4Array& matrix) const
{
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    const LeftArmRig& arm = Type()->_moveType->GetLeftArm();
    if (weapon->_boltHandleBack.SquareSize() < 0.5f || !arm.valid || !IsPrimaryWeaponInMove() ||
        matrix.Size() <= std::max({arm.bicep, arm.forearm, arm.hand, arm.gun}))
    {
        return 0;
    }
    const Matrix4 on = matrix[arm.gun] * WeaponOnGun(weapon);
    const Vector3 at = on.InverseGeneral().FastTransform(matrix[arm.hand].FastTransform(arm.wrist));
    const float weight = MagazineGripping::ShortFront::Weight(at, weapon->_boltHandleBack) * SmoothStep(0, 1, _pumpHold);
    if (weight <= 0.001f)
    {
        return 0;
    }
    const Vector3 spot = on.FastTransform(
        weapon->_pump + weapon->_boltHandleBack * (PumpAction::Travel * PumpAction::Back(_pumpTime)));
    Matrix4 hand = PumpAction::Hand(matrix[arm.hand], arm.wrist, spot, weapon->_pumpHalf);
    ShoulderAhead(arm, matrix, hand.FastTransform(arm.wrist), weight, PumpAction::ShoulderAhead);
    hand = EasedHand(arm, matrix, weapon, hand, 0);
    ReachLeftArm(arm, matrix, hand, weight);
    return weight;
}

void Man::RightArmBolt(Matrix4Array& matrix) const
{
    const WeaponType* weapon = BoltWeapon();
    const LeftArmRig& arm = Type()->_moveType->GetRightArm();
    const BoltAction::Motion now = BoltNow(weapon);
    if (now.knob + now.load + now.pouch <= 0 || !arm.valid || Type()->_priWeaponIndex < 0 ||
        matrix.Size() <= std::max({arm.bicep, arm.forearm, arm.hand, arm.gun}))
    {
        return;
    }
    const Matrix4 on = matrix[arm.gun] * WeaponOnGun(weapon);
    const Matrix4 rest = on.InverseGeneral() * matrix[arm.hand];
    const bool prone = BoltReloading() && _gestureStance == 2;
    ReachLeftArm(arm, matrix,
                 on * BoltAction::Hand(rest, {weapon->_boltAxis, weapon->_boltKnob, weapon->_boltHandleBack, weapon->_boltLift},
                                       now, prone),
                 1, prone ? 0 : now.pouch * (2 - now.pouch) * 0.85f + now.load * 0.5f);
}

float Man::BoltHandlePulled(const WeaponType* weapon) const
{
    if (BeltWeapon() == weapon)
    {
        return _beltHk      ? 0.0f
               : _beltRight ? BeltRight::Pulled(_beltRight, BeltTime())
                            : BeltReload::Pulled(_beltOpen, BeltTime());
    }
    if (weapon->_hasBoltHandle && ClearingStoppage())
    {
        return ClearPulled(weapon);
    }
    if (_boltCatchTime <= 0 || !weapon->_hasBoltHandle || _currentWeapon < 0 || _currentWeapon >= NMagazineSlots() ||
        GetMagazineSlot(_currentWeapon)._weapon != weapon ||
        (_gestureAction != GestureMagFlip && _gestureAction != ManActReloadMagazine))
    {
        return 0;
    }
    return weapon->_boltHandleOver ? MagazineGripping::OverTop::Pulled(_boltCatchTime, weapon->_opticFitted, weapon->_boltHandleTravel)
                                   : MagazineGripping::BoltHandle::Pulled(_boltCatchTime, weapon->_boltHandleTravel);
}

float Man::BoltHandleHeld(const WeaponType* weapon) const
{
    if (!weapon->_boltStaysBack || weapon->_muzzles.Size() == 0)
    {
        return 0;
    }
    if (_boltCatchTime >= 0 && _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() &&
        GetMagazineSlot(_currentWeapon)._weapon == weapon &&
        (_gestureAction == GestureMagFlip || _gestureAction == ManActReloadMagazine))
    {
        return MagazineGripping::BoltHandle::Held(_boltCatchTime, weapon->_boltHandleTravel);
    }
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = GetMagazineSlot(i);
        if (slot._weapon == weapon && slot._muzzle == weapon->_muzzles[0])
        {
            const Magazine* magazine = slot._magazine;
            return !magazine || (magazine->_ammo <= 0 && !magazine->_uncycled) ? weapon->_boltHandleTravel : 0.0f;
        }
    }
    return 0;
}

float Man::BoltHandleCycled(const WeaponType* weapon, float sinceShot) const
{
    return weapon->HandleReciprocates() ? CycledByShot(weapon, sinceShot, weapon->_boltHandleTravel) : 0.0f;
}

float Man::BoltAloneBack(const WeaponType* weapon, float sinceShot) const
{
    if (!weapon->_boltAlone || weapon->_muzzles.Size() == 0)
    {
        return 0;
    }
    const float travel = weapon->_boltAloneTravel;
    // (pulled back by its charging handle)
    if (const float pulled = std::min(ClearPulled(weapon), travel); pulled > 0 && !BoltHeldBack(_currentWeapon))
    {
        return pulled;
    }
    if (_boltCatchTime >= 0 && _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() &&
        GetMagazineSlot(_currentWeapon)._weapon == weapon &&
        (_gestureAction == GestureMagFlip || _gestureAction == ManActReloadMagazine))
    {
        using namespace MagazineGripping;
        return RifleAction::LetGo(_boltCatchTime, BoltCatch::Slap, BoltHandle::Home, travel);
    }
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = GetMagazineSlot(i);
        if (slot._weapon == weapon && slot._muzzle == weapon->_muzzles[0])
        {
            // (fired empty: as the last shot sent it back, it stays)
            if (slot._magazine && slot._magazine->_ammo <= 0 && !slot._magazine->_uncycled)
            {
                return sinceShot >= 0 && sinceShot < MagazineGripping::BoltHandle::ShotBack
                           ? CycledByShot(weapon, sinceShot, travel)
                           : travel;
            }
            break;
        }
    }
    return CycledByShot(weapon, sinceShot, travel);
}

void Man::SimulateDustCover(float deltaT)
{
    if (!_dustCoverWeapon)
    {
        return;
    }
    // (another weapon chosen: shut as he put it away)
    if (_currentWeapon >= 0 && _currentWeapon < NMagazineSlots() && GetMagazineSlot(_currentWeapon)._weapon != _dustCoverWeapon)
    {
        _dustCoverWeapon = nullptr;
        _dustCover = 0;
        return;
    }
    _dustCover = std::min(_dustCover + deltaT / RifleAction::CoverThrown, 1.0f);
}

float Man::CycledByShot(const WeaponType* weapon, float sinceShot, float travel) const
{
    if (sinceShot < 0 || sinceShot >= MagazineGripping::BoltHandle::ShotMost)
    {
        return 0;
    }
    float interval = 0.1f;
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = GetMagazineSlot(i);
        if (slot._weapon != weapon || slot._muzzle != weapon->_muzzles[0])
        {
            continue;
        }
        if (slot._magazine && slot._magazine->_uncycled)
        {
            return 0; // (too little gas to move it)
        }
        if (const WeaponModeType* mode = GetWeaponMode(i))
        {
            interval = std::min(interval, mode->_reloadTime);
        }
    }
    return MagazineGripping::BoltHandle::Cycled(sinceShot, interval, travel);
}

float Man::SlideHeld(const WeaponType* weapon) const
{
    if (!weapon || !weapon->_hasSlide || weapon->_muzzles.Size() == 0)
    {
        return 0;
    }
    if (_gestureAction == GestureHandGunReload && _gestureContext && _gestureContext->function == MFReload &&
        _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() && GetMagazineSlot(_currentWeapon)._weapon == weapon)
    {
        return _slideOpen
                   ? PistolAction::Released(_gestureTime - PistolReload::Of[std::clamp(_gestureStance, 0, 2)].slide)
                   : 0.0f;
    }
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = GetMagazineSlot(i);
        if (slot._weapon == weapon && slot._muzzle == weapon->_muzzles[0])
        {
            const Magazine* magazine = slot._magazine;
            return !magazine || (magazine->_ammo <= 0 && !magazine->_uncycled) ? 1.0f : 0.0f;
        }
    }
    return 0;
}

const WeaponType* Man::PistolReloaded() const
{
    if (_gestureAction != GestureHandGunReload || !_gestureContext || _gestureContext->function != MFReload ||
        _currentWeapon < 0 || _currentWeapon >= NMagazineSlots() || Type()->_handGunIndex < 0)
    {
        return nullptr;
    }
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    return weapon && weapon->_model && (weapon->_weaponType & MaskSlotHandGun) && weapon->_hasSlide &&
                   weapon->HasMagazinePart()
               ? weapon
               : nullptr;
}

// The magazine goes with the left hand of the reload's own animation, from where
// it is in the pistol as that hand has it (`out`) and puts the next one in (`in`).
void Man::CarryPistolMagazine(AnimationRT* anim) const
{
    _pistolMagazine = MIdentity;
    const WeaponType* weapon = PistolReloaded();
    const int left = Type()->_moveType->GetLeftArm().hand, right = Type()->_moveType->GetRightArm().hand;
    if (!weapon || !anim || left < 0 || right < 0)
    {
        return;
    }
    const int stance = std::clamp(_gestureStance, 0, 2);
    const PistolReload::Times& at = PistolReload::Of[stance];
    const PistolAction::Pouch& pouch = PistolAction::AtPouch[stance];
    const bool old = _gestureTime < (pouch.from + pouch.to) / 2;
    const float seated = old ? at.out : at.in, off = old ? _gestureTime - seated : seated - _gestureTime;
    if (off <= 0)
    {
        return;
    }
    // (the pistol is in the right hand: the left one as that has it)
    const auto hand = [&](float t, Matrix4& to)
    {
        MATRIX_4_ARRAY(pose, 128);
        anim->PrepareMatrices(pose, std::clamp(t, 0.0f, 0.999f), 1);
        if (pose.Size() <= std::max(left, right))
        {
            return false;
        }
        to = pose[right].InverseGeneral() * pose[left];
        return true;
    };
    Matrix4 now, then;
    if (!hand(_gestureTime, now) || !hand(seated, then))
    {
        return;
    }
    const ProxyObject& proxy = _shape->MemoryLevel()->Proxy(Type()->_handGunIndex);
    Matrix4 on = proxy.obj->Transform();
    on.SetPosition(on.FastTransform(proxy.obj->GetShape()->BoundingCenter()));
    if (weapon->_model->Remarks() & REM_REVERSED)
    {
        on = on * Matrix4(MScale, -1, +1, -1);
    }
    on = on * HandForward(weapon->_model);
    _pistolMagazine =
        PistolAction::Magazine(on.InverseGeneral() * now * then.InverseGeneral() * on, weapon->_magazineWay, off);
}

float Man::SelectorAngle(const WeaponType* weapon) const
{
    return weapon == _selectorWeapon ? _selectorAngle : weapon->_selectorAngles[PistolAction::Safe];
}

void Man::SimulateSelector(float deltaT)
{
    const WeaponType* weapon = nullptr;
    const MuzzleType* muzzle = nullptr;
    if (_currentWeapon >= 0 && _currentWeapon < NMagazineSlots())
    {
        weapon = GetMagazineSlot(_currentWeapon)._weapon;
        muzzle = GetMagazineSlot(_currentWeapon)._muzzle;
    }
    if (!weapon || !weapon->_model || weapon->_muzzles.Size() == 0)
    {
        _selectorWeapon = nullptr;
        return;
    }
    if (_selectorTime >= 0)
    {
        _selectorTime = _selectorTime > 1 ? -1 : _selectorTime + deltaT;
    }
    // (its launcher chosen: the rifle's stays as it was)
    const bool rifle = muzzle == weapon->_muzzles[0];
    const bool taken = _selectorWeapon != weapon;
    const bool safe = weapon->_hasSelector && WeaponLowered();
    const bool turned = !taken && ((rifle && _selectorMode >= 0 && _selectorMode != _currentWeapon) ||
                                   safe != _selectorSafe);
    _selectorWeapon = weapon;
    _selectorSafe = safe;
    if (taken)
    {
        _selectorMode = -1;
        _selectorTime = -1;
    }
    if (rifle)
    {
        _selectorMode = _currentWeapon;
    }
    // (heard and felt by the one whose finger it is, not every soldier's AI)
    if (turned && GWorld->PlayerOn() == this && !_isDead)
    {
        _selectorTime = 0;
        PlayBoltSound(weapon->_selectorSound);
    }
    if (!weapon->_hasSelector)
    {
        return;
    }
    const WeaponModeType* mode = _selectorMode >= 0 && _selectorMode < NMagazineSlots() ? GetWeaponMode(_selectorMode) : nullptr;
    const int place = safe                                          ? PistolAction::Safe
                      : mode && (mode->_autoFire || mode->_mult > 1) ? PistolAction::Auto
                                                                     : PistolAction::Single;
    const float to = weapon->_selectorAngles[place];
    _selectorAngle = taken ? to : PistolAction::Toward(_selectorAngle, to, PistolAction::SelectorSpeed * deltaT);
}

bool Man::ReloadInParts(int weapon) const
{
    if (weapon < 0 || weapon != _currentWeapon || weapon >= NMagazineSlots())
    {
        return false;
    }
    const MagazineSlot& slot = GetMagazineSlot(weapon);
    if (!slot._weapon || !slot._muzzle || slot._muzzle->_magInSound.name.GetLength() == 0 ||
        slot._weapon->LoadSequence())
    {
        return false;
    }
    // (just over: the time a bolt or a handle still takes after it is no reload)
    constexpr float JustOver = 2.0f;
    if (_gestureAction < 0 && std::fabs(Glob.time.toFloat() - _reloadHeard) < JustOver)
    {
        return true;
    }
    // (a double magazine turned over: the time it is given can outlast the gesture a little)
    return _gestureAction == GestureMagFlip ||
           (_gestureAction < 0 && _doubleMagFlipped && slot._magazine && slot._magazine->_reloadMagazine > 0 &&
            slot._magazine->_reloadMagazine < 0.5f) ||
           ((_gestureAction == ManActReloadMagazine || _gestureAction == GestureHandGunReload) && _gestureContext &&
            _gestureContext->function == MFReload);
}

ReloadPace::Pace Man::GesturePace() const
{
    using namespace ReloadPace;
    if (!_gestureContext || _gestureContext->function != MFReload || _currentWeapon < 0 ||
        _currentWeapon >= NMagazineSlots())
    {
        return {};
    }
    const int stance = std::clamp(_gestureStance, 0, 2);
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    if (_gestureAction == GestureHandGunReload)
    {
        const PistolReload::Times& at = PistolReload::Of[stance];
        return {at.slide, at.back, PistolHome, PistolRest};
    }
    // (a rocket's or a missile's is longer than his own animation: as it is)
    if (_gestureAction != ManActReloadMagazine || !weapon || weapon->LoadSequence() || BeltWeapon() || BoltReloading())
    {
        return {};
    }
    if (LauncherHandled())
    {
        const LauncherReload::Times& at = LauncherReload::Of[stance];
        return {at.shut, at.done, LauncherHome, Rest};
    }
    const MagReload::Times& at = MagReload::Of[stance];
    return {at.in, at.back, Home[stance], Rest};
}

float Man::GestureLeft(const GestureInfo& gesture) const
{
    const float speed = gesture.Speed(_gestureStance);
    if (speed <= 0)
    {
        return 1;
    }
    if (BoltReloading())
    {
        return (1 - _gestureTime) * BoltAction::ReloadTime;
    }
    const ReloadPace::Pace pace = GesturePace();
    float left = ReloadPace::Between(pace, speed, _gestureTime, 1);
    // (the bolt still to be racked by its handle: the end waits for it)
    if (_gestureAction == ManActReloadMagazine && _boltCatchTime >= 0 && _currentWeapon >= 0 &&
        _currentWeapon < NMagazineSlots())
    {
        const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
        if (weapon && weapon->_hasBoltHandle && !weapon->_boltHandleOver)
        {
            const float back = MagReload::Of[std::clamp(_gestureStance, 0, 2)].back;
            left = std::max(left, ReloadPace::Between(pace, speed, _gestureTime, back) +
                                      MagazineGripping::BoltHandle::Time - _boltCatchTime);
        }
    }
    return left;
}

void Man::SimulateMagazineSounds(float was, float speed)
{
    if (!ReloadInParts(_currentWeapon) || _gestureAction < 0)
    {
        return;
    }
    _reloadHeard = Glob.time.toFloat();
    const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
    const MuzzleType* muzzle = slot._muzzle;
    const int stance = std::clamp(_gestureStance, 0, 2);
    // (how far into each recording the click is that goes with the movement, seconds)
    constexpr float OutClick = 0.08f, InClick = 0.24f;
    const auto at = [&](float when, float click, const SoundPars& sound)
    {
        const float start = std::max(when - click * speed, 0.001f);
        if (was < start && _gestureTime >= start)
        {
            PlayBoltSound(sound);
        }
    };
    if (_gestureAction == GestureMagFlip)
    {
        at(MagFlip::Reach, 0, muzzle->_magOutSound);
        at(slot._weapon->DoubleMagazineMove().turns ? MagFlip::TurnIn : MagFlip::In, InClick, muzzle->_magInSound);
    }
    else if (_gestureAction == GestureHandGunReload)
    {
        const PistolReload::Times& when = PistolReload::Of[stance];
        at(when.out, OutClick, muzzle->_magOutSound);
        at(when.in, InClick, muzzle->_magInSound);
        if (!slot._magazine || slot._magazine->_ammo <= 0)
        {
            at(when.slide, 0.03f, slot._weapon->_boltCatchSound);
        }
    }
    else if (LauncherHandled())
    {
        const LauncherReload::Times& when = LauncherReload::Of[stance];
        at(when.grip, 0, muzzle->_magOutSound);
        at(when.in, 0.03f, muzzle->_magInSound);
    }
    else
    {
        const MagReload::Times& when = MagReload::Of[stance];
        at(when.grab, OutClick, muzzle->_magOutSound);
        at(when.in, InClick, muzzle->_magInSound);
    }
}

float Man::LeftArmShortFront(Matrix4Array& matrix) const
{
    if (_currentWeapon < 0 || _currentWeapon >= NMagazineSlots() || Type()->_priWeaponIndex < 0)
    {
        return 0;
    }
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    const LeftArmRig& arm = Type()->_moveType->GetLeftArm();
    if (weapon && weapon->_model && _pumpHold > 0 && weapon->HasPump())
    {
        return LeftArmPump(matrix);
    }
    const bool covered = weapon && weapon->_model && weapon->HasFeedCover();
    const bool fromRight = covered && weapon->_beltPlace.fromRight;
    const bool belt = covered && (weapon->_beltPlace.BoxAtSide() || fromRight);
    const bool onStock = _stockHold > 0 && weapon && weapon->_model && weapon->HeldStock().found;
    const bool foregrip = weapon && weapon->_model && weapon->HasForegrip();
    if (foregrip && !onStock)
    {
        return LeftArmForegrip(matrix);
    }
    if (weapon && weapon->_model && !belt && !onStock && !weapon->IsMachineGun() && weapon->_leftHandBack <= 0 &&
        weapon->_leftHandDrop <= 0)
    {
        LeftArmPalmRest(matrix);
        return 0;
    }
    if (!weapon || !weapon->_model || (weapon->_leftHandBack <= 0 && weapon->_leftHandDrop <= 0 && !belt && !onStock) || weapon->_boltHandleBack.SquareSize() < 0.5f ||
        !arm.valid || !IsPrimaryWeaponInMove() ||
        matrix.Size() <= std::max({arm.bicep, arm.forearm, arm.hand, arm.gun}))
    {
        return 0;
    }
    const Matrix4 on = matrix[arm.gun] * WeaponOnGun(weapon);
    const Vector3 wrist = on.InverseGeneral().FastTransform(matrix[arm.hand].FastTransform(arm.wrist));
    const float weight = MagazineGripping::ShortFront::Weight(wrist, weapon->_boltHandleBack);
    if (weight <= 0.001f)
    {
        return 0;
    }
    // (its place while the gun stands on its bipod: from there back under the stock)
    const float stock = onStock ? SmoothStep(0, 1, _stockHold) : 0;
    const float onForegrip = foregrip ? LeftArmForegrip(matrix) * (1 - stock) : 0;
    const Vector3& back = weapon->_boltHandleBack;
    const BeltReload::Place& at = weapon->_beltPlace;
    const Matrix4 toGun = on.InverseGeneral(), held = toGun * matrix[arm.hand];
    Matrix4 hand = held;
    if (fromRight)
    {
        hand = WeaponHold::UnderBox(at, held, arm.wrist);
    }
    else if (!foregrip && (belt || weapon->_leftHandBack > 0 || weapon->_leftHandDrop > 0))
    {
        hand.SetPosition(hand.Position() + (belt ? MagazineGripping::BeltFront::Aside(back) : back * weapon->_leftHandBack - VUp * weapon->_leftHandDrop));
    }
    const Vector3 left = VUp.CrossProduct(back);
    if (stock > 0)
    {
        const WeaponHold::Stock& held_ = weapon->HeldStock();
        Matrix4 under = WeaponHold::UnderStock(held_.under, back, held, arm.wrist);
        // (round a grip there, the LSW's: as round a foregrip)
        if (held_.grip)
        {
            using namespace MagazineGripping;
            const Vector3 above = on.Rotate(VUp).Normalized(), ahead = -on.Rotate(back).Normalized();
            const Vector3 right = on.Rotate(back.CrossProduct(VUp)).Normalized();
            const Wrist::Arm now{matrix[arm.bicep].FastTransform(arm.shoulder), matrix[arm.bicep].FastTransform(arm.elbow),
                                 arm.shoulder.Distance(arm.elbow), arm.elbow.Distance(arm.wrist)};
            under = toGun * Foregrip::Hand(matrix[arm.hand], arm.wrist, now, on.FastTransform(held_.under),
                                           Foregrip::Axis(above, ahead, 0), Foregrip::Axis(ahead, -above, 0), right);
        }
        hand = BeltReload::Between(hand, under, arm.wrist, stock, left * 0.06f - VUp * 0.03f);
    }
    // (and ahead of its box while the other hand changes that)
    const float changing = fromRight && _beltRight && BeltWeapon() == weapon ? BeltRight::Held(_beltRight, BeltTime()) : 0;
    if (changing > 0)
    {
        Matrix4 ahead = held;
        ahead.SetPosition(ahead.Position() + BeltRight::LeftMoved(at, wrist, 1));
        hand = BeltReload::Between(hand, ahead, arm.wrist, changing, left * 0.05f - VUp * 0.02f);
        ShoulderAhead(arm, matrix, on.FastTransform(hand.FastTransform(arm.wrist)), changing);
    }
    // (prone his elbow on the ground, under his shoulder; as the animation had it,
    // for a hand out at the fore-end, it stuck up and out ahead of him)
    const float hang = IsDown() ? stock : 0;
    ReachLeftArm(arm, matrix, stock > 0 ? EasedHand(arm, matrix, weapon, on * hand, hang, WeaponHold::ProneOut) : on * hand,
                 weight, 0, hang, WeaponHold::ProneOut);
    return onForegrip;
}

void Man::LeftArmPalmRest(Matrix4Array& matrix) const
{
    using namespace MagazineGripping;
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    const LeftArmRig& arm = Type()->_moveType->GetLeftArm();
    if (weapon->_boltHandleBack.SquareSize() < 0.5f || !arm.valid || !IsPrimaryWeaponInMove() ||
        matrix.Size() <= std::max({arm.bicep, arm.forearm, arm.hand, arm.gun}))
    {
        return;
    }
    const Matrix4 on = matrix[arm.gun] * WeaponOnGun(weapon);
    const Matrix4 toGun = on.InverseGeneral();
    // (wherever the animation has his hand on the fore-end, held: only near the short rifles'
    // rest while a reload or the like moves it; 12-25 evening, it was that alone, and the
    // longer rifles' hands, further forward, never moved for a launcher)
    const float weight = ActiveGesture() ? ShortFront::Weight(toGun.FastTransform(matrix[arm.hand].FastTransform(arm.wrist)),
                                                              weapon->_boltHandleBack)
                                         : 1.0f;
    if (weight <= 0.001f)
    {
        return;
    }
    // (12-26: the palm up to the underside of the fore-end over it, or of the launcher under
    // it, as each rifle is made and fitted: PalmRest)
    const bool launcher = weapon->HasUnderLauncher();
    Matrix4 held = toGun * matrix[arm.hand];
    weapon->FindPalmRest();
    const float out = arm.wrist.X() < 0 ? -1.0f : 1.0f;
    const Vector3 wrist = held.FastTransform(arm.wrist);
    const Vector3 palm = wrist + held.DirectionAside() * (out * PalmRest::PalmAlong) - held.DirectionUp() * PalmRest::PalmOut;
    const float along = palm.DotProduct(weapon->_boltHandleBack);
    const float bare = weapon->_palmBare.At(along), fitted = weapon->_palmFitted.At(along);
    const float lift = PalmRest::Lift(palm.Y(), bare, fitted);
    held.SetPosition(held.Position() + VUp * lift);
    // (a glove modelled open, its palm lower and out to the side)
    if (Type()->GlovedLeft())
    {
        held.SetPosition(held.Position() + PalmRest::GloveMove(palm, weapon->_boltHandleBack, weapon->_palmSide));
    }
    held.SetPosition(held.Position() - VUp * ((Type()->BareOpen(false) ? PalmRest::BareLower : 0.0f) +
                                              (launcher ? PalmRest::LauncherLower : 0.0f) + weapon->_palmLower) -
                    weapon->_boltHandleBack.CrossProduct(VUp) * weapon->_palmOut);
    if (static bool log = getenv("GR_HAND_LOG") != nullptr; log)
    {
        static std::string last;
        char line[256];
        snprintf(line, sizeof(line), "palm rest %s: wrist %.3f %.3f %.3f palm %.3f %.3f %.3f under %.3f fitted %.3f lift %.3f",
                 (const char*)weapon->GetName(), wrist.X(), wrist.Y(), wrist.Z(), palm.X(), palm.Y(), palm.Z(),
                 bare == PalmRest::None ? 9.0f : bare, fitted == PalmRest::None ? 9.0f : fitted, lift);
        if (std::string(line).substr(0, 60) != last.substr(0, 60))
        {
            last = line;
            LOG_INFO(Graphics, "{}", line);
            const Vector3 a = held.DirectionAside(), u = held.DirectionUp(), d = held.Direction(), p = held.Position();
            LOG_INFO(Graphics, "palm held aside {:.4f} {:.4f} {:.4f} up {:.4f} {:.4f} {:.4f} dir {:.4f} {:.4f} {:.4f} pos {:.4f} {:.4f} {:.4f}",
                     a.X(), a.Y(), a.Z(), u.X(), u.Y(), u.Z(), d.X(), d.Y(), d.Z(), p.X(), p.Y(), p.Z());
        }
    }
    Matrix4 hand = on * held;
    if (launcher && _launcherHold > 0)
    {
        const Vector3 above = on.Rotate(VUp).Normalized(), ahead = -on.Rotate(weapon->_boltHandleBack).Normalized();
        const Vector3 right = on.Rotate(weapon->_boltHandleBack.CrossProduct(VUp)).Normalized();
        Matrix4 trigger = hand;
        bool found = false;
        // (the GP-25's from its model: it has no "gl_grip", and the hand went to the magazine, 12-26)
        if (weapon->_model->MemoryPointExists("gl_grip") || weapon->HasMuzzleLoader())
        {
            const Wrist::Arm now{matrix[arm.bicep].FastTransform(arm.shoulder), matrix[arm.bicep].FastTransform(arm.elbow),
                                 arm.shoulder.Distance(arm.elbow), arm.elbow.Distance(arm.wrist)};
            const Vector3 grip = weapon->_model->MemoryPointExists("gl_grip") ? Vector3(weapon->_model->MemoryPoint("gl_grip"))
                                                                              : weapon->_launchGrip;
            trigger = Foregrip::Hand(matrix[arm.hand], arm.wrist, now, on.FastTransform(grip),
                                     Foregrip::Axis(above, ahead, 0), Foregrip::Axis(ahead, -above, 0), right);
            found = true;
        }
        else
        {
            const WeaponType::MagazineHold& hold = weapon->HoldOfMagazine(false, LoadedMagazineName(weapon));
            if (hold.spot.SquareSize() > 1e-6f)
            {
                // (high on it, the forefinger forward to the trigger just ahead of it)
                trigger = EasedHand(arm, matrix, weapon,
                                    matrix[arm.gun] * MagazineGrip(arm, weapon, hold, Vector3(0, 0.03f, 0)));
                found = true;
            }
        }
        if (found)
        {
            const float by = SmoothStep(0, 1, _launcherHold);
            hand = BeltReload::Between(hand, trigger, arm.wrist, by, -right * 0.04f - above * 0.02f);
            ShoulderAhead(arm, matrix, hand.FastTransform(arm.wrist), weight * by);
        }
    }
    ReachLeftArm(arm, matrix, hand, weight);
    if (static bool log = getenv("GR_HAND_LOG") != nullptr; log)
    {
        static int n = 0;
        if (++n % 200 == 1)
        {
            for (int b : {arm.bicep, arm.forearm, arm.hand})
            {
                const Matrix4 m = toGun * matrix[b];
                const Vector3 a = m.DirectionAside(), u = m.DirectionUp(), d = m.Direction(), p = m.Position();
                LOG_INFO(Graphics, "palm bone {} aside {:.4f} {:.4f} {:.4f} up {:.4f} {:.4f} {:.4f} dir {:.4f} {:.4f} {:.4f} pos {:.4f} {:.4f} {:.4f}",
                         b, a.X(), a.Y(), a.Z(), u.X(), u.Y(), u.Z(), d.X(), d.Y(), d.Z(), p.X(), p.Y(), p.Z());
            }
        }
    }
}

// The shoulder forward, the whole arm with it, for a wrist to be where the arm
// would be straight or short of it.
void Man::ShoulderAhead(const LeftArmRig& arm, Matrix4Array& matrix, const Vector3& wrist, float weight,
                        float most) const
{
    const Vector3 ahead =
        MagazineGripping::Foregrip::Shoulder(
            {matrix[arm.bicep].FastTransform(arm.shoulder), matrix[arm.bicep].FastTransform(arm.elbow),
             arm.shoulder.Distance(arm.elbow), arm.elbow.Distance(arm.wrist)},
            wrist, most) *
        weight;
    matrix[arm.bicep].SetPosition(matrix[arm.bicep].Position() + ahead);
    matrix[arm.forearm].SetPosition(matrix[arm.forearm].Position() + ahead);
}

// The left hand round the foregrip wherever the animation has it at the
// fore-end; off to the magazine, the pouch or the vest it goes as animated.
float Man::LeftArmForegrip(Matrix4Array& matrix) const
{
    using namespace MagazineGripping;
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    const LeftArmRig& arm = Type()->_moveType->GetLeftArm();
    if (weapon->_boltHandleBack.SquareSize() < 0.5f || !arm.valid || !IsPrimaryWeaponInMove() ||
        matrix.Size() <= std::max({arm.bicep, arm.forearm, arm.hand, arm.gun}))
    {
        return 0;
    }
    const Matrix4 on = matrix[arm.gun] * WeaponOnGun(weapon);
    const Vector3 at = on.InverseGeneral().FastTransform(matrix[arm.hand].FastTransform(arm.wrist));
    const float weight = ShortFront::Weight(at, weapon->_boltHandleBack);
    if (weight <= 0.001f)
    {
        return 0;
    }
    // (along a slanted one: its top ahead of its foot)
    const float lean = weapon->_foregripLean * (3.14159265f / 180);
    const Vector3 above = on.Rotate(VUp).Normalized(), ahead = -on.Rotate(weapon->_boltHandleBack).Normalized();
    const Vector3 spot = on.FastTransform(weapon->_foregrip), up = Foregrip::Axis(above, ahead, lean),
                  front = Foregrip::Axis(ahead, -above, lean),
                  right = on.Rotate(weapon->_boltHandleBack.CrossProduct(VUp)).Normalized();
    Wrist::Arm now{matrix[arm.bicep].FastTransform(arm.shoulder), matrix[arm.bicep].FastTransform(arm.elbow),
                   arm.shoulder.Distance(arm.elbow), arm.elbow.Distance(arm.wrist)};
    Matrix4 hand = Foregrip::Hand(matrix[arm.hand], arm.wrist, now, spot, up, front, right);
    ShoulderAhead(arm, matrix, hand.FastTransform(arm.wrist), weight);
    now.shoulder = matrix[arm.bicep].FastTransform(arm.shoulder);
    now.elbow = matrix[arm.bicep].FastTransform(arm.elbow);
    hand = Foregrip::Hand(matrix[arm.hand], arm.wrist, now, spot, up, front, right);
    ReachLeftArm(arm, matrix, hand, weight);
    return weight;
}

void Man::CantWeapon(Matrix4Array& matrix) const
{
    using namespace MagazineGripping;
    if (_boltCatchTime <= 0 || Type()->_priWeaponIndex < 0 || _currentWeapon < 0 ||
        _currentWeapon >= NMagazineSlots())
    {
        return;
    }
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    const LeftArmRig& arm = Type()->_moveType->GetRightArm();
    if (!weapon || !weapon->_model || !weapon->_boltHandleOver || !arm.valid ||
        matrix.Size() <= std::max({arm.bicep, arm.forearm, arm.hand, arm.gun}))
    {
        return;
    }
    // (the reload's clock stands while the hand is at the handle, then takes it home)
    const bool flip = _gestureAction == GestureMagFlip;
    const MagReload::Times& at = MagReload::Of[std::clamp(_gestureStance, 0, 2)];
    const float in = !flip ? at.in : weapon->DoubleMagazineMove().turns ? MagFlip::TurnIn : MagFlip::In;
    const OverTop::Times over = OverTop::TimesOf(weapon->_opticFitted);
    const float cant = SmoothStep(0, over.canted, _boltCatchTime) *
                       (1 - SmoothStep(in, flip ? MagFlip::Home : at.back, _gestureTime));
    if (cant <= 0.001f)
    {
        return;
    }
    // about his right wrist, which stays where it is: the hand turns with the weapon
    const Matrix4 on = matrix[arm.gun] * WeaponOnGun(weapon);
    const Matrix4 roll = OverTop::Roll(on.Rotate(weapon->_boltHandleBack), on.Rotate(VUp),
                                       matrix[arm.hand].FastTransform(arm.wrist), over.cant * cant);
    matrix[arm.gun] = roll * matrix[arm.gun];
    matrix[arm.hand] = roll * matrix[arm.hand];
}

void Man::RightArmRack(Matrix4Array& matrix) const
{
    if (_boltCatchTime <= 0 || _boltCatchTime >= MagazineGripping::BoltHandle::Time || Type()->_priWeaponIndex < 0 ||
        _currentWeapon < 0 || _currentWeapon >= NMagazineSlots())
    {
        return;
    }
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    const LeftArmRig& arm = Type()->_moveType->GetRightArm();
    if (!weapon || !weapon->_model || !weapon->_hasBoltHandle || weapon->_boltHandleOver || !arm.valid ||
        matrix.Size() <= std::max({arm.bicep, arm.forearm, arm.hand, arm.gun}))
    {
        return;
    }
    const Matrix4 on = matrix[arm.gun] * WeaponOnGun(weapon);
    const Matrix4 rest = on.InverseGeneral() * matrix[arm.hand];
    // (a bolt that stands back already: to the handle where it is, and a tug)
    const bool back = weapon->_boltStaysBack;
    const Vector3 tip = weapon->_boltHandleTip + weapon->_boltHandleBack * (back ? weapon->_boltHandleTravel : 0.0f);
    ReachLeftArm(arm, matrix,
                 on * MagazineGripping::BoltHandle::Hand(rest, tip, weapon->_boltHandleBack, _boltCatchTime,
                                                         back ? MagazineGripping::BoltHandle::Tug : weapon->_boltHandleTravel,
                                                         weapon->_boltHandleUpright ? 0.0f : 1.0f,
                                                         weapon->_boltHandleUpright ? 1.0f : 0.0f),
                 1);
}

const WeaponType* Man::MagazineHandled() const
{
    if (_gestureAction != ManActReloadMagazine || !_gestureContext || _gestureContext->function != MFReload ||
        _currentWeapon < 0 || _currentWeapon >= NMagazineSlots() || Type()->_priWeaponIndex < 0)
    {
        return nullptr;
    }
    // (the weapon's own magazine, one that is a part of its model)
    const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
    const WeaponType* weapon = slot._weapon;
    return weapon && weapon->_model && weapon->_muzzles.Size() > 0 && slot._muzzle == weapon->_muzzles[0] &&
                   !weapon->LoadSequence() && weapon->HasMagazinePart()
               ? weapon
               : nullptr;
}

// Over the reload's own animation, whose hand only comes near: the hand brought
// onto the magazine this weapon has, where it has it, as he takes the old one
// out and as he puts the new one in. Between the two it goes as animated, and
// the magazine with it.
void Man::LeftArmReload(Matrix4Array& matrix) const
{
    _magazineHeld = MIdentity;
    const WeaponType* weapon = MagazineHandled();
    const LeftArmRig& arm = Type()->_moveType->GetLeftArm();
    if (!weapon || !arm.valid || matrix.Size() <= std::max({arm.bicep, arm.forearm, arm.hand, arm.gun}))
    {
        return;
    }
    using namespace MagReload;
    const int stance = std::clamp(_gestureStance, 0, 2);
    const Times& at = Of[stance];
    const float t = _gestureTime;
    const float letGo = at.in + ReloadPace::LetGo[stance] * (at.back - at.in);
    const bool inGrip = weapon->_leftHandBack > 0;
    const float Straight = inGrip ? GripStraight : MagReload::Straight, Drop = inGrip ? GripDrop : MagReload::Drop;
    const bool old = t < (at.away + at.out) / 2;
    const float weight =
        old ? SmoothStep(at.grab - Lead, at.grab, t) * (1 - SmoothStep(at.grab + Straight, at.grab + Straight + Let, t))
            : SmoothStep(at.in - Straight - Lead, at.in - Straight, t) * (1 - SmoothStep(letGo, at.back, t));
    // (the new one in, the hand goes home from it all the way: GesturePace)
    const float out = old ? SmoothStep(at.grab, at.grab + Straight, t) : 1 - SmoothStep(at.in - Straight, at.in, t);
    // (a double magazine's second one in: from where that is)
    const WeaponType::MagazineHold& hold = weapon->HoldOfMagazine(old && _doubleMagFlipped, LoadedMagazineName(weapon));
    const Matrix4 gun = matrix[arm.gun];
    const Vector3 down(0, -Drop * out, 0);
    const Matrix4 eased =
        EasedHand(arm, matrix, weapon, gun * HandOnBoltCatch(arm, weapon, MagazineGrip(arm, weapon, hold, down)));
    if (weight > 0.001f)
    {
        ShoulderAhead(arm, matrix, eased.FastTransform(arm.wrist), weight);
        ReachLeftArm(arm, matrix, eased, weight);
    }
    if (t >= at.grab && t < at.in)
    {
        // (turned in the hand as the hand is about it)
        Matrix4 grip = gun.InverseGeneral() * eased;
        grip.SetPosition(grip.Position() - WeaponOnGun(weapon).Rotate(down));
        _magazineHeld = gun.InverseGeneral() * matrix[arm.hand] * grip.InverseGeneral();
    }
}

void Man::RaiseReload(Matrix4Array& matrix, const GestureInfo& gesture, float onForegrip) const
{
    const LeftArmRig& left = Type()->_moveType->GetLeftArm();
    const LeftArmRig& right = Type()->_moveType->GetRightArm();
    if (!_gestureContext || _gestureContext->function != MFReload || !left.valid || !right.valid ||
        Type()->_priWeaponIndex < 0 || Type()->_pilotPoint < 0 || _currentWeapon < 0 ||
        _currentWeapon >= NMagazineSlots() || !IsPrimaryWeaponInMove())
    {
        return;
    }
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    const int head = Type()->_moveType->GetSkeleton()->FindBone("hlava");
    const int barrel = Type()->_moveType->GetSkeleton()->FindBone("roura");
    if (!weapon || !weapon->_model || head < 0 || matrix.Size() <= std::max({left.bicep, left.forearm, left.hand, left.gun,
                                                                            right.bicep, right.forearm, right.hand, head}))
    {
        return;
    }
    using namespace ReloadHeight;
    const float by = SmoothStep(0, Rise, _gestureElapsed) * SmoothStep(0, Lower, GestureLeft(gesture));
    if (by <= 0.001f)
    {
        return;
    }
    // how it is held as the animation begins, on the hips as they are now
    MATRIX_4_ARRAY(first, 128);
    gesture.anim[_gestureStance]->PrepareMatrices(first, 0, 1);
    if (first.Size() <= std::max({left.gun, head, gesture.attach}))
    {
        return;
    }
    const Matrix4 rebase = matrix[gesture.attach] * first[gesture.attach].InverseGeneral();
    Shape* points = _shape->LevelOpaque(_shape->FindMemoryLevel());
    points->SaveOriginalPos();
    const Vector3 pilot = points->OrigPos(points->NamedSel(Type()->_pilotPoint)[0]);
    const Place aiming{rebase * first[left.gun], (rebase * first[head]).FastTransform(pilot)};
    const Matrix4 gun = matrix[left.gun];
    const bool inGrip = weapon->_leftHandBack > 0;
    // (a launcher's: drawn back under his arm after this, so not ahead)
    const bool prone = _gestureStance == 2;
    const float ahead = LauncherHandled() ? 0
                        : inGrip          ? (prone ? GripProneAhead : GripAhead)
                                          : (prone ? ProneAhead : Ahead);
    Matrix4 raised = Raised({gun, matrix[head].FastTransform(pilot)}, aiming, WeaponOnGun(weapon).Position(),
                            inGrip ? GripUp : Up, ahead, by);
    const Matrix4 toGun = gun.InverseGeneral();
    // the left hand with it while it is at the weapon, not at the pouches
    const Vector3 wrist = (toGun * matrix[left.hand]).FastTransform(left.wrist);
    const float goes = std::max(onForegrip, HandGoes(std::min(wrist.Distance(left.hold.FastTransform(left.wrist)),
                                                              wrist.Distance(left.rest.FastTransform(left.wrist)))));
    if (!LauncherHandled())
    {
        // (no further ahead than that arm reaches with its elbow bent)
        const Vector3 at = raised.FastTransform(wrist) * goes + gun.FastTransform(wrist) * (1 - goes);
        const Vector3 front = aiming.gun.FastTransform(WeaponOnGun(weapon).Position()) - aiming.eye;
        const float back = Back(at - matrix[left.bicep].FastTransform(left.shoulder), front,
                                left.shoulder.Distance(left.elbow) + left.elbow.Distance(left.wrist));
        raised.SetPosition(raised.Position() -
                           Vector3(front.X(), 0, front.Z()).Normalized() * (back * std::min(by * 3, 1.0f)));
    }
    const Matrix4 moved = raised * toGun;
    matrix[left.gun] = raised;
    if (barrel >= 0 && barrel < matrix.Size())
    {
        matrix[barrel] = moved * matrix[barrel];
    }
    ReachLeftArm(right, matrix, moved * matrix[right.hand], 1);
    if (goes > 0.001f)
    {
        ReachLeftArm(left, matrix, moved * matrix[left.hand], goes);
    }
}

bool Man::CanLowerWeapon() const
{
    return !_isDead && QIsManual() && !IsDown() && (IsPrimaryWeaponInMove() || IsHandGunInMove()) && !LauncherSelected() &&
           !BinocularSelected() && Type()->_moveType->GetLeftArm().valid && Type()->_moveType->GetRightArm().valid;
}

void Man::ToggleWeaponLowered()
{
    // (slung on his back: into his hands)
    if (GetActUpDegree() == ManPosStand)
    {
        PlayAction(IsHandGunSelected() ? ManActHandGunOn : ManActCombat);
        return;
    }
    _weaponLowered = !_weaponLowered && CanLowerWeapon();
}

void Man::SimulateLowering(float deltaT)
{
    // up again for his sights, prone, with another kind of weapon, or no longer the player
    if (_weaponLowered && (!CanLowerWeapon() || (GWorld->CameraOn() == this && GWorld->GetCameraTypeWanted() == CamGunner)))
    {
        _weaponLowered = false;
    }
    // (up for a reload or a throw, and down again after it)
    const bool down = _weaponLowered && !ActiveGesture();
    _lowering = std::clamp(_lowering + (down ? deltaT : -deltaT) / WeaponLowering::Time, 0.0f, 1.0f);
    // a pistol, kneeling: down to his aim along its sights or firing it
    const WeaponType* weapon =
        _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() ? GetMagazineSlot(_currentWeapon)._weapon : nullptr;
    const bool pistol = !_isDead && weapon && (weapon->_weaponType & MaskSlotHandGun) && !ActiveGesture() &&
                        GetActUpDegree() == ManPosHandGunCrouch;
    const bool sights = GWorld->CameraOn() == this && GWorld->GetCameraTypeWanted() == CamGunner;
    const float sinceShot = weapon && weapon == _lastBulletWeapon ? Glob.uiTime - _lastBulletTime : -1.0f;
    // down at once with the trigger pulled (the player) or a target to fire at (AI): his first shot level
    // too, not only those after it
    const bool firing = pistol && (QIsManual() ? GWorld->PlayerOn() == this && InputSubsystem::Instance().GetAction(UAFire) > 0
                                               : GetFireTarget() != nullptr);
    // (for photographs, the player's: GR_TEST_PISTOLAIM=<from>,<for> aims a pistol, GR_TEST_CLEAR=<from>,<for>
    // holds R, seconds of game time)
    bool testAim = false;
    if (GWorld->PlayerOn() == this)
    {
        const auto window = [](const char* name)
        {
            const char* test = getenv(name);
            float from = 0, length = 0;
            return test && sscanf(test, "%f,%f", &from, &length) == 2 && Glob.time.toFloat() >= from &&
                   Glob.time.toFloat() < from + length;
        };
        testAim = window("GR_TEST_PISTOLAIM");
        // (GR_TEST_RELOAD=<from>,<for>: the chosen weapon reloaded, once)
        if (static bool reloaded = false; !reloaded && window("GR_TEST_RELOAD") && _currentWeapon >= 0)
        {
            const int magazine = FindMagazineByType(GetMagazineSlot(_currentWeapon)._muzzle);
            reloaded = magazine >= 0 && ReloadMagazine(_currentWeapon, magazine);
            static int tries = 0;
            if (reloaded || ++tries % 30 == 1)
            {
                LOG_INFO(Graphics, "GR_TEST_RELOAD at {:.1f}: magazine {} started {}", Glob.time.toFloat(), magazine, reloaded ? 1 : 0);
            }
        }
        if (window("GR_TEST_CLEAR") && CanClearStoppage())
        {
            static bool started = false;
            _clearKeyUntil = Glob.time.toFloat() + 0.2f;
            if (!started)
            {
                started = ClearStoppage();
                static int tries = 0;
                if (started || ++tries % 30 == 1)
                {
                    LOG_INFO(Graphics, "GR_TEST_CLEAR: holding R at {:.1f}, started {} (gesture {})", Glob.time.toFloat(),
                             started ? 1 : 0, _gestureAction);
                }
            }
        }
    }
    _pistolAim = firing ? 1.0f : PistolAim::Step(_pistolAim, pistol && (testAim || PistolAim::Aiming(sights, sinceShot)), deltaT);
    if (static bool log = getenv("GR_HAND_LOG") != nullptr; log && GWorld->PlayerOn() == this && weapon &&
                                                            (weapon->_weaponType & MaskSlotHandGun))
    {
        static float next = 0;
        if (Glob.uiTime.toFloat() > next)
        {
            next = Glob.uiTime.toFloat() + 0.25f;
            LOG_INFO(Graphics, "pistol aim: gesture {} updeg {} sights {} since {:.2f} aim {:.2f} time {:.1f}", ActiveGesture() ? 1 : 0,
                     (int)GetActUpDegree(), sights ? 1 : 0, sinceShot, _pistolAim, Glob.time.toFloat());
        }
    }
}

void Man::SimulateHold(float deltaT)
{
    const WeaponType* weapon =
        _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() ? GetMagazineSlot(_currentWeapon)._weapon : nullptr;
    const bool rifle = !_isDead && weapon && IsPrimaryWeaponInMove();
    _proneRaise = WeaponHold::Step(_proneRaise, rifle && QIsManual() && IsDown(), deltaT);
    _crawlRoll = WeaponHold::Step(_crawlRoll,
                                  rifle && IsDown() && _speed.SizeXZ() > 0.3f && weapon->_model && weapon->_opticFitted &&
                                      !ActiveGesture() && !BipodOpen(weapon),
                                  deltaT);
    _launcherHold = WeaponHold::Step(_launcherHold,
                                     rifle && weapon->HasUnderLauncher() &&
                                         GetMagazineSlot(_currentWeapon)._muzzle != weapon->_muzzles[0] && !ActiveGesture(),
                                     deltaT);
    _stockHold = WeaponHold::Step(_stockHold,
                                  rifle && weapon->_model && weapon->HoldsStock() && BipodOpen(weapon) &&
                                      (!ActiveGesture() || BeltWeapon() == weapon),
                                  deltaT);
}

void Man::RaiseProne(Matrix4Array& matrix) const
{
    const LeftArmRig& left = Type()->_moveType->GetLeftArm();
    const LeftArmRig& right = Type()->_moveType->GetRightArm();
    if (_proneRaise <= 0 || !left.valid || !right.valid || !IsPrimaryWeaponInMove() ||
        matrix.Size() <= std::max({left.bicep, left.forearm, left.hand, left.gun, right.bicep, right.forearm, right.hand}))
    {
        return;
    }
    const float by = SmoothStep(0, 1, _proneRaise);
    const Vector3 wrist = matrix[left.hand].FastTransform(left.wrist);
    const WeaponType* weapon =
        _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() ? GetMagazineSlot(_currentWeapon)._weapon : nullptr;
    Vector3 front = weapon && weapon->_model && weapon->_boltHandleBack.SquareSize() > 0.5f && Type()->_priWeaponIndex >= 0
                        ? -matrix[left.gun].Rotate(WeaponOnGun(weapon).Rotate(weapon->_boltHandleBack))
                        : wrist - matrix[right.hand].FastTransform(right.wrist);
    front = Vector3(front.X(), 0, front.Z());
    Vector3 move = VUp * ((WeaponHold::Up + (weapon ? weapon->_proneUp : 0)) * by);
    if (front.SquareSize() > 1e-4f)
    {
        front.Normalize();
        // no further ahead than leaves the left arm bent; and as it was while that hand
        // reaches round a box being changed
        const float changing = _beltRight && BeltWeapon() ? BeltRight::Held(_beltRight, BeltTime()) : 0;
        const float most = WeaponHold::Ahead * by * (1 - changing);
        const float over = ReloadHeight::Back(wrist + move + front * most - matrix[left.bicep].FastTransform(left.shoulder),
                                              front, left.shoulder.Distance(left.elbow) + left.elbow.Distance(left.wrist));
        move += front * (most - std::min(over * (1 - _stockHold), most));
    }
    const Matrix4 moved(MTranslation, move);
    const Matrix4 hands[2] = {moved * matrix[left.hand], moved * matrix[right.hand]};
    matrix[left.gun] = moved * matrix[left.gun];
    const int barrel = Type()->_moveType->GetSkeleton()->FindBone("roura");
    if (barrel >= 0 && barrel < matrix.Size())
    {
        matrix[barrel] = moved * matrix[barrel];
    }
    ReachLeftArm(left, matrix, hands[0], 1);
    ReachLeftArm(right, matrix, hands[1], 1);
}

void Man::RollCrawling(Matrix4Array& matrix) const
{
    const LeftArmRig& left = Type()->_moveType->GetLeftArm();
    const LeftArmRig& right = Type()->_moveType->GetRightArm();
    const WeaponType* weapon =
        _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() ? GetMagazineSlot(_currentWeapon)._weapon : nullptr;
    if (_crawlRoll <= 0 || !left.valid || !right.valid || !IsPrimaryWeaponInMove() || !weapon || !weapon->_model ||
        weapon->_boltHandleBack.SquareSize() < 0.5f || Type()->_priWeaponIndex < 0 ||
        matrix.Size() <= std::max({left.bicep, left.forearm, left.hand, left.gun, right.bicep, right.forearm, right.hand}))
    {
        return;
    }
    // (about the bore's line through his right wrist; its top to his right, away from his face)
    Vector3 back = matrix[left.gun].Rotate(WeaponOnGun(weapon).Rotate(weapon->_boltHandleBack));
    if (back.SquareSize() < 1e-6f)
    {
        return;
    }
    back.Normalize();
    const Vector3 wrist = matrix[right.hand].FastTransform(right.wrist);
    const Vector3 his = matrix[right.bicep].FastTransform(right.shoulder) - matrix[left.bicep].FastTransform(left.shoulder);
    const Vector3 up = matrix[left.gun].Rotate(WeaponOnGun(weapon).Rotate(VUp));
    const float sign = back.CrossProduct(up).DotProduct(his) >= 0 ? 1.0f : -1.0f;
    const Matrix4 rolled = BeltReload::TurnedAbout(wrist, back * sign, CrawlRoll * SmoothStep(0, 1, _crawlRoll));
    const Matrix4 hands[2] = {rolled * matrix[left.hand], rolled * matrix[right.hand]};
    matrix[left.gun] = rolled * matrix[left.gun];
    const int barrel = Type()->_moveType->GetSkeleton()->FindBone("roura");
    if (barrel >= 0 && barrel < matrix.Size())
    {
        matrix[barrel] = rolled * matrix[barrel];
    }
    ReachLeftArm(left, matrix, hands[0], 1);
    ReachLeftArm(right, matrix, hands[1], 1);
}

void Man::HoldControls(Matrix4Array& matrix) const
{
    using namespace MagazineGripping;
    for (const bool right : {false, true})
    {
        const HandsOnControls::Grip& grip = right ? _controlHands.right : _controlHands.left;
        if (!grip.held)
        {
            continue;
        }
        const LeftArmRig& arm = right ? Type()->_moveType->GetRightArm() : Type()->_moveType->GetLeftArm();
        if (!arm.valid || matrix.Size() <= std::max({arm.bicep, arm.forearm, arm.hand}))
        {
            continue;
        }
        const Wrist::Arm now{matrix[arm.bicep].FastTransform(arm.shoulder), matrix[arm.bicep].FastTransform(arm.elbow),
                             arm.shoulder.Distance(arm.elbow), arm.elbow.Distance(arm.wrist)};
        // (the palm on the grip's far side from him: the left's to his right)
        const Vector3 palm = grip.along.CrossProduct(grip.front).Normalized() * (right ? -1.0f : 1.0f);
        const Matrix4 hand = Foregrip::Hand(matrix[arm.hand], arm.wrist, now, grip.at, grip.along, grip.front, palm);
        static const bool tell = std::getenv("GP_TEST_CONTROLS") != nullptr;
        if (static int told = 0; tell && told < 4)
        {
            told++;
            const Vector3 was = matrix[arm.hand].FastTransform(arm.wrist), to = hand.FastTransform(arm.wrist);
            LOG_INFO(World, "{} hand on its control: wrist from {:.3f} {:.3f} {:.3f} to {:.3f} {:.3f} {:.3f}, {:.3f} m of {:.3f} from the shoulder",
                     right ? "right" : "left", was.X(), was.Y(), was.Z(), to.X(), to.Y(), to.Z(),
                     to.Distance(now.shoulder), now.upper + now.lower);
        }
        // (his shoulder forward after a grip farther than his arm is long)
        const Vector3 to = hand.FastTransform(arm.wrist) - now.shoulder;
        const float over = to.Size() - (now.upper + now.lower) * ReachAtMost;
        if (over > 0)
        {
            const Vector3 lean = to.Normalized() * std::min(over, HandsOnControls::LeanMost);
            for (const int bone : {arm.bicep, arm.forearm})
            {
                matrix[bone].SetPosition(matrix[bone].Position() + lean);
            }
        }
        ReachLeftArm(arm, matrix, hand, 1);
    }
    for (const bool right : {false, true})
    {
        const HandsOnControls::Foot& foot = right ? _controlHands.rightFoot : _controlHands.leftFoot;
        if (!foot.moved)
        {
            continue;
        }
        const LegRig& leg = Type()->_moveType->GetLeg(right);
        if (!leg.valid || matrix.Size() <= std::max({leg.bicep, leg.forearm, leg.hand, leg.toe}))
        {
            continue;
        }
        // (turned as it was, the toes with it)
        const Matrix4 was = matrix[leg.hand];
        const Vector3 ball = was.FastTransform(leg.ball);
        Matrix4 to = was;
        to.SetPosition(to.Position() + (foot.placed ? foot.at - ball : VZero) + foot.by);
        ReachLeftArm(leg, matrix, to, 1);
        matrix[leg.toe] = matrix[leg.hand] * was.InverseGeneral() * matrix[leg.toe];
    }
}

void Man::LowerArms(Matrix4Array& matrix) const
{
    if (_lowering <= 0)
    {
        return;
    }
    const LeftArmRig& left = Type()->_moveType->GetLeftArm();
    const LeftArmRig& right = Type()->_moveType->GetRightArm();
    if (!left.valid || !right.valid || matrix.Size() <= std::max({left.bicep, left.forearm, left.hand, left.gun,
                                                                  right.bicep, right.forearm, right.hand}))
    {
        return;
    }
    const Vector3 shoulder = matrix[right.bicep].FastTransform(right.shoulder);
    const Vector3 hands = matrix[left.hand].FastTransform(left.wrist) + matrix[right.hand].FastTransform(right.wrist);
    const Vector3 leftShoulder = matrix[left.bicep].FastTransform(left.shoulder);
    const Vector3 front = hands - shoulder - leftShoulder;
    const float angle = WeaponLowering::Angle(_gunXRot) * SmoothStep(0, 1, _lowering);
    const Matrix4 turn = WeaponLowering::Turn(shoulder, front, angle);
    matrix[left.gun] = turn * matrix[left.gun];
    const int barrel = Type()->_moveType->GetSkeleton()->FindBone("roura");
    if (barrel >= 0 && barrel < matrix.Size())
    {
        matrix[barrel] = turn * matrix[barrel];
    }
    for (const int bone : {right.bicep, right.forearm, right.hand})
    {
        matrix[bone] = turn * matrix[bone];
    }
    // the left arm down about its own shoulder (the elbow would stay up), and
    // its hand where it holds the weapon
    const Matrix4 hold = turn * matrix[left.hand];
    const Matrix4 leftTurn = WeaponLowering::Turn(leftShoulder, front, angle);
    for (const int bone : {left.bicep, left.forearm, left.hand})
    {
        matrix[bone] = leftTurn * matrix[bone];
    }
    ReachLeftArm(left, matrix, hold, 1);
}

// The pistol in his right hand turned down about his right shoulder to the level
// of his aim (his aim's own elevation comes after: _gunTrans), the left hand
// keeping its hold on it.
void Man::AimPistol(Matrix4Array& matrix) const
{
    if (_pistolAim <= 0 || Type()->_handGunIndex < 0 || _currentWeapon < 0 || _currentWeapon >= NMagazineSlots())
    {
        return;
    }
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    const LeftArmRig& left = Type()->_moveType->GetLeftArm();
    const LeftArmRig& right = Type()->_moveType->GetRightArm();
    if (!weapon || !weapon->_model || !(weapon->_weaponType & MaskSlotHandGun) || !left.valid || !right.valid ||
        matrix.Size() <= std::max({left.bicep, left.forearm, left.hand, right.bicep, right.forearm, right.hand}))
    {
        return;
    }
    // (the arms out before him as standing, the owner 12-26: the standing pistol move's arms, on
    // his chest ("SpineTop"; on his hips they came out of a standing man's chest, and the pistol
    // stayed close to his own leaning one); then levelled as left)
    const float out = SmoothStep(0, 1, _pistolAim);
    static const MovesType* standFor = nullptr;
    static MoveId stand = MoveIdNone;
    if (standFor != Type()->_moveType)
    {
        standFor = Type()->_moveType;
        stand = standFor->GetName().motionType->GetMoveId("HandGunStand");
    }
    const int chest = Type()->_moveType->GetSkeleton()->FindBone("SpineTop");
    AnimationRT* standing = stand != MoveIdNone ? Type()->GetAnimation(stand) : nullptr;
    if (standing && chest >= 0 && chest < matrix.Size())
    {
        MATRIX_4_ARRAY(layer, 128);
        standing->PrepareMatrices(layer, 0, 1);
        if (chest < layer.Size())
        {
            const Matrix4 rebase = matrix[chest] * layer[chest].InverseGeneral();
            for (const int bone : {left.bicep, left.forearm, left.hand, right.bicep, right.forearm, right.hand})
            {
                if (bone < layer.Size())
                {
                    matrix[bone] = matrix[bone] * (1 - out) + (rebase * layer[bone]) * out;
                }
            }
        }
    }
    const ProxyObject& proxy = _shape->MemoryLevel()->Proxy(Type()->_handGunIndex);
    Matrix4 on = proxy.obj->Transform();
    if (weapon->_model->Remarks() & REM_REVERSED)
    {
        on = on * Matrix4(MScale, -1, +1, -1);
    }
    on = on * HandForward(weapon->_model);
    const Vector3 muzzle = matrix[right.hand].Rotate(on.Rotate(-weapon->_boltHandleBack));
    const float angle = PistolAim::Angle(muzzle) * out;
    if (static bool log = getenv("GR_HAND_LOG") != nullptr; log)
    {
        static int n = 0;
        if (++n % 30 == 1)
        {
            LOG_INFO(Graphics, "pistol aim turn: muzzle {:.3f} {:.3f} {:.3f} angle {:.3f}", muzzle.X(), muzzle.Y(), muzzle.Z(), angle);
        }
    }
    if (angle > 0)
    {
        const Vector3 shoulder = matrix[right.bicep].FastTransform(right.shoulder);
        const Matrix4 turn = WeaponLowering::Turn(shoulder, muzzle, angle);
        const Matrix4 hold = turn * matrix[left.hand];
        for (const int bone : {right.bicep, right.forearm, right.hand})
        {
            matrix[bone] = turn * matrix[bone];
        }
        const Vector3 leftShoulder = matrix[left.bicep].FastTransform(left.shoulder);
        const Matrix4 leftTurn = WeaponLowering::Turn(leftShoulder, muzzle, angle);
        for (const int bone : {left.bicep, left.forearm, left.hand})
        {
            matrix[bone] = leftTurn * matrix[bone];
        }
        ReachLeftArm(left, matrix, hold, 1);
    }
    // its sights level, not rolled (the owner 12-27: crouched, the view down them leaned to the
    // right, the standing arms on a crouching man's chest): turned about its bore until its top
    // is up, his hands with it
    const Matrix4 gun = matrix[right.hand] * on;
    Vector3 bore = gun.Rotate(-weapon->_boltHandleBack);
    if (bore.SquareSize() < 1e-8f)
    {
        return;
    }
    bore.Normalize();
    Vector3 top = gun.Rotate(Vector3(0, 1, 0));
    top = top - bore * top.DotProduct(bore);
    Vector3 vertical = Vector3(0, 1, 0) - bore * bore.Y();
    if (top.SquareSize() < 1e-8f || vertical.SquareSize() < 1e-8f)
    {
        return;
    }
    top.Normalize(), vertical.Normalize();
    const float roll = std::clamp(std::atan2(top.CrossProduct(vertical).DotProduct(bore), top.DotProduct(vertical)), -0.4f, 0.4f) * out;
    if (std::fabs(roll) < 0.002f)
    {
        return;
    }
    const Matrix4 level = StoppageClear::Turned(gun.Position(), bore, roll);
    const Matrix4 hold = level * matrix[left.hand];
    ReachLeftArm(right, matrix, level * matrix[right.hand], 1);
    ReachLeftArm(left, matrix, hold, 1);
}

const WeaponType* Man::LauncherHandled() const
{
    if (_gestureAction != ManActReloadMagazine || !_gestureContext || _gestureContext->function != MFReload ||
        _currentWeapon < 0 || _currentWeapon >= NMagazineSlots() || Type()->_priWeaponIndex < 0)
    {
        return nullptr;
    }
    const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
    const WeaponType* weapon = slot._weapon;
    return weapon && weapon->_model && weapon->_muzzles.Size() > 1 && slot._muzzle != weapon->_muzzles[0] &&
                   (weapon->HasLauncher() || weapon->HasMuzzleLoader())
               ? weapon
               : nullptr;
}

LauncherReload::Place Man::LauncherPlace(const WeaponType* weapon) const
{
    const Matrix4 on = WeaponOnGun(weapon);
    LauncherReload::Place at{on.FastTransform(weapon->_launchHold), on.FastTransform(weapon->_launchRound),
                             on.Rotate(weapon->_boltHandleBack).Normalized(), on.Rotate(VUp).Normalized()};
    if (weapon->_launchMuzzle)
    {
        at.barrel = at.round = on.FastTransform(weapon->_launchFront);
    }
    if (weapon->_launchSwings)
    {
        at.pivot = on.FastTransform(weapon->_launchPivot);
        at.swing = LauncherReload::SwingAngle;
    }
    return at;
}

// Over the reload's own animation: the weapon drawn back under his right arm,
// that hand with it, and the left one at the launcher but while it is at the
// vest, where the animation has it.
void Man::LeftArmLaunch(Matrix4Array& matrix) const
{
    _launchHeld = MIdentity;
    const WeaponType* weapon = LauncherHandled();
    const LeftArmRig& left = Type()->_moveType->GetLeftArm();
    const LeftArmRig& right = Type()->_moveType->GetRightArm();
    if (!weapon || !left.valid || !right.valid ||
        matrix.Size() <= std::max({left.bicep, left.forearm, left.hand, left.gun, right.bicep, right.forearm, right.hand}))
    {
        return;
    }
    using namespace LauncherReload;
    const Times& when = Of[std::clamp(_gestureStance, 0, 2)];
    const float t = _gestureTime;
    const Place at = LauncherPlace(weapon);
    const Arm arm{left.rest, left.hold, left.wrist};
    const Matrix4 gun = matrix[left.gun];
    if (weapon->_launchMuzzle)
    {
        const Vector3 shoulder = gun.InverseGeneral().FastTransform(matrix[left.bicep].FastTransform(left.shoulder));
        const float reach = left.shoulder.Distance(left.elbow) + left.elbow.Distance(left.wrist);
        const Vector3 drawn = gun.Rotate(MuzzleDrawn(arm, at, when, shoulder, reach, t));
        if (drawn.SquareSize() > 1e-8f)
        {
            matrix[left.gun].SetPosition(gun.Position() + drawn);
            Matrix4 hand = matrix[right.hand];
            hand.SetPosition(hand.Position() + drawn);
            ReachLeftArm(right, matrix, hand, 1);
        }
        const Matrix4 toGun = matrix[left.gun].InverseGeneral();
        ReachLeftArm(left, matrix, matrix[left.gun] * MuzzleHand(arm, at, when, toGun * matrix[left.hand], t), 1);
        return;
    }
    const Vector3 shoulder = gun.InverseGeneral().FastTransform(matrix[left.bicep].FastTransform(left.shoulder));
    const float reach = left.shoulder.Distance(left.elbow) + left.elbow.Distance(left.wrist);
    const Vector3 drawn = gun.Rotate(Drawn(arm, at, when, shoulder, reach, t));
    if (drawn.SquareSize() > 1e-8f)
    {
        matrix[left.gun].SetPosition(gun.Position() + drawn);
        Matrix4 hand = matrix[right.hand];
        hand.SetPosition(hand.Position() + drawn);
        ReachLeftArm(right, matrix, hand, 1);
    }
    const Matrix4 toGun = matrix[left.gun].InverseGeneral();
    ReachLeftArm(left, matrix, matrix[left.gun] * Hand(arm, at, when, toGun * matrix[left.hand], t), 1);
    if (t >= when.out && t < when.in)
    {
        _launchHeld = toGun * matrix[left.hand] * OnRound(arm, at, 0).InverseGeneral();
    }
}

void Man::SimulateLaunch(float was)
{
    const WeaponType* weapon = LauncherHandled();
    if (!weapon)
    {
        return;
    }
    const LauncherReload::Times& when = LauncherReload::Of[std::clamp(_gestureStance, 0, 2)];
    auto passed = [&](float at) { return was < at && _gestureTime >= at; };
    if (passed(when.shut - 0.01f) && weapon->_boltCatchSound.name.GetLength() > 0 && !weapon->_launchMuzzle)
    {
        PlayBoltSound(weapon->_boltCatchSound); // (shut, with a click)
    }
    // the spent case falls from the breech as the barrel clears it (a round not
    // fired goes back to the vest)
    const Magazine* magazine = GetMagazineSlot(_currentWeapon)._magazine;
    Shape* proxies = _shape->MemoryLevel();
    if (LauncherReload::CaseOut(when, was) || !LauncherReload::CaseOut(when, _gestureTime) || !weapon->_launchCasing || !magazine || magazine->_ammo > 0 || !proxies ||
        Type()->_priWeaponIndex >= proxies->NProxies() || !EnableVisualEffects(SimulateVisibleNear))
    {
        return;
    }
    Matrix4 held = AnimateProxyMatrix(_shape->FindMemoryLevel(), proxies->Proxy(Type()->_priWeaponIndex));
    held.Orthogonalize();
    if (weapon->_model->Remarks() & REM_REVERSED)
    {
        held = held * Matrix4(MScale, -1, +1, -1);
    }
    // (where the breech is now: a barrel that swings has it out to the side)
    const Matrix4 opened = weapon->LauncherOpened(LauncherReload::Travel);
    const Vector3 back = opened.Rotate(weapon->_boltHandleBack);
    Matrix4 at;
    at.SetDirectionAndUp(-back, VUp);
    at.SetPosition((weapon->_launchSwings ? opened.FastTransform(weapon->_launchRear) : weapon->_launchRear) -
                   back * 0.017f);
    const Vector3 push = back * 0.15f - VUp * 0.7f + VUp.CrossProduct(back) * (0.2f * GRandGen.RandomValue());
    CreateThing(weapon->_launchCasing, Transform() * held * at, Speed() + Transform().Rotate(held.Rotate(push)));
}

const WeaponType* Man::BeltWeapon() const
{
    if (_gestureAction != ManActReloadMagazine || !_gestureContext || _gestureContext->function != MFReload ||
        _currentWeapon < 0 || _currentWeapon >= NMagazineSlots() || Type()->_priWeaponIndex < 0)
    {
        return nullptr;
    }
    const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
    const WeaponType* weapon = slot._weapon;
    if (!weapon || !weapon->_model || weapon->_muzzles.Size() == 0 || slot._muzzle != weapon->_muzzles[0] ||
        !weapon->HasFeedCover())
    {
        return nullptr;
    }
    // (an M249 with a rifle's magazine, or to have one: as a rifle is loaded)
    const auto magazineFed = [&](const Magazine* magazine)
    { return magazine && slot._muzzle->_magazines.Size() > 0 && magazine->_type != slot._muzzle->_magazines[0]; };
    return weapon->_takesMagazines && (magazineFed(slot._magazine) || magazineFed(FreshMagazine())) ? nullptr : weapon;
}

const Magazine* Man::FreshMagazine() const
{
    const ActionContextDefault* context = dynamic_cast<const ActionContextDefault*>(_gestureContext.GetRef());
    for (int i = 0; context && i < NMagazines(); i++)
    {
        const Magazine* magazine = GetMagazine(i);
        if (magazine && magazine->_creator == context->param && magazine->_id == context->param2)
        {
            return magazine;
        }
    }
    return nullptr;
}

// Over how he aims, not the reload's own animation: the gun lowered a little off
// its bipod, left alone on it, and both hands at it. At the vest the left one is
// where that animation has it.
void Man::PoseBelt(Matrix4Array& matrix, const GestureInfo& gesture) const
{
    const WeaponType* weapon = BeltWeapon();
    const LeftArmRig& left = Type()->_moveType->GetLeftArm();
    const LeftArmRig& right = Type()->_moveType->GetRightArm();
    const int stance = std::clamp(_gestureStance, 0, 2);
    const int head = Type()->_moveType->GetSkeleton()->FindBone("hlava");
    const int barrel = Type()->_moveType->GetSkeleton()->FindBone("roura");
    if (!weapon || !left.valid || !right.valid || Type()->_pilotPoint < 0 || !gesture.anim[stance] ||
        !IsPrimaryWeaponInMove() ||
        matrix.Size() <= std::max({left.bicep, left.forearm, left.hand, left.gun, right.bicep, right.forearm,
                                   right.hand, head, gesture.attach}))
    {
        return;
    }
    const float t = BeltTime();
    MATRIX_4_ARRAY(layer, 128);
    const MagReload::Times& stock = MagReload::Of[stance];
    gesture.anim[stance]->PrepareMatrices(layer, (stock.away + stock.out) / 2, 1);
    if (layer.Size() <= std::max(left.hand, gesture.attach))
    {
        return;
    }
    const Matrix4 atVest = matrix[gesture.attach] * layer[gesture.attach].InverseGeneral() * layer[left.hand];
    Matrix4 hands[2] = {matrix[left.hand], matrix[right.hand]};
    const float by = stance == 2 || BipodOpen(weapon) ? 0
                     : _beltHk                         ? BeltHk::Held(_beltHk, t)
                     : _beltRight                      ? BeltRight::Held(_beltRight, t)
                                                       : BeltReload::Held(_beltOpen, t);
    if (by > 0 && head >= 0)
    {
        // the muzzle up about the pistol grip, the gun ahead and down
        Shape* points = _shape->LevelOpaque(_shape->FindMemoryLevel());
        points->SaveOriginalPos();
        const Vector3 eye = matrix[head].FastTransform(points->OrigPos(points->NamedSel(Type()->_pilotPoint)[0]));
        const Matrix4 on = matrix[left.gun] * WeaponOnGun(weapon);
        Vector3 front = on.Position() - eye;
        front = Vector3(front.X(), 0, front.Z()).Normalized();
        Matrix4 moved = BeltReload::Lowered(on.FastTransform(weapon->_boltHandleBack * 0.15f), front, by);
        // (the drill's sweep: its top to the left, about the bore)
        if (const float cant = _beltHk ? 0.0f : _beltRight ? BeltRight::Cant(_beltRight, t) : BeltReload::Cant(_beltOpen, t);
            cant != 0)
        {
            const Vector3 bore = on.Rotate(weapon->_boltHandleBack).Normalized(), about = moved.FastTransform(on.Position());
            moved = BeltReload::TurnedAbout(about, moved.Rotate(bore), cant) * moved;
        }
        matrix[left.gun] = moved * matrix[left.gun];
        if (barrel >= 0 && barrel < matrix.Size())
        {
            matrix[barrel] = moved * matrix[barrel];
        }
        hands[0] = moved * hands[0], hands[1] = moved * hands[1];
        // (no further ahead than leaves his left arm bent, as ReloadHeight::Back)
        const float back = ReloadHeight::Back(hands[0].FastTransform(left.wrist) - matrix[left.bicep].FastTransform(left.shoulder),
                                              front, left.shoulder.Distance(left.elbow) + left.elbow.Distance(left.wrist)) *
                           by;
        for (Matrix4* m : {&matrix[left.gun], barrel >= 0 && barrel < matrix.Size() ? &matrix[barrel] : nullptr, &hands[0], &hands[1]})
        {
            if (m)
            {
                m->SetPosition(m->Position() - front * back);
            }
        }
    }
    const Matrix4 on = matrix[left.gun] * WeaponOnGun(weapon), toGun = on.InverseGeneral();
    const BeltReload::Place& at = weapon->_beltPlace;
    if (_beltRight)
    {
        // the left hand on the gun (LeftArmShortFront), the right one at all of it: at his vest where the
        // left one is in that animation, the other side of him
        const Matrix4 other(MScale, -1, 1, 1);
        const Matrix4 vest = matrix[gesture.attach] * other * layer[gesture.attach].InverseGeneral() *
                             layer[left.hand] * other;
        const Matrix4 rest = toGun * hands[1];
        const float home = BeltRight::Of(_beltRight).rest;
        const float share = SmoothStep(0, 0.25f, t) * (1 - SmoothStep(home - 0.25f, home, t));
        const auto posed = [&](const Matrix4& hand)
        { return BeltReload::Between(hand, EasedHand(right, matrix, weapon, hand), right.wrist, share, VZero); };
        const Magazine* old = GetMagazineSlot(_currentWeapon)._magazine;
        const int links = old ? std::clamp(old->Fired(), 0, at.links) : 0;
        const Matrix4 hand =
            on * BeltRight::RightHand(at, _beltRight, links, rest, toGun * vest, right.wrist, t);
        const Matrix4 grip = toGun * posed(on * BeltRight::OnOldBox(at, rest, right.wrist));
        ReachLeftArm(left, matrix, hands[0], 1, 0, stance == 2 ? SmoothStep(0, 1, _stockHold) : 0, WeaponHold::ProneOut);
        ReachLeftArm(right, matrix, posed(hand), 1);
        _beltBox = BeltRight::BoxInHand(_beltRight, t) ? toGun * matrix[right.hand] * grip.InverseGeneral()
                                                       : Matrix4(MIdentity);
        return;
    }
    if (_beltHk)
    {
        // the left hand at all but the tab's pull, the right one on the grip but for it
        const BeltHk::Extra& x = weapon->_beltHkPlace;
        const Matrix4 rest = toGun * hands[0];
        const Matrix4 hand = on * BeltHk::LeftHand(at, x, _beltHk, rest, toGun * atVest, left.wrist, t);
        const float home = BeltHk::Length(_beltHk);
        const float share = SmoothStep(0, 0.25f, t) * (1 - SmoothStep(home - 0.25f, home, t));
        const float hang = stance == 2 ? std::max(share, SmoothStep(0, 1, _stockHold)) : share;
        const float out = stance == 2 ? WeaponHold::ProneOut : 1;
        const Matrix4 eased = EasedHand(left, matrix, weapon, hand, hang, out);
        const Matrix4 grip =
            toGun * EasedHand(left, matrix, weapon, on * BeltReload::OnBox(at, rest, left.wrist), hang, out);
        ReachLeftArm(left, matrix, BeltReload::Between(hand, eased, left.wrist, share, VZero), 1, 0, hang, out);
        ReachLeftArm(right, matrix, on * BeltHk::RightHand(at, x, _beltHk, toGun * hands[1], right.wrist, t), 1);
        // (the box as the hand is about it; on the open cover, BoxMoved, else)
        const Matrix4 inHand = toGun * matrix[left.hand] * grip.InverseGeneral();
        _beltBox = BeltHk::BoxMoved(at, _beltHk, inHand, t);
        return;
    }
    const Matrix4 rest = toGun * hands[0];
    const Matrix4 hand = on * BeltReload::LeftHand(at, _beltOpen, rest, toGun * atVest, left.wrist, t);
    // (at the ends as he holds the gun, whatever his wrist does there)
    const float share = SmoothStep(0, 0.25f, t) * (1 - SmoothStep(BeltReload::Of(_beltOpen).rest - 0.25f,
                                                                  BeltReload::Of(_beltOpen).rest, t));
    // (prone the elbow nearer under him, on the ground, where it was for the stock)
    const float hang = stance == 2 ? std::max(share, SmoothStep(0, 1, _stockHold)) : share;
    const float out = stance == 2 ? WeaponHold::ProneOut : 1;
    const Matrix4 eased = EasedHand(left, matrix, weapon, hand, hang, out);
    const Matrix4 grip =
        toGun * EasedHand(left, matrix, weapon, on * BeltReload::OnBox(at, rest, left.wrist), hang, out);
    ReachLeftArm(left, matrix, BeltReload::Between(hand, eased, left.wrist, share, VZero), 1, 0, hang, out);
    ReachLeftArm(right, matrix, on * BeltReload::RightHand(at, _beltOpen, toGun * hands[1], t), 1);
    // (the box as the hand is about it: turned with it)
    _beltBox = BeltReload::BoxInHand(_beltOpen, t) ? toGun * matrix[left.hand] * grip.InverseGeneral()
                                                   : Matrix4(MIdentity);
}

void Man::BeltParts(WeaponType::PartState& state, const WeaponType* weapon) const
{
    const float t = BeltTime();
    state.beltByHand = true;
    if (_beltHk)
    {
        const BeltReload::Place& at = weapon->_beltPlace;
        const Magazine* next = FreshMagazine();
        const int fresh = next ? static_cast<int>(next->_ammo) : at.rounds;
        state.coverAngle = BeltHk::Cover(_beltHk, t);
        state.boxShown = BeltHk::BoxShown(_beltHk, t);
        state.boxMoved = _beltBox;
        for (int n = 1; n <= at.rounds; n++)
        {
            state.rounds[n] = BeltHk::RoundAt(at, _beltHk, n, state.ammo, fresh, t);
        }
        state.tabShown = BeltHk::TabShown(at, _beltHk, t);
        state.tabMoved = BeltHk::TabMoved(at, weapon->_beltHkPlace, _beltHk, t);
        // (its charging handle in the slap: folded out as it is pulled, locked back)
        const BeltHk::Handle handle = BeltHk::HandleAt(_beltHk, t);
        state.cockingBack = handle.locked ? 1 : 0;
        state.cockingOpen = handle.open;
        return;
    }
    if (_beltRight)
    {
        const BeltReload::Place& at = weapon->_beltPlace;
        const Magazine* next = FreshMagazine();
        const int fresh = next ? static_cast<int>(next->_ammo) : at.rounds;
        state.coverAngle = BeltRight::Cover(at, _beltRight, t);
        state.portOpen = t < BeltRight::Of(_beltRight).opened &&
                         BeltRight::PortOpen(state.links, state.linksFallen, state.coverAngle);
        state.boxShown = BeltRight::BoxShown(_beltRight, t);
        state.boxMoved = _beltBox;
        for (int n = 1; n <= at.rounds; n++)
        {
            state.rounds[n] = BeltRight::RoundAt(at, _beltRight, n, state.ammo, state.links, fresh, _beltBox, t);
        }
        for (int n = 1; n <= at.links; n++)
        {
            state.link[n] = BeltRight::LinkAt(at, _beltRight, n, state.links, state.linksFallen, t);
        }
        return;
    }
    state.coverAngle = BeltReload::Cover(weapon->_beltPlace, _beltOpen, t);
    state.boxShown = BeltReload::BoxShown(_beltOpen, t);
    state.boxMoved = _beltBox;
    // (the rounds of the belt he puts in: the one the reload is of)
    const Magazine* belt = FreshMagazine();
    const int fresh = belt ? static_cast<int>(belt->_ammo) : weapon->_beltPlace.rounds;
    for (int n = 1; n <= weapon->_beltPlace.rounds; n++)
    {
        state.rounds[n] = BeltReload::RoundAt(weapon->_beltPlace, _beltOpen, n, state.ammo, fresh, _beltBox, t);
    }
}

void Man::SimulateBelt(float deltaT)
{
    const WeaponType* weapon = BeltWeapon();
    const BeltReload::Times& k = BeltReload::Of(_beltOpen);
    const float was = BeltTime(), now = was + deltaT;
    _gestureTime = now / BeltLength();
    const auto at = [&](float when, const SoundPars& sound)
    {
        if (when > 0 && was < when && now >= when)
        {
            PlayBoltSound(sound);
        }
    };
    if (_beltHk)
    {
        const BeltHk::Times& h = BeltHk::Of(_beltHk);
        if (_beltHk == BeltHk::Swap || _beltHk == BeltHk::Clear)
        {
            at(h.cover + 0.05f, weapon->_coverOpenSound);
            at(h.shut - 0.03f, weapon->_coverShutSound);
        }
        if (_beltHk == BeltHk::Swap || _beltHk == BeltHk::Clear)
        {
            at(h.drawn - 0.1f, weapon->_beltLinkSound);
            at(h.laid - 0.05f, weapon->_beltLinkSound);
        }
        if (_beltHk == BeltHk::Thread)
        {
            at(h.pushed - 0.05f, weapon->_beltLinkSound);
            at(h.pull - 0.03f, weapon->_beltLinkSound);
        }
        if (_beltHk != BeltHk::Clear)
        {
            at(h.box + 0.05f, weapon->_beltBoxSound);
            at(h.in - 0.02f, weapon->_beltBoxSound);
        }
        // (the handle pulled back and locked at the start, the bolt held open: slapped at the end)
        at(h.locked - 0.02f, weapon->_boltOpenSound.name.GetLength() > 0 ? weapon->_boltOpenSound : weapon->_beltCockSound);
        at(h.slap - 0.01f, weapon->_boltCatchSound);
        return;
    }
    if (_beltRight)
    {
        if (_beltRight == BeltRight::Drill)
        {
            const BeltRight::DrillTimes& d = BeltRight::Clearing;
            at(BeltRight::Draw + 0.04f, weapon->_beltCockSound);
            at(d.cover + 0.05f, weapon->_coverOpenSound);
            at(d.cleared - 0.05f, weapon->_beltLinkSound);
            at(d.shut - 0.03f, weapon->_coverShutSound);
            at(d.dry, weapon->_selectorSound.name.GetLength() > 0 ? weapon->_selectorSound : weapon->_boltCatchSound);
            at(d.cock + BeltRight::Draw + 0.04f, weapon->_beltCockSound);
            at(d.cover2 + 0.05f, weapon->_coverOpenSound);
            at(d.laid - 0.05f, weapon->_beltLinkSound);
            at(d.shut2 - 0.03f, weapon->_coverShutSound);
            // the loose round taken out of the cradle: one less on the belt
            if (was < d.grabbed && now >= d.grabbed)
            {
                if (Magazine* magazine = GetMagazineSlot(_currentWeapon)._magazine; magazine && magazine->_ammo > 0)
                {
                    magazine->_ammo = magazine->_ammo - 1;
                }
            }
            return;
        }
        const BeltRight::Times& r = BeltRight::Of(_beltRight);
        at(r.cover + 0.05f, weapon->_coverOpenSound);
        at(r.take > 0 ? r.take + 0.05f : 0, weapon->_beltLinkSound);
        at(r.box + 0.05f, weapon->_beltBoxSound);
        at(r.in - 0.02f, weapon->_beltBoxSound);
        at(r.laid - 0.05f, weapon->_beltLinkSound);
        at(r.shut - 0.03f, weapon->_coverShutSound);
        at(r.draw + 0.04f, weapon->_beltCockSound);
        return;
    }
    if (_beltOpen == BeltReload::Clearing)
    {
        at(k.lifted - 0.1f, weapon->_beltLinkSound);
        at(k.closed - 0.03f, weapon->_coverShutSound);
        at(k.dry, weapon->_selectorSound.name.GetLength() > 0 ? weapon->_selectorSound : weapon->_boltCatchSound);
        at(k.cock + BeltReload::Draw + 0.04f, weapon->_beltCockSound);
        at(k.cover2 + 0.05f, weapon->_coverOpenSound);
    }
    if (_beltOpen)
    {
        at(BeltReload::Draw + 0.04f, weapon->_beltCockSound);
        at(k.cover + 0.05f, weapon->_coverOpenSound);
        at(k.laid - 0.05f, weapon->_beltLinkSound);
        at(k.shut - 0.03f, weapon->_coverShutSound);
        if (_beltOpen == BeltReload::Clearing)
        {
            return;
        }
    }
    else
    {
        at(k.parted - 0.05f, weapon->_beltLinkSound);
        at(k.linked - 0.05f, weapon->_beltLinkSound);
    }
    at(k.box + 0.05f, weapon->_beltBoxSound);
    at(k.in - 0.02f, weapon->_beltBoxSound);
}

void Man::SimulateHandlingMotion(float deltaT)
{
    SimulateSelector(deltaT);
    SimulateDustCover(deltaT);
    HandlingMotion::Push to;
    const WeaponType* weapon =
        _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() ? GetMagazineSlot(_currentWeapon)._weapon : nullptr;
    if (weapon && weapon->_model)
    {
        using namespace MagazineGripping;
        to = HandlingMotion::Bolt(BoltNow(weapon)) +
             HandlingMotion::Handle(std::clamp(BoltHandlePulled(weapon) / weapon->_boltHandleTravel, 0.0f, 1.0f)) +
             HandlingMotion::Handle(weapon->_hasChargingHandle ? ClearPulled(weapon) / weapon->_chargingTravel : 0) +
             HandlingMotion::Handle(PumpWeapon() == weapon ? PumpAction::Back(_pumpTime) : 0) +
             HandlingMotion::Click(_selectorTime);
        if (_gestureAction == GestureMagFlip)
        {
            const bool turns = weapon->DoubleMagazineMove().turns;
            to = to + HandlingMotion::Flip(_gestureTime, MagFlip::Reach, MagFlip::Down,
                                           turns ? MagFlip::TurnIn : MagFlip::In);
            if (weapon->_hasBoltCatch && _boltCatchTime > 0)
            {
                to = to + HandlingMotion::Slap(_boltCatchTime);
            }
        }
    }
    _handling.Step(to, deltaT);
}

void Man::SimulateLaunchSight(float deltaT)
{
    constexpr float FlipTime = 0.3f;
    bool up = false;
    if (_currentWeapon >= 0 && _currentWeapon < NMagazineSlots())
    {
        const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
        const WeaponType* weapon = slot._weapon;
        up = weapon && weapon->_model && weapon->_muzzles.Size() > 1 && slot._muzzle != weapon->_muzzles[0] &&
             weapon->HasLauncher();
    }
    _launchSight = std::clamp(_launchSight + (up ? deltaT : -deltaT) / FlipTime, 0.0f, 1.0f);
}

Matrix4 Man::MagazineInHand(const WeaponType* weapon) const
{
    if (weapon && weapon == MagazineHandled())
    {
        const Matrix4 on = WeaponOnGun(weapon);
        return on.InverseGeneral() * _magazineHeld * on;
    }
    if (weapon && weapon == PistolReloaded())
    {
        return _pistolMagazine;
    }
    return MagazineFlipOffset(weapon);
}

Vector3 Man::LeftOut(const Matrix4Array& matrix) const
{
    const LeftArmRig& left = Type()->_moveType->GetLeftArm();
    const LeftArmRig& right = Type()->_moveType->GetRightArm();
    if (!right.valid || matrix.Size() <= std::max({left.bicep, left.gun, right.bicep}))
    {
        return VZero;
    }
    const auto level = [](const Vector3& v) { return Vector3(v.X(), 0, v.Z()); };
    Vector3 out = level(matrix[left.bicep].FastTransform(left.shoulder) - matrix[right.bicep].FastTransform(right.shoulder));
    const WeaponType* weapon = _currentWeapon >= 0 && _currentWeapon < NMagazineSlots() ? GetMagazineSlot(_currentWeapon)._weapon : nullptr;
    if (weapon && weapon->_model && Type()->_priWeaponIndex >= 0)
    {
        const Vector3 along = level(matrix[left.gun].Rotate(WeaponOnGun(weapon).Rotate(weapon->_boltHandleBack)));
        if (along.SquareSize() > 0.04f)
        {
            const Vector3 back = along.Normalized();
            out = out - back * out.DotProduct(back);
        }
    }
    return out.SquareSize() < 1e-6f ? VZero : out.Normalized();
}

void Man::HangReloadElbow(Matrix4Array& matrix) const
{
    const WeaponType* weapon = MagazineHandled();
    const LeftArmRig& arm = Type()->_moveType->GetLeftArm();
    if (!weapon || !weapon->_boltHandleOver || !weapon->_opticFitted || !arm.valid ||
        matrix.Size() <= std::max({arm.bicep, arm.forearm, arm.hand, arm.gun}))
    {
        return;
    }
    // (prone only from the new magazine on: at the vest he lies on that side)
    const int stance = std::clamp(_gestureStance, 0, 2);
    const float from = stance == 2 ? MagReload::Of[stance].in - 0.07f : 0.02f;
    const float hang = SmoothStep(from, from + (stance == 2 ? 0.06f : 0.10f), _gestureTime) *
                       (1 - SmoothStep(std::min(0.88f, MagReload::Of[stance].back), 0.98f, _gestureTime));
    if (hang > 0.001f)
    {
        ReachLeftArm(arm, matrix, Matrix4(matrix[arm.hand]), 1, 0, hang);
    }
}

void Man::ReachLeftArm(const LeftArmRig& arm, Matrix4Array& matrix, const Matrix4& hold, float weight, float sag,
                       float hang, float out) const
{
    const Matrix4 held = matrix[arm.hand];
    Matrix4 hand = held;
    hand.SetUpAndDirection((held.DirectionUp() * (1 - weight) + hold.DirectionUp() * weight).Normalized(),
                           (held.Direction() * (1 - weight) + hold.Direction() * weight).Normalized());
    const Vector3 shoulder = matrix[arm.bicep].FastTransform(arm.shoulder);
    const Vector3 elbowWas = matrix[arm.bicep].FastTransform(arm.elbow);
    const Vector3 wristWas = matrix[arm.forearm].FastTransform(arm.wrist);
    Vector3 wrist = held.FastTransform(arm.wrist) * (1 - weight) + hold.FastTransform(arm.wrist) * weight;

    // the elbow: between the two, as far out to the side it is now
    const float upper = arm.shoulder.Distance(arm.elbow), lower = arm.elbow.Distance(arm.wrist);
    Vector3 reach = wrist - shoulder;
    const float far = std::clamp(reach.Size(), std::fabs(upper - lower) + 0.01f, (upper + lower) * ReachAtMost);
    reach.Normalize();
    wrist = shoulder + reach * far;
    const float along = (upper * upper - lower * lower + far * far) / (2 * far);
    Vector3 side = elbowWas - shoulder;
    side = side - reach * side.DotProduct(reach);
    if (side.SquareSize() < 1e-6f)
    {
        side = Vector3(0, -1, 0) + reach * reach.Y(); // (the arm was straight: elbow down)
    }
    side.Normalize();
    if (sag > 0)
    {
        const Vector3 down = Vector3(0, -1, 0) + reach * reach.Y();
        side = side * (1 - sag) + down * sag;
        side = side - reach * side.DotProduct(reach);
        side.Normalize();
    }
    if (hang > 0)
    {
        side = MagazineGripping::Wrist::Hung(side, reach, LeftOut(matrix) * out, hang);
    }
    const float bent = std::sqrt(std::max(upper * upper - along * along, 0.0f));
    const Vector3 elbow = shoulder + reach * along + side * bent;

    matrix[arm.bicep] = Swing(matrix[arm.bicep], shoulder, shoulder, (elbowWas - shoulder).Normalized(),
                              (elbow - shoulder).Normalized());
    matrix[arm.forearm] = Swing(matrix[arm.forearm], elbowWas, elbow, (wristWas - elbowWas).Normalized(),
                                (wrist - elbow).Normalized());
    hand.SetPosition(wrist - hand.Rotate(arm.wrist));
    matrix[arm.hand] = hand;
}

bool Man::FlipDoubleMagazine(int slot, int magazine)
{
    const MuzzleType* muzzle = GetMagazineSlot(slot)._muzzle;
    const bool held = BoltHeldBack(slot); // (before the new magazine is in)
    if (!ReloadMagazineTimed(slot, magazine, false))
    {
        return false;
    }
    const bool turned = slot == _currentWeapon && IsPrimaryWeaponInMove() && _gestureAction < 0 &&
                        StartGesture(GestureMagFlip, 0, nullptr);
    PlayReloadMagazineSound(slot, muzzle); // (none where it is heard in parts)
    if (turned && held)
    {
        _boltCatchTime = 0;
        if (Magazine* loaded = GetMagazineSlot(slot)._magazine)
        {
            using namespace MagazineGripping;
            const WeaponType* weapon = GetMagazineSlot(slot)._weapon;
            loaded->_reloadMagazine +=
                weapon->_boltHandleOver   ? OverTop::TimesOf(weapon->_opticFitted).time
                : weapon->_hasBoltHandle ? BoltHandle::Time -
                                               (BoltHandle::Until - MagFlip::Home) * DoubleMagazineFlipTime
                                          : BoltCatch::Time;
        }
    }
    return true;
}

StoppageClear::Kind Man::ClearKind(const WeaponType* weapon) const
{
    using namespace StoppageClear;
    if (!weapon || !weapon->_clearStoppage || !weapon->_model)
    {
        return None;
    }
    if (weapon->_weaponType & MaskSlotHandGun)
    {
        return weapon->_hasSlide ? Slide : None;
    }
    if (weapon->_hasBoltHandle)
    {
        return !weapon->_boltHandleOver ? Right : weapon->_opticFitted ? OverOptic : Over;
    }
    return weapon->_hasChargingHandle ? (weapon->_chargingSide ? Side : Rear) : weapon->_hasCocking ? Tube : None;
}

bool Man::CanClearStoppage() const
{
    if (_currentWeapon < 0 || _currentWeapon >= NMagazineSlots())
    {
        return false;
    }
    // (not with its grenade launcher or rifle grenade chosen: the weapon's own muzzle only)
    const MagazineSlot& slot = GetMagazineSlot(_currentWeapon);
    // (a pistol in his hand, or the rifle)
    const bool pistol = slot._weapon && (slot._weapon->_weaponType & MaskSlotHandGun);
    if (pistol ? Type()->_handGunIndex < 0 || !IsHandGunInMove() : Type()->_priWeaponIndex < 0 || !IsPrimaryWeaponInMove())
    {
        return false;
    }
    if (slot._weapon && slot._weapon->_muzzles.Size() > 1 && slot._muzzle != slot._weapon->_muzzles[0])
    {
        return false;
    }
    return ClearKind(slot._weapon) != StoppageClear::None;
}

bool Man::ClearStoppage()
{
    if (_isDead || _gestureAction >= 0 || !CanClearStoppage() || !EnableWeaponManipulation() ||
        !StartGesture(GestureClearStoppage, static_cast<int>(GetHandlingStance()), nullptr))
    {
        return false;
    }
    _clearedWeapon = GetMagazineSlot(_currentWeapon)._weapon;
    return true;
}

// Where the handle a stoppage is cleared by is, and how far it goes back.
Vector3 Man::ClearTip(const WeaponType* weapon) const
{
    return (weapon->_weaponType & MaskSlotHandGun) ? weapon->SlideGrip()
           : weapon->_hasBoltHandle                 ? weapon->_boltHandleTip
           : weapon->_hasChargingHandle             ? weapon->_chargingTip
                                                    : weapon->_cockingFront;
}
float Man::ClearTravel(const WeaponType* weapon) const
{
    return (weapon->_weaponType & MaskSlotHandGun) ? weapon->_slideTravel
           : weapon->_hasBoltHandle             ? weapon->_boltHandleTravel
           : weapon->_hasChargingHandle ? weapon->_chargingTravel
                                        : std::clamp((weapon->_cockingRear - weapon->_cockingFront) * weapon->_boltHandleBack,
                                                     0.02f, 0.2f);
}

float Man::ClearPulled(const WeaponType* weapon) const
{
    if (!ClearingStoppage() || weapon != _clearedWeapon)
    {
        return 0;
    }
    return StoppageClear::Pulled(ClearKind(weapon), _gestureElapsed - StoppageClear::Lead, ClearTravel(weapon));
}

void Man::SimulateClearing(float deltaT)
{
    const WeaponType* weapon = CanClearStoppage() ? GetMagazineSlot(_currentWeapon)._weapon : nullptr;
    const StoppageClear::Kind kind = ClearKind(weapon);
    // (another weapon chosen, or his hands in other moves: no more of it)
    if (kind == StoppageClear::None || weapon != _clearedWeapon)
    {
        _gestureAction = -1;
        return;
    }
    // (the handle kept back while he holds the key)
    const bool held = Glob.time.toFloat() < _clearKeyUntil;
    const float was = _gestureElapsed - StoppageClear::Lead, now = StoppageClear::Advance(kind, was, deltaT, held);
    const auto passed = [&](float at) { return was < at && now >= at; };
    _gestureElapsed = now + StoppageClear::Lead;
    _gestureTime = std::min(_gestureElapsed / StoppageClear::Time(kind), 0.999f);
    if (passed(StoppageClear::SoundAt(kind)))
    {
        PlayBoltSound(weapon->_boltOpenSound.name.GetLength() > 0 ? weapon->_boltOpenSound : weapon->_boltCatchSound);
    }
    // (the bolt throws its dust cover open as it starts back, and it stays so)
    if (weapon->_hasDustCover && weapon != _dustCoverWeapon && ClearPulled(weapon) > 0.005f)
    {
        _dustCoverWeapon = weapon;
        _dustCover = 0;
    }
    // fully back: the round in the chamber out, one less left
    if (passed(StoppageClear::HoldAt(kind)))
    {
        Magazine* magazine = GetMagazineSlot(_currentWeapon)._magazine;
        const WeaponModeType* mode = GetWeaponMode(_currentWeapon);
        if (magazine && magazine->_ammo > 0 && mode && mode->_ammo)
        {
            magazine->_ammo = magazine->_ammo - 1;
            ThrowCartridge(_currentWeapon, mode->_ammo);
        }
    }
    if (passed(StoppageClear::ReleaseAt(kind)))
    {
        // (a round that did not cycle the action: the next one chambered)
        if (Magazine* magazine = GetMagazineSlot(_currentWeapon)._magazine)
        {
            magazine->_uncycled = false;
        }
    }
    if (_gestureElapsed >= StoppageClear::Time(kind))
    {
        _gestureAction = -1;
    }
}

// The player's weapon, too hot: its rounds going off by themselves (CookOff), one every few
// seconds, or an open bolt's as if he held the trigger, until it is empty, reloaded, or its handle held back; its chamber cooling while it is
// open. Not the AI's: they would empty their guns about their own men.
void Man::SimulateCookOff(float deltaT)
{
    const bool inHand = GWorld->PlayerOn() == this && !_isDead && _currentWeapon >= 0 &&
                        _currentWeapon < NMagazineSlots() && IsPrimaryWeaponInMove();
    const WeaponType* weapon = inHand ? GetMagazineSlot(_currentWeapon)._weapon.GetRef() : nullptr;
    if (!weapon || weapon->_cookOffHeat <= 0 || weapon->_muzzles.Size() == 0 ||
        GetMagazineSlot(_currentWeapon)._muzzle != weapon->_muzzles[0])
    {
        _cookOff = CookOff::Gun();
        _cookOffWeapon = nullptr;
        return;
    }
    if (weapon != _cookOffWeapon)
    {
        _cookOff = CookOff::Gun();
        _cookOffWeapon = weapon;
    }
    const Magazine* magazine = GetMagazineSlot(_currentWeapon)._magazine;
    // (its handle back, and held there as long as the key is)
    const bool handleBack = ClearingStoppage() && ClearPulled(weapon) > ClearTravel(weapon) * 0.5f;
    const bool reloading = IsActionInProgress(MFReload) || (magazine && magazine->_reloadMagazine > 0);
    const bool loaded = magazine && magazine->_ammo > 0 && !magazine->_uncycled;
    const bool goesOff = _cookOff.Update(ChamberHeatOf(weapon), weapon->_cookOffHeat, weapon->_openBolt, loaded,
                                         ClearingStoppage() || reloading, deltaT);
    if (handleBack || (reloading && _cookOff.airing))
    {
        WeaponWear& wear = WearOf(weapon);
        const float heat = WeaponHeatOf(weapon), chamber = ChamberHeatOf(weapon);
        wear.heat = CookOff::Aired(heat, deltaT);
        wear.chamber = CookOff::Aired(chamber, deltaT);
        wear.at = Glob.time.toFloat();
    }
    if (goesOff && GetWeaponLoaded(_currentWeapon) && !WeaponsDisabled() && !DisableWeaponsLong())
    {
        // (a closed bolt's one round, its hammer caught: the single shot and its report,
        // whatever its selector is at)
        int slot = _currentWeapon;
        for (int i = 0; !weapon->_openBolt && i < NMagazineSlots(); i++)
        {
            const MagazineSlot& other = GetMagazineSlot(i);
            const bool same = other._muzzle == weapon->_muzzles[0] && other._magazine.GetRef() == magazine;
            const WeaponModeType* mode = same ? GetWeaponMode(i) : nullptr;
            if (mode && !mode->_autoFire && mode->_burst <= 1)
            {
                slot = i;
                break;
            }
        }
        FireWeapon(slot, nullptr);
        if (Magazine* fired = GetMagazineSlot(_currentWeapon)._magazine; fired && !weapon->_openBolt)
        {
            fired->_burstLeft = 0;
        }
    }
}

// Wisps rising off a hot barrel, more and thicker as its rounds come nearer to cooking off.
void Man::SimulateBarrelSmoke(float deltaT)
{
    if (_currentWeapon < 0 || _currentWeapon >= NMagazineSlots() || !IsPrimaryWeaponInMove())
    {
        return;
    }
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    const float near_ = CookOffNearness(weapon, CookOff::SmokeFrom);
    if (near_ <= 0 || weapon->_muzzles.Size() == 0 || GetMagazineSlot(_currentWeapon)._muzzle != weapon->_muzzles[0])
    {
        return;
    }
    using namespace EffectTuning;
    _barrelSmokeNext = std::min(_barrelSmokeNext, BarrelSmokeSlow) - deltaT;
    if (_barrelSmokeNext > 0)
    {
        return;
    }
    _barrelSmokeNext = BarrelSmokeSlow + (BarrelSmokeFast - BarrelSmokeSlow) * near_;
    const Vector3 muzzle = PositionModelToWorld(GetWeaponPoint(_currentWeapon));
    const Vector3 at = muzzle - GetWeaponDirection(_currentWeapon) * (BarrelSmokeLength * GRandGen.RandomValue());
    _barrelSmoke.SetAlpha(BarrelSmokeThin + (BarrelSmokeThick - BarrelSmokeThin) * near_);
    if (Cloudlet* wisp = _barrelSmoke.Drop(at, Speed() * 0.5f + VUp * BarrelSmokeRise))
    {
        GLOB_WORLD->AddCloudlet(wisp);
    }
}

// A pistol's stoppage cleared (StoppageClear::Slide): the right hand pushes it forward as the left
// pinches its slide's rear, so that the slide goes all the way back, and lets it go (the owner 12-26).
void Man::PosePistolClearing(Matrix4Array& matrix) const
{
    using namespace MagazineGripping;
    const LeftArmRig& left = Type()->_moveType->GetLeftArm();
    const LeftArmRig& right = Type()->_moveType->GetRightArm();
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    if (!left.valid || !right.valid || !weapon || !weapon->_model || Type()->_handGunIndex < 0 ||
        matrix.Size() <= std::max({left.bicep, left.forearm, left.hand, right.bicep, right.forearm, right.hand}))
    {
        return;
    }
    // (the pistol where it is drawn: its proxy's bones and the aim, as AnimateMatrix has them)
    const ProxyObject& proxy = _shape->MemoryLevel()->Proxy(Type()->_handGunIndex);
    const AnimationRTWeight& weights = GetSelWeights(_shape->FindMemoryLevel(), proxy.selection);
    Matrix4 base = proxy.obj->Transform();
    base.SetPosition(base.FastTransform(proxy.obj->GetShape()->BoundingCenter()));
    Matrix4 tail = HandForward(weapon->_model);
    if (weapon->_model->Remarks() & REM_REVERSED)
    {
        tail = Matrix4(MScale, -1, +1, -1) * tail;
    }
    float aimingFactor = 0;
    if (!_gunTransIdent && weights.Size() > 0)
    {
        BLEND_ANIM(aiming);
        const BlendAnimSelections& aimingRes = GetAiming(aiming);
        for (int bi = 0; bi < aimingRes.Size(); bi++)
        {
            aimingFactor = aimingRes[bi].matrixIndex == weights[0].GetSel() ? aimingRes[bi].factor : aimingFactor;
        }
    }
    const auto drawn = [&]()
    {
        Matrix4 res = MZero;
        for (int i = 0; i < weights.Size(); i++)
        {
            const int bone = weights[i].GetSel();
            res += (bone < matrix.Size() ? matrix[bone] * base : base) * weights[i].GetWeight();
        }
        res.Orthogonalize();
        if (aimingFactor > 0)
        {
            BlendMatrix(res, _gunTrans, aimingFactor);
        }
        return res * tail;
    };
    const Vector3 back = weapon->_boltHandleBack;
    const float travel = ClearTravel(weapon), since = _gestureElapsed - StoppageClear::Lead;
    const Matrix4 was = drawn();
    const Matrix4 restLeft = was.InverseGeneral() * matrix[left.hand];

    // the pistol brought down out of his eyes, canted to the left and its muzzle a little up (the
    // owner 12-26), and pushed forward by the right hand its share of the slide's travel
    using StoppageClear::Smooth;
    const float down = Smooth(-StoppageClear::Lead, 0.2f, since) * (1 - Smooth(StoppageClear::Release + 0.05f, StoppageClear::Home, since));
    const float pulled = StoppageClear::Pulled(StoppageClear::Slide, since, travel);
    Vector3 ahead = -was.Rotate(back);
    ahead = ahead.SquareSize() > 1e-6f ? ahead.Normalized() : Vector3(0, 0, 1);
    Vector3 level = Vector3(ahead.X(), 0, ahead.Z());
    level = level.SquareSize() > 1e-6f ? level.Normalized() : Vector3(0, 0, 1);
    const Vector3 across = Vector3(0, 1, 0).CrossProduct(level).Normalized();
    const Vector3 at = was.Position();
    const Matrix4 move = Matrix4(MTranslation, Vector3(0, -StoppageClear::PistolDown * down, 0) +
                                                   across * (StoppageClear::PistolIn * down) +
                                                   ahead * (pulled * StoppageClear::SlidePush)) *
                         StoppageClear::Turned(at, across, -StoppageClear::PistolUp * down) *
                         StoppageClear::Turned(at, ahead, StoppageClear::PistolCant * down);
    // (his right arm with it, and the bones it hangs on)
    ReachLeftArm(right, matrix, move * matrix[right.hand], 1);
    for (int i = 0; i < weights.Size(); i++)
    {
        const int bone = weights[i].GetSel();
        if (bone >= 0 && bone < matrix.Size() && bone != right.hand && bone != right.forearm && bone != right.bicep)
        {
            matrix[bone] = move * matrix[bone];
        }
    }
    const Matrix4 gun = drawn();
    // the left hand: as the pistol has it, to its slide
    ReachLeftArm(left, matrix, gun * restLeft, 1);
    if (since > 0)
    {
        const Matrix4 hand = gun * StoppageClear::SlideHand(restLeft, left.wrist, weapon->SlideGrip(), back, since, travel);
        ReachLeftArm(left, matrix, hand, 1);
        // (not turned about the forearm past where its sleeve can follow (ForearmTwist): near half
        // round it gave up the turn and a band of bare wrist showed, 12-26)
        // (the left only: the right one holds the pistol)
        for (const LeftArmRig* arm : {&left})
        {
            const Vector3 along = arm->wrist - arm->elbow, across = ForearmTwist::Across(along);
            const Vector3 line = matrix[arm->forearm].Rotate(along);
            if (line.SquareSize() < 1e-10f)
            {
                continue;
            }
            const Vector3 axis = line.Normalized();
            const float turn = ForearmTwist::Turn(axis, matrix[arm->forearm].Rotate(across), matrix[arm->hand].Rotate(across));
            const float most = ForearmTwist::FadeFrom - 0.2f;
            if (std::fabs(turn) > most)
            {
                const Vector3 wrist = matrix[arm->hand].FastTransform(arm->wrist);
                matrix[arm->hand] = StoppageClear::Turned(wrist, axis, (turn > 0 ? most : -most) - turn) * matrix[arm->hand];
            }
            if (static bool log = getenv("GR_HAND_LOG") != nullptr; log)
            {
                static int n = 0;
                if (++n % 10 == 1)
                {
                    LOG_INFO(Graphics, "pistol clearing turn {} {:.1f} deg", arm == &left ? "left" : "right", turn * 57.3f);
                }
            }
        }
        if (static bool log = getenv("GR_HAND_LOG") != nullptr; log)
        {
            static int n = 0;
            if (++n % 20 == 1)
            {
                const Vector3 g = weapon->SlideGrip(), w = drawn().InverseGeneral().FastTransform(matrix[left.hand].FastTransform(left.wrist));
                LOG_INFO(Graphics, "pistol clearing: since {:.2f} grip {:.3f} {:.3f} {:.3f} wrist {:.3f} {:.3f} {:.3f} pulled {:.3f} bones {}",
                         since, g.X(), g.Y(), g.Z(), w.X(), w.Y(), w.Z(), pulled, weights.Size() > 0 ? weights[0].GetSel() : -1);
            }
        }
    }
}

void Man::PoseClearing(Matrix4Array& matrix) const
{
    using namespace MagazineGripping;
    const LeftArmRig& left = Type()->_moveType->GetLeftArm();
    const LeftArmRig& right = Type()->_moveType->GetRightArm();
    if (!left.valid || !right.valid || !CanClearStoppage() ||
        matrix.Size() <= std::max({left.bicep, left.forearm, left.hand, left.gun, right.bicep, right.forearm, right.hand}))
    {
        return;
    }
    const WeaponType* weapon = GetMagazineSlot(_currentWeapon)._weapon;
    const StoppageClear::Kind kind = ClearKind(weapon);
    const Vector3 back = weapon->_boltHandleBack;
    const Matrix4 was = matrix[left.gun] * WeaponOnGun(weapon), toGun = was.InverseGeneral();
    const Matrix4 restLeft = toGun * matrix[left.hand], restRight = toGun * matrix[right.hand];

    // the weapon canted about his right wrist, and off his shoulder a little
    const int stance = std::clamp(_gestureStance, 0, 2);
    const bool rested = BipodOpen(weapon);
    const float by = StoppageClear::Canting(kind, _gestureElapsed);
    // (the FAL's too to the left, its chamber up to his eye: canted the other way it could
    // not be looked into, the owner 12-26)
    const float cant = (kind == StoppageClear::OverOptic ? OverTop::Round::Cant : StoppageClear::Cant) *
                       (rested ? StoppageClear::Rested : 1.0f);
    const StoppageClear::Away away = StoppageClear::AwayOf(kind, stance, rested);
    Vector3 ahead = -was.Rotate(back);
    ahead = Vector3(ahead.X(), 0, ahead.Z());
    ahead = ahead.SquareSize() > 1e-4f ? ahead.Normalized() : VZero;
    Matrix4 moved =
        OverTop::Roll(was.Rotate(back), was.Rotate(VUp), matrix[right.hand].FastTransform(right.wrist), cant * by);
    moved.SetPosition(moved.Position() + (ahead * away.ahead - VUp * away.down) * by);
    matrix[left.gun] = moved * matrix[left.gun];
    if (const int barrel = Type()->_moveType->GetSkeleton()->FindBone("roura"); barrel >= 0 && barrel < matrix.Size())
    {
        matrix[barrel] = moved * matrix[barrel];
    }
    const Matrix4 on = moved * was;

    // the one hand to the handle, the other holding on
    const float since = _gestureElapsed - StoppageClear::Lead;
    Matrix4 hands[2] = {on * restLeft, on * restRight};
    if (since > 0 && kind == StoppageClear::Right)
    {
        // (standing back on an empty magazine already: a tug)
        const float held = BoltHandleHeld(weapon);
        hands[1] = on * BoltHandle::Hand(restRight, weapon->_boltHandleTip + back * held, back, since,
                                         held > 0 ? BoltHandle::Tug : weapon->_boltHandleTravel,
                                         weapon->_boltHandleUpright ? 0.0f : 1.0f,
                                         weapon->_boltHandleUpright ? 1.0f : 0.0f);
    }
    else if (since > 0)
    {
        const bool round = kind == StoppageClear::OverOptic;
        const Vector3 tip = ClearTip(weapon);
        const float travel = ClearTravel(weapon);
        const Matrix4 hand =
            on * (round ? OverTop::HandRound(restLeft, left.wrist, VUp, restLeft, tip, back,
                                             std::min(since, OverTop::Round::Time), travel)
                        : kind == StoppageClear::Side
                            ? StoppageClear::SideHand(restLeft, left.wrist, tip, back, since, travel)
                            : StoppageClear::LeftHand(restLeft, left.wrist, tip, back, since, travel));
        const Matrix4 eased = EasedHand(left, matrix, weapon, hand);
        hands[0] = BeltReload::Between(round ? hands[0] : hand, eased, left.wrist, StoppageClear::Busy(kind, since), VZero);
        if (static bool log = getenv("GR_HAND_LOG") != nullptr; log)
        {
            static int n = 0;
            if (++n % 20 == 1)
            {
                const Matrix4 back_ = on.InverseGeneral();
                const Vector3 a = back_.FastTransform(hand.FastTransform(left.wrist)),
                              b = back_.FastTransform(eased.FastTransform(left.wrist));
                LOG_INFO(Graphics, "clearing {}: since {:.2f} tip {:.3f} {:.3f} {:.3f} wrist {:.3f} {:.3f} {:.3f} eased {:.3f} {:.3f} {:.3f}",
                         (int)kind, since, tip.X(), tip.Y(), tip.Z(), a.X(), a.Y(), a.Z(), b.X(), b.Y(), b.Z());
            }
        }
    }
    ReachLeftArm(left, matrix, hands[0], 1);
    ReachLeftArm(right, matrix, hands[1], 1);
}

bool Man::SwitchingWeapon() const
{
    return SwitchMoveInfo() != nullptr;
}

const MoveInfo* Man::SwitchMoveInfo() const
{
    if (_gestureAction < GestureRifleAway)
    {
        return nullptr;
    }
    const GestureInfo* gesture = ActiveGesture();
    return gesture && gesture->switching ? Type()->GetMoveInfo(gesture->move[_gestureStance]) : nullptr;
}

namespace
{
enum class Held
{
    Other,
    Rifle,
    HandGun,
    Launcher,
    Binoculars
};

Held HeldIn(const ActionMap* map)
{
    switch (map ? map->GetUpDegree() : -1)
    {
        case ManPosLying:
        case ManPosCrouch:
        case ManPosCombat:
            return Held::Rifle;
        case ManPosHandGunLying:
        case ManPosHandGunCrouch:
        case ManPosHandGunStand:
            return Held::HandGun;
        case ManPosWeapon:
            return Held::Launcher;
        case ManPosBinoc:
        case ManPosBinocLying:
            return Held::Binoculars;
        default:
            return Held::Other;
    }
}
} // namespace

bool Man::SwitchWeaponWalking(MoveId wanted)
{
    const ManType* type = Type();
    const ActionMap* from = type->GetActionMap(_primaryMove.id);
    const ActionMap* to = wanted != MoveIdNone ? type->GetActionMap(wanted) : nullptr;
    const Held had = HeldIn(from), has = HeldIn(to);
    if (had == has || had == Held::Other || has == Held::Other || _isDead)
    {
        return false;
    }
    if (SwitchingWeapon())
    {
        return true; // (this one first)
    }
    if (!GestureGivesWay() || _primaryMove.context ||
        _externalMove.id != MoveIdNone || _externalQueue.Size() > 0 || _queueMove.Size() > 1)
    {
        return false;
    }
    const int gesture = had == Held::Rifle && has == Held::HandGun      ? GestureRifleAway
                        : had == Held::HandGun && has == Held::Rifle    ? GestureHandGunAway
                        : had == Held::Rifle && has == Held::Launcher   ? GestureLauncherDraw
                        : had == Held::Launcher && has == Held::Rifle   ? GestureLauncherAway
                        : had == Held::Rifle && has == Held::Binoculars ? GestureBinocDraw
                        : had == Held::Binoculars && has == Held::Rifle ? GestureBinocAway
                                                                        : -1;
    const GestureInfo* info = type->_moveType->GetGesture(gesture);
    if (!info)
    {
        return false;
    }
    // standing, kneeling or prone, as the action map goes (a kneeling one's
    // upDegree is the standing one's); the launcher's and the binoculars' as the
    // rifle's they are put away to
    auto stanceOf = [&](const ActionMap* map, Held held)
    {
        if (held == Held::Launcher || held == Held::Binoculars)
        {
            const MoveId back = map->GetAction(held == Held::Launcher ? ManActWeaponOff : ManActBinocOff);
            map = back != MoveIdNone ? type->GetActionMap(back) : nullptr;
        }
        const int degree = map ? map->GetUpDegree() : ManPosCombat;
        if (degree == ManPosLying || degree == ManPosHandGunLying)
        {
            return 2;
        }
        const bool crouched = degree == ManPosCrouch || degree == ManPosHandGunCrouch ||
                              (map && degree == ManPosCombat && map->GetAction(ManActCrouch) != MoveIdNone &&
                               map->GetAction(ManActCrouch) == map->GetAction(ManActStop));
        return crouched ? 1 : 0;
    };
    // (with a change of stance: the whole body's move, as before)
    const int stance = stanceOf(from, had);
    if (stance != stanceOf(to, has) || !info->anim[stance] || !StartGesture(gesture, stance, nullptr))
    {
        return false;
    }
    if (gesture == GestureBinocDraw)
    {
        _switchPending = wanted; // (nobody walks with them up: once they are)
    }
    else
    {
        ChangeWeaponMoves(wanted);
    }
    return true;
}

void Man::ChangeWeaponMoves(MoveId wanted)
{
    const ManType* type = Type();
    const ActionMap* from = type->GetActionMap(_primaryMove.id);
    const ActionMap* to = type->GetActionMap(wanted);
    MoveId move = wanted;
    bool walking = false;
    const bool limps = Limps();
    static const ManAction gaits[] = {ManActWalkF,  ManActWalkLF, ManActWalkRF, ManActWalkL,  ManActWalkR,  ManActWalkLB,
                                      ManActWalkRB, ManActWalkB,  ManActSlowF,  ManActSlowLF, ManActSlowRF, ManActSlowL,
                                      ManActSlowR,  ManActSlowLB, ManActSlowRB, ManActSlowB,  ManActFastF,  ManActFastLF,
                                      ManActFastRF, ManActFastL,  ManActFastR,  ManActFastLB, ManActFastRB, ManActFastB};
    for (ManAction gait : gaits)
    {
        const MoveId now = from ? from->GetAction(gait) : MoveId(MoveIdNone);
        const bool limping = limps && now != MoveIdNone && LimpMove(now) == _primaryMove.id;
        if (from && to && (now == _primaryMove.id || limping) && to->GetAction(gait) != MoveIdNone)
        {
            move = to->GetAction(gait);
            if (limping && LimpMove(move) != MoveIdNone)
            {
                move = LimpMove(move);
            }
            walking = true;
            break;
        }
    }
    _secondaryMove = _primaryMove;
    _secondaryTime = _primaryTime;
    SetPrimaryMove(MotionPathItem(move));
    if (!walking)
    {
        _primaryTime = 0;
    }
    _primaryFactor = 0;
    _queueMove.Clear();
    _stillMoveQueueEnd = MoveIdNone;
    OnEvent(EEAnimChanged, GetCurrentMove());
}

} // namespace Poseidon
