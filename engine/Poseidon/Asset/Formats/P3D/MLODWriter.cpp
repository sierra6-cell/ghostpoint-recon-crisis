#include <Poseidon/Asset/Formats/P3D/MLODWriter.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace Poseidon::Asset::Formats::MLOD
{
namespace
{
class Out
{
  public:
    template <typename T>
    void Put(T value)
    {
        const auto* p = reinterpret_cast<const uint8_t*>(&value);
        _data.insert(_data.end(), p, p + sizeof(T));
    }

    void Fixed(const std::string& text, size_t size)
    {
        if (text.size() >= size)
        {
            throw std::runtime_error("name too long for " + std::to_string(size) + "-byte field: " + text);
        }
        size_t start = _data.size();
        _data.resize(start + size, 0);
        std::memcpy(_data.data() + start, text.data(), text.size());
    }

    void Magic(const char* magic) { _data.insert(_data.end(), magic, magic + 4); }

    void Bytes(const std::vector<uint8_t>& bytes) { _data.insert(_data.end(), bytes.begin(), bytes.end()); }

    std::vector<uint8_t> Take() { return std::move(_data); }

  private:
    std::vector<uint8_t> _data;
};

void Tag(Out& out, const std::string& name, int32_t size)
{
    out.Fixed(name, 64);
    out.Put<int32_t>(size);
}

void WriteLod(Out& out, const WriterLod& lod)
{
    const int32_t nPoints = static_cast<int32_t>(lod.points.size());
    const int32_t nFaces = static_cast<int32_t>(lod.faces.size());
    const int32_t nNormals = static_cast<int32_t>(std::max<size_t>(lod.normals.size(), 1));

    // SP3X header (28 bytes)
    out.Magic("SP3X");
    out.Put<int32_t>(28);
    out.Put<int32_t>(0x100);
    out.Put<int32_t>(nPoints);
    out.Put<int32_t>(nNormals);
    out.Put<int32_t>(nFaces);
    out.Put<int32_t>(0);

    for (const auto& p : lod.points)
    {
        out.Put(p.x);
        out.Put(p.y);
        out.Put(p.z);
        out.Put<int32_t>(p.flags);
    }
    if (lod.normals.empty())
    {
        out.Put(0.0f);
        out.Put(1.0f);
        out.Put(0.0f);
    }
    for (const auto& n : lod.normals)
    {
        out.Put(n.x);
        out.Put(n.y);
        out.Put(n.z);
    }
    for (const auto& f : lod.faces)
    {
        if (f.vertices.size() < 3 || f.vertices.size() > 4)
        {
            throw std::runtime_error("faces need 3 or 4 vertices");
        }
        out.Fixed(f.texture, 32);
        out.Put<int32_t>(static_cast<int32_t>(f.vertices.size()));
        for (size_t i = 0; i < 4; i++)
        {
            WriterVertex v = i < f.vertices.size() ? f.vertices[i] : WriterVertex{};
            if (i < f.vertices.size() && (v.point < 0 || v.point >= nPoints || v.normal < 0 || v.normal >= nNormals))
            {
                throw std::runtime_error("face vertex index out of range");
            }
            out.Put<int32_t>(v.point);
            out.Put<int32_t>(v.normal);
            out.Put(v.u);
            out.Put(v.v);
        }
        out.Put<int32_t>(f.flags);
    }

    out.Magic("TAGG");
    for (const auto& sel : lod.selections)
    {
        if (static_cast<int32_t>(sel.pointWeights.size()) != nPoints ||
            static_cast<int32_t>(sel.faces.size()) != nFaces)
        {
            throw std::runtime_error("selection '" + sel.name + "' does not match the LOD size");
        }
        Tag(out, sel.name, nPoints + nFaces);
        std::vector<uint8_t> bytes;
        bytes.reserve(nPoints + nFaces);
        for (float w : sel.pointWeights)
        {
            bytes.push_back(w > 0 ? EncodeSelectionWeight(w) : 0);
        }
        for (bool f : sel.faces)
        {
            bytes.push_back(f ? 1 : 0);
        }
        out.Bytes(bytes);
    }
    for (const auto& [name, value] : lod.properties)
    {
        Tag(out, "#Property#", 128);
        out.Fixed(name, 64);
        out.Fixed(value, 64);
    }
    if (!lod.mass.empty())
    {
        if (static_cast<int32_t>(lod.mass.size()) != nPoints)
        {
            throw std::runtime_error("mass does not match the LOD size");
        }
        Tag(out, "#Mass#", nPoints * 4);
        for (float m : lod.mass)
        {
            out.Put(m);
        }
    }
    Tag(out, "#EndOfFile#", 0);
    out.Put(lod.resolution);
}
} // namespace

uint8_t EncodeSelectionWeight(float weight)
{
    int value = static_cast<int>(std::lround(std::clamp(weight, 0.0f, 1.0f) * 255));
    value = std::max(value, 1);
    return static_cast<uint8_t>(-value);
}

std::vector<uint8_t> WriteMlod(const std::vector<WriterLod>& lods)
{
    if (lods.empty())
    {
        throw std::runtime_error("a model needs at least one LOD");
    }
    Out out;
    out.Magic("MLOD");
    out.Put<uint16_t>(0x0101);
    out.Put<uint16_t>(0);
    out.Put<uint32_t>(static_cast<uint32_t>(lods.size()));
    for (const auto& lod : lods)
    {
        WriteLod(out, lod);
    }
    return out.Take();
}
} // namespace Poseidon::Asset::Formats::MLOD
