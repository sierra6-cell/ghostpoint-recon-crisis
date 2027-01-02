#pragma once

#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <memory>
#include <Poseidon/World/Entities/Infantry/Casualty.hpp>
#include <Poseidon/World/Entities/Infantry/LegWounds.hpp>
#include <Poseidon/World/Entities/Weapons/BoltAction.hpp>
#include <Poseidon/World/Entities/Weapons/BurstFire.hpp>
#include <Poseidon/World/Entities/Weapons/HandlingMotion.hpp>
#include <Poseidon/World/Entities/Weapons/LauncherReload.hpp>
#include <Poseidon/World/Entities/Weapons/ReloadPace.hpp>
#include <Poseidon/World/Entities/Weapons/CookOff.hpp>
#include <Poseidon/World/Entities/Weapons/StoppageClear.hpp>
#include <Poseidon/Input/TapHold.hpp>
#include <Poseidon/World/Simulation/Animation/Animation.hpp>
#include <Poseidon/AI/AI.hpp>
#include <Poseidon/World/Entities/Infantry/Head.hpp>

#include <Poseidon/Core/DynEnum.hpp>

#include <Poseidon/World/Simulation/Animation/RtAnimation.hpp>
#include <Poseidon/World/Simulation/EnvTracker.hpp>
#include <Poseidon/World/Entities/Infantry/ManActs.hpp>
#include <Poseidon/World/Entities/Infantry/Wounds.hpp>
#include <Poseidon/World/Entities/Infantry/HitDecals.hpp>
#include <Poseidon/World/Entities/Weapons/WeaponHandling.hpp>
#include <Poseidon/World/Entities/Weapons/WeaponLowering.hpp>
#include <Poseidon/World/Entities/Weapons/PistolAim.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>

namespace Poseidon
{
DEFINE_ENUM_BEG(MoveId)
MoveIdNone = -1 DEFINE_ENUM_END(MoveId)

                 class MotionType;
class AIGroup;
namespace SoldierPicture
{
struct Mesh;
}

float SoldierStealthStanceExposure(AIGroup* group, bool holdingFire, int x, int z);

struct MotionPathItem
{
    MoveId id;
    Ref<ActionContextBase> context;

    MotionPathItem(MoveId i, ActionContextBase* c = nullptr)
    {
        id = i;
        context = c;
    }
};

class MotionPath : public AutoArray<MotionPathItem>
{
  public:
    MotionPath();
    ~MotionPath();
};

struct ActionMapName
{
    const ParamEntry* entry;
    const MotionType* motion;
};

class ActionMap : public RefCount
{
    MoveId _actions[ManActN];
    ActionMapName _name;

    // min is most combat, max is most safe
    int _upDegree;
    float _turnSpeed;
    float _limitFast;

  public:
    ActionMap(const ActionMapName& name);
    const ActionMapName& GetName() const { return _name; }
    MoveId GetAction(ManAction act) const { return _actions[act]; }
    int GetUpDegree() const { return _upDegree; }
    float GetTurnSpeed() const { return _turnSpeed; }
    float GetLimitFast() const { return _limitFast; }

    USE_FAST_ALLOCATOR
};

class ActionVehMap
{
    AutoArray<MoveId> _actionMoves;

  public:
    ActionVehMap();
    void Load(const MotionType* motion, const ParamEntry& map);
    int GetMaxAction() const { return _actionMoves.Size(); }
    MoveId GetAction(ManVehAction act) const { return _actionMoves[act]; }
};

template <>
struct BankTraits<ActionMap>
{
    typedef const ActionMapName& NameType;
    static int CompareNames(NameType n1, NameType n2)
    {
        if (n1.entry != n2.entry)
            return 1;
        if (n1.motion != n2.motion)
            return 1;
        return 0;
    }
    typedef RefArray<ActionMap> ContainerType;
};

typedef Foundation::MemAllocSA BlendAnimSelectionsStorage;

class BlendAnimSelections : public StaticArrayAuto<BlendAnimInfo>
{
  public:
    BlendAnimSelections();
    void Load(Skeleton* skelet, const ParamEntry& cfg);
    void AddOther(const BlendAnimSelections& src, float factor);
};

struct BlendAnimTypeName
{
    const MotionType* motion;
    const ParamEntry* cfg;
};

class BlendAnimType : public RemoveLinks, public BlendAnimSelections
{
    BlendAnimTypeName _name;

  public:
    BlendAnimType(const BlendAnimTypeName& name);
    const BlendAnimTypeName& GetName() { return _name; }
};

template <>
struct BankTraits<BlendAnimType>
{
    typedef const BlendAnimTypeName& NameType;
    static int CompareNames(BlendAnimTypeName n1, BlendAnimTypeName n2)
    {
        return n1.motion != n2.motion || n1.cfg != n2.cfg;
    }
    typedef LinkArray<BlendAnimType> ContainerType;
};

typedef BankArray<BlendAnimType> BlendAnimTypes;
extern BlendAnimTypes GBlendAnimTypes;

struct MoveVariant
{
    MoveId _move;
    float _probab;
};

class MoveInfo
{
    Ref<AnimationRT> _move;
    Ref<ActionMap> _actions;
    MotionType* _motion;
    bool _disableWeapons;
    bool _enableOptics;
    bool _disableWeaponsLong;
    bool _showWeaponAim;
    bool _onLandBeg, _onLandEnd; // copy surface direction
    bool _enableMissile;
    bool _enableBinocular;
    bool _enableFistStroke;
    bool _enableGunStroke;
    bool _showItemInHand;
    bool _showItemInRightHand;
    bool _showHandGun;
    bool _terminal;
    bool _onLadder;

    float _speed;
    float _duty;
    float _relSpeedMin, _relSpeedMax;
    float _interpolSpeed;
    float _visibleSize;
    float _aimPrecision;

    bool _soundEnabled;
    bool _interpolRestart;

    RStringB _soundOverride;        // default - no override
    float _soundEdge1, _soundEdge2; // in what relative positions sound should start

    Ref<BlendAnimType> _aiming;
    Ref<BlendAnimType> _legs;
    Ref<BlendAnimType> _head;
    float _limitGunMovement;

    AutoArray<MoveVariant> _variantsPlayer; // random variants
    AutoArray<MoveVariant> _variantsAI;
    MoveId _equivalentTo;
    float _variantAfterMin; // how long should we wait before playing variant
    float _variantAfterMid;
    float _variantAfterMax;

  public:
    MoveInfo(MotionType* motion, const ParamEntry& entry);

    __forceinline operator AnimationRT*() const { return _move; }
    __forceinline AnimationRT* operator->() const { return _move; }
    __forceinline ActionMap* GetActionMap() const { return _actions; }
    __forceinline bool WeaponsDisabled() const { return _disableWeapons; }
    __forceinline bool EnableOptics() const { return _enableOptics; }
    __forceinline bool DisableWeaponsLong() const { return _disableWeaponsLong; }
    __forceinline bool ShowWeaponAim() const { return _showWeaponAim; }
    __forceinline bool MissileEnabled() const { return _enableMissile; }
    __forceinline bool EnableBinocular() const { return _enableBinocular; }
    __forceinline bool EnableGunStroke() const { return _enableGunStroke; }
    __forceinline bool EnableFistStroke() const { return _enableFistStroke; }
    __forceinline bool ShowItemInHand() const { return _showItemInHand; }
    __forceinline bool ShowItemInRightHand() const { return _showItemInRightHand; }
    __forceinline bool ShowHandGun() const { return _showHandGun; }

    __forceinline bool GetTerminal() const { return _terminal; }

    __forceinline bool OnLadder() const { return _onLadder; }

    __forceinline bool OnLandBeg() const { return _onLandBeg; }
    __forceinline bool OnLandEnd() const { return _onLandEnd; }
    float OnLand(float time) const { return _onLandBeg * (1 - time) + _onLandEnd * time; }
    __forceinline float GetSpeed() const { return _speed; }
    __forceinline float GetDuty() const { return _duty; }
    __forceinline float GetRelSpeedMin() const { return _relSpeedMin; }
    __forceinline float GetRelSpeedMax() const { return _relSpeedMax; }
    __forceinline bool GetSoundEnabled() const { return _soundEnabled; }

    __forceinline float GetSoundEdge1() const { return _soundEdge1; }
    __forceinline float GetSoundEdge2() const { return _soundEdge2; }
    __forceinline const RStringB& GetSoundOverride() const { return _soundOverride; }

    const BlendAnimSelections& GetAiming() const { return *_aiming; }
    const BlendAnimSelections& GetLegs() const { return *_legs; }
    const BlendAnimSelections& GetHead() const { return *_head; }

    __forceinline float GetInterpolSpeed() const { return _interpolSpeed; }
    __forceinline bool GetInterpolRestart() const { return _interpolRestart; }
    __forceinline float GetLimitGunMovement() const { return _limitGunMovement; }

    __forceinline float GetVisibleSize() const { return _visibleSize; }
    __forceinline float GetAimPrecision() const { return _aimPrecision; }

    const AutoArray<MoveVariant> GetVariantsPlayer() const { return _variantsPlayer; }
    const AutoArray<MoveVariant> GetVariantsAI() const { return _variantsAI; }

    MoveId RandomVariant(const AutoArray<MoveVariant>& vars, float rnd) const;
    MoveId RandomVariantPlayer() const;
    MoveId RandomVariantAI() const;
    void LoadVariants(AutoArray<MoveVariant>& vars, AutoArray<MoveVariant>* defaultVars, const ParamEntry& cfg) const;

    MoveId GetEquivalentTo() const { return _equivalentTo; }

    float GetVariantAfter() const;
};

enum MotionEdgeType
{
    MEdgeNone,
    MEdgeSimple,
    MEdgeInterpol
};

struct MotionEdge
{
    short target;
    char cost; // <0 means infinity
    SizedEnum<MotionEdgeType, char> type;

    MotionEdge() { target = -1, cost = -1, type = MEdgeNone; }
    MotionEdge(int t, int c, MotionEdgeType p) { target = t, cost = c, type = p; }
    float GetCost() const { return cost * (1.0f / 50); }
};

typedef AutoArray<MotionEdge> MotionEdges;

class MotionType
{
    DynEnum _moveIds;
    BankArray<ActionMap> _actionMaps;
    BankArray<BlendAnimType> _blendAnimTypes;

    // SRef<MotionMatrix> _motionMatrix;
    AutoArray<MotionEdges> _vertex;
    Ref<Skeleton> _skeleton;

    ActionVehMap _actionVehMap;

    //
    Ref<ActionMap> _noActions; // always have some actions ready

    const ParamEntry* _entry;

  public:
    MotionType();
    ~MotionType();
    const RStringB& GetEntryName() const { return _entry->GetName(); }

    void Load(const ParamEntry& entry);
    void Unload();
    const ParamEntry& GetEntry() const { return *_entry; }

    const Foundation::EnumName* GetMoveIdNames() const { return _moveIds.GetEnumNames(); }
    RStringB GetMoveName(MoveId id) const;
    MoveId GetMoveId(RStringB name) const;
    int MoveIdN() const { return _moveIds.FirstInvalidValue(); }

    MoveId GetDefaultMove(int upDegree) const;
    MoveId GetMove(int upDegree, ManAction action) const;

    void InitNoActions(const ParamEntry* cfg);

    const ActionVehMap& GetActionVehMap() const { return _actionVehMap; }
    ActionMap* NewActionMap(const ParamEntry* cfg);
    BlendAnimType* NewBlendAnimType(const ParamEntry& cfg);
    Skeleton* GetSkeleton() const { return _skeleton; }
    void AssignSkeleton(RStringB name);

    ActionMap* GetNoActions() const { return _noActions; }

    int EdgeCost(MoveId a, MoveId b) const;
    const MotionEdge& Edge(MoveId a, MoveId b) const;
    void AddEdge(MoveId a, MoveId b, MotionEdgeType type, float cost);
    void DeleteEdge(MoveId a, MoveId b);

    bool FindPath(MotionPath& path, MoveId from, MotionPathItem to) const;
};

struct MovesTypeName
{
    LODShapeWithShadow* shape;
    MotionType* motionType;
};

// Upper-body animation layered over whatever the legs are doing (config class
// Gestures, one entry per ManAction name). The masked bones follow the gesture,
// re-based on the attach bone so the upper body stays on the moving hips.
struct GestureInfo
{
    Ref<AnimationRT> anim[3]; // upright, crouched, prone (WeaponHandling::Stance order)
    float speed = 1;          // cycles per second
    float blendIn = 0.15f;    // seconds
    float blendOut = 0.2f;    // seconds
    Ref<BlendAnimType> mask;  // bones the gesture drives, with weights
    int attach = -1;          // bone the gesture is re-based on
    // (made of moves: ExtraGesture) each stance's own speed (0: `speed`) and move,
    // whether it takes a weapon out or puts one away, and the one played after it
    float stanceSpeed[3] = {0, 0, 0};
    MoveId move[3] = {MoveIdNone, MoveIdNone, MoveIdNone};
    bool switching = false;
    int next = -1;

    float Speed(int stance) const { return stanceSpeed[stance] > 0 ? stanceSpeed[stance] : speed; }
    bool IsValid() const { return anim[0] != nullptr && mask != nullptr && attach >= 0; }
    // Layer weight now: fades in and out.
    // (`elapsed`: seconds since it, or the gesture before it, began)
    // (`left`: seconds until it ends)
    float Weight(float left, float elapsed) const;
};

// Gestures that are no ManAction's, after those in MovesType's list: made at
// load from the moves' own full-body animations (their upper body, over legs
// that go on walking), for moves that have a ReloadMagazine gesture.
enum ExtraGesture
{
    GestureHandGunReload = ManActN, // the pistol's reload
    GestureMagFlip,                 // a double magazine turned over: the left arm alone (LeftArmFlip)
    GestureClearStoppage,           // a stoppage cleared: canted, the handle pulled (PoseClearing)
    GestureRifleAway,               // rifle put away, then the pistol drawn
    GestureHandGunDraw,
    GestureHandGunAway, // the pistol put away, then the rifle drawn
    GestureRifleDraw,
    GestureLauncherDraw,
    GestureLauncherAway,
    GestureBinocDraw,
    GestureBinocAway,
    GestureCount
};

// A double magazine's turning over, as parts of its gesture: the left hand on
// the magazines; they are down, out of the well; moved over, the other one
// under it; up in place; and the hand back on the rifle at the end.
namespace MagFlip
{
constexpr float Reach = 0.22f, Down = 0.42f, Swap = 0.58f, In = 0.76f;
constexpr float Drop = 0.12f; // metres down, clear of the well
constexpr float Home = 0.95f; // his hand back on the rifle
// A pair taped one up, one down (the AK's) turned right over instead, held by
// its middle: further down for it, turning from `TurnFrom`, over at `TurnSwap`
// (the hand rolls `Roll` radians with it and back, taking it again)
constexpr float TurnFrom = 0.35f, TurnSwap = 0.64f, TurnIn = 0.80f, TurnDrop = 0.13f, Roll = 1.2f;
inline float SwapAt(bool turns)
{
    return turns ? TurnSwap : Swap;
}
} // namespace MagFlip

// The magazine in his left hand in the rifles' reload (the owner 12-12): when, of the
// animation, he has hold of the old one, has put it away, has the new one out
// and has it in the well. Read off the animations, standing, kneeling, prone.
namespace MagReload
{
struct Times
{
    float grab, away, out, in;
    float back; // (the hand on the rifle again: what the right one does waits for it; the owner 12-13)
};
constexpr Times Of[3] = {
    {0.24f, 0.40f, 0.45f, 0.61f, 0.73f}, {0.24f, 0.37f, 0.42f, 0.60f, 0.91f}, {0.105f, 0.25f, 0.29f, 0.485f, 0.94f}};
// the hand led onto the magazine over `Lead` and let go over `Let`; the
// magazine straight out of the well (and in) over `Straight`, `Drop` metres
constexpr float Lead = 0.07f, Let = 0.08f, Straight = 0.04f, Drop = 0.09f;
// one in the pistol grip (the Uzi's): down the length of it before it is clear
constexpr float GripStraight = 0.07f, GripDrop = 0.16f;
} // namespace MagReload

// And a pistol's, read off its animations: the old magazine out, the new one in,
// the slide let go, his hand round the grip again.
namespace PistolReload
{
struct Times
{
    float out, in, slide, back;
};
constexpr Times Of[3] = {{0.12f, 0.66f, 0.72f, 0.80f}, {0.16f, 0.55f, 0.66f, 0.76f}, {0.18f, 0.60f, 0.72f, 0.82f}};
} // namespace PistolReload

// The left arm's bones and joints (the model as made), and how the hand is
// turned as it puts a magazine in, on the gun's bone: for the double magazine's
// flip.
// (The right arm's as well, for the bolt handle: no `hold`.)
struct LeftArmRig
{
    bool solved = false, valid = false;
    int bicep = -1, forearm = -1, hand = -1, gun = -1;
    Vector3 shoulder, elbow, wrist;
    Matrix4 hold;
    Matrix4 rest; // (and as it holds the front of the rifle, aiming)
};

// A leg the same way (its `bicep` the thigh, `forearm` the calf, `hand` the foot),
// and the ball of the foot, where the toes bend
struct LegRig : LeftArmRig
{
    int toe = -1;
    Vector3 ball;
};

class MovesType : public RefCountWithLinks
{
    MovesTypeName _name;

    AutoArray<MoveInfo> _moves;
    AutoArray<GestureInfo> _gestures; // indexed by ManAction, then ExtraGesture
    mutable LeftArmRig _leftArm, _rightArm;
    mutable LegRig _leftLeg, _rightLeg;
    Ref<WeightInfo> _weights;

  public:
    MovesType(const MovesTypeName& name);
    ~MovesType() override;
    const MovesTypeName& GetName() const { return _name; }
    LODShapeWithShadow* GetShape() const { return _name.shape; }

    Skeleton* GetSkeleton() const { return _name.motionType->GetSkeleton(); }

    WeightInfo& GetWeights() const { return *_weights; }
    AnimationRT* GetAnimation(MoveId move) const;
    ActionMap* GetActionMap(MoveId move) const;
    const MoveInfo* GetMoveInfo(MoveId move) const;
    // Upper-body gesture for an action, or nullptr when the action plays a full-body move.
    // (or an ExtraGesture)
    const GestureInfo* GetGesture(int action) const;
    const LeftArmRig& GetLeftArm() const { return SolveArm(_leftArm, "LBicep", "LForearm", "lruka"); }
    const LeftArmRig& GetRightArm() const { return SolveArm(_rightArm, "RBicep", "RForearm", "pruka"); }
    const LegRig& GetLeg(bool right) const;
    const LeftArmRig& SolveArm(LeftArmRig& arm, const char* bicep, const char* forearm, const char* hand) const;
    void LoadMoveGestures();

    const ActionVehMap& GetActionVehMap() const { return _name.motionType->GetActionVehMap(); }

    MoveId GetEquivalent(MoveId move) const;
};

template <>
struct BankTraits<MovesType>
{
    typedef const MovesTypeName& NameType;
    static int CompareNames(NameType n1, NameType n2) { return n1.shape != n2.shape || n1.motionType != n2.motionType; }
    typedef LinkArray<MovesType> ContainerType;
};

typedef BankArray<MovesType> MovesTypeBank;
extern MovesTypeBank MovesTypes;

class ManType : public EntityAIType, public MotionType
{
    typedef EntityAIType base;
    friend class Man;
    friend class HitDecals;
    friend class Soldier;

  protected:
    Vector3 _lightPos, _lightDir;

    int _gunPosIndex, _gunEndIndex;

    bool _isMan; // horse-like non-infantry types don't use all Man properties
    int _gunMatIndex;
    int _rpgMatIndex;
    int _handMatIndex;
    int _rightHandMatIndex;

    int _stepLIndex, _stepRIndex; // index in memory LOD

    float _minGunElev, _maxGunElev;
    float _minGunTurn, _maxGunTurn;
    float _minGunTurnAI, _maxGunTurnAI;

    float _minHeadTurnAI, _maxHeadTurnAI;

    float _minTriedrElev, _maxTriedrElev;
    float _minTriedrTurn, _maxTriedrTurn;

    RandomSound _hitSound;
    SoundPars _addSound;

    bool _canHideBodies;
    bool _canDeactivateMines;
    bool _woman;

    float _sideStepSpeed;
    int _insideView;
    int _gunnerView;

    int _priWeaponIndex;
    int _secWeaponIndex;
    int _handGunIndex;

    int _pilotPoint;
    // First-person camera shift from the "pilot" point (cameraOffset[], metres:
    // right, up, forward), e.g. to lift it clear of a shouldered rifle.
    Vector3 _cameraOffset;
    int _aimingAxisPoint;
    int _headAxisPoint;
    int _cameraPoint;

    int _nvGogglesProxyIndex[MAX_LOD_LEVELS];
    // A goggles model with a raised and a deployed part ("pvs-7raised",
    // "pvs-7deployed": the mod's PVS-7): worn raised whenever carried, deployed
    // while on (Man::ShowGoggles); the shape they were found on
    mutable AnimationSection _gogglesRaised, _gogglesDeployed;
    mutable const LODShape* _gogglesShape = nullptr;
    mutable bool _gogglesTwoWay = false;
    // the goggles this class wears in place of its model's nvg_proxy (config
    // nvgModel: the Russians' PNV-10T, PNV-57E and ONV-1, the US pilots' and
    // special forces' AVS-6), or null for the proxy's own
    Ref<LODShapeWithShadow> _nvgShape;

  public:
    // How his goggles show the night (CfgNVGoggles >> his nvgModel, else
    // >> nvg_proxy): the round view's radius (a fraction of the screen height;
    // a binocular set's wider field), the tube's grain, the lens's bend and
    // softness towards the rim, the most gain, the phosphor's colour. `valid`
    // false: no such class (the side's look, as before).
    struct NvgLook
    {
        bool valid = false;
        float aperture = 0.47f, noise = 0.12f, warp = -1, blur = 0, gain = 18;
        Color screen = Color(0.55f, 1.0f, 0.42f);
        // (an IR illuminator of its own: not the tank crews' PNV-57E, theirs
        // the tank's; the owner 12-09)
        bool illuminator = true;
    };
    NvgLook _nvgLook;

  protected:

    int _aimPoint;
    Vector3 _aimPoint0;
    Ref<MovesType> _moveType;

    AnimationRTWeight _headOnlyWeight;

    AnimationSection _headHide, _neckHide; // hiding in vehicle interior

    WoundTextureSelections _headWound;
    WoundTextureSelections _bodyWound;
    WoundTextureSelections _lArmWound;
    WoundTextureSelections _rArmWound;
    WoundTextureSelections _lLegWound;
    WoundTextureSelections _rLegWound;

    HitPoint _headHit;
    HitPoint _bodyHit, _handsHit;
    HitPoint _legsHit;

    HeadType _head;

  public:
    ManType(const ParamEntry* param);
    void Load(const ParamEntry& par) override;
    void InitShape() override;
    void DeinitShape() override;

    WeightInfo& GetWeights() const { return _moveType->GetWeights(); }
    // the points of a level that are a glove's end, and how much so (GloveCuff)
    struct CuffPoint
    {
        int point;
        float share;
        bool right;
        Vector3 offset = Vector3(0, 0, 0); // GloveCuff::Overlap, as modelled
    };
    struct LevelCuffs
    {
        bool found = false;
        std::vector<CuffPoint> points;
    };
    mutable std::vector<LevelCuffs> _cuffs;
    const std::vector<CuffPoint>& CuffPoints(int level) const;
    // whether his left glove is one with a cuff (the US gloves: modelled open, the palm low)
    bool GlovedLeft() const { return Gloved(false); }
    bool Gloved(bool right) const;
    // an open hand not in a glove (the Russians'): their hands meet the sleeve as a cuffed
    // glove's do (Gloved), but are bare, modelled with fewer faces than the US gloves (12-26)
    bool BareOpen(bool right) const;
    mutable int _handFaces[2] = {-1, -1};
    // the points of a level that the forearms turn along their length (ForearmTwist)
    struct TwistPoint
    {
        int point;
        float share;
        bool right;
    };
    struct LevelTwists
    {
        bool found = false;
        std::vector<TwistPoint> points;
    };
    mutable std::vector<LevelTwists> _twists;
    const std::vector<TwistPoint>& TwistPoints(int level) const;
    // the points of a level that are loose cloth, a sleeve's, a trouser leg's, a soft
    // hat's brim (ClothFlutter): by each bone they go with
    struct ClothPoint
    {
        int point;
        int bone;
        float share;
        Vector3 out;  // away from the limb's axis (the hat's middle)
        Vector3 axis; // along the limb (up, on a brim)
        float along;  // metres along it (round the brim, as many radians)
        bool brim;
    };
    struct LevelCloth
    {
        bool found = false;
        std::vector<ClothPoint> points;
    };
    mutable std::vector<LevelCloth> _cloth;
    const std::vector<ClothPoint>& ClothPoints(int level) const;
    AnimationRT* GetAnimation(MoveId move) const { return _moveType->GetAnimation(move); }
    ActionMap* GetActionMap(MoveId move) const;
    const MoveInfo* GetMoveInfo(MoveId move) const { return _moveType->GetMoveInfo(move); }
};

struct ManAnimState
{
    MoveId anim;
    float time; // 0..1, may be looped or clamped depending on anim
};

enum ManPos
{
    ManPosDead,
    ManPosWeapon, // special weapon - AT
    ManPosBinocLying,
    ManPosLyingNoWeapon,
    ManPosLying,
    ManPosHandGunLying,
    ManPosCrouch,
    ManPosHandGunCrouch,
    ManPosCombat,
    ManPosHandGunStand,
    ManPosStand,      // moves with weapon on the back
    ManPosNoWeapon,   // civilian moves
    ManPosBinoc,      // binocular position
    ManPosBinocStand, // binocular position (weapon on back)

    ManPosNormalMin = ManPosLyingNoWeapon,
    ManPosNormalMax = ManPosNoWeapon
};

typedef bool (MoveInfo::*TestEnable)() const;
typedef float (MoveInfo::*TestValue)() const;
typedef float (MoveInfo::*TestValueTimed)(float time) const;

// typedef bool (Man::CheckActionF)(void *context);

class Building;

class Man : public Person
{
    typedef Person base;
    friend class HitDecals;

  protected:
    float _gunYRot, _gunYRotWanted;
    float _gunXRot, _gunXRotWanted;
    float _gunXSpeed, _gunYSpeed;
    // How fast the aim itself is moving (gun inertia chases a moving aim).
    float _gunXAimSpeed, _gunYAimSpeed;
    float _gunXAimLast, _gunYAimLast;

    float _headYRot, _headYRotWanted;
    float _headXRot, _headXRotWanted;
    // float _headXSpeed,_headYSpeed;

    float _lookForwardTimeLeft;
    float _lookTargetTimeLeft;

    float _correctBankSin;
    float _correctBankCos;
    Matrix4 _headTrans;
    Matrix4 _gunTrans;
    Matrix4 _legTrans;
    bool _headTransIdent, _gunTransIdent;

    Vector3 _aimingPositionWorld;
    Vector3 _cameraPositionWorld;

    float _manScale;

    float _hideBody, _hideBodyWanted;

    void RecalcGunTransform(); // calculate _gunTrans from gunXRot ...

    Ref<WeaponType> _mGunFireWeapon;
    int _mGunFireFrames;
    Foundation::UITime _mGunFireTime;
    // when he last fired a bullet, and from what (a barrel kicked back: KickBarrel)
    Foundation::UITime _lastBulletTime;
    const WeaponType* _lastBulletWeapon = nullptr;
    // (and the ones before it from the same weapon, the latest first: the belt's waves)
    Foundation::UITime _lastBulletTimes[BeltReload::Shots::Count];
    int _mGunFirePhase;
    WeaponLightSource _mGunFire;
    WeaponCloudsSource _mGunClouds;
    WeaponCloudsSource _gunClouds;
    WeaponCloudsSource _ventClouds[2]; // a muzzle brake's side vents (MuzzleType::_ventPos)
    // thin smoke off a barrel hot enough that its rounds will soon cook off (CookOff), and
    // seconds to its next wisp
    CloudletSource _barrelSmoke;
    float _barrelSmokeNext = 0;
    void SimulateBarrelSmoke(float deltaT);
    // the ranges the player has set his weapons' sights to (SightRangeFor)
    AutoArray<const WeaponType*> _sightRangeWeapon;
    AutoArray<float> _sightRange;
    // a loaded weapon's reload as PartStateOf follows it: the magazine being
    // made ready, its time to be at the start, where its part of the reload
    // begins (after his own reload animation)
    mutable const Magazine* _loadMagazine = nullptr;
    mutable float _loadTotal = 0;
    mutable float _loadFrom = 0;
    bool _loadCaseThrown = false; // (its spent case thrown out in this reload: ThrowLoadedCase)
    bool _weaponLowered = false;  // held low (WeaponLowering), and how far it is down
    float _lowering = 0;
    float _pistolAim = 0; // a kneeling man's pistol down to his aim (PistolAim), how far
    bool _stanceKeyHeld = false;  // up or down held (a launcher's or binoculars' one change a press)
    Vector3 _areaFireAt = VZero; // SetAreaFire
    float _areaFireUntil = -1;
    float _areaClearCheck = -1; // the line of fire to it checked for friends then
    bool _areaClear = true;
    void ThrowLoadedCase();
    CloudletSource _muzzleFlash; // for weapons without a "zasleh" flash of their own

    Ref<IWave> _soundStep;
    Ref<IWave> _soundBreath;
    Ref<IWave> _soundEnv;

    OLink<EntityAI> _flagCarrier;

    OLinkArray<Vehicle> _pipeBombs;

    bool _doSoundStep;
    bool _canMoveFast;

    bool _nvg;
    bool _hasNVG;
    bool _walkToggle;
    bool _inBuilding;

    bool _handGun;

    float _tired;
    // Laboured breathing and the extra sway it brings: follows _tired up, but
    // wears off more slowly (WeaponHandling::UpdateWinded).
    float _winded;
    float _breathPhase; // 0..1 through the current breath
    // Sprinting fills this (0..1) in SprintTime seconds, rest empties it in
    // SprintRecovery; when it is full the soldier cannot sprint until it has gone
    // down a little (_sprintBlown). It also winds him (sway, breathing).
    float _sprintWinded = 0;
    bool _sprintBlown = false;
    float _stridePhase = 0; // 0..1 through the gait cycle, for the weapon's bob on the move
    float StrideBob() const; // how far it bobs now (rad)
    float _proneRaise = 0, _stockHold = 0; // (0..1: WeaponHold)
    float _crawlRoll = 0; // (0..1: crawling with an optic fitted, the gun rolled on its side: RollCrawling)
    float _launcherHold = 0;               // (the left hand at the launcher's trigger: LeftArmPalmRest)
    // Standing still the aim may twist the torso up to a limit; past it the legs
    // step round under it: the body turns to face the aim and the twist is taken
    // back as it does (KeyboardPilot sets it, SimulateAnimations runs it).
    bool _torsoRealign = false;
    // First-person camera yaw relative to the body: it follows the aim as the torso
    // twists, so the aim stays within the weapon's floating zone of the screen's
    // middle (KeyboardPilot sets it, InsideCamera applies it).
    float _camTwist = 0;
    Vector3 _camTwistWorld = VZero; // its direction in the world (zero: none yet), kept while the body turns

  public:
    // How far the aim may twist the torso of a soldier standing still (radians).
    static constexpr float TorsoTwistLimit = 50 * 3.14159265f / 180;
    static constexpr float ProneTorsoTwistLimit = 20 * 3.14159265f / 180;
    // How far the first-person view may turn from the body (it follows the aim
    // past the torso's limit while the legs catch up).
    static constexpr float CameraTwistLimit = 120 * 3.14159265f / 180;
    // How far it twists before the legs step round under it (radians).
    static constexpr float TorsoRealignAngle = 20 * 3.14159265f / 180;
    static constexpr float ProneTorsoRealignAngle = 10 * 3.14159265f / 180;

    // A man of ours badly hit, alive but out of it (the medic system,
    // ManCasualty.cpp): he lies as the dead do (_isDead), his life state
    // LSUnconscious, and his condition falls until he is treated or dies.
    Casualty::State _casualty;
    OLink<EntityAI> _casualtyBy; // who hit him
    Foundation::Time _casualtyAt; // his condition was last looked at
    Casualty::Kit _aidKit; // what he carries to treat a man with
    bool _aidKitIssued = false;
    bool _trainedMedic = false; // (not a medic by his class, but sent as one: MakeMedic)
    // the hit being taken, kept by DoDammage for HitBy
    Vector3 _strikeAt = VZero; // (model space)
    float _strikeRange = 0;    // a blast's (direct: less than 0)

    HitDecals _hitDecals; // where bullets struck him
    // The last bullet that struck him, for the way he falls (ChooseDeathMove).
    int _lastHitZone = -1; // 0 head, 1 torso, 2 arm, 3 leg
    bool _lastHitRight = false; // on his right side
    char _lastHitFrom = 'f';  // from the front, behind, his left or his right (f, b, l, r)
    Foundation::Time _lastHitTime;
    // The last blast that reached him: the side it came from, and when.
    char _lastBlastFrom = 'f';
    Foundation::Time _lastBlastTime;
    bool _blasted = false;
    Vector3 _lastHitModelPos = VZero, _lastHitModelDir = VZero; // (for the ragdoll's push)
    Vector3 _lastBlastWorld = VZero;
    float _lastBlastStrength = 0;
    // His body once dead (Ragdoll.hpp), null while alive or without one.
    std::shared_ptr<class Ragdoll> _ragdoll;
    std::vector<int> _ragdollDrawLogged; // (GPDBG_RAGDOLL draw log: second*64 + proxy, logged)
    bool _ragdollTried = false;
    mutable bool _ragdollBypass = false; // (the animation's own pose, to pull the ragdoll along)
    void SimulateRagdoll(float deltaT, SimulationImportance prec);
    bool RagdollActive() const { return _ragdoll != nullptr; }
    // GP_TEST_SHOOT / GP_TEST_BLAST (ManTestShots.cpp), run from the player
    void RunBodyTests();
    bool RagdollSettled() const;
    LegWounds::Legs _legs; // how hurt each leg is (the hit zone is both)
    // His death move, fixed when he dies (-1: not yet).
    int _deathMove = -1;
    // the stance he last stood settled in (a change of stance under way: from this)
    int _settledUpDegree = -1;
    float _launcherSightRange = 0;  // his grenade launcher's sight, as set (0: not yet: 100 m)
    bool _launcherExtended = false; // his LAW opened out (it stays so: UpdateLauncherExtended)
    // What dying leaves behind (the blood pool) is done.
    bool _deadActionDone = false;
    // where his body lies once he is down (a death animation or the ragdoll
    // carries it a metre or more from his position): drawn and reached there
    Vector3 _bodyCentre = VZero;
    bool _bodyCentreOk = false;
    // Ghost Recon's death for the way he was killed (CfgGRDeaths), or MoveIdNone.
    MoveId ChooseDeathMove(MoveId& dying) const;
    LODShapeWithShadow* LauncherModel(const WeaponType* launcher) const;
    Matrix4 HandForward(const LODShapeWithShadow* shape) const;
    int _moveActionHeld = -1;     // the walk, run or sprint he is settled in, for a moment
    float _moveActionSince = 0;
    void UpdateLauncherExtended();
    int DeathUpDegree() const;
    // The centre of his body as it is posed now (a corpse: where it came to rest), in
    // world space.
    Vector3 RestingBodyPosition();
    float DrawRadius() const override
    {
        return _bodyCentreOk ? GetRadius() + Position().Distance(_bodyCentre) : GetRadius();
    }
    Vector3 SupplyWorldPosition() const override;

  protected:
    bool _nearCover; // weapon can rest on an obstacle just in front
    Foundation::Time _nextCoverCheck;

    // Upper-body gesture in progress (_gestureAction < 0: none).
    int _gestureAction;
    int _gestureStance;
    float _gestureTime; // 0..1
    float _gestureElapsed = 0; // seconds since it (or the one it follows) began
    // the bolt catch to strike once the new magazine is in (the old one was
    // empty): seconds since it is in, 0 until then; below 0: not this time
    float _boltCatchTime = -1;
    // an empty MP5's cocking handle drawn back first: seconds of it (below 0:
    // not; CockingHandle), the rest of the reload waiting
    float _cockTime = -1;
    // the reload key: tapped he reloads, held he clears a stoppage; the weapon he clears
    TapHold _reloadKey{StoppageClear::Press};
    const WeaponType* _clearedWeapon = nullptr;
    float _clearKeyUntil = -1; // (the key still down, as last seen: Glob.time it counts till)
    // the player's weapon, so hot that it fires by itself (CookOff)
    CookOff::Gun _cookOff;
    const WeaponType* _cookOffWeapon = nullptr;
    void SimulateCookOff(float deltaT);
    // a bolt action worked after a shot: seconds of it (BoltAction::AfterShot; below
    // 0: not), with which weapon, and whether the spent case is still in it
    float _boltTime = -1;
    int _boltWeapon = -1;
    bool _boltCase = false;
    bool _boltAfterReload = false; // (a magazine-fed bolt action's, reloaded empty)
    // a pump (PumpAction): seconds of working it (below 0: not), the muzzle it is
    // still to be worked for, whether the spent case is still in there, and how far
    // his hand is on it
    float _pumpTime = -1, _pumpHold = 0;
    const MuzzleType* _pumpDue = nullptr;
    bool _pumpCase = false;
    // the magazine as his left hand has it, on the gun's bone (LeftArmReload)
    mutable Matrix4 _magazineHeld = MIdentity;
    // a pistol's likewise, in its model's frame; whether its slide stood back as the
    // reload began
    mutable Matrix4 _pistolMagazine = MIdentity;
    bool _slideOpen = false;
    // the fire selector: its lever's angle now, the weapon it is on, the mode
    // chosen, and the seconds since it was (HandlingMotion::Click)
    float _selectorAngle = 0, _selectorTime = -1;
    const WeaponType* _selectorWeapon = nullptr;
    int _selectorMode = -1;
    bool _selectorSafe = false;
    // the rifle whose dust cover is open, thrown so by its first shot since he took it
    // (RifleAction), and how far it is
    const WeaponType* _dustCoverWeapon = nullptr;
    float _dustCover = 0;
    // a launcher's round likewise (LeftArmLaunch), and how far up its sight is
    mutable Matrix4 _launchHeld = MIdentity;
    float _launchSight = 0;
    // a belt gun's reload by hand (BeltReload): its cover opened this time, and how
    // his hand has its box, in the weapon model's frame (LeftArmBelt)
    int _beltOpen = 0; // 0: the cover kept shut, 1: opened, BeltReload::Clearing: a stoppage's drill
    BeltRight::Kind _beltRight = BeltRight::None; // (or a belt from the right, and how)
    BeltHk::Kind _beltHk = BeltHk::None;          // (or the HK21's, and how)
    mutable Matrix4 _beltBox = MIdentity;
    // the move to go to as the gesture ends (binoculars: he walks until they are up)
    MoveId _switchPending = MoveIdNone;
    Ref<ActionContextBase> _gestureContext;

    RStringB _soundStepOverride;
    Foundation::Time _freeFallUntil;

    float _aimInaccuracyX, _aimInaccuracyY;
    Foundation::Time _lastInaccuracyTime;
    // the player's aim wander: where it is drifting to (a new point every
    // WanderStep), a point gliding after that, which the aim glides after in
    // turn (its speed changes smoothly too), and when it last moved
    float _aimWanderX = 0, _aimWanderY = 0;
    float _aimWanderMidX = 0, _aimWanderMidY = 0;
    // how long a fired single-shot launcher has been empty (KeepDisposableLaunchers)
    float _spentLauncherTime = 0;
    Foundation::Time _aimWanderMoved;
    // how much of _aimInaccuracy the player's aim carries (AimWeapon)
    static constexpr float AimWanderCoef = 0.25f;
    float _aimInaccuracyDist;
    Foundation::Time _lastInaccuracyDistTime;

    float _waterDepth;

    Foundation::Time _whenKilled;
    Foundation::Time _lastMovementTime;
    Foundation::Time _lastObjectContactTime;
    Foundation::Time _whenScreamed;
    MoveId _stillMoveQueueEnd;
    Foundation::Time _variantTime;

    MotionPathItem _primaryMove;
    MotionPathItem _secondaryMove;

    MotionPathItem _forceMove; // do not do anything else until this move is completed

    MotionPath _externalQueue;
    MotionPathItem _externalMove; // some external move is forced

    bool _externalMoveFinished;
    bool _showPrimaryWeapon;
    bool _showSecondaryWeapon;
    bool _showHead;

    OLink<Building> _ladderBuilding;
    int _ladderIndex;
    float _ladderPosition; // 0..1 on ladder, 0 = bottom
    int _ladderAIDir;

    int GetActUpDegree() const;

    Foundation::Time _upDegreeChangeTime;
    int _upDegreeStable;

    ManPos _posWanted;
    Foundation::Time _posWantedTime;
    Foundation::Time _stanceHeldUntil; // (ours) a calm man keeps a kneel or stand till then

    MotionPath _queueMove; // shortest path to desired move; desired move is last element
    float _primaryFactor;  // blend weight between primary and secondary animation
    float _primaryTime, _secondaryTime;

    void SetPrimaryMove(MotionPathItem item);
    bool ChangeMoveQueue(MotionPathItem item);
    bool SetMoveQueue(MotionPathItem item, bool enableVariants);
    void RefreshMoveQueue(bool enableVariants);

    void NextExternalQueue();
    void AdvanceExternalQueue();
    void GetRelSpeedRange(float& speedZ, float& minSpd, float& maxSpd);
    // return true if anything has changed
    bool AdvanceMoveQueue(float deltaT, float adjustSpeed, float& moveX, float& moveZ, SimulationImportance prec);

    float _walkSpeedWanted;

    float _turnWanted;
    float _turnToDo; // how much turn is reqired from mouse movement
    // Weight-driven inertia of that turn (WeaponHandling::StepFollow).
    float _bodyTurnSpeed; // how fast the body is turning to follow the aim
    float _turnAimSpeed;  // how fast the aim is pulling away
    float _turnToDoLeft;  // _turnToDo left over after the last step

    mutable SurroundTracker _surround;

    UnitPosition _unitPos;

    Head _head;

  public:
    Man(VehicleType* name, bool fullCreate = true);
    // A bullet struck him at `modelPos` (model space), travelling along `modelDir`:
    // a wound there (HitDecals).
    void AddHitDecal(Vector3Par modelPos, Vector3Par modelDir) { _hitDecals.Add(*this, modelPos, modelDir); }
    // A blast at `worldPos` reached him, `strength` 0..1: its burn and shrapnel wounds.
    void AddBlastWound(Vector3Par worldPos, float strength);
    // A bullet struck fire geometry component `component` at `modelPos`, travelling along
    // `modelDir` (model space): kept for the way he falls if it kills him.
    void NoteBulletHit(int component, Vector3Par modelPos, Vector3Par modelDir);
    ~Man() override;

    const ManType* Type() const { return static_cast<const ManType*>(GetType()); }

    float GetCombatHeight() const override { return 0; }
    int GetFaceAnimation() const { return _head.GetFaceAnimation(); }
    void SetFaceAnimation(int phase) { _head.SetFaceAnimation(phase); }
    RString GetFaceTextureName() const { return _head.GetFaceTextureName(); }
    void SetFace(RString name, RString player = "") override;
    void SetFace(RString name, const PlayerIdentityKey& player) override;
    void SetGlasses(RString name) override;
    void SetMimic(RStringB name) { _head.SetForceMimic(name); }

    bool IsWoman() const override { return Type()->_woman; }

    void AttachWave(IWave* wave, float freq = 1.0f) override;
    void SetRandomLip(bool set = true) override;
    float GetSpeaking() const override;

    void HideBody() override { _hideBodyWanted = 1; }
    void ScanNVG();
    // Whether his goggles (the nvg_proxy's `shape`) show, and raised or
    // deployed (ManType::_gogglesRaised): carried, or only while on for a
    // goggles model that has no raised state
    bool ShowGoggles(LODShapeWithShadow* shape) const;
    // the goggles drawn on the nvg_proxy: his class's (nvgModel), or the proxy's own
    LODShapeWithShadow* GogglesShape(const ProxyObject& proxy) const;

    void AddDefaultWeapons() override;
    void MinimalWeapons() override;

    void OnWeaponAdded() override;
    void OnWeaponRemoved() override;
    void OnWeaponChanged() override;
    void OnDanger() override;

    void Init(Matrix4Par pos) override;

    void DrawDiags() override;
    RString DiagText() const override;
    int GetAutoUpDegree() const;                   // based on unit combat mode
    MoveId GetDefaultMove() const;                 // based on unit combat mode
    MoveId GetDefaultMove(ManAction action) const; // based on unit combat mode
    MoveId GetMove(ManAction action) const;        // based on actual move
    MoveId GetVehMove(ManVehAction action) const;  // based on actual move

    Texture* GetCursorTexture(Person* person) override;
    Texture* GetCursorAimTexture(Person* person) override;
    Texture* GetFlagTexture() override;
    EntityAI* GetFlagCarrier() override { return _flagCarrier; }
    void SetFlagCarrier(EntityAI* veh) override;
    void SetFlagOwner(Person* veh) override;

    RString GetActionName(const UIAction& action) override;
    void PerformAction(const UIAction& action, AIUnit* unit) override;
    void GetActions(UIActions& actions, AIUnit* unit, bool now) override;

    bool Supply(EntityAI* vehicle, UIActionType action, int param, int param2, RString param3) override;

    void ThrowGrenadeAction(int weapon);
    void ProcessUIAction(const UIAction& action);

    void ProcessMoveFunction(ActionContextBase* context);

    bool IsNVEnabled() const override;
    bool IsNVWanted() const override;
    void SetNVWanted(bool set = true) override;

    bool IsHandGunSelected() const override { return _handGun; }
    void SelectHandGun(bool set = true) override { _handGun = set; }

    bool CastProxyShadow(int level, int index) const override;
    int GetProxyComplexity(int level, const FrameBase& pos, float dist2) const override;
    void DrawProxies(int level, ClipFlags clipFlags, const Matrix4& transform, const Matrix4& invTransform, float dist2,
                     float z2, const LightList& lights) override;
    void DrawAfterShape(int level, const Matrix4& transform, const Matrix4& invTransform, float z2,
                        const LightList& lights) override;
    // The IR laser of the weapon in hand (a PEQ-2: laser=1), when it is on (the
    // player: Headlights, L; AI: at night when aware or in combat): where it
    // starts and the first thing it meets. Seen only through night vision
    // (World::DrawWeaponLasers).
    bool LaserBeam(Vector3& from, Vector3& to) const;
    int WeaponProxyIndex(const WeaponType* weapon) const;
    // The light he shows (the owner 12-08): the flashlight of the weapon in hand (a
    // flashlight on its rail: white, red or infrared), else his goggles' IR
    // illuminator (the player only, his weapon without a flashlight or laser),
    // when on (the player: the lights key, L; AI: an infrared flashlight only,
    // as their lasers). Where from and which way, in his model's space.
    enum class GearLight
    {
        None,
        White,
        Red,
        InfraredWeapon,
        InfraredGoggles
    };
    GearLight ShownLight(Vector3& pos, Vector3& dir) const;
    static bool Infrared(GearLight kind)
    {
        return kind == GearLight::InfraredWeapon || kind == GearLight::InfraredGoggles;
    }
    // its light in the scene (the infrared ones only for a viewer in night vision)
    void SimulateGearLight();
    void AimGearLightAtView(); // (after the frame's camera is set)
    RefArray<LightReflectorOnVehicle> _gearLight;
    Object* GetProxy(LODShapeWithShadow*& shape, int level, Matrix4& transform, Matrix4& invTransform,
                     const FrameBase& parentPos, int i) const override;

    void DrawNVOptics() override;
    void DrawCameraCockpit() override;
    void DetectControlMode() const override;
    float SightRangeFor(const WeaponType* weapon) const override;
    // steps the current weapon's sights 100 m up (+1) or down (-1)
    void StepSightRange(int step) override;

    int PassNum(int lod) override;
    void Draw(int level, ClipFlags clipFlags, const FrameBase& pos) override;
#if ALPHA_SPLIT
    void DrawAlpha(int level, ClipFlags clipFlags, const FrameBase& pos);
#endif

    bool IsAnimated(int level) const override;
    bool IsAnimatedShadow(int level) const override;
    void Animate(int level) override;
    void Deanimate(int level) override;

    void AnimatedMinMax(int level, Vector3* minMax) override;
    void AnimatedBSphere(int level, Vector3& bCenter, float& bRadius, bool isAnimated) override;

    void BasicAnimation(int level);
    void BasicDeanimation(int level);

    void WoundsAnimation(int level);
    void WoundsDeanimation(int level);

    float LandSlope(bool& forceStand) const;
    bool IsAbleToStand() const;
    // Hurt in the legs so that he limps.
    bool Limps() const;
    // The limp for a move on foot (MoveIdNone: none, or no such move).
    MoveId LimpMove(MoveId move) const;
    bool IsAbleToFire() const override;

    float GetHandsHit() const { return GetHit(Type()->_handsHit); }

    bool GetForceOptics(Person* person) const override;
    LODShapeWithShadow* GetOpticsModel(Person* person) override;

    void ShowHead(int level, bool show = true) override;
    void ShowWeapons(bool showPrimary = true, bool showSecondary = true) override;

  protected:
    void SwitchMove(MoveId id, ActionContextBase* context);

    void SelectPrimaryWeapon();
    void SelectHandGunWeapon();

  public:
    RString GetCurrentMove() const override;
    void PlayMove(RStringB move, ActionContextBase* context = nullptr) override;
    void SwitchMove(RStringB move, ActionContextBase* context = nullptr) override;

    bool PlayAction(ManAction action, ActionContextBase* context = nullptr) override;
    bool SwitchAction(ManAction action, ActionContextBase* context = nullptr) override;
    void SwitchVehicleAction(ManVehAction action) override;

    bool CheckActionProcessing(UIActionType action, AIUnit* unit) const override;
    void StartActionProcessing(const UIAction& action, AIUnit* unit) override;

    // some EntityAI interface implementations
    bool IsActionInProgress(MoveFinishF action) const override;
    bool EnableWeaponManipulation() const override;
    bool EnableViewThroughOptics() const override;

    bool ReloadMagazine(int slotIndex, int iMagazine) override;

    // more functions
    void ApplyAnimation(int level, RStringB move, float time) override;
    void ApplyDeanimation(int level) override;
    float GetAnimSpeed(RStringB move) override;

    Vector3 GetPilotPosition(CameraType camType) const override;

    UnitPosition GetUnitPosition() const override;
    void SetUnitPosition(UnitPosition status) override;

    void Destroy(EntityAI* owner, float overkill, float minExp, float maxExp) override;
    void HitBy(EntityAI* owner, float howMuch, RString ammo) override;
    bool IsDammageDestroyed() const override { return !_casualty.down && base::IsDammageDestroyed(); }
    bool IsOutOfFight() const override { return _casualty.down || base::IsDammageDestroyed(); }
    // Badly hurt, not dead: his injuries and condition.
    bool IsCasualty() const { return _casualty.down; }
    Casualty::State& GetCasualty() { return _casualty; }
    const Casualty::State& GetCasualty() const { return _casualty; }
    // His tourniquet and dressings, or the medic's bag.
    Casualty::Kit& GetAidKit();
    // His own model as he stands, for his picture on the treatment screen;
    // false: it has no body to draw.
    bool BodyMesh(SoldierPicture::Mesh& mesh);
    bool IsMedic() const { return _trainedMedic || Type()->IsAttendant(); }
    // He goes as a medic, with the bag, whatever his class.
    void MakeMedic();
    // Put down with these wounds (the sample mission); false: he can't be.
    bool Wound(const std::vector<Casualty::Strike>& strikes);
    // He dies of it after all.
    void DieOfWounds();

  private:
    // Would a hit that kills put him down instead (our side, on foot, in a
    // mission of ours).
    bool CanBeCasualty() const;
    // What struck him, as the injury rules want it; false: nothing they know
    // (a fall, a vehicle).
    bool StrikeOf(const RString& ammo, Casualty::Strike& strike);
    // A hit on him: true when it left him a casualty instead of dead.
    bool TakeHitAsCasualty(EntityAI* owner, float howMuch, const RString& ammo);
    void GoDown(EntityAI* owner);
    void KeepAlive(); // his hits held just short of killing
    void SimulateCasualty();

  public:
    void Scream(EntityAI* killer);
    void ShowDammage(int part) override;

    void KilledBy(EntityAI* owner) override;
    void SetDammage(float dammage) override;
    // (the legs' hits also kept by leg, LegWounds)
    float DirectLocalHit(int component, float val) override;
    float LocalHit(Vector3Par pos, float val, float valRange) override;
    void ReactToDammage() override;

    float NeedsAmbulance() const override;
    float NeedsRepair() const override;
    float NeedsRefuel() const override;
    float NeedsInfantryRearm() const override;

    void ResetLauncher();
    const WeaponModeType* GetCurrentWeaponMode() const;
    // Weight-driven handling (WeaponHandling.hpp) of the selected weapon.
    const WeaponType* GetCurrentWeaponType() const;
    WeaponHandling::Stance GetHandlingStance() const;
    float GetWinded() const { return _winded; }
    float GetTired() const { return _tired; }
    // what his weapon makes of a shot's kick
    WeaponHandling::Kick RecoilKick() const;
    bool IsNearCover() const { return _nearCover; }
    // Whether `weapon`'s bipod is unfolded: the one in his hands, resting (prone
    // or on cover, where it steadies the weapon).
    bool BipodOpen(const WeaponType* weapon) const;
    // How `weapon` is to be drawn: its bipod, the rounds left in it, reloading.
    WeaponType::PartState PartStateOf(const WeaponType* weapon) const;
    // The current weapon has a magnifying scope (scope picture-in-picture).
    bool HasMagnifiedScope() const;
    // the scope's eyepiece before his eye at `camera` (false: none), and the
    // weapon drawn round it, half the view's height as ScopeHalfHeight
    bool AimScopeWeapon(const Matrix4& camera);
    void FollowScope(const Matrix4& camera);   // _scopeLag: what is left behind as the view turns
    // (the binoculars' picture; `pip`: their model round it, AimScopeWeapon's)
    void DrawBinoculars(LODShapeWithShadow* picture, PackedColor color, bool preserve4x3, bool pip);
    bool AimBinoculars(const Matrix4& camera);
    // a laser rangefinder's range (m) along his view, to the ground or the first thing in the
    // way (-1: nothing within `most`); and its readout, about (centreX, centreY) (screen
    // heights from the top left), measured five times a second
    float MeasureRange(float most) const;
    void DrawRangeReadout(const WeaponType* weapon, float centreX, float centreY);
    float _rangeSeen = -1, _rangeSeenAt = -1e6f;
    void EaseToSights(float share) { _toSights = share; } // the eye's way to the weapon (SightRaise)
    float _toSights = 0;
    void DrawScopeWeapon();
    float ScopeHalfHeight() const { return _scopeHalfHeight; }
    // The circle of the view his scope's picture shows (off the middle of the screen and
    // radius, screen heights); false: none, or not known.
    bool ScopeCircle(float& right, float& up, float& radius);
    void PoseWeapon(const WeaponType* weapon, LODShapeWithShadow* pshape, int pLevel,
                    const AnimationAnimatedTexture* animFire) const;
    bool _scopeAimed = false;
    Matrix4 _scopeFrame = MIdentity;
    Vector3 _scopeOff = VZero;        // (what its place lost to rounding)
    mutable Vector3 _viewFrom = VZero; // (his own view, in his frame: InsideCamera)
    float _scopeHalfHeight = 0.1f;
    float _scopeAt[2] = {0, 0};  // (off the middle of the screen, screen heights)
    float _scopeLag[2] = {0, 0}; // (of it, what a turn leaves behind)
    float _scopeTurn[2] = {0, 0}; // (the view's turn, smoothed)
    float _scopeEye[2] = {0, 0};  // (his eye off the scope's middle line, for its shadow)
    Vector3 _scopeSeenDir = VForward;
    Foundation::UITime _scopeSeenAt = UITIME_MIN;
    void GetFloatZone(float& minTurn, float& maxTurn) const;
    bool LauncherReady() const;
    bool LauncherSelected() const;
    bool LauncherWanted() const;
    bool LaserSelected() const;
    bool BinocularSelected() const;
    bool LauncherFire() const;
    void Simulate(float deltaT, SimulationImportance prec) override;
    // Single-shot launchers: loaded when he gets one, thrown away fired.
    void KeepDisposableLaunchers(float deltaT);
    void BasicSimulationCore(float deltaT, SimulationImportance prec);                         // also inside vehicle
    void BasicSimulation(float deltaT, SimulationImportance prec, float speedFactor) override; // also inside vehicle
    float GetLegPhase() const override;

    bool SimulateAnimations(float& turn, float& moveX, float& moveZ, float deltaT, SimulationImportance prec);

    void PlaceOnSurface(Matrix4& trans) override;

    bool VerifyStructure() const override;

    // perform actual catch/drop ladder
    void SimLadderMovement(float deltaT, SimulationImportance prec);

    void CatchLadder(Building* obj, int ladder, bool up) override;
    void DropLadder(Building* obj, int ladder) override;
    bool IsOnLadder(Building* obj, int ladder) const override;

    void AutoGuide(float deltaT, bool brake = true, bool avoid = true); // avoid obstacles

    void Sound(bool inside, float deltaT) override;
    void UnloadSound() override;

    float Rigid() const override;
    bool HasGeometry() const override;
    bool OcclusionView() const override { return false; }

    Matrix4Val LegTransform() const { return _legTrans; }
    Matrix4Val GunTransform() const { return _gunTrans; }

    void RecalcPositions(const Frame& pos);
    bool MoveHead(float deltaT);
    void MoveWeapons(float deltaT, bool forceRecalcMatrix);
    // Breathing rhythm, winded state and cover probe that drive weapon sway.
    void SimulateBreathing(float deltaT);
    // Upper-body gesture (GestureInfo) playing over the current move.
    bool PlayGesture(ManAction action, ActionContextBase* context);
    bool StartGesture(int gesture, int stance, ActionContextBase* context);
    // A weapon taken out or put away as a gesture, his legs going on: `wanted`
    // is the move the switch leads to. True: under way (or just begun), so his
    // current move is to be kept this time.
    bool SwitchWeaponWalking(MoveId wanted);
    // straight to another weapon's moves, at the gait he is in
    void ChangeWeaponMoves(MoveId wanted);
    bool SwitchingWeapon() const;
    bool BinocularsComing() const { return _switchPending != MoveIdNone; }
    const MoveInfo* SwitchMoveInfo() const;
    // A double magazine's other half turned in: his left hand alone, the rifle
    // (and the sights) kept on target. How far it has the pair of magazines out
    // of its place, in the weapon model's frame.
    bool FlipDoubleMagazine(int slot, int magazine);
    // A stoppage cleared (StoppageClear): the weapon canted to the left, its handle
    // pulled and let go. Which kind of handle the one in his hands has (None: not a
    // self-loading rifle), and how far back it is in metres.
    StoppageClear::Kind ClearKind(const WeaponType* weapon) const;
    bool CanClearStoppage() const;
    bool ClearStoppage();
    Vector3 ClearTip(const WeaponType* weapon) const;
    float ClearTravel(const WeaponType* weapon) const;
    bool ClearingStoppage() const { return _gestureAction == GestureClearStoppage; }
    float ClearPulled(const WeaponType* weapon) const;
    void SimulateClearing(float deltaT);
    void PoseClearing(Matrix4Array& matrix) const;
    void PosePistolClearing(Matrix4Array& matrix) const;
    // (a gesture that gives way to any other)
    bool GestureGivesWay() const { return _gestureAction < 0 || _gestureAction == GestureMagFlip || ClearingStoppage(); }
    Matrix4 MagazineFlipOffset(const WeaponType* weapon) const;
    // (which way round a pair that turns over goes: its top towards his left hand)
    float MagazineFlipSign(const WeaponType* weapon) const;
    void LeftArmFlip(Matrix4Array& matrix) const;
    // The magazine changed by hand: the weapon whose magazine his left hand takes
    // out and puts in, in the reload under way (null: none), his hand led onto it
    // (matrix: the bones, the reload's in them), and how far the hand has it out
    // of its place, in the weapon model's frame.
    const WeaponType* MagazineHandled() const;
    // whether the weapon's bolt is back on an empty magazine, to be let go with
    // its bolt catch; the gesture held while he does (`deltaT` of it used up);
    // and the left hand on its way to it, from where it has the magazine
    bool BoltHeldBack(int slot) const;
    float StrikeBoltCatch(float deltaT, float speed, const ReloadPace::Pace& pace);
    // `hand` (the left one's, in the world), its wrist bent no further than
    // a wrist goes, with the arm as `matrix` has it
    Matrix4 EasedHand(const LeftArmRig& arm, const Matrix4Array& matrix, const WeaponType* weapon,
                      const Matrix4& hand, float hang = 0, float out = 1, bool heel = false) const;
    Matrix4 HandOnBoltCatch(const LeftArmRig& arm, const WeaponType* weapon, const Matrix4& grip) const;
    // or racked by its handle with the right hand; how far back that is
    void RightArmRack(Matrix4Array& matrix) const;
    float BoltHandlePulled(const WeaponType* weapon) const;
    // or by itself, as the weapon fires (`sinceShot` seconds after the last one)
    float BoltHandleCycled(const WeaponType* weapon, float sinceShot) const;
    // or is held back by an empty magazine, until the reload lets it go (the M14's)
    float BoltHandleHeld(const WeaponType* weapon) const;
    // a pistol's slide held back by an empty magazine (1; let go in the reload: to
    // 0); the pistol he changes the magazine of (null: none), and that as his hand has it
    float SlideHeld(const WeaponType* weapon) const;
    const WeaponType* PistolReloaded() const;
    void CarryPistolMagazine(AnimationRT* anim) const;
    // the fire selector, turned to the mode chosen (safe: lowered or not in his hands)
    float SelectorAngle(const WeaponType* weapon) const;
    void SimulateSelector(float deltaT);
    void SimulateDustCover(float deltaT);
    // a bolt that goes back alone (RifleAction): how far, metres
    float BoltAloneBack(const WeaponType* weapon, float sinceShot) const;
    // the bolt as it goes back and home with a shot, `travel` metres
    float CycledByShot(const WeaponType* weapon, float sinceShot, float travel) const;
    void LeftArmCock(Matrix4Array& matrix) const;
    void CantWeapon(Matrix4Array& matrix) const; // (to the left hand, for a handle over the top)
    // (a short weapon: ShortFront; a belt-fed one's box: BeltFront; a foregrip:
    // Foregrip, and how much of the hand is on it, 0..1)
    float LeftArmShortFront(Matrix4Array& matrix) const;
    // The left hand at the fore-end without a foregrip: a little higher on a bare one, lower
    // with a grenade launcher under it; with the launcher picked, on the magazine, the
    // forefinger on the launcher's trigger ahead of it (the GP-25: round its own grip)
    void LeftArmPalmRest(Matrix4Array& matrix) const;
    float LeftArmForegrip(Matrix4Array& matrix) const;
    void ShoulderAhead(const LeftArmRig& arm, Matrix4Array& matrix, const Vector3& wrist, float weight,
                       float most = MagazineGripping::Foregrip::ShoulderAhead) const;
    bool SimulateCocking(float deltaT); // (true while the reload waits)
    const WeaponType* CockingWeapon() const; // the one he reloads so (null: none)
    // a bolt action: his weapon if he has one in his hands and is loading it;
    // the bolt and his hand now; and it all going on
    const WeaponType* BoltWeapon() const;
    bool BoltReloading() const;
    BoltAction::Motion BoltNow(const WeaponType* weapon) const;
    void RightArmBolt(Matrix4Array& matrix) const;
    void SimulateBolt(float deltaT);
    void PlayBoltSound(const SoundPars& pars);
    // a pump: his weapon while the muzzle it works is chosen; its arm; it going on
    const WeaponType* PumpWeapon() const;
    float LeftArmPump(Matrix4Array& matrix) const;
    void SimulatePump(float deltaT);
    bool HoldsCartridge(int weapon) const override;
    bool BoltHeard(int weapon) const override;
    bool ReloadInParts(int weapon) const override;
    float _reloadHeard = -100; // Glob.time, last heard in parts
    bool _handGunOut = false; // (his pistol's moves going on: its drawSound once they begin)
    // the AI's bursts with a light machine gun (BurstFire), in place of a rifle's
    // pace: whether `weapon` is fired so at `target`
    BurstFire::State _burst;
    bool FiresBursts(int weapon, const Target* target) const;
    bool GetWeaponReady(int weapon, Target* target) const override;
    // the reload's own pace (ReloadPace) and the seconds left of the gesture; and
    // its magazine's sounds as it goes on from `was`
    ReloadPace::Pace GesturePace() const;
    float GestureLeft(const GestureInfo& gesture) const;
    void SimulateMagazineSounds(float was, float speed);
    void LeftArmReload(Matrix4Array& matrix) const;
    // The launcher under his rifle (LauncherReload.hpp): the weapon whose launcher
    // he is loading (null: none); his arms and the weapon as he does; its sounds
    // and spent case as the reload goes from `was` on; and its sight put up or down
    const WeaponType* LauncherHandled() const;
    LauncherReload::Place LauncherPlace(const WeaponType* weapon) const;
    void LeftArmLaunch(Matrix4Array& matrix) const;
    // The weapon and the arms up from where the reload's animation has them
    // (`gesture` over this pose: ReloadHeight).
    void RaiseReload(Matrix4Array& matrix, const GestureInfo& gesture, float onForegrip) const;
    void SimulateLaunch(float was);
    // A belt gun reloaded by hand: the weapon while he does (null: none), seconds
    // of it, his arms and the gun, and its parts and sounds as it goes on
    const WeaponType* BeltWeapon() const;
    const Magazine* FreshMagazine() const; // (the one the reload going on puts in)
    float BeltTime() const { return _gestureTime * BeltLength(); }
    float BeltLength() const
    {
        return _beltHk ? BeltHk::Length(_beltHk) : _beltRight ? BeltRight::Of(_beltRight).done : BeltReload::Of(_beltOpen).rest;
    }
    void PoseBelt(Matrix4Array& matrix, const GestureInfo& gesture) const;
    void BeltParts(WeaponType::PartState& state, const WeaponType* weapon) const;
    void SimulateBelt(float deltaT);
    // The weapon held low, and raised: the player's (double Ctrl).
    bool CanLowerWeapon() const;
    void SimulateLowering(float deltaT);
    void LowerArms(Matrix4Array& matrix) const;
    void AimPistol(Matrix4Array& matrix) const;
    // Prone, the weapon up and ahead of where the animation has it (the player's);
    // and a machine gun's stock held from below on its bipod (WeaponHold)
    void SimulateHold(float deltaT);
    void RaiseProne(Matrix4Array& matrix) const;
    // Crawling with an optic on his weapon, the gun and his right hand rolled about its bore,
    // its top away from his face, so that the optic keeps out of his eyes (the owner 12-31)
    void RollCrawling(Matrix4Array& matrix) const;
    static constexpr float CrawlRoll = 75 * 3.14159265f / 180;
    void BendCuffs(int level, const Matrix4Array& matrix) const;
    void TwistForearms(int level, const Matrix4Array& matrix) const;
    // His loose clothes in the air moving past him, the wind's, a rotor's, his own running
    void FlutterClothes(int level, const Matrix4Array& matrix) const;
    mutable Vector3 _clothAir = Vector3(0, 0, 0); // (that air, smoothed; world, m/s)
    mutable float _clothTime = -1;
    // (what PrepareMoveMatrices does with the moves' own matrices)
    void LayerGesture(Matrix4Array& matrix) const;
    // His hands round a vehicle's controls (HoldNext): the arms reach for them
    void HoldNext(const HandsOnControls& hands) override { _controlHands = hands; }
    void HoldControls(Matrix4Array& matrix) const;
    HandsOnControls _controlHands;
    // (a pistol brought down too: its proxy, and so its shots, go through the layered bones, or it
    // stayed up over his lowered hands and fired high, the owner 12-26)
    bool PoseLayered() const { return ActiveGesture() || _lowering > 0 || _proneRaise > 0 || _crawlRoll > 0 || _pistolAim > 0; }
    void ToggleWeaponLowered();
    void RaiseWeapon() { _weaponLowered = false; }
    bool WeaponLowered() const { return _weaponLowered || _lowering > WeaponLowering::Ready; }
    void SimulateLaunchSight(float deltaT);
    void SimulateHandlingMotion(float deltaT);
    HandlingMotion::Spring _handling; // what working the weapon does to the view along its sights
    Matrix4 MagazineInHand(const WeaponType* weapon) const;
    // the weapon model's frame to the gun's bone's
    Matrix4 WeaponOnGun(const WeaponType* weapon) const;
    // the left hand on the gun's bone, holding the magazine, `moved` out of its place
    RString LoadedMagazineName(const WeaponType* weapon) const; // (in his hands; lower case, "" none)
    Matrix4 MagazineGrip(const LeftArmRig& arm, const WeaponType* weapon, const WeaponType::MagazineHold& hold,
                         const Vector3& moved) const;
    // the hand brought `weight` of the way to `hold`, the arm bent to it
    // (`sag`: how far the elbow hangs down instead of staying out as it is, 0..1;
    // `hang`, the left one's: how far down and out, MagazineGripping::Wrist::Hung,
    // `out` of its way out)
    void ReachLeftArm(const LeftArmRig& arm, Matrix4Array& matrix, const Matrix4& hold, float weight, float sag = 0,
                      float hang = 0, float out = 1) const;
    // out to his left, level, across the way the weapon points
    Vector3 LeftOut(const Matrix4Array& matrix) const;
    // the left elbow down and out for a reload round an optic, the hand where it is
    void HangReloadElbow(Matrix4Array& matrix) const;
    void SimulateGesture(float deltaT);
    const GestureInfo* ActiveGesture() const;
    // Bone matrices of the current move (primary/secondary blend) with the
    // gesture layered on; aiming, head and legs adjustments come on top.
    void PrepareMoveMatrices(Matrix4Array& matrix) const;
    bool CheckNearCover() const;
    void OnPositionChanged() override;

    float FireAngleInRange(int weapon, Vector3Par rel) const override;

    bool AimObserver(Vector3Par direction) override;
    void AimHead(Vector3Par direction);
    void AimHeadForward();

    void AimHeadAI(Vector3Par direction, float deltaT);

    void AimWeaponAI(int weapon, Vector3Par direction, float deltaT);
    void AimWeaponAI(int weapon, Target* target, float deltaT);
    bool AimWeaponForceFire(int weapon) override;

    bool CalculateAimWeapon(int weapon, Vector3& dir, Target* target) override;
    bool AimWeapon(int weapon, Vector3Par direction) override;
    bool AimWeapon(int weapon, Target* target) override;

    void SimulateHUD(CameraType camType, float deltaT) override;
    void AimWeaponManDir(int weapon, Vector3Par direction) override;
    void AimWeaponManSpeed(int weapon, float moveX, float moveY);

    void AdjustWeapon(int weapon, CameraType camType, float fov, Vector3& camDir) override;

    Vector3 GetWeaponRelDirection(int weapon) const;
    Matrix4 GetWeaponRelTransform(int weapon) const;
    Vector3 GetWeaponDirection(int weapon) const override;
    Vector3 GetWeaponCenter(int weapon) const override;
    Vector3 GetHeadCenter() const;
    Vector3 GetEyeDirection() const override;
    Matrix3 GetHeadRelOrientation() const;
    Vector3 GetWeaponPoint(int weapon) const override;
    // a point of the weapon's model (its memory LOD's space) in the soldier's
    Vector3 GetWeaponPointOf(int weapon, Vector3Par pos) const;
    bool GetWeaponCartridgePos(int weapon, Matrix4& pos, Vector3& vel) const override;

    float GetAimed(int weapon, Target* target) const override;

    bool IsDead() const;
    bool ShadowPoseFrozen() const override;
    bool IsDown() const;
    // his stance (ManPos..., GetActUpDegree), for those outside
    int StanceUpDegree() const { return GetActUpDegree(); }
    // Fire at a point (a Suppress order): his rifle aimed at `at` (with his
    // usual aim error) until `until` (Glob.time); ForceFire there then fires at
    // it, not into the air. PrimaryFireSlot: his rifle's magazine slot loaded
    // with bullets, or -1.
    void SetAreaFire(Vector3Par at, float until) { _areaFireAt = at; _areaFireUntil = until; }
    bool AreaFiring() const;
    int PrimaryFireSlot() const;
    // A round close past him: his aim jerked aside (the player's cursor, an AI's
    // gun), as hard as `strength` (UnderFire::FlinchStrength).
    void Flinch(float strength);
    // How hard he is breathing (0 .. 1), as his sway goes: winded, or suppressed
    // (adrenaline: UnderFire::SuppressedSway of his suppression), whichever more.
    float BreathingHard() const;
    bool IsLaunchDown() const;

    bool IsBinocularInMove() const;
    bool IsHandGunInMove() const;
    bool IsPrimaryWeaponInMove() const;
    bool IsWeaponInMove() const;
    // bool IsOpticsInMove() const;

    bool DisableWeapons() const override;
    bool EnableMissile() const;

    void FireAttemptWhenNotPossible();

    bool EnableTest(TestEnable func) const;
    float ValueTest(TestValue func, float defValue = 0) const;
    float ValueTest(TestValueTimed func, float defValue = 0) const;

#define MOVE_INFO_TEST(name)                \
    bool name() const                       \
    {                                       \
        return EnableTest(&MoveInfo::name); \
    }
#define MOVE_INFO_VALUE(name)              \
    float name() const                     \
    {                                      \
        return ValueTest(&MoveInfo::name); \
    }
#define MOVE_INFO_VALUE_DEF(name, def)          \
    float name() const                          \
    {                                           \
        return ValueTest(&MoveInfo::name, def); \
    }

    // (while a weapon is switched, the switch's own animation says)
    bool ShowItemInHand() const
    {
        const MoveInfo* own = SwitchMoveInfo();
        return own ? own->ShowItemInHand() : EnableTest(&MoveInfo::ShowItemInHand);
    }
    bool ShowItemInRightHand() const
    {
        const MoveInfo* own = SwitchMoveInfo();
        return own ? own->ShowItemInRightHand() : EnableTest(&MoveInfo::ShowItemInRightHand);
    }
    bool ShowHandGun() const
    {
        const MoveInfo* own = SwitchMoveInfo();
        return own ? own->ShowHandGun() : EnableTest(&MoveInfo::ShowHandGun);
    }
    MOVE_INFO_TEST(EnableFistStroke)
    MOVE_INFO_TEST(EnableGunStroke)
    bool EnableBinocular() const { return !SwitchingWeapon() && EnableTest(&MoveInfo::EnableBinocular); }
    bool WeaponsDisabled() const { return SwitchingWeapon() || ClearingStoppage() || EnableTest(&MoveInfo::WeaponsDisabled); }
    bool EnableOptics() const { return !SwitchingWeapon() && !ClearingStoppage() && EnableTest(&MoveInfo::EnableOptics); }
    bool DisableWeaponsLong() const { return SwitchingWeapon() || EnableTest(&MoveInfo::DisableWeaponsLong); }
    MOVE_INFO_TEST(ShowWeaponAim)

    MOVE_INFO_VALUE(GetAimPrecision)
    MOVE_INFO_VALUE(GetLimitGunMovement)
    MOVE_INFO_VALUE_DEF(GetInterpolSpeed, 6)
    // more

    typedef const BlendAnimSelections& (MoveInfo::*BlendAnimFunc)() const;

    const BlendAnimSelections& GetBlendAnim(BlendAnimSelections& tgt, BlendAnimFunc func) const;
    const BlendAnimSelections& GetAiming(BlendAnimSelections& tgt) const;
    const BlendAnimSelections& GetLegs(BlendAnimSelections& tgt) const;
    const BlendAnimSelections& GetHead(BlendAnimSelections& tgt) const;

    float VisibleMovement() const override;
    float StanceSize() const override;
    void DoDammage(EntityAI* owner, Vector3Par pos, float val, float valRange, RString ammo) override;
    float Audible() const override;
    float GetHidden() const override;

    float CollisionSize() const override;
    float VisibleSize() const override;
    Vector3 VisiblePosition() const override;
    Vector3 AimingPosition() const override;
    Vector3 CameraPosition() const override;

    Vector3 CalculateAimingPosition(Matrix4Par pos) const;
    Vector3 CalculateCameraPosition(Matrix4Par pos) const;

    float GetArmor() const override;
    float GetInvArmor() const override;

    void ResetMovement(float speed, int action = -1) override;

    const AnimationRTWeight& GetSelWeights(int level, int selection) const;
    const AnimationRTWeight& GetProxyWeights(int level, const ProxyObject& proxy) const;
    void AnimateMatrix(Matrix4& mat, int level, int selection) const override;

    void AnimateMatrix(Matrix4& mat, const AnimationRTWeight& wgt) const;
    void BlendMatrix(Matrix4& mat, const Matrix4& trans, float factor) const;

    Vector3 COMPosition() const override;
    Vector3 AnimatePoint(int level, int selIndex) const override;
    Matrix4 InsideCamera(CameraType camType) const override;
    Vector3 GetCameraDirection(CameraType cam) const override;
    // the camera's twist from the body as the body is now (the view held in the world)
    float CurrentCamTwist() const;
    Vector3 ExternalCameraPosition(CameraType camType) const override;
    Vector3 GetSpeakerPosition() const override;

    bool HasFlares(CameraType camType) const override;

    float TrackingSpeed() const override { return 150; }
    float OutsideCameraDistance(CameraType camType) const override { return 10; }

    float RifleInaccuracy() const;
    // how far his weapon rests on cover (_nearCover), 0 to 1: his sway goes over
    // to the rested one, not at once (the weapon jumped)
    float _coverRest = 0;
    // the gun's angles _gunTrans was last worked out for
    float _gunXDrawn = 0, _gunYDrawn = 0;
    void TraceMotion(const Vector3* gun, const Matrix4* frame) const;
    // a double magazine's weight on the sway, standing (WeaponHandling::DoubleMagazineSway)
    float DoubleMagazineSwayFactor(const WeaponType* weapon) const;

    bool IsVirtual(CameraType camType) const override;
    bool IsVirtualX(CameraType camType) const override;
    bool IsGunner(CameraType camType) const override;
    CursorMode GetCursorRelMode(CameraType camType) const override;
    void LimitCursor(CameraType camType, Vector3& dir) const override;
    void OverrideCursor(CameraType camType, Vector3& dir) const override;

    bool IsCommander(CameraType camType) const override;
    bool ShowAim(int weapon, CameraType camType) const override;
    bool ShowCursor(int weapon, CameraType camType) const override;

    int InsideLOD(CameraType camType) const override;
    void InitVirtual(CameraType camType, float& heading, float& dive, float& fov) const override;
    void LimitVirtual(CameraType camType, float& heading, float& dive, float& fov) const override;

    LSError Serialize(ParamArchive& ar) override;

    NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
    static NetworkMessageFormat& CreateFormat(NetworkMessageClass cls, NetworkMessageFormat& format);
    TMError TransferMsg(NetworkMessageContext& ctx) override;
    float CalculateError(NetworkMessageContext& ctx) override;

    void UnselectLauncher();
    void ProcessGetIn();

    USE_CASTING(base)
};

class Soldier : public Man
{
    typedef Man base;

  public:
    Soldier(VehicleType* name, bool fullCreate = true);
    ~Soldier() override;

    float GetFieldCost(const GeographyInfo& info) const override;
    float GetCost(const GeographyInfo& info) const override;
    float GetCostTurn(int difDir) const override;
    float GetTypeCost(OperItemType type) const override;
    float FireInRange(int weapon, float& timeToAim, const Target& target) const override;

    int MissileIndex() const;

    void AIFire(float deltaT);
    void AIPilot(float deltaT, SimulationImportance prec);
    void DisabledPilot(float deltaT, SimulationImportance prec);

    void JoystickPilot(float deltaT);
    void KeyboardPilot(float deltaT, SimulationImportance prec);
    void SuspendedPilot(float deltaT, SimulationImportance prec);

    void FakePilot(float deltaT);
    bool FireWeapon(int weapon, TargetType* target) override;
    void FireWeaponEffects(int weapon, const Magazine* magazine, EntityAI* target) override;

    void OnRecoilAbort() override;
    float GetRecoilFactor() const override;
    void OnRecoilStart(float recoilFactor) override;

    void Simulate(float deltaT, SimulationImportance prec) override;

    USE_CASTING(base)
};

} // namespace Poseidon
