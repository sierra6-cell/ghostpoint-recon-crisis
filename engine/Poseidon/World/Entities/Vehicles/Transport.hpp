#pragma once

#include <Poseidon/AI/VehicleAI.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>
#include <Poseidon/World/Entities/Infantry/PilotHead.hpp>
#include <Poseidon/World/Entities/Infantry/HitDecals.hpp>
#include <Poseidon/Audio/Speaker.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>

#include <Poseidon/AI/Path/PathPlanner.hpp>
#include <Poseidon/AI/FieldRepairRules.hpp>
#include <vector>

namespace Poseidon
{
struct ManCargoItem
{
	Ref<Person> man;

};

class ManCargo : public AutoArray<ManCargoItem>
{
	typedef AutoArray<ManCargoItem> base;
public:
	Person *operator [](int i) const
	{return base::operator [](i).man;}
};

class TurretType
{
	public:

	friend class Turret;
	float _minElev,_maxElev; // gun movement
	float _minTurn,_maxTurn; // turret movement
	SoundPars _servoSound;

	int _xAxisIndex; // index in memory
	int _yAxisIndex;

	Vector3 _yAxis; // rotate around this point
	Vector3 _xAxis;

	Vector3 _pos,_dir; // gun position and direction
	float _neutralXRot; // initial turret position (in model)
	float _neutralYRot; // initial turret position (in model)
	Animation _body,_gun;

	TurretType();
	void Load(const ParamEntry &cfg);
	void InitShape(const ParamEntry &cfg, LODShape *shape);

	int GetBodySelection(int level) const {return _body.GetSelection(level);}
	int GetGunSelection(int level) const {return _gun.GetSelection(level);}
};

class Turret
{
	public:
	float _yRot,_yRotWanted;
	float _xRot,_xRotWanted;
	float _elevFactor = 1; // (its elevation's speed: a struck mantle's slower, Tank::ElevationAbility)
	float _xSpeed,_ySpeed;

	Ref<IWave> _servoSound;
	float _servoVol;
	bool _gunStabilized; // compensate any orientation changes

	Turret();

	void UnloadSound();
	void Sound
	(
		const TurretType &type, bool inside, float deltaT,
		FrameBase &pos, Vector3Val speed // parent position
	);

	// (agility: its servos' speed and gain times this; an attack helicopter's gun
	// turret, slewed far faster than a tank's turret, to keep up with the
	// aircraft's own turning)
	void MoveWeapons(const TurretType &type, AIUnit *unit, float deltaT, float agility = 1 );
	void Stop(const TurretType &type);
	void GunBroken(const TurretType &type);
	void TurretBroken(const TurretType &type);

	// (planes: 2 both, 1 the gun's elevation only, 0 none: the gun moves with the hull)
	void Stabilize
	(
		const Object *obj,
		const TurretType &type, Matrix3Val oldTrans, Matrix3Val newTrans, int planes = 2
	);
	bool Aim(const TurretType &type, Vector3Val relDir);
	Matrix3 GetAimWanted() const;
	// (the same, elevated across the way the gun points at rest: a door gun's)
	Matrix3 GetAimWanted(const TurretType& type) const;

	LSError Serialize(ParamArchive &ar);
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	TMError TransferMsg(NetworkMessageContext &ctx);
	float CalculateError(NetworkMessageContext &ctx);

	Matrix4 TurretTransform(const TurretType &type) const;
	Matrix4 GunTransform(const TurretType &type) const;

	Vector3 GetCenter(const TurretType &type) const;

	void Animate
	(
		const TurretType &type, const Object *object, int level
	);
	void Deanimate(const TurretType &type, LODShape *shape, int level);

	void AnimatePoint
	(
		const TurretType &type, Vector3 &pos,
		const Object *obj, int level, int selection
	) const;
	void AnimateMatrix
	(
		const TurretType &type, Matrix4 &mat, const Object *obj, int level, int selection
	) const;
};

class Hatch
{
protected:
	AnimationRotation _animation;
	float _openAngle;

public:
	int GetSelection(int level) const {return _animation.GetSelection(level);}
	Hatch();
	void Init(LODShape *shape, const ParamEntry &par);
	void Init(LODShape *shape, const char *selection, const char *axis, float angleDegrees);
	void Open(Matrix4Par parent, LODShape *shape, int level, float value) const;
	void Restore(LODShape *shape, int level) const;
};

enum RadioMessageVehicleType
{
	RMTFirstVehicle=0x100,
	RMTVehicleMove=RMTFirstVehicle,
	RMTVehicleFire,
	RMTVehicleFormation,
	RMTVehicleCeaseFire,
	RMTVehicleSimpleCommand,
	RMTVehicleTarget,
	RMTVehicleLoad,
	RMTVehicleAzimut,
	RMTVehicleStopTurning,
	RMTVehicleFireFailed,
};

RadioMessage *CreateVehicleMessage(int type);

class IndicesVMessage : public NetworkMessageIndices
{
public:
	int vehicle;

	IndicesVMessage();
	void Scan(NetworkMessageFormatBase *format) override;
};

class RadioMessageWithTarget: public RadioMessage, public NetworkSimpleObject
{
protected:
	OLink<Transport> _vehicle;
	LinkTarget _target;

public:
	RadioMessageWithTarget() {}
	RadioMessageWithTarget( Transport *vehicle, Target *target );
	LSError Serialize(ParamArchive &ar) override;
	AIUnit *GetSender() const override;

	Target *GetTarget() const {return _target;}
	void SetTarget(Target *target) {_target = target;}

	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	TMError TransferMsg(NetworkMessageContext &ctx) override;
};

class RadioMessageVFire: public RadioMessageWithTarget
{
	typedef RadioMessageWithTarget base;
public:
	RadioMessageVFire() {}
	RadioMessageVFire( Transport *vehicle, Target *target );
	void Transmitted() override;
	const char *GetPriorityClass() override {return "UrgentCommand";}
	int GetType() const override {return RMTVehicleFire;}

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;

	void Send();

protected:
	const char *PrepareSentence(SentenceParams &params) override;
};

class RadioMessageVTarget: public RadioMessageWithTarget
{
	typedef RadioMessageWithTarget base;

public:
	RadioMessageVTarget() {}
	RadioMessageVTarget( Transport *vehicle, Target *target );
	void Transmitted() override;
	const char *GetPriorityClass() override {return "UrgentCommand";}
	int GetType() const override {return RMTVehicleTarget;}

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;

	void Send();

protected:
	const char *PrepareSentence(SentenceParams &params) override;
};

class RadioMessageVMove: public RadioMessage, public NetworkSimpleObject
{
protected:
	OLink<Transport> _vehicle;
	Vector3 _destination;

public:
	RadioMessageVMove() {}
	RadioMessageVMove( Transport *vehicle, Vector3Par pos );
	LSError Serialize(ParamArchive &ar) override;
	void Transmitted() override;
	const char *GetPriorityClass() override {return "NormalCommand";}
	int GetType() const override {return RMTVehicleMove;}
	AIUnit *GetSender() const override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	TMError TransferMsg(NetworkMessageContext &ctx) override;

	void Send();

protected:
	const char *PrepareSentence(SentenceParams &params) override;
};

class RadioMessageVAzimut: public RadioMessage, public NetworkSimpleObject
{
protected:
	OLink<Transport> _vehicle;
	float _azimut;

public:
	RadioMessageVAzimut() {}
	RadioMessageVAzimut(Transport *vehicle, float azimut);
	LSError Serialize(ParamArchive &ar) override;
	void Transmitted() override;
	const char *GetPriorityClass() override {return "NormalCommand";}
	int GetType() const override {return RMTVehicleAzimut;}
	AIUnit *GetSender() const override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	TMError TransferMsg(NetworkMessageContext &ctx) override;

	void Send();

protected:
	const char *PrepareSentence(SentenceParams &params) override;
};

enum SimpleCommand
{
	SCForward,
	SCStop,
	SCBackward,
	SCFaster,
	SCSlower,
	SCLeft,
	SCRight,
	SCFire,
	SCCeaseFire,
	SCKeyUp,
	SCKeyDown,
	SCKeySlow,
	SCKeyFast,
	SCKeyFire,
};

class RadioMessageVSimpleCommand: public RadioMessage, public NetworkSimpleObject
{
protected:
	OLink<Transport> _vehicle;
	SimpleCommand _cmd;

public:
	RadioMessageVSimpleCommand() {}
	RadioMessageVSimpleCommand( Transport *vehicle, SimpleCommand cmd );
	LSError Serialize(ParamArchive &ar) override;
	void Transmitted() override;
	const char *GetPriorityClass() override
	{
		return _cmd == SCFire || _cmd == SCCeaseFire || _cmd == SCKeyFire ? "UrgentCommand" : "NormalCommand";
	}
	int GetType() const override {return RMTVehicleSimpleCommand;}
	SimpleCommand GetCommand() const {return _cmd;}
	AIUnit *GetSender() const override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	TMError TransferMsg(NetworkMessageContext &ctx) override;

	void Send();

protected:
	const char *PrepareSentence(SentenceParams &params) override;
};

class RadioMessageVStopTurning: public RadioMessage, public NetworkSimpleObject
{
protected:
	OLink<Transport> _vehicle;
	float _azimut;

public:
	RadioMessageVStopTurning() {}
	RadioMessageVStopTurning(Transport *vehicle, float azimut);
	LSError Serialize(ParamArchive &ar) override;
	void Transmitted() override;
	const char *GetPriorityClass() override {return "NormalCommand";}
	int GetType() const override {return RMTVehicleStopTurning;}
	AIUnit *GetSender() const override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	TMError TransferMsg(NetworkMessageContext &ctx) override;

	void Send();

protected:
	const char *PrepareSentence(SentenceParams &params) override;
};

class RadioMessageVFormation:  public RadioMessage, public NetworkSimpleObject
{
protected:
	OLink<Transport> _vehicle;

public:
	RadioMessageVFormation() {}
	RadioMessageVFormation( Transport *vehicle );
	LSError Serialize(ParamArchive &ar) override;
	void Transmitted() override;
	const char *GetPriorityClass() override {return "NormalCommand";}
	int GetType() const override {return RMTVehicleFormation;}
	AIUnit *GetSender() const override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	TMError TransferMsg(NetworkMessageContext &ctx) override;

	void Send();

protected:
	const char *PrepareSentence(SentenceParams &params) override;
};

class RadioMessageVCeaseFire:  public RadioMessage
{
protected:
	OLink<Transport> _vehicle;

public:
	RadioMessageVCeaseFire() {}
	RadioMessageVCeaseFire( Transport *vehicle );
	LSError Serialize(ParamArchive &ar) override;
	void Transmitted() override;
	const char *GetPriorityClass() override {return "UrgentCommand";}
	int GetType() const override {return RMTVehicleCeaseFire;}
	AIUnit *GetSender() const override;

protected:
	const char *PrepareSentence(SentenceParams &params) override;
};

class RadioMessageVLoad: public RadioMessage, public NetworkSimpleObject
{
protected:
	OLink<Transport> _vehicle;
	int _weapon;

public:
	RadioMessageVLoad() {}
	RadioMessageVLoad(Transport *vehicle, int weapon);
	LSError Serialize(ParamArchive &ar) override;
	void Transmitted() override;
	const char *GetPriorityClass() override {return "UrgentCommand";}
	int GetType() const override {return RMTVehicleLoad;}
	int GetWeapon() const {return _weapon;}
	void SetWeapon(int weapon) {_weapon = weapon;}
	AIUnit *GetSender() const override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	TMError TransferMsg(NetworkMessageContext &ctx) override;

	void Send();

protected:
	const char *PrepareSentence(SentenceParams &params) override;
};

class RadioMessageVFireFailed: public RadioMessage, public NetworkSimpleObject
{
protected:
	OLink<Transport> _vehicle;

public:
	RadioMessageVFireFailed() {}
	RadioMessageVFireFailed(Transport *vehicle);
	LSError Serialize(ParamArchive &ar) override;
	void Transmitted() override;
	const char *GetPriorityClass() override {return "Failure";}
	int GetType() const override {return RMTVehicleFireFailed;}
	AIUnit *GetSender() const override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	TMError TransferMsg(NetworkMessageContext &ctx) override;

	void Send();

protected:
	const char *PrepareSentence(SentenceParams &params) override;
};

	
enum VehicleMoveMode
{
	VMMFormation,
	VMMMove,
	VMMBackward,
	VMMStop,
	VMMSlowForward,
	VMMForward,
	VMMFastForward,
};

enum VehicleTurnMode
{
	VTMNone,
	VTMLeft,
	VTMRight,
	VTMAbs,
};

typedef RStringB ManAnimationType;

struct ManProxy
{
	Matrix4 transform;
	int selection; // copied over from proxyObject

	ManProxy();
	bool Present() const {return selection>=0;}
};

struct LevelProxies
{
	ManProxy _driverProxy; // positioning of different crew members
	ManProxy _gunnerProxy;
	ManProxy _commanderProxy;
	AutoArray<ManProxy> _cargoProxy;
};

class TransportType: public VehicleType
{
	friend class Transport;
	friend class Tank; // (its commander given the gunner's sight: the M1A1's)

	typedef VehicleType base;

	LevelProxies _proxies[MAX_LOD_LEVELS];
	RString _crew;
	ManAction _getInAction;
	ManAction _getOutAction;

	ManVehAction _driverAction;
	ManVehAction _gunnerAction;
	ManVehAction _commanderAction;

	ManVehAction _driverInAction;
	ManVehAction _gunnerInAction;
	ManVehAction _commanderInAction;

	bool _gunnerUsesPilotView;
	bool _commanderUsesPilotView;

	bool _castDriverShadow;
	bool _castGunnerShadow;
	bool _castCommanderShadow;
	bool _castCargoShadow;

	bool _ejectDeadDriver;
	bool _ejectDeadGunner;
	bool _ejectDeadCommander;
	bool _ejectDeadCargo;

	bool _hideWeaponsDriver;
	// (the driver's own body not drawn in his own inside view, config
	// driverHideSelf: the M1s', his legs up in his periscopes' band)
	bool _driverHideSelf = false;
	bool _hideWeaponsGunner;
	bool _hideWeaponsCommander;
	bool _hideWeaponsCargo;

	AutoArray<ManVehAction> _cargoAction;
	AutoArray<bool> _cargoCoDriver;

	AutoArray<Vector3> _commanderGetInPos;
	AutoArray<Vector3> _driverGetInPos;
	AutoArray<Vector3> _gunnerGetInPos;
	AutoArray<Vector3> _cargoGetInPos;
	AutoArray<Vector3> _coDriverGetInPos;
	float _getInRadius;

	float _insideSoundCoef;
	// a command post's radios, heard near it while it stands whole (radioSound)
	SoundPars _radioSound;

	bool _hideProxyInCombat;
	bool _forceHideGunner;
	bool _forceHideDriver;
	bool _forceHideCommander;

	bool _outGunnerMayFire;
	bool _viewGunnerInExternal;
	bool _unloadInCombat;

	bool _hasDriver;
	bool _hasGunner;
	bool _hasCommander;
	// if there is no commander, commander may be driver or gunner
	bool _driverIsCommander;
	// (commanderIsGunner: the commander's seat a second gunner's, at a gun of his
	// own (commanderWeapon): the MH-60K's right door gunner; he commands nothing)
	bool _commanderIsGunner = false;

	// _viewDriver is member of VehicleType
	ViewPars _viewCargo;
	ViewPars _viewGunner;
	ViewPars _viewCommander;
	ViewPars _viewOptics;

	int _driverOpticsPos;
	int _gunnerOpticsPos;
	int _commanderOpticsPos;
	// where the sights are struck (Transport::HitSights): the model's
	// "gunnersight" and "commandersight" points, else the optics' eye points
	int _gunnerSightPos = -1;
	int _commanderSightPos = -1;
	int _citvSightPos = -1; // (the M1A2's CITV head: memory "citv")

	Ref<LODShapeWithShadow> _driverOpticsModel;
	Ref<LODShapeWithShadow> _gunnerOpticsModel;
	Ref<LODShapeWithShadow> _commanderOpticsModel;
	// (the commander turned out at his own machine gun: aimed along it, its
	// collimator (config commanderGunOpticsModel); fired from inside as well
	// (commanderGunTurnedIn: the T-80's, not the T-72's))
	Ref<LODShapeWithShadow> _commanderGunOpticsModel;
	// (a vehicle set up where it stands, the command trucks and the BRM-1:
	// deployShow[] its parts shown set up (the masts, the radar, the net),
	// deployHide[] those shown on the road (stowed); deployTime s either way)
	AutoArray<AnimationSection> _deployShow, _deployHide;
	float _deployTime = 0;
	bool _commanderGunTurnedIn = false;

	RefArray<VehicleType> _typicalCargo;

	PackedColor _driverOpticsColor;
	PackedColor _gunnerOpticsColor;
	// the gunner's optics drawn across the whole screen, as a weapon's iron sights
	// are (gunnerOpticsWide; else a 4:3 vignette with bars at the sides)
	bool _gunnerOpticsWide = false;
	// a tank's fire control (TransportFireControl.cpp): 1 the M1's (lead as the
	// turret moves), 2 the M60's (lead set at lasing); its rangefinder's reach
	int _fireControl = 0;
	float _laserRangeMax = 4000;
	// (3 the Bradley's: ranging only) its missile's crosshair off the sight's
	// centre, mils right and down (missileSightOffset[]): the missile flies there
	float _missileSightX = 0, _missileSightY = 0;
	// the pilot's gunsight (pilotSight: the Mi-24's), TransportFireControl.cpp
	int _pilotSight = 0; // (2: the cannon too, the pilot's fixed gun)
	float _pilotSightMinRange = 400, _pilotSightMaxRange = 2000; // (pilotSightRange[]: the rockets')
	float _pilotSightField = 140; // (pilotSightField: how far, in mils, its moving marks go)
	RString _pilotSightGlass; // (pilotSightGlass: its glass's texture, the reticles seen through it only)
  public:
	float MissileSightX() const {return _missileSightX;}
	float MissileSightY() const {return _missileSightY;}
	int PilotSight() const {return _pilotSight;}
	int GunnerOpticsPos() const {return _gunnerOpticsPos;}
	const RString& PilotSightGlass() const {return _pilotSightGlass;}
  private:
	PackedColor _commanderOpticsColor;

	int _maxManCargo;

	void AddProxy
	(
		ManProxy &mProxy, const ProxyObject &proxy, ManAnimationType anim
	);

public:
	TransportType( const ParamEntry *param );
	void Load(const ParamEntry &par) override;
	void InitShape() override;
	void DeinitShape() override; // before shape is unloaded

	ManAction GetGetInAction() const {return _getInAction;}
	ManAction GetGetOutAction() const {return _getOutAction;}

	ManVehAction GetDriverAction() const {return _driverAction;}
	ManVehAction GetGunnerAction() const {return _gunnerAction;}
	ManVehAction GetCommanderAction() const {return _commanderAction;}

	ManVehAction GetCargoAction(int pos) const {return _cargoAction[pos];}
	bool GetCargoIsCoDriver(int pos) const {return _cargoCoDriver[pos];}

	ManVehAction GetDriverInAction() const {return _driverInAction;}
	ManVehAction GetGunnerInAction() const {return _gunnerInAction;}
	ManVehAction GetCommanderInAction() const {return _commanderInAction;}

	bool GetOutGunnerMayFire() const {return _outGunnerMayFire;}
	bool GetViewGunnerInExternal() const {return _viewGunnerInExternal;}
	
	bool GetUnloadInCombat() const {return _unloadInCombat;}

	__forceinline int NCommanderGetInPos() const {return _commanderGetInPos.Size();}
	__forceinline int NDriverGetInPos() const {return _driverGetInPos.Size();}
	__forceinline int NGunnerGetInPos() const {return _gunnerGetInPos.Size();}
	__forceinline int NCargoGetInPos() const {return _cargoGetInPos.Size();}
	__forceinline int NCoDriverGetInPos() const {return _coDriverGetInPos.Size();}

	__forceinline Vector3Val GetCommanderGetInPos(int i) const {return _commanderGetInPos[i];}
	__forceinline Vector3Val GetDriverGetInPos(int i) const {return _driverGetInPos[i];}
	__forceinline Vector3Val GetGunnerGetInPos(int i) const {return _gunnerGetInPos[i];}
	__forceinline Vector3Val GetCargoGetInPos(int i) const {return _cargoGetInPos[i];}
	__forceinline Vector3Val GetCoDriverGetInPos(int i) const {return _coDriverGetInPos[i];}

	__forceinline float GetGetInRadius() const {return _getInRadius;}

	__forceinline int GetMaxManCargo() const {return _maxManCargo;}

	bool HasDriver() const override {return _hasDriver;}
	bool HasGunner() const override {return _hasGunner;}
	bool HasCommander() const override {return _hasCommander;}
	bool HasCargo() const override {return _maxManCargo>0;}
	__forceinline bool DriverIsCommander() const {return _driverIsCommander;}
	bool CommanderIsGunner() const {return _commanderIsGunner;}

	Threat GetStrategicThreat( float distance2, float visibility, float cosAngle ) const override;
	Threat GetDammagePerMinute
	(
		float distance2, float visibility, EntityAI *vehicle=nullptr
	) const override;

	RString GetCrew() const {return _crew;}
};

typedef TransportType VehicleTransportType;

DECL_ENUM(LockState)

class IndicesUpdateTransport : public IndicesUpdateVehicleSupply
{
	typedef IndicesUpdateVehicleSupply base;

public:
	int commander;
	int driver;
	int gunner;
	int effCommander;
	int manCargo;
	int comFireTarget;
	int lock;
	int driverHiddenWanted;
	int fuel;
	int engineOff;

	IndicesUpdateTransport();
	NetworkMessageIndices *Clone() const override {return new IndicesUpdateTransport;}
	void Scan(NetworkMessageFormatBase *format) override;
};

class Transport: public VehicleSupply
{
	typedef VehicleSupply base;

	bool _lightsOut = false; // (SetLightsOut)

public:
	// its AI crew drives without the headlights, however dark it is
	void SetLightsOut(bool out) {_lightsOut = out;}

	enum LandingMode
	{
		LMNone,
		LMLand,
		LMGetIn,
		LMGetOut,
	};

protected:
	Vector3 _driverPos; // commander gave command (VZero->invalid)
	Vector3 _dirWanted;
	VehicleMoveMode _moveMode;
	VehicleTurnMode _turnMode;
	bool _fireEnabled;
	bool _showDmg;
	bool _manualFire;
	bool _engineOff;

	float _fuel;

	// collision reverts turret to neutral so we can escape the crash
	Foundation::Time _turretFrontUntil;

	LockState _lock;

	LandingMode _landing;
	bool _heldLanded = false;

	float _azimutWanted;
	
	float _randomizer;

	Vector3 _mouseDirWanted; // driver mouse controls 

	Ref<Person> _driver; // store driver handle (when in)
	Ref<Person> _gunner; // store gunner handle (when in)
	Ref<Person> _commander; // store commander handle ("observer")
	OLink<Person> _effCommander; // who is giving commands
	
	Link<IWave> _doorSound;
	Ref<IWave> _engineSound,_envSound;
	Ref<IWave> _radioChatter; // (its radios: radioSound)
	Ref<IWave> _dmgSound;

	// commander must remember his decision
	FireDecision _commanderFire;

	float _commanderHidden;
	float _driverHidden;
	float _gunnerHidden;
	float _commanderHiddenWanted;
	float _driverHiddenWanted;
	float _gunnerHiddenWanted;

	PilotHead _head; // head movement simulation

	ManCargo _manCargo; // transported soldiers

	// crash sound parameters
	enum CrashType {CrashNone,CrashLand,CrashWater,CrashObject};
	CrashType _doCrash;
	float _crashVolume;
	// time of last crash sound (will not repeat for some time)
	Foundation::Time _timeCrash;
	Foundation::Time _getOutAfterDammage;
	Foundation::Time _explosionTime; // vehicle is going to explode

	// assined to ...
	OLink<AIGroup> _groupAssigned;
	OLink<AIUnit> _driverAssigned;
	OLink<AIUnit> _gunnerAssigned;
	OLink<AIUnit> _commanderAssigned;
	OLinkArray<AIUnit> _cargoAssigned;

	mutable OLinkArray<AIUnit> _getoutUnits;
	mutable OLinkArray<AIUnit> _getinUnits;
	mutable Foundation::Time _getinTime; // get-in time out
	mutable Foundation::Time _getoutTime; // next get out allowed (door free)

	RadioChannel _radio;

	RefArray<LightPointOnVehicle> _markers;
	RefArray<LightPointOnVehicle> _markersBlink;
	Foundation::Time _markersOn;

	Foundation::Time _showDmgValid;

	bool ConsumeFuel(float ammount);

	public:
	Transport(VehicleType *name, Person *driver, bool fullCreate=true);

	const TransportType *Type() const
	{
		return static_cast<const TransportType *>(GetType());
	}
	
	void Simulate( float deltaT, SimulationImportance prec ) override;

	float GetFuel() const override {return _fuel;}
	void Refuel(float ammount) override;

	void PlaceOnSurface(Matrix4 &trans) override;

	Vector3 GetCameraDirection( CameraType camType ) const override;
	Matrix4 InsideCamera( CameraType camType ) const override;
	int InsideLOD( CameraType camType ) const override;

	CursorMode GetCursorRelMode(CameraType camType) const override;
	bool IsVirtual( CameraType camType ) const override;
	bool IsVirtualX( CameraType camType ) const override;

	bool IsGunner( CameraType camType ) const override;

	void LimitCursor(CameraType camType, Vector3 &dir) const override;

	void LimitVirtual
	(
		CameraType camType, float &heading, float &dive, float &fov
	) const override;
	void InitVirtual
	(
		CameraType camType, float &heading, float &dive, float &fov
	) const override;

	void EngineOn() override;
	void EngineOff() override;
	bool EngineIsOn() const override {return !_engineOff;}
	bool EngineCanBeOff() const {return true;}

	void Init( Matrix4Par pos ) override;
	void InitUnits() override;

	bool ValidateCrew(Person *crew, bool complex=true) const;
	bool Validate(bool complex=true) const;
	void TrackTargets
	(
		TargetList &res, bool initialize, float trackTargetsPeriod
	) override;

	void SetDammage(float dammage) override;
	void ReactToDammage() override;

	bool EjectCrew(Person *man);
	bool EjectIfDead(Person *man);
	bool EjectIfAlive(Person *man);
	void EjectAllNotFixed();

	bool SimulateUnits( float deltaT );	// false if no pilot
	void CrashDammage( float ammount, const Vector3 &pos=VZero );

	void SelectWeaponCommander(AIUnit *unit, int weapon) override;

	virtual void AICommander(AIUnit *unit, float deltaT);
	virtual void AIPilot(AIUnit *unit, float deltaT) {}
	virtual void AIGunner(AIUnit *unit, float deltaT);

	virtual void KeyboardPilot(AIUnit *unit, float deltaT) {}
	virtual void SuspendedPilot(AIUnit *unit, float deltaT) {}
	virtual void KeyboardAny(AIUnit *unit, float deltaT);


	void AimDriver(Vector3Par direction) override;

	virtual	void FakePilot( float deltaT ) {};

	// prepare for drawing
	bool IsAnimated( int level ) const override; // appearence changed with Animate
	void Animate( int level ) override;
	void Deanimate( int level ) override;

	// (what its driver's hands are on, in its model's frame: false, as his animation has them)
	virtual bool DriverHands(HandsOnControls& hands) const { return false; }
	virtual void AnimateManProxyMatrix
	(
		int level, const ManProxy &proxy, Matrix4 &proxyTransform
	) const;
	
	// a commander laying the gunner's gun where he looks (the T-72's and T-80's:
	// config commanderOverride), the fire button held in his sight
	// (the commander's override (Tank's commanderOverride): 0 none; 1 the
	// turret's traverse brought round to his sight, the T-72's and T-80's; 2 the
	// gun laid from his CITV, the M1A2's; 3 from the gunner's sight, the M1A1's,
	// his own sight the gunner's; 2 and 3 fired by him)
	virtual int CommanderOverride() const {return 0;}
	virtual void CommanderLay(bool held, Vector3Par dir, Target *target, bool fire = false) {}
	// (the M1's loader struck: the gunner gone to load, the commander at the gun)
	virtual bool CommanderHasTurret() const {return false;}
	virtual bool GunnerLoading() const {return false;}
	// (the M1A2's commander looking through his CITV: the gun's and the CITV's
	// bearings off the hull's front, radians to the right; mode 0 scanning, 1
	// designating (the gun slewing to his line), 2 the gun on it)
	virtual bool CitvSymbology(float& gunYaw, float& citvYaw, int& mode) const {return false;}
	// (the commander looking through the gunner's sight, its picture and reticle
	// as the gunner has them, laid by the gunner: the M1A1's with manual fire on,
	// the M1A2's with its CITV down; blind, the M1A2's with both down)
	virtual bool CommanderInGunnerSight() const {return false;}
	virtual bool CommanderBlind() const {return false;}
	void DrawCitvSight(float w, float h, float gunYaw, float citvYaw, int mode);
	void DrawM32Reticle(float w, float h, float mil, float perRad);
	void SetSeekerState(EntityAI* target, int state) override {_seekerTarget = target; _seekerState = target ? state : 0;}
	OLink<EntityAI> _seekerTarget;
	int _seekerState = 0;
	bool IsManualFire() const {return _manualFire;}

	bool IsProxyHidden() const {return IsCommanderHidden();}

	bool IsCommanderHidden() const {return _commanderHidden > 0.5;}
	// the commander at his own gun turned in (the F key: the T-80's NSVT, aimed
	// and fired from inside), not laying the main gun
	bool _commanderGunStation = false;
	// set up where it stands (TransportType::_deployTime): done, or how far
	// it has got setting up or packing up (0 to 1; -1 neither)
	bool _deployed = false;
	bool _deployGoal = false;
	float _deployProgress = -1;
	public:
	bool CanDeploy() const;
	// (set up, or setting up or packing up: it stays where it is)
	bool Deployed() const {return _deployed || _deployProgress >= 0;}
	bool IsDeployedFully() const {return _deployed && _deployProgress < 0;}
	// set up (or packed up) at once (scripts, the campaign)
	void SetDeployed(bool deployed) {_deployed = deployed; _deployGoal = deployed; _deployProgress = -1;}
	// the ground under it level enough to set it up (its slope, degrees)
	bool DeployGroundFlat(float* slope = nullptr) const;
	void StartDeploy(bool deploy, AIUnit* unit);
	// the gunner's sight held on a point of the ground (an attack
	// helicopter's, F): on or off; while on, his aim (`dir`, from `eye`) kept
	// on it as the vehicle flies, his own moves carrying it to another
	void ToggleSightTrack();
	// (held on the ground under the cross; quiet: no message)
	bool StartSightTrack(bool quiet);
	// held on a vehicle (L on it: the AH-64's TADS, the V-80's Shkval), else the ground
	OLink<EntityAI> _sightTarget;
	bool SightLockAt(Vector3Par eye, Vector3Par dir);
	void ReleaseSight(const char* why);
	bool UpdateSightPoint(Vector3Par eye, Vector3 &at) override;
	bool PilotSightLock() override;
	EntityAI *SightTarget() const override {return _sightTrack ? _sightTarget.GetLink() : nullptr;}
	float PipZoom() const override;
	void DrawShkvalReticle(float w, float h, float perRad);
	// the Ka-50's head-up display (pilotSight 4), drawn with DrawPilotSight's projection
	template <class ToScreen, class Seg, class Line, class Arc>
	void DrawKa50Hud(const Camera &cam, float w, float h, float mil, ToScreen &toScreen, Seg &seg, Line &line, Arc &arc,
	                 const float (*glass)[2], int glassN);
	// the A-10A's head-up display (pilotSight 5): the gun cross, the flight path
	// marker, the pitch ladder, the gun's and the bombs' continuously computed
	// impact points, the Maverick's seeker
	template <class ToScreen, class Seg, class Line, class Arc>
	void DrawA10Hud(const Camera &cam, float w, float h, float mil, ToScreen &toScreen, Seg &seg, Line &line, Arc &arc,
	                const float (*glass)[2], int glassN);
	// the Maverick's TV picture on the cockpit's screen (pipReticle 2): its cross
	// and, locked, its track gates
	void DrawMaverickTv(float w, float h, float perRad);
	// (a free-fall bomb's station on the wing: bombStations[], the A-10's Mk 82s)
	bool BombStation(int index, Vector3 &at) const;
	// (its wreck's turret thrown off: no gunner or commander drawn in it)
	virtual bool TurretGone() const {return false;}
	bool SeekerDirection(Vector3 &dir) const override;
	// a point on the ground the pilot's sight holds (no vehicle): for a seeker
	// missile fired at it (the A-10's Maverick)
	bool SightGroundPoint(Vector3 &at) const override
	{
		if (!_sightTrack || _sightTarget)
		{
			return false;
		}
		at = _sightTrackPoint;
		return true;
	}
	// a gun's muzzle brake venting to the sides (config muzzleVents[]: the weapons;
	// the AH-64's M230, the BMP-2's 2A42), as the AK-74's and the M82's do
	WeaponCloudsSource _ventClouds[2];
	bool _ventLoaded = false;
	void StartMuzzleVents(int weapon);
	// the panel's lighting at night (an aircraft's, its power on), seen from inside
	Ref<Light> _cockpitLight;
	void CockpitLight(bool on) override;
	void SimulateMuzzleVents(Vector3Par at, Vector3Par dir, float deltaT);
	// the Mi-24's Raduga (fire control 12): held on the ground on its own while
	// its gunner looks through it, ranged all the time; its missiles ride the
	// radio beam along it: the launch tone while the helicopter points at the
	// target (within GunnerLaunchCone) with a missile selected, in its reach
	void UpdateGunnerSight(bool inSight);
	bool _gunnerLaunch = false;
	bool LaunchAuthorized(int weapon) const override;
	float _raduRange = -1; // (the Raduga's range along its line, -1 none)
	Ref<IWave> _gunnerTone;
	bool SightTracking() const {return _sightTrack;}
	// (the AH-64's TADS on a target: held on it, or its gunner's target locked)
	bool TadsLocked() const;
	// (a pilot's own locking seeker, the A-10's Maverick (config pilotSightLockView):
	// its gimbals' half-angle, rad (pilotSightGimbal, degrees, 30 by default);
	// 0 none)
	float SeekerGimbal() const;
	Vector3 SightPoint() const {return _sightTrackPoint;}
	// (the thing the sight tracks: none when held on the ground)
	EntityAI* SightTargetEntity() const {return _sightTarget.GetLink();}
	bool TrackSight(Vector3Par eye, Vector3& dir);
	bool _sightTrack = false;
	Vector3 _sightTrackPoint = VZero;
	Vector3 _sightTrackDir = VZero;
	// (the Maverick's seeker unlocked: the head's turn it starts from, taken when it
	// rests again, after a lock let go or a launch; SeekerDirection)
	mutable bool _seekerRefSet = false;
	mutable float _seekerRefAz = 0, _seekerRefEl = 0;
	bool CommanderAtGunStation() const {return _commanderGunStation;}
	void ToggleCommanderGunStation() {_commanderGunStation = !_commanderGunStation;}
	bool CommanderGunTurnedIn() const;
	// (out at his own machine gun: the commander turned out, the vehicle with one)
	bool CommanderOutAtGun() const {return CommanderGunSlot() >= 0 && !IsCommanderHidden();}
	// (this unit the commander, at his own machine gun: out at it, or at it from inside)
	bool AtCommanderGun(const AIUnit* unit) const;
	// (at it from inside: the F station, the T-80's)
	bool CommanderGunFromInside() const;
	void DrawCollimatorSight(float w, float h, float perRad);
	void DrawM36E1Sight(float w, float h, float perRad);
	void DrawHeliGunnerSight(float w, float h, float perRad);
	bool HeliGunnerSight() const override {return Type()->_fireControl >= 11 && Type()->_fireControl <= 13;}
	void HeliSightLock() override;
	void DrawPipReticle() override;
	// (drawn into the cockpit screen's picture: thicker, to show when it is shrunk)
	bool _pipThick = false;
	bool IsDriverHidden() const {return _driverHidden > 0.5;}
	bool IsGunnerHidden() const {return _gunnerHidden > 0.5;}
	bool IsPersonHidden(Person *person) const;
	void HideCommander(float hide = 1.0) {_commanderHiddenWanted = hide;}
	void HideDriver(float hide = 1.0) {_driverHiddenWanted = hide;}
	void HideGunner(float hide = 1.0) {_gunnerHiddenWanted = hide;}
	void HidePerson(Person *person, float hide = 1.0);

	virtual ManVehAction DriverAction() const;
	virtual ManVehAction CommanderAction() const;
	virtual ManVehAction GunnerAction() const;
	virtual ManVehAction CargoAction(int position) const;

	virtual float DriverAnimSpeed() const;
	virtual float CommanderAnimSpeed() const;
	virtual float GunnerAnimSpeed() const;
	virtual float CargoAnimSpeed(int position) const;

	LODShapeWithShadow *GetOpticsModel(Person *person) override;
	PackedColor GetOpticsColor(Person *person) override;
	bool GetForceOptics(Person *person) const override; 

	void DrawDiags() override;
	void DrawCameraCockpit() override;

	// draw single crew member
	void DrawCrewMember
	(
		int level,
		ClipFlags clipFlags,
		const Matrix4 &transform, const Matrix4 &invTransform,
		float dist2, float z2, const LightList &lights,
		const ManProxy &proxy, Person *man,
		bool hideWeapons
	);
	int GetCrewMemberComplexity
	(
		int level, const FrameBase &pos, float dist2,
		const ManProxy &proxy, Person *man
	) const;
	// draw crew
	void DrawProxies
	(
		int level, ClipFlags clipFlags,
		const Matrix4 &transform, const Matrix4 &invTransform,
		float dist2, float z2, const LightList &lights
	) override;
	int GetProxyComplexity
	(
		int level, const FrameBase &pos, float dist2
	) const override;
	Vector3 FindMissilePos(int index, bool &found) const;

	int PassNum( int lod ) override;
	void Draw( int level, ClipFlags clipFlags, const FrameBase &pos ) override;
	// (its own model left out of its sight for the player in it: the BRDM-2's 1PZ-2)
	virtual bool HidesSelfInOptics() const;

	// proxy access
	bool CastProxyShadow(int level, int index) const override;

	int GetProxyCount(int level) const override;
	Object *GetProxy
	(
		LODShapeWithShadow *&shape,
		int level,
		Matrix4 &transform, Matrix4 &invTransform,
		const FrameBase &parentPos, int i
	) const override;

	Matrix4 ProxyWorldTransform(const Object *obj) const override;
	Matrix4 ProxyInvWorldTransform(const Object *obj) const override;

	Texture *GetFlagTexture() override;

	virtual bool GetOpticsCamera(Matrix4 &transf, CameraType camType) const;
	// the way a crewman's optics look at rest, from forward (a door gun's sight: out of the door)
	virtual float OpticsRestYaw(const Person* man) const { return 0; }
	// The gunner's and commander's sights (their optics' eye points, turning
	// with the turret): struck from outside within EffectTuning::SightHitRadius,
	// worn by `hit` (a bullet's damage, by its energy) / SightArmor; a sight
	// worn through is destroyed: its optics blacked out, its AI aiming or
	// spotting badly.
	// (true: one of its sights struck)
	bool HitSights(Vector3Par worldPos, Vector3Par dir, float hit);
	// the marks rounds left where they struck it (HitDecals::VehicleMark)
	HitDecals _hitMarks;
	void AddHitMark(Vector3Par modelPos, Vector3Par modelDir, int kind) {_hitMarks.AddMark(*this, modelPos, modelDir, kind);}
	void DrawAfterShape(int level, const Matrix4& transform, const Matrix4& invTransform, float z2,
	                    const LightList& lights) override;
	// (a round struck near something on the outside a tank keeps there: its
	// commander's machine gun, its infrared lights (Tank))
	virtual void HitParts(Vector3Par worldPos, Vector3Par dir, float hit) {}
	// (the commander's optics from a sight of his own, the M1A2's CITV (Tank))
	virtual bool CommanderOpticsCamera(Matrix4& transf) const {return false;}
	// What is broken on it, for an engineer (FieldRepair): his work, the spares
	// it has left, one of them used, a part put right (0) or broken (1, the
	// sample mission's test); a fire on it; parts of it
	// torn off (only a workshop's work).
	virtual std::vector<FieldRepair::Fault> Faults() const;
	virtual void SetPartHit(FieldRepair::Part part, float hurt);
	const int (&Spares())[FieldRepair::SpareKinds];
	void UseSpare(FieldRepair::Part part);
	virtual bool IsBurning() const {return false;}
	virtual bool BeyondRepair() const {return false;}
	virtual bool IsTracked() const {return false;}
	// (the sights and spares as well, and wanting it with only a part broken)
	void Repair(float ammount = 1.0) override;
	float NeedsRepair() const override;
	int _spares[FieldRepair::SpareKinds] = {-1}; // (-1: not yet counted)
	bool CitvBroken() const {return _sightHit[2] >= 1;}
	bool PilotSightBroken() const {return _sightHit[3] >= 1;}
	bool SightDestroyed(const Person *man) const;
	// The gunner's backup with his day sight shot away: 0 none (blind); 1 his
	// night channel (config nightOptics: the T-72's and T-80's), the image
	// intensifier for the day sight, no laser, the range set by hand; 2 an
	// auxiliary telescope (config auxiliarySight: the M1's GAS), 8x, its own
	// fixed reticle's range lines and stadia, no laser, no computer, no lead,
	// no thermal
	int BackupSight(const Person *man) const;
	void DrawGASSight(float w, float h, float perRad);
	float OpticsSight() const override;
	float EyeSight() const override;
	// the range its gunner has set a weapon's sights to (CfgWeapons
	// sightRangeMax: the static guns' leaf sights), as a soldier's (Man)
	float SightRangeFor(const WeaponType *weapon) const override;
	bool PlateSight(float &range, float &drop) const override;
	void StepSightRange(int step) override;
	AutoArray<const WeaponType *> _sightRangeWeapon;
	AutoArray<float> _sightRange;
	// fire control (TransportFireControl.cpp): the lased range, the lead
	// (rad, right and up), the sight's recent way (for the turret's rate)
	struct FireControlSample
	{
		float time, yaw, pitch;
	};
	std::vector<FireControlSample> _fcTrack;
	float _fcRange = 0;
	bool _fcNoReturn = false;
	float _fcLeadX = 0, _fcLeadY = 0;
	// (the lead put into the gun, the reticle left on the target: the M1A2's
	// fire control (config leadInGun); the M1A1's draws the reticle back by it)
	bool LeadInGun() const;
	// (the gun's lead now, radians to the right of where the sight is laid)
	float GunLead() const {return LeadInGun() ? _fcLeadX : 0;}
	float ShellLead(int weapon) const override {return weapon == SelectedWeapon() ? GunLead() : 0;}
	bool HasFireControl() const override;
	bool CanLase() const override;
	// the range last lased, when (the AH-1F's display: L)
	float _fcLasedAt = -1;
	// the T-72B's UVBU: the lead its gunner must lay off, Soviet mils (+ right),
	// worked out at lasing from his tracking (shown, not applied)
	float _fcLeadMils = 0;
	bool _fcLeadShown = false;
	// the guided missile last fired, and when: the AH-1F's post-launch window
	OLink<Object> _guidedShot;
	float _guidedShotAt = -1;
	void NoteShot(Object* shot, const AmmoType* ammo);
	bool LaseRange() override;
	void DrawFireControl() override;
	void TrackFireControl();
	// (every frame, whoever looks: the gun's way tracked, the M1's and the
	// T-80's lead worked out from it)
	void UpdateFireControl();
	bool FireControlRate(float over, float &yawRate, float &pitchRate) const;
	void FireControlRound(float &speed, float &drag) const;
	void DrawBradleySight(float w, float h, float mil);
	void DrawStingerMarks(float w, float h, float mil, PackedColor color, bool russian = false);
	// the 9P31's (BRDM-2 Strela-1, fireControl 15): its optical sight's cross and
	// the seeker's marks (DrawStingerMarks)
	void DrawStrelaSight(float w, float h, float mil);
	void DrawVulcanSight(float w, float h, float mil, float perRad);
	void DrawPZ2Sight(float w, float h, float mil, float perRad);
	void DrawITASSight(float w, float h);
	void DrawTPDK1Sight(float w, float h, float perRad);
	void DrawBPKSight(float w, float h, float perRad);
	// the T-55's TSh2B-32P (fireControl 14)
	void DrawTSh2Sight(float w, float h, float perRad);
	void Draw1G42Sight(float w, float h, float perRad);
	void DrawMortarSight(float w, float h, float perRad);
	// (a mortar's charge for its lay, 0 the least; -1 none)
	virtual int MortarCharge() const { return -1; }
	virtual float MortarFlightTime() const { return -1; }
	virtual float MortarSplashIn() const { return -1000; }
	// a howitzer's direct-fire telescope (fire control 10 at low angle: the
	// M198's M138, the D-30's OP4M-45), the lights key in its gunner's sight
	// changing to it and back: the gun laid on what the crosshair is on, raised
	// by the range set on the telescope's scale, the full charge
	bool HasDirectTelescope() const override { return false; }
	// (a vehicle's parts charred by their damage, its hitpoints' materials:
	// faintly while it lives; a wreck lightly all over, about 63% bright, and
	// darker the worse each part was hurt or burnt, down to about 28%)
	float CharBrightness(float dammage) const override
	{
		return IsDammageDestroyed() ? 0.63f - 0.35f * dammage : 1 - 0.35f * dammage;
	}
	void ToggleDirectTelescope() override { _fcDirect = HasDirectTelescope() && !_fcDirect; }
	bool _fcDirect = false;
	float _fcDirectRange = 0;
	void DrawHowitzerTelescope(float w, float h, float perRad);
	void DrawPilotSight();
	// The AH-64's pilot's IHADSS (config pilotIhadss: 1 the A's, 2 the D's), its
	// symbology over his view (World::IhadssOn, the optics key): heading,
	// airspeed, radar altitude, the horizon, his line of sight
	void DrawIhadss();
	// the AH-1F's head-up display (pilotSight 3), drawn with DrawPilotSight's
	// projection and its lines clipped to the glass
	template <class ToScreen, class Seg, class Line, class Arc>
	void DrawAH1Hud(const Camera& cam, float w, float h, float mil, ToScreen& toScreen, Seg& seg, Line& line, Arc& arc,
	                const float (*glass)[2], int glassN);
	// the engine's torque for a cockpit's display, percent (-1: none)
	virtual float DisplayTorque() const { return -1; }
	// (its missile proxies lost with a pod shot away, by id - 1: not drawn, not counted)
	virtual unsigned long long LostMissileProxies() const { return 0; }
	bool PredictRocketImpact(int weapon, Vector3 &impact, float atRange = -1, Vector3* at = nullptr) const;
	Ref<IWave> _sightTone; // (the pilot's: the missile can be launched)
	bool _fcRadar = false; // (the Vulcan's ranging radar on)
	// (gunner, commander)
	float _sightHit[4] = {0, 0, 0, 0}; // (the gunner's, the commander's, the CITV, a helicopter pilot's: the PNVS)
	bool GetProxyCamera(Matrix4 &transf, CameraType camType) const;

	void PerformFF( FFEffects &effects ) override;

	void Sound( bool inside, float deltaT ) override;
	void UnloadSound() override;

	virtual float GetEngineVol( float &freq ) const {freq=1;return 0;}
	virtual float GetEnvironVol( float &freq ) const {freq=1;return 0;}
	virtual Vector3 GetEnginePos() const; // sound source position in model coord
	virtual Vector3 GetEnvironPos() const; // sound source position in model coord
		
	AIUnit *DriverBrain() const;
	AIUnit *GunnerBrain() const;
	AIUnit *CommanderBrain() const;

	AIUnit *ObserverUnit() const override;
	AIUnit *CommanderUnit() const override;
	AIUnit *PilotUnit() const override;
	AIUnit *GunnerUnit() const override;
	AIUnit *EffectiveGunnerUnit() const override;

	TargetSide GetTargetSide() const override;

	float VisibleLights() const override; // visibility

	bool QIsManual() const override;
	bool QIsManual(const AIUnit *unit) const;

	RadioChannel &GetRadio() {return _radio;}
	const RadioChannel &GetRadio() const {return _radio;}

	VehicleMoveMode GetMoveMode() {return _moveMode;}
	bool IsFireEnabled();

	LockState GetLock() const {return _lock;}
	void SetLock(LockState lock) {_lock = lock;}

	bool StopAtStrategicPos() const override;

	void FormationPilot( float &speedWanted, float &headChange, float &turnPredict ) override;
	void LeaderPilot( float &speedWanted, float &headChange, float &turnPredict ) override;
	void CommandPilot(float &speedWanted, float &headChange, float &turnPredict);

	private:
	float CalculateDriverPos(float &headChange, float minDist);

	public:

	void ShowDammage(int part) override;

	void ReceivedMove( Vector3Par tgt );
	void ReceivedTarget(Target *tgt);
	void ReceivedFire(Target *tgt);
	void ReceivedJoin();
	void ReceivedCeaseFire();
	void ReceivedSimpleCommand( SimpleCommand cmd );
	void ReceivedLoad(int weapon);
	void ReceivedAzimut(float azimut);
	void ReceivedStopTurning(float azimut);

	void SendMove( Vector3Par pos );
	void SendTarget(Target *tgt);
	void SendFire(Target *tgt);
	void SendJoin();
	void SendSimpleCommand( SimpleCommand cmd );
	void SendLoad(int weapon);
	void SendAzimut(float azimut);
	void SendStopTurning(float azimut);
	void SendFireFailed();

	OLinkArray<AIUnit> &WhoIsGettingOut() {return _getoutUnits;}
	OLinkArray<AIUnit> &WhoIsGettingIn() {return _getinUnits;}

	const OLinkArray<AIUnit> &WhoIsGettingOut() const {return _getoutUnits;}
	const OLinkArray<AIUnit> &WhoIsGettingIn() const {return _getinUnits;}

	void GetInStarted( AIUnit *unit );
	void GetOutStarted( AIUnit *unit );
	void GetInFinished( AIUnit *unit ); // done/canceled
	void GetOutFinished( AIUnit *unit ); // done/canceled

	void WaitForGetIn(AIUnit *unit);
	void WaitForGetOut(AIUnit *unit);
	void LandStarted(LandingMode landing);
	// (held on the ground: the landing stands, and the pilot with it, until let go)
	void LandFinished() {if (!_heldLanded) _landing = LMNone;}
	void HoldLanded(bool hold) {_heldLanded = hold;}

	virtual bool IsStopped() const;
	// no getting out (or ejecting) now: a helicopter in the air
	virtual bool StaysAboard() const {return false;}
	// the commander's own machine gun's slot (-1: none), and whether the AI
	// commander is out at it
	virtual int CommanderGunSlot() const {return -1;}
	// (its next rate, the weapons key at it: the M85's high and low)
	virtual void ToggleCommanderGunRate() {}
	virtual bool CommanderMansGun() const {return false;}
	bool CanCancelStop() const override;

	Foundation::Time GetGetOutTime() const {return _getoutTime;}
	void SetGetOutTime( Foundation::Time time ){_getoutTime=time;}

	Foundation::Time GetGetInTimeout() const {return _getinTime;}
	void SetGetInTimeout(Foundation::Time time) {_getinTime = time;}

	Vector3 GetUnitGetInPos(AIUnit *unit);
	Vector3 GetUnitGetOutPos(AIUnit *unit);

	AIGroup *GetGroupAssigned();
	AIUnit *GetDriverAssigned();
	AIUnit *GetGunnerAssigned();
	AIUnit *GetCommanderAssigned();
	int NCargoAssigned();
	AIUnit *GetCargoAssigned(int i);
	void RemoveAssignement(AIUnit *unit);
	void AssignGroup(AIGroup *grp);
	void AssignDriver(AIUnit *unit);
	void AssignGunner(AIUnit *unit);
	void AssignCommander(AIUnit *unit);
	void AssignCargo(AIUnit *cargo);
	void EmptyCargo() {_cargoAssigned.Clear();}

	Person *Driver() const {return _driver;}
	Person *Commander() const {return _commander;}
	Person *Gunner() const {return _gunner;}
	// Where `man` sits, in model space: his seat (the inside views' when he's
	// inside, the outside view's when he's out of his hatch); false if he has none
	bool CrewSeat(const Person *man, Vector3 &modelPos) const;

	void DriverConstruct( Person *driver );

	private:
	void GetInAny(Person *driver, bool sound, const char *name);
	void GetOutAny(const Matrix4 & outPos, Person *driver, bool sound, const char *name);

protected:
	virtual Vector3 GetDriverGetInPos(Person *person, Vector3Par pos) const;
	virtual Vector3 GetCommanderGetInPos(Person *person, Vector3Par pos) const;
	virtual Vector3 GetGunnerGetInPos(Person *person, Vector3Par pos) const;
	virtual Vector3 GetCargoGetInPos(Person *person, Vector3Par pos) const;
	virtual Vector3 GetCoDriverGetInPos(Person *person, Vector3Par pos) const;

	virtual Vector3 GetDriverGetOutPos(Person *person) const;
	virtual Vector3 GetCommanderGetOutPos(Person *person) const;
	virtual Vector3 GetGunnerGetOutPos(Person *person) const;
	virtual Vector3 GetCargoGetOutPos(Person *person) const;

	float GetGetInRadius() const {return Type()->GetGetInRadius();}

	public:
	virtual Vector3 GetStopPosition() const;

	void GetInDriver( Person *driver, bool sound=true);
	void GetOutDriver( const Matrix4 & outPos, bool sound=true);
	bool QIsDriverIn() const {return _driver!=nullptr;}

	void GetInGunner( Person *man, bool sound=true );
	void GetOutGunner( const Matrix4 &outPos, bool sound=true);
	bool QIsGunnerIn() const {return _gunner!=nullptr;}

	void GetInCommander( Person *man, bool sound=true);
	void GetOutCommander( const Matrix4 &outPos, bool sound=true);
	bool QIsCommanderIn() const {return _commander!=nullptr;}

	void GetInCargo( Person *driver, bool sound=true, int posIndex=-1);
	void GetOutCargo( Person *driver, const Matrix4 &outPos, bool sound=true);
	const ManCargo &GetManCargo() const {return _manCargo;}
	int GetManCargoSize() const;
	int GetFreeManCargo() const;

	int GetMaxManCargo() const {return Type()->_maxManCargo;}
	float GetMaxFuelCargo() const {return Type()->_maxFuelCargo;}
	float GetMaxRepairCargo() const {return Type()->_maxRepairCargo;}
	float GetMaxAmmoCargo() const {return Type()->_maxAmmoCargo;}
	bool IsAttendant() const {return Type()->_attendant;}

	float GetFreeFuelCargo() const {return Type()->_maxFuelCargo-GetFuelCargo();}
	float GetFreeRepairCargo() const {return Type()->_maxRepairCargo-GetRepairCargo();}
	float GetFreeAmmoCargo() const {return Type()->_maxAmmoCargo-GetAmmoCargo();}

	float GetExplosives() const override; // how much explosives is in

	float NeedsLoadFuel() const override;
	float NeedsLoadAmmo() const override;
	float NeedsLoadRepair() const override;

	virtual bool IsPossibleToGetIn() const;
	virtual bool IsWorking() const;
	bool IsAbleToMove() const override;
	bool IsAbleToFire() const override;

	float CalculateTotalCost() const override;
	
	RString GetActionName(const UIAction &action) override;
	void PerformAction(const UIAction &action, AIUnit *unit) override;

	void GetActions(UIActions &actions, AIUnit *unit, bool now) override;

	void ChangePosition(UIActionType type, Person *soldier);

	bool QCanIBeIn( Person *who ) const;

	virtual bool QCanIGetIn( Person *who=nullptr ) const;
	virtual bool QCanIGetInGunner( Person *who=nullptr ) const;
	virtual bool QCanIGetInCommander( Person *who=nullptr ) const;
	virtual bool QCanIGetInCargo( Person *who=nullptr ) const;
	virtual bool QCanIGetInAny( Person *who=nullptr ) const;

	virtual void DammageCrew( EntityAI *killer, float howMuch, RString ammo );
	void HitBy( EntityAI *owner, float howMuch, RString ammo ) override;
	void Destroy( EntityAI *killer, float overkill, float minExp, float maxExp  ) override; // overkill==1 means no overkill
	virtual void Eject( AIUnit *unit ); // eject is possible
	virtual void Land(); // start landing autopilot
	virtual void CancelLand(); // start landing autopilot

	LSError Serialize(ParamArchive &ar) override;

	NetworkMessageType GetNMType(NetworkMessageClass cls) const override;
	static NetworkMessageFormat &CreateFormat
	(
		NetworkMessageClass cls,
		NetworkMessageFormat &format
	);
	TMError TransferMsg(NetworkMessageContext &ctx) override;
	float CalculateError(NetworkMessageContext &ctx) override;
	void DestroyObject() override;

	void ResetStatus() override;

	void UpdateStopTimeout();

	USE_CASTING(base)
};

typedef Transport VehicleTransport;

}  // namespace Poseidon
