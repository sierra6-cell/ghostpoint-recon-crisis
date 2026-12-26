#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/Asset/Formats/GhostRecon/GhostReconCamo.hpp>
#include <Poseidon/Asset/Formats/GhostRecon/GhostReconConvert.hpp>
#include <Poseidon/Asset/Formats/GhostRecon/GhostReconFormats.hpp>
#include <Poseidon/Asset/Formats/GhostRecon/GhostReconIronSights.hpp>
#include <Poseidon/Asset/Formats/GhostRecon/GhostReconSight.hpp>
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
    // Ghost Recon characters face -Y; soldier models face -Z in their files, like
    // the stock (reversed) ones the engine turns round.
    Vec3 forward = ToEngine({0, -1, 0}, 1);
    CHECK(forward.z == Approx(-1.0f));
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
    // The joint swings down to horizontal (the root is also turned a quarter round, so only check it lies flat).
    CHECK(joint.y == Approx(0).margin(1e-5));
    CHECK(std::sqrt(joint.x * joint.x + joint.z * joint.z) == Approx(0.1f));
    // Both bones agree on the joint, so the skin does not tear there.
    Vec3 viaRoot = Apply(rtm.phases[0].matrices[0], {0, 0.1f, 0});
    CHECK(viaRoot.x == Approx(joint.x).margin(1e-5));
    CHECK(viaRoot.z == Approx(joint.z).margin(1e-5));
}

TEST_CASE("Walk cycles play in place and report their travel as the RTM step", "[ghostrecon][rtm]")
{
    Model m = TwoBoneSkeleton();
    GhostRecon::Animation anim;
    BoneTrack track;
    track.bone = "Root";
    // 1.5 m forward (Ghost Recon -Y) over the cycle
    track.positions = {{0, {0, 0, 0}}, {4800, {0, -150, 0}}};
    anim.tracks.push_back(track);
    RtmAnimation rtm = ToRtm(m, anim, CharacterScale, true);
    REQUIRE(rtm.phases.size() == 2);
    // the travel is taken out of the animation (the engine plays soldiers'
    // animations in place, or the body would jump back each cycle) ...
    CHECK(rtm.phases[1].matrices[0].m[11] == Approx(0).margin(1e-5));
    // ... and the step is that travel (engine -Z, forward in the file)
    CHECK(rtm.stepZ == Approx(-1.5f));
    CHECK(rtm.stepX == Approx(0).margin(1e-6));
    std::vector<uint8_t> bytes = WriteRtm(rtm);
    CHECK(std::memcmp(bytes.data(), "RTM_0101", 8) == 0);
    CHECK(bytes.size() == 8 + 12 + 8 + 2 * 32 + 2 * (4 + 2 * (32 + 48)));
}

namespace
{
// A Ghost Recon-like 21-bone skeleton standing in a T pose (centimetres, Z up,
// facing -Y), with no mesh.
Model GhostReconSkeleton()
{
    struct B
    {
        const char* name;
        int parent;
        Vec3 position;
    };
    static const B bones[] = {
        {"SpineRoot01", -1, {0, 0, 0}}, {"SpineLow", 0, {0, 0, 7}},  {"SpineMid", 1, {0, 0, 10}},
        {"SpineTop", 2, {0, 0, 16}},    {"Neck2", 3, {0, 0, 14}},    {"Neck", 4, {0, 0, 6}},
        {"Head", 5, {0, 0, 6}},         {"RBicep", 3, {-14, 0, 14}}, {"RForearm", 7, {-25, 0, 0}},
        {"RHand", 8, {-25, 0, 0}},      {"LBicep", 3, {14, 0, 14}},  {"LForearm", 10, {25, 0, 0}},
        {"LHand", 11, {25, 0, 0}},      {"RThigh", 0, {-9, 0, -5}},  {"RCalf", 13, {0, 0, -42}},
        {"RFoot", 14, {0, 0, -41}},     {"RToe", 15, {0, -14, -6}},  {"LThigh", 0, {9, 0, -5}},
        {"LCalf", 17, {0, 0, -42}},     {"LFoot", 18, {0, 0, -41}},  {"LToe", 19, {0, -14, -6}},
    };
    Model m;
    for (const auto& b : bones)
    {
        Bone bone;
        bone.name = b.name;
        bone.parent = b.parent;
        bone.position = b.position;
        m.bones.push_back(bone);
    }
    return m;
}

const MLOD::WriterLod* FindLod(const std::vector<MLOD::WriterLod>& lods, float resolution)
{
    for (const auto& lod : lods)
    {
        if (lod.resolution == resolution)
        {
            return &lod;
        }
    }
    return nullptr;
}

bool HasSelection(const MLOD::WriterLod& lod, const char* name)
{
    for (const auto& sel : lod.selections)
    {
        if (sel.name == name)
        {
            return true;
        }
    }
    return false;
}
} // namespace

TEST_CASE("Engine-facing bones get the names the game looks up", "[ghostrecon][rtm]")
{
    CHECK(EngineBoneName("Head") == "hlava");
    CHECK(EngineBoneName("Neck") == "krk");
    CHECK(EngineBoneName("RHand") == "pruka");
    CHECK(EngineBoneName("LHand") == "lruka");
    CHECK(EngineBoneName("SpineTop") == "SpineTop");

    Model m = GhostReconSkeleton();
    RtmAnimation rtm = ToRtm(m, GhostRecon::Animation{}, CharacterScale, false);
    REQUIRE(rtm.bones.size() == m.bones.size() + 2);
    CHECK(rtm.bones[m.bones.size()] == WeaponBone);
    CHECK(rtm.bones[m.bones.size() + 1] == LauncherBone);
    // weapon bones follow the right hand
    int hand = 9;
    REQUIRE(rtm.bones[hand] == "pruka");
    for (int i = 0; i < 12; i++)
    {
        CHECK(rtm.phases[0].matrices[m.bones.size()].m[i] == rtm.phases[0].matrices[hand].m[i]);
    }
}

TEST_CASE("Upper-body layering takes the arms from the equipment animation", "[ghostrecon][rtm]")
{
    Model m = GhostReconSkeleton();
    GhostRecon::Animation legs, hands;
    const float s = std::sqrt(0.5f);
    BoneTrack thigh{"RThigh", {}, {{0, {s, 0, 0, s}}}};
    BoneTrack bicep{"RBicep", {}, {{0, {0, s, 0, s}}}};
    BoneTrack wrongThigh{"RThigh", {}, {{0, {0, 0, s, s}}}};
    legs.tracks = {thigh};
    hands.tracks = {bicep, wrongThigh};
    RtmAnimation layered = ToRtm(m, legs, CharacterScale, false, &hands);
    RtmAnimation legsOnly = ToRtm(m, legs, CharacterScale, false);
    RtmAnimation handsOnly = ToRtm(m, hands, CharacterScale, false);
    auto same = [](const Affine& a, const Affine& b)
    {
        for (int i = 0; i < 12; i++)
        {
            if (std::fabs(a.m[i] - b.m[i]) > 1e-5f)
            {
                return false;
            }
        }
        return true;
    };
    CHECK(same(layered.phases[0].matrices[13], legsOnly.phases[0].matrices[13])); // RThigh from the legs
    CHECK(same(layered.phases[0].matrices[7], handsOnly.phases[0].matrices[7]));  // RBicep from the hands
}

TEST_CASE("A converted soldier has everything the game needs", "[ghostrecon][soldier]")
{
    Model m = GhostReconSkeleton();
    ConvertOptions options;
    options.scale = CharacterScale;
    std::vector<MLOD::WriterLod> lods = ToSoldierLods({&m}, options);

    const MLOD::WriterLod* visual = FindLod(lods, 1);
    REQUIRE(visual);
    for (const char* name : {"proxy:ak_47_v58_proxy.01", "proxy:rpg7_proxy.01", "proxy:beretta.01", "hlava", "pruka",
                             "lruka", "zbran", "roura"})
    {
        INFO(name);
        CHECK(HasSelection(*visual, name));
    }
    REQUIRE(FindLod(lods, MLOD::LodViewPilot));

    const MLOD::WriterLod* memory = FindLod(lods, MLOD::LodMemory);
    REQUIRE(memory);
    for (const char* name :
         {"zamerny", "pilot", "osa mireni", "osa otaceni", "stopaL", "stopaP", "granat", "proxy:ak_47_v58_proxy.01"})
    {
        INFO(name);
        CHECK(HasSelection(*memory, name));
    }

    for (float res : {MLOD::LodGeometry, MLOD::LodFireGeometry})
    {
        const MLOD::WriterLod* geometry = FindLod(lods, res);
        REQUIRE(geometry);
        CHECK(HasSelection(*geometry, "Component01"));
    }
    const MLOD::WriterLod* fire = FindLod(lods, MLOD::LodFireGeometry);
    for (const char* zone : {"hlava", "telo", "ruce", "nohy"})
    {
        INFO(zone);
        CHECK(HasSelection(*fire, zone));
    }
    CHECK_FALSE(FindLod(lods, MLOD::LodGeometry)->mass.empty());

    // It writes, and the loader reads every LOD back.
    std::vector<uint8_t> bytes = MLOD::WriteMlod(lods);
    auto model =
        MLODLoader::loadFromBuffer(reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), "s");
    CHECK(model.lodLevels.size() == lods.size());
}

TEST_CASE("Animation length comes from the key frames, not the file's time field", "[ghostrecon][bmf]")
{
    GhostRecon::Animation anim;
    anim.duration = 2; // every Ghost Recon BMF says 2
    anim.frameCount = 151;
    BoneTrack track;
    track.bone = "Root";
    track.rotations = {{0, {0, 0, 0, 1}}, {150, {0, 0, 0, 1}}};
    anim.tracks.push_back(track);
    CHECK(anim.Seconds() == Approx(150 / AnimationFps));
}

TEST_CASE("Animated characters walk the way their mesh faces", "[ghostrecon][rtm]")
{
    // Ghost Recon animates characters facing +X; a keyed root walking +X must
    // come out walking the mesh's forward (engine -Z in the file).
    Model m = TwoBoneSkeleton();
    GhostRecon::Animation anim;
    BoneTrack track;
    track.bone = "Root";
    track.positions = {{0, {0, 0, 0}}, {30, {100, 0, 0}}};
    track.rotations = {{0, {0, 0, 0, 1}}, {30, {0, 0, 0, 1}}};
    anim.tracks.push_back(track);
    RtmAnimation rtm = ToRtm(m, anim, CharacterScale, true);
    REQUIRE(rtm.phases.size() == 2);
    // in place (see above), the travel -Z: forward in the file
    CHECK(rtm.phases[1].matrices[0].m[11] == Approx(0).margin(1e-5));
    CHECK(rtm.phases[1].matrices[0].m[9] == Approx(0).margin(1e-5));
    CHECK(rtm.stepZ == Approx(-1.0f));
}

namespace
{
// A rifle-like QOB: grip at the origin, barrel along +Y, top along +Z.
Model TestRifle()
{
    Model m;
    GeometryObject obj;
    obj.name = "Rifle";
    // stock, muzzle, rear sight (carry handle), front sight tip
    obj.positions = {{0, -0.2f, 0},    {0, 0.8f, 0.1f},      {0, 0.3f, 0.18f},
                     {0, 0.7f, 0.16f}, {0.02f, 0.5f, 0.05f}, {-0.02f, 0.5f, 0.05f}};
    Mesh mesh;
    mesh.faces.push_back({{0, 1, 2}, {0, 1, 2}});
    mesh.faces.push_back({{1, 4, 5}, {0, 1, 2}}); // barrel seen from behind
    mesh.normals = {{1, 0, 0}, {1, 0, 0}, {1, 0, 0}};
    mesh.uvs = {{0, 0}, {1, 0}, {0, 1}};
    obj.meshes.push_back(mesh);
    m.objects.push_back(obj);
    AttachPoint muzzle;
    muzzle.name = "MuzzleFlashPoint";
    muzzle.position = {0, 0.8f, 0.1f};
    AttachPoint eject;
    eject.name = "BrassEjectionPoint";
    eject.position = {0.01f, 0.2f, 0.1f};
    m.points = {muzzle, eject};
    return m;
}

const MLOD::WriterSelection* FindSelection(const MLOD::WriterLod& lod, const char* name)
{
    for (const auto& sel : lod.selections)
    {
        if (sel.name == name)
        {
            return &sel;
        }
    }
    return nullptr;
}

// Position of a one-point memory selection.
MLOD::WriterLod::Point NamedPoint(const MLOD::WriterLod& lod, const char* name)
{
    const MLOD::WriterSelection* sel = FindSelection(lod, name);
    REQUIRE(sel);
    for (size_t i = 0; i < sel->pointWeights.size(); i++)
    {
        if (sel->pointWeights[i] > 0)
        {
            return lod.points[i];
        }
    }
    FAIL("selection has no point");
    return {};
}
} // namespace

TEST_CASE("Ghost Recon weapons are laid out for the engine's weapon proxies", "[ghostrecon][weapon]")
{
    Model rifle = TestRifle();
    std::vector<MLOD::WriterLod> lods = ToWeaponLods(rifle, {});
    const MLOD::WriterLod* visual = FindLod(lods, 1);
    REQUIRE(visual);
    REQUIRE(visual->points.size() == 6);
    // barrel along file -X, top along +Y, grip at the origin
    CHECK(visual->points[1].x == Approx(-0.8f));
    CHECK(visual->points[1].y == Approx(0.1f));
    CHECK(visual->points[1].z == Approx(0));

    const MLOD::WriterLod* memory = FindLod(lods, MLOD::LodMemory);
    REQUIRE(memory);
    auto muzzle = NamedPoint(*memory, "usti hlavne");
    auto bore = NamedPoint(*memory, "konec hlavne");
    CHECK(muzzle.x == Approx(-0.8f));
    CHECK(bore.x > muzzle.x); // behind the muzzle on the bore line
    CHECK(bore.y == Approx(muzzle.y));
    CHECK(FindSelection(*memory, "nabojnicestart"));
    CHECK(FindSelection(*memory, "nabojniceend"));
    auto eye = NamedPoint(*memory, "pilot");
    CHECK(eye.x > 0);              // behind the grip
    CHECK(eye.y == Approx(0.16f)); // level with the front sight
    CHECK(FindSelection(*memory, "MuzzleFlashPoint"));

    std::vector<uint8_t> bytes = MLOD::WriteMlod(lods);
    auto model =
        MLODLoader::loadFromBuffer(reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), "w");
    CHECK(model.lodLevels.size() == lods.size());
}

TEST_CASE("The weapon not in use is slung on the back", "[ghostrecon][rtm]")
{
    Model m = GhostReconSkeleton();
    GhostRecon::Animation anim;
    size_t hand = 0;
    for (size_t b = 0; b < m.bones.size(); b++)
    {
        hand = m.bones[b].name == "RHand" ? b : hand;
    }
    auto same = [](const Affine& a, const Affine& b)
    {
        for (int i = 0; i < 12; i++)
        {
            if (std::fabs(a.m[i] - b.m[i]) > 1e-5f)
            {
                return false;
            }
        }
        return true;
    };

    // Rifle states: the rifle (zbran) follows the hand, the launcher (roura) does not.
    RtmAnimation rifle = ToRtm(m, anim, CharacterScale, false);
    const auto& r = rifle.phases[0].matrices;
    REQUIRE(rifle.bones[r.size() - 2] == WeaponBone);
    REQUIRE(rifle.bones[r.size() - 1] == LauncherBone);
    CHECK(same(r[r.size() - 2], r[hand]));
    CHECK_FALSE(same(r[r.size() - 1], r[hand]));

    // Launcher states: the other way round.
    WeaponPlacement launcher;
    launcher.rifleInHands = false;
    launcher.launcherInHands = true;
    RtmAnimation at = ToRtm(m, anim, CharacterScale, false, nullptr, launcher);
    const auto& a = at.phases[0].matrices;
    CHECK_FALSE(same(a[a.size() - 2], a[hand]));
    CHECK(same(a[a.size() - 1], a[hand]));
}

TEST_CASE("Sight pictures show the weapon from the aiming eye", "[ghostrecon][weapon]")
{
    Model rifle = TestRifle();
    SightPictureOptions options;
    options.width = options.height = 64;
    std::vector<uint8_t> rgba = RenderSightPicture(rifle, {}, options);
    REQUIRE(rgba.size() == 64u * 64u * 4u);
    auto alpha = [&](int x, int y) { return rgba[(static_cast<size_t>(y) * 64 + x) * 4 + 3]; };
    // the barrel runs from below the middle of the picture; the top is empty
    int bottom = 0;
    for (int y = 33; y < 64; y++)
    {
        bottom += alpha(32, y) > 0 || alpha(31, y) > 0;
    }
    CHECK(bottom > 0);
    for (int x = 0; x < 64; x++)
    {
        CHECK(alpha(x, 2) == 0);
    }
}

TEST_CASE("Drawn sight pictures put the front sight at the point of aim", "[ghostrecon][weapon]")
{
    IronSightOptions options;
    options.width = options.height = 256;
    options.tanHalfFov = 0.35f;
    auto alphaAt = [&](const std::vector<uint8_t>& rgba, int x, int y)
    { return rgba[(static_cast<size_t>(y) * options.width + x) * 4 + 3]; };
    const int c = options.width / 2;

    // M16: the post's tip in the middle, seen through the clear peep; the sky above it clear
    std::vector<uint8_t> m16 = DrawSightPicture(SightKind::M16, options);
    REQUIRE(m16.size() == 256u * 256u * 4u);
    CHECK(alphaAt(m16, c, c + 2) > 0);    // front post just under the point of aim
    CHECK(alphaAt(m16, c, c - 4) == 0);   // clear above it, inside the aperture
    CHECK(alphaAt(m16, c, 250) > 200);    // the carry handle at the bottom
    CHECK(alphaAt(m16, c, 2) == 0);       // open sky at the top

    // AK: the leaf's top edge level with the post, the notch open over it
    std::vector<uint8_t> ak = DrawSightPicture(SightKind::AK, options);
    CHECK(alphaAt(ak, c + 6, c + 2) > 200);  // leaf beside the notch
    CHECK(alphaAt(ak, c, c - 3) == 0);       // above the leaf
    CHECK(alphaAt(ak, c, c + 2) > 0);        // the post in the notch

    // A magnified scope: its round field clear, in a dark eyepiece housing that
    // fades out into the view around it
    options.aspect = 4.0f / 3;
    options.tanHalfFov = 0.035f;
    std::vector<uint8_t> fagot = DrawSightPicture(SightKind::Fagot, options);
    CHECK(alphaAt(fagot, c, c + 118) == 255); // the housing below the field
    CHECK(alphaAt(fagot, 2, 2) < 64);         // past it, the view around
    CHECK(alphaAt(fagot, c + 40, c + 40) == 0);
    CHECK(alphaAt(fagot, c, c + 40) > 0); // the vertical line of the guidance cross
}

TEST_CASE("Scopes' mil marks are where they say", "[ghostrecon][weapon]")
{
    IronSightOptions options;
    options.width = options.height = 1024;
    options.aspect = 4.0f / 3;
    options.marks = {{1100, 3.2f, 0}, {1200, 6.8f, 0}, {1300, 10.8f, 0}};
    std::vector<uint8_t> picture;
    // (mrad right and up of the aim; the view's half width `tanHalfFov`, its height 3/4 of that)
    const auto inkNear = [&](float x, float y, int px)
    {
        int most = 0;
        const int cx = static_cast<int>(std::lround(512 + x / 1000 / options.tanHalfFov * 512));
        const int cy = static_cast<int>(std::lround(512 - y / 1000 / options.tanHalfFov * 512 * options.aspect));
        for (int dy = -px; dy <= px; dy++)
        {
            for (int dx = -px; dx <= px; dx++)
            {
                most = std::max<int>(most, picture[(static_cast<size_t>(cy + dy) * 1024 + cx + dx) * 4 + 3]);
            }
        }
        return most;
    };
    options.tanHalfFov = 0.0875f; // the PSO-1's
    picture = DrawSightPicture(SightKind::PSO1, options);
    for (const float mil : {-10.0f, -7.0f, -3.0f, 4.0f, 10.0f})
    {
        CHECK(inkNear(mil, -0.8f, 1) > 100);
        CHECK(inkNear(mil + 0.5f, -0.8f, 1) < 60); // (between two of them)
    }
    CHECK(inkNear(0, -3.2f, 2) > 100);
    CHECK(inkNear(0, -10.8f, 2) > 100);
    options.tanHalfFov = 0.035f; // a 10x's, a dot every mil
    picture = DrawSightPicture(SightKind::MilDot, options);
    for (const float mil : {1.0f, 2.0f, 3.0f, 4.0f})
    {
        CHECK(inkNear(mil, 0.09f, 0) > 60);
        CHECK(inkNear(mil + 0.5f, 0.2f, 0) < 30);
    }
}

TEST_CASE("Re-camouflage repaints only the uniform and keeps its shading", "[ghostrecon][camo]")
{
    const int w = 32, h = 32;
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
    std::vector<UniformPart> mask(static_cast<size_t>(w) * h, UniformPart::Other);
    for (int y = 0; y < h; y++)
    {
        for (int x = 0; x < w; x++)
        {
            const size_t i = static_cast<size_t>(y) * w + x;
            const uint8_t shade = static_cast<uint8_t>(x < w / 2 ? 60 : 160); // a fold: dark left, light right
            rgba[i * 4 + 0] = shade;
            rgba[i * 4 + 1] = shade;
            rgba[i * 4 + 2] = shade;
            rgba[i * 4 + 3] = 200;
            mask[i] = y < 8 ? UniformPart::Other : (y < 20 ? UniformPart::Jacket : UniformPart::Trousers);
        }
    }
    const std::vector<uint8_t> original = rgba;
    Recamouflage(rgba, w, h, mask, CamoPattern::Alpenflage, CamoPattern::Flecktarn, 7);

    auto luminance = [&](int x, int y)
    {
        const uint8_t* p = &rgba[(static_cast<size_t>(y) * w + x) * 4];
        return 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2];
    };
    bool repainted = false;
    for (int y = 0; y < h; y++)
    {
        for (int x = 0; x < w; x++)
        {
            const size_t i = (static_cast<size_t>(y) * w + x) * 4;
            CHECK(rgba[i + 3] == 200); // alpha untouched
            if (y < 8)
            {
                CHECK(std::equal(&rgba[i], &rgba[i + 4], &original[i])); // gear keeps its colours
            }
            else if (rgba[i] != rgba[i + 1] || rgba[i + 1] != rgba[i + 2])
            {
                repainted = true; // grey fabric now has colour
            }
        }
    }
    CHECK(repainted);
    // Folds survive: the dark half of the jacket stays darker than the light half.
    float dark = 0, light = 0;
    for (int y = 8; y < 20; y++)
    {
        for (int x = 0; x < w / 2; x++)
        {
            dark += luminance(x, y);
            light += luminance(x + w / 2, y);
        }
    }
    CHECK(dark < light);
}

TEST_CASE("Camouflage patterns are deterministic and distinct", "[ghostrecon][camo]")
{
    uint8_t a[3], b[3];
    int differ = 0;
    for (int i = 0; i < 64; i++)
    {
        CamoColor(CamoPattern::Alpenflage, i * 5, i * 3, 1, a);
        CamoColor(CamoPattern::Alpenflage, i * 5, i * 3, 1, b);
        CHECK(std::equal(a, a + 3, b));
        CamoColor(CamoPattern::Flecktarn, i * 5, i * 3, 1, b);
        differ += !std::equal(a, a + 3, b);
    }
    CHECK(differ > 32);
}

TEST_CASE("Splitting normals at sharp edges flattens a smooth-shaded box and keeps a tube round", "[ghostrecon][weapon]")
{
    const auto build = [](int sides, float smooth)
    {
        // a prism along z, its side faces smooth-shaded around, the ends blended in
        GeometryObject o;
        o.name = "Prism";
        o.meshes.resize(1);
        Mesh& m = o.meshes[0];
        for (int z = 0; z < 2; z++)
        {
            for (int i = 0; i < sides; i++)
            {
                const float a = 6.2831853f * i / sides;
                const float c = std::cos(a), s = std::sin(a), n = std::sqrt(1 + smooth * smooth);
                o.positions.push_back({c, s, 4.0f * z});
                m.normals.push_back({c / n, s / n, (z ? smooth : -smooth) / n});
                m.uvs.push_back({a, static_cast<float>(z)});
            }
        }
        const auto face = [&](int a, int b, int c)
        {
            Mesh::Face f;
            int k = 0;
            for (int p : {a, b, c})
            {
                f.position[k] = f.corner[k] = static_cast<uint16_t>(p);
                k++;
            }
            m.faces.push_back(f);
        };
        for (int i = 0; i < sides; i++)
        {
            const int j = (i + 1) % sides;
            face(i, j, sides + j);
            face(i, sides + j, sides + i);
        }
        for (int i = 1; i + 1 < sides; i++)
        {
            face(0, i + 1, i);
            face(sides, sides + i, sides + i + 1);
        }
        return o;
    };
    GeometryObject box = build(4, 2.0f);
    CHECK(MisshadedShare({&box}) > 0.15f);
    SplitNormalsAtEdges(box, 37);
    CHECK(MisshadedShare({&box}) == 0.0f);
    const Mesh& flat = box.meshes[0];
    REQUIRE(flat.normals.size() == flat.faces.size() * 3);
    for (const Mesh::Face& f : flat.faces)
    {
        for (int k = 1; k < 3; k++) // every side flat: its corners' normals the same
        {
            CHECK(flat.normals[f.corner[k]].x == Approx(flat.normals[f.corner[0]].x).margin(1e-4));
            CHECK(flat.normals[f.corner[k]].y == Approx(flat.normals[f.corner[0]].y).margin(1e-4));
        }
        for (int k = 0; k < 3; k++) // its UVs still its own
        {
            CHECK(flat.uvs[f.corner[k]].y == Approx(box.positions[f.position[k]].z / 4));
        }
    }
    GeometryObject tube = build(16, 2.0f); // (22.5 degrees from side to side)
    SplitNormalsAtEdges(tube, 37);
    const Mesh& round = tube.meshes[0];
    for (size_t i = 0; i < 32; i++) // the sides: straight out from the axis
    {
        const Mesh::Face& f = round.faces[i];
        for (int k = 0; k < 3; k++)
        {
            const Vec3& n = round.normals[f.corner[k]];
            const Vec3& p = tube.positions[f.position[k]];
            CHECK(n.x * p.x + n.y * p.y > 0.99f);
        }
    }
    CHECK(round.normals[round.faces[33].corner[0]].z == Approx(1)); // an end: flat
}

TEST_CASE("A POB's parts are placed by all the nodes above them", "[ghostrecon][pob]")
{
    Bytes b;
    auto section = [&](uint32_t size, uint32_t id, const char* name)
    {
        b.U32(size);
        b.U32(id);
        b.Str("Version");
        b.U32(1);
        b.Str(name);
    };
    // a node: turned a quarter about Z (its X axis along Y), moved
    auto node = [&](float x, float y, float z, uint32_t children)
    {
        section(100, 0, "node");
        b.Str("");
        for (const float f : {0.f, 1.f, 0.f, -1.f, 0.f, 0.f, 0.f, 0.f, 1.f, x, y, z})
        {
            b.F32(f);
        }
        b.U32(children);
    };
    b.U32(0xdeadbeef); // (what comes before the list)
    section(0, 0, "objects");
    b.U32(1);
    section(0, 0, "root");
    node(10, 0, 0, 1);
    node(5, 0, 2, 1);
    section(1, 0, "turret");
    b.data.push_back(0);

    const std::vector<Placement> placed = ReadPobPlacements(b.data, 4);
    REQUIRE(placed.size() == 1);
    CHECK(placed[0].name == "turret");
    // the inner node 5 along the outer's X, which is the model's Y
    CHECK(placed[0].position.x == Approx(10).margin(1e-5));
    CHECK(placed[0].position.y == Approx(5).margin(1e-5));
    CHECK(placed[0].position.z == Approx(2).margin(1e-5));
    // two quarter turns: X the other way
    CHECK(placed[0].axisX.x == Approx(-1).margin(1e-5));

    std::vector<uint8_t> cut(b.data.begin(), b.data.end() - 10);
    CHECK_THROWS(ReadPobPlacements(cut, 4));
}
