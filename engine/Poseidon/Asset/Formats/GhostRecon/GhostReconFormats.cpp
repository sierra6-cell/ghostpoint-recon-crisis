#include <Poseidon/Asset/Formats/GhostRecon/GhostReconFormats.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <stdexcept>

namespace Poseidon::Asset::Formats::GhostRecon
{
namespace
{
// Little-endian cursor over a byte buffer; every read is bounds-checked.
class Reader
{
  public:
    explicit Reader(const std::vector<uint8_t>& data) : _data(data) {}

    size_t Pos() const { return _pos; }
    void Seek(size_t pos) { _pos = pos; }
    size_t Remaining() const { return _data.size() - _pos; }
    bool AtEnd() const { return _pos >= _data.size(); }

    void Need(size_t bytes, const char* what) const
    {
        if (bytes > Remaining())
        {
            throw std::runtime_error(std::string("unexpected end of file reading ") + what);
        }
    }

    template <typename T>
    T Read(const char* what = "value")
    {
        Need(sizeof(T), what);
        T value;
        std::memcpy(&value, _data.data() + _pos, sizeof(T));
        _pos += sizeof(T);
        return value;
    }

    uint32_t U32(const char* what = "uint") { return Read<uint32_t>(what); }
    float F32(const char* what = "float") { return Read<float>(what); }
    uint8_t U8(const char* what = "byte") { return Read<uint8_t>(what); }

    void Skip(size_t bytes, const char* what = "data")
    {
        Need(bytes, what);
        _pos += bytes;
    }

    // Count of elements each at least `minSize` bytes long; rejects counts the
    // rest of the file cannot hold.
    uint32_t Count(size_t minSize, const char* what)
    {
        uint32_t count = U32(what);
        if (minSize > 0 && static_cast<uint64_t>(count) * minSize > Remaining())
        {
            throw std::runtime_error(std::string("bad ") + what + " count " + std::to_string(count));
        }
        return count;
    }

    // Length-prefixed string; the stored length includes the trailing NUL.
    std::string String(const char* what = "string")
    {
        uint32_t length = U32(what);
        if (length > 4096)
        {
            throw std::runtime_error(std::string("bad ") + what + " length " + std::to_string(length));
        }
        Need(length, what);
        const char* begin = reinterpret_cast<const char*>(_data.data() + _pos);
        _pos += length;
        size_t used = strnlen(begin, length);
        return std::string(begin, used);
    }

    void Expect(const char* text)
    {
        std::string got = String(text);
        if (got != text)
        {
            throw std::runtime_error(std::string("expected '") + text + "', found '" + got + "'");
        }
    }

    Vec2 V2() { return {F32(), F32()}; }
    Vec3 V3() { return {F32(), F32(), F32()}; }
    Quat Q()
    {
        Quat q;
        q.x = F32();
        q.y = F32();
        q.z = F32();
        q.w = F32();
        return q;
    }

  private:
    const std::vector<uint8_t>& _data;
    size_t _pos = 0;
};

struct SectionHeader
{
    uint32_t size = 0;
    uint32_t id = 0;
    uint32_t version = 0;
    std::string name;
};

SectionHeader ReadSection(Reader& r)
{
    SectionHeader h;
    h.size = r.U32("section size");
    h.id = r.U32("section id");
    r.Expect("Version");
    h.version = r.U32("section version");
    h.name = r.String("section name");
    return h;
}

void ReadColor(Reader& r, float* out)
{
    for (int i = 0; i < 4; i++)
    {
        out[i] = r.F32("color");
    }
}

void ReadMaterialList(Reader& r, Model& model)
{
    ReadSection(r);
    uint32_t materials = r.Count(61, "material");
    for (uint32_t i = 0; i < materials; i++)
    {
        Material m;
        m.name = ReadSection(r).name;
        m.opacity = r.F32();
        r.U32();
        ReadColor(r, m.ambient);
        ReadColor(r, m.diffuse);
        ReadColor(r, m.specular);
        m.specularLevel = r.F32();
        m.twoSided = r.U8() != 0;
        model.materials.push_back(m);
    }
    uint32_t textures = r.Count(16, "texture");
    for (uint32_t i = 0; i < textures; i++)
    {
        SectionHeader h = ReadSection(r);
        TextureRef t;
        if (h.version > 1)
        {
            r.U8();
        }
        t.name = r.String("texture name");
        t.transparency = r.U32();
        t.tiling = r.U32();
        t.selfIllumination = r.F32();
        model.textures.push_back(t);
    }
}

Mesh ReadMesh(Reader& r, uint32_t objectVersion, size_t positionCount)
{
    Mesh mesh;
    uint8_t detailTexture = 0;
    if (objectVersion > 6)
    {
        r.U8();
        r.U8();
        detailTexture = r.U8();
    }
    else
    {
        r.Skip(6, "mesh flags");
    }
    mesh.materialIndex = r.U32();
    uint32_t textured = r.U32();
    if (textured)
    {
        mesh.textureIndex = static_cast<int>(r.U32());
        if (detailTexture)
        {
            r.U32();
        }
    }
    r.Skip(6 * 4, "mapping");

    uint32_t faces = r.Count(28, "face");
    r.Skip(static_cast<size_t>(faces) * 16, "face planes");
    mesh.faces.resize(faces);
    for (auto& f : mesh.faces)
    {
        for (auto& i : f.position)
        {
            i = r.Read<uint16_t>("face index");
            if (i >= positionCount)
            {
                throw std::runtime_error("face position index out of range");
            }
        }
    }
    for (auto& f : mesh.faces)
    {
        for (auto& i : f.corner)
        {
            i = r.Read<uint16_t>("face corner");
        }
    }
    uint32_t vertices = r.Count(12, "mesh vertex");
    uint32_t layers = r.U32("texture layers");
    if (layers > 8)
    {
        throw std::runtime_error("bad texture layer count");
    }
    mesh.normals.resize(vertices);
    for (auto& n : mesh.normals)
    {
        n = r.V3();
    }
    // UV layers are stored one full set after another; keep the first.
    r.Need(static_cast<size_t>(vertices) * layers * 8, "uvs");
    mesh.uvs.resize(vertices);
    for (uint32_t layer = 0; layer < layers; layer++)
    {
        for (uint32_t v = 0; v < vertices; v++)
        {
            Vec2 uv = r.V2();
            if (layer == 0)
            {
                mesh.uvs[v] = uv;
            }
        }
    }
    r.Skip(static_cast<size_t>(vertices) * 16, "vertex colors");
    for (const auto& f : mesh.faces)
    {
        for (auto i : f.corner)
        {
            if (i >= vertices)
            {
                throw std::runtime_error("face corner index out of range");
            }
        }
    }
    return mesh;
}

GeometryObject ReadGeometryObject(Reader& r)
{
    SectionHeader h = ReadSection(r);
    GeometryObject obj;
    obj.name = h.name;
    if (h.version > 6)
    {
        r.U8(); // dark mapped
        r.U8(); // casts shadows
    }
    uint32_t positions = r.Count(12, "vertex");
    obj.positions.resize(positions);
    for (auto& p : obj.positions)
    {
        p = r.V3();
    }
    uint32_t meshes = r.Count(30, "mesh");
    for (uint32_t m = 0; m < meshes; m++)
    {
        obj.meshes.push_back(ReadMesh(r, h.version, obj.positions.size()));
    }
    return obj;
}

void ReadGeometryList(Reader& r, Model& model)
{
    ReadSection(r);
    uint32_t objects = r.Count(20, "object");
    for (uint32_t o = 0; o < objects; o++)
    {
        SectionHeader h = ReadSection(r);
        // POB models wrap each geometry object in a node (section id 35, the
        // same name) that ends some bytes after it, levels their rooms in one
        // of id 4 (its portals and lights after the geometry)
        size_t nodeEnd = 0;
        if (h.id == 35 || h.id == 4)
        {
            nodeEnd = r.Pos() + h.size;
            h = ReadSection(r);
        }
        GeometryObject obj;
        obj.name = h.name;
        if (h.version > 6)
        {
            r.U8(); // dark mapped
            r.U8(); // casts shadows
        }
        uint32_t positions = r.Count(12, "vertex");
        obj.positions.resize(positions);
        for (auto& p : obj.positions)
        {
            p = r.V3();
        }
        uint32_t meshes = r.Count(30, "mesh");
        for (uint32_t m = 0; m < meshes; m++)
        {
            obj.meshes.push_back(ReadMesh(r, h.version, obj.positions.size()));
        }
        model.objects.push_back(std::move(obj));
        if (nodeEnd)
        {
            r.Seek(nodeEnd);
        }
    }
}

void ReadPoints(Reader& r, Model& model)
{
    uint32_t points = r.Count(52, "point");
    for (uint32_t i = 0; i < points; i++)
    {
        AttachPoint p;
        p.name = r.String("point name");
        p.axisX = r.V3();
        p.axisY = r.V3();
        p.axisZ = r.V3();
        p.position = r.V3();
        model.points.push_back(p);
    }
}

void ReadBone(Reader& r, Model& model, int parent, int depth)
{
    if (depth > 64)
    {
        throw std::runtime_error("skeleton too deep");
    }
    Bone bone;
    r.U32("bone id");
    r.Expect("Version");
    r.U32("bone version");
    bone.name = r.String("bone name");
    bone.parent = parent;
    bone.position = r.V3();
    bone.rotation = r.Q();
    r.F32();
    int index = static_cast<int>(model.bones.size());
    model.bones.push_back(bone);
    uint32_t children = r.Count(40, "bone child");
    for (uint32_t c = 0; c < children; c++)
    {
        ReadBone(r, model, index, depth + 1);
    }
}

void ReadSkin(Reader& r, Model& model)
{
    r.String("skin tag");
    r.U32("skin id");
    r.String("skin name");
    std::map<std::string, int> boneIndex;
    for (size_t i = 0; i < model.bones.size(); i++)
    {
        boneIndex[model.bones[i].name] = static_cast<int>(i);
    }
    uint32_t vertices = r.Count(8, "skinned vertex");
    for (uint32_t v = 0; v < vertices; v++)
    {
        uint32_t vertex = r.U32("skinned vertex index");
        uint32_t influences = r.Count(9, "influence");
        auto& list = model.skin[vertex];
        for (uint32_t i = 0; i < influences; i++)
        {
            std::string name = r.String("influence bone");
            float weight = r.F32();
            auto it = boneIndex.find(name);
            if (it == boneIndex.end())
            {
                throw std::runtime_error("skin references unknown bone '" + name + "'");
            }
            list.push_back({it->second, weight});
        }
    }
}

void ReadModelBody(Reader& r, Model& model)
{
    r.Expect("BeginModel");
    ReadMaterialList(r, model);
    ReadGeometryList(r, model);
}

uint8_t Expand(uint32_t value, int bits)
{
    if (bits <= 0)
    {
        return 255;
    }
    uint32_t max = (1u << bits) - 1;
    return static_cast<uint8_t>((value * 255 + max / 2) / max);
}

bool EqualsNoCase(const std::string& a, const char* b)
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
} // namespace

RsbImage ReadRsb(const std::vector<uint8_t>& data)
{
    Reader r(data);
    RsbImage img;
    img.version = r.U32("rsb version");
    img.width = static_cast<int>(r.U32("width"));
    img.height = static_cast<int>(r.U32("height"));
    if (img.version > 11 || img.width <= 0 || img.height <= 0 || img.width > 8192 || img.height > 8192)
    {
        throw std::runtime_error("not an RSB texture");
    }
    size_t pixels = static_cast<size_t>(img.width) * img.height;

    auto readMasks = [&]()
    {
        img.bitsRed = static_cast<int>(r.U32());
        img.bitsGreen = static_cast<int>(r.U32());
        img.bitsBlue = static_cast<int>(r.U32());
        img.bitsAlpha = static_cast<int>(r.U32());
    };

    bool paletted = false;
    if (img.version == 0)
    {
        paletted = r.U32() != 0;
        if (!paletted)
        {
            readMasks();
        }
    }
    else
    {
        if (img.version > 7)
        {
            r.Skip(7, "rsb flags");
        }
        readMasks();
        if (img.version >= 9)
        {
            r.U32();
            img.dxtType = static_cast<int>(r.Read<int32_t>());
        }
    }

    if (paletted)
    {
        uint8_t palette[1024];
        r.Need(sizeof(palette), "palette");
        for (uint8_t& b : palette)
        {
            b = r.U8();
        }
        r.Need(pixels, "indices");
        img.rgba.resize(pixels * 4);
        for (size_t i = 0; i < pixels; i++)
        {
            const uint8_t* c = &palette[r.U8() * 4];
            img.rgba[i * 4 + 0] = c[2];
            img.rgba[i * 4 + 1] = c[1];
            img.rgba[i * 4 + 2] = c[0];
            img.rgba[i * 4 + 3] = 255;
        }
        img.bitsRed = img.bitsGreen = img.bitsBlue = 8;
        return img;
    }

    if (img.dxtType >= 0)
    {
        return img; // block compressed; left to the caller
    }

    int bits = img.bitsRed + img.bitsGreen + img.bitsBlue + img.bitsAlpha;
    if (bits != 16 && bits != 24 && bits != 32)
    {
        throw std::runtime_error("unsupported RSB pixel layout " + std::to_string(bits) + " bits");
    }
    int bytes = bits / 8;
    r.Need(pixels * bytes, "pixels");
    img.rgba.resize(pixels * 4);
    // Channels are packed high to low as A, R, G, B.
    int shiftB = 0;
    int shiftG = img.bitsBlue;
    int shiftR = shiftG + img.bitsGreen;
    int shiftA = shiftR + img.bitsRed;
    for (size_t i = 0; i < pixels; i++)
    {
        uint32_t v = 0;
        for (int b = 0; b < bytes; b++)
        {
            v |= static_cast<uint32_t>(r.U8()) << (8 * b);
        }
        auto channel = [&](int shift, int count) { return count ? (v >> shift) & ((1u << count) - 1) : 0u; };
        img.rgba[i * 4 + 0] = Expand(channel(shiftR, img.bitsRed), img.bitsRed);
        img.rgba[i * 4 + 1] = Expand(channel(shiftG, img.bitsGreen), img.bitsGreen);
        img.rgba[i * 4 + 2] = Expand(channel(shiftB, img.bitsBlue), img.bitsBlue);
        img.rgba[i * 4 + 3] = img.bitsAlpha ? Expand(channel(shiftA, img.bitsAlpha), img.bitsAlpha) : 255;
    }
    return img;
}

Model ReadQob(const std::vector<uint8_t>& data)
{
    Reader r(data);
    Model model;
    ReadModelBody(r, model);
    ReadPoints(r, model);
    r.Expect("EndModel");
    return model;
}

Model ReadPob(const std::vector<uint8_t>& data, size_t* objectListAt)
{
    Reader r(data);
    r.Expect("BeginPOB");
    r.F32("pob version");
    r.F32("pob value");
    Model model;
    ReadModelBody(r, model);
    // the attach points are laid out differently in POBs: skipped (to EndModel)
    static const char endModel[] = "EndModel";
    size_t end = r.Pos();
    while (end + sizeof(endModel) <= data.size() && std::memcmp(data.data() + end, endModel, sizeof(endModel)) != 0)
    {
        end++;
    }
    if (end + sizeof(endModel) > data.size())
    {
        throw std::runtime_error("POB without EndModel");
    }
    if (objectListAt)
    {
        *objectListAt = end + sizeof(endModel);
    }
    return model;
}

namespace
{
// One node of a POB's object list, `parent` its parent's placement
void ReadPlacement(Reader& r, const Placement& parent, bool root, int depth, std::vector<Placement>& out)
{
    if (depth > 64)
    {
        throw std::runtime_error("object list too deep");
    }
    if (root)
    {
        ReadSection(r);
    }
    const SectionHeader h = ReadSection(r);
    if (h.size == 1) // a geometry object, by its name
    {
        r.U8("placed object");
        out.push_back(parent);
        out.back().name = h.name;
        return;
    }
    const size_t end = r.Pos() + h.size;
    if (h.id >= 51 && h.id <= 54) // lights, sounds, effects
    {
        r.Seek(end);
        return;
    }
    r.String("node text");
    Placement p;
    p.axisX = parent.Turn(r.V3());
    p.axisY = parent.Turn(r.V3());
    p.axisZ = parent.Turn(r.V3());
    p.position = parent.Apply(r.V3());
    if (h.id == 50) // an animated one: its keys are left out
    {
        r.Skip(31, "animation");
        for (const uint32_t rotation : {0u, 1u})
        {
            const uint32_t keys = r.Count(24, "animation key");
            for (uint32_t k = 0; k < keys; k++)
            {
                const uint32_t kind = r.U32("animation key kind");
                const size_t size = rotation ? (kind == 4 ? 40 : 0) : (kind == 3 ? 24 : kind == 5 ? 36 : 0);
                if (size == 0)
                {
                    throw std::runtime_error("unknown animation key " + std::to_string(kind));
                }
                r.Skip(size - 4, "animation key");
            }
        }
    }
    const uint32_t children = r.Count(20, "node child");
    for (uint32_t c = 0; c < children; c++)
    {
        ReadPlacement(r, p, false, depth + 1, out);
    }
}
} // namespace

std::vector<Placement> ReadPobPlacements(const std::vector<uint8_t>& data, size_t objectListAt)
{
    Reader r(data);
    r.Seek(objectListAt);
    ReadSection(r);
    std::vector<Placement> out;
    const uint32_t roots = r.Count(20, "node");
    for (uint32_t i = 0; i < roots; i++)
    {
        ReadPlacement(r, Placement(), true, 0, out);
    }
    return out;
}

Model ReadMapRooms(const std::vector<uint8_t>& data)
{
    Reader r(data);
    Model model;
    if (r.String("map tag").rfind("BeginMap", 0) != 0)
    {
        throw std::runtime_error("not a Ghost Recon map");
    }
    r.U32();
    ReadMaterialList(r, model);
    ReadGeometryList(r, model);
    return model;
}

Model ReadMap(const std::vector<uint8_t>& data)
{
    Reader r(data);
    Model model;
    std::string magic = r.String("map tag");
    if (magic.rfind("BeginMap", 0) != 0)
    {
        throw std::runtime_error("not a Ghost Recon map");
    }
    r.U32();
    ReadMaterialList(r, model);
    // Geometry objects (section id 3) anywhere after the material list: scan
    // for their headers and keep every one that parses whole.
    static const char version[] = "Version";
    const size_t start = r.Pos();
    for (size_t k = start; k + 24 < data.size();)
    {
        uint32_t id, tagLength;
        std::memcpy(&id, data.data() + k + 4, 4);
        std::memcpy(&tagLength, data.data() + k + 8, 4);
        if (id == 3 && tagLength == sizeof(version) && std::memcmp(data.data() + k + 12, version, sizeof(version)) == 0)
        {
            try
            {
                r.Seek(k);
                GeometryObject obj = ReadGeometryObject(r);
                if (!obj.positions.empty() && !obj.meshes.empty())
                {
                    model.objects.push_back(std::move(obj));
                    k = r.Pos();
                    continue;
                }
            }
            catch (const std::exception&)
            {
            }
        }
        k++;
    }
    return model;
}

Model ReadChr(const std::vector<uint8_t>& data)
{
    Reader r(data);
    Model model;
    r.F32("chr version");
    ReadModelBody(r, model);
    r.U32();
    r.Expect("EndModel");
    ReadBone(r, model, -1, 0);
    ReadSkin(r, model);
    return model;
}

Animation ReadBmf(const std::vector<uint8_t>& data)
{
    Reader r(data);
    Animation anim;
    anim.duration = r.F32("duration");
    anim.frameCount = r.U32("frame count");
    uint32_t bones = r.Count(12, "bone");
    for (uint32_t b = 0; b < bones; b++)
    {
        BoneTrack track;
        track.bone = r.String("bone name");
        uint32_t positions = r.Count(16, "position key");
        track.positions.resize(positions);
        for (auto& k : track.positions)
        {
            k.tick = r.U32();
            k.position = r.V3();
        }
        uint32_t rotations = r.Count(20, "rotation key");
        track.rotations.resize(rotations);
        for (auto& k : track.rotations)
        {
            k.tick = r.U32();
            k.rotation = r.Q();
        }
        anim.tracks.push_back(std::move(track));
    }
    return anim;
}

float Animation::Seconds() const
{
    uint32_t last = 0;
    for (const auto& t : tracks)
    {
        for (const auto& k : t.positions)
        {
            last = std::max(last, k.tick);
        }
        for (const auto& k : t.rotations)
        {
            last = std::max(last, k.tick);
        }
    }
    return last > 0 ? last / AnimationFps : 1 / AnimationFps;
}

const TextNode* TextNode::Child(const char* name) const
{
    for (const auto& c : children)
    {
        if (EqualsNoCase(c.tag, name))
        {
            return &c;
        }
    }
    return nullptr;
}

std::string TextNode::ChildText(const char* name, const std::string& fallback) const
{
    const TextNode* c = Child(name);
    return c ? c->text : fallback;
}

TextNode ReadTextFile(const std::string& text)
{
    TextNode root;
    std::vector<TextNode*> stack{&root};
    size_t i = 0;
    auto trim = [](std::string s)
    {
        size_t b = s.find_first_not_of(" \t\r\n");
        size_t e = s.find_last_not_of(" \t\r\n");
        return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
    };
    while (i < text.size())
    {
        size_t open = text.find('<', i);
        if (open == std::string::npos)
        {
            break;
        }
        stack.back()->text += trim(text.substr(i, open - i));
        size_t close = text.find('>', open);
        if (close == std::string::npos)
        {
            throw std::runtime_error("unterminated tag");
        }
        std::string inner = text.substr(open + 1, close - open - 1);
        i = close + 1;
        if (inner.empty() || inner[0] == '!' || inner[0] == '?')
        {
            continue;
        }
        if (inner[0] == '/')
        {
            if (stack.size() > 1)
            {
                stack.pop_back();
            }
            continue;
        }
        bool selfClosing = inner.back() == '/';
        if (selfClosing)
        {
            inner.pop_back();
        }
        TextNode node;
        size_t nameEnd = inner.find_first_of(" \t\r\n");
        node.tag = inner.substr(0, nameEnd);
        // attributes: name = "value"
        size_t p = nameEnd;
        while (p != std::string::npos && p < inner.size())
        {
            size_t eq = inner.find('=', p);
            if (eq == std::string::npos)
            {
                break;
            }
            std::string key = trim(inner.substr(p, eq - p));
            size_t q1 = inner.find('"', eq);
            size_t q2 = q1 == std::string::npos ? q1 : inner.find('"', q1 + 1);
            if (q2 == std::string::npos)
            {
                break;
            }
            node.attributes[key] = inner.substr(q1 + 1, q2 - q1 - 1);
            p = q2 + 1;
        }
        stack.back()->children.push_back(std::move(node));
        if (!selfClosing)
        {
            stack.push_back(&stack.back()->children.back());
        }
    }
    return root;
}
} // namespace Poseidon::Asset::Formats::GhostRecon
