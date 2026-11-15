#include <Poseidon/Asset/Formats/P3D/OdolToMlod.hpp>

#include <Poseidon/Asset/Formats/P3D/ODOLLoader.hpp>

#include <algorithm>
#include <cstdio>

namespace Poseidon::Asset::Formats::MLOD
{
namespace
{
// ODOL keeps what Shape::LoadTagged made of the MLOD flags: per vertex clip
// hints, per face special flags (Core/Types.hpp); turned back into the
// POINT_*, FACE_* flags of Core/Data3D.h it read them from.
int PointFlags(uint32_t clip)
{
    int flags = 0;
    switch (clip & 0xf00) // ClipLand*
    {
    case 0x100: flags |= 0x1; break; // POINT_ONLAND
    case 0x200: flags |= 0x2; break; // POINT_UNDERLAND
    case 0x400: flags |= 0x4; break; // POINT_ABOVELAND
    case 0x800: flags |= 0x8; break; // POINT_KEEPLAND
    }
    switch (clip & 0x3000) // ClipDecal*
    {
    case 0x1000: flags |= 0x100; break; // POINT_DECAL
    case 0x2000: flags |= 0x200; break; // POINT_VDECAL
    }
    switch (clip & 0xc000) // ClipFog*
    {
    case 0x4000: flags |= 0x1000; break; // POINT_NOFOG
    case 0x8000: flags |= 0x2000; break; // POINT_SKYFOG
    }
    const uint32_t user = (clip & 0xff00000) / 0x100000; // ClipUser*
    switch (user)
    {
    case 0: break;
    case 200: flags |= 0x10; break; // MSShining: POINT_NOLIGHT
    case 201: flags |= 0x20; break; // MSInShadow: POINT_AMBIENT
    case 202: flags |= 0x80; break; // MSHalfLighted: POINT_HALFLIGHT
    case 203: flags |= 0x40; break; // MSFullLighted: POINT_FULLLIGHT
    default: flags |= static_cast<int>(user) * 0x10000; break; // POINT_USER_STEP
    }
    return flags;
}

int FaceFlags(uint32_t special)
{
    int flags = 0;
    if (special & 0x40) // IsShadow
    {
        flags |= 0x8; // FACE_ISSHADOW
    }
    if (special & 0x20) // NoShadow
    {
        flags |= 0x10; // FACE_NOSHADOW
    }
    if (special & 0x20000000) // NoTexMerger
    {
        flags |= 0x1000000; // FACE_DISABLE_TEXMERGE
    }
    flags |= static_cast<int>((special & 0xc000000) / 0x4000000) * 0x100; // ZBias: FACE_Z_BIAS_STEP
    return flags;
}

bool FaceHidden(uint32_t special)
{
    return (special & (0x400000 | 0x10000000)) != 0; // IsHidden, IsHiddenProxy
}
} // namespace

std::vector<WriterLod> OdolToMlod(const std::string& path)
{
    auto model = Poseidon::Asset::Formats::ODOLLoader::load(path);
    const auto& centre = model.boundingCenter;
    std::vector<WriterLod> lods;
    for (const auto& level : model.lodLevels)
    {
        const auto& mesh = level.mesh;
        WriterLod lod;
        lod.resolution = level.resolution;
        for (const auto& v : mesh.vertices)
        {
            lod.points.push_back({v.position.x + centre.x, v.position.y + centre.y, v.position.z + centre.z,
                                  PointFlags(static_cast<uint32_t>(v.flags))});
            lod.normals.push_back({v.normal.x, v.normal.y, v.normal.z});
        }
        // faces in file order (selections index them so)
        struct Ordered
        {
            uint32_t order;
            std::vector<uint32_t> indices;
            uint32_t material;
            uint32_t special;
        };
        std::vector<Ordered> faces;
        for (const auto& t : mesh.triangles)
        {
            faces.push_back({t.originalIndex, {t.indices[0], t.indices[1], t.indices[2]}, t.materialIndex,
                             static_cast<uint32_t>(t.flags)});
        }
        for (const auto& q : mesh.quads)
        {
            faces.push_back({q.originalIndex, {q.indices[0], q.indices[1], q.indices[2], q.indices[3]}, q.materialIndex,
                             static_cast<uint32_t>(q.flags)});
        }
        std::sort(faces.begin(), faces.end(), [](const Ordered& a, const Ordered& b) { return a.order < b.order; });
        for (const auto& f : faces)
        {
            WriterFace face;
            face.flags = FaceFlags(f.special);
            if (FaceHidden(f.special))
            {
                for (uint32_t i : f.indices)
                {
                    lod.points[i].flags |= 0x1000000; // POINT_SPECIAL_HIDDEN
                }
            }
            if (f.material < mesh.materials.size())
            {
                face.texture = mesh.materials[f.material].texturePath;
            }
            // the engine reverses MLOD faces as it loads them (Shape::LoadTagged),
            // ODOL ones were reversed when binarized: written back the MLOD way round
            for (auto it = f.indices.rbegin(); it != f.indices.rend(); ++it)
            {
                const uint32_t i = *it;
                WriterVertex v;
                v.point = static_cast<int>(i);
                v.normal = static_cast<int>(i);
                v.u = mesh.vertices[i].uv.u;
                v.v = mesh.vertices[i].uv.v;
                face.vertices.push_back(v);
            }
            lod.faces.push_back(face);
        }
        const size_t fileFaces = lod.faces.size();
        // proxies: their triangles back, from their frames (ODOL keeps only the
        // frame and a selection): the engine reads the frame from the triangle,
        // the shortest edge forward and the next one up
        struct ProxyTriangle
        {
            size_t selection; // the proxy's own selection in the ODOL
            std::string name; // proxy:<shape>.<id>
            int points[3];
            int face;
        };
        std::vector<ProxyTriangle> proxies;
        for (const auto& proxy : mesh.proxies)
        {
            const auto& m = proxy.transform.m;
            const float origin[3] = {m[0][3] + centre.x, m[1][3] + centre.y, m[2][3] + centre.z};
            const float* up = m[1];
            const float* dir = m[2];
            ProxyTriangle t;
            t.selection = proxy.selectionIndex;
            char id[16];
            std::snprintf(id, sizeof(id), ".%02d", proxy.id < 0 ? 1 : proxy.id);
            t.name = "proxy:" + proxy.name + id;
            const float offsets[3][3] = {{0, 0, 0},
                                         {dir[0] * 0.02f, dir[1] * 0.02f, dir[2] * 0.02f},
                                         {up[0] * 0.05f, up[1] * 0.05f, up[2] * 0.05f}};
            WriterFace face;
            for (int k = 0; k < 3; k++)
            {
                t.points[k] = static_cast<int>(lod.points.size());
                lod.points.push_back({origin[0] + offsets[k][0], origin[1] + offsets[k][1], origin[2] + offsets[k][2], 0});
                lod.normals.push_back({0, 1, 0});
                WriterVertex v;
                v.point = v.normal = t.points[k];
                face.vertices.push_back(v);
            }
            t.face = static_cast<int>(lod.faces.size());
            lod.faces.push_back(face);
            proxies.push_back(t);
        }
        for (size_t s = 0; s < mesh.selections.size(); s++)
        {
            const auto& sel = mesh.selections[s];
            bool isProxy = false;
            for (const auto& t : proxies)
            {
                isProxy = isProxy || t.selection == s;
            }
            if (isProxy)
            {
                continue; // written below, with its triangle
            }
            WriterSelection out;
            out.name = sel.name;
            out.pointWeights.assign(lod.points.size(), 0.0f);
            out.faces.assign(lod.faces.size(), false);
            for (size_t i = 0; i < sel.vertexIndices.size(); i++)
            {
                const uint32_t p = sel.vertexIndices[i];
                if (p >= lod.points.size())
                {
                    continue;
                }
                float w = 1;
                if (i < sel.vertexWeights.size() && sel.vertexWeights[i] > 0)
                {
                    w = sel.vertexWeights[i] / 255.0f;
                }
                out.pointWeights[p] = w;
            }
            for (uint32_t f : sel.triangleIndices)
            {
                if (f < fileFaces)
                {
                    out.faces[f] = true;
                }
            }
            // a proxy moves with the selections its points were in (a turret)
            for (const auto& t : proxies)
            {
                const auto& own = mesh.selections[t.selection];
                bool shared = false;
                for (uint32_t p : own.vertexIndices)
                {
                    shared = shared || (p < out.pointWeights.size() && out.pointWeights[p] > 0);
                }
                if (shared)
                {
                    for (int p : t.points)
                    {
                        out.pointWeights[p] = 1;
                    }
                    out.faces[t.face] = true;
                }
            }
            lod.selections.push_back(out);
        }
        for (const auto& t : proxies)
        {
            WriterSelection out;
            out.name = t.name;
            out.pointWeights.assign(lod.points.size(), 0.0f);
            out.faces.assign(lod.faces.size(), false);
            for (int p : t.points)
            {
                out.pointWeights[p] = 1;
            }
            out.faces[t.face] = true;
            lod.selections.push_back(out);
        }
        for (const auto& p : mesh.properties)
        {
            lod.properties.emplace_back(p.name, p.value);
        }
        lods.push_back(std::move(lod));
    }
    // the geometry LOD's mass, per point
    for (auto& lod : lods)
    {
        if (lod.resolution > 0.9e13f && lod.resolution < 1.1e13f && lod.points.size() == model.massArray.size())
        {
            lod.mass = model.massArray;
        }
        // (the file's mass kept per point of its source, not per vertex as
        // here: the model's mass shared out over its points, else a rebuilt
        // model has none, and its physics fail: a helicopter's goes NaN in
        // flight)
        else if (lod.resolution > 0.9e13f && lod.resolution < 1.1e13f && !lod.points.empty() && model.mass > 0)
        {
            lod.mass.assign(lod.points.size(), model.mass / static_cast<float>(lod.points.size()));
        }
    }
    return lods;
}

} // namespace Poseidon::Asset::Formats::MLOD
