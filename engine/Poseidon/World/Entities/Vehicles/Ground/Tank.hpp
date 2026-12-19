#pragma once

#include <Poseidon/World/Entities/Vehicles/TankOrCar.hpp>
#include <Poseidon/World/Entities/Weapons/Shots.hpp>

#include <Poseidon/IO/ParamFile/ParamFile.hpp>

namespace Poseidon
{
class TankType: public TankOrCarType
{
	typedef TankOrCarType base;
	friend class Tank;
	friend class TankWithAI;

	protected:
	Point3 _leftLightPos,_rightLightPos;
	Vector3 _leftLightDir,_rightLightDir;
	
	Point3 _gunnerPilotPos; // camera position - gunner view

	Point3 _missilePos,_missileDir; // missile position and direction
	//Point3 _shellPos,_shellDir; // shell position and direction
	Point3 _gunPos,_gunDir; // to do: gun position and direction

	Vector3 _cargoLightPos;	// light in cargo

	TurretType _mainTurret;
	TurretType _comTurret;
	// (the M1A2's CITV, on the main turret, turning on its own: config CitvTurret)
	TurretType _citvTurret;
	bool _hasCitv = false;

	Indicator _radarIndicator;
	Indicator _turretIndicator;
	IndicatorWatch _watch;
	

	// some tanks have observer turret mounted on the main turret
	// while some not
	bool _comTurretOnMainTurret;

	AnimationUV _leftOffset,_rightOffset;
	//Ref<Texture> _trackStill,_trackMove;
	//Animation _hatch, _hatch2;
	Hatch _hatchDriver, _hatchCommander, _hatchGunner;

	AnimationAnimatedTexture _animFire;
	// The barrel recoiling when the machine gun fires: the selection named by
	// barrelRecoilSelection slides barrelRecoil m back along the bore and
	// returns in barrelRecoilTime s (none: no such selection or no distance).
	Animation _barrelRecoil;
	float _barrelRecoilDistance = 0;
	// A missile launcher elevating on its own (the M6's Stinger pod): the
	// selection "launcher" on the turret, elevated about the model's x axis
	// through the memory point "osa launcher"; raised to the gun's elevation
	// while a missile is the weapon selected, stowed otherwise (config
	// launcherStowed, degrees up); its missiles fired in turn from the memory
	// points "stinger1", "stinger2".. (a full magazine's first from the first)
	Animation _launcher;
	bool _hasLauncher = false;
	Vector3 _launcherAxis = VZero;
	float _launcherStowed = 0;
	AutoArray<Vector3> _missileStations;
	float _barrelRecoilTime = 0.1f;
	// A howitzer's breech (the M198's): the selection "breech" back with the
	// barrel (barrelRecoil), held back breechHold s after the barrel returns,
	// then forward over breechReturn s
	Animation _breech;
	bool _hasBreech = false;
	float _breechHold = 0.6f, _breechReturn = 0.5f;
	// Its pistons (equilibrators): "piston_inner" on the gun's frame, "piston_outer"
	// on the traverse, each turning about its own end (memory points
	// "piston_inner_axis", "piston_outer_axis") to stay on the line between them
	Animation _pistonInner, _pistonOuter;
	bool _hasPistons = false;
	Vector3 _pistonInnerAxis = VZero, _pistonOuterAxis = VZero;
	// (the commander's machine gun's barrel, reciprocating with each shot: config
	// commanderBarrelRecoil (metres), commanderBarrelRecoilTime, the selection "barrel")
	Animation _comBarrel;
	float _comBarrelDistance = 0, _comBarrelTime = 0.06f;
	// A belt's rounds (selections round1, round2...: from the feed outward),
	// pulled one round towards the feed by each shot (Poseidon::ShiftBelt)
	AutoArray<AnimationSection> _beltRounds;
	AutoArray<int> _beltRoundNumber; // (its N, for each)
	// its belt's box ("ammobox"), hidden while a box is changed, and the
	// belt's rounds as the belt runs out (roundN while N or more are left)
	AnimationSection _ammoBox;
	// a launcher loaded round by round (the TOW): its bridge clamp opened
	// ("lock_open" shown, "lock_closed" hidden) while a round is changed; the
	// spent one (the selection "load_round") thrown out (config loadCasing, a
	// thing), then the new one slid in along the bore its own length, the clamp
	// closed again
	AnimationSection _loadLockOpen, _loadLockClosed, _loadRound;
	// (the TOW's fired missile's tube, in the launcher from the shot till it is
	// thrown out at the change: "fired_round")
	AnimationSection _loadFired;
	// (the Fagot's: the new round as it is carried, its front closed,
	// "load_round_closed": shown sliding in instead of "load_round", which
	// shows once it is seated)
	AnimationSection _loadRoundClosed;
	// the spent case thrown to the side (config loadCasingSide: 1 the right,
	// -1 the left; 0 back over the tripod, the TOW's)
	int _loadCasingSide = 0;
	float _loadRoundLength = 0;
	Vector3 _loadRoundCentre = VZero;
	// a mortar (config dropFireDelay, s): fired, a round dropped down the tube
	// tail first and the shot that long after; the dropped round shown sliding
	// in at the muzzle, the selection dropRounds[] gives for the magazine loaded
	// (pairs: magazine, selection)
	float _dropFireDelay = 0;
	AutoArray<AnimationSection> _dropRounds;
	AutoArray<RStringB> _dropMagazines;
	float _dropRoundLength = 0;
	// a mortar's tube (config highAngle): laid by the range set (Transport's
	// _fcRange, its fire control 10) above 45 degrees, its gunner's sight kept
	// level as the tube elevates
	bool _highAngle = false;
	// (its charges: fractions of its rounds' full speed, the least first;
	// config mortarCharges[]; none: the full one alone)
	AutoArray<float> _charges;
	RStringB _loadCasing;

	// the commander's own machine gun (config commanderWeapon: the T-72's NSVT
	// on its cupola), fired from "usti nsv" along "konec nsv" to "usti nsv",
	// turning and elevating with the commander's turret
	RStringB _commanderWeapon;
	// the gun's stabilization (stabilization: 2 in both planes, 1 the elevation
	// only, the T-55's; 0 none, the BMP-1's, M113's, Vulcan's: the gun moves
	// with the hull); its commander can lay the gun (commanderOverride: the
	// T-72's, T-80's)
	int _stabilization = 2;
	int _commanderOverride = 0; // (Transport::CommanderOverride)
	Vector3 _comGunPos = VZero, _comGunDir = VForward;
	// (explosive reactive armour, the T-80BV's Kontakt-1: blocks on the turret's
	// front either side, the glacis, the side skirts' front either side (config
	// reactiveArmour[] = {turret, glacis, skirts} a side); a shaped charge on a
	// block left keeps reactiveArmourFactor of its damage)
	int _eraBlocks[5] = {0, 0, 0, 0, 0};
	float _eraFactor = 1, _eraCoverage = 0.85f;
	// infrared searchlights: "ir commander" (on the cupola) and "ir gunner" (by
	// the gun), seen only through night vision
	// its two looks: "nsv_in" stowed pointing back (the commander in, his
	// sights forward: not to be fired), "nsv_out" turned round with him out
	// at it (the one that elevates and fires)
	AnimationSection _nsvIn, _nsvOut;
	// the cupola so too: as modelled ("cupola_in"), and turned round with him
	// out ("cupola_out", its hatch hinged at his back)
	AnimationSection _cupolaIn, _cupolaOut;
	Hatch _hatchCommanderOut;
	bool _irCommander = false, _irGunner = false;
	Vector3 _irCommanderPos = VZero, _irGunnerPos = VZero;

	// wheels movement animation
	// some wheels move up/down
	// all rotate around the X-axis
	AutoArray<AnimationWithCenter> _wheelsRotL;
	AutoArray<AnimationWithCenter> _wheelsRotR;
	AutoArray<AnimationWithCenter> _wheelsUpDownL;
	AutoArray<AnimationWithCenter> _wheelsUpDownR;
	AutoArray<AnimationWithCenter> _tracksUpDownL;
	AutoArray<AnimationWithCenter> _tracksUpDownR;

	HitPoint _hullHit;
	HitPoint _trackLHit,_trackRHit;
	HitPoint _turretHit,_gunHit;

	public:
	// Its components (Tank::ComponentHit): boxes in its memory LOD, the
	// selections "gpc_<name>" (the user's hit boxes: engine, transmission,
	// ammo_carousel, ammo_internal, fuel_internal, fuel_external, turret_ring,
	// gun_mantle, composite_*, sight_gunner, sight_commander, track_l, track_r,
	// crew_driver, crew_gunner, crew_commander), those in "otocvez" turning with
	// the turret; a composite one stops so many hits (config
	// compositeHits[] = {glacis, turret}, sabot or HEAT)
	enum class ComponentKind
	{
		Engine, Transmission, Carousel, AmmoInternal, FuelInternal, FuelExternal, TurretRing, GunMantle,
		Composite, SightGunner, SightCommander, TrackL, TrackR, CrewDriver, CrewGunner, CrewCommander,
		// (the M1's: its bustle's ready and spare racks behind blast doors, the
		// loader, the side skirts, the CITV)
		ReadyRack, SpareRack, CrewLoader, Skirt, SightCitv,
		// (the gunner's IR searchlight, the T-72's and T-80's Luna)
		IrLight
	};
	struct Component
	{
		RStringB name;
		ComponentKind kind;
		Vector3 min, max;
		bool turret;
		int soak; // (a composite's hits it stops)
		// (the top of the hull over it, model space: where its fire burns, on
		// the engine deck's grilles, not inside the box)
		float deck = 0;
	};
	std::vector<Component> _components;
	// (a sabot head on through a turret cheek's composite now and then, its
	// hits left or not: config compositeLeak; a grazing hit on the carousel
	// setting it off, not only jamming it: carouselToss)
	float _compositeLeak = 0, _carouselToss = 0;
	// (the M1's: its ready rack's rounds (the gun's magazines held to so many:
	// config readyRack, 0 none), its spare rack's (spareRack), the ready rack
	// topped up from it after so long out of action (rackRefill, s); a second
	// HEAT round into its fuel tossing the turret (fuelToss))
	int _readyRack = 0, _spareRack = 0;
	float _rackRefill = 180;
	bool _fuelToss = false;
	// (its racks behind blast doors venting through blowout panels, the M1s': config
	// blowoutPanels, default on; off, a rack struck cooks off as any ammunition, the M60's)
	bool _blowoutPanels = true;
	// Its reactive armour's blocks (Tank::ComponentHit): boxes in the memory
	// LOD "gpe_<name>" (the user's ERA_Glacis.001...), each blown off its
	// hull (its faces in the visual LODs, the same selection) when it goes
	struct EraBlock
	{
		RStringB name;
		Vector3 min, max;
		bool turret;
		Animation section;
	};
	std::vector<EraBlock> _era;

	TankType( const ParamEntry *param );
	void Load(const ParamEntry &par) override;
	void InitShape() override;
};

class Tank: public TankOrCar
{
	typedef TankOrCar base;
	USE_CASTING(base)
	// basic catterpillar vehicle (tank/APC) simulation
	protected:
	
	float _randFrequency;

	bool _forwardUsedAsBrake:1;
	bool _backwardUsedAsBrake:1;
	bool _parkingBrake:1;

	bool _doGearSound:1;

	WaterSource _leftWater,_rightWater;
	DustSource _fireDust;
	float _invFireDustTimeTotal;
	float _fireDustTimeLeft;
		
	WeaponFireSource _gunFire;
	WeaponCloudsSource _gunClouds;
	float _gunCloudsSpeed = 5; // m/s along the bore (the weapon's gunCloudsSpeed)

	WeaponLightSource _mGunFire;
	int _mGunFireFrames;
	Foundation::UITime _mGunFireTime;
	int _mGunFirePhase;
	Foundation::UITime _barrelRecoilStart; // the last shot's recoil
	float _launcherElev = 0; // (the launcher's elevation, rad: TankType::_launcher)
	Foundation::UITime _comFireStart = UITIME_MIN; // (the commander's machine gun's last shot)
	// (a round changed: TankType::_loadRound; the change's whole time, the
	// spent round thrown out)
	float _loadTotal = 0;
	bool _loadCaseThrown = false;
	// (a mortar's round on its way down the tube: since when, s; -1 none)
	float _dropTime = -1;
	// (the charge the tube is laid for, its speed, m/s: HighAngleElevation)
	mutable int _charge = 0;
	mutable float _chargeSpeed = 0;
	// (the lay's time of flight, s; the last round's splash, game time, -1 none)
	mutable float _flightTime = 0;
	float _splashAt = -1;
	int _dropWeapon = -1;
	OLink<EntityAI> _dropTarget;
	bool _dropFiring = false;
	WeaponCloudsSource _mGunClouds;

	float _phaseL,_phaseR; // texture animation
	float _dbgSuspT = 0; // (GPDBG_SUSPENSION log interval)
	float _wtPrevVz = 0; // (weight transfer: last forward speed)
	Vector3 _wtAccel = VZero; // (and the smoothed acceleration)
	
	TrackOptimized _track;

	Turret _mainTurret;
	Turret _comTurret;
	Turret _citvTurret;
	// (struck: the commander's machine gun, the commander's and the gunner's infrared lights)
	float _comGunHit = 0, _irHit[2] = {0, 0};
	int _eraUsed[5] = {0, 0, 0, 0, 0}; // (the reactive blocks gone, as TankType::_eraBlocks)

	Ref<LightPointOnVehicle> _cargoLight;
	// the infrared searchlights (TankType::_irCommander, _irGunner)
	RefArray<LightReflectorOnVehicle> _irLights;
	// the AI commander at his machine gun: the helicopter he fires on, when he
	// last looked, until when he stays out, his bursts
	OLink<EntityAI> _comGunTarget;
	float _comGunThink = 0, _comGunUntil = 0, _comBurstUntil = 0, _comNextBurst = 0;
	// (the commander's gun's firing mode: its rate, the M85's high or low)
	int _comGunMode = 0;
	void CommanderGunThink(AIUnit* unit, float deltaT);
	void SimulateIRLights();

	// thrust is relative, in range (-1.0,1.0)
	float _thrustLWanted,_thrustRWanted; // accelerate (left), accelerate (right)
	float _thrustL,_thrustR; // accelerate (left), accelerate (right)

	public:
	Tank( VehicleType *name, Person *driver );

	const TankType *Type() const
	{
		return static_cast<const TankType *>(GetType());
	}

	void ObjectContact
	(
		Frame &moveTrans,
		Vector3Par wCenter,
		float deltaT,
		Vector3 &torque, Vector3 &friction, Vector3 &torqueFriction,
		Vector3 &totForce, float &crash

	);
	void LandFriction
	(
		Vector3 &friction, Vector3 &torqueFriction,
		Vector3 &torque,
		bool brakeFriction, Vector3Par fSpeed, Vector3Par speed,
		Vector3Par pCenter,
		float coefNPoints, Texture *texture
	);

	
	Vector3 Friction( Vector3Par speed );

	void MoveWeapons(float deltaT);

	bool IsAbleToMove() const override;
	bool IsAbleToFire() const override;
	bool IsPossibleToGetIn() const override;

	void StabilizeTurrets
	(
		Matrix3Val oldTrans, Matrix3Val newTrans,
		Matrix3Val oldTurretTrans
	);

	bool UseSimpleSimulation(SimulationImportance prec) const;

	void SimulateOptimized( float deltaT, SimulationImportance prec ) override;
	void PlaceOnSurface(Matrix4 &trans) override;
	void Simulate( float deltaT, SimulationImportance prec ) override;

	float GetEngineVol( float &freq ) const override;
	float GetEnvironVol( float &freq ) const override;

	void PerformFF( FFEffects &effects ) override;

	float GetHitForDisplay(int kind) const override;

	void Sound( bool inside, float deltaT ) override;
	void UnloadSound() override;

	bool IsTurret( CameraType camType ) const override;
	bool HasFlares( CameraType camType ) const override;

	void InitVirtual
	(
		CameraType camType, float &heading, float &dive, float &fov
	) const override;
	void LimitVirtual
	(
		CameraType camType, float &heading, float &dive, float &fov
	) const override;
	void LimitCursorHard(CameraType camType, Vector3 &dir) const override;
	Matrix4 InsideCamera(CameraType camType) const override;
	// (a mortar: the high-angle elevation, radians, for a point `range` m off
	// and `dy` m above its muzzle, by its round's speed and drag; < 0: out of
	// its reach; a howitzer's on the low-angle branch, below 45 degrees)
	float HighAngleElevation(int weapon, float range, float dy) const;
	float ShellInitSpeed(int weapon, float speed) const override;
	// (a howitzer: fire control 10 at low angle, its direct-fire telescope)
	bool HasDirectTelescope() const override { return Type()->_fireControl == 10 && !Type()->_highAngle; }
	// (laid by the range set, the sight kept level: a mortar; a howitzer but
	// through its direct-fire telescope)
	bool LaidByRange() const { return Type()->_highAngle || (HasDirectTelescope() && !_fcDirect); }
	int MortarCharge() const override { return LaidByRange() ? _charge : -1; }
	float MortarFlightTime() const override { return LaidByRange() ? _flightTime : -1; }
	float MortarSplashIn() const override;

	float OutsideCameraDistance( CameraType camType ) const override {return 25;}
	Matrix4 TurretTransform() const;
	Matrix4 GunTurretTransform() const;
	// (the launcher's: TankType::_launcher, turned with the turret, elevated on its own)
	Matrix4 LauncherTransform() const;
	bool LauncherWanted() const; // (a missile the weapon selected: the launcher raised)
	// how far a round's change has got (0 to 1; -1 none: TankType::_loadRound)
	float LoadProgress() const;
	int LoadSlot() const;
	// (its spent round thrown out, once it is out of the clamp)
	void ThrowLoadCase();
	Matrix4 ObsTransform() const;
	Matrix4 ObsGunTurretTransform() const;
	// (the CITV's frame: the main turret's, the CITV's own turning and elevation)
	Matrix4 CitvTransform() const;

	bool AnimateTexture
	(
		int level,
		float phaseL, float phaseR, float speedL, float speedR
	);
	bool IsAnimated( int level ) const override; // appearence changed with Animate
	bool IsAnimatedShadow( int level ) const override; // shadow changed with Animate
	void Animate( int level ) override;
	void Deanimate( int level ) override;

	Vector3 AnimatePoint( int level, int index ) const override;
	void AnimateMatrix(Matrix4 &mat, int level, int selection) const override;

	RString DiagText() const override;

	void Draw( int level, ClipFlags clipFlags, const FrameBase &pos ) override;
	#if ALPHA_SPLIT
	void DrawAlpha( int level, ClipFlags clipFlags, const FrameBase &pos );
	#endif

	float Thrust() const override {return (fabs(_thrustL)+fabs(_thrustR))*0.5;}
	float ThrustWanted() const override {return (fabs(_thrustLWanted)+fabs(_thrustRWanted))*0.5;}

	float TrackingSpeed() const override {return 80;}

	// all tank weapons are linked
	// special case is guided missile, which is linked, but have weapon lock
	bool CalculateAimWeapon( int weapon, Vector3 &dir, Target *target ) override;
	bool AimWeapon(int weapon, Vector3Par direction) override;
	bool AimWeapon(int weapon, Target *target) override;
	bool CalculateAimObserver(Vector3 &dir, Target *target) override;
	bool AimObserver(Vector3Val dir) override;

	float GetAimed( int weapon, Target *target ) const override;
	Vector3 GetWeaponDirection( int weapon ) const override;
	int CommanderGunSlot() const override;
	bool CommanderMansGun() const override;
	bool CommandersWeapon(int weapon) const override;
	void ToggleCommanderGunRate() override;
	bool MissileSight(Vector3& from, Vector3& dir) const override;
	// on the move, an AI gunner's spread with an unstabilized gun
	float MovingFireSpread() const override;
	// the commander laying the gun (CommanderLay): where he looks, held
	int CommanderOverride() const override;
	void CommanderLay(bool held, Vector3Par dir, Target *target, bool fire = false) override;
	bool CommanderHasTurret() const override;
	bool GunnerLoading() const override;
	float EyeSight() const override;
	// (the gunner's sight at night with his IR searchlight broken: his night
	// channel on starlight alone, much shorter)
	float OpticsSight() const override;
	bool GetOpticsCamera(Matrix4 &transf, CameraType camType) const override;
	LODShapeWithShadow *GetOpticsModel(Person *person) override;
	void CommanderLayGun();
	bool _comLay = false, _comLayFired = false;
	// (the commander's fire button with it: pressed now, last frame; his own
	// firing (the gunner gone to load fires nothing); laid by the AI commander)
	bool _comLayFire = false, _comLayFirePrev = false, _comFiring = false, _comLayAuto = false;
	Vector3 _comLayDir = VForward;
	OLink<EntityAI> _comLayTarget;
	Vector3 _guideSight = VZero; // the player gunner's aim (MissileSight)
	Vector3 GetWeaponCenter( int weapon ) const override;
	void GetMuzzleWorld( int weapon, Vector3 &pos, Vector3 &dir ) const override;

	Vector3 GetEyeDirection() const override;
	// (the commander turned in looks through the CITV, unless it is broken or he
	// is at his machine gun; out of the hatch, at the gun, by his cupola)
	bool CitvPrimary() const;
	bool CitvSymbology(float& gunYaw, float& citvYaw, int& mode) const override;
	bool CommanderInGunnerSight() const override;
	bool CommanderBlind() const override;
	Vector3 GetCitvDirection() const override;
	bool PipSightWorks() const override;
	bool CommanderOpticsCamera(Matrix4& transf) const override;
	void HitParts(Vector3Par worldPos, Vector3Par dir, float hit) override;
	bool CommanderGunBroken() const {return _comGunHit >= 1;}
	float ReactiveArmour(Vector3Par worldPos, Vector3Par travel, const AmmoType* ammo) override;
	// (its components struck: TankComponents.cpp)
	float ComponentHit(Shot *shot, EntityAI *owner, const AmmoType *ammo, Vector3Par worldPos, Vector3Par travel,
		float hit) override;
	float ReloadFactor(const Magazine *magazine) const override;
	bool WeighsArmour() const override {return !Type()->_components.empty() && !_isDead;}
	// (the commander's gun at rest, as pitched in the model: where its eye looks
	// before it is turned or elevated)
	Vector3 ComRestDirection() const
	{
		const TurretType& t = Type()->_comTurret;
		return Matrix3(MRotationY, t._neutralYRot) * Vector3(0, sinf(t._neutralXRot), cosf(t._neutralXRot));
	}
	bool OutsideHitPoint(int index) const override
	{
		return index == Type()->_trackLHit.GetIndex() || index == Type()->_trackRHit.GetIndex();
	}
	void SimulateComponents(float deltaT);
	// (an ammunition fire: the turret tossed after `delay` s, or not: fire
	// through the open hatches)
	void StartCookOff(float delay, bool toss);
	// what its components' damage leaves it able to do
	bool TransmissionBroken() const {return _transmissionHit;}
	bool TraverseBroken() const {return _ringBroken;}
	float ElevationAbility() const {return _mantleHit ? 0.25f : 1.0f;}
	float MantleError() const {return _mantleError;}

	protected:
	std::vector<int> _soakLeft; // (each component's hits it still stops: composite)
	std::vector<int> _eraState; // (each reactive block: the autocannon rounds it has taken; -1 gone)
	// (the M1's racks: the spare rack's rounds left (-1 not yet set), the
	// ready rack lost; when it last fought (its gun fired, it was struck);
	// its gun's last round (the ready rack's door open just after); the loader
	// struck when (< 0 not))
	int _spareLeft = -1;
	bool _readyRackHit = false;
	float _lastCombat = 0, _lastMainShot = -100, _loaderHit = -1;
	// (fire venting up out of a rack's blowout panels: s left, where (model,
	// turret-relative), the next flame)
	float _ventLeft = 0, _ventNext = 0;
	Vector3 _ventAt = VZero;
	bool _ventTurret = false;
	bool _ringBroken = false, _transmissionHit = false, _mantleHit = false, _carouselJammed = false;
	float _mantleError = 0; // (rad up: the gun's lay off, its mantle struck)
	int _fuelHits = 0;      // (the inside tanks')
	float _fireLeft = 0;    // (s: fuel burning)
	// (a wreck still burning after: out of its hatches, or where its turret
	// stood; s left, -1 not yet lit)
	float _wreckFireLeft = -1, _wreckFireNext = 0;
	// (the parts that burn charred: once each)
	bool _charredFire = false;
	float _fireHurt = 0;    // (the hull's damage a second from it: inside, it spreads)
	Vector3 _fireAt = VZero; // (model space)
	Vector3 _fireSpread = VZero; // (half its footprint across, x and z: the flames spread over it)
	float _fireNext = 0;
	float _cookOffLeft = -1; // (s till the turret goes; < 0 none)
	bool _cookOffToss = false;
	float _cookOffNext = 0, _cookOffSpark = 0, _cookOffHatch = 0;
	// (each of its fires starting a moment apart: s after the hit the sparks,
	// the gun's flame, the hatches'; the edge each shut hatch's seam burns at, rad)
	float _cookOffAge = 0, _cookOffStart[3] = {0, 0, 0}, _hatchEdge[2] = {0, 0};
	OLink<EntityAI> _componentKiller;

	public:
	Vector3 GetWeaponDirectionWanted( int weapon ) const override;
	Vector3 GetEyeDirectionWanted() const override;

	Vector3P GetTurretAbsDirection() const;

	bool FireWeapon( int weapon, TargetType *target ) override;
	void FireWeaponEffects(int weapon, const Magazine *magazine,EntityAI *target) override;

	void Eject(AIUnit *unit) override;
	void JoystickPilot( float deltaT );
	void SuspendedPilot(AIUnit *unit, float deltaT ) override;
	void KeyboardPilot(AIUnit *unit, float deltaT ) override;
	void FakePilot( float deltaT ) override;
	void AIPilot(AIUnit *unit, float deltaT ) override{}

	bool HasHUD() const override {return true;}
};

class TankWithAI: public Tank
{
	typedef Tank base;

	public:
	TankWithAI( VehicleType *name, Person *driver );
	~TankWithAI() override;

	float GetFieldCost( const GeographyInfo &info ) const override;
	float GetCost( const GeographyInfo &info ) const override;
	float GetCostTurn( int difDir ) const override;
	float GetTypeCost(OperItemType type) const override;

	float FireAngleInRange( int weapon, Vector3Par rel ) const override;
	float FireInRange( int weapon, float &timeToAim, const Target &target ) const override;

	void Simulate( float deltaT, SimulationImportance prec ) override;
	void AIPilot(AIUnit *unit, float deltaT ) override;
	void AIGunner(AIUnit *unit, float deltaT ) override;

	LSError Serialize(ParamArchive &ar) override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	TMError TransferMsg(NetworkMessageContext &ctx) override;
	float CalculateError(NetworkMessageContext &ctx) override;
};

}  // namespace Poseidon
