#pragma once

#include <array>
#include <Poseidon/World/Entities/Vehicles/Transport.hpp>
#include <Poseidon/World/Scene/Indicator.hpp>
#include <Poseidon/World/Entities/Weapons/Shots.hpp>
#include <Poseidon/World/Entities/Vehicles/Air/CockpitControlSet.hpp>
#include <Poseidon/World/Entities/Weapons/BarrelSpin.hpp>

#include <Poseidon/World/Entities/Infantry/Wounds.hpp>


namespace Poseidon
{
class HelicopterType: public TransportType
{
	typedef TransportType base;
	friend class Helicopter;
	friend class HelicopterAuto;

	protected:
	Vector3 _pilotPos; // neutral neck and head positions

	Vector3 _missileLPos,_missileRPos;
	Vector3 _rocketLPos,_rocketRPos;
	// (its rocket pods' mouths, the memory's "rocket pod <n>": each shot of its
	// unguided rockets one from every pod at once, the Mi-24's salvo)
	AutoArray<Vector3> _rocketPods;

	Vector3 _gunPos,_gunDir;
	// (fixedGun: the gun fixed along the aircraft, fired from its own place: the
	// Mi-24P's; the turret is the gunner's sight only)
	bool _fixedGun = false;
	// (openCabin: flown with its doors open, the UH-60's: the cloth of the men in it flutters)
	bool _openCabin = false;
	// (no head-up display drawn in its cockpit: the Apaches', their screens there)
	bool _noHud = false;

	AnimationAnimatedTexture _animFire;
	// a door gun's belt (its rounds "round<N>", hidden as it runs out) and its
	// box ("ammobox", hidden while a box is changed), as a tank's
	AutoArray<AnimationSection> _beltRounds;
	AutoArray<int> _beltRoundNumber;
	AnimationSection _ammoBox;
	// (the AH-64D gunner's engine page, its four versions: both running, both
	// out, the left one, the right one; the owner 11-30)
	AnimationSection _engPages[4];
	// (the user's engine boxes, memory "gpc_engine..." (the blend's HitPoints
	// collection: Engine_L, Engine_R): where a hit engine burns, model space)
	struct EngineBox
	{
		Vector3 min, max;
		bool left = false; // (Engine_L)
	};
	std::vector<EngineBox> _engineBoxes;
	// (its sights' boxes, memory "gpc_..sight_gunner", "gpc_..sight_pilot" (the
	// OH-58's mast sight, the AH-64's TADS and PNVS): a hit in one wears that
	// sight, Transport::_sightHit 0 and 3; the owner 11-25)
	struct SightBox
	{
		int which;
		Vector3 min, max;
	};
	std::vector<SightBox> _sightBoxes;
	TurretType _turret;
	// (a second door gun, the commander's seat its gunner's (commanderIsGunner,
	// commanderWeapon, class ComTurret): the MH-60K's right one)
	RStringB _secondWeapon;
	TurretType _secondTurret;
	// (a minigun's barrels, "hlavne" and "hlavne2", turned about their middle, the
	// memory's "osa hlavni" and "osa hlavni2", as it fires)
	Animation _barrels[2];
	Vector3 _barrelAxis[2] = {VZero, VZero};
	// (the hour, minute and second hands of the clock on its panel, "gp clock hour"...,
	// about the memory's "gp clock", towards the seats at "gp clock out")
	Animation _clockHands[3];
	Vector3 _clockAt = VZero, _clockOut = VZero;

	AnimationRotation _rotorV; // animate geometry
	AnimationRotation _rotorH;

	AnimationSection _hRotorStill,_hRotorMove;
	AnimationSection _vRotorStill,_vRotorMove;

	Vector3 _mainRotorDiveAxis;
	Vector3 _backRotorDiveAxis;

	Indicator _altRadarIndicator, _altRadarIndicator2;
	Indicator _altBaroIndicator, _altBaroIndicator2;
	Indicator _speedIndicator, _speedIndicator2;
	Indicator _vertSpeedIndicator, _vertSpeedIndicator2;
	Indicator _rpmIndicator, _rpmIndicator2;
	Indicator _compass, _compass2;
	IndicatorWatch _watch, _watch2;
	AnimationWithCenter _vario, _vario2;
	Vector3 _varioDirection[MAX_LOD_LEVELS], _vario2Direction[MAX_LOD_LEVELS];
	Vector3 _hudPosition, _hudRight, _hudDown; 

	bool _enableSweep;

	HitPoint _hullHit;
	HitPoint _engineHit;
	HitPoint _rotorHHit,_rotorVHit;
	HitPoint _avionicsHit;
	HitPoint _missiles;
	HitPoint _glassRHit;
	HitPoint _glassLHit;

	WoundTextureSelections _glassDammageHalf;
	WoundTextureSelections _glassDammageFull;
 
	float _mainRotorSpeed;
	float _backRotorSpeed;

	// note: dive is used for Chinook.
	// Back rotor is actualy second main rotot in this case
	float _minMainRotorDive;
	float _minBackRotorDive;
	float _maxMainRotorDive;
	float _maxBackRotorDive;
	float _neutralMainRotorDive;
	float _neutralBackRotorDive;

	public:
	HelicopterType( const ParamEntry *param );
	void Load(const ParamEntry &par) override;
	void InitShape() override;

	// its wreck's rotors (main, tail): hidden once thrown off, and the things
	// thrown (CfgVehicles GR_Wreck_<model>_Rotor, _TailRotor; none without)
	struct WreckRotor
	{
		RStringB selection;
		RStringB thing;
		Animation section; // (shed: its vertices shrunk away to the middle)
		bool main;
		// (a part the user split off, "gpp_<object>": a tail, a rotor blade, a
		// pod, a pylon, a skid; GR_Wreck_<model>_P_<object>; not a rotor)
		bool piece = false;
		// (its box in the first LOD: a hit in it hurts the part; Helicopter::DoDammage)
		Vector3 lo = VZero, hi = VZero;
	};
	std::vector<WreckRotor> _wreckRotors;
	// (its stick, collective and pedals: CockpitControls.hpp)
	CockpitControlSet _controls;
	// (flameFlash: its gun's muzzle flash the flame rifles have, not the model's own)
	bool _flameFlash = false;
};

class Helicopter: public Transport
{
	typedef Transport base;
	USE_CASTING(base)
	public:
	// (charred half as dark as a ground vehicle at worst; the owner 11-24)
	float CharBrightness(float dammage) const override { return 1; } // (no charring on aircraft for now: the owner 11-26)


	protected:
	Ref<Shape> _cargoCockpit;

	bool _missileLRToggle:1;
	bool _rocketLRToggle:1;
		
	float _rndFrequency; // volume control - low down hero sound
	float _rotorSpeed,_rotorSpeedWanted; // turning motor on/off
	float _rotorPosition;
	// (a damaged engine burning: the next flame, s; which engine box)
	float _engineFireNext = 0;
	int _engineFireBox = -1;
	// (the engine out of the two once hit hard: its box, for the fire and the gunner's engine page)
	int _failedEngineBox = -1;
	// (an explosive round at or near an engine set it alight, its damage aside;
	// the owner 11-26)
	bool _engineFireStarted = false;
	void SimulateEngineFire(float deltaT);

	// pilot can directly coordinate these parameters
	float _backRotor,_backRotorWanted;
	float _mainRotor,_mainRotorWanted; // main rotor thrust
	public:
	// (its cabin open to the air, and how fast its rotor turns, 0 to 1: ClothFlutter::InCabin)
	bool OpenCabin() const { return Type()->_openCabin; }
	float RotorTurning() const { return _rotorSpeed; }
	// (the torque on the cockpit display: the main rotor's thrust, percent)
	float DisplayTorque() const override { return _mainRotor * 110; }
	protected:
	float _cyclicForward,_cyclicForwardWanted;
	CockpitControls::Inputs _controlsShown; // (as its cockpit shows them)
	float _cyclicAside,_cyclicAsideWanted; // main rotor thrust direction

	float _rotorDive,_rotorDiveWanted;

	Turret _turret, _secondTurret;
	BarrelSpin _barrelSpin[2]; // (the first gun's, the second's)

	Vector3 _lastAngVelocity; // helper for prediction
	Vector3 _turbulence;
	Foundation::Time _lastTurbulenceTime;

	WeaponLightSource _mGunFire;
	int _mGunFireFrames;
	Foundation::UITime _mGunFireTime;
	int _mGunFirePhase;
	WeaponCloudsSource _mGunClouds;
	WeaponLightSource _secondFire;
	WeaponCloudsSource _secondClouds;
	CloudletSource _muzzleFlash;
	Foundation::UITime _muzzleFlashNext[2] = {UITIME_MIN, UITIME_MIN}; // (the first gun's, the second's)
	struct Flame
	{
		Ref<Cloudlet> flash;
		float length = 0;
		bool second = false; // (the second gun's)
		Foundation::UITime until = UITIME_MIN;
	};
	std::array<Flame, 6> _flames; // (the last few of them, still burning)
	size_t _flameLast = 0;

	public:
	Helicopter( VehicleType *name, Person *pilot );
	~Helicopter() override;
	
	const HelicopterType *Type() const
	{
		return static_cast<const HelicopterType *>(GetType());
	}

	Matrix4 GunTransform() const;
	// (where the gun shoots from: the turret's, else fixedGun's none)
	Matrix4 ShootTransform() const;
	// (the second gun's: how it is turned; its slot, -1 none)
	Matrix4 SecondGunTransform() const;
	int CommanderGunSlot() const override;
	bool CommandersWeapon(int weapon) const override;
	Vector3 GetEyeDirection() const override;
	bool DriverHands(HandsOnControls& hands) const override { return !_isDead && Type()->_controls.Hands(_shape, _controlsShown, hands); }
	Vector3 GetEyeDirectionWanted() const override;

	protected:
	float GetGlassBroken() const;

	void DammageAnimation( int level );
	void DammageDeanimation( int level );

	public:
	bool IsAnimated( int level ) const override;
	bool IsAnimatedShadow( int level ) const override;
	void Animate( int level ) override;
	void Deanimate( int level ) override;
	// destroyed: its rotors thrown off, pieces of it with them
	void Destroy(EntityAI *killer, float overkill, float minExp, float maxExp) override;
	// (one of its parts broken away: Destroy's, and its tail when shot to pieces in flight)
	bool ShedPart(size_t i);
	unsigned _wreckShed = 0;
	std::vector<FieldRepair::Fault> Faults() const override;
	bool BeyondRepair() const override {return _wreckShed != 0;}
	// (each part's hurt so far, while it flies: enough and it breaks away)
	float _pieceHurt[32] = {};
	bool _tailRotorBreaks = true; // (what last wore its tail rotor could tear it off)

	Vector3 AnimatePoint( int level, int index ) const override;
	void AnimateMatrix(Matrix4 &mat, int level, int selection) const override;

	void Draw( int level, ClipFlags clipFlags, const FrameBase &pos ) override;

	bool IsAbleToMove() const override;
	bool IsPossibleToGetIn() const override;
	// in the air (no ejection seat but the V-80's): the crew stays in
	bool StaysAboard() const override;

	void Simulate( float deltaT, SimulationImportance prec ) override;
	void Sound( bool inside, float deltaT ) override;
	void UnloadSound() override;

	float GetEngineVol( float &freq ) const override;
	float DistantShare() const; // 0: its own sound .. 1: the distant one
	// how far its tail rotor has failed, 0 .. 1 (a single main rotor only: nothing else holds it straight)
	float TailRotorLoss() const;
	float MainRotorLoss() const;
	// (the share of its main rotor's blades broken off, 0 to 1: gpp_rotor_blade pieces shed)
	float BladeLoss() const;
	float AvionicsLoss() const;
	bool EngineLost() const;
	// a crash it rides out (HeliSurvivableImpact): wrecked, no explosion, its crew hurt
	void SurviveCrash(float impact);
	// (struck the ground hard and lived: blades or rotor, then other parts, off; the owner 11-24)
	void ShedOnImpact(float impact, float rotorTurning);
	// (a pod or pylon shot away: the missiles on it, or its share of the rockets, gone with it)
	void LoseStoresOf(size_t piece);
	unsigned long long _lostMissileProxies = 0;
	unsigned long long LostMissileProxies() const override { return _lostMissileProxies; }
	bool _crashLanded = false;
	// where the last hit came from
	Vector3 _lastAttacker = VZero;
	// breaking off: flying away along _breakOffAway until then
	float _breakOffUntil = 0;
	Vector3 _breakOffAway = VZero;
	int _breakOffs = 0;
	float _airDefenceCheck = 0;
	// (the damage it had a while ago: shot up in the fight, it breaks away)
	float _damageMark = 0, _damageMarkTime = 0;
	// (holding off a gun vehicle it outranges: hovering there, its nose on it)
	Vector3 _holdFacing = VZero;
	float _holdUntil = 0;
	bool _holdBack = false; // (backing out of its reach, nose on it)
	float _approachCap = -1; // (braking for the edge it will hold at: its top speed, m/s; -1 none)
	// (crept in from the full stand-off while its crew could not make the vehicle out)
	float _standOffScale = 1, _standOffCreep = 0, _standOffSeen = 0;
	// (flying evasively: air defence in reach, a missile at it, shot up)
	float _evadeUntil = 0;
	float _ammoHitSeen = 0; // its ammunition's damage already taken out of its magazines
	SmokeSource _leakSmoke, _damageSmoke;
	bool _trailsReady = false;
	void SimulateTrails(float deltaT, SimulationImportance prec);
	// its main rotor's downwash: the air driven down (Downwash), the trees and
	// bushes under it bent away, a little dust thrown up off the ground
	void SimulateDownwash(float deltaT);
	// the Longbow's fire control radar (config fcr): a sweep every few seconds,
	// the enemy's vehicles in its reach and line of sight found and known by type
	// to its group (onto the map screen's tracker)
	void SimulateFcr(float deltaT);
	// (the AH-64's TADS: zoomed in on a target as it is locked, the owner 12-10)
	void SimulateTadsZoom();
	bool _tadsLocked = false;
	float _fcrSweep = 0;
	float _dustDue = 0;
	// flares (EffectTuning::HeliFlares)
	int _flaresLeft = -1;
	float _flareReady = 0, _decoysUntil = 0, _missileCheck = 0;
	public:
	bool DecoysActive() const;
	void DropFlares();
	protected:
	void WatchForMissiles();
	void DoDammage(EntityAI* owner, Vector3Par pos, float val, float valRange, RString ammo) override;
	// (its gunner's screen dark with his sight shot away, the PNVS's with the pilot's)
	bool PipSightWorks() const override;
	float MissileLaunchCone() const override;
	float MissileGuidanceCone() const override;
	Ref<IWave> _distantRotor;
	float GetEnvironVol( float &freq ) const override;

	Texture *GetCursorTexture(Person *person) override;
	Texture *GetCursorAimTexture(Person *person) override;

	float Rigid() const override {return 0.3;} // how much energy is transfered in collision

	bool IsVirtual( CameraType camType ) const override {return true;}
	bool HasFlares( CameraType camType ) const override;
	// the AH-64A's and D's laser (the TADS's), designating for its Hellfires: on
	// while one it fired is on its way, or its gunner holds a point with them
	// selected; seen through night vision (World::DrawWeaponLasers), and giving
	// the aircraft away to those who see it (the owner 12-02). The Longbow guides its
	// Hellfire Ls by its radar: no laser.
public:
	bool LaserDesignating(Vector3& from, Vector3& to) const;
protected:

	Matrix4 InsideCamera( CameraType camType ) const override;
	int InsideLOD( CameraType camType ) const override;
	void InitVirtual( CameraType camType, float &heading, float &dive, float &fov ) const override;
	void LimitVirtual( CameraType camType, float &heading, float &dive, float &fov ) const override;
	// (the zoom keys setting the cockpit view's field, kept when let go; the owner 11-26)
	bool IsContinuous( CameraType camType ) const override;
	float TrackingSpeed() const override {return 100;}

	float GetCombatHeight() const override {return 30;}
	float GetMinCombatHeight() const override {return 30;}
	float GetMaxCombatHeight() const override {return 100;}

	void DoTransform
	(
		TLVertexTable &dst,
		const Shape &src, const Matrix4 &posView,
		int from, int to
	) const override;

	SimulationImportance WorstImportance() const override {return SimulateVisibleFar;}
	SimulationImportance BestImportance() const override {return SimulateCamera;}

	bool Airborne() const override;

	bool HasHUD() const override {return true;}

	LSError Serialize(ParamArchive &ar) override;
	bool ScreensPowered() const override;
	void DrawMfdPages() override; // (HelicopterMfd.cpp)
	mutable float _screensOnAt = -1;
};

class HelicopterAuto: public Helicopter
{
	typedef Helicopter base;
	USE_CASTING(base)
	private:
	// breaking off (heavy fire, air defence near): true while flying away
	bool StandOff(AIUnit* unit);
	// a target it was sent to strike (close air support): the gunner on it
	// with the weapon best for it, firing once it is on; true while it is
	bool StrikeFire();
	OLink<EntityAI> _strikeTarget;
	float _strikeNext = 0;
	float _strikeSpeed = 0; // an attack run's speed (m/s), slower than combat would have it; 0: none
	float _strikeLogged = 0, _strikeAimLogged = 0; // (its shots and its aim in the log, now and then)
	int _strikeSalvo = 0; // rockets fired (in fours)

	Vector3 _guideSight = VZero; // the player gunner's aim (MissileSight)

	public:
	bool MissileSight(Vector3& from, Vector3& dir) const override;
	void SetStrikeTarget(EntityAI* target) { _strikeTarget = target; }
	void SetStrikeSpeed(float speed) { _strikeSpeed = speed; }
	EntityAI* StrikeTarget() const { return _strikeTarget; }

	enum StopMode
	{
		SMNone,
		SMLand,
		SMGetIn,
		SMGetOut
	};

	protected:
	Vector3 _pilotSpeed;
	float _pilotHeading;
	float _pilotDive;

	float _forceDive; // dive necessary for aiming
	float _forceBank;
	float _pilotHeight;
	float _defPilotHeight; // set by scripting
	float _dirCompensate;  // how much we compensate for estimated change
	bool _avoidBankJitter;  // this should be off when autopilot is flying precisely, esp. when landing

	bool _pilotHeightHelper;
	bool _pilotSpeedHelper;
	bool _pilotDirHelper;

	bool _hoveringAutopilot;

	bool _pressedForward,_pressedBack;
	bool _pressedUp,_pressedDown;
	bool _pilotHeadingSet;
	bool _pilotDiveSet;
	// the cyclic as the mouse has put it (MouseCyclic): aside, fore and aft, -1 to 1
	float _cyclicX = 0, _cyclicY = 0;
	// the aiming cursor kept where it was on the helicopter while the mouse flies
	// (the right button held: the mouse aims, the cyclic held)
	Vector3 _cursorHeld = Vector3(0, 0, 1);
	bool _cursorHeldSet = false;

	Vector3 _stopPosition;
	StopMode _stopMode;

	float _bankWanted,_diveWanted;

	AutopilotState _state;

	enum SweepState {SweepDisengage,SweepTurn,SweepEngage,SweepFire};
	SweepState _sweepState;
	Foundation::Time _sweepDelay;
	LinkTarget _sweepTarget;
	Vector3 _sweepDir;
	
	public:
	HelicopterAuto( VehicleType *name, Person *pilot );

	void Simulate( float deltaT, SimulationImportance prec ) override;
	void AvoidGround( float minHeight );

	void GetActions(UIActions &actions, AIUnit *unit, bool now) override;
	RString GetActionName(const UIAction &action) override;
	void PerformAction(const UIAction &action, AIUnit *unit) override;

	bool IsStopped() const override;

	void FindStopPosition() override;

	void DammageCrew( EntityAI *killer, float howMuch,RString ammo ) override;
	void Eject(AIUnit *unit) override;

	float MakeAirborne() override;
	void SetFlyingHeight(float val) override;

	void EngineOn() override;
	void EngineOff() override;
	void EngineOffAction() override;
	bool EngineIsOn() const override;
	// (a door gunner aiming down his gun: out of the door)
	float OpticsRestYaw(const Person* man) const override
	{
		return !man ? 0.0f : man == _gunner ? Type()->_turret._neutralYRot
			: man == _commander && Type()->CommanderIsGunner() ? Type()->_secondTurret._neutralYRot : 0.0f;
	}

	void StopRotor();

	bool FireWeapon( int weapon, TargetType *target ) override;
	void FireWeaponEffects(int weapon, const Magazine *magazine,EntityAI *target) override;

	float FireValidTime() const override {return 45;}

	void SuspendedPilot(AIUnit *unit, float deltaT ) override;
	void KeyboardPilot(AIUnit *unit, float deltaT ) override;
	void DetectControlMode() const override;

	void JoystickDirPilot( float deltaT );
	void JoystickHeightPilot( float deltaT );
	void FakePilot( float deltaT ) override;

	Vector3 GetStopPosition() const override {return _stopPosition;}

	void Autopilot
	(
		float deltaT,
		Vector3Par target, Vector3Par tgtSpeed, // target
		Vector3Par direction, Vector3Par speed // wanted values
	);
	void ResetAutopilot();
	void BrakingManeuver();

	// AI interface
	bool AimWeapon(int weapon, Vector3Par direction ) override;
	bool AimWeapon(int weapon, Target *target ) override;
	bool AimObserver(Vector3Par direction) override;

	Vector3 GetWeaponPoint( int weapon ) const override;
	Vector3 GetWeaponCenter( int weapon ) const override;
	Vector3 GetWeaponDirection( int weapon ) const override;
	Vector3 GetWeaponDirectionWanted( int weapon ) const override;
	float GetAimed( int weapon, Target *target ) const override;

	float GetFieldCost( const GeographyInfo &info ) const override;
	float GetCost( const GeographyInfo &info ) const override;
	float GetCostTurn( int difDir ) const override;

	float FireInRange( int weapon, float &timeToAim, const Target &target ) const override;
	float FireAngleInRange( int weapon, Vector3Par rel ) const override;

	void MoveWeapons( float deltaT );

	void AIGunner(AIUnit *unit, float deltaT ) override;
	// (the AI at the second gun: an enemy of his own choice out of his door)
	void SecondGunThink(AIUnit* unit);
	OLink<EntityAI> _secondTarget;
	float _secondThink = 0, _secondBurstUntil = 0, _secondNextBurst = 0;
	void AIPilot(AIUnit *unit, float deltaT ) override;

	void DrawDiags() override;
	RString DiagText() const override;

	LSError Serialize(ParamArchive &ar) override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	static HelicopterAuto *CreateObject(NetworkMessageContext &ctx);
	TMError TransferMsg(NetworkMessageContext &ctx) override;
	float CalculateError(NetworkMessageContext &ctx) override;
protected:
	void UpdateStopMode(AIUnit *unit);
};

}  // namespace Poseidon
