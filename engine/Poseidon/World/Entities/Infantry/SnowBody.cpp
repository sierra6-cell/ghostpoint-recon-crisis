// Where lying and kneeling in the snow or mud dirties a man, and which of his
// vertices are arm or head (Shape::_snowBody, _snowRest's flag): from his
// skeleton's bones on the model as made. The graphics build's (Ragdoll.cpp
// there), without its ragdoll: the campaign's seasons port, step 3 (the owner 12-09).

#include <Poseidon/World/Entities/Infantry/SnowBody.hpp>

#include <Poseidon/Graphics/Rendering/Shape/Shape.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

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

} // namespace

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
