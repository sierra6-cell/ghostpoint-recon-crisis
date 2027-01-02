#pragma once

#include <Poseidon/World/Entities/Vehicles/Vehicle.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/World/Simulation/Animation/RtAnimation.hpp>
#include <Evaluator/express.hpp>

#include <vector>



namespace Poseidon
{
class Smoke: public Vehicle
{
	typedef Vehicle base;

	protected:
	float _animation;
	float _animationSpeed;

	float _timeToLive;

	bool _firstLoop;
	bool _invisible;
	float _alpha;
	float _fadeValue;
	float _fadeIn,_fadeInTime,_fadeInInv;
	float _fadeOut,_fadeOutTime,_fadeOutInv;
	float _born = 0; // (Glob.time it was made: its flipbook's frame by its age)
	float _life0 = 0; // (its time to live as it was made)
	// (its flipbook by the clock, not its age: played round and round every
	// _loopPeriod s from _loopOffset, or held at _loopOffset if the period is 0
	// and _loopHeld; the same frame whichever puff shows it)
	float _loopPeriod = 0, _loopOffset = 0;
	bool _loopHeld = false;

	public:
	Smoke( LODShapeWithShadow *shape, VehicleNonAIType *type, float duration, float loopedDuration=0 );
	~Smoke() override;

	void SetFadeIn( float fadeIn )
	{
		_fadeInInv=( fadeIn>0 ? 1/fadeIn :0 );
		_fadeIn=_fadeInTime=fadeIn;
	}
	void SetFadeOut( float fadeOut )
	{
		_fadeOutInv=( fadeOut>0 ? 1/fadeOut :0 );
		_fadeOut=_fadeOutTime=fadeOut;
	}
	void SetFades( float fadeIn, float fadeOut )
	{
		SetFadeIn(fadeIn);
		SetFadeOut(fadeOut);
	}
	void SetAlpha( float alpha ) {_alpha=alpha;}
	void SetSpeed( Vector3Par speed ){_speed=speed;}
	void SetTimeToLive( float time ){_timeToLive=time;_life0=time;}
	float FlipbookPhase() const override;
	bool FlipbookLoops() const override {return _loopPeriod > 0;}
	void SetFlipbookLoop(float period, float offset) {_loopPeriod = period; _loopOffset = offset; _loopHeld = period <= 0;}
	// (its flipbook played this many times faster than over its whole life,
	// holding the last frame as it fades: a slow puff still churning; the owner 12-09)
	void SetFlipbookRate(float rate) {_flipRate = rate;}
	float _flipRate = 1;
	// (or there and back through it every `period` s, all its life: FlipSwing.hpp)
	void SetFlipbookSwing(float period, float offset) {_swing = period; _swingOffset = offset;}
	float _swing = 0, _swingOffset = 0;
	void Simulate( float deltaT, SimulationImportance prec ) override;

	bool IsAnimated( int level ) const override; // appearence changed with Animate
	bool IsAnimatedShadow( int level ) const override; // shadow changed with Animate
	void Animate( int level ) override; // alpha animation
	void Deanimate( int level ) override;

	float Animation() const {return _animation;}
	void Sound( bool inside, float deltaT ) override{}
	void UnloadSound() override{}
	bool Invisible() const override {return _invisible;}

	LSError Serialize(ParamArchive &ar) override;

	USE_FAST_ALLOCATOR;
};

struct CloudletTItem
{
	float maxT;
	Color color;

	LSError Serialize(ParamArchive &ar);
};

class CloudletTTable : public RefCount, public AutoArray<CloudletTItem>
{
public:
	typedef AutoArray<CloudletTItem> base;

	int Add(float maxT, Color color);
	Color GetColor(float t) const;
};

class Cloudlet: public Smoke
{
	typedef Smoke base;

	float _size; // size of cloudlet
	float _growSize; // current size (0..1)
	float _growUp,_growUpTime,_growUpInv;
	float _growFrom; // size at birth, as a fraction of the full size

	float _accY; // gravity acceleration
	float _minYSpeed,_maxYSpeed; // max. descent rate

	float _xSpeed0,_zSpeed0;
	float _xFriction,_zFriction; // deceleration until speed0

	float _t, _dt;
	float _clipCoef = 10; // drawn no nearer the camera than this many times its near plane
	Ref<CloudletTTable> _cloudletTTable;
	Color _cloudletColor;
		
	public:
	Cloudlet( LODShapeWithShadow *shape, float duration, float loopedDuration=0 );

	void SetGrowFrom( float fraction ) {_growFrom=fraction;}
	void ScaleSize( float k ) {_size*=k;}
	float Size() const {return _size;}
	void SetClipCoef( float coef ) {_clipCoef=coef;}
	void SetGrowUp( float growUp, float size )
	{
		_size=size;
		_growUpInv=( growUp>0 ? 1/growUp :0 );
		_growUp=_growUpTime=growUp;
	}

	void SetClimbRate( float accY, float minY, float maxY )
	{
		_accY=accY;
		_minYSpeed=minY;
		_maxYSpeed=maxY;
	}
	// (its sideways speed drawn toward (x0, z0), the wind it drifts with, by
	// `drag` of the difference a second: the burst it was born with dying away;
	// the owner 12-09)
	void SetDrag( float drag, float x0, float z0 ) {_drag=drag; _dragX=x0; _dragZ=z0;}
	float _drag = 0, _dragX = 0, _dragZ = 0;
	void SetSideSpeed( float xS0, float zS0, float xF, float zF )
	{
		_xSpeed0=xS0,_zSpeed0=zS0;
		_xFriction=xF,_zFriction=zF; // deceleration until speed0
	}
	void SetColor(ColorVal color) {_cloudletColor = color;}
	// (a flame put exactly where it is wanted: never thinned or enlarged, KeepPuff;
	// its sheet leaning along `lean`, world space, not standing up)
	bool _exact = false;
	Vector3 _lean = VZero;
	void SetExact(bool exact) {_exact = exact;}
	bool Exact() const {return _exact;}
	// (a blast's: it stays where it went off, its sheet playing, upright, no air
	// carrying it: AnchoredBlast)
	bool _still = false;
	void SetStill() {_still = _exact = true;}
	bool StandsStill() const override {return _still;}
	// (a column of smoke standing on a burning wreck: still, `height` m tall from
	// `foot`, its sheet going round; bending as the wind blows, `lean` of it, slowly as
	// that changes; a thinner one carrying it on above, if SetCarriedOn)
	float _height = 0, _windLean = 0;
	Vector3 _foot = VZero, _drift = VZero;
	bool _drifts = false, _carriedOn = false;
	void SetStanding(Vector3Par foot, float height, float lean) {_foot = foot; _height = height; _windLean = lean; SetStill();}
	void SetCarriedOn() {_carriedOn = true;}
	int StandingSheets(StandingSheet* sheets) const override;
	// (its source gone: it thins away over `time` s)
	void FadeNow(float time);
	void SetLean(Vector3Par lean) {_lean = lean;}
	bool FlameLean(Vector3& lean) const override { lean = _lean; return _lean.SquareSize() > 1e-6f; }
	void SetTemperature(float t, float dt, CloudletTTable *table);
	bool DrawsAsPuff() const override {return true;}
	// FLIR: as hot as its temperature (a flame fresh 1, smoke none), a fire's
	// flames always hot
	float ThermalHeat() const override;

	float CloudletClippingCoef() const override;
	SimulationImportance WorstImportance() const override;
	SimulationImportance BestImportance() const override;
	
	void Simulate( float deltaT, SimulationImportance prec ) override;
	void Draw( int level, ClipFlags clipFlags, const FrameBase &frame  ) override;
	#if ALPHA_SPLIT
	void DrawAlpha( int level, ClipFlags clipFlags );
	#endif

	// cloudlet does not occlude neither view nor fire
	bool OcclusionFire() const override {return false;}
	bool OcclusionView() const override {return false;}

	bool MustBeSaved() const override {return false;}

	LSError Serialize(ParamArchive &ar) override {return LSOK;}

	// basic element from which smoke trails are built
	USE_FAST_ALLOCATOR;
};

// A mod's own particle model (CfgGRParticles >> key: "spark"), loaded once; none
// when the mod has none
LODShapeWithShadow *GRParticleShape( const char *key );
// One of a mod's scorched craters (CfgGRParticles >> crater1, crater2...), by `pick` (any
// number); none when it has none. Lies on the ground, 1 m across.
LODShapeWithShadow *GRCraterShape( int pick );
// The colour of the dust a wheel, a track or a rotor raises at `pos`: the ground's
// own (its texture's), dulled toward dry earth (grass gives a brownish, not a green, cloud)
Color GroundDustColor( Vector3Par pos );

class CloudletSource: public SerializeClass
{
	protected:
	// source of smoke trail
	// how often generate
	float _interval,_nextTime;

	// parameters of cloudlets
	Ref<LODShapeWithShadow> _cloudletShape;
	float _cloudletDuration;
	float _cloudletAnimPeriod;
	float _cloudletSize;
	float _cloudletAlpha;
	float _cloudletClipCoef = 10;
	float _cloudletGrowUp;
	float _cloudletGrowFrom = 0;
	float _cloudletFlipRate = 1;
	float _cloudletSwing = 0;
	float _cloudletFadeIn;
	float _cloudletFadeOut;
	float _cloudletAccY;
	float _cloudletMinYSpeed;
	float _cloudletMaxYSpeed;
	float _cloudletInitT;
	float _cloudletDeltaT;
	Color _cloudletColor;
	Ref<CloudletTTable> _cloudletTTable;
	Vector3 _cloudletSpeed;

	Vector3 _lastPosition;
	bool _lastPositionValid;

	float _generalize; // LOD level 1.0 = best, 1e20 = invisible

	public:
	CloudletSource( LODShapeWithShadow *shape = nullptr, float interval = 0.3);
	float GetInterval() const {return _interval;}
	void SetInterval( float interval ){_interval=interval;}
	void SetShape( LODShapeWithShadow *shape ){_cloudletShape=shape;}
	void SetAlpha( float alpha ) {_cloudletAlpha=alpha;}
	// how near the camera its cloudlets are drawn (Cloudlet::SetClipCoef)
	void SetClipCoef( float coef ) {_cloudletClipCoef=coef;}
	void SetSize( float size ) {_cloudletSize=size;}
	float GetCloudletSize() const {return _cloudletSize;}
	// cloudlets are born at this fraction of their full size and grow from it
	void SetGrowFrom( float fraction ) {_cloudletGrowFrom=fraction;}
	// (Cloudlet::SetFlipbookRate)
	void SetFlipbookRate( float rate ) {_cloudletFlipRate=rate;}
	// (Cloudlet::SetFlipbookSwing, each from its own place and a little quicker or slower)
	void SetFlipbookSwing( float period ) {_cloudletSwing=period;}
	void SetTimes( float duration, float animPeriod )
	{
		_cloudletDuration=duration;
		_cloudletAnimPeriod=animPeriod;
	}
	void SetFades( float growUp, float fadeIn, float fadeOut )
	{
		_cloudletGrowUp=growUp;
		_cloudletFadeIn=fadeIn;
		_cloudletFadeOut=fadeOut;
	}
	void SetSpeed( Vector3Par speed ) {_cloudletSpeed=speed;}
	void SetClimbRate( float accY, float minY, float maxY )
	{
		_cloudletAccY=accY;
		_cloudletMinYSpeed=minY;
		_cloudletMaxYSpeed=maxY;
	}
	Color GetColor() const {return _cloudletColor;}
	void SetColor(ColorVal color) {_cloudletColor = color;}

	float GetAlpha() const {return _cloudletAlpha;}
	float GetDuration() const {return _cloudletDuration;}
	float GetAnimPeriod() const {return _cloudletAnimPeriod;}
	float GetGrowUp() const {return _cloudletGrowUp;}
	float GetFadeIn() const {return _cloudletFadeIn;}
	float GetFadeOut() const {return _cloudletFadeOut;}
	float GetMaxYSpeed() const {return _cloudletMaxYSpeed;}
	// cloudlets keep the colour set by SetColor all their life
	void ResetTemperatureTable();
	// (a table of its own: the colour by temperature, a spark's cooling)
	void SetTemperatureTable( CloudletTTable *table ) {_cloudletTTable=table;}
	// the temperature (on the loaded table) cloudlets are born at, and its change per second
	void SetTemperatures( float initT, float deltaT ) {_cloudletInitT=initT; _cloudletDeltaT=deltaT;}

	Cloudlet *Drop( Vector3Par pos, Vector3Par speed );
	void Simulate
	(
		Vector3Par pos, Vector3Par speed, float deltaT
	);

	void Load(const ParamEntry &cls);

	LSError Serialize(ParamArchive &ar) override;
};

class DustSource: public CloudletSource
{
	typedef CloudletSource base;

	float _size,_sourceSize;

	protected:
	float _generalizeFactor;
	float _maxGeneralize;
	float _windCoef;

	private:
	void Init();

	public:
	DustSource( LODShapeWithShadow *shape, float interval );
	DustSource( float interval=0.05 ); // with basic shape
	void Simulate
	(
		Vector3Par pos, Vector3Par speed, float density, float deltaT
	);
	float GetSize() const {return _size;}
	float GetSourceSize() const {return _sourceSize;}
	// (a vehicle's: its dust as tuned, to go back to from the snow's spray;
	// EffectTuning::VehicleDustSeason)
	float _dustSize = 0, _dustSource = 0, _dustAlpha = 0;

	void SetSize( float size ) {_size=_sourceSize=size;}
	void SetSize( float size, float sSize ) {_size=size,_sourceSize=sSize;}

	void SetWindCoef(float coef) {_windCoef = coef;}
	// (its puffs' random burst, 1 as it was, and their drag into the wind's
	// drift, 1/s, in place of the stock side friction: an exhaust's; the owner 12-09)
	void SetScatter(float scatter) {_scatter = scatter;}
	void SetDrag(float drag) {_drag = drag;}
	float _scatter = 1, _drag = 0;
	// (its puffs no smaller than this, m)
	void SetMinSize(float size) {_minSize = size;}
	float _minSize = 0;

	LSError Serialize(ParamArchive &ar) override;

	void Load(const ParamEntry &cls);
};

class WaterSource: public DustSource
{
	public:
	WaterSource( LODShapeWithShadow *shape, float interval );
	WaterSource( float interval=0.05 ); // water shape
};

class ExhaustSource: public DustSource
{
	typedef DustSource base;

	void Init();

	public:
	ExhaustSource( LODShapeWithShadow *shape, float interval );
	ExhaustSource( float interval=0.05 ); // water shape

	void SetSize( float size );
};

class WeaponCloudsSource: public DustSource
{
	typedef DustSource base;

	protected:
	float _timeToLive;

	private:
	void Init();

	public:
	WeaponCloudsSource( float interval=0.05 ); // basic shape
	WeaponCloudsSource( LODShapeWithShadow *shape, float interval );
	void Simulate
	(
		Vector3Par pos, Vector3Par speed, float density, float deltaT
	);
	void Start( float time );
	bool Active() const {return _timeToLive>=0;}
	// (its flames along the barrel, not standing up: a gun's muzzle flash
	// drawn from the fire set; the owner 12-02)
	void SetLean(Vector3Par lean) {_lean = lean;}
	// (its puffs thrown out at this many m/s per metre off its middle, 4 stock)
	void SetBurst(float burst) {_burst = burst;}
	float _burst = 4;
	protected:
	Vector3 _lean = VZero;
	public:

	LSError Serialize(ParamArchive &ar) override;
};

class SmokeSource: public CloudletSource
{
	typedef CloudletSource base;

	protected:
	Color _color;
	Vector3 _speed;

	float _density;
	float _size, _sourceSize;
	float _inOutDensity;

	float _timeToLive;
	float _in,_inTime,_inInv;
	float _out,_outTime,_outInv;

	public:
	SmokeSource(LODShapeWithShadow *shape = nullptr, float density = 1.0, float size = 1.0);

	bool Simulate
	(
		Vector3Par pos, Vector3Par speed, float deltaT, SimulationImportance prec
	);

	// (its puffs' own rise, m/s, and how far their sideways scatter goes, 1
	// as it was: a wreck's smoke rising slowly in one column, its puffs
	// overlapping rather than flying apart into clumps)
	void SetRise(float up, float spread) {_speed[1] = up; _spread = spread;}
	float _spread = 1;
	// (a column: its puffs born within `across` of the source sideways (1 as it
	// was), carried by `wind` of the wind (0.5 as it was))
	void SetColumn(float across, float wind) {_across = across; _wind = wind;}
	float _across = 1, _wind = 0.5f;
	// (its puffs' burst dying into the wind's drift, 1/s: Cloudlet::SetDrag)
	void SetDrag(float drag) {_drag = drag;}
	float _drag = 0;
	// (flames burning in `n` places that stay put, every place fed at each
	// tick, instead of one flame at a time anywhere over the source: a
	// wreck's fires, the owner 12-19; 0 as it was). The places are picked at the
	// first tick, within the source's size.
	void SetFixedSpots(int n) {_fixedSpots = n; _spotOffsets.clear(); _spotScales.clear();}
	int _fixedSpots = 0;
	std::vector<Vector3> _spotOffsets;
	std::vector<float> _spotScales;
	// (a wreck's: one standing column, so many metres tall, not puffs, where the mod has its sheet)
	void SetStandingColumn(float height) {_standing = height;}
	float _standing = 0, _standingNext = 0;
	// (that column: one of them for as long as it smokes; a new one every half minute, fading
	// into the last, was thin between them)
	Ref<Cloudlet> _column;
	~SmokeSource();
	float GetSize() const {return _size;}
	float GetSourceSize() const {return _sourceSize;}
	void SetSourceSize(float sourceSize)
	{
		_sourceSize = sourceSize;
	}
	void SetSize(float size, float sourceSize)
	{
		_size = size;
		_sourceSize = sourceSize;
	}

	void SetIn( float in )
	{
		_inInv=( in>0 ? 1/in :0 );
		_in=_inTime=in;
	}
	void SetOut( float out )
	{
		_outInv=( out>0 ? 1/out :0 );
		_out=_outTime=out;
	}
	// how thick its cloudlets are (their alpha is 0.7 of it)
	void SetDensity( float density ) {_density=density;}
	void SetSourceTimes( float in, float live, float out )
	{
		_timeToLive=live;
		SetIn(in);
		SetOut(out);
	}

	LSError Serialize(ParamArchive &ar) override;

	void Load(const ParamEntry &cls);
};

class SmokeSourceVehicle: public Entity,public SmokeSource
{
	typedef Vehicle base;

	protected:
	Ref<LightPoint> _light;
	float _lightTime;
	float _lightFlicker = 0.8f; // the flames' flicker, smoothed (EffectTuning::FireLightFlicker)
	OLink<EntityAI> _owner;
	WeaponCloudsSource _fire,_darkFire;
	// the ammunition cooking off after the fireball, and the flames at the
	// smoke's foot (EffectTuning)
	CloudletSource _cookOff;
	CloudletSource _sparks;
	SmokeSource _embers;
	float _cookOffDelay = -1; // seconds until it starts (< 0: not coming)
	float _cookOffTime = 0;   // seconds left
	float _cookOffNext = 0, _sparkNext = 0;
	float _cookOffSize = 1;
	float _jetSize = 0;       // m: a jet of fire to come (0: none)
	// the blast's size and foot, and the smoke it leaves hanging over the wreck
	float _blastSize = 0, _cloudDelay = -1;
	bool _blastOnGround = true;
	Vector3 _blastFoot = VZero;
	// its ammunition going off at random as it burns: how many more times, the
	// seconds to the next, and the burning pieces in the air (SimulatePops)
	struct Flung
	{
		Vector3 pos, speed;
		float left = 0, whole = 1, puff = 0;
	};
	int _popsLeft = 0;
	bool _popsHeavy = false, _settled = false;
	float _popNext = 0;
	std::vector<Flung> _flung;
	bool _burning = false;    // the flames at the smoke's foot
	float _minExplosionFactor,_maxExplosionFactor;
	Poseidon::Foundation::Time _explosionTime;
	bool _exploded;
	
	public:
	SmokeSourceVehicle
	(
		LODShapeWithShadow *shape=nullptr,
		float density=1, float size=1,
		EntityAI *owner=nullptr
	);
	~SmokeSourceVehicle() override;
	void SetExplosion( float minExp, float maxExp )
	{
		_minExplosionFactor=minExp;
		_maxExplosionFactor=maxExp;
	}

	void SimulateExplosion();
	void SimulatePops( float deltaT, SimulationImportance prec );
	void Simulate( float deltaT, SimulationImportance prec ) override;
	void Sound( bool inside, float deltaT ) override;
	void UnloadSound() override;
	void Explode(Poseidon::Foundation::Time time=TIME_MIN);
	bool ExplosionFinished() const;

	virtual Object *GetObject() const {return nullptr;}

	LSError Serialize(ParamArchive &ar) override;

	USE_FAST_ALLOCATOR
	USE_CASTING(base)
};

class SmokeSourceOnVehicle: public SmokeSourceVehicle,public AttachedOnVehicle
{
	public:
	SmokeSourceOnVehicle
	(
		LODShapeWithShadow *shape,
		float density=1, float size=1, EntityAI *owner=nullptr,
		Object *vehicle=nullptr, Vector3Par position=VZero
	);
	~SmokeSourceOnVehicle() override{}

	void UpdatePosition() override;

	Object *GetObject() const override {return _vehicle;}

	LSError Serialize(ParamArchive &ar) override;

	USE_FAST_ALLOCATOR;
};

class Explosion: public Vehicle
{
	typedef Vehicle base;

	float _exSize;
	bool _big = false; // (a heavy shell's: its flash turning into fire and smoke)
	public:
	void SetBig( bool big ) {_big=big;}
	private:
	WeaponCloudsSource _fire;
	bool _coreDone = false; // the flash's core drawn (and the flash lifted off the ground)
	bool _soundDone;
	Ref<LightPoint> _light;
	float _minLightTime;
	OLink<Vehicle> _owner; // who owned the shot

	public:
	Explosion
	(
		LODShapeWithShadow *shape,
		Vehicle *owner=nullptr, float duration=1
	);
	~Explosion() override;

	void Simulate( float deltaT, SimulationImportance prec ) override;
	void Sound( bool inside, float deltaT ) override;

	LSError Serialize(ParamArchive &ar) override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	static Explosion *CreateObject(NetworkMessageContext &ctx);
	TMError TransferMsg(NetworkMessageContext &ctx) override;

	USE_FAST_ALLOCATOR;
};

class Crater: public Smoke
{
	typedef Smoke base;

	SmokeSource _smoke1;
	SmokeSource _smoke2;
	SmokeSource _smoke3;
	DustSource _dust;
	CloudletSource _bloodDrops; // drops sprayed from a wound
	float _dustTimeToLive;
	float _size;
	bool _isSmoke;
	bool _isBlood;
	bool _isWater;
	bool _bloodSprayed = false;
	// a bullet's strike on the ground: bits of dirt thrown up with the dust, down again
	// within a second (not off metal, water or a wound)
	bool _dirtThrown = true;

public:
	Crater
	(
		LODShapeWithShadow *shape, VehicleNonAIType *type, float timeToLive=20, float size=1,
		bool smoke = true, bool blood = false, bool water = false
	);
	void Simulate( float deltaT, SimulationImportance prec ) override;
	// (scorched ground: it stays though nobody is near)
	bool _scorched = false;
	void SetScorched() {_scorched = true;}
	// a rapid-fire cannon's shell: a small puff of smoke, soon gone
	void SetCannonShell();
	// a heavy round (12.7 mm) on a vehicle's armour: a puff of grey smoke off
	// the metal rather than dust, `smoke` as much (more where it does not go through)
	void SetMetalStrike(float smoke);

	bool IsAnimated( int level ) const override {return false;} // appearence changed with Animate
	bool IsAnimatedShadow( int level ) const override {return false;} // shadow changed with Animate

	void Animate( int level ) override{} // no texture animation
	// FLIR: the ground an explosion scorched, still warmer than round it
	float ThermalHeat() const override;
	void Deanimate( int level ) override{}

	LSError Serialize(ParamArchive &ar) override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	static Crater *CreateObject(NetworkMessageContext &ctx);
	TMError TransferMsg(NetworkMessageContext &ctx) override;

	USE_FAST_ALLOCATOR;
	USE_CASTING(base)
protected:
	void Init(float timeToLive, float size, bool smoke, bool blood, bool water);
};

class CraterOnVehicle: public Crater, public AttachedOnVehicle
{
	typedef Crater base;

	public:
	CraterOnVehicle
	(
		LODShapeWithShadow *shape, VehicleNonAIType *type, float timeToLive, float size,
		Object *vehicle, Vector3Par position, Vector3Par direction
	);

	CraterOnVehicle(LODShapeWithShadow *shape, VehicleNonAIType *type); // used for serialization only

	void UpdatePosition() override;

	LSError Serialize(ParamArchive &ar) override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	static CraterOnVehicle *CreateObject(NetworkMessageContext &ctx);
	TMError TransferMsg(NetworkMessageContext &ctx) override;

	USE_FAST_ALLOCATOR;
	USE_CASTING(base)
};

class Slop : public Smoke
{
protected:
	typedef Smoke base;

	float _size;
	float _growSize; // current size (0..1)
	float _growUpTime, _growUpInv;

	Matrix4 _origTransform;

public:
	Slop(LODShapeWithShadow *shape, VehicleNonAIType *type, const Matrix4 &trans, float timeToLive = 180, float size = 1);

	void SetGrowUp( float growUp, float size )
	{
		_size = size;
		_growUpTime = growUp;
		_growUpInv = growUp > 0 ? 1 / growUp : 0;
	}

	void Simulate(float deltaT, SimulationImportance prec) override;

	bool IsAnimated( int level ) const override {return false;} // appearence changed with Animate
	bool IsAnimatedShadow( int level ) const override {return false;} // shadow changed with Animate

	void Animate( int level ) override{} // no texture animation
	void Deanimate( int level ) override{}
	
private:
	void Init(float timeToLive, float size);

	USE_FAST_ALLOCATOR;
	USE_CASTING(base)
};

class WeaponLightSource
{
protected:
	float _timeToLight;
	float _invTotalTimeToLight;
	float _lightIntensity;
	bool _lightMGun;
	Ref<LightPoint> _light;

private:
	void Init();

public:
	WeaponLightSource();
	void Start(float time, float intensity, bool mGun);
	bool Active() const;
	void Simulate(Vector3Par pos, float deltaT);
	virtual LSError Serialize(ParamArchive &ar);
};

class WeaponFireSource: public WeaponCloudsSource, public WeaponLightSource
{
	typedef WeaponCloudsSource base;
	typedef WeaponLightSource base2;

private:
	void Init();

public:
	WeaponFireSource( float interval=0.05 ); // fire shape
	WeaponFireSource( LODShapeWithShadow *shape, float interval );
	void Start( float time, float intensity, bool mGun );
	bool Active() const;
	void Simulate
	(
		Vector3Par pos, Vector3Par speed, float density, float deltaT
	);

	LSError Serialize(ParamArchive &ar) override;
};

class ObjectDestructed: public Vehicle
{
	typedef Vehicle base;

	SoundPars _soundPars;
	OLink<Object> _destroy;
	float _anim,_speed;
	Link<IWave> _sound;
	SmokeSource _dust;

	public:
	ObjectDestructed( LODShapeWithShadow *shape=nullptr );
	ObjectDestructed
	(
		Object *destroy, const SoundPars &soundPars,
		float timeToLive=3, float size=1
	);
	void Simulate( float deltaT, SimulationImportance prec ) override;

	void Sound( bool inside, float deltaT ) override;
	void UnloadSound() override;

	LSError Serialize(ParamArchive &ar) override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	static ObjectDestructed *CreateObject(NetworkMessageContext &ctx);
	TMError TransferMsg(NetworkMessageContext &ctx) override;

	USE_FAST_ALLOCATOR;
};


enum EParticleType {
  PT_Billboard,
  PT_SpaceObject
};

/*
  Using this class you can receive random values in time which will depend
  on rate of an event and maximal value to change in one event. Now it doesn't
  matter wheter you will ask for a random value ten times each second or
  one in ten seconds. The result will be in the same boundary.
  Moreover in case the rate is too small and we ask for values often than _Rate
  parameter, the result will be interpolated (this is not done yet).
  Note that to use this class you have to call Init(...) method first.
*/
class CRandomQuantity {
private:
  // Rate of the event (in NumberOfEvents/ms).
  float _Rate;
  // Maximum value to change in one event.
  float _MaxChangeInEvent;
public:
  CRandomQuantity() {
  }
  void Init(float Rate, float MaxChangeInEvent) {
    _Rate = Rate;
    _MaxChangeInEvent = MaxChangeInEvent;
  }
  /*
    According to time period dT this method will return random number within 
    specified boundary.
  */
  float Get(int dT) {
    // MaxChangeDuringPeriod 
    float MCDP = _Rate * dT * _MaxChangeInEvent;
    return (rand() * MCDP * 2) / RAND_MAX - MCDP;
  }
};

/*
  This class represents a random walk according to specified parameters. Using
  this class we can retrieve it's result in an arbitrary time. Random walk starts
  in point zero. At every event value can change by an arbitrary value in interval
  (- _MaxChangeInEvent, _MaxChangeInEvent). This class also provides a linear
  interpolation on returned values. Note that method Get(Time) must be called with
  forward time in sequence - forward walk.
*/
class CRandomWalk {
private:
  // Time period between events (ms).
  /*
    This suppose to be a reasonable value not too much bigger than rate of calling
    the Get(Time) method. (50-30 ms = 20-30 FPS). At least in a present implementation.
    That's because next values in time we receive using iteration from current
    state. It would may be better to get next point directly. (Using inv Gaus curve?).
    Value -1 means the random walk returns allways 0.
  */
  int _EventPeriod;
  // Maximum value to change in one event.
  float _MaxChangeInEvent;
  // Time of the previous event.
  Poseidon::Foundation::Time _PrevTime;
  // Value of the previous event.
  float _PrevValue;
  // Value of the next event.
  float _NextValue;
public:
  CRandomWalk() {
    _EventPeriod = -1;
  }
  void Init(int EventPeriod, float MaxChangeInEvent) {
    _EventPeriod = EventPeriod;
    _MaxChangeInEvent = MaxChangeInEvent;
    _PrevTime = Poseidon::Foundation::Time(); // Set to zero
    _PrevValue = 0;
    _NextValue = (rand() * _MaxChangeInEvent * 2) / RAND_MAX - _MaxChangeInEvent;
  }
  /*
    This method is intend for forward walk only.
  */
  float Get(Poseidon::Foundation::Time T) {
    PoseidonAssert(T > _PrevTime);
    // In case we don't use the random walk
    if (_EventPeriod == -1) return 0.0f;
    // Find the proper interval using iteration.
    Poseidon::Foundation::Time NextTime = _PrevTime.AddMs(_EventPeriod);
    while (NextTime < T) {
      _PrevValue = _NextValue;
      _NextValue += (rand() * _MaxChangeInEvent * 2) / RAND_MAX - _MaxChangeInEvent;
      _PrevTime = NextTime;
      NextTime = _PrevTime.AddMs(_EventPeriod);
    }
    // Use linear interpolation to get the value
    return (T.Diff(_PrevTime) * (_NextValue - _PrevValue)) / _EventPeriod + _PrevValue;
  }
};

/*
  This macro will return value of index (index*(aa->Size()-1)). The value will be lineary
  interpolated from 2 values around. That's why this macro needs items in the
  autoarray to be allowed to add by themselves and multiply by a float.
  Note that this macro requires at least one item to be in the AutoArray.
*/
#define AA_GETVALUELINEAR(aa,index,value) { \
  double IntegerPart; \
  float FractionPart = modf((float)(aa.Size() - 1)*(index), &IntegerPart); \
  int i = (int)IntegerPart; \
  if (i < (aa.Size() - 1)) { \
    value = aa[i] + (aa[i + 1] - aa[i]) * FractionPart; \
  } \
  else { \
    value = aa[i]; \
  } \
}

/*
  Provides a particle simulation.
*/
class CParticle : public Entity {
private:
  typedef Entity base;
  // Orientation of the particle after rotation - usually set by random.
  Matrix3 _RotOrientation0_m_Orientation;
  Matrix3 _InvRotOrientation0;
  // ----- Behaviour section -----
  // Type of the particle.
  EParticleType _Type;
  // Time period (int s) the OnTimer event will be executed with.
  float _TimerPeriod;
  // Last age of the particle OnTimer event was called.
  float _LastOnTimerScriptCalling;
	Ref<AnimationRT> _Animation;
	WeightInfo _Weights;
	Ref<Skeleton> _Skeleton;
  // ----- LifeTime & Age -----
  // Expected time for a particle to live (in s).
  float _Lifetime;
  // Actual age of a particle (in s).
  float _Age;
  // ----- State of the particle -----
  // Position of the particle in space.
  Vector3 _Position;
  // Orientation of the particle - rotation around random vector (angle).
  float _Rotation;
  // ----- Movement changes -----
  // Vector which determines direction of a movement and speed (m/s) by it's magnitude in the beginning.
  Vector3 _MoveVelocity;
  // Scalar which determines rotation speed of the particle at the beginning(rot/sec).
  float _RotationVelocity;
  // ----- Movement parameters -----
  // Weight of a particle (in kg).
  float _Weight;
  // Volume of a particle (in m^3).
  float _Volume;
  // Impact of the density of the environment to movement of the particle (0..1).
  float _Rubbing;
  // ----- Appearance -----
  // Size of the particle in time.
  /*
    Note that this variable is intend for rendering only. Not a physics computation.
  */
  AutoArray<float> _Size;
  // Color and tranpsarency of the particle in time.
  AutoArray<Color> _Color;
  // Phase of animation of the particle in time.
  AutoArray<float> _AnimationPhase;
  // ----- Random changes -----
  // Period of the random change of the direction of the particle (in s).
  float _RandomDirectionPeriod;
  // Intensity of the random change of the direction of the particle (in m/s).
  float _RandomDirectionIntensity;
  // ----- Scripts -----
  // Script which will be executed regulary in specified period.
  RString _OnTimerScript;
  // Script which will be executed before destroying the particle.
  RString _BeforeDestroyScript;
public:
  CParticle(
    LODShapeWithShadow *Shape, RString AnimationName, EParticleType PType, float TimerPeriod, float LifeTime,
    Vector3Par Position, Vector3Par MoveVelocity, float RotationVelocity,
    float Weight, float Volume, float Rubbing,
    AutoArray<float> Size, AutoArray<Color> PColor, AutoArray<float> AnimationPhase,
    float RandomDirectionPeriod, float RandomDirectionIntensity,
    RString OnTimerScript, RString BeforeDestroyScript);
  ~CParticle() override;
  void Simulate(float deltaT, SimulationImportance prec) override;
  bool IsAnimated(int level) const override;
  bool IsAnimatedShadow(int level) const override;
  void Animate(int level) override;
  void Deanimate(int level) override;
  void Draw(int level, ClipFlags clipFlags, const FrameBase &frame) override;

	USE_FAST_ALLOCATOR
};
} // namespace Poseidon
