#pragma once

#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>
#include <Poseidon/World/Scene/Scene.hpp>

// Ghostpoint particle and tracer tuning.
//
// The stock effects take most of their values from CfgCloudlets and the
// vehicles' configs, so these work as multipliers on top of whatever the config
// gives, applied once after the effect is loaded:
// - dust behind vehicles starts small and keeps growing for half a minute,
//   thinning out all the while, hanging in the air rather than falling;
// - dust from bullet impacts grows much larger, lasts about ten seconds, is
//   much fainter and settles slowly instead of dropping straight back down;
// - blood from bullet hits is a somewhat larger, fainter puff;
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
// the full size as it fades out, and is gone after about 31 s (stock 1.7 s).
constexpr float VehicleDustSize = 4.0f;       // x stock full cloudlet size
constexpr float VehicleDustGrowFrom = 0.15f;  // size at birth, as a share of the full size
constexpr float VehicleDustGrowUp = 30.0f;    // seconds to grow to full size (stock 0.2)
constexpr float VehicleDustDuration = 0.5f;   // seconds at full strength before fading (stock 0.5)
constexpr float VehicleDustFadeOut = 30.0f;   // seconds to fade away (stock 1)
constexpr float VehicleDustAlpha = 0.7f;      // x stock; far more cloudlets overlap now
constexpr float VehicleDustInterval = 0.2f;   // seconds between cloudlets (stock 0.05); fewer, as each lasts far longer
// Hanging in the air: gravity, fastest fall and fastest rise (stock -2, -3, +3).
constexpr float VehicleDustAccY = -0.05f;
constexpr float VehicleDustMaxFall = 0.15f;
constexpr float VehicleDustMaxRise = 0.6f;

// Bullet impact dust. The stock dust scales its times by the round's size
// (timeSize, about 1 for rifle rounds); these are in seconds per unit of it.
// A rifle round's dust lasted about 0.75 s stock; now about 11 s.
constexpr float ImpactDustSize = 3.0f;        // x stock
constexpr float ImpactDustSourceSize = 1.5f;  // x stock
constexpr float ImpactDustAlpha = 0.35f;      // x stock
constexpr float ImpactDustGrowFrom = 0.2f;
constexpr float ImpactDustGrowUp = 6.0f;      // stock 0.6
constexpr float ImpactDustDuration = 4.0f;    // stock 0.2
constexpr float ImpactDustFadeOut = 8.0f;     // stock 0.6
// Settling: gravity and the fastest fall, in m/s^2 and m/s (stock -3.8 and up to -20).
constexpr float ImpactDustAccY = -1.0f;
constexpr float ImpactDustMaxFall = 0.3f;

// Blood puff from bullet hits, as multipliers of CfgCloudlets CraterBlood.
constexpr float BloodSize = 1.5f;
constexpr float BloodAlpha = 0.45f;

// Infantry gun smoke (CfgVehicles Man MGunClouds), absolute values. Each shot
// gives a few puffs that start at a third of their size and keep growing for
// two seconds, gone after about 5.5 s.
constexpr float GunSmokeSize = 0.5f;
constexpr float GunSmokeSourceSize = 0.1f;
constexpr float GunSmokeAlpha = 0.2f;       // vehicle exhaust runs 0.03-0.3
constexpr float GunSmokeGrowFrom = 0.3f;
constexpr float GunSmokeGrowUp = 2.0f;
constexpr float GunSmokeDuration = 1.5f;
constexpr float GunSmokeFadeIn = 0.05f;
constexpr float GunSmokeFadeOut = 4.0f;
constexpr float GunSmokeInterval = 0.04f;
constexpr float GunSmokeTime = 0.25f;       // seconds of smoke per shot (stock 0.1)
inline const Color GunSmokeColor(0.32f, 0.45f, 0.68f); // exhaust is (0.1, 0.2, 0.35)

// Muzzle flash for weapons whose model has no "zasleh" flash of its own.
constexpr float MuzzleFlashSize = 0.22f;    // metres; the stock rifle flashes are about 0.4-0.5
constexpr float MuzzleFlashOffset = 0.08f;  // metres ahead of the muzzle
constexpr float MuzzleFlashTime = 0.04f;
constexpr float MuzzleFlashFadeOut = 0.04f;
constexpr float MuzzleFlashAlpha = 0.9f;
// Ammunition seen less than this from afar (CfgAmmo visibleFire) is suppressed: no flash.
constexpr float MuzzleFlashMinVisibleFire = 1.0f;

// Tracers: streak width in metres, held between these shares of the screen
// height (stock: a fixed 3 pixels, 0.0028 of a 1080-line screen).
constexpr float TracerWidth = 0.12f;
constexpr float TracerMinScreen = 0.008f; // about 9 pixels at 1080 lines
constexpr float TracerMaxScreen = 0.03f;  // about 32 pixels at 1080 lines

inline void TuneVehicleDust(DustSource& dust)
{
    dust.SetSize(dust.GetSize() * VehicleDustSize, dust.GetSourceSize() * VehicleDustSize);
    dust.SetAlpha(dust.GetAlpha() * VehicleDustAlpha);
    dust.SetGrowFrom(VehicleDustGrowFrom);
    dust.SetTimes(VehicleDustDuration, 1.0f);
    dust.SetFades(VehicleDustGrowUp, 0.2f, VehicleDustFadeOut);
    dust.SetClimbRate(VehicleDustAccY, -VehicleDustMaxFall, VehicleDustMaxRise);
    dust.SetInterval(VehicleDustInterval);
}

// Call after the stock small-explosion setup in Crater::Init, with its timeSize.
inline void TuneImpactDust(DustSource& dust, float timeSize)
{
    dust.SetSize(dust.GetSize() * ImpactDustSize, dust.GetSourceSize() * ImpactDustSourceSize);
    dust.SetAlpha(dust.GetAlpha() * ImpactDustAlpha);
    dust.SetGrowFrom(ImpactDustGrowFrom);
    dust.SetFades(ImpactDustGrowUp * timeSize, dust.GetFadeIn(), ImpactDustFadeOut * timeSize);
    dust.SetTimes(ImpactDustDuration * timeSize, dust.GetAnimPeriod());
    dust.SetClimbRate(ImpactDustAccY, -ImpactDustMaxFall, dust.GetMaxYSpeed());
}

inline void TuneBlood(DustSource& dust)
{
    dust.SetSize(dust.GetSize() * BloodSize, dust.GetSourceSize() * BloodSize);
    dust.SetAlpha(dust.GetAlpha() * BloodAlpha);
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

inline void SetupMuzzleFlash(CloudletSource& flash)
{
    flash.SetShape(GLOB_SCENE->Preloaded(CloudletFire));
    flash.SetAlpha(MuzzleFlashAlpha);
    flash.SetSize(MuzzleFlashSize);
    flash.SetTimes(MuzzleFlashTime, 0.1f);
    flash.SetFades(0.0f, 0.0f, MuzzleFlashFadeOut);
    flash.SetClimbRate(0, 0, 0);
}
} // namespace Poseidon::EffectTuning
