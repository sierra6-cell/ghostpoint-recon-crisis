#include <Poseidon/World/Entities/Infantry/Ragdoll.hpp>

#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <cstdio>
#include <cctype>
#include <cstdlib>

namespace Poseidon
{
namespace
{
// the joints, in the order of the particles
enum
{
    JHipL,
    JHipR,
    JWaist,
    JChest,
    JNeck,
    JHead,
    JHeadTop,
    JShL,
    JElL,
    JWrL,
    JHaL,
    JShR,
    JElR,
    JWrR,
    JHaR,
    JKnL,
    JAnL,
    JToL,
    JKnR,
    JAnR,
    JToR,
    NJoints
};

// the stock skeleton's bones it needs (Ghost Recon's are mapped onto them)
enum
{
    BBricho,
    BZebra,
    BHrudnik,
    BKrk,
    BHlava,
    BLBiceps,
    BLLoket,
    BLRuka,
    BPBiceps,
    BPLoket,
    BPRuka,
    BLStehno,
    BLHolen,
    BLChodidlo,
    BPStehno,
    BPHolen,
    BPChodidlo,
    BLPrsty,
    BPPrsty,
    NBoneNames
};
const char* const kBoneNames[NBoneNames] = {"bricho",  "zebra",   "hrudnik", "krk",       "hlava",   "lbiceps", "lloket",
                                            "lruka",   "pbiceps", "ploket",  "pruka",     "lstehno", "lholen",  "lchodidlo",
                                            "pstehno", "pholen",  "pchodidlo", "lprsty", "pprsty"};

bool SameName(const char* a, const char* b)
{
    for (; *a && *b; a++, b++)
    {
        if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b)))
        {
            return false;
        }
    }
    return *a == *b;
}

// (the stock names, or Ghost Recon's own)
const char* const kAlt[NBoneNames][3] = {
    {"SpineLow", "SpineRoot01", "Pelvis"}, {"SpineMid", "Spine1", ""}, {"SpineTop", "Spine2", "Chest"},
    {"Neck", "Neck2", ""}, {"Head", "", ""}, {"LBicep", "LUpperArm", ""}, {"LForearm", "", ""},
    {"LHand", "", ""}, {"RBicep", "RUpperArm", ""}, {"RForearm", "", ""}, {"RHand", "", ""},
    {"LThigh", "", ""}, {"LCalf", "", ""}, {"LFoot", "", ""}, {"RThigh", "", ""}, {"RCalf", "", ""},
    {"RFoot", "", ""}, {"LToe", "", ""}, {"RToe", "", ""}};

int FindBoneNamed(const Skeleton* skeleton, const char* name)
{
    int b = skeleton->FindBone(RStringB(name));
    if (b >= 0)
    {
        return b;
    }
    // (by name whatever its case)
    for (int i = 0; i < skeleton->NBones(); i++)
    {
        const char* bn = skeleton->GetBone(i);
        if (bn && SameName(bn, name))
        {
            return i;
        }
    }
    return -1;
}

// one of the bones it needs, by the stock name or Ghost Recon's
int FindBoneAny(const Skeleton* skeleton, int b)
{
    int r = FindBoneNamed(skeleton, kBoneNames[b]);
    for (int a = 0; a < 3 && r < 0; a++)
    {
        if (*kAlt[b][a])
        {
            r = FindBoneNamed(skeleton, kAlt[b][a]);
        }
    }
    return r;
}

Matrix3 Basis(Vector3Par dirIn, Vector3Par upHint)
{
    const Vector3 dir = dirIn.Normalized();
    Vector3 up = upHint - dir * dir.DotProduct(upHint);
    if (up.SquareSize() < 1e-8f)
    {
        up = fabs(dir.Y()) < 0.9f ? Vector3(0, 1, 0) : Vector3(1, 0, 0);
        up = up - dir * dir.DotProduct(up);
    }
    return Matrix3(MDirection, dir, up.Normalized());
}

// the turn about the axis across u and v that brings u onto v
Matrix3 Swing(Vector3Par u, Vector3Par v)
{
    const Vector3 w = u.CrossProduct(v);
    if (w.SquareSize() < 1e-10f)
    {
        return M3Identity;
    }
    const Vector3 q = w.Normalized();
    const Matrix3 U(MDirection, u.Normalized(), q);
    const Matrix3 V(MDirection, v.Normalized(), q);
    return V * U.InverseRotation();
}
} // namespace

struct Ragdoll::Joints
{
    bool ok = false;
    std::string why; // (what was missing, when not ok)
    int bone[NBoneNames];
    Vector3 pos[NJoints];
    int moves[NJoints]; // the bone index each joint moves with
    // (a bone of the skeleton the ragdoll has no frame of (a Ghost Recon
    // skeleton's own pelvis, hips, twist and helper bones): the mapped bone
    // whose points lie nearest its own, so its skin goes with that part, not
    // the chest; the owner 12-10, pelvises popping out and sinking)
    std::vector<int> follow;
    std::string unmapped; // (for the log)
};

namespace
{
// (by the model's address and name: a model freed with a mission leaves its
// address to another, which then took the first's joints, rods it fought
// against: one body somersaulted for seconds, the owner 12-10)
std::map<std::pair<const void*, std::string>, Ragdoll::Joints> s_joints;
std::string s_lastFailure;

const Ragdoll::Joints& FindJoints(const Skeleton* skeleton, LODShape* lShape, const WeightInfo& weights)
{
    const auto key = std::make_pair(static_cast<const void*>(lShape),
                                    std::string(lShape && lShape->GetName() ? (const char*)lShape->GetName() : "") +
                                        "|" + (skeleton ? (const char*)skeleton->GetName() : ""));
    auto it = s_joints.find(key);
    if (it != s_joints.end())
    {
        return it->second;
    }
    Ragdoll::Joints& j = s_joints[key];
    Shape* shape = lShape ? lShape->Level(0) : nullptr;
    if (!shape || shape->NPos() <= 0 || !skeleton)
    {
        j.why = !skeleton ? "no skeleton" : "no LOD 0";
        return j;
    }
    auto findBone = [&](const char* name) { return FindBoneNamed(skeleton, name); };
    for (int b = 0; b < NBoneNames; b++)
    {
        j.bone[b] = findBone(kBoneNames[b]);
        for (int a = 0; a < 3 && j.bone[b] < 0; a++)
        {
            if (*kAlt[b][a])
            {
                j.bone[b] = findBone(kAlt[b][a]);
            }
        }
        if (j.bone[b] < 0 && b < BLPrsty)
        {
            j.why = std::string("no bone '") + kBoneNames[b] + "' in skeleton '" +
                    (const char*)skeleton->GetName() + "' (" + std::to_string(skeleton->NBones()) + " bones:";
            for (int i = 0; i < skeleton->NBones() && i < 60; i++)
            {
                j.why += std::string(" ") + (const char*)skeleton->GetBone(i);
            }
            j.why += ")";
            return j;
        }
    }
    shape->SaveOriginalPos();
    const AnimationRTWeights& w = weights[0];
    const int n = shape->NPos();
    // each bone's points (those it moves by half or more), and its weight per point
    auto weightOf = [&](int i, int bone)
    {
        const AnimationRTWeight& wg = w[i];
        for (int k = 0; k < wg.Size(); k++)
        {
            if (wg[k].GetSel() == bone)
            {
                return wg[k].GetWeight();
            }
        }
        return 0.0f;
    };
    std::vector<std::vector<int>> pts(NBoneNames);
    for (int b = 0; b < NBoneNames; b++)
    {
        if (j.bone[b] < 0)
        {
            continue;
        }
        for (float least : {0.5f, 0.2f, 0.01f})
        {
            if (!pts[b].empty())
            {
                break;
            }
            for (int i = 0; i < n; i++)
            {
                if (weightOf(i, j.bone[b]) >= least)
                {
                    pts[b].push_back(i);
                }
            }
        }
        if (pts[b].empty() && b == BBricho)
        {
            // (Ghost Recon's us_soldier weights its whole pelvis to
            // SpineRoot01 and nothing to the bone we call the pelvis: take the
            // pelvis-named bones' points instead)
            for (int sb = 0; sb < skeleton->NBones(); sb++)
            {
                std::string lower = (const char*)skeleton->GetBone(sb);
                for (char& ch : lower)
                {
                    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                }
                if (sb == j.bone[b] || (lower.find("spineroot") == std::string::npos &&
                                        lower.find("pelvis") == std::string::npos &&
                                        lower.find("zadek") == std::string::npos && lower.find("hips") == std::string::npos))
                {
                    continue;
                }
                for (int i = 0; i < n; i++)
                {
                    if (weightOf(i, sb) >= 0.3f)
                    {
                        pts[b].push_back(i);
                    }
                }
            }
            if (!pts[b].empty())
            {
                j.unmapped += " (pelvis points from a pelvis-named bone: " + std::to_string(pts[b].size()) + ")";
            }
        }
        if (pts[b].empty() && b < BLPrsty)
        {
            j.why = std::string("bone '") + kBoneNames[b] + "' moves no point of LOD 0 (" + std::to_string(n) + " points)";
            return j;
        }
    }
    auto centroid = [&](const std::vector<int>& idx)
    {
        Vector3 s(VZero);
        for (int i : idx)
        {
            s += shape->OrigPos(i);
        }
        return idx.empty() ? s : s / float(idx.size());
    };
    // where two bones meet: the points both move, else the child's points
    // touching the parent's, else the child's nearest to them
    auto joint = [&](int parent, int child)
    {
        std::vector<int> both;
        for (int i = 0; i < n; i++)
        {
            if (weightOf(i, j.bone[parent]) > 0.1f && weightOf(i, j.bone[child]) > 0.1f)
            {
                both.push_back(i);
            }
        }
        if (both.size() >= 3)
        {
            return centroid(both);
        }
        std::vector<std::pair<float, int>> near;
        for (int c : pts[child])
        {
            float best = 1e9f;
            for (int p : pts[parent])
            {
                best = std::min(best, shape->OrigPos(c).Distance2(shape->OrigPos(p)));
            }
            near.push_back({best, c});
        }
        std::sort(near.begin(), near.end());
        std::vector<int> pick;
        for (size_t k = 0; k < near.size(); k++)
        {
            if (near[k].first < Square(0.03f) || pick.size() < std::max<size_t>(3, near.size() / 8))
            {
                pick.push_back(near[k].second);
            }
        }
        return centroid(pick);
    };
    // a bone's far end: its points furthest from where it starts
    auto end = [&](int b, Vector3Par from, int b2)
    {
        std::vector<int> all = pts[b];
        if (b2 >= 0 && j.bone[b2] >= 0)
        {
            all.insert(all.end(), pts[b2].begin(), pts[b2].end());
        }
        std::vector<std::pair<float, int>> far;
        for (int i : all)
        {
            far.push_back({-shape->OrigPos(i).Distance2(from), i});
        }
        std::sort(far.begin(), far.end());
        std::vector<int> pick;
        for (size_t k = 0; k < far.size() && k < std::max<size_t>(3, far.size() / 10); k++)
        {
            pick.push_back(far[k].second);
        }
        return centroid(pick);
    };
    j.pos[JHipL] = joint(BBricho, BLStehno), j.moves[JHipL] = j.bone[BLStehno];
    j.pos[JHipR] = joint(BBricho, BPStehno), j.moves[JHipR] = j.bone[BPStehno];
    j.pos[JWaist] = joint(BBricho, BZebra), j.moves[JWaist] = j.bone[BZebra];
    j.pos[JChest] = joint(BZebra, BHrudnik), j.moves[JChest] = j.bone[BHrudnik];
    j.pos[JNeck] = joint(BHrudnik, BKrk), j.moves[JNeck] = j.bone[BKrk];
    j.pos[JHead] = joint(BKrk, BHlava), j.moves[JHead] = j.bone[BHlava];
    j.pos[JHeadTop] = end(BHlava, j.pos[JHead], -1), j.moves[JHeadTop] = j.bone[BHlava];
    j.pos[JShL] = joint(BHrudnik, BLBiceps), j.moves[JShL] = j.bone[BLBiceps];
    j.pos[JElL] = joint(BLBiceps, BLLoket), j.moves[JElL] = j.bone[BLLoket];
    j.pos[JWrL] = joint(BLLoket, BLRuka), j.moves[JWrL] = j.bone[BLRuka];
    j.pos[JHaL] = end(BLRuka, j.pos[JWrL], -1), j.moves[JHaL] = j.bone[BLRuka];
    j.pos[JShR] = joint(BHrudnik, BPBiceps), j.moves[JShR] = j.bone[BPBiceps];
    j.pos[JElR] = joint(BPBiceps, BPLoket), j.moves[JElR] = j.bone[BPLoket];
    j.pos[JWrR] = joint(BPLoket, BPRuka), j.moves[JWrR] = j.bone[BPRuka];
    j.pos[JHaR] = end(BPRuka, j.pos[JWrR], -1), j.moves[JHaR] = j.bone[BPRuka];
    j.pos[JKnL] = joint(BLStehno, BLHolen), j.moves[JKnL] = j.bone[BLHolen];
    j.pos[JAnL] = joint(BLHolen, BLChodidlo), j.moves[JAnL] = j.bone[BLChodidlo];
    j.pos[JToL] = end(BLChodidlo, j.pos[JAnL], BLPrsty), j.moves[JToL] = j.bone[BLChodidlo];
    j.pos[JKnR] = joint(BPStehno, BPHolen), j.moves[JKnR] = j.bone[BPHolen];
    j.pos[JAnR] = joint(BPHolen, BPChodidlo), j.moves[JAnR] = j.bone[BPChodidlo];
    j.pos[JToR] = end(BPChodidlo, j.pos[JAnR], BPPrsty), j.moves[JToR] = j.bone[BPChodidlo];
    if (pts[BKrk].size() < 8)
    {
        // (a neck of a couple of points (Ibrahim's two) puts the neck and
        // head joints wherever those points are, at the back of the neck: set
        // them over the middle of the shoulders, as on the other men)
        Vector3 d = (j.pos[JShL] + j.pos[JShR]) * 0.5f - j.pos[JNeck];
        d[1] = 0;
        if (d.SquareSize() > Square(0.02f))
        {
            char buf[160];
            snprintf(buf, sizeof(buf), " (thin neck, %d points: neck and head moved %.2f,%.2f sideways/forwards)",
                     int(pts[BKrk].size()), d.X(), d.Z());
            j.unmapped += buf;
            j.pos[JNeck] += d, j.pos[JHead] += d;
        }
    }
    {
        // (the head's far end can be the face or a cap's peak on some models
        // (Ibrahim's lay 17 cm in front of the head joint, 3 cm above it):
        // the top of the head is its highest points instead, kept over the
        // head joint)
        std::vector<std::pair<float, int>> high;
        for (int i : pts[BHlava])
        {
            high.push_back({-shape->OrigPos(i).Y(), i});
        }
        std::sort(high.begin(), high.end());
        std::vector<int> pick;
        for (size_t k = 0; k < high.size() && k < std::max<size_t>(3, high.size() / 10); k++)
        {
            pick.push_back(high[k].second);
        }
        if (!pick.empty())
        {
            const Vector3 top = centroid(pick);
            // (at least 15 cm of head above the head joint: Ibrahim's head
            // joint sat high on a two-point neck, so his top was only 3 cm up)
            const float up = std::max(top.Y() - j.pos[JHead].Y(), 0.15f);
            {
                Vector3 side = top - j.pos[JHead];
                side[1] = 0;
                const float sl = side.Size();
                if (sl > 0.06f)
                {
                    side *= 0.06f / sl;
                }
                Vector3 t = j.pos[JHead] + side;
                t[1] = j.pos[JHead].Y() + up;
                if (t.Distance2(j.pos[JHeadTop]) > Square(0.04f))
                {
                    char buf[160];
                    snprintf(buf, sizeof(buf), " (head top moved %.2f,%.2f,%.2f -> %.2f,%.2f,%.2f)", j.pos[JHeadTop].X(),
                             j.pos[JHeadTop].Y(), j.pos[JHeadTop].Z(), t.X(), t.Y(), t.Z());
                    j.unmapped += buf;
                }
                j.pos[JHeadTop] = t;
            }
        }
    }
    {
        // (a thinly weighted spine gives joints that zigzag forward and back
        // (Ibrahim: 15 cm back, then 17 forward), so every spine rod starts
        // bent past its limits: keep the waist and chest within 5 cm of the
        // line from the hips to the neck, at their own heights)
        const Vector3 hipC = (j.pos[JHipL] + j.pos[JHipR]) * 0.5f;
        const Vector3 neck = j.pos[JNeck];
        const float h = neck.Y() - hipC.Y();
        if (h > 0.2f)
        {
            for (int jt : {JWaist, JChest})
            {
                const float t = std::clamp((j.pos[jt].Y() - hipC.Y()) / h, 0.05f, 0.95f);
                const Vector3 on = hipC + (neck - hipC) * t;
                Vector3 off = j.pos[jt] - on;
                off[1] = 0;
                const float ol = off.Size();
                if (ol > 0.05f)
                {
                    Vector3 p = on + off * (0.05f / ol);
                    p[1] = std::max(j.pos[jt].Y(), on.Y() - 0.1f);
                    char buf[160];
                    snprintf(buf, sizeof(buf), " (spine joint %d moved %.2f,%.2f,%.2f -> %.2f,%.2f,%.2f)", jt,
                             j.pos[jt].X(), j.pos[jt].Y(), j.pos[jt].Z(), p.X(), p.Y(), p.Z());
                    j.unmapped += buf;
                    j.pos[jt] = p;
                }
            }
        }
    }
    // (a sane body: the head above the hips, the hips apart)
    {
        j.follow.assign(skeleton->NBones(), -1);
        std::vector<bool> mapped(skeleton->NBones(), false);
        for (int b = 0; b < NBoneNames; b++)
        {
            if (j.bone[b] >= 0 && j.bone[b] < skeleton->NBones())
            {
                mapped[j.bone[b]] = true;
            }
        }
        for (int sb = 0; sb < skeleton->NBones(); sb++)
        {
            if (mapped[sb])
            {
                continue;
            }
            std::vector<int> own;
            for (int i = 0; i < n; i++)
            {
                if (weightOf(i, sb) >= 0.3f)
                {
                    own.push_back(i);
                }
            }
            if (own.empty())
            {
                continue;
            }
            // (by name first: a Ghost Recon skeleton's SpineRoot01 is its pelvis
            // and went with the left thigh, the stock civilian's buttocks
            // (zadek) with the elbows; the shoulder blades (rameno) go with
            // the chest)
            std::string lower = (const char*)skeleton->GetBone(sb);
            for (char& ch : lower)
            {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            auto named = [&](std::initializer_list<const char*> words)
            {
                for (const char* w : words)
                {
                    if (lower.find(w) != std::string::npos)
                    {
                        return true;
                    }
                }
                return false;
            };
            int byName = -1;
            if (named({"spineroot", "pelvis", "zadek", "hips", "panev", "hip_"}))
            {
                byName = j.bone[BBricho];
            }
            else if (named({"rameno", "clavicle", "shoulder", "lopatk"}))
            {
                byName = j.bone[BHrudnik];
            }
            if (byName >= 0)
            {
                j.follow[sb] = byName;
                char buf[160];
                snprintf(buf, sizeof(buf), " %s(%d pts)=>%s", (const char*)skeleton->GetBone(sb), int(own.size()),
                         (const char*)skeleton->GetBone(byName));
                j.unmapped += buf;
                continue;
            }
            const Vector3 c = centroid(own);
            int best = -1;
            float bestD = 1e18f;
            for (int b = 0; b < NBoneNames; b++)
            {
                if (j.bone[b] < 0)
                {
                    continue;
                }
                for (int i : pts[b])
                {
                    const float d = shape->OrigPos(i).Distance2(c);
                    if (d < bestD)
                    {
                        bestD = d, best = j.bone[b];
                    }
                }
            }
            j.follow[sb] = best;
            char buf[160];
            snprintf(buf, sizeof(buf), " %s(%d pts)->%s", (const char*)skeleton->GetBone(sb), int(own.size()),
                     best >= 0 ? (const char*)skeleton->GetBone(best) : "-");
            j.unmapped += buf;
        }
    }
    {
        // (left and right as the limits take them: his front is the hips'
        // left-to-right crossed with up. A model whose 'left' bones are on his
        // right (the stock civilian's, turned about in its file) got its knees
        // and hips limited backwards: the legs kicked up over him and he lay
        // arched, the owner 12-10. His feet say which way he faces; where they
        // disagree, his sides swap)
        const Vector3 up(0, 1, 0);
        Vector3 hipFwd = (j.pos[JHipR] - j.pos[JHipL]).CrossProduct(up);
        Vector3 feet = (j.pos[JToL] - j.pos[JAnL]) + (j.pos[JToR] - j.pos[JAnR]);
        hipFwd[1] = 0, feet[1] = 0;
        {
            char buf[200];
            snprintf(buf, sizeof(buf), " (front from hips %.2f,%.2f, from feet %.2f,%.2f)", hipFwd.X(), hipFwd.Z(), feet.X(),
                     feet.Z());
            j.unmapped += buf;
        }
        if (hipFwd.SquareSize() > 1e-6f && feet.SquareSize() > 1e-4f &&
            hipFwd.Normalized().DotProduct(feet.Normalized()) < -0.3f)
        {
            const int jp[][2] = {{JHipL, JHipR}, {JShL, JShR}, {JElL, JElR}, {JWrL, JWrR},
                                 {JHaL, JHaR},   {JKnL, JKnR}, {JAnL, JAnR}, {JToL, JToR}};
            for (const auto& pr : jp)
            {
                std::swap(j.pos[pr[0]], j.pos[pr[1]]);
                std::swap(j.moves[pr[0]], j.moves[pr[1]]);
            }
            const int bp[][2] = {{BLBiceps, BPBiceps}, {BLLoket, BPLoket},       {BLRuka, BPRuka},  {BLStehno, BPStehno},
                                 {BLHolen, BPHolen},   {BLChodidlo, BPChodidlo}, {BLPrsty, BPPrsty}};
            for (const auto& pr : bp)
            {
                std::swap(j.bone[pr[0]], j.bone[pr[1]]);
            }
            j.unmapped += " (sides swapped: his feet point against the hips' front)";
        }
    }
    j.ok = j.pos[JHeadTop].Y() > j.pos[JHipL].Y() + 0.5f && j.pos[JHipL].Distance(j.pos[JHipR]) > 0.08f;
    if (!j.ok)
    {
        char buf[200];
        snprintf(buf, sizeof(buf), "joints odd: head top y %.2f, hips y %.2f, %.2f apart", j.pos[JHeadTop].Y(),
                 j.pos[JHipL].Y(), j.pos[JHipL].Distance(j.pos[JHipR]));
        j.why = buf;
    }
    return j;
}

constexpr float kRifleLength = 0.7f; // (grip to muzzle, near enough)

Vector3 Xform(const Matrix4& m, Vector3Par p)
{
    return Vector3(VFastTransform, m, p);
}
} // namespace

std::shared_ptr<Ragdoll> Ragdoll::Create(const Skeleton* skeleton, LODShape* shape, const WeightInfo& weights,
                                         const Matrix4Array& pose, const Matrix4& toWorld, Vector3Par speed)
{
    const Joints& j = FindJoints(skeleton, shape, weights);
    s_lastFailure = j.why;
    if (!j.ok || pose.Size() <= 0)
    {
        if (j.ok)
        {
            s_lastFailure = "no pose";
        }
        return nullptr;
    }
    for (int b = 0; b < NBoneNames; b++)
    {
        if (j.bone[b] >= pose.Size())
        {
            return nullptr;
        }
    }
    auto r = std::make_shared<Ragdoll>();
    r->_nBones = pose.Size();
    r->_toWorld0 = toWorld;
    r->_pose0.resize(pose.Size());
    for (int i = 0; i < pose.Size(); i++)
    {
        r->_pose0[i] = pose[i];
    }
    r->_x.resize(NJoints);
    r->_xp.resize(NJoints);
    r->_x0.resize(NJoints);
    r->_bindJoint.assign(j.pos, j.pos + NJoints);
    {
        // (the hips' backward limit from how his model stands: the stock
        // civilian's waist sits behind his hips, so his thighs stood past the
        // 10 degree limit already, and falling on his back the limit threw
        // both legs up over him, the owner 12-10)
        const Vector3 hipMid = (j.pos[JHipL] + j.pos[JHipR]) * 0.5f;
        const Vector3 up = j.pos[JWaist] - hipMid;
        const Vector3 side = j.pos[JHipR] - j.pos[JHipL];
        const Vector3 fwd = side.CrossProduct(up);
        if (fwd.SquareSize() > 1e-8f)
        {
            const Vector3 f = fwd.Normalized();
            const int legs[2][2] = {{JHipL, JKnL}, {JHipR, JKnR}};
            for (int leg = 0; leg < 2; leg++)
            {
                const Vector3 d = j.pos[legs[leg][1]] - j.pos[legs[leg][0]];
                if (d.SquareSize() > 1e-8f)
                {
                    const float b0 = d.Normalized().DotProduct(f);
                    // (only logged now: widened, Ibrahim's (his hips stand forward
                    // of his spine) went to -0.61 and he folded; the civilian's
                    // stayed -0.17 and his kick was something else)
                    (void)b0;
                }
            }
            if (std::getenv("GPDBG_RAGDOLL"))
            {
                LOG_INFO(Physics, "Ragdoll: hips' back limits {:.2f} {:.2f}", r->_hipBackMin[0], r->_hipBackMin[1]);
            }
        }
    }
    r->_jointBone.assign(j.moves, j.moves + NJoints);
    r->_follow = j.follow;
    if (std::getenv("GPDBG_RAGDOLL") && !j.unmapped.empty())
    {
        LOG_INFO(Physics, "Ragdoll: skeleton '{}' bones without a frame:{}", (const char*)skeleton->GetName(), j.unmapped);
    }
    if (std::getenv("GPDBG_RAGDOLL"))
    {
        // (where it found each joint on the model as made: a misplaced one
        // makes rods the solver fights, and the body spins)
        std::string js;
        for (int i = 0; i < NJoints; i++)
        {
            char buf[64];
            snprintf(buf, sizeof(buf), " %d[%.2f,%.2f,%.2f]", i, j.pos[i].X(), j.pos[i].Y(), j.pos[i].Z());
            js += buf;
        }
        LOG_INFO(Physics, "Ragdoll: '{}' joints:{}", shape && shape->GetName() ? (const char*)shape->GetName() : "-", js);
    }
    r->_ground.assign(NJoints, -1e9f);
    r->_radius.resize(NJoints);
    const float h0 = 1.0f / 90;
    r->_hPrev = h0;
    for (int i = 0; i < NJoints; i++)
    {
        r->_x[i] = r->_x0[i] = Xform(toWorld, Xform(pose[j.moves[i]], j.pos[i]));
        r->_xp[i] = r->_x[i] - speed * h0;
        const bool torso = i <= JNeck || i == JShL || i == JShR;
        const bool tip = i == JHaL || i == JHaR || i == JToL || i == JToR;
        r->_radius[i] = torso ? 0.11f : i == JHead || i == JHeadTop ? 0.09f : tip ? 0.04f : 0.06f;
    }
    // rods: the bones themselves, rigid
    auto rod = [&](int a, int b, float lo, float hi, float stiff)
    {
        const float l = r->_x0[a].Distance(r->_x0[b]);
        r->_rods.push_back({a, b, l * lo, l * hi, stiff});
    };
    auto rigid = [&](int a, int b) { rod(a, b, 1, 1, 1); };
    const int lower[] = {JHipL, JHipR, JWaist};
    const int upper[] = {JChest, JNeck, JShL, JShR};
    for (int a = 0; a < 3; a++)
    {
        for (int b = a + 1; b < 3; b++)
        {
            rigid(lower[a], lower[b]);
        }
    }
    for (int a = 0; a < 4; a++)
    {
        for (int b = a + 1; b < 4; b++)
        {
            rigid(upper[a], upper[b]);
        }
    }
    rigid(JWaist, JChest);
    // (the spine bends a little between the hips and the chest)
    for (int a : lower)
    {
        for (int b : upper)
        {
            if (a != JWaist || b != JChest)
            {
                rod(a, b, 0.96f, 1.03f, 0.8f);
            }
        }
    }
    rigid(JNeck, JHead);
    rigid(JHead, JHeadTop);
    rod(JHeadTop, JChest, 0.93f, 1.04f, 0.8f); // (the neck bends so far)
    rod(JHead, JShL, 0.86f, 1.1f, 0.7f);
    rod(JHead, JShR, 0.86f, 1.1f, 0.7f);
    // limbs: the bones rigid, a knee or an elbow bending from straight to folded
    auto limb = [&](int a, int b, int c, int d, float fold, float foldEnd)
    {
        rigid(a, b);
        rigid(b, c);
        rigid(c, d);
        const float l1 = r->_x0[a].Distance(r->_x0[b]), l2 = r->_x0[b].Distance(r->_x0[c]);
        const float l3 = r->_x0[c].Distance(r->_x0[d]);
        r->_rods.push_back({a, c, (l1 + l2) * fold, l1 + l2, 1});
        r->_rods.push_back({b, d, (l2 + l3) * foldEnd, l2 + l3, 1});
    };
    limb(JShL, JElL, JWrL, JHaL, 0.34f, 0.86f);
    limb(JShR, JElR, JWrR, JHaR, 0.34f, 0.86f);
    limb(JHipL, JKnL, JAnL, JToL, 0.5f, 0.9f);
    limb(JHipR, JKnR, JAnR, JToR, 0.5f, 0.9f);
    // (the legs don't fold up over the chest, nor pass through each other)
    auto bindDist = [&](int a, int b) { return j.pos[a].Distance(j.pos[b]); };
    // (the hips: the thigh lifted forwards to about the chest, hardly back
    // past straight, and out to the side or across only so far)
    r->_rods.push_back({JKnL, JNeck, bindDist(JKnL, JNeck) * 0.62f, bindDist(JKnL, JNeck) * 1.02f, 0.9f});
    r->_rods.push_back({JKnR, JNeck, bindDist(JKnR, JNeck) * 0.62f, bindDist(JKnR, JNeck) * 1.02f, 0.9f});
    r->_rods.push_back({JKnL, JHipR, bindDist(JKnL, JHipR) * 0.8f, bindDist(JKnL, JHipR) * 1.22f, 0.8f});
    r->_rods.push_back({JKnR, JHipL, bindDist(JKnR, JHipL) * 0.8f, bindDist(JKnR, JHipL) * 1.22f, 0.8f});
    r->_rods.push_back({JKnL, JKnR, 0.1f, 2.0f, 0.5f});
    r->_rods.push_back({JAnL, JAnR, 0.1f, 2.0f, 0.5f});
    r->_rods.push_back({JElL, JHipR, 0.12f, 3.0f, 0.5f});
    r->_rods.push_back({JElR, JHipL, 0.12f, 3.0f, 0.5f});

    // the bones' frames (parents first)
    auto torso = [&](int bone, int origin, int a0, int a1, int s0, int s1)
    {
        r->_frames.push_back({j.bone[bone], 0, origin, a0, a1, s0, s1, -1});
        return int(r->_frames.size()) - 1;
    };
    auto swing = [&](int bone, int origin, int a1, int parent)
    {
        if (j.bone[bone] < 0)
        {
            return -1;
        }
        r->_frames.push_back({j.bone[bone], 1, origin, origin, a1, 0, 0, parent});
        return int(r->_frames.size()) - 1;
    };
    const int fPelvis = torso(BBricho, JWaist, -1, JWaist, JHipL, JHipR);
    torso(BZebra, JChest, JWaist, JChest, JShL, JShR);
    const int fChest = torso(BHrudnik, JNeck, JChest, JNeck, JShL, JShR);
    r->_chestFrame = fChest;
    const int fNeck = swing(BKrk, JNeck, JHead, fChest);
    swing(BHlava, JHead, JHeadTop, fNeck);
    // (an upper arm or a thigh also turned about itself as its elbow or knee
    // bends, the forearm or shin then bending in its own plane: swung only, a
    // leg turned out bent its shin sideways off a thigh facing forwards, the
    // knee and elbow twisted, the owner 12-10)
    auto twisted = [&](int f, int c, int s0, int s1)
    {
        if (f >= 0)
        {
            r->_frames[f].c = c, r->_frames[f].s0 = s0, r->_frames[f].s1 = s1;
        }
        return f;
    };
    const int fLB = twisted(swing(BLBiceps, JShL, JElL, fChest), JWrL, JShL, JShR);
    const int fLL = swing(BLLoket, JElL, JWrL, fLB);
    swing(BLRuka, JWrL, JHaL, fLL);
    const int fPB = twisted(swing(BPBiceps, JShR, JElR, fChest), JWrR, JShL, JShR);
    const int fPL = swing(BPLoket, JElR, JWrR, fPB);
    r->_handFrame = swing(BPRuka, JWrR, JHaR, fPL);
    // the rifle (and what else rides on the weapon's bone) held in his right
    // hand as he falls, not carried along by his chest
    for (const char* gun : {"zbran", "Weapon", "weapon"})
    {
        const int b = skeleton ? skeleton->FindBone(RStringB(gun)) : -1;
        if (b >= 0 && b < r->_nBones)
        {
            r->_gunBones.push_back(b);
        }
    }
    // the rifle itself: its grip in his hand, its barrel along the weapon
    // bone's forward as he died; held as he falls, let go once he is down,
    // then lying where it drops, not through him or the ground
    if (!r->_gunBones.empty() && r->_handFrame >= 0)
    {
        const Matrix4 g = toWorld * pose[r->_gunBones[0]];
        Vector3 u = Xform(g, Vector3(0, 0, 1)) - Xform(g, VZero);
        if (u.SquareSize() > 1e-8f)
        {
            u = u.Normalized();
            r->_rifle = true;
            r->_rifleHeld = true;
            r->_rifleG0 = r->_x0[JHaR];
            r->_rifleU0 = u;
            const Vector3 up = Xform(g, Vector3(0, 1, 0)) - Xform(g, VZero);
            r->_rifleUpW0 = up.SquareSize() > 1e-8f ? up.Normalized() : Vector3(0, 1, 0);
            r->_rifleG = r->_rifleG0;
            r->_rifleM = r->_rifleG0 + u * kRifleLength;
            r->_rifleGp = r->_rifleG - speed * h0;
            r->_rifleMp = r->_rifleM - speed * h0;
        }
    }
    const int fLS = twisted(swing(BLStehno, JHipL, JKnL, fPelvis), JAnL, JHipL, JHipR);
    const int fLH = swing(BLHolen, JKnL, JAnL, fLS);
    swing(BLChodidlo, JAnL, JToL, fLH);
    swing(BLPrsty, JAnL, JToL, fLH);
    const int fPS = twisted(swing(BPStehno, JHipR, JKnR, fPelvis), JAnR, JHipL, JHipR);
    const int fPH = swing(BPHolen, JKnR, JAnR, fPS);
    swing(BPChodidlo, JAnR, JToR, fPH);
    swing(BPPrsty, JAnR, JToR, fPH);
    r->_basis0.resize(r->_frames.size());
    for (size_t f = 0; f < r->_frames.size(); f++)
    {
        const BoneFrame& bf = r->_frames[f];
        if (bf.kind == 0)
        {
            const Vector3 a0 = bf.a0 < 0 ? (r->_x0[JHipL] + r->_x0[JHipR]) * 0.5f : r->_x0[bf.a0];
            r->_basis0[f] = Basis(r->_x0[bf.a1] - a0, r->_x0[bf.s1] - r->_x0[bf.s0]);
        }
        else
        {
            r->_basis0[f] = Basis(r->_x0[bf.a1] - r->_x0[bf.a0], Vector3(0, 1, 0));
        }
    }
    return r;
}

Vector3 Ragdoll::Mid(int a0) const
{
    return a0 < 0 ? (_x[JHipL] + _x[JHipR]) * 0.5f : _x[a0];
}

Vector3 Ragdoll::Centre() const
{
    return (_x[JWaist] + _x[JChest]) * 0.5f;
}

float Ragdoll::Trace(int& fastest, float& lowY, float& highY) const
{
    float best = 0;
    fastest = -1, lowY = 1e9f, highY = -1e9f;
    const float h = _hPrev > 1e-4f ? _hPrev : 1.0f / 60;
    for (int i = 0; i < NJoints && i < int(_x.size()); i++)
    {
        const float v = _x[i].Distance(_xp[i]) / h;
        if (v > best)
        {
            best = v, fastest = i;
        }
        lowY = std::min(lowY, _x[i].Y()), highY = std::max(highY, _x[i].Y());
    }
    return best;
}

void Ragdoll::Kick(Vector3Par worldPoint, Vector3Par vel, float radius, float whole)
{
    const float h = _hPrev;
    for (int i = 0; i < NJoints; i++)
    {
        const float d = _x[i].Distance(worldPoint);
        const float near = radius > 0 ? std::max(0.0f, 1 - d / radius) : 0.0f;
        _xp[i] -= vel * ((whole + (1 - whole) * near) * h);
    }
    _settled = false;
    _stillFor = 0;
    _xs.clear();
}

void Ragdoll::Solve()
{
    static const float invMass[NJoints] = {
        0.25f, 0.25f, 0.25f, 0.25f, 0.4f, 0.45f, 0.5f, 0.4f, 0.6f, 0.75f, 0.8f, 0.4f, 0.6f, 0.75f, 0.8f, 0.45f, 0.65f, 0.8f, 0.45f, 0.65f, 0.8f,
    };
    for (const Rod& r : _rods)
    {
        const Vector3 d = _x[r.b] - _x[r.a];
        const float l = d.Size();
        if (l < 1e-5f)
        {
            continue;
        }
        const float t = l < r.minL ? r.minL : l > r.maxL ? r.maxL : l;
        if (t == l)
        {
            continue;
        }
        const float wa = invMass[r.a], wb = invMass[r.b];
        const Vector3 corr = d * ((l - t) / l * r.stiff / (wa + wb));
        _x[r.a] += corr * wa;
        _x[r.b] -= corr * wb;
    }
    // (the limits below absorb what pushes into them, the owner 12-09: a limit's push
    // moved the joint and so, Verlet's speed being its travel, gave it speed
    // back out of the limit: the body sprang off its own limits. Now the step
    // before moves with it, so the push stops the limb dead; and each limit is
    // cushioned, a gentle push starting a little short of it, so a limb slows
    // as it nears the end of its reach instead of slamming into it.
    // GHOSTPOINT_RAGDOLL_ABSORB=0..1 (1 dead stop, 0 the old springing),
    // GHOSTPOINT_RAGDOLL_CUSHION the cushion's width (0 none))
    static const float absorb = std::getenv("GHOSTPOINT_RAGDOLL_ABSORB")
                                    ? std::clamp(float(atof(std::getenv("GHOSTPOINT_RAGDOLL_ABSORB"))), 0.0f, 1.0f)
                                    : 0.85f;
    static const float cushion = std::getenv("GHOSTPOINT_RAGDOLL_CUSHION")
                                     ? std::max(0.0f, float(atof(std::getenv("GHOSTPOINT_RAGDOLL_CUSHION"))))
                                     : 0.08f;
    const float cushionK = 0.07f; // (per pass of the solver's eight: about 40% of the way a step)
    auto move = [&](int i, Vector3Par v)
    {
        _x[i] += v;
        _xp[i] += v * absorb;
    };
    // knees bend forwards only
    const Vector3 up = _x[JWaist] - Mid(-1);
    const Vector3 fwd = (_x[JHipR] - _x[JHipL]).CrossProduct(up);
    // the hips: each thigh within a hip's reach about the pelvis: lifted
    // forwards to a little past level (about 120 degrees from standing), back
    // about 10, out about 40 and across about 20 (a knee to the chest, a leg
    // folded over the body, the splits: none of those)
    if (fwd.SquareSize() > 1e-8f && up.SquareSize() > 1e-8f)
    {
        const Vector3 f = fwd.Normalized();
        const Vector3 side = (_x[JHipR] - _x[JHipL]).Normalized();
        const Vector3 u = f.CrossProduct(side); // (up the body, square to the other two)
        const int legs[2][2] = {{JHipL, JKnL}, {JHipR, JKnR}};
        for (int leg = 0; leg < 2; leg++)
        {
            const int hip = legs[leg][0], knee = legs[leg][1];
            const Vector3 d = _x[knee] - _x[hip];
            const float L = d.Size();
            if (L < 1e-4f)
            {
                continue;
            }
            const float outward = leg == 0 ? -1.0f : 1.0f; // (left leg out is -side)
            // (m: how far inside the limits; k: how much of the way)
            for (const auto [m, k] : {std::pair<float, float>{0.0f, 1.0f}, {cushion, cushionK}})
            {
                if (k <= 0 || (m > 0 && cushion <= 0))
                {
                    continue;
                }
                const Vector3 dd = _x[knee] - _x[hip];
                float a = dd.DotProduct(u) / L, b = dd.DotProduct(f) / L, c = dd.DotProduct(side) / L;
                const float a0 = a, b0 = b, c0 = c;
                a = std::min(a, 0.5f - m);
                b = std::max(b, _hipBackMin[leg] + m); // (back: about 10 degrees, or as he stands)
                c = outward > 0 ? std::clamp(c, -0.34f + m, 0.64f - m) : std::clamp(c, -0.64f + m, 0.34f - m);
                if (a == a0 && b == b0 && c == c0)
                {
                    continue;
                }
                Vector3 want = u * a + f * b + side * c;
                if (want.SquareSize() < 1e-8f)
                {
                    continue;
                }
                want = _x[hip] + want.Normalized() * L;
                const Vector3 corr = (want - _x[knee]) * k;
                move(knee, corr * 0.8f);
                move(hip, corr * -0.2f);
            }
        }
    }
    // the shoulders and the neck: each upper arm, and the head, within its
    // reach about the chest. An arm goes up overhead or across the chest, but
    // hardly back behind him; the head nods forwards, but tips back and sideways
    // only so far
    {
        const Vector3 cu = _x[JNeck] - _x[JChest];
        const Vector3 cs = _x[JShR] - _x[JShL];
        const Vector3 cf = cs.CrossProduct(cu);
        if (cf.SquareSize() > 1e-8f && cu.SquareSize() > 1e-8f && cs.SquareSize() > 1e-8f)
        {
            const Vector3 f = cf.Normalized(), side = cs.Normalized();
            const Vector3 u = f.CrossProduct(side);
            // (keep the direction from j0 to j1 with: up >= aMin, forwards >=
            // bMin, outwards >= cMin; corrections shared wj1 : wj0)
            auto cone = [&](int j0, int j1, int j2, float outward, float aMin, float bMin, float cMin, float w1)
            {
                for (const auto [m, k] : {std::pair<float, float>{0.0f, 1.0f}, {cushion, cushionK}})
                {
                    if (m > 0 && cushion <= 0)
                    {
                        continue;
                    }
                    const Vector3 d = _x[j1] - _x[j0];
                    const float L = d.Size();
                    if (L < 1e-4f)
                    {
                        return;
                    }
                    // (a bound at -1 is none: no cushion short of it)
                    const float mm = m;
                    auto in = [mm](float lo) { return lo <= -0.999f ? lo : lo + mm; };
                    float a = d.DotProduct(u) / L, b = d.DotProduct(f) / L, c = d.DotProduct(side) / L * outward;
                    const float a0 = a, b0 = b, c0 = c;
                    a = std::max(a, in(aMin));
                    b = std::max(b, in(bMin));
                    c = std::max(c, in(cMin));
                    if (a == a0 && b == b0 && c == c0)
                    {
                        continue;
                    }
                    Vector3 want = u * a + f * b + side * (c * outward);
                    if (want.SquareSize() < 1e-8f)
                    {
                        continue;
                    }
                    const Vector3 corr = (_x[j0] + want.Normalized() * L - _x[j1]) * k;
                    move(j1, corr * w1);
                    if (j2 >= 0)
                    {
                        move(j2, corr * w1); // (the next joint carried with it)
                    }
                    move(j0, corr * (-(1 - w1) * 0.5f));
                }
            };
            // (arms: about 30 degrees behind the body at most, across the chest
            // to about 50 degrees)
            cone(JShL, JElL, -1, -1, -1.0f, -0.5f, -0.75f, 0.8f);
            cone(JShR, JElR, -1, 1, -1.0f, -0.5f, -0.75f, 0.8f);
            // (the head: within about 55 degrees of the spine's line, and back
            // about 25)
            cone(JNeck, JHeadTop, JHead, 1, 0.57f, -0.42f, -1.0f, 0.7f);
        }
    }
    // knees and elbows: hinges, bending one way only. The hinge's axis is the
    // body's across (the hips' for a knee, the shoulders' for an elbow); the
    // joint is kept on its own side of the line from the end before it to the
    // end after it: a knee in front of it, an elbow behind it, as a limb hanging
    // down has them, and turning with the limb as it swings about the axis
    {
        const Vector3 hips = _x[JHipR] - _x[JHipL], shoulders = _x[JShR] - _x[JShL];
        struct Hinge
        {
            int a, b, c;
            float sign;
            bool leg;
        };
        static const Hinge hinges[] = {{JHipL, JKnL, JAnL, 1, true},
                                       {JHipR, JKnR, JAnR, 1, true},
                                       {JShL, JElL, JWrL, -1, false},
                                       {JShR, JElR, JWrR, -1, false}};
        for (const Hinge& hg : hinges)
        {
            const Vector3& axis = hg.leg ? hips : shoulders;
            Vector3 k = (_x[hg.c] - _x[hg.a]).CrossProduct(axis) * hg.sign;
            if (k.SquareSize() < 1e-8f)
            {
                continue;
            }
            k = k.Normalized();
            const Vector3 m = (_x[hg.a] + _x[hg.c]) * 0.5f;
            const float d = (_x[hg.b] - m).DotProduct(k);
            const float minBend = 0.01f;
            // (the hard stop, then the cushion a few centimetres before it)
            const float soft = minBend + cushion * 0.4f;
            const float need = d < minBend ? minBend - d : d < soft ? (soft - d) * cushionK : 0.0f;
            if (need > 0)
            {
                const Vector3 push = k * need;
                move(hg.b, push * 0.7f);
                move(hg.a, push * -0.1f);
                move(hg.c, push * -0.2f);
            }
        }
    }
    // the ankles (the owner 12-10: the feet bent too far): the foot from the shin
    // between pointed (about 50 degrees past square) and pulled up (about 20),
    // and turned in or out about 20; the toe moves, the ankle a little
    {
        const Vector3 hips = _x[JHipR] - _x[JHipL];
        const int feet[2][3] = {{JKnL, JAnL, JToL}, {JKnR, JAnR, JToR}};
        for (const auto& ft : feet)
        {
            const Vector3 shin = _x[ft[1]] - _x[ft[0]];
            if (shin.SquareSize() < 1e-6f)
            {
                continue;
            }
            const Vector3 sn = shin.Normalized();
            Vector3 side = hips - sn * sn.DotProduct(hips);
            if (side.SquareSize() < 1e-6f)
            {
                continue;
            }
            side = side.Normalized();
            const Vector3 fw = side.CrossProduct(sn); // (square to both: the foot's forward, by sign below)
            for (const auto [m, k] : {std::pair<float, float>{0.0f, 1.0f}, {cushion, cushionK}})
            {
                if (m > 0 && cushion <= 0)
                {
                    continue;
                }
                const Vector3 d = _x[ft[2]] - _x[ft[1]];
                const float L = d.Size();
                if (L < 1e-4f)
                {
                    break;
                }
                // (a: along the shin, + pointed; c: sideways; b: forwards)
                float a = d.DotProduct(sn) / L, c = d.DotProduct(side) / L, b = d.DotProduct(fw) / L;
                const float a0 = a, c0 = c;
                a = std::clamp(a, -0.34f + m, 0.77f - m);
                c = std::clamp(c, -0.34f + m, 0.34f - m);
                if (a == a0 && c == c0)
                {
                    continue;
                }
                const float bb = std::sqrt(std::max(0.0f, 1 - a * a - c * c));
                const Vector3 want = (sn * a + side * c + fw * (b < 0 ? -bb : bb)) * L;
                const Vector3 corr = (_x[ft[1]] + want - _x[ft[2]]) * k;
                move(ft[2], corr * 0.85f);
                move(ft[1], corr * -0.15f);
            }
        }
    }
}

// (the rifle out of his hand and lying, not stood on an end: the body isn't
// settled before it; frozen with him, it stood up out of him as a post)
// (his limbs kept out of his own body and out of each other, the owner 12-09: arms
// sank into the chest and legs through each other; only bones joined to each
// other were kept apart before. The torso is two capsules, pelvis to chest and
// chest to neck, the head a ball; points along the arms and legs are pushed
// out of them, the limb taking most of the push, and the pushes absorbed like
// the joint limits' so nothing springs off them. GHOSTPOINT_RAGDOLL_NO_SELF=1 off)
void Ragdoll::SelfCollide()
{
    static const bool off = std::getenv("GHOSTPOINT_RAGDOLL_NO_SELF") != nullptr;
    if (off)
    {
        return;
    }
    static const float absorb = std::getenv("GHOSTPOINT_RAGDOLL_ABSORB")
                                    ? std::clamp(float(atof(std::getenv("GHOSTPOINT_RAGDOLL_ABSORB"))), 0.0f, 1.0f)
                                    : 0.85f;
    auto move = [&](int i, Vector3Par v)
    {
        _x[i] += v;
        _xp[i] += v * absorb;
    };
    // a point on a limb: a joint (b < 0) or the middle of a bone a..b
    struct LimbPt
    {
        int a, b;
        float r;
    };
    auto at = [&](const LimbPt& p) { return p.b < 0 ? _x[p.a] : (_x[p.a] + _x[p.b]) * 0.5f; };
    // (push a limb point by v: a joint whole, a bone's middle half to each end)
    auto pushLimb = [&](const LimbPt& p, Vector3Par v)
    {
        if (p.b < 0)
        {
            move(p.a, v);
        }
        else
        {
            move(p.a, v);
            move(p.b, v);
        }
    };
    auto closest = [](Vector3Par a, Vector3Par b, Vector3Par p, float& t)
    {
        const Vector3 ab = b - a;
        const float l2 = ab.SquareSize();
        t = l2 > 1e-8f ? std::clamp((p - a).DotProduct(ab) / l2, 0.0f, 1.0f) : 0.0f;
        return a + ab * t;
    };
    const Vector3 pelvis = Mid(-1);
    // (the pair's reach: on the first call, no more than the distance it
    // starts at (Troska's stock civilian started with limbs inside his body
    // and kicked them up over him, the owner 12-10), later as recorded)
    int pairIdx = 0;
    auto reach = [&](float r, float l)
    {
        const int i = pairIdx++;
        if (!_selfInit)
        {
            _selfR.push_back(l < r ? std::max(l * 0.95f, 0.0f) : r);
        }
        if (i >= int(_selfR.size()))
        {
            return r;
        }
        // (and once they come apart, their full reach again)
        _selfR[i] = std::min(r, std::max(_selfR[i], l));
        return _selfR[i];
    };
    static const bool dbg = std::getenv("GPDBG_RAGDOLL") != nullptr;
    auto note = [&](float depth)
    {
        if (!dbg || _age > 2.0f)
        {
            return;
        }
        const int i = pairIdx - 1;
        if (int(_selfDepth.size()) <= i)
        {
            _selfDepth.resize(i + 1, 0.0f);
        }
        _selfDepth[i] = std::max(_selfDepth[i], depth);
    };
    // the arms: elbows, forearms, wrists, hands against the torso and the head
    static const LimbPt arms[] = {{JElL, -1, 0.05f}, {JElL, JWrL, 0.045f}, {JWrL, -1, 0.04f}, {JHaL, -1, 0.04f},
                                  {JElR, -1, 0.05f}, {JElR, JWrR, 0.045f}, {JWrR, -1, 0.04f}, {JHaR, -1, 0.04f}};
    // the legs: knees, shins, ankles, toes against the torso (a smaller
    // margin low down: knelt on his heels, the heels sit close under him)
    static const LimbPt legs[] = {{JKnL, -1, 0.06f}, {JKnL, JAnL, 0.05f}, {JAnL, -1, 0.04f}, {JToL, -1, 0.03f},
                                  {JKnR, -1, 0.06f}, {JKnR, JAnR, 0.05f}, {JAnR, -1, 0.04f}, {JToR, -1, 0.03f}};
    struct Seg
    {
        int a, b; // (a < 0: the pelvis' middle)
        float r;
    };
    const Seg torso[] = {{-1, JChest, 0.11f}, {JChest, JNeck, 0.11f}};
    auto torsoPush = [&](const LimbPt& p, const Seg& s, float extra, float bodyShare)
    {
        const Vector3 a = s.a < 0 ? pelvis : _x[s.a];
        const Vector3 b = _x[s.b];
        const Vector3 q = at(p);
        float t;
        const Vector3 c = closest(a, b, q, t);
        const Vector3 d = q - c;
        const float l = d.Size();
        const float r = reach(s.r + p.r + extra, l);
        if (l >= r || l < 1e-5f)
        {
            return;
        }
        const Vector3 n = d * (1.0f / l);
        const float depth = r - l;
        note(depth);
        // (the limb most of the way, the body a little (bodyShare): an arm doesn't shove a man over)
        pushLimb(p, n * (depth * (1 - bodyShare)));
        const Vector3 back = n * (-depth * bodyShare);
        if (s.a < 0)
        {
            move(JHipL, back * (1 - t));
            move(JHipR, back * (1 - t));
        }
        else
        {
            move(s.a, back * (1 - t));
        }
        move(s.b, back * t);
    };
    for (const LimbPt& p : arms)
    {
        for (const Seg& s : torso)
        {
            torsoPush(p, s, 0, 0.2f);
        }
        // the head
        const Vector3 d = at(p) - _x[JHead];
        const float l = d.Size(), r = reach(0.1f + p.r, l);
        if (l < r && l > 1e-5f)
        {
            note(r - l);
            pushLimb(p, d * ((r - l) / l * 0.8f));
            move(JHead, d * (-(r - l) / l * 0.2f));
        }
    }
    // (a leg out of the body the leg moves alone: pushing his hips back drove
    // the pelvis down through the ground under a leg, the owner 12-10)
    for (const LimbPt& p : legs)
    {
        torsoPush(p, torso[0], -0.04f, 0.0f);
        torsoPush(p, torso[1], 0, 0.0f);
    }
    // the legs apart from each other: knee from knee, shin from shin, ankle from ankle
    for (int k = 0; k < 4; k++)
    {
        const LimbPt& l = legs[k];
        const LimbPt& r = legs[k + 4];
        const Vector3 d = at(r) - at(l);
        const float dist = d.Size(), minD = reach(l.r + r.r, d.Size());
        if (dist < minD && dist > 1e-5f)
        {
            note(minD - dist);
            const Vector3 v = d * ((minD - dist) / dist * 0.5f);
            pushLimb(r, v);
            pushLimb(l, -v);
        }
    }
    _selfInit = true;
    if (dbg && !_selfLogged && _age > 2.0f)
    {
        // (pairs in order: each arm point (8) against the lower torso, the
        // upper torso, the head; each leg point (8) against the lower and the
        // upper torso; then the 4 leg-to-leg pairs)
        _selfLogged = true;
        std::string out;
        for (int k = 0; k < 3; k++)
        {
            int best = -1;
            for (int i = 0; i < int(_selfDepth.size()); i++)
            {
                if (_selfDepth[i] > 0.005f && (best < 0 || _selfDepth[i] > _selfDepth[best]))
                {
                    best = i;
                }
            }
            if (best < 0)
            {
                break;
            }
            char buf[64];
            snprintf(buf, sizeof(buf), " #%d %.3f m", best, _selfDepth[best]);
            out += buf;
            _selfDepth[best] = 0;
        }
        LOG_INFO(Physics, "Ragdoll: deepest self-collision pushes in the first 2 s:{}", out.empty() ? " none" : out);
    }
}

bool Ragdoll::RifleDown() const
{
    return !_rifle || (!_rifleHeld && std::fabs((_rifleM - _rifleG).Y()) < 0.4f * kRifleLength);
}

void Ragdoll::SolveRifle()
{
    if (_rifleHeld)
    {
        // (in the hand, gripped: turned as the hand turns, with the hand's own
        // speed; held loosely it swung round the hand like a flail and flew)
        _rifleG = _x[JHaR];
        _rifleGp = _rifleG - (_x[JHaR] - _xp[JHaR]);
        const Matrix3 b = Basis(_x[JHaR] - _x[JWrR], _x[JElR] - _x[JWrR]);
        const Matrix3 b0 = Basis(_x0[JHaR] - _x0[JWrR], _x0[JElR] - _x0[JWrR]);
        const Vector3 dir = (b * b0.InverseRotation()) * _rifleU0;
        _rifleM = _rifleG + dir * kRifleLength;
        _rifleMp = _rifleM - (_x[JHaR] - _xp[JHaR]);
    }
    // its length
    if (!_rifleHeld)
    {
        const Vector3 d = _rifleM - _rifleG;
        const float l = d.Size();
        if (l > 1e-5f)
        {
            const Vector3 corr = d * ((l - kRifleLength) / l);
            if (_rifleHeld)
            {
                _rifleM -= corr;
            }
            else
            {
                _rifleM -= corr * 0.5f;
                _rifleG += corr * 0.5f;
            }
        }
    }
    // not through his body: out of the torso and the thighs
    static const int body[] = {JWaist, JChest, JNeck, JHipL, JHipR, JKnL, JKnR};
    for (int k = 0; k < 5; k++)
    {
        const float t = k * 0.25f; // (grip to muzzle)
        if (_rifleHeld && k == 0)
        {
            continue;
        }
        const Vector3 p = _rifleG + (_rifleM - _rifleG) * t;
        for (int j : body)
        {
            const float r = (j == JKnL || j == JKnR ? 0.1f : 0.17f);
            const Vector3 d = p - _x[j];
            const float l = d.Size();
            if (l < r && l > 1e-5f && !_rifleHeld)
            {
                // (out sideways along the ground, not up: under a body rolling
                // onto it, it was stood up on end)
                Vector3 flat(d.X(), 0, d.Z());
                if (flat.SquareSize() < 1e-8f)
                {
                    flat = Vector3(1, 0, 0);
                }
                const Vector3 push = flat.Normalized() * ((r - l) * 0.5f);
                // (the rifle moves, the body hardly)
                // (absorbed: pushed out from under him, it doesn't fly off; it
                // bounced about, the owner 12-09)
                _rifleG += push * (1 - t);
                _rifleGp += push * (1 - t) * 0.9f;
                _rifleM += push * t;
                _rifleMp += push * t * 0.9f;
            }
        }
    }
    // the ground, holding it as it holds him
    auto ground = [](Vector3& x, Vector3& xp, float g)
    {
        g += 0.03f;
        if (x.Y() < g + 0.01f)
        {
            if (x.Y() < g)
            {
                x[1] = g;
            }
            // (no bounce up off it, and it grips: it doesn't skid or spin on
            // the ground, the owner 12-09)
            if (xp.Y() < x.Y())
            {
                xp[1] = x.Y();
            }
            xp[0] = x.X() - (x.X() - xp.X()) * 0.05f;
            xp[2] = x.Z() - (x.Z() - xp.Z()) * 0.05f;
        }
    };
    ground(_rifleM, _rifleMp, _rifleGroundM);
    if (!_rifleHeld)
    {
        ground(_rifleG, _rifleGp, _rifleGroundG);
        // (its middle too: over a hump or a log's ridge it lies across it,
        // not through it, the owner 12-09; lifted at both ends, no bounce)
        const float gMid = _rifleGroundMid + 0.03f;
        const float mid = (_rifleG.Y() + _rifleM.Y()) * 0.5f;
        if (mid < gMid)
        {
            const float lift = gMid - mid;
            _rifleG[1] += lift, _rifleM[1] += lift;
            _rifleGp[1] = std::max(_rifleGp.Y(), _rifleG.Y());
            _rifleMp[1] = std::max(_rifleMp.Y(), _rifleM.Y());
        }
        // (stood on an end, it topples: a nudge to the top, away from him)
        const Vector3 d = _rifleM - _rifleG;
        if (std::fabs(d.Y()) > 0.5f * kRifleLength)
        {
            const bool muzzleUp = d.Y() > 0;
            Vector3& top = muzzleUp ? _rifleM : _rifleG;
            const Vector3& bottom = muzzleUp ? _rifleG : _rifleM;
            if (bottom.Y() < (muzzleUp ? _rifleGroundG : _rifleGroundM) + 0.05f)
            {
                Vector3 away = top - _x[JChest];
                away[1] = 0;
                if (away.SquareSize() < 1e-6f)
                {
                    away = Vector3(1, 0, 0);
                }
                top += away.Normalized() * (0.02f + 0.03f * std::max(0.0f, std::fabs(d.Y()) / kRifleLength - 0.5f));
                // (and its bottom kept where it stands, so it tips rather than slides)
            }
        }
    }
}

void Ragdoll::Collide(float h)
{
    (void)h;
    // (the ground's grip, the owner 12-09 twice: limbs still slid along it. Now it
    // also holds a part resting on it, not only one pushed into it this pass,
    // a slow slide stops dead, and a fast one keeps a tenth of its speed.
    // GHOSTPOINT_RAGDOLL_SLIDE = the share kept, 0..1)
    static const float slide = std::getenv("GHOSTPOINT_RAGDOLL_SLIDE")
                                   ? std::clamp(float(atof(std::getenv("GHOSTPOINT_RAGDOLL_SLIDE"))), 0.0f, 1.0f)
                                   : 0.1f;
    for (int i = 0; i < NJoints; i++)
    {
        const float g = _ground[i] + _radius[i];
        if (_x[i].Y() < g + 0.01f)
        {
            if (_x[i].Y() < g)
            {
                _x[i][1] = g;
                // (no bounce)
                _xp[i][1] = g;
            }
            const float sx = _x[i].X() - _xp[i].X(), sz = _x[i].Z() - _xp[i].Z();
            const float keep = sx * sx + sz * sz < Square(0.004f) ? 0.0f : slide;
            _xp[i][0] = _x[i].X() - sx * keep;
            _xp[i][2] = _x[i].Z() - sz * keep;
        }
    }
}

void Ragdoll::Step(float deltaT, const Matrix4& toWorld, const Matrix4Array* target, float drive, float tone)
{
    if (_settled || deltaT <= 0)
    {
        return;
    }
    deltaT = std::min(deltaT, 0.05f);
    _age += deltaT;
    // the floor under each (the ground, or a house's floor, a bridge)
    for (int i = 0; i < NJoints; i++)
    {
        const Vector3 probe(_x[i].X(), _x[i].Y() + 0.6f, _x[i].Z());
        _ground[i] = GLandscape ? GLandscape->RoadSurfaceY(probe) : -1e9f;
    }
    if (_rifle)
    {
        _rifleGroundG = GLandscape ? GLandscape->RoadSurfaceY(_rifleG + Vector3(0, 0.6f, 0)) : -1e9f;
        _rifleGroundM = GLandscape ? GLandscape->RoadSurfaceY(_rifleM + Vector3(0, 0.6f, 0)) : -1e9f;
        _rifleGroundMid =
            GLandscape ? GLandscape->RoadSurfaceY((_rifleG + _rifleM) * 0.5f + Vector3(0, 0.6f, 0)) : -1e9f;
        // (let go: once he is down and the hand is at the ground, or soon after)
        // (or as soon as its muzzle digs into the ground as he falls: held
        // stiffly in his hand it was levered out and flew off, the owner 12-10)
        const bool dug = _age > 0.15f && _rifleM.Y() < _rifleGroundM + 0.03f;
        if (_rifleHeld && (dug || (_age > 0.6f && (_x[JHaR].Y() < _ground[JHaR] + _radius[JHaR] + 0.06f || _age > 1.2f))))
        {
            _rifleHeld = false;
            _rifleUp = _rifleUpSeen.SquareSize() > 1e-8f ? _rifleUpSeen : _rifleUpW0;
            // (dropped, not thrown)
            const float maxStep = (dug ? 0.4f : 0.8f) * _hPrev;
            for (auto [x, xp] : {std::pair<Vector3*, Vector3*>{&_rifleG, &_rifleGp}, {&_rifleM, &_rifleMp}})
            {
                const Vector3 d = *x - *xp;
                if (d.SquareSize() > Square(maxStep))
                {
                    *xp = *x - d.Normalized() * maxStep;
                }
            }
        }
        // (loose, it never skips away: at most 2 m/s, and near the ground 0.8)
        if (!_rifleHeld)
        {
            const bool low = _rifleG.Y() < _rifleGroundG + 0.25f || _rifleM.Y() < _rifleGroundM + 0.25f;
            const float maxStep = (low ? 0.8f : 2.0f) * _hPrev;
            for (auto [x, xp] : {std::pair<Vector3*, Vector3*>{&_rifleG, &_rifleGp}, {&_rifleM, &_rifleMp}})
            {
                // (sideways and up only: falling isn't held back)
                const Vector3 d = *x - *xp;
                const Vector3 h(d.X(), std::max(d.Y(), 0.0f), d.Z());
                if (h.SquareSize() > Square(maxStep))
                {
                    const Vector3 keep = h.Normalized() * maxStep;
                    *xp = *x - Vector3(keep.X(), d.Y() > 0 ? keep.Y() : d.Y(), keep.Z());
                }
            }
        }
    }
    // powered: pulled along the death animation, less and less
    if (target && target->Size() >= _nBones && (drive > 0 || tone > 0))
    {
        Vector3 t[NJoints];
        for (int i = 0; i < NJoints; i++)
        {
            t[i] = Xform(toWorld, Xform((*target)[_jointBone[i]], _bindJoint[i]));
        }
        if (drive > 0)
        {
            const float k = 1 - expf(-deltaT * 18.0f * drive);
            const bool prevOk = _tPrev.size() == size_t(NJoints);
            // (once his body is on the ground the legs are no longer pulled
            // along: the stock civilian's death on his back throws both legs
            // straight up, and pulled along it the ragdoll did too, Troska,
            // The owner 12-10)
            const bool bodyDown = _x[JWaist].Y() < _ground[JWaist] + _radius[JWaist] + 0.15f ||
                                  Mid(-1).Y() < std::min(_ground[JHipL], _ground[JHipR]) + _radius[JHipL] + 0.15f;
            for (int i = 0; i < NJoints; i++)
            {
                if (bodyDown && (i == JKnL || i == JAnL || i == JToL || i == JKnR || i == JAnR || i == JToR))
                {
                    continue;
                }
                // (pulled along kinematically: being pulled gives him no speed of
                // its own; he takes the animation's own speed, in proportion.
                // Held longer (the owner 12-06), the pull against the ground built up
                // speed and threw a shot man 2 m up when it let go)
                const Vector3 corr = (t[i] - _x[i]) * k;
                _x[i] += corr;
                _xp[i] += corr;
                if (prevOk)
                {
                    const Vector3 v = _x[i] - _xp[i];
                    const Vector3 tv = (t[i] - _tPrev[i]) * (_hPrev / deltaT);
                    _xp[i] = _x[i] - (v + (tv - v) * k);
                }
            }
        }
        _tPrev.assign(t, t + NJoints);
        // muscle tone: the animation's shape kept, wherever the body lies and
        // however it is turned: the legs and the waist as the animation has
        // them about the pelvis, the head and the arms about the chest. A body
        // limp in every joint folds like cloth; this one stays a man's shape,
        // bending only as far as a blow or the ground pushes it
        if (tone > 0)
        {
            const float k = 1 - expf(-deltaT * 8.0f * tone);
            const Vector3 oT = (t[JHipL] + t[JHipR]) * 0.5f, oR = Mid(-1);
            const Matrix3 pelvis = Basis(_x[JWaist] - oR, _x[JHipR] - _x[JHipL]) *
                                   Basis(t[JWaist] - oT, t[JHipR] - t[JHipL]).InverseRotation();
            const Matrix3 chest = Basis(_x[JNeck] - _x[JChest], _x[JShR] - _x[JShL]) *
                                  Basis(t[JNeck] - t[JChest], t[JShR] - t[JShL]).InverseRotation();
            static const int lowerBody[] = {JKnL, JAnL, JToL, JKnR, JAnR, JToR, JChest};
            static const int upperBody[] = {JHead, JHeadTop, JElL, JWrL, JHaL, JElR, JWrR, JHaR};
            Vector3 c[NJoints];
            for (int i = 0; i < NJoints; i++)
            {
                c[i] = VZero;
            }
            // (the spine and the head held most; the legs little, and not at
            // all once he is down: held, they stuck up stiff from a body on its
            // back; the arms between)
            const bool down = _x[JWaist].Y() < _ground[JWaist] + _radius[JWaist] + 0.12f ||
                              Mid(-1).Y() < std::min(_ground[JHipL], _ground[JHipR]) + _radius[JHipL] + 0.12f;
            // (nor while his body tips past about 45 degrees: held to the
            // pelvis, the legs swung up with it as he went over backwards, and
            // a man falling on his back threw both legs straight up, Troska,
            // The owner 12-10)
            Vector3 pelvisUp = _x[JWaist] - Mid(-1);
            const float pl = pelvisUp.Size();
            const float upright = pl > 1e-4f ? pelvisUp.Y() / pl : 1.0f;
            const float tilt = std::clamp((upright - 0.55f) / 0.25f, 0.0f, 1.0f);
            const float legs = down ? 0.0f : 0.3f * tilt;
            for (int i : lowerBody)
            {
                const float w = i == JChest ? 1.0f : legs;
                c[i] = (oR + pelvis * (t[i] - oT) - _x[i]) * (k * w);
            }
            for (int i : upperBody)
            {
                const float w = i == JHead || i == JHeadTop ? 1.0f : 0.6f;
                c[i] = (_x[JChest] + chest * (t[i] - t[JChest]) - _x[i]) * (k * w);
            }
            // (shape only: the whole body not moved by it, and no speed given
            // it, the step before shifted alike; pulled about its own frames it
            // otherwise rolled away like a log)
            Vector3 mean = VZero;
            for (int i = 0; i < NJoints; i++)
            {
                mean += c[i];
            }
            mean = mean / float(NJoints);
            for (int i = 0; i < NJoints; i++)
            {
                const Vector3 d = c[i] - mean;
                _x[i] += d;
                _xp[i] += d;
            }
        }
    }
    const int n = std::max(1, std::min(4, int(ceilf(deltaT * 90.0f))));
    const float h = deltaT / n;
    float moved = 0;
    for (int s = 0; s < n; s++)
    {
        // (Verlet: the travel of the step before, rescaled to this step's length)
        // (once it has fallen, more and more drag: the small rolls a body
        // makes on the ground die out within a second or two)
        const float drag = _age < 0.8f ? 0.99f : _age < 2.5f ? 0.98f : 0.97f; // (calmer, the owner 12-06)
        const float scale = h / _hPrev * drag;
        for (int i = 0; i < NJoints; i++)
        {
            const Vector3 v = (_x[i] - _xp[i]) * scale;
            _xp[i] = _x[i];
            _x[i] += v + Vector3(0, -9.81f * h * h, 0);
        }
        if (_rifle)
        {
            const Vector3 vg = (_rifleG - _rifleGp) * scale, vm = (_rifleM - _rifleMp) * scale;
            _rifleGp = _rifleG;
            _rifleMp = _rifleM;
            // (a heavy thing: it falls, it doesn't flutter; pushes barely turn it)
            // (let go, its spin dies fast: it tumbled end over end, the owner 12-09.
            // The ends' speeds pulled towards their mean, the turn damped)
            Vector3 g = vg * 0.99f, m = vm * 0.99f;
            // (only in the air: on the ground the same damping held a rifle
            // stood on end from toppling, and it froze upright by his head,
            // The owner 12-09)
            const bool airborne = _rifleG.Y() > _rifleGroundG + 0.1f && _rifleM.Y() > _rifleGroundM + 0.1f;
            if (!_rifleHeld && airborne)
            {
                const Vector3 mean = (g + m) * 0.5f;
                g = mean + (g - mean) * 0.93f;
                m = mean + (m - mean) * 0.93f;
            }
            _rifleG += g + Vector3(0, -9.81f * h * h, 0);
            _rifleM += m + Vector3(0, -9.81f * h * h, 0);
        }
        _hPrev = h;
        // (the limbs damped: they swing with the body, not freely about it; the
        // legs with the hips, the arms and the head with the chest. A heavy
        // limb, not a rope)
        {
            static const float limbDamp = std::getenv("GHOSTPOINT_RAGDOLL_DAMP")
                                              ? float(atof(std::getenv("GHOSTPOINT_RAGDOLL_DAMP")))
                                              : 0.12f; // (less flop, the owner 12-06)
            const Vector3 hipV = ((_x[JHipL] - _xp[JHipL]) + (_x[JHipR] - _xp[JHipR])) * 0.5f;
            const Vector3 chestV = ((_x[JShL] - _xp[JShL]) + (_x[JShR] - _xp[JShR]) + (_x[JChest] - _xp[JChest])) *
                                   (1.0f / 3);
            for (int i : {JKnL, JAnL, JToL, JKnR, JAnR, JToR})
            {
                const Vector3 rel = (_x[i] - _xp[i]) - hipV;
                _x[i] -= rel * limbDamp;
            }
            // (and no leg flung upwards faster than 1.5 m/s past his hips: a
            // man falling on his back threw both legs straight up, Troska,
            // The owner 12-10. GHOSTPOINT_RAGDOLL_KICK=<m/s>, 0 off)
            static const float kick = std::getenv("GHOSTPOINT_RAGDOLL_KICK")
                                          ? float(atof(std::getenv("GHOSTPOINT_RAGDOLL_KICK")))
                                          : 1.5f;
            if (kick > 0)
            {
                for (int i : {JKnL, JAnL, JToL, JKnR, JAnR, JToR})
                {
                    const float up = (_x[i] - _xp[i]).Y() - hipV.Y();
                    if (up > kick * h)
                    {
                        _x[i][1] -= up - kick * h;
                    }
                }
            }
            for (int i : {JElL, JWrL, JHaL, JElR, JWrR, JHaR, JHead, JHeadTop})
            {
                const Vector3 rel = (_x[i] - _xp[i]) - chestV;
                _x[i] -= rel * limbDamp;
            }
        }
        // (spin capped, the owner 12-10: limbs whipped round and some bodies
        // somersaulted for seconds. Each bone turns about the joint before it
        // at most 14 rad/s, and once he has fallen the whole body at most
        // 6 rad/s about its middle; falling and sliding speed untouched.
        // GHOSTPOINT_RAGDOLL_SPIN=<rad/s> the bones' cap, 0 off)
        {
            static const float spin = std::getenv("GHOSTPOINT_RAGDOLL_SPIN")
                                          ? float(atof(std::getenv("GHOSTPOINT_RAGDOLL_SPIN")))
                                          : 14.0f;
            if (spin > 0)
            {
                static const int bones[][2] = {{JHipL, JKnL}, {JKnL, JAnL}, {JAnL, JToL}, {JHipR, JKnR}, {JKnR, JAnR},
                                               {JAnR, JToR},  {JShL, JElL}, {JElL, JWrL}, {JWrL, JHaL}, {JShR, JElR},
                                               {JElR, JWrR},  {JWrR, JHaR}, {JNeck, JHead}, {JHead, JHeadTop}};
                for (const auto& b : bones)
                {
                    const Vector3 d = _x[b[1]] - _x[b[0]];
                    const float L = d.Size();
                    if (L < 1e-4f)
                    {
                        continue;
                    }
                    const Vector3 n = d * (1 / L);
                    const Vector3 rel = (_x[b[1]] - _xp[b[1]]) - (_x[b[0]] - _xp[b[0]]);
                    const Vector3 across = rel - n * n.DotProduct(rel);
                    const float maxAcross = spin * L * h;
                    if (across.SquareSize() > Square(maxAcross))
                    {
                        _x[b[1]] -= across * (1 - maxAcross / across.Size());
                    }
                }
                if (_age > 0.8f)
                {
                    Vector3 c = VZero, cv = VZero;
                    for (int i = 0; i < NJoints; i++)
                    {
                        c += _x[i], cv += _x[i] - _xp[i];
                    }
                    c = c / float(NJoints), cv = cv / float(NJoints);
                    for (int i = 0; i < NJoints; i++)
                    {
                        const Vector3 r = _x[i] - c;
                        const float R = r.Size();
                        if (R < 0.05f)
                        {
                            continue;
                        }
                        const Vector3 rn = r * (1 / R);
                        const Vector3 rel = (_x[i] - _xp[i]) - cv;
                        const Vector3 across = rel - rn * rn.DotProduct(rel);
                        const float maxAcross = 6.0f * R * h;
                        if (across.SquareSize() > Square(maxAcross))
                        {
                            _x[i] -= across * (1 - maxAcross / across.Size());
                        }
                    }
                }
            }
        }
        // (once he is down and let go, his knees and hips ease open: a body
        // left kneeling folded over its knees, the knees held at the death
        // pose's right angle, stayed so, rump up; the owner 12-10. Each ankle is
        // eased away from its hip, the hip a little towards it, while the
        // leg is folded, gently enough for the ground to stop it)
        if (drive <= 0 && _age > 1.8f)
        {
            static const float ease = std::getenv("GHOSTPOINT_RAGDOLL_UNFOLD")
                                          ? float(atof(std::getenv("GHOSTPOINT_RAGDOLL_UNFOLD")))
                                          : 1.5f;
            // (lying, or knelt folded over his knees: the hips can be half a
            // metre up with the chest and head on the ground)
            const bool lying = _x[JWaist].Y() < _ground[JWaist] + 0.45f ||
                               (_x[JChest].Y() < _ground[JChest] + 0.4f && _x[JWaist].Y() < _ground[JWaist] + 0.8f);
            if (ease > 0 && lying)
            {
                const int legs[2][3] = {{JHipL, JKnL, JAnL}, {JHipR, JKnR, JAnR}};
                for (const auto& lg : legs)
                {
                    const float full = _bindJoint[lg[0]].Distance(_bindJoint[lg[1]]) +
                                       _bindJoint[lg[1]].Distance(_bindJoint[lg[2]]);
                    const Vector3 d = _x[lg[2]] - _x[lg[0]];
                    const float l = d.Size();
                    if (l < 1e-4f || l > full * 0.85f)
                    {
                        continue;
                    }
                    const Vector3 v = d * ((full * 0.85f - l) / l * std::min(1.0f, ease * h));
                    _x[lg[2]] += v * 0.7f;
                    _x[lg[0]] -= v * 0.3f;
                }
            }
        }
        for (int it = 0; it < 8; it++)
        {
            Solve();
            SelfCollide();
            Collide(h);
            if (_rifle)
            {
                SolveRifle();
            }
        }
        for (int i = 0; i < NJoints; i++)
        {
            moved = std::max(moved, (_x[i] - _xp[i]).SquareSize());
        }
        if (_rifle)
        {
            moved = std::max(moved, std::max((_rifleG - _rifleGp).SquareSize(), (_rifleM - _rifleMp).SquareSize()));
        }
    }
    // (let go and still stood on an end after a while (propped by him, or
    // balanced): laid over, away from him, kinematically, the owner 12-10)
    if (_rifle && !_rifleHeld && _age > 2.0f && !RifleDown())
    {
        const bool muzzleUp = _rifleM.Y() > _rifleG.Y();
        Vector3& top = muzzleUp ? _rifleM : _rifleG;
        Vector3& topP = muzzleUp ? _rifleMp : _rifleGp;
        const Vector3& bottom = muzzleUp ? _rifleG : _rifleM;
        const float gB = muzzleUp ? _rifleGroundG : _rifleGroundM;
        if (bottom.Y() < gB + 0.12f)
        {
            Vector3 flat = top - bottom;
            flat[1] = 0;
            if (flat.SquareSize() < 1e-6f)
            {
                flat = bottom - _x[JChest];
                flat[1] = 0;
            }
            if (flat.SquareSize() < 1e-6f)
            {
                flat = Vector3(1, 0, 0);
            }
            const Vector3 target = bottom + flat.Normalized() * kRifleLength;
            const float k = 1 - expf(-deltaT * 4.0f);
            top += (target - top) * k;
            topP = top;
            _stillFor = 0;
        }
    }
    // (let go, it rolls onto its side as it comes to rest on the ground, the
    // way a rifle lies, not on its magazine or its sight, the owner 12-09.
    // GHOSTPOINT_RIFLE_NO_SIDE=1 off)
    static const bool noSide = std::getenv("GHOSTPOINT_RIFLE_NO_SIDE") != nullptr;
    if (_rifle && !_rifleHeld && _rifleUp.SquareSize() > 1e-8f)
    {
        Vector3 d = _rifleM - _rifleG;
        if (d.SquareSize() > 1e-8f)
        {
            d = d.Normalized();
            Vector3 up = _rifleUp - d * d.DotProduct(_rifleUp);
            if (up.SquareSize() > 1e-8f)
            {
                up = up.Normalized();
                const bool onGround = _rifleG.Y() < _rifleGroundG + 0.12f && _rifleM.Y() < _rifleGroundM + 0.12f;
                Vector3 side = d.CrossProduct(Vector3(0, 1, 0));
                if (!noSide && onGround && side.SquareSize() > 1e-4f)
                {
                    side = side.Normalized();
                    if (side.DotProduct(up) < 0)
                    {
                        side = -side;
                    }
                    const float k = 1 - expf(-deltaT * 8.0f);
                    const Vector3 n = up + (side - up) * k;
                    if (n.SquareSize() > 1e-8f)
                    {
                        up = n.Normalized();
                    }
                }
                _rifleUp = up;
            }
        }
    }
    // settled: still for a while once the fall is over
    if (moved < Square(0.004f) && _age > 1.0f)
    {
        _stillFor += deltaT;
    }
    else
    {
        _stillFor = 0;
    }
    // (or no joint more than 2 cm from where it was half a second ago: a body
    // on a house's floor can tremble a little on it without ever going still)
    if (_age > 1.0f)
    {
        if (_xs.empty())
        {
            _xs = _x;
            _xsRifle[0] = _rifleG, _xsRifle[1] = _rifleM;
            _snapAge = _age;
        }
        else if (_age - _snapAge >= 0.5f)
        {
            float far = 0;
            for (int i = 0; i < NJoints; i++)
            {
                far = std::max(far, (_x[i] - _xs[i]).SquareSize());
            }
            if (_rifle)
            {
                far = std::max(far, std::max((_rifleG - _xsRifle[0]).SquareSize(), (_rifleM - _xsRifle[1]).SquareSize()));
            }
            if (far < Square(0.03f) && RifleDown())
            {
                _settled = true;
            }
            _xs = _x;
            _xsRifle[0] = _rifleG, _xsRifle[1] = _rifleM;
            _snapAge = _age;
        }
    }
    if ((_stillFor > 0.5f && RifleDown()) || _age > 12.0f)
    {
        _settled = true;
    }
}

void Ragdoll::Pose(Matrix4Array& matrix, const Matrix4& toModel) const
{
    if (matrix.Size() < _nBones)
    {
        matrix.Resize(_nBones);
    }
    std::vector<Matrix3> rot(_frames.size(), M3Identity);
    std::vector<Matrix4> delta(_frames.size(), Matrix4(MIdentity));
    std::vector<int> done(_nBones, -1);
    for (size_t f = 0; f < _frames.size(); f++)
    {
        const BoneFrame& bf = _frames[f];
        if (bf.kind == 0)
        {
            const Matrix3 b = Basis(_x[bf.a1] - Mid(bf.a0), _x[bf.s1] - _x[bf.s0]);
            rot[f] = b * _basis0[f].InverseRotation();
        }
        else
        {
            const Matrix3& rp = rot[bf.parent];
            const Vector3 u = rp * (_x0[bf.a1] - _x0[bf.a0]);
            const Vector3 v = _x[bf.a1] - _x[bf.a0];
            rot[f] = Swing(u, v) * rp;
            static const bool noTwist = std::getenv("GHOSTPOINT_RAGDOLL_NO_TWIST") != nullptr;
            if (bf.c >= 0 && !noTwist && v.SquareSize() > 1e-8f)
            {
                // (its turn about itself: the axis of the bend at the joint after
                // it, as the bone carries it from the bind pose (where the bind
                // pose is near straight, the body's across), onto the axis of
                // the bend now; near straight now, left as swung)
                const Vector3 vn = v.Normalized();
                auto perp = [&](Vector3Par w) { return w - vn * vn.DotProduct(w); };
                const Vector3 b1 = _x0[bf.a1] - _x0[bf.a0], b2 = _x0[bf.c] - _x0[bf.a1];
                Vector3 P0 = b1.CrossProduct(b2);
                const Vector3 across0 = _x0[bf.s1] - _x0[bf.s0];
                if (P0.SquareSize() < Square(0.15f) * b1.SquareSize() * b2.SquareSize())
                {
                    P0 = across0;
                }
                else if (P0.DotProduct(across0) < 0)
                {
                    P0 = -P0;
                }
                Vector3 P = perp(rot[f] * P0);
                const Vector3 next = _x[bf.c] - _x[bf.a1];
                Vector3 N = v.CrossProduct(next);
                if (P.SquareSize() > 1e-6f * P0.SquareSize() && next.SquareSize() > 1e-8f && N.SquareSize() > 1e-12f)
                {
                    P = P.Normalized();
                    const float bend = std::sqrt(N.SquareSize() / (v.SquareSize() * next.SquareSize()));
                    float wb = std::clamp((bend - 0.15f) / 0.3f, 0.0f, 1.0f);
                    wb = wb * wb * (3 - 2 * wb);
                    N = perp(N);
                    if (wb > 0 && N.SquareSize() > 1e-12f)
                    {
                        N = N.Normalized();
                        if (N.DotProduct(P) < 0)
                        {
                            N = -N; // (the bend the other way: a hinge has one axis, either sign)
                        }
                        const Vector3 A = P * (1 - wb) + N * wb;
                        if (A.SquareSize() > 1e-8f)
                        {
                            rot[f] = Matrix3(MDirection, vn, A.Normalized()) * Matrix3(MDirection, vn, P).InverseRotation() *
                                     rot[f];
                        }
                    }
                }
            }
        }
        Matrix4 d(MIdentity);
        d.SetOrientation(rot[f]);
        d.SetPosition(_x[bf.origin] - rot[f] * _x0[bf.origin]);
        delta[f] = d;
        if (bf.bone >= 0 && bf.bone < _nBones)
        {
            done[bf.bone] = int(f);
        }
    }
    const Matrix4 chest = _chestFrame >= 0 ? delta[_chestFrame] : Matrix4(MIdentity);
    Matrix4 rifle(MIdentity);
    bool haveRifle = false;
    if (_handFrame >= 0)
    {
        if (_rifle)
        {
            // (turned as the hand turns it, then swung onto where the barrel lies)
            const Matrix3& rh = rot[_handFrame];
            const Vector3 v = _rifleM - _rifleG;
            Matrix3 rr = v.SquareSize() > 1e-8f ? Swing(rh * _rifleU0, v) * rh : rh;
            // (its up as he died, square to the barrel as he died)
            Vector3 up0 = _rifleUpW0 - _rifleU0 * _rifleU0.DotProduct(_rifleUpW0);
            if (up0.SquareSize() > 1e-8f && v.SquareSize() > 1e-8f)
            {
                up0 = up0.Normalized();
                if (_rifleHeld)
                {
                    _rifleUpSeen = rr * up0;
                }
                else if (_rifleUp.SquareSize() > 1e-8f)
                {
                    // (let go: swung onto the rod as before, then only turned
                    // about the rod by its own roll, not the hand's; built
                    // whole from its axes it stood every rifle up, the owner 12-10)
                    const Vector3 vn = v.Normalized();
                    Vector3 cur = rr * up0;
                    cur = cur - vn * vn.DotProduct(cur);
                    Vector3 want = _rifleUp - vn * vn.DotProduct(_rifleUp);
                    if (cur.SquareSize() > 1e-8f && want.SquareSize() > 1e-8f)
                    {
                        rr = Matrix3(MDirection, vn, want.Normalized()) *
                             Matrix3(MDirection, vn, cur.Normalized()).InverseRotation() * rr;
                    }
                }
            }
            rifle.SetOrientation(rr);
            rifle.SetPosition(_rifleG - rr * _rifleG0);
            haveRifle = true;
        }
        for (int b : _gunBones)
        {
            if (done[b] < 0)
            {
                // (slung on his back: with his chest, not his hand; taken by the
                // hand it hung in the air where his back had been, the owner 12-12)
                done[b] = _rifleOnBack && _chestFrame >= 0 ? _chestFrame : _handFrame;
            }
        }
    }
    for (int b = 0; b < _nBones && b < int(_follow.size()); b++)
    {
        if (done[b] < 0 && _follow[b] >= 0 && _follow[b] < _nBones && done[_follow[b]] >= 0)
        {
            done[b] = done[_follow[b]];
        }
    }
    for (int b = 0; b < _nBones; b++)
    {
        const bool gun = haveRifle && std::find(_gunBones.begin(), _gunBones.end(), b) != _gunBones.end();
        const Matrix4& d = gun ? rifle : done[b] >= 0 ? delta[done[b]] : chest;
        matrix[b] = toModel * d * _toWorld0 * _pose0[b];
    }
}
} // namespace Poseidon

namespace Poseidon
{
void Ragdoll::SetRifleAxis(Vector3Par dir, Vector3Par up)
{
    if (_rifle && up.SquareSize() > 1e-8f)
    {
        _rifleUpW0 = up.Normalized();
    }
    if (!_rifle)
    {
        return;
    }
    const Vector3 v = _rifleM - _rifleMp;
    _rifleU0 = dir;
    _rifleM = _rifleG + dir * kRifleLength;
    _rifleMp = _rifleM - v;
}

void Ragdoll::LimitSpeed(float maxSpeed)
{
    const float maxStep = maxSpeed * _hPrev;
    for (size_t i = 0; i < _x.size(); i++)
    {
        const Vector3 d = _x[i] - _xp[i];
        if (d.SquareSize() > Square(maxStep))
        {
            _xp[i] = _x[i] - d.Normalized() * maxStep;
        }
    }
}

const char* Ragdoll::LastFailure()
{
    return s_lastFailure.c_str();
}

// Where lying and kneeling dirties a man (Shape::_snowBody): round his knees
// (their fronts), his elbows, and the front of his hips and belly, from where
// his skeleton's bones meet on the model as made; his face, chest and
// shoulders never (the owner 12-01). Each graphic LOD by its own weights.
void ComputeSnowBody(LODShape* lShape, const Skeleton* skeleton, const WeightInfo& weights)
{
    if (!lShape || !skeleton)
        return;
    int bone[NBoneNames];
    for (int b = 0; b < NBoneNames; b++)
        bone[b] = FindBoneAny(skeleton, b);
    for (int b : {BBricho, BLBiceps, BLLoket, BPBiceps, BPLoket, BLStehno, BLHolen, BLChodidlo, BPStehno, BPHolen,
                  BPChodidlo})
    {
        if (bone[b] < 0)
        {
            LOG_INFO(Graphics, "Snow body: '{}' has no bone '{}'",
                     lShape->GetName() ? (const char*)lShape->GetName() : "-", kBoneNames[b]);
            return;
        }
    }
    static const bool dbg = std::getenv("GPDBG_SEASON") != nullptr;
    // (his front from the most detailed LOD, kept for the rest: a coarse LOD's
    // feet can point any way)
    Vector3 front0(VZero);
    for (int l = 0; l < lShape->NLevels(); l++)
    {
        const float res = lShape->Resolution(l);
        if (res >= 1300.0f || (res >= 900.0f && res < 1000.0f))
            continue;
        Shape* shape = lShape->Level(l);
        if (!shape || shape->NPos() == 0 || !shape->_snowBody.empty())
            continue;
        const int n = shape->NPos();
        const AnimationRTWeights& w = weights[l];
        if (!w.Data())
        {
            if (dbg)
                LOG_INFO(Graphics, "Snow body: '{}' lod {}: no weights", lShape->GetName() ? (const char*)lShape->GetName() : "-", l);
            continue; // (no weights for this LOD)
        }
        auto weightOf = [&](int i, int b)
        {
            const AnimationRTWeight& wg = w[i];
            for (int k = 0; k < wg.Size(); k++)
            {
                if (wg[k].GetSel() == bone[b])
                    return wg[k].GetWeight();
            }
            return 0.0f;
        };
        auto pointsOf = [&](int b)
        {
            std::vector<int> pts;
            for (float least : {0.5f, 0.2f, 0.01f})
            {
                for (int i = 0; i < n; i++)
                {
                    if (weightOf(i, b) >= least)
                        pts.push_back(i);
                }
                if (!pts.empty())
                    break;
            }
            return pts;
        };
        auto centroid = [&](const std::vector<int>& idx)
        {
            Vector3 c(VZero);
            for (int i : idx)
                c += shape->Pos(i);
            return idx.empty() ? c : c / float(idx.size());
        };
        // where two bones meet: the points both move, else the child's nearest the parent's
        auto joint = [&](int parent, int child, bool& ok)
        {
            std::vector<int> both;
            for (int i = 0; i < n; i++)
            {
                if (weightOf(i, parent) > 0.1f && weightOf(i, child) > 0.1f)
                    both.push_back(i);
            }
            if (both.size() >= 3)
                return centroid(both);
            const std::vector<int> pp = pointsOf(parent), pc = pointsOf(child);
            ok = ok && !pp.empty() && !pc.empty();
            std::vector<std::pair<float, int>> near;
            for (int c : pc)
            {
                float best = 1e9f;
                for (int p : pp)
                    best = std::min(best, shape->Pos(c).Distance2(shape->Pos(p)));
                near.push_back({best, c});
            }
            std::sort(near.begin(), near.end());
            std::vector<int> pick;
            for (size_t k = 0; k < near.size() && k < std::max<size_t>(3, near.size() / 8); k++)
                pick.push_back(near[k].second);
            return centroid(pick);
        };
        bool ok = true;
        const Vector3 kneeL = joint(BLStehno, BLHolen, ok), kneeR = joint(BPStehno, BPHolen, ok);
        const Vector3 elbowL = joint(BLBiceps, BLLoket, ok), elbowR = joint(BPBiceps, BPLoket, ok);
        const Vector3 hipL = joint(BBricho, BLStehno, ok), hipR = joint(BBricho, BPStehno, ok);
        const Vector3 ankleL = joint(BLHolen, BLChodidlo, ok), ankleR = joint(BPHolen, BPChodidlo, ok);
        if (!ok)
            continue;
        // his front: the way his feet point from his ankles
        Vector3 fwd = (centroid(pointsOf(BLChodidlo)) - ankleL) + (centroid(pointsOf(BPChodidlo)) - ankleR);
        fwd[1] = 0;
        if (front0.SquareSize() > 0.5f)
            fwd = front0;
        else if (fwd.SquareSize() < 1e-6f)
            fwd = Vector3(0, 0, 1);
        fwd.Normalize();
        if (front0.SquareSize() < 0.5f)
            front0 = fwd;
        const float hipY = 0.5f * (hipL.Y() + hipR.Y());
        auto smooth = [](float a, float b, float x)
        {
            const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
            return t * t * (3 - 2 * t);
        };
        shape->_snowBody.resize(static_cast<size_t>(n) * 4);
        int knees = 0, elbows = 0, hips = 0;
        for (int i = 0; i < n; i++)
        {
            const Vector3 p = shape->Pos(i);
            const Vector3 nrm = -shape->Norm(i); // (the engine's normals point in)
            const float front = nrm.DotProduct(fwd);
            const float frontK = smooth(-0.5f, 0.3f, front);
            float* r = &shape->_snowBody[static_cast<size_t>(i) * 4];
            r[0] = (1 - smooth(0.09f, 0.2f, p.Distance(kneeL))) * frontK;
            r[1] = (1 - smooth(0.09f, 0.2f, p.Distance(kneeR))) * frontK;
            r[2] = std::max(1 - smooth(0.05f, 0.13f, p.Distance(elbowL)), 1 - smooth(0.05f, 0.13f, p.Distance(elbowR)));
            // (the front of his hips and belly: from just under his hip joints
            // to a hand above them, never his chest)
            const float hip = smooth(0.3f, 0.7f, front) * (1 - smooth(0.06f, 0.14f, std::fabs(p.Y() - (hipY + 0.05f))));
            // (his arms: the model is made with them held out, so what faces up
            // on it is no guide to them; w 4 + how much the vertex is arm)
            const float arm = std::max({weightOf(i, BLBiceps), weightOf(i, BLLoket), weightOf(i, BLRuka), weightOf(i, BPBiceps),
                                        weightOf(i, BPLoket), weightOf(i, BPRuka)});
            r[3] = arm > 0.5f ? 4 + arm : 2 + hip;
            // (the rest data's first: 1 + his back (upper back, the pack: a little
            // more snow there), 5 his head (kept clean))
            if (shape->_snowRest.size() >= static_cast<size_t>(n) * 4)
            {
                float& flag = shape->_snowRest[static_cast<size_t>(i) * 4];
                const float head = std::max(weightOf(i, BHlava), weightOf(i, BKrk));
                const float back = smooth(0.25f, 0.75f, -front) * smooth(hipY + 0.15f, hipY + 0.35f, p.Y()) * (1 - head) * (arm > 0.5f ? 0.0f : 1.0f);
                // (his whole head and neck, ears and the back of it too, clean
                // (5), only the top of his helmet or cap as the rest; fading over
                // the neck, so no hard edge where a face meets the rest; the owner 12-02)
                const float restUp = shape->_snowRest[static_cast<size_t>(i) * 4 + 1];
                const float headK = smooth(0.25f, 0.6f, head) * (1 - smooth(0.45f, 0.75f, restUp));
                flag = 1.0f + back + (5.0f - (1.0f + back)) * headK;
            }
            knees += std::max(r[0], r[1]) > 0.5f ? 1 : 0;
            elbows += r[2] > 0.5f ? 1 : 0;
            hips += hip > 0.5f ? 1 : 0;
        }
        if (dbg)
        {
            LOG_INFO(Graphics,
                     "Snow body: '{}' lod {}: {} vertices, {} knee, {} elbow, {} hip; front ({:.2f} {:.2f}), "
                     "knees y {:.2f}/{:.2f} x {:.2f}/{:.2f}, hips y {:.2f}",
                     lShape->GetName() ? (const char*)lShape->GetName() : "-", l, n, knees, elbows, hips, fwd.X(),
                     fwd.Z(), kneeL.Y(), kneeR.Y(), kneeL.X(), kneeR.X(), hipY);
        }
    }
}
} // namespace Poseidon
