#pragma once

// Converts parsed Ghost Recon models to engine (MLOD) LODs.
//
// Ghost Recon is authored in 3ds Max: right-handed, Z up; characters face -Y;
// weapons and props in metres, characters in centimetres. The engine is
// left-handed, Y up, in metres; soldier models face -Z in their files like the
// stock ones (soldier classes are reversed: the game turns them and their
// animations round). Engine (x, y, z) = (x, z, y) of Ghost Recon: Y and Z
// swapped, which flips handedness; Ghost Recon's winding is kept, which is the
// right way round for the engine.

#include <Poseidon/Asset/Formats/GhostRecon/GhostReconFormats.hpp>
#include <Poseidon/Asset/Formats/P3D/MLODWriter.hpp>

#include <functional>
#include <string>

namespace Poseidon::Asset::Formats::GhostRecon
{
// Centimetre-scale Ghost Recon characters.
constexpr float CharacterScale = 0.01f;

// How a converted weapon model is laid out (weapon frame: barrel along -X, up +Y).
// Soldiers hold any weapon of a kind by one proxy, so Ghost Recon weapons are
// laid out like the stock weapons of their kind, which then sit in Ghost Recon
// soldiers' hands as the Ghost Recon ones do.
enum class WeaponLayout
{
    Grip,     // Ghost Recon's own: the grip at the origin
    Pistol,   // stock pistols (the Resistance expansion's): the grip StockPistolGrip from the origin
    Rifle,    // stock rifles and machine guns: the grip StockRifleGrip from the origin
    Launcher, // stock launchers: the tube along Z, forward -Z, the grip StockLauncherGrip from the origin
};
// Where the stock weapons' grips are in their models (metres), measured against
// Ghost Recon's from the models' magazines, bores and tubes.
constexpr float StockRifleGrip[3] = {0.25f, -0.03f, 0};
constexpr float StockLauncherGrip[3] = {0, -0.10f, -0.18f};
// The stock pistols' models are centred on the gun: the grip is behind and
// below the middle.
constexpr float StockPistolGrip[3] = {0.06f, -0.04f, 0};
// Pistols sit this much further forward in the hand than that grip (metres):
// there the guns sat back out of the soldiers' fists.
constexpr float PistolHoldForward = 0.03f;

struct ConvertOptions
{
    float scale = 1;
    // Weapon models (ToWeaponLods) only.
    WeaponLayout layout = WeaponLayout::Grip;
    // Weapon frame instead of the engine's model frame: a Ghost Recon weapon
    // (grip at the origin, barrel along +Y, up +Z) is laid out the way the
    // engine's weapon proxies expect Cold War Assault weapons: barrel along
    // the file's -X, up +Y, grip at the origin. File (x, y, z) = (-y, z, x) of
    // Ghost Recon, which, like the engine frame, flips handedness.
    bool weaponFrame = false;
    // Engine texture path for a Ghost Recon texture file name (e.g. "m60.rsb"
    // -> "gr\\m60.paa"). Must fit 31 characters.
    std::function<std::string(const std::string&)> texturePath;
    // Per texture (by index): whether it has see-through texels; their faces are
    // drawn after the solid ones.
    std::vector<bool> textureHasAlpha;
    // Each object's points and faces also a named selection after it (lower
    // case): a weapon's attachments, which its classes hide (hiddenSelections).
    bool objectSelections = false;
    // Weapon models: the muzzle, case ejection and eye taken from this model
    // (the bare weapon) instead of the one converted, whose attachments (a
    // suppressor, an optic) would move them.
    const Model* pointsFrom = nullptr;
    // Soldiers (ToSoldierLods): Ghost Recon's pose looking through binoculars,
    // which places the binoculars' proxy on the left hand (none: no proxy).
    const Animation* binocularPose = nullptr;
};

Vec3 ToEngine(const Vec3& v, float scale);

// The visual LOD: all objects merged, one face per triangle, textured. For a
// CHR model each bone becomes a named selection carrying its skin weights.
MLOD::WriterLod ToVisualLod(const Model& model, const ConvertOptions& options);

// The memory LOD: one named point per QOB attachment point (empty when none).
MLOD::WriterLod ToMemoryLod(const Model& model, const ConvertOptions& options);

// Ghost Recon point or direction to the file frame `options` asks for.
Vec3 ToFile(const Vec3& v, const ConvertOptions& options, float scale);

// Where a QOB weapon's muzzle, case ejection and aiming eye are, in Ghost Recon
// space (grip at the origin, barrel +Y, top +Z). The eye sits on the sight
// line (level with the front sight: the highest point in the bore's vertical
// plane on the front part of the weapon), 15 cm behind the grip (50 cm for a
// pistol, held at arm's length). The cases fly out towards `ejectEnd` (a
// "BrassEjectionEnd" point; else to the right and a little up).
struct WeaponPoints
{
    Vec3 muzzle, eject, eye;
    Vec3 ejectEnd;
};
WeaponPoints EstimateWeaponPoints(const Model& weapon, float scale = 1);

// A hand-held weapon for the soldier's weapon proxies, from a QOB weapon: the
// visual LOD in the weapon frame and a memory LOD with the points the engine
// reads by name: "usti hlavne" / "konec hlavne" (muzzle and a point behind it
// on the bore line), "nabojnicestart" / "nabojniceend" (case ejection and its
// direction) and "pilot" (the eye for aiming, estimated on the sight line
// behind the receiver), plus Ghost Recon's own attachment points.
std::vector<MLOD::WriterLod> ToWeaponLods(const Model& weapon, ConvertOptions options);

// How much of these objects' surface is shaded as if it faced elsewhere: the
// share (0..1, by area) whose corner normals lie more than 60 degrees off their
// face. A low-poly model smooth-shaded all over (a box's sides rounded into each
// other) has a lot of it and looks dull and blotched; a well-shaded one a few %.
float MisshadedShare(const std::vector<const GeometryObject*>& objects);

// Shades an object again, its edges sharper than `degrees` kept sharp: each
// corner's normal is the mean (by area and angle) of the faces around its point
// reached without crossing such an edge. Positions, faces and UVs stay as they are.
void SplitNormalsAtEdges(GeometryObject& object, float degrees);

// 3x4 affine transform: columns aside (x), up (y), dir (z), then position.
struct Affine
{
    float m[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
};

// World-space (model) transform of every bone of `model` in its bind pose,
// in Ghost Recon space.
std::vector<Affine> BindPose(const Model& model);

// World-space (model) transform of every bone at one frame of an animation,
// in Ghost Recon space.
std::vector<Affine> AnimatedPose(const Model& model, const Animation& anim, uint32_t tick);

// A world-space direction expressed in a bone's own axes.
Vec3 ToBoneLocal(const Affine& bone, const Vec3& worldDirection);

// One RTM phase: normalised time (0..1) and per-bone skin matrices in engine
// space (bind-pose engine vertex -> animated engine vertex), in `bones` order.
struct RtmPhase
{
    float time = 0;
    std::vector<Affine> matrices;
};

struct RtmAnimation
{
    std::vector<std::string> bones;
    std::vector<RtmPhase> phases;
    // Root travel per cycle in metres, as the engine wants it (mirrored like the
    // bones it loads); 0 = the animation stays in place.
    float stepX = 0;
    float stepZ = 0;
};

// Bones the engine looks up by name get its names: Head -> hlava, Neck -> krk,
// RHand -> pruka, LHand -> lruka. Other Ghost Recon bones keep theirs.
std::string EngineBoneName(const std::string& grBone);

// Bones that weapon and launcher proxies hang off; RTMs give them the right
// hand's transform.
constexpr const char* WeaponBone = "zbran";
constexpr const char* LauncherBone = "roura";

// Spine from the middle up, neck, head and arms: the part a weapon-holding
// (equipment) animation drives on top of a movement animation.
bool IsUpperBody(const std::string& grBone);

// Converts a BMF animation for a character skeleton. Bones the animation does
// not key keep their bind pose. With `inPlace`, the root's horizontal travel
// over the cycle is reported as the RTM step, which the engine plays in place
// and turns into movement. With
// `upper`, upper-body bones come from that (equipment) animation instead,
// stretched over the same cycle: legs from one, weapon handling from the other.
// `weapons` says which of the rifle (zbran) and launcher (roura) bones follow
// the right hand; the other is slung across the back, riding on the upper spine.
struct WeaponPlacement
{
    bool rifleInHands = true;
    bool launcherInHands = false;
    bool rifleOnChest = false; // a rifle not in the hands hangs across the chest, not on the back
    // both arms swung forward about the shoulders by this much (radians), the
    // weapon in the hands with them: held low (relaxed, jogging), Ghost Recon's
    // rifle and hands sank into the bulkier kits' pouches
    float armsForward = 0;
    // stock animations (RetargetRtm): the rifle where the stock soldier's goes
    // (the stock weapon bone's motion), not in the right hand: across the lap
    // when sitting
    bool rifleAsStock = false;
    // stock animations (RetargetRtm): the forearms and hands given the quarter
    // twist the bind poses leave out (off: as before, for animations the user
    // has edited on that footing)
    bool forearmTwist = true;
};

// How far a converted soldier is raised (engine metres) so his boot soles are
// at the origin, as the stock soldiers' are: Ghost Recon characters have their
// origin at the hips, and Ghost Recon animates with the ground at 0. Soldier
// LODs and their animations are both made in the raised frame.
float SoldierLift(const Model& skeleton, float scale);

RtmAnimation ToRtm(const Model& skeleton, const Animation& anim, float scale, bool inPlace,
                   const Animation* upper = nullptr, WeaponPlacement weapons = {}, const Animation* upper2 = nullptr,
                   float upperMix = 0);

// A Cold War Assault soldier animation (RTM): skin matrices per stock bone
// (bricho, zebra, hrudnik, krk, hlava, [lp]biceps, [lp]loket, [lp]ruka,
// [lp]stehno, [lp]holen, [lp]chodidlo, [lp]prsty, ...), file space.
struct StockAnimation
{
    std::vector<std::string> bones;
    std::vector<RtmPhase> phases;
    float stepX = 0;
    float stepZ = 0;
};

// The stock soldier the stock animations were made for: the centre of each
// bone's vertices in its bind pose (as MLOD::OdolToMlod has it: the space the
// stock animations work in).
struct StockRig
{
    std::map<std::string, Vec3> bones;
    // the frame of its rifle proxy (proxy:ak_47_v58_proxy), if found
    bool hasRifleProxy = false;
    Affine rifleProxy;
};

// A proxy's frame from its triangle, as the engine reads one: the corner both
// shortest edges meet at is the origin, the shortest edge the forward axis (Z),
// the next the up axis (Y).
Affine ProxyFrame(const Vec3& a, const Vec3& b, const Vec3& c);

// A stock animation played by a Ghost Recon character (Ghost Recon has none for
// sitting in vehicles): each Ghost Recon bone turns as its stock counterpart
// does, after a turn that lays the bone along the stock one in the bind pose
// (Ghost Recon binds its arms straight out, the stock soldier along his
// sides), and the bones are chained down the Ghost Recon skeleton from the
// hips, which go where the stock hips take them, so the character keeps his
// own proportions. The weapon bones follow the right hand, or, by `weapons`,
// the weapons not in the hands are slung (on the spine, as ToRtm slings them).
RtmAnimation RetargetRtm(const Model& character, float scale, const StockAnimation& stock, const StockRig& rig,
                         WeaponPlacement weapons = {});

// A complete soldier model for the engine from a Ghost Recon character and its
// lower-detail versions (CHR, _a, _b): visual LODs with bone selections and
// weapon proxies on the right hand, a memory LOD (eyes, aiming axis, footprints,
// grenade and resupply points), collision and fire geometry built from boxes
// around the bones (with the engine's hit zones), hit points and land contact.
std::vector<MLOD::WriterLod> ToSoldierLods(const std::vector<const Model*>& visualLods, const ConvertOptions& options);

// Where a converted tree or bush must stand to replace a stock model: the stock
// model's height, base and centre (in its file, after its autocentring), and
// the named properties of its geometry LOD (dammage, map, ...).
struct FoliageFit
{
    float height = 0; // 0 = keep Ghost Recon's size, standing at the origin
    float baseY = 0;
    float centerX = 0, centerZ = 0;
    bool bush = false;
    std::vector<std::pair<std::string, std::string>> geometryProperties;
};

// A tree or bush from a level's foliage object (and its distant version, the
// level's "++1_" object): visual LODs (two-sided), fitted to it, with box
// geometry, view geometry and (trees) fire geometry: a trunk that stops
// vehicles and bullets and a crown that blocks the view.
std::vector<MLOD::WriterLod> ToFoliageLods(const Model& level, const GeometryObject& full,
                                           const GeometryObject* distant, const ConvertOptions& options,
                                           const FoliageFit& fit);

// Serialises an RTM_0101 file.
std::vector<uint8_t> WriteRtm(const RtmAnimation& rtm);
} // namespace Poseidon::Asset::Formats::GhostRecon
