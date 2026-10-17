#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/Asset/Formats/GhostRecon/GhostReconConvert.hpp>
#include <Poseidon/Asset/Formats/GhostRecon/GhostReconFormats.hpp>
#include <Poseidon/Asset/Formats/P3D/MLODLoader.hpp>
#include <Poseidon/Asset/Formats/P3D/MLODWriter.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

using namespace Poseidon::Asset::Formats;
using namespace Poseidon::Asset::Formats::GhostRecon;
using Catch::Approx;

namespace
{
struct Bytes
{
    std::vector<uint8_t> data;
    void U32(uint32_t v)
    {
        for (int i = 0; i < 4; i++)
        {
            data.push_back(static_cast<uint8_t>(v >> (8 * i)));
        }
    }
    void U16(uint16_t v)
    {
        data.push_back(static_cast<uint8_t>(v));
        data.push_back(static_cast<uint8_t>(v >> 8));
    }
    void F32(float f)
    {
        uint32_t v;
        std::memcpy(&v, &f, 4);
        U32(v);
    }
    void Str(const std::string& s)
    {
        U32(static_cast<uint32_t>(s.size() + 1));
        data.insert(data.end(), s.begin(), s.end());
        data.push_back(0);
    }
};
} // namespace

TEST_CASE("RSB 16-bit RGB565 textures decode to RGBA", "[ghostrecon][rsb]")
{
    Bytes b;
    b.U32(1); // version
    b.U32(2); // width
    b.U32(1); // height
    b.U32(5), b.U32(6), b.U32(5), b.U32(0);
    b.U16(0xF800); // pure red
    b.U16(0x07E0); // pure green
    RsbImage img = ReadRsb(b.data);
    REQUIRE(img.width == 2);
    REQUIRE(img.rgba.size() == 8);
    CHECK(img.rgba[0] == 255);
    CHECK(img.rgba[1] == 0);
    CHECK(img.rgba[3] == 255);
    CHECK(img.rgba[4] == 0);
    CHECK(img.rgba[5] == 255);
}

TEST_CASE("RSB 4444 textures keep their alpha", "[ghostrecon][rsb]")
{
    Bytes b;
    b.U32(1);
    b.U32(1);
    b.U32(1);
    b.U32(4), b.U32(4), b.U32(4), b.U32(4);
    b.U16(0x80F0); // alpha 8/15, red 0, green 15, blue 0
    RsbImage img = ReadRsb(b.data);
    CHECK(img.rgba[0] == 0);
    CHECK(img.rgba[1] == 255);
    CHECK(img.rgba[3] == 136);
}

TEST_CASE("Truncated or bogus RSB files are rejected", "[ghostrecon][rsb]")
{
    Bytes b;
    b.U32(1);
    b.U32(64);
    b.U32(64);
    b.U32(5), b.U32(6), b.U32(5), b.U32(0);
    CHECK_THROWS_AS(ReadRsb(b.data), std::runtime_error);
    Bytes junk;
    junk.U32(99);
    junk.U32(1);
    junk.U32(1);
    CHECK_THROWS_AS(ReadRsb(junk.data), std::runtime_error);
}

TEST_CASE("BMF animations list per-bone keys", "[ghostrecon][bmf]")
{
    Bytes b;
    b.F32(2.0f);
    b.U32(2);
    b.U32(1);
    b.Str("Head");
    b.U32(1); // position keys
    b.U32(0), b.F32(1), b.F32(2), b.F32(3);
    b.U32(2); // rotation keys
    b.U32(0), b.F32(0), b.F32(0), b.F32(0), b.F32(1);
    b.U32(9600), b.F32(0), b.F32(0), b.F32(0.7071f), b.F32(0.7071f);
    GhostRecon::Animation anim = ReadBmf(b.data);
    CHECK(anim.duration == 2.0f);
    REQUIRE(anim.tracks.size() == 1);
    CHECK(anim.tracks[0].bone == "Head");
    CHECK(anim.tracks[0].positions[0].position.z == 3.0f);
    CHECK(anim.tracks[0].rotations[1].tick == 9600);
}

TEST_CASE("Ghost Recon text files parse into tag trees", "[ghostrecon][text]")
{
    const char* gun = "<GunFile>\r\n\t<Weight>4.300000</Weight>\r\n"
                      "\t<Selective>\r\n\t\t<SelectiveOption RateOfFire = \"600\" RoundsPerShot = \"1\"/>\r\n"
                      "\t</Selective>\r\n</GunFile>\r\n";
    TextNode root = ReadTextFile(gun);
    const TextNode* file = root.Child("gunfile");
    REQUIRE(file);
    CHECK(file->ChildText("Weight") == "4.300000");
    const TextNode* sel = file->Child("Selective");
    REQUIRE(sel);
    REQUIRE(sel->children.size() == 1);
    CHECK(sel->children[0].attributes.at("RateOfFire") == "600");
}

TEST_CASE("Selection weights round trip through the MLOD writer and loader", "[ghostrecon][mlod]")
{
    MLOD::WriterLod lod;
    lod.points = {{0, 0, 0, 0}, {1, 0, 0, 0}, {0, 1, 0, 0}};
    lod.normals = {{0, 0, 1}};
    MLOD::WriterFace face;
    face.texture = "gr\\test.paa";
    face.vertices = {{0, 0, 0, 0}, {1, 0, 1, 0}, {2, 0, 0, 1}};
    lod.faces.push_back(face);
    lod.properties.push_back({"autocenter", "0"});
    MLOD::WriterSelection bone;
    bone.name = "LHand";
    bone.pointWeights = {1.0f, 0.5f, 0.0f};
    bone.faces = {true};
    lod.selections.push_back(bone);

    std::vector<uint8_t> bytes = MLOD::WriteMlod({lod});
    auto model =
        MLODLoader::loadFromBuffer(reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), "t");
    REQUIRE(model.lodLevels.size() == 1);
    const auto& mesh = model.lodLevels[0].mesh;
    REQUIRE(mesh.selections.size() == 1);
    const auto& sel = mesh.selections[0];
    CHECK(sel.name == "LHand");
    REQUIRE(sel.vertexWeights.size() == sel.vertexIndices.size());
    std::vector<int> weights(sel.vertexWeights.begin(), sel.vertexWeights.end());
    std::sort(weights.begin(), weights.end());
    REQUIRE(weights.size() == 2);
    CHECK(weights[0] == 128); // 0.5
    CHECK(weights[1] == 255); // full
    bool autoCenterOff = false;
    for (const auto& p : mesh.properties)
    {
        autoCenterOff |= p.name == "autocenter" && p.value == "0";
    }
    CHECK(autoCenterOff);
}

TEST_CASE("MLOD writer rejects texture names the engine cannot store", "[ghostrecon][mlod]")
{
    MLOD::WriterLod lod;
    lod.points = {{0, 0, 0, 0}, {1, 0, 0, 0}, {0, 1, 0, 0}};
    MLOD::WriterFace face;
    face.texture = std::string(40, 'x');
    face.vertices = {{0, 0, 0, 0}, {1, 0, 0, 0}, {2, 0, 0, 0}};
    lod.faces.push_back(face);
    CHECK_THROWS_AS(MLOD::WriteMlod({lod}), std::runtime_error);
}

TEST_CASE("Ghost Recon Z-up space maps to the engine's Y-up space", "[ghostrecon][convert]")
{
    Vec3 e = ToEngine({1, 2, 3}, 0.01f);
    CHECK(e.x == Approx(0.01f));
    CHECK(e.y == Approx(0.03f));
    CHECK(e.z == Approx(0.02f));
}

namespace
{
// Two bones: root at the origin, child 10 cm up the Z axis.
Model TwoBoneSkeleton()
{
    Model m;
    Bone root;
    root.name = "Root";
    Bone child;
    child.name = "Child";
    child.parent = 0;
    child.position = {0, 0, 10};
    m.bones = {root, child};
    return m;
}

Vec3 Apply(const Affine& a, const Vec3& v)
{
    return {a.m[0] * v.x + a.m[3] * v.y + a.m[6] * v.z + a.m[9], a.m[1] * v.x + a.m[4] * v.y + a.m[7] * v.z + a.m[10],
            a.m[2] * v.x + a.m[5] * v.y + a.m[8] * v.z + a.m[11]};
}
} // namespace

TEST_CASE("Unkeyed bones stay in their bind pose", "[ghostrecon][rtm]")
{
    Model m = TwoBoneSkeleton();
    GhostRecon::Animation anim;
    RtmAnimation rtm = ToRtm(m, anim, CharacterScale, false);
    REQUIRE(rtm.phases.size() == 1);
    for (const auto& mat : rtm.phases[0].matrices)
    {
        Vec3 p = Apply(mat, {0.1f, 0.2f, 0.3f});
        CHECK(p.x == Approx(0.1f));
        CHECK(p.y == Approx(0.2f));
        CHECK(p.z == Approx(0.3f));
    }
}

TEST_CASE("A rotated parent carries its child's vertices with it", "[ghostrecon][rtm]")
{
    Model m = TwoBoneSkeleton();
    GhostRecon::Animation anim;
    BoneTrack track;
    track.bone = "Root";
    // 90 degrees about Ghost Recon X: Z (up) turns into -Y
    const float s = std::sqrt(0.5f);
    track.rotations = {{0, {s, 0, 0, -s}}};
    anim.tracks.push_back(track);
    RtmAnimation rtm = ToRtm(m, anim, CharacterScale, false);
    // A vertex at the child joint: GR (0, 0, 10) cm = engine (0, 0.1, 0) m.
    Vec3 joint = Apply(rtm.phases[0].matrices[1], {0, 0.1f, 0});
    // Rotated to GR (0, 10, 0) cm or (0, -10, 0) depending on sign: engine z = +-0.1, y = 0.
    CHECK(joint.y == Approx(0).margin(1e-5));
    CHECK(std::fabs(joint.z) == Approx(0.1f));
    // Both bones agree on the joint, so the skin does not tear there.
    Vec3 viaRoot = Apply(rtm.phases[0].matrices[0], {0, 0.1f, 0});
    CHECK(viaRoot.z == Approx(joint.z));
}

TEST_CASE("Walk cycles can be made to play in place", "[ghostrecon][rtm]")
{
    Model m = TwoBoneSkeleton();
    GhostRecon::Animation anim;
    BoneTrack track;
    track.bone = "Root";
    track.positions = {{0, {0, 0, 0}}, {4800, {0, -150, 0}}};
    anim.tracks.push_back(track);
    RtmAnimation rtm = ToRtm(m, anim, CharacterScale, true);
    CHECK(rtm.stepZ == Approx(1.5f));
    REQUIRE(rtm.phases.size() == 2);
    // the root does not travel any more
    CHECK(rtm.phases[1].matrices[0].m[11] == Approx(0).margin(1e-5));
    std::vector<uint8_t> bytes = WriteRtm(rtm);
    CHECK(std::memcmp(bytes.data(), "RTM_0101", 8) == 0);
    CHECK(bytes.size() == 8 + 12 + 8 + 2 * 32 + 2 * (4 + 2 * (32 + 48)));
}
