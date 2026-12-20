#pragma once

#include <Poseidon/World/Entities/Vehicles/Transport.hpp>

namespace Poseidon
{
class ThingType: public TransportType
{
	protected:
	friend class Thing;
	friend class ThingEffectLight;

	typedef VehicleTransportType base;
	float _submerged; // some thing submerge slowly under ground
	// _submerged<=0 should be interpreted as 0, it just make submerging
	// to start later
	float _submergeSpeed; // how fast do we submerge
	float _timeToLive;
	bool _disappearAtContact;
	bool _charred = false; // (a wreck's part thrown off: burnt black as the wreck is)

	public:
	ThingType( const ParamEntry *param );
	~ThingType() override;

	void Load(const ParamEntry &par) override;

};

// The angular momentum that spins `body` at `omega` (rad/s, world), by its own
// inertia (a wreck's part thrown off: TankOrCar.cpp)
Vector3 MomentumFor(const Vehicle& body, Vector3Par omega);

class Thing: public VehicleSupply
{
	protected:
	enum CrashType {CrashNone,CrashLand,CrashWater,CrashObject};
	CrashType _doCrash;
	float _crashVolume;
	// time of last crash sound (will not repeat for some time)
	Foundation::Time _timeCrash;
	float _submerged; // some thing submerge - see ThingType
	bool _isCloudlet;
	// (s it flies through other objects: a wreck's part thrown off clear of
	// the hull it starts inside, not stopped by it)
	float _ignoreObjects = 0;

	typedef VehicleSupply base;

	public:
	Thing( VehicleType *name );
	// (thrown: woken (a new thing starts at rest, touching), flying through
	// other objects that long)
	void IgnoreObjectsFor(float seconds);
	// (still flying through: what it starts inside is not pushed off by it either)
	bool IgnoringObjects() const {return _ignoreObjects > 0;}
	
	const ThingType *Type() const
	{
		return static_cast<const ThingType *>(GetType());
	}
	Vector3 Friction( Vector3Par speed );

	void Simulate( float deltaT, SimulationImportance prec ) override;

	float Rigid() const override {return 1;} // how much energy is transfered in collision

	void CrashDammage( float ammount, const Vector3 &pos=VZero );
	void GetMaterial(TLMaterial &mat, int index) const override;

	// building are usually empty
	void Sound( bool inside, float deltaT ) override;
	void UnloadSound() override;

	void DrawDiags() override;
	bool QIsManual() const override {return false;}

	void SetCloudlet(bool val) {_isCloudlet = val;}

	Matrix4 InsideCamera( CameraType camType ) const override;
	int InsideLOD( CameraType camType ) const override;
	
	// no get-in to buildings
	bool QCanIGetIn( Person *who = nullptr ) const {return false;}

	bool IsAnimated( int level ) const override; // appearence changed with Animate
	bool IsAnimatedShadow( int level ) const override; // shadow changed with Animate
	void Animate( int level ) override;
	void Deanimate( int level ) override;

	USE_CASTING(base)
};

class ThingEffect: public Thing
{
	typedef Thing base;

	public:
	ThingEffect( VehicleType *name );

	USE_CASTING(base)
};

class ThingEffectLight: public Vehicle
{
	protected:
	enum CrashType {CrashNone,CrashLand,CrashWater,CrashObject};
	CrashType _doCrash;
	float _crashVolume;
	// time of last crash sound (will not repeat for some time)
	Foundation::Time _timeCrash;
	float _submerged; // some thing submerge - see ThingType
	float _timeToLive;

	bool _isCloudlet;

	typedef Vehicle base;

	public:
	ThingEffectLight( ThingType *name );

	const ThingType *Type() const
	{
		return static_cast<const ThingType *>(GetNonAIType());
	}
	Vector3 Friction( Vector3Par speed );

	void Simulate( float deltaT, SimulationImportance prec ) override;

	float Rigid() const override {return 1;} // how much energy is transfered in collision

	void Sound( bool inside, float deltaT ) override;
	void UnloadSound() override;

	void SetCloudlet(bool val) {_isCloudlet = val;}

	bool IsAnimated( int level ) const override; // appearence changed with Animate
	bool IsAnimatedShadow( int level ) const override; // shadow changed with Animate
	void Animate( int level ) override;
	void Deanimate( int level ) override;

	USE_CASTING(base)
	USE_FAST_ALLOCATOR
};

enum ThingEffectKind
{
	TEGround,
	TEArmor,
	TEHouse,
	TECartridge,
	NThingEffectKind
};

// create thing for given type - exact class name is randomized
// also adds it to World and Landscape
Entity *CreateThingEffect
(
	ThingEffectKind kind, // kind
	Matrix4Val pos, Vector3Val vel // position and velocity
);

// create thing with a known type
// also adds it to World and Landscape

Entity *CreateThing
(
	VehicleType *type, // kind
	Matrix4Val pos, Vector3Val vel // position and velocity
);

// we also might want to set angular velocity
// but this can be accomplised via AddImpulse()

}  // namespace Poseidon
