#pragma once

#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/Season.hpp>
#include <Poseidon/World/Entities/Weapons/WeaponHandling.hpp>
#include <Poseidon/World/Entities/Weapons/Weapons.hpp>

// Ghostpoint particle and tracer tuning.
//
// The stock effects take most of their values from CfgCloudlets and the
// vehicles' configs, so these work as multipliers on top of whatever the config
// gives, applied once after the effect is loaded:
// - dust behind vehicles starts small and keeps growing for 45 s,
//   thinning out all the while, hanging in the air rather than falling;
// - dust from bullet impacts behaves like the vehicle dust, paler and fainter;
// - blood from bullet hits is a wide, faint cloud with a spray of small drops;
// - infantry guns give off more smoke, like a vehicle's exhaust but a lighter
//   blue and fainter;
// - weapons without their own muzzle flash (the imported Ghost Recon guns) get a
//   small, short flash drawn at the muzzle, smaller than the stock flashes;
// - tracers are drawn as a streak of a set width in metres, at least a set
//   share of the screen height wide, not a fixed three-pixel line.

namespace Poseidon::EffectTuning
{
// Vehicle dust (cars, motorcycles, tanks). Each cloudlet fades and grows over
// its whole life: it is born at VehicleDustGrowFrom of its full size, reaches
// the full size as it fades out, and is gone after about 46 s (stock 1.7 s).
constexpr float VehicleDustSize = 8.5f;       // x stock full cloudlet size (was 6.4 every 0.1 s: fewer, larger; the owner 12-31)
constexpr float VehicleDustGrowFrom = 0.4f;   // size at birth, as a share of the full size
constexpr float VehicleDustGrowUp = 45.0f;    // seconds to grow to full size (stock 0.2)
constexpr float VehicleDustDuration = 0.5f;   // seconds at full strength before fading (stock 0.5)
constexpr float VehicleDustFadeOut = 45.0f;   // seconds to fade away (stock 1)
constexpr float VehicleDustAlpha = 0.42f;     // x stock; many cloudlets overlap
constexpr float VehicleDustInterval = 0.17f;  // seconds between cloudlets per side (stock 0.05)
constexpr float VehicleDustSwing = 7.0f;      // seconds there and back through its flipbook (FlipSwing.hpp)
// Hanging in the air: gravity, fastest fall and fastest rise (stock -2, -3, +3).
constexpr float VehicleDustAccY = -0.02f;
constexpr float VehicleDustMaxFall = 0.05f;
constexpr float VehicleDustMaxRise = 0.15f;
// On snow: a low, bright spray of loose snow thrown up behind, falling back in
// a couple of seconds, not a cloud that hangs (the owner 12-31). By its speed,
// whatever the ground under the snow.
constexpr float SnowSprayFrom = 0.3f;     // the season's snow from which it is this
constexpr float SnowSpraySize = 0.42f;    // x the dust's
constexpr float SnowSpraySource = 0.5f;   // x the dust's: near the wheel
constexpr float SnowSprayAlpha = 0.34f;   // absolute
constexpr float SnowSprayGrowUp = 1.3f, SnowSprayDuration = 0.25f, SnowSprayFadeOut = 1.7f;
constexpr float SnowSprayAccY = -2.2f, SnowSprayMaxFall = 1.6f, SnowSprayMaxRise = 1.3f;
constexpr float SnowSprayInterval = 0.07f;
constexpr float SnowSpraySwing = 3.0f;
constexpr float SnowSprayFull = 14.0f;    // m/s at which it is thickest

// Bullet impact dust: like the vehicle dust, but paler and fainter. Each puff
// is born at ImpactDustGrowFrom of its size, grows and thins out for 15 s
// (smaller, fainter and shorter-lived than they were: a machine gun's burst
// raised a lasting cloud).
constexpr float ImpactDustSize = 10.0f;       // x stock
constexpr float ImpactDustSourceSize = 1.5f;  // x stock
constexpr float ImpactDustAlpha = 0.035f;     // absolute (the vehicle dust is about 0.17)
inline const Color ImpactDustColor(0.62f, 0.58f, 0.48f); // vehicle dust is (0.51, 0.46, 0.33)
// Low and settling: initial lift (m/s), gravity, fastest fall and fastest rise.
// The stock lift of 2 m/s with the vehicle dust's near-zero gravity built a column.
constexpr float ImpactDustLift = 0.5f;
constexpr float ImpactDustAccY = -0.3f;
constexpr float ImpactDustMaxFall = 0.1f;
constexpr float ImpactDustMaxRise = 0.1f;
constexpr float ImpactDustGrowFrom = 0.3f;
constexpr float ImpactDustGrowUp = 15.0f;
constexpr float ImpactDustDuration = 0.5f;
constexpr float ImpactDustFadeOut = 15.0f;

// Blood from bullet hits: a wide, faint cloud (multipliers of CfgCloudlets
// CraterBlood) and a spray of small opaque drops that fall under gravity.
constexpr float BloodSize = 4.0f;            // x stock
constexpr float BloodAlpha = 0.12f;           // absolute, per puff
// Stock CraterBlood drops a puff every 0.005 s for 0.1 s: about 20 stacked
// puffs, near-opaque whatever each one's alpha. This gives about 3.
constexpr float BloodInterval = 0.035f;
constexpr int BloodDropCount = 8;
constexpr float BloodDropSize = 0.03f;       // metres
constexpr float BloodDropMinSpeed = 0.8f;    // m/s
constexpr float BloodDropMaxSpeed = 2.0f;
constexpr float BloodDropForward = 3.0f;     // how much the spray follows the bullet against a random unit spread (3: a cone of about 20 degrees)
constexpr float BloodDropTime = 0.25f;       // seconds at full strength
constexpr float BloodDropFadeOut = 0.15f;
inline const Color BloodDropColor(0.3f, 0.0f, 0.0f);

// Infantry gun smoke (CfgVehicles Man MGunClouds), absolute values. Each shot
// gives a few puffs that start at a third of their size and keep growing for
// two seconds, gone after about 5.5 s.
constexpr float GunSmokeSize = 0.7f;
constexpr float GunSmokeSourceSize = 0.1f;
constexpr float GunSmokeAlpha = 0.12f;       // vehicle exhaust runs 0.03-0.3
constexpr float GunSmokeGrowFrom = 0.3f;
constexpr float GunSmokeGrowUp = 2.0f;
constexpr float GunSmokeDuration = 1.5f;
constexpr float GunSmokeFadeIn = 0.05f;
constexpr float GunSmokeFadeOut = 4.0f;
constexpr float GunSmokeInterval = 0.04f;
constexpr float GunSmokeTime = 0.12f;       // seconds of smoke per shot (stock 0.1)
inline const Color GunSmokeColor(0.32f, 0.45f, 0.68f); // exhaust is (0.1, 0.2, 0.35)

// Smoke off a barrel near to cooking its rounds off (CookOff): small wisps from the last
// BarrelSmokeLength metres of it, thin and one every BarrelSmokeSlow s as they begin, thicker
// and one every BarrelSmokeFast s when its rounds are about to go off.
constexpr float BarrelSmokeSize = 0.16f;
constexpr float BarrelSmokeLength = 0.35f;
constexpr float BarrelSmokeSlow = 0.35f, BarrelSmokeFast = 0.08f;
constexpr float BarrelSmokeThin = 0.05f, BarrelSmokeThick = 0.16f;
constexpr float BarrelSmokeRise = 0.35f; // m/s

// Muzzle flash for weapons whose model has no "zasleh" flash of its own.
constexpr float MuzzleFlashSize = 0.22f;    // metres; the stock rifle flashes are about 0.4-0.5
constexpr float MinigunFlashSize = 0.5f;    // (a door gun's, CfgVehicles flameFlash)
constexpr float MuzzleFlashOffset = 0.08f;  // metres ahead of the muzzle
constexpr float MuzzleFlashTime = 0.04f;
constexpr float MuzzleFlashFadeOut = 0.04f;
constexpr float MuzzleFlashAlpha = 0.9f;
// Ammunition seen less than this from afar (CfgAmmo visibleFire) is suppressed: no flash.
constexpr float MuzzleFlashMinVisibleFire = 1.0f;
// A suppressor on a rifle (CfgWeapons suppressed=1): no flash, a wisp of smoke,
// and the report heard only near by: the AI's audibleFire times this (a rifle
// round's 16 becomes about 0.5, still well above the stock silenced pistol
// rounds' 0.035: supersonic, the bullet itself still cracks).
constexpr float SuppressedSmoke = 0.35f;
// A muzzle brake's side vents (MuzzleType::_ventPos): each blows this much of the
// muzzle's smoke, out across the bore at VentSmokeSpeed m/s.
constexpr float VentSmoke = 0.8f;
constexpr float VentSmokeSpeed = 4.0f;
constexpr float SuppressedVisibleFire = 0.05f;
constexpr float SuppressedAudibleFire = 0.03f;
// A recorded burst (continuous fire sound) is cut this long after a shot's
// interval past the last shot: the last report and a little of its echo.
constexpr float BurstSoundTail = 0.15f;

// An IR laser (PEQ-2): a thin beam and a dot where it lands, seen only through
// night vision. AI switch theirs on when the night is at least this dark.
constexpr float LaserAINight = 0.5f;
constexpr float LaserRange = 300.0f;    // metres
constexpr float LaserWidth = 0.008f;    // metres (but at least LaserMinPixels)
constexpr float LaserMinPixels = 1.0f;
constexpr float LaserMaxPixels = 3.0f;
constexpr float LaserAlpha = 0.3f;
constexpr float LaserDotSize = 0.1f;    // metres
constexpr float LaserDotAlpha = 0.95f;

// The crack of a supersonic round passing close by (any rifle round, suppressed
// or not): heard within CrackRadius of where it passed (from CfgGRBullets
// crack[]), at full strength within half of that, once the round is
// CrackMinTravel from the gun. AI it passes within
// CrackAlertRadius of are under fire and learn roughly where it came from
// (an enemy's, with this accuracy, after this delay).
constexpr float CrackMinSpeed = 360.0f;  // m/s (sound: 343)
constexpr float CrackMinTravel = 15.0f;  // metres
constexpr float CrackRadius = 30.0f;     // metres
constexpr float CrackVolume = 14.0f;
constexpr float CrackEarDistance = 3.0f; // metres: played this far off in its direction (so the range does not quieten it twice)
constexpr float CrackAlertRadius = 12.0f; // metres
// The echo of a shot or explosion heard from afar (SoundScene::PlayDistantEcho,
// CfgGRBullets echoShot[], echoHeavy[], echoBoom[]): none closer than
// EchoMinDistance, full at EchoFullDistance, then fading with EchoFarDistance
// (half as loud there). At most one every EchoEvery seconds of each kind, so
// automatic fire does not pile up. Each calibre has its own sounds (its ammo's
// hit: pistols under EchoPistolHit, 5.56/5.45 under EchoRifleHit, 7.62 under
// EchoMediumHit, a heavy machine gun under EchoHeavyHit, above it a cannon).
constexpr float EchoMinDistance = 60.0f;  // metres
constexpr float EchoFullDistance = 250.0f;
constexpr float EchoFarDistance = 900.0f;
// The most smoke and dust particles at a time (a large battle: World::SimulateCloudlets).
constexpr int MaxCloudlets = 4000;
constexpr float EchoVolume = 2.5f;
// A helicopter heard from afar (Helicopter::Sound): from HeliFarStart its own
// sound fades into a distant one, all distant by HeliFarFull, then HeliFarVolume
// falling with HeliFarFade.
// How far gunfire and explosions are heard by the AI (metres).
constexpr float HeardShots = 300.0f, HeardBursts = 500.0f;
constexpr float HeardSuppressedSubsonic = 50.0f, HeardSuppressedSupersonic = 100.0f;
constexpr float HeardExplosionMax = 700.0f;
// A soldier seen at all: standing in the open he is seen this many times
// farther than the stock game sees him (about 300 m standing still), crouched
// part of that, lying as before (StanceSeen).
constexpr float StandingSeenBoost = 9.0f; // (spotting goes as 1/distance^2: 3 times the range)
constexpr float HeliFarStart = 450.0f, HeliFarFull = 850.0f, HeliFarFade = 2500.0f; // metres
constexpr float HeliFarVolume = 1.6f;
// Helicopter damage. Hits the hull, engine, rotors and the rest take, by the
// round's hit: up to HeliRifleHit (5.56, 5.45) times HeliRifleScale, up to
// HeliMediumHit (7.62) times HeliMediumScale, up to HeliHeavyHit (12.7)
// times HeliHeavyScale. A Stinger or Strela (HeliAAAmmo) does HeliAAStructural
// of its damage to the whole and wrecks the nearest parts instead.
constexpr float HeliRifleHit = 10.5f, HeliMediumHit = 16.0f, HeliHeavyHit = 60.0f;
// (below .50 calibre (a 12.7 mm's 13): it wears what it strikes, however many rounds, but
// never breaks a pylon, a weapon, a sight, a blade, the tail or the tail rotor off)
constexpr float HeliBreaksHit = 12.5f;
// (aircraft armour a class of its own, the owner 11-22: anything goes through it;
// below 12.7 mm much less, an explosive cannon round, the Shilka's or the
// Vulcan's, most: HeliCannonScale; helicopters and aeroplanes alike)
constexpr float HeliRifleScale = 0.35f, HeliMediumScale = 0.55f, HeliHeavyScale = 2.5f, HeliCannonScale = 3.5f;
// A round through an aircraft's skin (DirectHitArmour): the share of its damage
// its structure takes (its total), its hit points (engine, rotor, tail, fuel)
// all of it: a solid round a hole and little more unless it strikes one; a
// burst tears it
constexpr float AirAPStructural = 0.3f, AirHEStructural = 1.2f;
// (cold smoke and dust in a thermal sight: this share of their opacity by eye,
// The owner 11-22: a little opaque, not invisible)
constexpr float ThermalSmokeOpacity = 0.3f;
// (a helicopter's tail torn off in flight once its tail rotor is wrecked this far)
constexpr float HeliTailOffLoss = 0.95f;
// (a part of a helicopter broken away in flight once the hits on it add up to
// this much of the aircraft's armour)
constexpr float HeliPieceOffDamage = 0.3f;
// (its tail: hits on the tail adding up to this much; the owner 11-24, off too easily
// at 0.3, the Mi-8's hardly at all at 1)
// (a solid round, however heavy, goes through a tail or a rotor and leaves a hole: no
// more than this of the tail's and of a rotor's damage each, so no single shot of a .50
// rifle takes a tail off. An engine takes all of it.)
constexpr float HeliTailPerRound = 0.12f;
constexpr float HeliRotorPerRound = 0.08f;
constexpr float HeliTailOffDamage = 0.9f; // (the owner 11-26: a few more hits than 0.6; the tail rotor's own as before)
// (an explosive round at or near an engine: its chance of setting it alight)
constexpr float HeliEngineFireChance = 0.3f;
// (a helicopter's sight (the OH-58's mast sight, the AH-64's TADS, PNVS): its
// box's share of the damage that breaks it)
constexpr float HeliSightOffDamage = 0.25f;
// (its tail rotor gone: the main rotor's lift kept, its power spent on the spin;
// below a hover, a spiral down the crew may live through)
constexpr float HeliTailLostLift = 0.78f; // (the owner 11-26: 0.86 came down too slowly)
// (its whole tail torn off)
constexpr float HeliTailOffLift = 0.62f;
constexpr float HeliAAStructural = 0.25f;  // a direct hit: about half its health
// (and, whatever its armour, at least HeliAAMinStructural of its health by a
// close burst, less the further out it burst: four never ridden out; a solid
// hit wrecks one of its vital parts (engine, main rotor, tail rotor) one
// time in HeliAACritical: down it comes, landed if it can be)
constexpr float HeliAAMinStructural = 0.3f, HeliAACritical = 0.35f;
// a hull holed: fuel lost at HeliFuelLeak a second per its hull's damage
constexpr float HeliFuelLeak = 5.0f;
constexpr float HeliAANearest = 0.9f, HeliAASecond = 0.45f; // the nearest part's damage, the next one's
constexpr float HeliTailRotorFragility = 2.0f; // the tail rotor's damage counts double
// A crash slower than this is ridden out: the helicopter wrecked but no
// explosion, its crew hurt by how hard it came down.
constexpr float HeliSurvivableImpact = 15.0f; // m/s
constexpr float HeliCrashMaxDammage = 0.85f;
// Smoke: a fuel leak trails white, a part damaged past HeliSmokeFrom black
// (faint at first).
constexpr float HeliSmokeFrom = 0.3f;
// A Mi-24's missiles: launched within HeliMissileLaunchCone of the nose (the
// Cobra's too), guided only within HeliMissileGuideCone, more likely to go
// astray the further out they are.
constexpr float HeliMissileLaunchCone = 12.0f; // degrees
constexpr float HeliMissileGuideCone = 60.0f;  // degrees
// Aircraft against troops: unguided rockets wander this far off the line
// (radians: AI, player), an aircraft's weapons do this share of their damage
// to soldiers.
constexpr float RocketSpreadAI = 0.03f, RocketSpreadPlayer = 0.005f;
constexpr float AircraftDamageToMen = 0.5f;
// AI helicopters against what can hurt them (the owner 11-29: not fleeing air
// defence, nor flying up to armour):
// - armour and gun vehicles (a tank, an IFV's cannon, an APC's heavy machine
//   gun: HeliGunReachCannon, HeliGunReachHMG) fought from beyond their guns'
//   reach while it has guided missiles; without them, from
//   HeliNoMissileStandOff at most (its own guns' and rockets' range). Held at
//   the edge: within HeliHoldBand outside that range down to HeliHoldInner of
//   it, it hovers there nose-on; nearer, it backs out facing it
//   (HeliBackOutSpeed, checked each second) till it is back at the edge.
// - air defence is not fled. An AA gun's vehicle (reach HeliGunReachAAA:
//   about as far as a gunship's crew can make it out and hit it) is
//   outranged by its missiles, backed out of its reach altogether; an AA soldier or a vehicle with
//   AA missiles (within HeliSamEvadeRange), or an AA gun it cannot outrange,
//   has it fly evasively while in reach (low, HeliEvadeHeight; fast; weaving
//   HeliEvadeWeave radians each way every HeliEvadePeriod s; side-stepping
//   while it holds), keeping on with its task. So too for HeliEvadeAfterMissile
//   s after a missile comes at it, and HeliEvadeAfterHit s after it is shot up
//   (HeliThreatenedDamage within HeliThreatenedWindow s: a short break away,
//   HeliThreatenedFor s, then back).
// It leaves the fight (for HeliRetreatFor s) once a part is damaged (a rotor,
// the engine or the avionics at HeliRetreatDamage or more) or at
// HeliRetreatTotal of damage. AirDefenceStrong: the air threat a man (an AA
// launcher) needs to count.
constexpr float AirDefenceStrong = 0.8f, AirDefenceStrongRange = 1000.0f;
constexpr float HeliRetreatDamage = 0.6f, HeliRetreatFor = 600.0f; // (0.3 sent them home for good on a light hit; the owner 11-29)
constexpr float HeliGunReachCannon = 2000.0f, HeliGunReachHMG = 1500.0f, HeliGunReachAAA = 1800.0f;
constexpr float HeliNoMissileStandOff = 1000.0f;
constexpr float HeliBackOutSpeed = 15.0f; // m/s
// (and slowing as it comes up on that edge, within HeliBrakeFrom m of it: to
// HeliBrakeSlowest m/s plus HeliBrakePerMetre m/s for each metre still to go)
constexpr float HeliBrakeFrom = 1500.0f, HeliBrakeSlowest = 12.0f, HeliBrakePerMetre = 0.045f;
// (an armed helicopter aware or in combat cruises no faster than
// HeliCombatCruise m/s: its crew make out armour only about 2 km off, and at
// full speed it was carried a few hundred metres into the guns' reach before
// it could stop)
constexpr float HeliCombatCruise = 50.0f;
// (an aircraft's crew see a vehicle on the ground HeliSightSpotting times as
// well as the stock reckoning has it: their stabilised, magnifying sights tell
// whose it is from about where they hold off and fire their missiles)
constexpr float HeliSightSpotting = 2.5f;
// (a jet's pilot, with no radar (the A-10's, the Su-25's), sees what is on the
// ground JetSightSpotting times as well as the stock reckoning, about twice
// as far, and his speed blurs it far less than a man's running: he flies
// looking for it; the owner 12-02)
constexpr float JetSightSpotting = 4.0f;
constexpr float JetSpeedBlurPer = 1.0f / 1000; // (of his visibility per m/s, at most JetSpeedBlurMax)
constexpr float JetSpeedBlurMax = 0.3f;
// (a thermal sight makes out and tells whose a warm target is FlirIdentify
// times as well as the stock reckoning: about three times as far; the owner 12-02)
constexpr float FlirIdentify = 9.0f;
// (holding off with nothing for its gunner to fire at, every HeliCreepEvery s
// its stand-off shrinks by HeliCreepStep of the reach, down to HeliCreepFloor)
constexpr float HeliCreepEvery = 6.0f, HeliCreepStep = 0.08f, HeliCreepFloor = 0.6f, HeliCreepForget = 120.0f;
constexpr float HeliHoldBand = 500.0f, HeliHoldInner = 0.55f;
constexpr float HeliSamEvadeRange = 3000.0f;
constexpr float HeliEvadeHeight = 25.0f, HeliEvadeWeave = 0.35f, HeliEvadePeriod = 7.0f;
constexpr float HeliEvadeAfterMissile = 8.0f, HeliEvadeAfterHit = 15.0f;
constexpr float HeliThreatenedDamage = 0.12f, HeliThreatenedWindow = 4.0f, HeliThreatenedFor = 6.0f;
constexpr float HeliRetreatTotal = 0.5f;
// An enemy's IR laser (a PEQ-2 on) seen through night vision: by a man wearing
// his goggles who can see the beam within LaserSeenRange m; his group goes on
// alert and searches round where it came from (as far off as
// LaserSeenGuess m), going after the next one LaserSeenRest s later.
constexpr float LaserSeenRange = 800.0f, LaserSeenGuess = 40.0f, LaserSeenRest = 60.0f;
// A man on foot in a squad never goes off on an attack of his own (the stock
// automatic "attack" to a better firing position, or to where the enemy was
// last seen) more than AttackLeash m from his leader: a grenadier ran far
// ahead of his squad to bring his launcher into range of a position.
constexpr float AttackLeash = 40.0f;
// A tank commander's own machine gun (the T-72's NSVT): an AI commander turns
// out for it only to fire on a known enemy helicopter within ComGunRange m,
// seen in the last ComGunSeen s, staying out ComGunStay s after the last one.
constexpr float ComGunRange = 1200.0f, ComGunSeen = 10.0f, ComGunStay = 15.0f;
// Infrared searchlights (memory points "ir commander", "ir gunner"): on at
// night (NightEffect over IRNight) with the headlights off, seen only through
// night vision.
constexpr float IRNight = 0.5f, IRBrightness = 1.2f, IRAngle = 0.35f;
// A weapon's flashlight (the owner 12-08: white, red or infrared) and the IR
// illuminator on a soldier's goggles: their brightness (as the reflectors'),
// the size of the glow drawn at the lamp, and how far off an enemy notices one
// (the infrared ones only through his goggles), going to look where it was.
constexpr float FlashlightWhite = 0.35f, FlashlightRed = 0.12f, FlashlightIR = 0.35f, GogglesIR = 0.15f;
constexpr float FlashlightGlow = 0.15f;
// the goggles' illuminator (the owner 12-09): a wide beam, about the goggles' own
// 40-degree view, fading softly from GogglesConeInner to GogglesConeOuter off
// its axis (half-angles, degrees; the stock reflector's 8 and 12, hard),
// GogglesIRNear as bright near by, and short-reaching (a PVS-7's, for close
// work): full out to GogglesIRReach m, falling off with the square of the
// distance beyond, fading out from 1.5 times it and gone by 2.5 times it (the
// GL33 light loop, for a light with a cone of its own); it reached about 80 m
// before (the owner 12-09)
// (the graphics build's lights per pixel show the cone's edge plainly: its
// full strength across the goggles' whole 40-degree view, fading just past
// it, the owner 12-10)
constexpr float GogglesConeInner = 17.0f, GogglesConeOuter = 25.0f;
constexpr float GogglesIRNear = 0.55f;
constexpr float GogglesIRReach = 10.0f;
constexpr float FlashlightSeenRange = 600.0f, RedLightSeenRange = 250.0f, IRLightSeenRange = 500.0f;
// AI keep their lights off with an enemy known within this many metres.
constexpr float AILightEnemyNear = 400.0f;
// A shouldered seeker (Stinger, Strela): it locks by itself onto an aircraft
// held within SeekerCircle degrees of the sight's centre, in range (the
// missile's guidance range), for SeekerLockTime seconds; a lock holds while it
// stays within SeekerHold. The seeker's tones at SeekerToneVolume.
constexpr float SeekerCircle = 3.0f, SeekerHold = 7.0f, SeekerLockTime = 2.0f;
constexpr float SeekerToneVolume = 0.5f;
// Autorotation (the engine off or lost, in the air): the rotor kept turning by
// the air coming up through it (per m/s of descent over 2, per m/s forward),
// slowed by the collective's pull on it.
constexpr float AutorotateDescentDrive = 0.05f, AutorotateForwardDrive = 0.004f;
constexpr float AutorotateDrag = 0.02f, AutorotateCollectiveDrag = 0.5f;
// Flares: HeliFlares carried, HeliFlaresPerDrop at a time, at most one drop
// every HeliFlareEvery seconds; a heat-seeking missile coming at it while they
// burn (HeliFlareBurn) loses its lock with HeliFlareDecoyChance. The AI drops
// them for a missile within HeliFlareWarnRange.
constexpr int HeliFlares = 32, HeliFlaresPerDrop = 2;
constexpr float HeliFlareEvery = 1.5f, HeliFlareBurn = 3.0f; // seconds
constexpr float HeliFlareDecoyChance = 0.7f;
constexpr float HeliFlareWarnRange = 1500.0f; // metres
// the Mi-24's missiles' launch zone: the helicopter's nose within this many
// degrees of the sight's line (the radio beam's antenna, on the nose)
constexpr float GunnerLaunchCone = 10.0f;
// a helicopter's cockpit screens come on this long after its rotor is up (s)
constexpr float ScreensWarmUp = 4.0f;
// an aircraft's panel lit from inside at night (NightEffect over this), this bright
constexpr float CockpitLightNight = 0.35f, CockpitLightBrightness = 0.012f;
// a sight's lock onto a vehicle: within this of its centre (degrees, the box)
constexpr float SightLockCone = 1.2f;
constexpr float HeliFlareThrow = 28.0f; // m/s, out to the side (the flares' class: GR_HeliFlare)
constexpr float EchoEvery = 0.3f;         // seconds
constexpr float EchoMinAudible = 4.0f;    // a round quieter than this (audibleFire: suppressed) has none
constexpr float EchoPistolHit = 7.0f, EchoRifleHit = 10.5f, EchoMediumHit = 16.0f, EchoHeavyHit = 80.0f;
constexpr float EchoBigBoomHit = 150.0f; // explosions: above this, the large echo
constexpr float CrackRevealAccuracy = 0.3f;
constexpr float CrackRevealSide = 0.6f;
constexpr float CrackRevealDelay = 0.5f; // seconds

// Tracers: streak width in metres, held between these shares of the screen
// height (stock: a fixed 3 pixels, 0.0028 of a 1080-line screen).
constexpr float TracerWidth = 0.2f;
constexpr float TracerMinScreen = 0.013f; // about 14 pixels at 1080 lines
constexpr float TracerMaxScreen = 0.045f; // about 49 pixels at 1080 lines
// Streak length: TracerLength metres at TracerLengthSpeed m/s, in proportion to
// the bullet's speed (stock: the distance flown in one frame).
constexpr float TracerLength = 10.0f;
constexpr float TracerLengthSpeed = 900.0f;
constexpr float TracerTailAlpha = 0.0f;
// Tracer rounds are at least this opaque at the head (stock bullet ammo has
// about 0.04: the faint line every round drew in cadet mode).
constexpr float TracerMinAlpha = 0.85f;     // share of the head's alpha left at the tail
// Bullets skipping off the ground (ShotShell::Ricochet; the owner 12-27). Struck at
// RicochetSureAngle or less a round skips off with RicochetChance (times the ground's
// factor), the chance falling to none at RicochetMaxAngle; it leaves along the ground's
// slope as a mirror would turn it, RicochetDeflect off line (and a little up), keeping
// RicochetKeepMin to RicochetKeepMax of its speed; then tumbling: RicochetDrag times its
// drag, RicochetDamage of its hit, RicochetPenetration of what it goes through. At most
// RicochetMax skips. Grenades, shells and rockets do not skip.
constexpr float RicochetSureAngle = 10.0f;   // degrees above the ground's surface
constexpr float RicochetMaxAngle = 25.0f;
constexpr float RicochetChance = 0.8f;       // at RicochetSureAngle or less, on plain ground
constexpr float RicochetHardGround = 1.25f;  // its chance times this on rock, concrete, roads, gravel
constexpr float RicochetSoftGround = 0.4f;   // and this on grass, sand, mud, fields, forest floor
constexpr float RicochetKeepMin = 0.3f;      // of its speed (it loses 40 to 70 %)
constexpr float RicochetKeepMax = 0.6f;
constexpr float RicochetDeflect = 0.12f;     // radians off the mirror line, at most, each way
constexpr float RicochetLift = 0.03f;        // radians up, on average
constexpr float RicochetDrag = 3.0f;
constexpr float RicochetDamage = 0.5f;
constexpr float RicochetPenetration = 0.5f;
constexpr int RicochetMax = 2;

constexpr float TracerRicochetCos = 0.97f;  // a turn sharper than this (about 14 degrees) in one step is a ricochet

// Which rounds are tracers: none from pistols, SMGs and sniper rifles; the last
// RifleTracerLast rounds of a rifle magazine; every MachineGunTracerEvery-th
// round of a machine gun's belt, hand-held or on a vehicle.
constexpr int RifleTracerLast = 5;
constexpr int MachineGunTracerEvery = 5;
// A rifle's magazine of more than RifleBigMagazine rounds (an RPK's 45, a drum, a
// C-Mag) has a tracer every RifleBigMagazineTracerEvery-th round, bipod or not (the owner 12-27)
constexpr int RifleBigMagazine = 30;
constexpr int RifleBigMagazineTracerEvery = 5;

// roundsLeft counts the round being fired; magazineSize is a full magazine.
// `every`: a belt's own share of them, one in so many (CfgAmmo tracerEvery; 0: the usual)
inline bool IsTracer(bool handheld, WeaponHandling::HandlingClass handling, bool bipod, int roundsLeft,
                     int magazineSize, int every = 0)
{
    using WeaponHandling::HandlingClass;
    const int roundIndex = magazineSize - roundsLeft + 1; // 1 for the first round
    if (!handheld || handling == HandlingClass::MachineGun)
    {
        return roundIndex % (every > 0 ? every : MachineGunTracerEvery) == 0;
    }
    switch (handling)
    {
        case HandlingClass::Light:
            return false;
        case HandlingClass::Rifle:
        case HandlingClass::RifleAttached:
            if (magazineSize > RifleBigMagazine)
            {
                return roundIndex % RifleBigMagazineTracerEvery == 0;
            }
            return !bipod && roundsLeft <= RifleTracerLast; // a rifle with a bipod is a sniper rifle
        default:
            return true;
    }
}

inline void TuneVehicleDust(DustSource& dust)
{
    dust.SetSize(dust.GetSize() * VehicleDustSize, dust.GetSourceSize() * VehicleDustSize);
    dust.SetAlpha(dust.GetAlpha() * VehicleDustAlpha);
    dust.SetGrowFrom(VehicleDustGrowFrom);
    dust.SetTimes(VehicleDustDuration, 1.0f);
    dust.SetFades(VehicleDustGrowUp, 0.2f, VehicleDustFadeOut);
    dust.SetClimbRate(VehicleDustAccY, -VehicleDustMaxFall, VehicleDustMaxRise);
    dust.SetInterval(VehicleDustInterval);
    dust.SetFlipbookSwing(VehicleDustSwing);
    dust._dustSize = dust.GetSize();
    dust._dustSource = dust.GetSourceSize();
    dust._dustAlpha = dust.GetAlpha();
}

inline bool SnowSpray()
{
    return Season().snow > SnowSprayFrom;
}

// How thick a vehicle's snow spray is at `speed` m/s (none at a crawl).
inline float SnowSprayDensity(float speed)
{
    return std::clamp((speed - 1.5f) / (SnowSprayFull - 1.5f), 0.0f, 1.0f);
}

// A vehicle's dust (TuneVehicleDust) as the season has it: dust, or snow spray.
inline void VehicleDustSeason(DustSource& dust)
{
    if (dust._dustSize <= 0)
    {
        return;
    }
    const bool snow = SnowSpray();
    dust.SetSize(dust._dustSize * (snow ? SnowSpraySize : 1.0f), dust._dustSource * (snow ? SnowSpraySource : 1.0f));
    dust.SetAlpha(snow ? SnowSprayAlpha : dust._dustAlpha);
    dust.SetTimes(snow ? SnowSprayDuration : VehicleDustDuration, 1.0f);
    dust.SetFades(snow ? SnowSprayGrowUp : VehicleDustGrowUp, snow ? 0.08f : 0.2f,
                  snow ? SnowSprayFadeOut : VehicleDustFadeOut);
    dust.SetClimbRate(snow ? SnowSprayAccY : VehicleDustAccY, -(snow ? SnowSprayMaxFall : VehicleDustMaxFall),
                      snow ? SnowSprayMaxRise : VehicleDustMaxRise);
    dust.SetInterval(snow ? SnowSprayInterval : VehicleDustInterval);
    dust.SetFlipbookSwing(snow ? SnowSpraySwing : VehicleDustSwing);
}

// Call after the stock small-explosion setup in Crater::Init.
inline void TuneImpactDust(DustSource& dust)
{
    dust.SetSize(dust.GetSize() * ImpactDustSize, dust.GetSourceSize() * ImpactDustSourceSize);
    dust.ResetTemperatureTable();
    dust.SetColor(ImpactDustColor);
    dust.SetAlpha(ImpactDustAlpha);
    dust.SetGrowFrom(ImpactDustGrowFrom);
    dust.SetFades(ImpactDustGrowUp, dust.GetFadeIn(), ImpactDustFadeOut);
    dust.SetTimes(ImpactDustDuration, dust.GetAnimPeriod());
    dust.SetClimbRate(ImpactDustAccY, -ImpactDustMaxFall, ImpactDustMaxRise);
    dust.SetSpeed(VUp * ImpactDustLift);
    dust.SetFlipbookSwing(VehicleDustSwing);
}

inline void TuneBlood(DustSource& dust)
{
    dust.SetSize(dust.GetSize() * BloodSize, dust.GetSourceSize() * BloodSize);
    dust.SetAlpha(BloodAlpha);
    dust.SetInterval(BloodInterval);
}

inline void SetupBloodDrops(CloudletSource& drops)
{
    drops.SetShape(GLOB_SCENE->Preloaded(CloudletBasic));
    drops.SetColor(BloodDropColor);
    drops.SetAlpha(1.0f);
    drops.SetSize(BloodDropSize);
    drops.SetTimes(BloodDropTime, 1.0f);
    drops.SetFades(0.0f, 0.0f, BloodDropFadeOut);
    drops.SetClimbRate(-9.8f, -20.0f, 20.0f);
}

// A bullet's strike on the ground: bits of dirt thrown up out of it, falling back within a
// second, darker than the dust (the owner 12-27)
constexpr int DirtBitCount = 7;
constexpr float DirtBitSize = 0.035f;    // metres
constexpr float DirtBitMinSpeed = 2.0f;  // m/s
constexpr float DirtBitMaxSpeed = 5.0f;
constexpr float DirtBitSpread = 0.7f;    // against straight up
constexpr float DirtBitTime = 0.6f;      // seconds at full strength
constexpr float DirtBitFadeOut = 0.25f;
inline const Color DirtBitColor(0.21f, 0.17f, 0.12f);

inline void SetupDirtBits(CloudletSource& bits)
{
    bits.SetShape(GLOB_SCENE->Preloaded(CloudletBasic));
    bits.SetColor(DirtBitColor);
    bits.SetAlpha(1.0f);
    bits.SetSize(DirtBitSize);
    bits.SetTimes(DirtBitTime, 1.0f);
    bits.SetFades(0.0f, 0.0f, DirtBitFadeOut);
    bits.SetClimbRate(-9.8f, -20.0f, 20.0f);
}

inline void TuneGunSmoke(WeaponCloudsSource& smoke)
{
    smoke.SetShape(GLOB_SCENE->Preloaded(CloudletBasic));
    smoke.ResetTemperatureTable();
    smoke.SetColor(GunSmokeColor);
    smoke.SetAlpha(GunSmokeAlpha);
    smoke.SetSize(GunSmokeSize, GunSmokeSourceSize);
    smoke.SetGrowFrom(GunSmokeGrowFrom);
    smoke.SetTimes(GunSmokeDuration, 1.0f);
    smoke.SetFades(GunSmokeGrowUp, GunSmokeFadeIn, GunSmokeFadeOut);
    smoke.SetInterval(GunSmokeInterval);
}

inline void SetupBarrelSmoke(CloudletSource& smoke)
{
    smoke.SetShape(GLOB_SCENE->Preloaded(CloudletBasic));
    smoke.SetColor(GunSmokeColor);
    smoke.SetAlpha(BarrelSmokeThin);
    smoke.SetSize(BarrelSmokeSize);
    smoke.SetGrowFrom(0.2f);
    smoke.SetTimes(0.4f, 1.0f);
    smoke.SetFades(1.2f, 0.15f, 1.2f);
    smoke.SetClimbRate(0.2f, 0.2f, 0.7f);
    // (seen at arm's length: in the hands of the player)
    smoke.SetClipCoef(1);
}

inline void SetupMuzzleFlash(CloudletSource& flash)
{
    flash.SetShape(GLOB_SCENE->Preloaded(CloudletFire));
    flash.SetAlpha(MuzzleFlashAlpha);
    flash.SetSize(MuzzleFlashSize);
    flash.SetTimes(MuzzleFlashTime, 0.1f);
    flash.SetFades(0.0f, 0.0f, MuzzleFlashFadeOut);
    flash.SetClimbRate(0, 0, 0);
    // (drawn at the muzzle even close to the eye: in first person a machine
    // gun's muzzle is under a metre away, inside the smoke's clipping distance)
    flash.SetClipCoef(1);
}

// Explosions (shells, grenades, rockets): a brief flash at the blast point, a
// whitish yellow core among a few orange puffs, smoke like the guns' (lighter
// blue, faint) that hangs about for a minute or so, and pale dust thrown along
// the ground that lingers like the vehicles'.
constexpr float BlastFlashTime = 0.4f;       // x stock emission time
constexpr float BlastFlashSize = 2.4f;       // x stock puff size (2.1 at x10, 1.8 at interval x6, 1.3 at x3)
constexpr float BlastFlashFullSize = 0.25f;  // explosion size from which the puffs are full size
constexpr float BlastFlashSourceSize = 0.5f; // x stock spread (2.6 scattered the puffs metres off the blast)
constexpr float BlastFlashInterval = 13.0f;  // x stock (fewer, larger puffs; 10, 6 before, the owner 12-09/10)
constexpr float BlastFlashBurst = 2.0f;      // m/s outward per metre off the middle (stock 4)
constexpr float BlastFlashDuration = 0.07f;  // seconds each puff lasts (stock 0.2)
constexpr float BlastFlashFadeOut = 0.1f;    // (stock 0.2)
constexpr float BlastFlashLight = 0.12f;     // seconds of light (stock 0.2)
// the core: one puff right at the blast point, this many times the stock puff
// size at the largest explosion (half as large at the smallest), white hot
// cooling to orange
constexpr float BlastCoreSize = 1.6f;
constexpr float BlastCoreDuration = 0.1f;
constexpr float BlastCoreFadeOut = 0.15f;
constexpr float BlastCoreInitT = 2300.0f;
constexpr float BlastCoreDeltaT = -3500.0f;
inline const Color BlastCoreTint(1.0f, 0.95f, 0.8f);
// the flash's centre at least this share of the core's size above the ground
constexpr float BlastFlashLift = 0.3f;
// born orange rather than white hot (the stock table: 2500 white .. 1400 deep orange), cooling slower
constexpr float FireInitT = 1650.0f;
constexpr float FireDeltaT = -1500.0f;
inline const Color FireTint(1.0f, 0.56f, 0.32f); // x the table: it renders yellow
inline const Color BlastFlashTint(1.0f, 0.66f, 0.38f); // a blast's puffs, a little brighter

constexpr float BlastSmokeAlpha = 0.14f;     // per cloudlet
constexpr float BlastSmokeSize = 3.0f;       // x crater size (2.6 every 0.2 s, 2.1 every 0.12 s, 1.5 every 0.06 s) (a cloudlet is 4-6 times this across)
constexpr float BlastSmokeGrowFrom = 0.3f;
constexpr float BlastSmokeGrowUp = 40.0f;
constexpr float BlastSmokeDuration = 20.0f;
constexpr float BlastSmokeFadeOut = 60.0f;
constexpr float BlastSmokeInterval = 0.26f;  // (0.2, 0.12 before; the owner 12-09/10)
constexpr float BlastSmokeEmit = 2.5f;       // seconds the crater gives off smoke, then fading over as long
// the guns' smoke colour, greyed: massed in a big cloud it reads much bluer
inline const Color BlastSmokeColor(0.46f, 0.5f, 0.58f);

constexpr float BlastDustAlpha = 0.07f;
constexpr float BlastDustSize = 3.0f;        // x crater size
constexpr float BlastDustOutward = 1.0f;     // m/s along the ground (2.5, 5 before: it stays by the blast)
inline const Color BlastDustColor(0.55f, 0.5f, 0.38f);

// Soldiers and vehicles pushed by a blast: shares of the stock push (soldiers
// flew 50-100 m from a shell).
constexpr float BlastPushMan = 0.06f;
constexpr float BlastPushOther = 0.25f;

// A vehicle blowing up: a larger, more irregular, more transparent fireball,
// and black smoke billowing from it for about three minutes, fading over two.
// (the owner 12-09: still many small puffs flying about: far fewer, a little larger,
// thrown out much slower, their flipbooks a little quicker)
constexpr float VehicleFireSize = 5.75f;     // x stock (5, 4 before)
constexpr float VehicleFireSpread = 0.6f;    // x size: the puffs' spread (0.8, 1.2 before)
constexpr float VehicleFireAlpha = 0.5f;
constexpr float VehicleFireInterval = 10.0f; // x stock (8, 2 before; the owner 12-10: a little fewer, larger, much slower)
constexpr float VehicleFireBurst = 0.6f;     // m/s outward per metre off the middle (1.2; stock 4, to 25 m/s)
constexpr float ExplosionFlip = 1.3f;        // its fire's and smoke's flipbooks x faster
constexpr float VehicleFireDuration = 0.45f;  // seconds a puff burns (stock 0.2)
constexpr float VehicleSmokeLive = 180.0f;   // seconds
constexpr float VehicleSmokeOut = 120.0f;
constexpr float VehicleSmokeDensity = 1.1f;
// x the wreck's own size (its smoke's source; the owner 12-10 16:34: ~25 m across, it
// had been x the wreck smoke's tuned size, 1.2 x WreckSmoke's 3 x 1.9 = 6.8 in all;
// 2.9 in all the evening before, 1.65 the morning)
constexpr float VehicleSmokeSize = 2.0f;
inline const Color VehicleSmokeColor(0.05f, 0.05f, 0.05f);

inline void TuneBlastFlash(WeaponCloudsSource& fire)
{
    fire.SetSize(fire.GetSize() * BlastFlashSize, fire.GetSourceSize() * BlastFlashSourceSize);
    fire.SetInterval(fire.GetInterval() * BlastFlashInterval);
    fire.SetTimes(BlastFlashDuration, fire.GetAnimPeriod());
    fire.SetFades(fire.GetGrowUp(), fire.GetFadeIn(), BlastFlashFadeOut);
    fire.SetTemperatures(FireInitT, FireDeltaT);
    fire.SetColor(BlastFlashTint);
    fire.SetFlipbookRate(ExplosionFlip);
    fire.SetBurst(BlastFlashBurst);
}

// Rapid-fire cannons' high explosive rounds (explosive bullets: the Shilka's,
// the Vulcan's, the BMP-2's, the helicopters' and the attack planes'): a
// smaller flash, and a small puff of smoke that is gone in a few seconds
// rather than a minute (hundreds of shells' smoke piled up and slowed the game).
constexpr float CannonFlashSize = 0.12f;     // explosion size (others 0.25 to 1)
constexpr float CannonSmokeSize = 0.5f;      // x the crater's smoke size
constexpr float CannonSmokeEmit = 0.25f;     // seconds the crater gives off smoke
constexpr float CannonSmokeInterval = 0.1f;
constexpr float CannonSmokeGrowUp = 4.0f;
constexpr float CannonSmokeDuration = 1.0f;
constexpr float CannonSmokeFadeOut = 4.0f;

inline bool IsCannonShell(const AmmoType& ammo)
{
    return ammo.explosive && ammo._simulation == AmmoShotBullet;
}

inline void TuneCannonSmoke(SmokeSource& smoke, float craterSize)
{
    smoke.SetSize(BlastSmokeSize * CannonSmokeSize * craterSize, CannonSmokeSize * craterSize);
    smoke.SetTimes(CannonSmokeDuration, 1.0f);
    smoke.SetFades(CannonSmokeGrowUp, 0.2f, CannonSmokeFadeOut);
    smoke.SetInterval(CannonSmokeInterval);
    smoke.SetSourceTimes(0, CannonSmokeEmit, CannonSmokeEmit);
}

// A vehicle blowing up, after the fireball: flames spewing up out of it and
// sparks flying (its ammunition cooking off) for a second or two, then the
// smoke, with flames still licking at its foot for a minute.
constexpr float CookOffDelay = 1.8f;         // seconds after the fireball starts (as it goes dark)
// the wreck's parts (the turret) thrown this long after the fireball starts
// (the owner 12-10: it was already in the air as the blast began)
constexpr float WreckShedAfterBlast = 0.15f;
// a round's mark on a vehicle in a thermal sight (the owner 12-10: they looked cold):
// hot when fresh, by kind (scuff, gouge, scorch, soot), cooling over a minute
// to a little over the hull round it
inline constexpr float MarkHeatFresh[4] = {0.75f, 0.95f, 1.15f, 1.0f};
// s: its warmth over the hull's down to 1/e (a shell's or a missile's burst the longest)
inline constexpr float MarkCoolTime[4] = {12.0f, 30.0f, 75.0f, 45.0f};
constexpr float MarkHeatResidual = 0.08f;
constexpr float CookOffTimeMin = 1.2f;       // seconds
// A big blast and what it leaves (Smokes: AnchoredBlast, SmokeSource's
// standing column, the jet of fire from a wreck with much aboard)
constexpr float VehicleBlastSize = 1.3f, VehicleBlastTime = 3.2f; // x the size by its charge; s
constexpr float ShellBlastSize = 1.2f, ShellBlastTime = 2.5f;
// the dust and smoke it drives out along the ground, hiding the vehicle, from CloudDelay s;
// its column of smoke rises from CloudClears s, as that settles
constexpr float CloudDelay = 0.2f, CloudSettles = 5.5f, CloudClears = 3.6f;
constexpr int CloudOver = 6, CloudRound = 15; // puffs on the wreck; out from it, the first roll
constexpr float CloudThick = 0.95f;
constexpr float CloudSpeed = 0.42f, CloudDrag = 1.6f; // how far it goes, x the blast's size; 1/s slowing
// An armed vehicle's ammunition going off as it burns: about how many times, from
// PopsFrom s after it blew up
constexpr float PopsFrom = 3.5f;
constexpr float PopsLight = 8, PopsHeavy = 16;
constexpr float PopFlashLight = 0.18f, PopFlashHeavy = 0.25f; // (Explosion's size: a hand grenade's is 0.25)
// each from where the last was not: 0.5 to 1.5 m from the middle any way but down, by three
// random numbers
inline void PopOffset(float a, float b, float c, float off[3])
{
    const float out = 0.5f + a, up = 0.7f * b, flat = std::sqrt(1 - up * up), angle = 6.2831853f * c;
    off[0] = out * flat * std::cos(angle), off[1] = out * up, off[2] = out * flat * std::sin(angle);
}
// 1 small arms', 2 shells', rockets' and missiles', 0 nothing that goes off
inline int PopsOf(float hit, float indirectHit)
{
    return hit <= 1 ? 0 : indirectHit >= 5 || hit >= 25 ? 2 : 1;
}
// seconds to the next one, by two random numbers: every third or so close upon the last
inline float PopInterval(float a, float b)
{
    return a < 0.3f ? 0.12f + 0.4f * b : 0.8f + 5.0f * b * b;
}
// the burning pieces thrown up by each, and the smoke they trail
constexpr float FlungSpeedMin = 9.0f, FlungSpeedMax = 19.0f; // m/s
constexpr float FlungTime = 2.4f, FlungSize = 0.45f;         // s, m
constexpr float FlungPuffEvery = 0.06f, FlungPuffSize = 1.1f, FlungPuffShade = 0.6f;
constexpr float WreckFireSize = 0.4f; // x EmberSize: the flames on it
constexpr float BlastDustWide = 1.8f;        // x the blast's own size
constexpr float BlastDustThick = 0.8f;
constexpr int FanSparks = 46;                // at 12 m
constexpr float FanSparkSize = 0.2f;         // m
constexpr float ColumnHeight = 27.0f;        // m, a wreck's
constexpr float ColumnIn = 2.5f, ColumnGrow = 9.0f; // s: thickening, and rising to its height
constexpr float ColumnBends = 0.05f;         // 1/s: how slowly the wind bends it
constexpr float ColumnLoop = 13.0f;          // s its sheet takes to go round: it rises 1.5 m/s or so
constexpr float ColumnTop = 1.75f;           // x its height: where the last of it is gone
constexpr float ColumnUpperWide = 1.35f, ColumnUpperFrom = 0.4f, ColumnUpperThick = 0.55f; // x its width; x where it is gone
constexpr float ColumnBillow = 0.055f;       // x a sheet's width: how far its smoke rolls about
constexpr float ColumnFootTall = 0.4f;       // x where it is gone: the steady one on the wreck
constexpr float ColumnRise = 8.0f;           // m/s: how fast it rises against the wind
inline const Color ColumnColor(0.1f, 0.097f, 0.093f);
// The column built of puffs: a steady one on the wreck and ColumnPuffs rising
// through it in turn, each ColumnPuffRise s from the foot to the top, growing as it goes and
// turning slowly about its own middle at its own rate; greyer higher up, and glowing at its
// foot at night
constexpr int ColumnPuffs = 5;
constexpr float ColumnPuffRise = 22.0f;          // s
constexpr float ColumnPuffTall = 0.5f;           // x where the column is gone
constexpr float ColumnPuffWide = 0.65f, ColumnPuffSpread = 1.0f; // x its width: at the foot, more at the top
constexpr float ColumnPuffTurn = 0.45f;          // rad either way at most
constexpr float ColumnPuffAside = 0.12f;         // x its width: off the column's middle line
constexpr float ColumnGreyUp = 0.16f;            // added to its colour at the top
inline const Color ColumnGlow(0.55f, 0.24f, 0.07f);
constexpr float JetFrom = 0.45f;             // (of fireSize 0.25 to 1.25)
constexpr float JetHeight = 9.0f, JetTime = 4.5f, JetLoop = 2.6f; // m, s, s
// Scorched ground round a crater (GRCraterShape): m across by charge
constexpr float ScorchTime = 600.0f;         // s
constexpr int MostScorched = 64;
constexpr float ScorchCool = 90.0f;          // s, to a thermal sight
inline float ScorchSize(float indirectHit, float range)
{
    return std::clamp(0.36f * std::sqrt(std::max(indirectHit * range, 0.0f)), 1.2f, 16.0f);
}
// ... and under a vehicle that blew up, `radius` m from its middle to its ends: well
// clear of it all round
inline float VehicleScorchSize(float indirectHit, float range, float radius)
{
    return std::clamp(std::max(1.7f * ScorchSize(indirectHit, range), 5.0f * radius), 10.0f, 30.0f);
}
constexpr float CookOffTimeMax = 2.0f;
constexpr float CookOffInterval = 0.09f;     // seconds between flames (0.07 at 4.2 m, 0.025 at 3.4 m; the owner 12-09/10)
constexpr float CookOffSize = 4.8f;          // metres (x the explosion's fire size)
constexpr float CookOffSpeedMin = 2.0f;      // m/s, upwards in a wide cone (4-11, 8-22 before)
constexpr float CookOffSpeedMax = 5.5f;
constexpr float CookOffDuration = 0.4f;      // seconds a flame burns
constexpr float CookOffFadeOut = 0.35f;
constexpr float SparkInterval = 0.04f;       // (0.03, 0.012 before; the owner 12-09/10)
constexpr float SparkSize = 0.3f;            // metres
constexpr float SparkSpeedMin = 6.0f;        // (10-26 before; the owner 12-10: slower)
constexpr float SparkSpeedMax = 15.0f;
constexpr float SparkTime = 1.2f;            // seconds a spark flies before fading
// white hot, cooling to orange as they fly (the stock fire's colour table)
constexpr float SparkInitT = 2400.0f;
constexpr float SparkDeltaT = -700.0f;
inline const Color SparkColor(1.0f, 0.9f, 0.65f);
// a heavy round (12.7 mm and up: hitSparks) striking a vehicle: a quick spray
// of small sparks thrown back off it
constexpr int HitSparkCount = 10;
constexpr float HitSparkSize = 0.06f;       // metres
constexpr float HitSparkTime = 0.35f;       // seconds
constexpr float HitSparkSpeedMin = 4.0f;    // m/s
constexpr float HitSparkSpeedMax = 14.0f;
// ... more sparks where it goes through (MetalStrikePierced: few where it does
// not), and grey smoke off the metal rather than dust (Crater::SetMetalStrike),
// more where it does not go through
constexpr float HitSparksPierced = 1.6f;   // x HitSparkCount
constexpr float HitSparksStopped = 0.5f;
constexpr float MetalStrikeSmokePierced = 0.5f;
constexpr float MetalStrikeSmokeStopped = 1.0f;
constexpr float MetalStrikeSmokeAlpha = 0.045f;   // absolute (the impact dust 0.035)
inline const Color MetalStrikeSmokeColor(0.48f, 0.48f, 0.47f); // a neutral grey
constexpr float MetalStrikeSmokeRise = 0.25f;     // m/s at most
constexpr float MetalStrikeSmokeSize = 0.5f; // x the dust's size
constexpr float MetalStrikeSmokeTime = 5.0f; // seconds each puff takes to fade
// Rounds going through (ShotShell::PassThrough), penetration in mm of steel:
// a soldier stops ManPenetration of it, a vehicle its armour where struck
// (CfgGRArmor; from above when falling more steeply than ArmorTopAngle, the
// sine); on a little off course (radians, about), slowed by what it spent
constexpr float ManPenetration = 4.0f;
constexpr float ArmorTopAngle = 0.6f;
// A howitzer's high explosive shell (indirectHit HeavyShellHit and up: the
// M198's, the D-30's) against armour, whatever penetration it inherited from
// the mortar bomb it is made from: on contact its hit times HeavyShellContact
// mm of steel (through any tank's roof and sides), its fragments its indirect
// hit times HeavyShellFragments out to HeavyShellClose of its blast's radius,
// falling off as the square past it. Burst against the hull (within
// HeavyShellTouch m) the structure takes HeavyShellCrush times its share.
constexpr float HeavyShellHit = 200;
constexpr float HeavyShellContact = 0.5f;
constexpr float HeavyShellFragments = 0.15f;
constexpr float HeavyShellClose = 0.4f;
constexpr float HeavyShellTouch = 1.5f;
constexpr float HeavyShellCrush = 2.5f;
constexpr float PenetrationDeflect = 0.08f;
// a vehicle's parts struck inside: their hit points' points, this much round them
constexpr float HitBoxPad = 0.15f; // metres
// Tank sights (Transport::HitSights): struck within SightHitRadius of their
// optics' eye point, worn by a hit / SightArmor (a 7.62 mm 8: two hits; a
// 12.7 mm 13: one); destroyed, the AI sees that much through the gunner's
// optics, with the commander's eyes, and its gunner aims off by up to
// BlindAimError (radians), a new error every BlindAimPeriod seconds
constexpr float SightHitRadius = 0.35f;
constexpr float SightHitDepth = 0.6f; // (metres along the round's path either side of where it struck)
constexpr float SightArmor = 20.0f;
// (the least a round's hit that wears a sight, a machine gun or a light on a
// tank's outside: a 12.7 mm's 13, not a 7.62 mm's 8)
constexpr float SightMinHit = 12.0f;
// (a tank's commander's machine gun and its infrared lights struck near:
// within these of them, worn by a hit / their armour; the gun two 12.7 mm hits,
// a lamp one)
constexpr float CommanderGunHitRadius = 0.35f;
constexpr float CommanderGunArmor = 20.0f;
constexpr float IRLightHitRadius = 0.25f;
constexpr float IRLightArmor = 10.0f;
constexpr float BlindGunnerSight = 0.25f;
// (through his backup instead: the night channel, the M1's GAS; an AI gunner
// ranging by eye through them off by BackupAimError of the range, not BlindAimError)
constexpr float BackupNightSight = 0.6f;
constexpr float BackupAuxSight = 0.5f;
constexpr float BackupAimError = 0.02f;
constexpr float AuxSightFov = 0.0875f; // (the GAS's 8x)
constexpr float BlindCommanderSight = 0.5f;
constexpr float BlindAimError = 0.05f;
constexpr float BlindAimPeriod = 3.0f;
// crew inside hit by a round passing within this of their chests (this high
// above their seats), each crewman or part after the first a little less hard
constexpr float CrewHitRadius = 0.4f;
constexpr float CrewChestHeight = 0.3f; // (a soldier model's origin is about at his hips)
constexpr float CrewHitFalloff = 0.7f;
// a bullet's damage never falls below this share however slow it gets
constexpr float MinBulletEnergy = 0.2f;
// A bullet wounds by its speed left, not its energy (a rifle round still
// kills at 500 m with a third of its energy): its share of the muzzle's
// speed, never below MinBulletDamage
constexpr float MinBulletDamage = 0.5f;
// An engine damaged this badly (0..1) smokes, for EngineSmokeTime seconds at a
// time, grey-black
constexpr float EngineSmokeDamage = 0.5f;
constexpr float EngineSmokeTime = 120.0f;
inline const Color EngineSmokeColor(0.2f, 0.2f, 0.18f);
constexpr float EmberLive = 60.0f;           // seconds the flames at the smoke's foot burn
constexpr float EmberOut = 30.0f;            // then dying down over this long
constexpr float EmberInterval = 0.3f;   // (was 0.12 at 1.2 m: a clump of small flames, the owner 12-08)
constexpr float EmberSize = 1.8f;            // metres
constexpr float EmberAlpha = 0.8f;
inline const Color EmberColor(1.0f, 0.55f, 0.2f);
// the black smoke rising higher: each cloudlet climbs faster and for longer
constexpr float VehicleSmokeRise = 1.6f;     // m/s, fastest (3, 6 before; the owner 12-10: still too fast; 4 stock)
constexpr float VehicleSmokeLift = 0.05f;    // m/s^2 (was 0.15; -0.3 stock: slowing)
constexpr float VehicleSmokeBirthRise = 0.8f; // m/s at birth (1.5; stock 1.5 + 2 x its size: 5-11)
constexpr float VehicleSmokeSpread = 0.3f;   // its scatter (1 stock)
constexpr float VehicleSmokeDrag = 0.8f;     // 1/s, the burst dying into the wind's drift
constexpr float VehicleSmokeInterval = 2.5f; // x (0.3 / density: every 0.27 s; 1.5 still clumps)
constexpr float VehicleSmokeFlip = 1.3f;     // its flipbook x faster than over its life
constexpr float VehicleSmokeCloudletTime = 13.0f;  // seconds at full strength (8, 4 before)
constexpr float VehicleSmokeCloudletFade = 26.0f;  // seconds fading (16, 10 before)
// ... and a column (the owner 12-08): each puff born at VehicleSmokeGrowFrom of its size,
// swelling to it over VehicleSmokeGrowUp s as it climbs, fading in over
// VehicleSmokeFadeIn s (thin at the wreck, which stays in sight); born within
// VehicleSmokeAcross of the old spread sideways; carried by VehicleSmokeWind of
// the wind (the stock smoke 0.5)
constexpr float VehicleSmokeGrowFrom = 0.3f;
constexpr float VehicleSmokeGrowUp = 14.0f;
constexpr float VehicleSmokeFadeIn = 3.0f;
constexpr float VehicleSmokeAcross = 0.25f;   // (0.35, the owner 12-10: spread too wide)
constexpr float VehicleSmokeWind = 0.35f;    // (0.6, 1 before; the owner 12-09/10: drifting off too fast)

// Call after loading the sparks with the stock fire (CfgCloudlets Explosion).
inline void SetupSparks(CloudletSource& sparks)
{
    sparks.SetTemperatures(SparkInitT, SparkDeltaT);
    sparks.SetColor(SparkColor);
    sparks.SetAlpha(1.0f);
    sparks.SetSize(SparkSize);
    sparks.SetTimes(SparkTime, 0.2f);
    sparks.SetFades(0.0f, 0.0f, 0.3f);
    sparks.SetClimbRate(-9.8f, -25.0f, 30.0f);
    // a mod's streak for them (drawn along their flight, glowing), cooling
    // as they fly: white-yellow, orange, red, a dull red going out
    if (LODShapeWithShadow* streak = GRParticleShape("spark"))
    {
        sparks.SetShape(streak);
        static Ref<CloudletTTable> cooling;
        if (!cooling)
        {
            cooling = new CloudletTTable();
            cooling->Add(500, Color(0.35f, 0.04f, 0.0f));
            cooling->Add(1000, Color(0.9f, 0.18f, 0.03f));
            cooling->Add(1500, Color(1.0f, 0.45f, 0.1f));
            cooling->Add(2100, Color(1.0f, 0.78f, 0.38f));
            cooling->Add(2600, Color(1.0f, 0.96f, 0.82f));
        }
        sparks.SetTemperatureTable(cooling);
        sparks.SetColor(HWhite);
        sparks.SetTemperatures(2500.0f, -1700.0f);
    }
}

// (the owner 12-09 18:34: fire smoke still in small clumps; the grenade's, its puffs
// 1.5-2 m across, looked right: the fires' now as few and as large, interval
// x3-6 and size x1.75-2.6 of their own, was x1.5-2.5 and x1.25-1.6)
// Fire smoke and exhaust (the owner 12-09: still many small clumps, flying off the
// source too fast). As the wreck's column (12-08): fewer, larger puffs (the
// interval x `interval`, the size x `size`, so about the same cover), born
// small near the source, swelling as they rise slowly, the burst they are born
// with dying away into the wind's drift (`drag`, 1/s).
struct SmokeColumn
{
    float interval, size;    // x its own
    float growFrom, growUp;  // born at this share of the full size, swelling over growUp s
    float rise, spread;      // m/s, a puff's rise at birth; its scatter (1 stock)
    float across;            // born within this share of the source's spread sideways (1 stock)
    float lift, maxRise;     // m/s^2, m/s: its climb
    float drag;              // 1/s
    float life;              // x its time at full strength
    float fadeIn, fadeOut;   // s
    float flip;              // its flipbook this many times faster than over its life
    float wind = 0.5f;       // its share of the wind's drift (0.5 stock)
};
inline void TuneSmokeColumn(SmokeSource& smoke, const SmokeColumn& c)
{
    smoke.SetInterval(smoke.GetInterval() * c.interval);
    smoke.SetSize(smoke.GetSize() * c.size, smoke.GetSourceSize());
    smoke.SetGrowFrom(c.growFrom);
    smoke.SetFades(c.growUp, c.fadeIn, c.fadeOut);
    smoke.SetTimes(smoke.GetDuration() * c.life, smoke.GetAnimPeriod() * c.life);
    smoke.SetRise(c.rise, c.spread);
    smoke.SetColumn(c.across, c.wind);
    smoke.SetClimbRate(c.lift, 0.0f, c.maxRise);
    smoke.SetDrag(c.drag);
    smoke.SetFlipbookRate(c.flip);
}
// a campfire (the stock Fire >> Smoke: every 0.01 s, 0.4-0.6 m, rising 1.7 m/s)
// (the owner 12-10: the count right, but the puffs too small and drifting off too
// fast: ~1.7x the size, half the rise and the wind's drift, living ~1.7x
// longer to stand as tall; was size 2.6, rise 0.6, lift 0.03, max 0.9, life 1.5)
inline constexpr SmokeColumn CampfireSmoke{6.0f, 4.4f, 0.3f, 7.0f, 0.3f, 0.2f, 0.35f, 0.015f, 0.45f, 1.5f, 2.6f, 0.5f, 10.0f, 1.4f, 0.25f};
// a burning hatch or compartment (TankComponents: every 0.3 s, rising 4.5 m/s)
inline constexpr SmokeColumn HatchFireSmoke{3.0f, 3.0f, 0.3f, 16.0f, 0.6f, 0.2f, 0.35f, 0.025f, 1.25f, 1.0f, 3.4f, 1.5f, 12.0f, 1.4f, 0.25f};
// a damaged engine (every 0.3/damage s, rising 3.5 m/s)
inline constexpr SmokeColumn EngineDamageSmoke{3.0f, 3.0f, 0.35f, 10.0f, 0.5f, 0.2f, 0.35f, 0.025f, 1.0f, 1.0f, 3.4f, 1.0f, 8.0f, 1.4f, 0.25f};
// a wreck burning out (DestructEngine: every 0.3/density s, rising 1 m/s)
inline constexpr SmokeColumn WreckSmoke{3.0f, 3.0f, 0.35f, 16.0f, 0.4f, 0.2f, 0.35f, 0.025f, 0.9f, 1.0f, 3.4f, 1.5f, 8.0f, 1.4f, 0.25f};
// a smoke grenade (the stock SmokeShell >> Smoke: every 0.01 s, 1-1.5 m,
// thrown 1.25 m/s sideways): the same screen, in fewer, larger, slower puffs
inline constexpr SmokeColumn SmokeGrenadeSmoke{2.0f, 1.45f, 0.35f, 6.0f, 0.6f, 0.4f, 0.6f, -0.1f, 1.0f, 0.8f, 1.3f, 0.5f, 6.0f, 1.4f};
// a vehicle's exhaust: thin, close to it (stock every 0.05 s, out of the pipe
// at 9 m/s on a big vehicle, gone in about a second)
constexpr float ExhaustInterval = 0.14f;  // s (stock 0.05; 0.1 small clumps, 0.2 too rare, the owner 12-09/10)
constexpr float ExhaustSize = 2.8f;       // x stock (3.6 too large, 2.2 too small; the owner 12-10)
constexpr float ExhaustMinSize = 0.45f;   // m: a car's puffs no smaller (0.6, 0.35; theirs were 0.1-0.4 m)
constexpr float ExhaustSpeed = 1.25f;     // m/s out of the pipe, x min(1, its size) (2.5; stock 9)
constexpr float ExhaustScatter = 0.2f;    // x stock random burst (0.4)
constexpr float ExhaustDrag = 2.5f;       // 1/s into the wind's drift (stock friction 1.5 m/s^2)
constexpr float ExhaustGrowFrom = 0.3f;   // (stock 0)
constexpr float ExhaustGrowUp = 1.5f;     // s (stock 0.1)
constexpr float ExhaustDuration = 0.5f;   // s at full strength (0.3; stock 0.1)
constexpr float ExhaustFadeOut = 2.8f;    // s (1.8; stock 1)
constexpr float ExhaustFlip = 1.4f;       // its flipbook x faster than over its life
constexpr float ExhaustWind = 0.25f;      // its share of the wind's drift (0.5 stock)
inline void TuneExhaust(ExhaustSource& exhaust)
{
    exhaust.SetInterval(ExhaustInterval);
    exhaust.DustSource::SetSize(exhaust.GetSize() * ExhaustSize, exhaust.GetSourceSize());
    exhaust.SetScatter(ExhaustScatter);
    exhaust.SetMinSize(ExhaustMinSize);
    exhaust.SetDrag(ExhaustDrag);
    exhaust.SetGrowFrom(ExhaustGrowFrom);
    exhaust.SetFades(ExhaustGrowUp, 0.2f, ExhaustFadeOut);
    exhaust.SetTimes(ExhaustDuration, 1.5f);
    exhaust.SetClimbRate(0.1f, -0.15f, 0.4f); // (0.2, -0.3, 0.8; stock -2, -2, 2: thrown up and dropping)
    exhaust.SetWindCoef(ExhaustWind);
    exhaust.SetFlipbookRate(ExhaustFlip);
}

inline void TuneBlastSmoke(SmokeSource& smoke, float craterSize)
{
    smoke.SetShape(GLOB_SCENE->Preloaded(CloudletBasic));
    smoke.ResetTemperatureTable();
    smoke.SetColor(BlastSmokeColor);
    smoke.SetDensity(BlastSmokeAlpha / 0.7f);
    smoke.SetSize(BlastSmokeSize * craterSize, 1.0f * craterSize);
    smoke.SetGrowFrom(BlastSmokeGrowFrom);
    smoke.SetTimes(BlastSmokeDuration, 1.0f);
    smoke.SetFades(BlastSmokeGrowUp, 0.3f, BlastSmokeFadeOut);
    smoke.SetClimbRate(-0.03f, -0.05f, 0.2f); // hangs low rather than rising away
    smoke.SetInterval(BlastSmokeInterval);
    smoke.SetSourceTimes(0, BlastSmokeEmit, BlastSmokeEmit);
    smoke.SetFlipbookRate(ExplosionFlip);
}

inline void TuneBlastDust(DustSource& dust, float craterSize)
{
    dust.ResetTemperatureTable();
    dust.SetColor(BlastDustColor);
    dust.SetAlpha(BlastDustAlpha);
    dust.SetSize(BlastDustSize * 1.45f * craterSize, 1.5f * craterSize); // (x1.45 every 0.2 s; x1.25 every 0.16 s, the owner 12-09/10)
    dust.SetGrowFrom(VehicleDustGrowFrom);
    dust.SetTimes(VehicleDustDuration, 1.0f);
    dust.SetFades(VehicleDustGrowUp, 0.2f, VehicleDustFadeOut);
    dust.SetClimbRate(VehicleDustAccY, -VehicleDustMaxFall, VehicleDustMaxRise);
    dust.SetInterval(0.2f); // (0.16, 0.08 before)
    dust.SetFlipbookRate(ExplosionFlip);
}
// Light thrown by flashes and fires onto the ground, soldiers and vehicles
// (per pixel). Radius = full strength out to it, then falling off to nothing
// at 5x. Day = the share still showing in full daylight (on the shaded side).
constexpr float MuzzleLightRadius = 2.6f;      // m, rifles and MGs carried by soldiers (stock 0.2: none)
constexpr float VehicleMGunLightRadius = 3.5f; // m, vehicle and aircraft MGs (stock 20: lit 100 m round)
constexpr float CannonLightRadius = 11.0f;      // m, tank guns at the flash's peak (stock 50)
constexpr float MuzzleLightDay = 0.35f;
constexpr float BlastLightRadiusMin = 6.0f;    // m, the smallest explosion (stock 800 m x its size)
constexpr float BlastLightRadiusPerSize = 10.0f;
constexpr float BlastLightRadiusMax = 20.0f;
constexpr float BlastLightDay = 0.5f;
constexpr float WreckBlastLightRadius = 18.0f; // m, a vehicle blowing up (stock 50)
constexpr float CookOffLightRadius = 10.0f;     // m, flickering with the ammunition cooking off
constexpr float WreckFireLightRadius = 7.0f;   // m, the flames at a burning wreck's foot
constexpr float WreckFireLightLevel = 1.1f;   // their brightness, flickering below it
constexpr float FireLightDay = 0.3f;
constexpr float FireLightFlicker = 10.0f;      // how fast the flicker follows the flames (1/s)
constexpr float FireLightColor[3] = {1.0f, 0.62f, 0.28f};  // flames
constexpr float FlashLightColor[3] = {1.0f, 0.78f, 0.45f}; // muzzle flashes and blasts, whiter
} // namespace Poseidon::EffectTuning
