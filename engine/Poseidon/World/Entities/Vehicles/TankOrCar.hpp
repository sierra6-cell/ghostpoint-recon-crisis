#pragma once

#include <Poseidon/World/Entities/Vehicles/Tracks.hpp>
#include <Poseidon/World/Entities/Vehicles/GearBox.hpp>

#include <Poseidon/World/Entities/Vehicles/Transport.hpp>
#include <Poseidon/World/Entities/Weapons/Shots.hpp>

#include <Poseidon/World/Scene/Indicator.hpp>


namespace Poseidon
{
class TankOrCarType: public TransportType
{
	typedef TransportType base;
	friend class TankOrCar;
	friend class Car;
	friend class Tank;
	friend class TankWithAI;

	protected:
	Indicator _speedIndicator, _speedIndicator2, _rpmIndicator;

	Vector3 _pilotPos;
	Vector3 _outPilotPos;
	Vector3 _exhaustPos,_exhaustDir;

	SoundPars _gearSound;

	AnimationSection _brakeLights;

	HitPoint _engineHit;
	Vector3 _enginePos; // where it smokes from when damaged

	bool _outPilotOnTurret;
	bool _hasExhaust;
	bool _canFloat; // is able to move in water

	public:

	TankOrCarType( const ParamEntry *param );
	void Load(const ParamEntry &par) override;
	void InitShape() override;

	// the parts a wreck can lose (its turret, road wheels, tracks): each a
	// selection of its model, hidden on the wreck once shed, and the thing
	// thrown off in its place (CfgVehicles GR_Wreck_<model>_<part>, made by the
	// mod's build from the model; none without)
	enum class WreckKind { Turret, Wheel, Track };
	struct WreckPart
	{
		RStringB selection;
		RStringB thing;
		WreckKind kind;
		Animation section; // (shed: its vertices shrunk away to the middle, inside the hull)
	};
	std::vector<WreckPart> _wreckParts;
	bool _autoloader = false; // (a Soviet autoloader's carousel: an ammunition hit tosses the turret)
};

class IndicesUpdateTankOrCar : public IndicesUpdateTransport
{
	typedef IndicesUpdateTransport base;

public:
	int pilotBrake;

	IndicesUpdateTankOrCar();
	NetworkMessageIndices *Clone() const override {return new IndicesUpdateTankOrCar;}
	void Scan(NetworkMessageFormatBase *format) override;
};

class TankOrCar: public Transport
{
	public:
	// (FLIR) its gun's barrel, its engine, its exhaust
	int ThermalHotspots(float out[24]) const override;
	private:
	typedef Transport base;
	protected:

	float _rpm,_rpmWanted;
	GearBox _gearBox;
	DustSource _leftDust,_rightDust;
	// (in the snow: powder and clumps instead of dust; VehicleSnowSpray.hpp)
	DustSource _leftSnow,_rightSnow,_leftClumps,_rightClumps;
	Link<IWave> _gearSound;

	ExhaustSource _exhaust;
	// the smoke of a damaged engine (a fresh one each time the last runs out)
	OLink<Entity> _engineSmoke;

	bool _pilotBrake;
	Foundation::Time _lastPilotBrake; // avoid flashing lights

	// sometimes vehicles goes "flying" - e.g. after hit (impulse)
	Foundation::Time _freeFallUntil;

	public:
	TankOrCar( VehicleType *name, Person *driver );

	const TankOrCarType *Type() const
	{
		return static_cast<const TankOrCarType *>(GetType());
	}

	void Simulate( float deltaT, SimulationImportance prec ) override;

	virtual void AnimateSpeedIndicator(Matrix4 &trans, int level);

	void Animate( int level ) override;
	void Deanimate( int level ) override;

	// destroyed: some parts thrown off (ShedWreckParts)
	void Destroy(EntityAI *killer, float overkill, float minExp, float maxExp) override;
	void ShedWreckParts();
	unsigned _wreckShed = 0; // (its wreck's parts gone: TankOrCarType::_wreckParts' bits)
	// (destroyed: its parts to be thrown once its fireball has begun, at
	// _shedAt (Glob.time, s; < 0 not yet known))
	bool _shedPending = false;
	float _shedAt = -1;
	// (some of the parts thrown left burning where they land a while: each,
	// its fire's start and end, s, its size, its next flame)
	struct DebrisFire
	{
		Ref<Object> thing;
		float start, end, size, next;
	};
	std::vector<DebrisFire> _debrisFires;
	// (those fires burning: a car's as a tank's, the owner 12-19)
	void SimulateDebrisFires(float deltaT);
	// A flame burning where it is (a fire on the hull, a wreck's, a part's):
	// the flame sheet standing on the spot, its own flicker its only motion;
	// living `life` s at the least, so a wreck simulated seldom keeps burning
	// between its steps rather than going out and flaring up again (the owner 12-19)
	static void SteadyFlameAt(Vector3Par pos, Vector3Par vel, float size, float life);
	// (how long a flame dropped in a step of `deltaT` s must live to last to
	// the next one)
	static float FlameLife(float deltaT) { return deltaT * 1.6f > 0.7f ? deltaT * 1.6f : 0.7f; }
	// (its parts' damage at the least once it is a wreck: none, each part as
	// hurt as it was; Transport::CharBrightness chars a wreck lightly all over)
	virtual float WreckCharBase() const { return 0.0f; }
	// (its turret tossed when it is destroyed: 1 always, 0 never, -1 by chance;
	// a tank with components (Tank::ComponentHit) only by its ammunition)
	int _forceToss = -1;
	bool TurretGone() const override
	{
		for (size_t i = 0; _wreckShed && i < Type()->_wreckParts.size(); i++)
		{
			if ((_wreckShed & (1u << i)) && Type()->_wreckParts[i].kind == TankOrCarType::WreckKind::Turret)
			{
				return true;
			}
		}
		return false;
	}

	void SimulateExhaust( float deltaT, SimulationImportance prec );

	// its engine shot to pieces: it stops, and does not start again till repaired
	bool EngineWrecked() const { return GetHit(Type()->_engineHit) >= 0.9f; }
	void EngineOn() override;

	float GetSteerAheadSimul() const override;
	float GetSteerAheadPlan() const override;

	float GetPrecision() const override;

	virtual float Thrust() const = 0;
	virtual float ThrustWanted() const = 0;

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
