#pragma once

#include <Poseidon/World/Entities/Weapons/BeltReloadRight.hpp>
#include <Poseidon/World/Entities/Weapons/BeltReloadHk.hpp>
#include <Poseidon/World/Entities/Weapons/WeaponHold.hpp>
#include <Poseidon/World/Entities/Weapons/PumpAction.hpp>
#include <Poseidon/World/Entities/Weapons/PistolAction.hpp>
#include <Poseidon/World/Entities/Weapons/RifleAction.hpp>
#include <Poseidon/World/Entities/Weapons/DoubleMagazine.hpp>
#include <Poseidon/World/Entities/Weapons/ScopeEyepiece.hpp>
#include <Poseidon/World/Entities/Weapons/PalmRest.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/IO/ParamFile/LocalizedString.hpp>
#include <Poseidon/World/Entities/Vehicles/Vehicle.hpp>
#include <Poseidon/World/Simulation/Animation/Animation.hpp>
#include <Poseidon/World/Entities/Weapons/WeaponHandling.hpp>


namespace Poseidon
{
enum AmmoSimulation
{ // basic ammo types
	AmmoNone,
	AmmoShotShell,
	AmmoShotMissile,
	AmmoShotRocket,
	AmmoShotBullet,
	AmmoShotIlluminating,
	AmmoShotSmoke,
	AmmoShotTimeBomb,
	AmmoShotPipeBomb,
	AmmoShotMine,
	AmmoShotStroke,
	AmmoShotLaser,
};

struct SoundProbab: public SoundPars
{
	float _probability;
};

class RandomSound
{
	AutoArray<SoundProbab> _pars;

	public:
	void Load( const ParamEntry &base, const char *name );
	const SoundPars &SelectSound( float probab ) const;
};

class AmmoType: public VehicleNonAIType
{
	typedef VehicleNonAIType base;

	public:
	float hit,indirectHit,indirectHitRange;
	// (its burst's look, bigger than its blast alone makes it: config explosionScale)
	float explosionScale = 1;
	// (a proximity fuze: on its way down it bursts this high over the ground, 0 none:
	// config proximityFuze, metres)
	float proximityFuze = 0;
	// (a missile not made for aircraft fired at one anyway, slower than this (m/s):
	// a tank gun's Svir at a hovering helicopter; config slowAirLock, 0 none)
	float slowAirLock = 0;
	float minRange,minRangeProbab;
	float midRange,midRangeProbab;
	float maxRange,maxRangeProbab;

	float invMidRangeMinusMinRange; // precalculated inverse
	float invMidRangeMinusMaxRange;

	float maxControlRange;
	float maneuvrability;
	float initTime;
	float thrustTime;
	float thrust;
	float sideAirFriction;
	// a missile's exhausts: exhausts[] = {x, y, z, dx, dy, dz, ...} in its own
	// frame (the TOW's and Shturm's two side nozzles, canted out), each its own
	// smoke and flame; none: one jet straight back from its tail
	AutoArray<Vector3> exhaustPos, exhaustDir;
	// (config launchSmoke: a cloud left where it was launched, thrown back behind
	// the launcher, as a two-jet missile's: the 9M31's off the BRDM's rails)
	bool launchSmoke = false;
	// its spin in flight (flightSpin, turns a second) and the spiral it flies
	// round its line (corkscrew m, corkscrewSpin turns a second): the Shturm's
	float flightSpin = 0, corkscrew = 0, corkscrewSpin = 0;
	// a wire-guided missile's weave off its line, sideways, up to this (m): the
	// TOW's, its gunner's corrections and the wire's (config wobble)
	float wobble = 0;

	float cost;
	float maxSpeed;
	float simulationStep;
	bool irLock;
	bool laserLock;
	bool airLock;
	bool manualControl;
	// MCLOS (the Malyutka's): the launcher's turret held still once it is
	// fired, the gunner's aim steering the missile alone
	bool mclos = false;
	bool explosive;

	Ref<Texture> _texture;
	AmmoSimulation _simulation;
	Ref<VehicleType> _cartridgeType;
	Ref<LODShapeWithShadow> _proxyShape; // proxy drawn on vehicle

	PackedColor _tracerColor;
	PackedColor _tracerColorR; // tracer color in realistic mode

	float audibleFire;
	float visibleFire;
	float visibleFireTime;
	// Shot (buckshot): this many bullets per round, spread about the aim by up
	// to pelletSpread radians (pellets=1: one bullet)
	int _pellets = 1;
	float _pelletSpread = 0;

	RandomSound _hitGround;
	RandomSound _hitMan;
	RandomSound _hitArmor;
	RandomSound _hitBuilding;

	SoundPars _soundFly;
	SoundPars _soundEngine;
	
	RString _defaultMagazine;
	
	AmmoType( const ParamEntry *name );

	void InitShape() override;
	void DeinitShape() override;

	void Load(const ParamEntry &par) override;

	const ParamEntry &ParClass() const {return *_par;}
	const ParamEntry &ParClass( const char *name ) const
	{
		return (*_par)>>name;
	}
};

class WeaponModeType : public RefCount
{
public:
	InitPtr<const ParamEntry> _parClass;
	Ref<const AmmoType> _ammo;
	LocalizedString _displayName;
	int _mult;
	int _burst;
	SoundPars _sound;
	bool _soundContinuous = false;
	float _reloadTime;
	float _dispersion;
	int _ffCount;
	RStringB _recoilName;
	bool _autoFire = false;
	float _gasEnergy = 0; // (a gas-regulated gun's setting, against its normal one: StoppageChance)
	// a burst fired as one (the AN-94's two rounds at 1,800 a minute: burstRecoilOnce): the gun
	// kicks once, as its last round leaves, and the rounds before fly along the first's line
	bool _burstRecoilOnce = false;
	// a gun that spins up before it fires: how long, and its motor's sounds then and
	// once it stops (spinUpTime, soundSpinUp, soundSpinDown)
	float _spinUpTime = 0;
	SoundPars _spinUpSound, _spinDownSound;
	// a looped burst's (soundContinuous) end: played once it stops, cut a shot's interval
	// after the last shot (soundTail; the PKM's echo)
	SoundPars _soundTail;
	float _aiRateOfFire;
	float _aiRateOfFireDistance;

	bool _useAction = false;
	RString _useActionTitle;

public:
	WeaponModeType();
	void Init(const ParamEntry &cls);
	const RStringB &GetName() const {return _parClass->GetName();}
	RStringB GetDisplayName() const {return _displayName;}
};

DECL_ENUM(ManAction) // enum is defined as Poseidon::ManAction (ManActs.hpp); keep the fwd-decl in Poseidon
class MagazineType : public RefCount
{
public:
	InitPtr<const ParamEntry> _parClass;
	int _scope;
	LocalizedString _displayName;
	RStringB _picName;
	RStringB _shortName;
	RStringB _nameSound;
	int _magazineType;
	int _maxAmmo;
	float _maxLeadSpeed;
	float _initSpeed;
	float _invInitSpeed;
	// Its rounds cycle the action only through a suppressor (subsonic loads,
	// cyclesSuppressedOnly=1): fired without one, each must be reloaded
	bool _cyclesSuppressedOnly = false;
	// The magazine whose ballistics the sights are zeroed for, fired from this
	// one (zeroAs: the weapon's regular rounds), or null for its own
	RStringB _zeroAs;
	float _value; // used in MP to decide which body to hide
	RefArray<WeaponModeType> _modes;
	// Its mode for a weapon's `mode` (fired from `muzzle`, null: none known): its own of that
	// number; one it has fewer of (a 20-round L1A1 magazine in the L2A1, set to automatic) the
	// weapon's own magazine's, else its last. Null if it has none.
	const WeaponModeType* ModeFor(int mode, const class MuzzleType* muzzle = nullptr) const;

	ManAction _reloadAction;
	mutable Ref<LODShapeWithShadow> _model;
	mutable AnimationAnimatedTexture _animFire;
	mutable int _modelRefCount;

	mutable Ref<LODShapeWithShadow> _modelMagazine;
	mutable int _magazineShapeRef;

	bool _useAction;
	RString _useActionTitle;
	
public:
	MagazineType();
	void Init(const char *name);
	const RStringB &GetName() const {return _parClass->GetName();}
	RStringB GetPictureName() const;

	void InitShape() const;
	void DeinitShape() const;

	void AmmoAddRef() const;
	void AmmoRelease() const;

	void InitMagazineShape() const;
	void DeinitMagazineShape() const;

	void MagazineShapeAddRef() const;
	void MagazineShapeRelease() const;

	LSError Serialize(ParamArchive &ar);
	static MagazineType *CreateObject(ParamArchive &ar);


	RStringB GetDisplayName() const {return _displayName;}
	RStringB GetNameSound() const {return _nameSound;}
};

class WeaponType;

class MuzzleType : public RefCount
{
public:
	InitPtr<const ParamEntry> _parClass;
	LocalizedString _displayName;
	float _magazineReloadTime;
	SoundPars _sound;
	SoundPars _reloadSound;
	SoundPars _reloadMagazineSound;
	// instead of that one, where the reload is seen (Man::ReloadInParts): the old
	// magazine out, the new one in (a launcher's barrel opened, its round in)
	SoundPars _magOutSound, _magInSound;
	// worked by the pump his left hand holds, after each shot (pumpAction; PumpAction.hpp)
	bool _pumpAction = false;
	SoundPars _pumpBackSound, _pumpForwardSound;
	float _reloadSoundDuration;
	float _reloadMagazineSoundDuration;
	float _aiDispersionCoefX;
	float _aiDispersionCoefY;

	bool _soundContinuous;
	bool _enableAttack;
	bool _optics;
	bool _showEmpty;
	bool _autoReload;
	bool _backgroundReload;
	bool _opticsFlare;
	bool _forceOptics;

	int _canBeLocked;
	int _primary;

	float _opticsZoomMin,_opticsZoomMax;
	float _distanceZoomMin,_distanceZoomMax;

	Ref<LODShapeWithShadow> _opticsModel;
	// a launcher's sight, one picture for each range it is set to (opticsRanges[],
	// modelOpticsRanges[]); empty for any other muzzle
	AutoArray<float> _opticsRanges;
	Ref<LODShapeWithShadow> _opticsRanged[8];
	LODShapeWithShadow* OpticsModelAt(float range) const;
	Ref<Texture> _cursorTexture;
	Ref<Texture> _cursorAimTexture;

	AnimationAnimatedTexture _animFire;

	Vector3 _muzzlePos, _muzzleDir;
	// a muzzle brake's side vents (memory points "smokeleft", "smokeright"): where
	// its smoke comes out unsuppressed, and which way (across the bore)
	AutoArray<Vector3> _ventPos, _ventDir;
	// its own modes' reports, by mode name (ModeSound)
	AutoArray<RString> _modeSoundName;
	AutoArray<SoundPars> _modeSound;
	Vector3 _cartridgeOutPos, _cartridgeOutVel;
	int _cartridgeOutPosIndex, _cartridgeOutEndIndex;

	int _nModes;
	RefArray<MagazineType> _magazines;
	Ref<MagazineType> _typicalMagazine;

public:
	MuzzleType();
	// the report its own config gives a firing mode (by name), if any
	const SoundPars* ModeSound(const char* mode) const;
	~MuzzleType() override;

	void Init(const ParamEntry &cls, const WeaponType *weapon);
	void InitShape(const WeaponType *weapon);
	void DeinitShape();

	bool CanUse(const MagazineType *type) const;

	const RStringB &GetName() const {return _parClass->GetName();}
	RStringB GetDisplayName() const {return _displayName;}
};

#define MaskSlotPrimary			0x00000001	// primary weapons
#define MaskSlotSecondary		0x00000010	// secondary weapons
#define MaskSlotItem				0x00000F00	// items
#define MaskSlotBinocular		0x00003000	// binocular
#define MaskHardMounted			0x00010000	// hard mounted
#define MaskSlotHandGun			0x00000002	// hand gun
#define MaskSlotHandGunItem	0x000000E0	// hand gun magazines

inline int GetItemSlotsCount(int slots)
{
	return (slots & MaskSlotItem) >> 8;	// =  / 0x0100 
}

inline int GetHandGunItemSlotsCount(int slots)
{
	return (slots & MaskSlotHandGunItem) >> 5;	// =  / 0x0020
}

class WeaponType : public RefCount
{
public:
	InitPtr<const ParamEntry> _parClass;
	int _scope;
	LocalizedString _displayName;
	RStringB _picName;
	Ref<Texture> _picture;
	int _weaponType;
	bool _shotFromTurret;
	bool _canDrop;
	float _dexterity;
	float _value; // used in MP to decide which body to hide
	RefArray<MuzzleType> _muzzles;

	// Weight-driven aiming: floating zone, follow speed and sway.
	WeaponHandling::HandlingClass _handling;
	// (kg, loaded, its attachments on it: its inertia and breathing sway)
	float _weight = 4;
	float _balance = WeaponHandling::UsualBalance; // (m: WeaponHandling::Quickness)
	bool _steadied = false;                        // (by a foregrip)
	bool _bipod;
	// Carried by a soldier (primary or hand gun): its spread is tuned in WeaponHandling.
	bool _handheld;
	// its sights set for range by the player (sightRangeMax in config: the
	// longest, in metres; 0 not adjustable)
	float _sightRangeMax = 0;
	// the only settings its sights have (sightRanges[], metres, increasing; the
	// AKS-74U's flip sight: 200 and 400), or none: every 100 m to the longest
	AutoArray<float> _sightRanges;

	// Attachments (a weapon class per combination; see partSelections):
	// suppressed=1: a quiet shot (AI hear it only close by) and no muzzle flash;
	// recoilAutoCoef: recoil on full auto times this (a foregrip); doubleMagazine=1:
	// two magazines clamped together, every second reload a quick flip
	// (and heavier: WeaponHandling::DoubleMagazineSway, its weight);
	// laser=1: an IR laser (PEQ-2), seen only through night vision.
	bool _suppressed;
	bool _autoFirst = false; // taken up on full auto (autoFirst=1)
	float _recoilAutoCoef;
	// sway and recoil when not resting on its bipod (an attachment's weight or grip)
	float _handheldSwayCoef = 1, _handheldRecoilCoef = 1;
	float _proneSwayCoef = 1; // (prone, not on a bipod: a long magazine on the ground)
	// a bolt action fed from a box magazine (the L96A1's): reloaded as a rifle is, its bolt
	// worked after if the chamber was empty; its handle lifted this much (rad)
	bool _boltMagazine = false;
	float _boltLift = 1.5707963f;
	// a bipod gun whose left hand goes back under the stock while it is on the bipod, as a
	// machine gun's (the L2A1's, the LSW's), round a grip there if it has one (its point)
	bool _stockHold = false;
	RString _stockGripPoint;
	// prone, this much higher again than WeaponHold::Up (m; the L2A1, HK21 sat low on the shoulder)
	float _proneUp = 0;
	bool _doubleMagazine;
	bool _laser;
	// where its laser comes out (the model's LaserOrigin point; else the muzzle)
	mutable Vector3 _laserPos;
	mutable bool _hasLaserPos = false;
	// flashlight=1/2/3: a flashlight on its rail (in the PEQ-2's place):
	// white, red, or infrared (seen only through night vision); on with the
	// lights key, from the model's Flashlight_Origin point (else the muzzle)
	int _flashlight = 0;
	mutable Vector3 _flashlightPos;
	mutable bool _hasFlashlightPos = false;

	mutable Ref<LODShapeWithShadow> _model;
	// forward of where the soldier's hand proxy puts it (m): the Russian pistols
	float _handForward = 0;
	// its bolt catch (memory point "bolt_catch", the M4's and M16's): struck with
	// the left hand after an empty magazine's change (Man::SimulateGesture)
	mutable bool _hasBoltCatch = false;
	// its magnified scope's eyepiece (ScopeEyepiece), and the way back along the bore
	// (_scopeRadius 0: it has none)
	mutable Vector3 _scopeEyepiece = VZero, _scopeBack = VZero;
	mutable float _scopeRadius = 0, _scopeRing = 0, _scopeGlass = 0;
	mutable float _scopeShadowBy = 1, _scopeMoveBy = 1; // (ScopeEyepiece::Look)
	void FindScopeEyepiece() const;
	// binoculars: their rear, where the eye is (ScopeEyepiece::FindBinocularRear; across 0:
	// not found)
	mutable Vector3 _binocularRear = VZero;
	mutable float _binocularAcross = 0;
	void FindBinocularRear() const;
	// carried and used as the binoculars are (config binocular: the gr tool's laser devices),
	// of one eyepiece (opticsMonocular)
	bool _binocularLike = false, _opticsMonocular = false;
	// a laser rangefinder's reach (m; 0: none) and its readout, its middle above the aim and
	// its height (mrad; config laserRangeMax, laserReadout[])
	float _laserRangeMax = 0, _laserReadoutAt = 0, _laserReadoutHeight = 0;
	mutable Vector3 _boltCatch = VZero;
	SoundPars _boltCatchSound; // (or the handle's, racked)
	SoundPars _drawSound; // (a pistol out of its holster: drawSound)
	// or its bolt handle, racked with the right hand: the tip of it (memory point
	// "bolt_handle_tip") and the way back along the bore; the part "bolt_handle"
	// goes with it (ShiftBoltHandle)
	// (_boltHandleOver: pulled by the left hand over the top, OverTop)
	// (_opticFitted: an optic on it, over such a handle: OverTop::Round)
	// (_boltStaysBack: held back by an empty magazine, let go by a tug: "bolt_stays_back")
	mutable bool _boltHandleOver = false, _opticFitted = false, _boltStaysBack = false;
	// (an upright handle, taken in the fist as it stands: "bolt_handle_upright")
	mutable bool _boltHandleUpright = false;
	float _leftHandBack = 0; // the left hand further back along it (ShortFront)
	float _leftHandDrop = 0; // or lower, under a magazine along its barrel (the Bizon's)
	float _feedCoverAngle = 0; // how far its feed cover opens (feedCoverAngle, degrees; 0: BeltReload's)
	mutable bool _hasBoltHandle = false;
	mutable Vector3 _boltHandleTip = VZero, _boltHandleBack = VZero;
	mutable float _boltHandleTravel = 0.09f; // metres (point "bolt_handle_rear": the tip all the way back)
	mutable bool _boltHandleShifted = false;
	void ShiftBoltHandle(LODShape* shape, int level, float pulled) const;
	// a pistol's slide ("slide", slideTravel metres back) and hammer ("hammer", about
	// the point "hammer_axis", hammerAngle degrees back as cocked), its magazine's way
	// out of the grip ("magazine_top" to "magazine_foot"), and a fire selector
	// ("fire_selector", about "selector_axis", selectorAngles[] degrees up from its
	// place in the model: safe, automatic, single): PistolAction
	mutable bool _hasSlide = false, _hasHammer = false, _hasSelector = false;
	mutable Vector3 _hammerAxis = VZero, _selectorAxis = VZero, _magazineWay = VZero;
	// (and a barrel that tilts as the slide unlocks: "pistol_barrel", about "barrel_pivot")
	mutable bool _hasBarrelTilt = false;
	mutable Vector3 _barrelPivot = VZero;
	float _slideTravel = PistolAction::Travel, _hammerAngle = 0;
	float _selectorAngles[PistolAction::Selects] = {0, 0, 0};
	SoundPars _selectorSound; // (a mode switch's click, with or without the part)
	// (`slide` metres back; the angles in radians, from the model's)
	void PoseAction(LODShape* shape, int level, float slide, float hammer, float selector) const;
	// or a bolt that goes back alone, its charging handle still (the part "bolt", from
	// "bolt_front" to "bolt_rear"; held back by an empty magazine), and the cover over its
	// port (the part "dustcover", about "dustcover_axis"): RifleAction
	mutable bool _boltAlone = false, _hasDustCover = false;
	// a rifle grenade on its muzzle (the SA80's "riflegrenade"): shown while its launcher is loaded
	mutable bool _hasRifleGrenade = false;
	mutable float _boltAloneTravel = 0;
	mutable Vector3 _dustCoverAxis = VZero;
	// (`back` metres; `open` 0 to 1)
	void PoseRifleAction(LODShape* shape, int level, float back, float open, float handle) const;
	// or a charging handle at its rear (the M4's: the part "cockinghandle"), pulled by the
	// left hand from "charging_handle_tip" to "charging_handle_rear"; and whether its
	// stoppages are cleared by hand (config clearStoppage): StoppageClear
	mutable bool _hasChargingHandle = false;
	mutable bool _buffered = false; // (its model's vertex buffers seen to: ShowParts)
	mutable Vector3 _chargingTip = VZero;
	mutable bool _chargingSide = false; // (out of the left side at the bore's height: StoppageClear::Side)
	mutable float _chargingTravel = 0.07f;
	bool _clearStoppage = false;
	// rounds it fires on average between stoppages, clean and cool ("stoppageRounds";
	// 0: none). StoppageChance raises it in use.
	float _stoppageRounds = 0;
	// how quickly it heats and fouls against the others' 1 ("heatRate", "foulRate": 12-25)
	float _heatRate = 1, _foulRate = 1;
	// the heat its rounds cook off at ("cookOffHeat"; 0: they never do), and whether it fires
	// from an open bolt ("openBolt"): CookOff
	float _cookOffHeat = 0;
	bool _openBolt = false;
	// or a cocking handle that locks back (CockingHandle: the MP5's), slapped to
	// let the bolt go (its point "bolt_catch" too): "cocking_front", "cocking_rear"
	mutable bool _hasCocking = false, _cockingDrawn = false;
	mutable Vector3 _cockingFront = VZero, _cockingRear = VZero;
	void DrawCocking(LODShape* shape, int level, float drawn) const;
	// or a bolt action (BoltAction.hpp): the part "bolt", with the points
	// "bolt_axis" and "bolt_knob"; and its sounds in a reload
	mutable bool _hasBolt = false, _boltTurned = false;
	mutable Vector3 _boltAxis = VZero, _boltKnob = VZero;
	SoundPars _boltOpenSound, _boltCloseSound, _boltRoundSound;
	// (`slid`: the bolt's end cap's, along with it but not turned: "bolt_slide")
	void TurnBolt(LODShape* shape, int level, const Matrix4& moved, const Matrix4& slid) const;
	// or a grenade launcher under it, loaded by hand (LauncherReload.hpp; the owner
	// 12-13, the M203): its barrel slides forward ("...m203_barrel"), its leaf
	// sight stands up while it is the one to fire ("...leafsight", else folded
	// back), and the round and the spent case in its breech ("m203_round",
	// "m203_round_casing", in their place with the barrel shut). Model space: the barrel's ends, its underside, the round's
	// middle, the sight's hinge; the spent case's thing (CfgVehicles)
	mutable bool _launcherFound = false, _hasLauncher = false;
	mutable Vector3 _launchRear = VZero, _launchHold = VZero, _launchRound = VZero, _launchHinge = VZero;
	// (one that swings out to the side instead, the AG36's: about "launcher_pivot")
	mutable bool _launchSwings = false;
	mutable Vector3 _launchPivot = VZero;
	// (or one loaded from its muzzle, the GP-25 ("gp25", shown): the middle of its muzzle, model space)
	mutable bool _launchMuzzle = false;
	mutable Vector3 _launchFront = VZero;
	mutable Vector3 _launchGrip = VZero; // (and its grip: the low middle of its rear, where "gl_grip" would be)
	mutable Ref<VehicleType> _launchCasing;
	// the spent case it throws out, not its ammunition's (CfgWeapons cartridge: a
	// pistol's; the ammunition is shared with rifles)
	mutable Ref<VehicleType> _cartridgeType;
	void FindLauncher() const;
	// or a belt gun with a feed cover that opens (BeltReload.hpp; the owner 12-15, the
	// M240): the part "feedcover" about the memory point "feedcover_hinge", its
	// sight ("att_optic...") with it, its box ("ammo_pouch...") and rounds in his
	// hand; and the sounds of it
	mutable bool _beltFound = false, _hasFeedCover = false, _beltMoved = false;
	// (the PKP's: its sights ("sight_...") and their bracket's top ("sightmounttop") swung out
	// of the cover's way about "sightmounthinge", along the gun, by sightSwingAngle degrees to
	// the hinge's side, the owner 12-31; BeltReload::SightSwing)
	mutable bool _sightSwings = false;
	mutable Vector3 _sightHinge = VZero, _sightAxis = VZero;
	float _sightSwingAngle = 100;
	mutable std::vector<int> _swingParts;
	mutable BeltReload::Place _beltPlace;
	mutable int _beltBoxKind = 0; // (its box's part: PartPouch, or PartAmmoBox the M249's)
	// (or the HK21's: its cover hinged at the front with the box on it, the belt's tab
	// "belt_tab", the HK slap after: BeltReloadHk.hpp)
	mutable bool _beltHk = false;
	mutable BeltHk::Extra _beltHkPlace;
	mutable bool _takesMagazines = false; // (another weapon's too: PartSpareMagazine)
	SoundPars _beltCockSound, _coverOpenSound, _coverShutSound, _beltBoxSound, _beltLinkSound;
	void FindFeedCover() const;
	// a heat shield over its barrel, fitted (the owner 12-18: less heat haze over
	// it): a shown part named "...heatshield..." (the M249's BarrelHeatShield),
	// or the M60's standard barrel, whose shield is part of it
	mutable int _heatShieldFound = -1;
	bool HeatShielded() const;
	// whether its bolt handle goes with the bolt as it fires (not a belt gun's, nor the
	// one over the Uzi, whose magazine is in its grip)
	bool HandleReciprocates() const {return _hasBoltHandle && _leftHandBack <= 0 && !HasFeedCover();}
	bool HasFeedCover() const {FindFeedCover(); return _hasFeedCover;}
	bool HasLauncher() const {FindLauncher(); return _hasLauncher;}
	bool HasMuzzleLoader() const {FindLauncher(); return _launchMuzzle;}
	void FindMuzzleLoader() const;
	// A pistol's slide's rear, the middle of its top there (where the left hand pinches it to clear
	// a stoppage), found once from its part.
	Vector3 SlideGrip() const;
	mutable Vector3 _slideGrip = VZero;
	mutable bool _slideGripFound = false;
	// a grenade launcher fitted under it, its second muzzle (M203Muzzle: the M203s, AG36; or one
	// of the GrenadeLauncher class, the GP-25s' GrenadesMuzzle, which was missed, and the
	// Russians' hands never went to its grip, the owner 12-26; not a rifle grenade's)
	bool HasUnderLauncher() const;
	mutable int _underLauncher = -1; // (found once: -1 not yet)
	bool FindUnderLauncher() const;
	// a launcher carried collapsed until it is first in his hands (Man::LauncherModel)
	mutable Ref<LODShapeWithShadow> _modelCollapsed;
	mutable AnimationAnimatedTexture _animFire;
	mutable int _shapeRef;

	mutable AnimationRotation _revolving;

	// The model's parts this weapon is not fitted with, hidden: partSelections[]
	// names every part a weapon of this model can show or hide (its attachments),
	// hiddenSelections[] those this one hides. The model is shared by all the
	// classes of a family, so the parts are set each time it is drawn (ShowParts).
	mutable AutoArray<AnimationSection> _parts;
	mutable AutoArray<int> _partHidden;
	// what decides when a part shows, by its name (ShowParts): PartBipodFolded and
	// PartBipodOpen a bipod's legs ("bipod...", "bipod...open"; its base stays),
	// PartPouch an ammunition pouch, put away on reloading ("ammo_pouch..."),
	// PartRound + N the Nth round of a belt or magazine, shown while N or more
	// are left ("roundN") and the weapon's own belt is in; PartAmmoBox its belt's
	// box ("ammobox..."), PartSpareMagazine a magazine it can take instead
	// ("emergencymag..."), each shown with what is loaded; PartModeSwitch a
	// switch showing a firing mode ("gasselector<mode>": `_partMode`, lower
	// case); PartMagazine a magazine, taken out on reloading ("magazine...",
	// "..._mag"; the belt's box and a spare magazine likewise); PartPlain any other
	// (a loaded weapon's reload, loadSequence: PartVenturiClosed and PartVenturiOpen
	// its venturi, "venturiclosed", "venturiopen"; PartCasing its spent case,
	// "casing"; and its roundN the new round's Nth place going in: AnimateLoad;
	// PartChargingForward and PartChargingRear a charging handle forward and
	// pulled back on reloading, "charginghandleforward", "charginghandlerear":
	// with one, the magazine is out only after the handle is back, and in again
	// before it goes forward). A double magazine in two positions, the first or
	// the second of the pair in the well ("..._position1", "..._position2"):
	// PartMagazineFirst and PartMagazineSecond, a PartMagazine each, the one shown
	// as the pair was last turned (magazineFlipped)
	// (a part less than 0: a belt's Nth empty link, "linkN", there once N rounds of it
	// are fired; PartLinkPort the cover over their way out, "linkportcover", open)
	// (PartFeedCover a belt gun's feed cover, "feedcover", and PartCoverSight the
	// sights on it, "att_optic...": MoveBelt)
	// (PartRound last: a kind past it is the Nth round, hidden once fewer are loaded)
	enum {PartPlain, PartFeedCover, PartCoverSight, PartBipodFolded, PartBipodOpen, PartPouch, PartAmmoBox, PartSpareMagazine, PartModeSwitch, PartMagazine, PartVenturiClosed, PartVenturiOpen, PartCasing, PartChargingForward, PartChargingRear, PartMagazineFirst, PartMagazineSecond, PartBoltHandle, PartBolt, PartBoltSlide, PartLaunchBarrel, PartLaunchSight, PartLaunchRound, PartLaunchCase, PartRifleGrenade, PartPump, PartSlide, PartHammer, PartSelector, PartDustCover, PartChargingHandle, PartLinkPort, PartChargingOpen, PartBeltTab, PartPistolBarrel, PartRound};
	mutable AutoArray<int> _partKind;
	// where a magazine is held (model space) and half its thickness there
	struct MagazineHold {Vector3 spot = VZero; float half = 0.01f;};
	mutable bool _magazinesFound = false; // FindMagazines
	mutable DoubleMagazine::Move _doubleMagazineMove;
	mutable MagazineHold _magazineHold[2];
	// a vertical foregrip's middle where the hand is round it (model space)
	mutable bool _hasForegrip = false;
	mutable Vector3 _foregrip = VZero;
	// one that is part of its barrel (foregripPoint: the memory point the hand holds
	// it at), its top this far ahead of its foot (foregripLean, degrees)
	RString _foregripPoint;
	float _foregripLean = 0;
	bool HasForegrip() const {FindMagazines(); return _hasForegrip;}
	// The underside of its fore-end along the bore (PalmRest): of the rifle's own parts, and of
	// all it is fitted with (its launcher's too); the bore's line, to the right of the origin
	mutable bool _palmFound = false;
	mutable PalmRest::Profile _palmBare, _palmFitted;
	mutable float _palmSide = 0;
	mutable float _palmLower = 0; // (metres more under it: PalmRest::SilencedLower for the AS Val and VSS)
	mutable float _palmOut = 0;   // (and out to the left: PalmRest::ShieldOut, the M4 and M16A4)
	void FindPalmRest() const;
	mutable bool _stockFound = false;
	mutable WeaponHold::Stock _stock;
	float _underStockRaise = 0; // (m: a stock higher than the one the model's point is for)
	// a pump under it (PumpAction): where the hand is round it, half its thickness
	mutable bool _hasPump = false, _pumpMoved = false;
	mutable Vector3 _pump = VZero;
	mutable float _pumpHalf = 0;
	bool HasPump() const {FindMagazines(); return _hasPump;}
	void FindPump() const;
	mutable AutoArray<MagazineHold> _partMagazineHold; // each magazine part's own (half < 0: no magazine)
	RString ShownMagazine(const RString &loaded) const; // ";class;" whose part shows with that one loaded
	mutable bool _magazineShifted = false; // (ShiftMagazine has it out of its place)
	mutable AutoArray<RString> _partMode;
	// the magazine classes a part is (partMagazines[]: part, class, part, class...;
	// here ";class;class;", lower case, "" for a part that is none): shown only
	// with one of them loaded (with none of the parts' loaded, the weapon's own
	// first magazine's), and taken out on reloading
	mutable AutoArray<RString> _partMagazines;
	// The barrel (part "barrel"), kicked back on each shot (barrelRecoil metres,
	// back in place in barrelReturn seconds): towards the breech, from the muzzle
	mutable AnimationSection _barrel;
	mutable Vector3 _barrelBack;
	// a belt's round parts from the feed outward (round4, round5...: ShiftBelt)
	mutable AutoArray<const Animation *> _beltRounds;
	mutable AutoArray<const Animation *> _beltLinks; // (and its links: link1, link2...)
	float _barrelRecoil = 0, _barrelReturn = 0.1f;
	// how far (degrees) each shot throws the aim to one side or the other
	// (recoilShiftSide; the rifle twisting under a heavy recoil)
	float _recoilShiftSide = 0;
	// (the impulse of its round, N s, and its design's kick up and to the side: recoilImpulse,
	// recoilDesignUp, recoilDesignSide; 0: not known, the stock way. RecoilUp, RecoilSide)
	float _recoilImpulse = 0, _recoilDesignUp = 1, _recoilDesignSide = 1;
	bool _recoilShiftSideBipodSet = false;
	float RecoilUp() const;
	float RecoilSide(bool bipod) const;
	float _recoilShiftSideBipod = 0; // (the same on its open bipod: recoilShiftSideBipod, else half)
	// and in any direction, up, down or aside (recoilShiftAny, degrees; the HK51: the owner 12-27)
	float _recoilShiftAny = 0;
	// a heavy weapon (the machine guns, the M82; config heavySway): its sway
	// standing kept at WeaponHandling::HeavyStandingSway
	bool _heavySway = false;
	// A weapon loaded at its breech (the Carl Gustav, loadSequence=1): in its
	// reload the venturi opens (the closed one turned venturiAngle radians about
	// "osa venturi"), the spent case slides out ("casing start" to "casing end"),
	// the new round goes in (round1 to round4), the venturi closes (AnimateLoad)
	bool _loadSequence = false;
	float _venturiAngle = 0;
	mutable AnimationRotation _venturi;
	mutable Vector3 _casingOut;
	mutable int _casingPart = -1;
	// the spent case thrown out (CfgVehicles loadCasing: a thing falling to the
	// ground) from "casing start", along to "casing end"; none: it slides out
	mutable Ref<VehicleType> _loadCasing;
	mutable Vector3 _casingStart;
	// the new round's places, round1 to round4 ("load roundN": its origin and
	// two axes), the seated round (round4, `_seatPart`) slid through them
	mutable Vector3 _loadFrames[4][3];
	mutable bool _loadFramesValid = false;
	mutable int _seatPart = -1;

public:
	WeaponType();
	void Init(const char *name);
	const RStringB &GetName() const {return _parClass->GetName();}
	bool IsBinocular() const;
	// The live handling tuning for this weapon (its own row, or its class's).
	WeaponHandling::ClassTuning HandlingParams() const {return WeaponHandling::ForWeapon(_handling, GetName(), _weight, WeaponHandling::Quickness(_balance, _steadied));}
	WeaponHandling::Kick RecoilKick() const {return WeaponHandling::KickOf(_weight, _steadied);}
	// a machine gun: its stock held while its bipod stands on something (WeaponHold)
	bool IsMachineGun() const {return _handling == WeaponHandling::HandlingClass::MachineGun || (_bipod && _autoFirst);}
	bool HoldsStock() const {return IsMachineGun() || (_bipod && _stockHold);}
	const WeaponHold::Stock& HeldStock() const;
	RStringB GetPictureName() const;
	Texture *GetPicture() const {return _picture;}

	RStringB GetDisplayName() const {return _displayName;}

	LSError Serialize(ParamArchive &ar);
	static WeaponType *CreateObject(ParamArchive &ar);

	void ShapeAddRef() const;
	void ShapeRelease() const;
	void InitShape() const;
	void DeinitShape() const;
	// How the weapon is: its bipod, the rounds in its magazine (-1: not known,
	// every round shown), being reloaded.
	struct PartState
	{
		bool bipodOpen = false;
		int ammo = -1;
		bool reloading = false;
		bool foreignMagazine = false; // another weapon's magazine in it (an M249's STANAG)
		RString mode;                 // its firing mode's name, lower case ("": not known)
		RString magazine;             // the magazine's class in it, lower case ("": not known)
		float loadProgress = -1;      // a loaded weapon's reload, 0 to 1 (-1: none): loadSequence
		float reloadPhase = -1;       // how far his reload animation is, 0 to 1 (-1: none, or not known)
		// its magazine taken out and put in by his hand (ShiftMagazine): shown all
		// through the reload but while it is away
		bool magazineByHand = false, magazineAway = false;
		// a cocking handle worked by hand, in an empty reload: 1 in its notch, 0
		// not (-1: one without its points, back all through any reload)
		int cockingBack = -1;
		// and folded out of its rest, in his hand (a G3's: "charginghandleopen", shown
		// in the forward one's place while it is)
		bool cockingOpen = false;
		// the HK21's belt's tab, threaded (BeltHk::TabShown) and how it has moved
		bool tabShown = false;
		Matrix4 tabMoved = MIdentity;
		// a launcher under it (HasLauncher): its barrel forward (metres), its sight
		// up (0 to 1), its round there and where his hand has it
		// (loaded or in his hand: else not there; its spent case from the shot until
		// it falls out as the barrel clears it)
		float launchSlid = 0, launchSight = 0;
		bool launchRound = false, launchCase = false;
		Matrix4 launchRoundMoved = MIdentity;
		// a belt gun reloaded by hand (HasFeedCover): its cover's angle, how its box
		// is moved, and its rounds
		bool beltByHand = false, boxShown = true;
		float coverAngle = 0;
		Matrix4 boxMoved = MIdentity;
		BeltReload::Round rounds[BeltReload::Most + 1];
		// a belt that stays in one piece: its empty links that are out of the gun, how
		// far they have slid from it (places: the belt fired), each as a reload has it,
		// and the cover over their way out, open
		int links = 0;
		float linksFallen = 0;
		BeltReload::Round link[BeltReload::Links + 1];
		bool portOpen = false;
		float pumpBack = 0; // its pump drawn back, 0 to 1 (HasPump)
		bool magazineFlipped = false; // its double magazine the other way round (the second one in)
	};
	// Shows this weapon's parts in its model and hides the others (every LOD).
	void ShowParts(const PartState &state) const;
	void MovePump(const PartState &state) const;
	void MoveBelt(const PartState &state) const; // (its cover, box and rounds, of it)
	void MoveLauncher(const PartState &state) const; // (its launcher's parts, of it)
	// how its launcher's barrel is moved, `slid` metres open (LauncherReload::Travel: all the way)
	Matrix4 LauncherOpened(float slid) const;
	// The barrel moved as it is `sinceShot` seconds after a shot (in `level`).
	void KickBarrel(LODShape *shape, int level, float sinceShot) const;
	// its magazine moved out of its place (model space), in `level`
	void ShiftMagazine(LODShape *shape, int level, const Matrix4 &moved) const;
	bool HasMagazinePart() const; // a magazine of its own, fitted
	// How its double magazine goes from its first position to its second (model
	// space; not found: the model has not the two).
	const DoubleMagazine::Move &DoubleMagazineMove() const;
	// Where the magazine it has in is held: its middle MagazineGripHeight above
	// its foot, there `half` as thick (a double one's second position: `second`)
	// (one of several it can take, each a part: that of the one `loaded`, its class
	// in lower case; the RPK's hand had been as far out as its drum's side, 12-13)
	const MagazineHold &HoldOfMagazine(bool second, const RString &loaded) const;
	static constexpr float MagazineGripHeight = 0.035f;
	void FindMagazines() const; // (both, from the model, once)
	// its belt's rounds pulled one round towards the feed by a shot (sinceShot
	// seconds ago; less than 0: none), over BeltPullTime (Poseidon::ShiftBelt)
	// and its rounds and links thrown up by the last `shots`, in a wave from the feed
	// down; an empty belt `fallen` places out of the gun
	void ShiftBelt(LODShape *shape, int level, float sinceShot, const BeltReload::Shots &shots, float fallen) const;
	// a loaded weapon's venturi and spent case as they are `progress` through
	// its reload (0 to 1; -1: none, closed), in `level`
	void AnimateLoad(LODShape *shape, int level, float progress) const;
	bool LoadSequence() const {return _loadSequence;}
	// its spent case's thing (null: none), where it leaves the model and its way
	// out (model space), and how far through the reload it is thrown
	VehicleType *LoadCasing() const {return _loadCasing;}
	Vector3 CasingStart() const {return _casingStart;}
	Vector3 CasingOut() const {return _casingOut;}
	static float LoadEjectProgress();
};

const WeaponType *FindBinocularWeapon(const RefArray<WeaponType> &weapons);

typedef BankInitArray<MagazineType> MagazineTypeBank;
typedef BankInitArray<WeaponType> WeaponTypeBank;

extern MagazineTypeBank MagazineTypes;
extern WeaponTypeBank WeaponTypes;

// One of the mod's own sounds heard by the player (CfgGRBullets `entry`[] = {file, volume,
// pitch}: nvgOn, nvgOff, crateOpen); nothing if the mod has none.
void PlayGRSound2D(const char* entry);

} // namespace Poseidon
namespace Poseidon::Foundation {
    template class Ref<WeaponModeType>;
    template class Ref<MuzzleType>;
    template class Ref<WeaponType>;
} // namespace Poseidon::Foundation

