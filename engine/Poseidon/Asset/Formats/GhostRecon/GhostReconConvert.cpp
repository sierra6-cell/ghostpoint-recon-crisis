#include <Poseidon/Asset/Formats/GhostRecon/GhostReconConvert.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <stdexcept>

namespace Poseidon::Asset::Formats::GhostRecon
{
namespace
{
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

// Ghost Recon space -> engine space: swap Y and Z, scale positions.
Affine ToEngineSpace(const Affine& a, float scale)
{
    static const int swap[3] = {0, 2, 1};
    Affine out;
    for (int r = 0; r < 3; r++)
    {
        for (int c = 0; c < 3; c++)
        {
            At(out, r, c) = At(a, swap[r], swap[c]);
        }
        out.m[9 + r] = a.m[9 + swap[r]] * scale;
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
} // namespace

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

RtmAnimation ToRtm(const Model& skeleton, const Animation& anim, float scale, bool inPlace)
{
    RtmAnimation rtm;
    const size_t nBones = skeleton.bones.size();
    if (nBones == 0)
    {
        throw std::runtime_error("the skeleton model has no bones");
    }
    for (const auto& b : skeleton.bones)
    {
        rtm.bones.push_back(b.name);
    }

    std::vector<const BoneTrack*> tracks(nBones, nullptr);
    std::set<uint32_t> ticks;
    for (const auto& t : anim.tracks)
    {
        for (size_t b = 0; b < nBones; b++)
        {
            if (skeleton.bones[b].name == t.bone)
            {
                tracks[b] = &t;
            }
        }
        for (const auto& k : t.positions)
        {
            ticks.insert(k.tick);
        }
        for (const auto& k : t.rotations)
        {
            ticks.insert(k.tick);
        }
    }
    if (ticks.empty())
    {
        ticks.insert(0);
    }

    std::vector<Affine> bindInverse = BindPose(skeleton);
    for (auto& a : bindInverse)
    {
        a = InverseRigid(a);
    }

    const uint32_t first = *ticks.begin();
    const uint32_t last = *ticks.rbegin();
    int root = -1;
    for (size_t b = 0; b < nBones; b++)
    {
        if (skeleton.bones[b].parent < 0)
        {
            root = static_cast<int>(b);
            break;
        }
    }

    // Horizontal root drift over the cycle (Ghost Recon X/Y; Z is up).
    Vec3 drift;
    if (inPlace && root >= 0 && tracks[root])
    {
        Vec3 a = SamplePosition(tracks[root]->positions, first, skeleton.bones[root].position);
        Vec3 b = SamplePosition(tracks[root]->positions, last, skeleton.bones[root].position);
        drift = {b.x - a.x, b.y - a.y, 0};
        rtm.stepZ = std::sqrt(drift.x * drift.x + drift.y * drift.y) * scale;
    }

    for (uint32_t tick : ticks)
    {
        float time = last > first ? float(tick - first) / float(last - first) : 0;
        std::vector<Affine> world(nBones);
        for (size_t b = 0; b < nBones; b++)
        {
            const Bone& bone = skeleton.bones[b];
            Vec3 p = bone.position;
            Quat q = bone.rotation;
            if (tracks[b])
            {
                p = SamplePosition(tracks[b]->positions, tick, p);
                q = SampleRotation(tracks[b]->rotations, tick, q);
            }
            if (static_cast<int>(b) == root)
            {
                p.x -= drift.x * time;
                p.y -= drift.y * time;
            }
            Affine local = FromPose(p, q);
            world[b] = bone.parent >= 0 ? Multiply(world[bone.parent], local) : local;
        }
        RtmPhase phase;
        phase.time = time;
        for (size_t b = 0; b < nBones; b++)
        {
            phase.matrices.push_back(ToEngineSpace(Multiply(world[b], bindInverse[b]), scale));
        }
        rtm.phases.push_back(std::move(phase));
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
    float step[3] = {0, 0, rtm.stepZ};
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
    return {v.x * scale, v.z * scale, v.y * scale};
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
            Vec3 e = ToEngine(p, options.scale);
            lod.points.push_back({e.x, e.y, e.z, 0});
        }
    }

    for (size_t o = 0; o < model.objects.size(); o++)
    {
        const auto& obj = model.objects[o];
        for (const auto& mesh : obj.meshes)
        {
            size_t normalStart = lod.normals.size();
            for (const auto& n : mesh.normals)
            {
                Vec3 e = ToEngine(n, 1);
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
                // reversed winding for the handedness change
                for (int c : {0, 2, 1})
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

    // Skin: one selection per bone with its vertex weights.
    if (!model.bones.empty())
    {
        std::vector<MLOD::WriterSelection> bones(model.bones.size());
        for (size_t b = 0; b < bones.size(); b++)
        {
            bones[b].name = model.bones[b].name;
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
        Vec3 e = ToEngine(p.position, options.scale);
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
} // namespace Poseidon::Asset::Formats::GhostRecon
