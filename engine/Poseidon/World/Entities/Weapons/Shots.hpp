#pragma once

#include <Poseidon/World/Entities/Vehicles/Vehicle.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>

#include <Poseidon/World/Entities/Weapons/Weapons.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>
#include <memory>
#include <vector>


namespace Poseidon
{
class Shot: public Vehicle
{
	typedef Vehicle base;

	protected:
	OLink<EntityAI> _parent;
	Ref<IWave> _sound;
	float _timeToLive;

	public:
	Shot( EntityAI *parent, const AmmoType *type );
	void SetParent( EntityAI *parent );

	const AmmoType *Type() const
	{
		return static_cast<const AmmoType *>(GetNonAIType());
	}
	// (a heavy shell's burst, fire and smoke: artillery fired by the campaign,
	// and by its ammunition, a mortar's or a howitzer's: BigBlastAmmo)
	bool _bigBlast = false;
	void SetBigBlast( bool big ) {_bigBlast=big;}
	bool BigBlast() const;

	bool OcclusionFire() const override {return false;}
	bool OcclusionView() const override {return false;}

	#ifdef NDEBUG
		bool Invisible() const override;
	#endif
	float VisibleSize() const override {return 0;}
	void Sound( bool inside, float deltaT ) override;
	void UnloadSound() override;

	float Rigid() const override {return 0;}

	EntityAI *GetOwner() const;
	
	LSError Serialize(ParamArchive &ar) override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	static Shot *CreateObject(NetworkMessageContext &ctx);
	TMError TransferMsg(NetworkMessageContext &ctx) override;
	float CalculateError(NetworkMessageContext &ctx) override;
	float GetMaxPredictionTime(NetworkMessageContext &ctx) const override;

	USE_CASTING(base)
	USE_FAST_ALLOCATOR
};

class TimeBomb : public Shot
{
	typedef Shot base;

public:
	TimeBomb( EntityAI *parent, const AmmoType *type );
	void Simulate( float deltaT, SimulationImportance prec ) override;

	USE_CASTING(base)
	USE_FAST_ALLOCATOR
};

class PipeBomb : public Shot
{
	typedef Shot base;

protected:
	bool _explosion;

public:
	PipeBomb( EntityAI *parent, const AmmoType *type );
	void Simulate( float deltaT, SimulationImportance prec ) override;

	void Explode() {_explosion = true;}
	void SetTimer(float ttl = 20) {_timeToLive = ttl;}
	float GetTimer() const {return _timeToLive;}

	USE_CASTING(base)
	USE_FAST_ALLOCATOR
};

class Mine : public Shot
{
	typedef Shot base;

protected:
	bool _active;

public:
	Mine( EntityAI *parent, const AmmoType *type );
	void Simulate( float deltaT, SimulationImportance prec ) override;

	bool IsActive() const {return _active;}
	void SetActive(bool active) {_active = active;}

	LSError Serialize(ParamArchive &ar) override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	TMError TransferMsg(NetworkMessageContext &ctx) override;
	float CalculateError(NetworkMessageContext &ctx) override;
	
	USE_CASTING(base)
	USE_FAST_ALLOCATOR
};

class ShotShell: public Shot
{
	typedef Shot base;

protected:
	float _airFriction;
	float _initDelay;
	
	float _coefGravity;
	// The fuze arms this far from the muzzle (its ammo's armDistance, metres);
	// short of it the round is a dud: it strikes (its hit) but does not explode
	float _armDistance = 0;
	float _travelled = 0;
	// How much it can still go through (penetration, its magazine's
	// bulletPenetration): a soldier takes 1, a vehicle its armour / 30; and
	// what it has just gone through (not hit again on its way out)
	float _penetration = 0;
	float _hitFalloff = -1; // (its magazine's bulletHitFalloff: DamageFactor; less than 0: none)
	// skipped off the ground (Ricochet): how often, and its hit since (tumbling)
	int _ricochets = 0;
	float _tumbleHit = 1;
	bool Ricochet(Vector3Par at);
	OLink<Object> _passed;
	// whether it goes through what it is striking now (WillPierce, before its
	// damage: its sparks and the smoke off the metal by it)
	bool _piercing = false;
	bool WillPierce(Object *object) const;
	// A hand grenade's fuse (its ammo's fuseTime[]={min,max}, seconds; for a
	// thrower not of the West fuseTimeEast[]): it bounces off what it meets
	// and comes to rest, and bursts where it is when the fuse runs out; 0: none
	// (it bursts on impact).
	float _fuse = 0;
	bool _resting = false;
	void FuseBurst(Vector3Par pos);
	// it meets the ground (`normal` up) or an object: off it, slowed
	void Bounce(Vector3Par normal);
	// its speed leaving the muzzle (its first step), for EnergyFactor
	float _muzzleSpeed = 0;

	// Through `object` (a soldier, a vehicle), if it still can: on, slower and a
	// little off course, from `pos`; else false.
	bool PassThrough(Object *object, Vector3Par pos);
	// What a bullet does to `struck` beyond its damage, as its ammunition says:
	// knocks it (knockback), a man torn as by a blast (blastWound), sparks off
	// a vehicle (hitSparks); `travel` its last step.
	void BulletStrikes(Object *struck, Vector3Par pos, Vector3Par travel);

public:
	ShotShell( EntityAI *parent, const AmmoType *type );
	void SetPenetration(float penetration) {_penetration = penetration;}
	void SetHitFalloff(float falloff) {_hitFalloff = falloff;}
	// (what it can still go through, mm of steel, as it is slowed: 0 none set)
	float Penetration() const {return _penetration * EnergyFactor();}
	bool Piercing() const {return _piercing;}
	// A bullet hits as hard as the energy it still has: (speed now / at the
	// muzzle) squared, slowed by the air or what it went through (never less
	// than EffectTuning::MinBulletEnergy); anything else 1.
	float EnergyFactor() const;
	// its damage as it slows (ShotShell::DamageFactor): the speed it has left
	float DamageFactor() const;
	float AirFriction() const {return _airFriction;}
	float MuzzleSpeed() const {return _muzzleSpeed;}
	float Travelled() const {return _travelled;}
	void SetAirFriction(float airFriction) {_airFriction = airFriction;}
	float CoefGravity() const {return _coefGravity;}
	void Simulate( float deltaT, SimulationImportance prec ) override;
	bool Invisible() const override;
	void Sound( bool inside, float deltaT ) override;

	USE_CASTING(base)
	USE_FAST_ALLOCATOR
};

class ShotBullet: public ShotShell
{
	typedef ShotShell base;

	Vector3 _beg,_end; // world space line
	bool _tracer = true; // drawn as a tracer streak
	// where the streak may reach back to: the muzzle, or the last ricochet
	Vector3 _pathStart = VZero;
	bool _pathStartValid = false;
	// a supersonic round: it has cracked past the listener (once a round)
	bool _cracked = false;

	// A supersonic round cracks where it passes close to the listener, and the AI
	// it passes close to know they are under fire (heard or not: suppressed or
	// far away); its last step ran from `before`.
	void SupersonicCrack( Vector3Par before );

	// The streak's tail: a set length behind the bullet, scaled by its speed,
	// never reaching back past the muzzle or the last ricochet.
	Vector3 TracerTail() const;

	public:
	ShotBullet( EntityAI *parent, const AmmoType *type );

	// A round that is not a tracer flies unseen.
	void SetTracer( bool tracer )
	{
		_tracer = tracer;
		if (!tracer)
		{
			PackedColor color = GetConstantColor();
			color.SetA8(0);
			SetConstantColor(color);
		}
	}

	float GetMass() const override {return 0.05;}
	float GetInvMass() const override {return 1.0/0.05;}

	void Simulate( float deltaT, SimulationImportance prec ) override;
	void Sound( bool inside, float deltaT ) override;
	void UnloadSound() override{}

	void StartFrame() override;
	bool Invisible() const override {return !_tracer;}

	int PassNum( int lod ) override;

	void DoDraw( int level, ClipFlags clipFlags, const FrameBase &pos );
	void Draw( int level, ClipFlags clipFlags, const FrameBase &pos ) override;
	#if ALPHA_SPLIT
	void DrawAlpha( int level, ClipFlags clipFlags, const FrameBase &pos );
	#endif

	void SetBeg( Vector3Val beg );
	void SetEnd( Vector3Val end );

	bool IsAnimated( int level ) const override;
	bool IsAnimatedShadow( int level ) const override;
	void Animate( int level ) override;
	void Deanimate( int level ) override;

	void AnimatedMinMax( int level, Vector3 *minMax ) override;
	void AnimatedBSphere( int level, Vector3 &bCenter, float &bRadius, bool isAnimated ) override;

	USE_CASTING(base)
	USE_FAST_ALLOCATOR
};

class Missile: public Shot
{
	typedef Shot base;

public:
	enum EngineState {Init,Thrust,Fly};
	enum LockState {Locked,Lost};

private:
	Ref<IWave> _soundEngine;

	CloudletSource _cloudlets;
	// (its side nozzles' jets: AmmoType exhausts; its spin and spiral)
	std::vector<std::unique_ptr<CloudletSource>> _jets;
	float _flown = 0;
	// (a two-jet missile's launch: its smoke thick where it left and behind the
	// launcher, thrown back by the launch motor; its trail after thin)
	std::unique_ptr<CloudletSource> _launchCloud;
	Vector3 _launchPos = VZero, _launchDir = VZero;
	bool _launchSet = false;
	Vector3 _spiral = VZero;
	float _wobblePhase[2] = {-1, -1}; // (its weave's two waves' phases, random)

	float _initTime,_thrustTime;

	Color _lightColor;
	Ref<LightPointOnVehicle> _light;

	float _thrust;
	EngineState _engine;
	LockState _lock;
	OLink<Object> _target;
	float _decoyChecked = 0; // the flares it has been tested against, until then
	// (heat haze over its motor and the trail behind it: a soldier's rocket or
	// an ATGM only, not a helicopter's salvo of rockets, the owner 12-19)
	int _hazeAllowed = -1;
	float _hazeTravel = 0, _hazeAge = 0;
	bool HazeAllowed();
	void AddExhaustHaze(Vector3Par at, float deltaT);
	public:
	Object* Target() const {return _target;}
	// (its guidance gone: the launcher's lock let go, the Su-25's; on unguided)
	void LoseTarget() {_target = nullptr;}
	bool HeatSeeking() const;
	protected:

	Vector3 _controlDirection;
	bool _controlDirectionSet;
	// the vertical steering error summed (s): gravity's pull taken out (Missile::Simulate)
	float _upIntegral = 0;
	// (the steering error's last values: its rate damps the weave)
	float _prevUpError = 0, _prevLeftError = 0;
	bool _prevErrorSet = false;
	
	public:
	Missile
	(
		EntityAI *parent, const AmmoType *type, Object *target
	);
	~Missile() override;
	void Sound( bool inside, float deltaT ) override;
	void UnloadSound() override;

	void SetLight( ColorVal color );

	void Animate( int level ) override;
	void Deanimate( int level ) override;
	void Simulate( float deltaT, SimulationImportance prec ) override;
	void SetControlDirection( Vector3 dir );
	// (a seeker locked on a point on the ground: homing on it)
	void HomeOnPoint(Vector3Par point) {_controlDirection = point; _controlDirectionSet = true; _lock = Locked;}

	LSError Serialize(ParamArchive &ar) override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	float CalculateError(NetworkMessageContext &ctx) override;
	float GetMaxPredictionTime(NetworkMessageContext &ctx) const override;

	USE_CASTING(base)
	USE_FAST_ALLOCATOR
};

class IlluminatingShell: public ShotShell
{
	typedef ShotShell base;

protected:
	Color _lightColor;
	Ref<LightPointOnVehicle> _light;
	// (a mortar's: lit as it tops its arc, not 2 s out (config illumAtApex), and
	// burning illumTime s under its parachute)
	bool _atApex = false;
	float _burnTime = 15;
	// (a decoy flare's: lit illumDelay s out, as bright as lightBrightness,
	// falling as litFriction lets it, trailing its Smoke class)
	// (under its parachute: about 3 m/s, litFriction -1.1; some spiralling as
	// they come down, a few metres across, slowly, all drifting with the wind)
	float _illumDelay = 2, _brightness = 2, _litFriction = -1.1f, _age = 0;
	float _spiral = 0, _spiralTurn = 0, _spiralAt = 0;
	bool _hasTrail = false;
	SmokeSource _trail;

public:
	~IlluminatingShell();
	// how much it lights the ground at `at` now (0 dark .. 1 as by day)
	float LightAt(Vector3Par at) const;
	IlluminatingShell( EntityAI *parent, const AmmoType *type );
	void Simulate( float deltaT, SimulationImportance prec ) override;

	void SetLight( ColorVal color );
	// (a candle of its own: the campaign's illumination missions, an artillery round's)
	void SetCandle( float burnTime, float brightness ) {_burnTime=burnTime; _brightness=brightness;}

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;

	LSError Serialize(ParamArchive &ar) override;

	USE_CASTING(base)
	USE_FAST_ALLOCATOR
};

class SmokeShell: public ShotShell
{
	typedef ShotShell base;

protected:
	SmokeSource _smoke;
	// (a mortar's: smoking once it lands, not on its way (config smokeOnImpact))
	bool _onImpact = false;
	bool _landed = false;
	// a target marker (config marker=1: red smoke, the IR strobe): aircraft make
	// out every unit about it (ActiveMarkers); the strobe (irStrobe=1) no
	// smoke, a light blinking once a second, seen only through NVGs and FLIR
	bool _marker = false;
	bool _irStrobe = false;
	TargetSide _markerSide = TSideUnknown;
	float _age = 0;
	Ref<LightPointOnVehicle> _strobe;

public:
	SmokeShell( EntityAI *parent, const AmmoType *type );
	~SmokeShell();
	bool IsMarker() const {return _marker && (_landed || _speed.SquareSize() < 1);}
	bool IsInfrared() const {return _irStrobe;}
	TargetSide MarkerSide() const {return _markerSide;}
	void Simulate( float deltaT, SimulationImportance prec ) override;

	LSError Serialize(ParamArchive &ar) override;

	USE_CASTING(base)
	USE_FAST_ALLOCATOR
};

// The target markers out now (red smoke, IR strobes; SmokeShell::IsMarker),
// for the aircraft's eyes (EntityAI::TrackTargets; the owner 12-02).
void ActiveMarkers(std::vector<const SmokeShell*>& out);
// How much the flares burning now light the ground at `at` (0 .. 1): men
// made out there as if it were less dark (EntityAI::TrackTargets; the owner 12-02).
float FlareLightAt(Vector3Par at);
Shot *NewShot( EntityAI *parent, const AmmoType *type, Object *target );
// sparks off metal where a round struck
void HitSparks(Vector3Par pos, Vector3Par travel, float count);

// Where the player's last round struck (the ground or something), and when
// (Glob.time): what he is firing at, for the campaign's fire teams.
void NotePlayerImpact(const EntityAI* shooter, Vector3Par pos);
// A vehicle's armour where a round travelling `modelDir` (model space)
// strikes it, in mm of steel (CfgGRArmor: ShotShell::PassThrough's); against
// a shaped charge (`heat`) its armorHeat[] where it has one
float VehicleFaceArmor(const EntityAI* vehicle, Vector3Par modelDir, bool heat = false);
// whether a round is a shaped charge (HEAT, a missile's, a rocket's; config shapedCharge)
bool IsShapedCharge(const AmmoType* ammo);
// A howitzer's high explosive shell (EffectTuning::HeavyShellHit and up).
bool IsHeavyShell(const AmmoType* ammo);
// What a round goes through where it strikes now, mm of rolled steel: its
// ammunition's armourPenetration (at armourPenetrationRange m; a rod's or a
// bullet's falling off as it slows), else reckoned from its hit
float RoundPenetration(const Shot* shot, const AmmoType* ammo);
// How much of a round that went through armour reaches inside: by how far its
// penetration beat the armour (0.15 just through .. 1 through twice it)
float OvermatchFactor(float pen, float armour);
// A round's damage to a vehicle's whole, weighed against its armour: `scale`
// the damage it does, `structural` the share of it the structure takes,
// `outsideOnly` stopped by the armour (only tracks, sights and the like hurt)
struct ArmourGate
{
	float scale = 1;
	float structural = 1;
	bool outsideOnly = false;
};
// (a round striking it square, travelling `travel`)
ArmourGate DirectHitArmour(const EntityAI* vehicle, const Shot* shot, const AmmoType* ammo, Vector3Par travel);
// (a burst at `burst` near it)
ArmourGate BlastArmour(const EntityAI* vehicle, const AmmoType* ammo, Vector3Par burst);
bool LastPlayerImpact(Vector3& pos, float& time);

}  // namespace Poseidon
