#pragma once

#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>
#include <Poseidon/World/Scene/Scene.hpp>

// Ghostpoint particle and tracer tuning.
//
// The stock effects take most of their values from CfgCloudlets and the
// vehicles' configs, so these work as multipliers on top of whatever the config
// gives, applied once after the effect is loaded:
// - dust behind vehicles grows larger, more slowly, and hangs about longer;
// - dust from bullet impacts grows much larger, lasts much longer, is much
//   fainter and settles slowly instead of dropping straight back down;
// - blood from bullet hits is a somewhat larger, fainter puff;
// - infantry guns give off more smoke, like a vehicle's exhaust but a lighter
//   blue and fainter;
// - weapons without their own muzzle flash (the imported Ghost Recon guns) get a
//   small, short flash drawn at the muzzle, smaller than the stock flashes;
// - tracers are drawn as a streak of a set width in metres, not a fixed
//   three-pixel line.

namespace Poseidon::EffectTuning
{
// Vehicle dust (cars, motorcycles, tanks).
constexpr float VehicleDustSize = 1.8f;     // x stock cloudlet size
constexpr float VehicleDustDuration = 2.0f; // seconds a cloudlet stays at full strength (stock 0.5)
constexpr float VehicleDustGrowUp = 1.5f;   // seconds to grow to full size (stock 0.2)
constexpr float VehicleDustFadeOut = 3.5f;  // seconds to fade away (stock 1)
constexpr float VehicleDustInterval = 0.07f; // seconds between cloudlets (stock 0.05); fewer, as each lasts longer

// Bullet impact dust, as multipliers of the stock values.
constexpr float ImpactDustSize = 2.2f;
constexpr float ImpactDustSourceSize = 1.5f;
constexpr float ImpactDustAlpha = 0.35f;
constexpr float ImpactDustGrowUp = 3.0f;
constexpr float ImpactDustDuration = 6.0f;
constexpr float ImpactDustFadeOut = 5.0f;
// Settling: gravity and the fastest fall, in m/s^2 and m/s (stock -3.8 and up to -40).
constexpr float ImpactDustAccY = -1.5f;
constexpr float ImpactDustMaxFall = 0.6f;

// Blood puff from bullet hits, as multipliers of CfgCloudlets CraterBlood.
constexpr float BloodSize = 1.5f;
constexpr float BloodAlpha = 0.45f;

// Infantry gun smoke (CfgVehicles Man MGunClouds), absolute values.
constexpr float GunSmokeSize = 0.25f;
constexpr float GunSmokeSourceSize = 0.1f;
constexpr float GunSmokeAlpha = 0.15f;      // vehicle exhaust runs 0.03-0.3
constexpr float GunSmokeDuration = 0.8f;
constexpr float GunSmokeGrowUp = 0.8f;
constexpr float GunSmokeFadeIn = 0.05f;
constexpr float GunSmokeFadeOut = 2.5f;
constexpr float GunSmokeInterval = 0.04f;
constexpr float GunSmokeTime = 0.15f;       // seconds of smoke per shot (stock 0.1)
inline const Color GunSmokeColor(0.55f, 0.63f, 0.78f); // exhaust is (0.1, 0.2, 0.35)

// Muzzle flash for weapons whose model has no "zasleh" flash of its own.
constexpr float MuzzleFlashSize = 0.22f;    // metres; the stock rifle flashes are about 0.4-0.5
constexpr float MuzzleFlashOffset = 0.08f;  // metres ahead of the muzzle
constexpr float MuzzleFlashTime = 0.04f;
constexpr float MuzzleFlashFadeOut = 0.04f;
constexpr float MuzzleFlashAlpha = 0.9f;
// Ammunition seen less than this from afar (CfgAmmo visibleFire) is suppressed: no flash.
constexpr float MuzzleFlashMinVisibleFire = 1.0f;

// Tracers: streak width in metres, held between these pixel widths on screen.
constexpr float TracerWidth = 0.06f;
constexpr float TracerMinPixels = 4.5f; // stock 3
constexpr float TracerMaxPixels = 16.0f;

inline void TuneVehicleDust(DustSource& dust)
{
    dust.SetSize(dust.GetSize() * VehicleDustSize, dust.GetSourceSize() * VehicleDustSize);
    dust.SetTimes(VehicleDustDuration, 1.0f);
    dust.SetFades(VehicleDustGrowUp, 0.2f, VehicleDustFadeOut);
    dust.SetInterval(VehicleDustInterval);
}

// Call after the stock small-explosion setup in Crater::Init.
inline void TuneImpactDust(DustSource& dust)
{
    dust.SetSize(dust.GetSize() * ImpactDustSize, dust.GetSourceSize() * ImpactDustSourceSize);
    dust.SetAlpha(dust.GetAlpha() * ImpactDustAlpha);
    dust.SetFades(dust.GetGrowUp() * ImpactDustGrowUp, dust.GetFadeIn(), dust.GetFadeOut() * ImpactDustFadeOut);
    dust.SetTimes(dust.GetDuration() * ImpactDustDuration, dust.GetAnimPeriod());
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
