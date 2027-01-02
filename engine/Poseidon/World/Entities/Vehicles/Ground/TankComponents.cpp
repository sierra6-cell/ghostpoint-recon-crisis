// A tank's components struck (the user's hit boxes: TankType::_components):
// what a round does to each part along its way, and what follows (an
// ammunition fire, the turret tossed, burning fuel).
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/World/Entities/Vehicles/Ground/Tank.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>
#include <Poseidon/World/Entities/Weapons/Shots.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/AI/AI.hpp>
#include <Poseidon/IO/ParamFile/ParamFile.hpp>
#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Random/randomGen.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

using namespace Poseidon;

namespace
{
using Kind = TankType::ComponentKind;

// Where the line from `from` along `dir` (unit) goes through the box: in and
// out, metres along it (false: it misses within `length`).
bool Through(Vector3Par from, Vector3Par dir, Vector3Par min, Vector3Par max, float length, float& in, float& out)
{
    in = 0, out = length;
    for (int k = 0; k < 3; k++)
    {
        if (std::fabs(dir[k]) < 1e-6f)
        {
            if (from[k] < min[k] || from[k] > max[k])
            {
                return false;
            }
            continue;
        }
        float a = (min[k] - from[k]) / dir[k], b = (max[k] - from[k]) / dir[k];
        if (a > b)
        {
            std::swap(a, b);
        }
        in = std::max(in, a);
        out = std::min(out, b);
        if (in > out)
        {
            return false;
        }
    }
    return true;
}

// (the parts struck from outside, before the armour: the rest only by a round
// that goes through it)
bool Outside(Kind kind)
{
    switch (kind)
    {
        case Kind::TrackL:
        case Kind::TrackR:
        case Kind::SightGunner:
        case Kind::SightCommander:
        case Kind::FuelExternal:
        case Kind::GunMantle:
        case Kind::Composite:
        case Kind::Skirt:
        case Kind::SightCitv:
        case Kind::IrLight:
            return true;
        default:
            return false;
    }
}

// the flames (the wreck's cook-off's) and the sparks (never freed, like the
// other effects' sources outliving the renderer)
CloudletSource& Flames()
{
    static CloudletSource* flames = nullptr;
    if (!flames)
    {
        flames = new CloudletSource();
        flames->Load(Pars >> "CfgCloudlets" >> "Explosion");
        flames->SetTimes(EffectTuning::CookOffDuration, flames->GetAnimPeriod());
        flames->SetFades(0.05f, 0.01f, EffectTuning::CookOffFadeOut);
        flames->SetTemperatures(EffectTuning::FireInitT, EffectTuning::FireDeltaT);
        flames->SetColor(EffectTuning::FireTint);
        flames->SetClimbRate(-3.0f, -5.0f, 25.0f);
        flames->SetFlipbookRate(EffectTuning::ExplosionFlip);
    }
    return *flames;
}

CloudletSource& Sparks()
{
    static CloudletSource* sparks = nullptr;
    if (!sparks)
    {
        sparks = new CloudletSource();
        sparks->Load(Pars >> "CfgCloudlets" >> "Explosion");
        EffectTuning::SetupSparks(*sparks);
        // (the streaks' own cooling, white-yellow to red: a little smaller)
        sparks->SetSize(EffectTuning::SparkSize * 1.95f);
    }
    return *sparks;
}

void Flame(Vector3Par pos, Vector3Par vel, float size)
{
    CloudletSource& flames = Flames();
    flames.SetSize(EffectTuning::CookOffSize * size * (0.6f + 0.8f * GRandGen.RandomValue()));
    Cloudlet* flame = flames.Drop(pos, vel);
    flame->SetSideSpeed(0, 0, 0, 0); // (no wander)
    GLOB_WORLD->AddCloudlet(flame);
}

// A flame burning where it is (a fire on the hull, a wreck's): the flame sheet
// standing on the spot, not drifting up; its own flicker its only motion
void SteadyFlame(Vector3Par pos, Vector3Par vel, float size)
{
    static CloudletSource* flames = nullptr;
    if (!flames)
    {
        flames = new CloudletSource(GLOB_SCENE->Preloaded(CloudletFire)); // (never freed, as the others)
        flames->ResetTemperatureTable();
        flames->SetColor(EffectTuning::EmberColor);
        flames->SetAlpha(EffectTuning::EmberAlpha);
        flames->SetTimes(0.7f, 0.7f);
        flames->SetFades(0.15f, 0.1f, 0.4f);
        flames->SetClimbRate(0.0f, 0.0f, 0.0f);
    }
    flames->SetSize(EffectTuning::EmberSize * size * (0.8f + 0.4f * GRandGen.RandomValue()));
    Cloudlet* flame = flames->Drop(pos, vel);
    flame->SetSideSpeed(0, 0, 0, 0); // (no wander: it stays where it is put)
    GLOB_WORLD->AddCloudlet(flame);
}

// A tongue of flame out of an opening (a cooking-off tank's hatches, its
// muzzle): the upright flame sheet, `size` m, its base at `pos`, standing
// still where it is put (no speed, no climb, no wander, never thinned or
// enlarged), leaning along `lean` (none: standing up), its frames played fast
void JetFlame(Vector3Par pos, Vector3Par lean, float size)
{
    static CloudletSource* jets = nullptr;
    if (!jets)
    {
        jets = new CloudletSource(GLOB_SCENE->Preloaded(CloudletFire)); // (never freed, as the others)
        jets->ResetTemperatureTable();
        jets->SetColor(EffectTuning::EmberColor);
        jets->SetAlpha(EffectTuning::EmberAlpha);
        jets->SetTimes(0.25f, 0.25f);
        jets->SetFades(0.03f, 0.03f, 0.15f);
        jets->SetClimbRate(0.0f, 0.0f, 0.0f);
    }
    const float s = size * (0.85f + 0.3f * GRandGen.RandomValue());
    jets->SetSize(s);
    const Vector3 up = lean.SquareSize() > 1e-6f ? lean.Normalized() : VUp;
    // (its base, not its middle, at `pos`: the sheet drawn `s` either side
    // of where it is, the jet reaching out from the opening)
    Cloudlet* flame = jets->Drop(pos + up * s, VZero);
    flame->SetSideSpeed(0, 0, 0, 0);
    flame->SetClimbRate(0, 0, 0);
    flame->SetSpeed(VZero);
    flame->SetExact(true);
    // (tests: GPDBG_JET: one jet's size, and where it is when born and a
    // moment later)
    static Ref<Cloudlet> watched;
    static float watchedAt = -1;
    static Vector3 bornAt = VZero;
    if (std::getenv("GPDBG_JET"))
    {
        if (watched && Glob.time.toFloat() - watchedAt > 0.2f)
        {
            LOG_INFO(AI, "GPDBG jet size {:.2f} m, moved {:.3f} m in {:.2f} s", watched->Size(), (watched->Position() - bornAt).Size(), Glob.time.toFloat() - watchedAt);
            watched = nullptr;
        }
        if (!watched)
        {
            watched = flame;
            watchedAt = Glob.time.toFloat();
            bornAt = flame->Position();
            LOG_INFO(AI, "GPDBG jet born at {:.2f} {:.2f} {:.2f}", flame->Position().X(), flame->Position().Y(), flame->Position().Z());
        }
    }
    if (lean.SquareSize() > 1e-6f)
    {
        flame->SetLean(up);
    }
    GLOB_WORLD->AddCloudlet(flame);
}

void Spark(Vector3Par pos, Vector3Par vel)
{
    Cloudlet* spark = Sparks().Drop(pos, vel);
    spark->SetSideSpeed(0, 0, 0.5f, 0.5f);
    GLOB_WORLD->AddCloudlet(spark);
}

// A reactive armour block going off: one flash, big, white-yellow; blue-grey
// smoke left drifting off it
CloudletSource* GEraFlash = nullptr;
CloudletSource* GEraSmoke = nullptr;
void EraSources()
{
    CloudletSource*& flash = GEraFlash;
    CloudletSource*& smoke = GEraSmoke;
    if (!flash)
    {
        flash = new CloudletSource();
        flash->Load(Pars >> "CfgCloudlets" >> "Explosion");
        flash->SetTemperatures(EffectTuning::FireInitT, EffectTuning::FireDeltaT);
        flash->SetColor(Color(1.0f, 0.92f, 0.72f)); // (the flames' table, less red: white-yellow)
        flash->SetTimes(0.2f, flash->GetAnimPeriod());
        flash->SetFades(0.0f, 0.0f, 0.25f);
        flash->SetClimbRate(0, 0, 0);
        smoke = new CloudletSource();
        smoke->Load(Pars >> "CfgCloudlets" >> "Explosion");
        smoke->SetShape(GLOB_SCENE->Preloaded(CloudletBasic));
        smoke->ResetTemperatureTable();
        smoke->SetColor(Color(0.30f, 0.36f, 0.52f));
        smoke->SetAlpha(0.5f);
        smoke->SetTimes(3.0f, 0.5f);
        smoke->SetFades(0.1f, 0.05f, 4.0f);
        smoke->SetClimbRate(0.6f, 0.0f, 2.0f);
    }
}

void EraBlast(Vector3Par pos, Vector3Par out)
{
    EraSources();
    CloudletSource* flash = GEraFlash;
    CloudletSource* smoke = GEraSmoke;
    flash->SetSize(3.2f);
    Cloudlet* f = flash->Drop(pos + out * 0.3f, VZero);
    GLOB_WORLD->AddCloudlet(f);
    for (int i = 0; i < 6; i++)
    {
        smoke->SetSize(0.9f + 0.6f * GRandGen.RandomValue());
        const Vector3 v = out * (1.0f + 2.0f * GRandGen.RandomValue()) + VUp * (0.5f + GRandGen.RandomValue()) +
                          Vector3(GRandGen.RandomValue() - 0.5f, 0, GRandGen.RandomValue() - 0.5f) * 1.5f;
        GLOB_WORLD->AddCloudlet(smoke->Drop(pos + out * 0.2f, v));
    }
}

// (a gun's own magazines: its 105-125 mm rounds, the ready rack's)
bool MainGunMagazine(const Magazine* magazine)
{
    return magazine && magazine->_type && magazine->_type->_modes.Size() > 0 && magazine->_type->_modes[0]->_ammo &&
           magazine->_type->_modes[0]->_ammo->_simulation == AmmoShotShell && magazine->_type->_modes[0]->_ammo->hit >= 100;
}

Vector3 Jitter(float k)
{
    return Vector3(GRandGen.RandomValue() - 0.5f, GRandGen.RandomValue() - 0.5f, GRandGen.RandomValue() - 0.5f) * k;
}
} // namespace

float Tank::ReloadFactor(const Magazine* magazine) const
{
    // (its autoloader jammed: the gun loaded by hand, from the hull's racks)
    if (_carouselJammed && magazine && magazine->_type && magazine->_type->_modes.Size() > 0 &&
        magazine->_type->_modes[0]->_ammo && magazine->_type->_modes[0]->_ammo->_simulation == AmmoShotShell)
    {
        return 3.0f;
    }
    return 1.0f;
}

float Tank::ComponentHit(Shot* shot, EntityAI* owner, const AmmoType* ammo, Vector3Par worldPos, Vector3Par travel,
                         float hit)
{
    const TankType* type = Type();
    const auto& parts = type->_components;
    if (parts.empty() || !ammo || _isDead || travel.SquareSize() < 1)
    {
        return hit;
    }
    if (_soakLeft.size() != parts.size())
    {
        _soakLeft.resize(parts.size());
        for (size_t i = 0; i < parts.size(); i++)
        {
            _soakLeft[i] = parts[i].soak;
        }
    }
    // the round: what it goes through (mm of steel), whether a sabot or a
    // shaped charge (HEAT, a missile's, a rocket's), a rifle's or machine gun's
    const ParamEntry& par = ammo->GetParamEntry();
    std::string name = static_cast<const char*>(ammo->GetName());
    for (char& c : name)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    const bool shaped = IsShapedCharge(ammo);
    const bool bullet = ammo->_simulation == AmmoShotBullet;
    // (rifles, machine guns, the 12.7 and 14.5 mm; an autocannon's solid
    // rounds, the 25-30 mm, with a cannon's)
    const bool smallArms = bullet && !ammo->explosive && ammo->hit < 50;
    // (what it goes through where it strikes, mm of rolled steel: RoundPenetration)
    float pen = RoundPenetration(shot, ammo);
    const bool heavy = shaped || (!bullet && ammo->hit >= 100); // (sabot or HEAT)
    const bool cannon = !smallArms;                              // (20 mm and up)

    // its way through the tank (model space; the turret's parts in the
    // turret's): the round's own path, from where it was before it struck (the
    // point struck is only near where it went in), on through the tank
    const Vector3 origin = shot ? shot->Position() : worldPos;
    const float length = (worldPos - origin).Size() + 12.0f;
    const Vector3 dir = DirectionWorldToModel(travel.Normalized());
    const Vector3 from = PositionWorldToModel(origin);
    const Matrix4 toTurret = TurretTransform().InverseGeneral();
    const Vector3 fromT = toTurret.FastTransform(from), dirT = toTurret.Rotate(dir);
    struct Crossing
    {
        float in, out;
        int index;
    };
    std::vector<Crossing> crossed;
    for (size_t i = 0; i < parts.size(); i++)
    {
        float in, out;
        const auto& c = parts[i];
        if (Through(c.turret ? fromT : from, c.turret ? dirT : dir, c.min, c.max, length, in, out))
        {
            crossed.push_back({in, out, static_cast<int>(i)});
        }
    }
    std::sort(crossed.begin(), crossed.end(), [](const Crossing& a, const Crossing& b) { return a.in < b.in; });

    // the reactive armour: the first block in its way, before anything else
    // it strikes
    const auto& era = type->_era;
    if (!era.empty())
    {
        if (_eraState.size() != era.size())
        {
            _eraState.assign(era.size(), 0);
        }
        int block = -1;
        float blockIn = 1e9f;
        for (size_t i = 0; i < era.size(); i++)
        {
            float in, out;
            const auto& b = era[i];
            if (_eraState[i] >= 0 && Through(b.turret ? fromT : from, b.turret ? dirT : dir, b.min, b.max, length, in, out) &&
                in < blockIn)
            {
                block = static_cast<int>(i), blockIn = in;
            }
        }
        // (the blocks outermost: one counts if met before anything inside; the
        // armour under it (the composite's box, square on a sloped plate) may
        // reach out past it)
        float insideIn = 1e9f;
        for (const Crossing& x : crossed)
        {
            if (!Outside(parts[x.index].kind))
            {
                insideIn = std::min(insideIn, x.in);
            }
        }
        if (block >= 0 && blockIn <= insideIn + 0.05f)
        {
            const auto& b = era[block];
            // what it does to the round: nothing (a rifle's, a machine gun's,
            // a 40 mm grenade); an autocannon's sets it off after a few; the
            // light rockets (LAW, RPG, Carl Gustav), a gun's HEAT and high
            // explosive, a mortar bomb stopped; a sabot or a guided missile
            // (TOW, Hellfire) weakened, going on; a Shturm stopped now and then
            const bool sabot = ammo->_simulation == AmmoShotShell && !shaped && ammo->hit >= 100;
            const bool grenade = ammo->_simulation == AmmoShotShell && !shaped && ammo->hit < 40;
            const bool light = ammo->_simulation == AmmoShotRocket || name.find("carl") != std::string::npos ||
                               name.find("law") != std::string::npos || name.find("rpg") != std::string::npos ||
                               name == "at4";
            const bool missile = ammo->_simulation == AmmoShotMissile && !light;
            float keep = 0; // (what is left of the round: 0 stopped)
            bool goes = true;
            if (smallArms || grenade)
            {
                goes = false;
                keep = 1;
            }
            else if (bullet)
            {
                goes = ++_eraState[block] >= 3; // (an autocannon's: a few hits)
                keep = goes ? 0 : 1;
            }
            else if (sabot)
            {
                keep = 0.75f;
            }
            else if (missile)
            {
                keep = name.find("at6") != std::string::npos && GRandGen.RandomValue() < 0.5f ? 0 : 0.6f;
            }
            if (goes)
            {
                _eraState[block] = -1;
                const Vector3 middle = (b.min + b.max) * 0.5f;
                const Vector3 at = b.turret ? TurretTransform().FastTransform(middle) : middle;
                EraBlast(PositionModelToWorld(at), -travel.Normalized());
                LOG_INFO(AI, "{}: reactive block {} set off by {}: {}", static_cast<const char*>(GetDebugName()),
                         static_cast<const char*>(b.name), name,
                         keep <= 0 ? "stopped" : keep < 1 ? "weakened" : "it goes on");
                if (keep <= 0)
                {
                    return 0; // (the block's own blast hurts nothing)
                }
                pen *= keep;
                hit *= keep;
            }
            else if (!smallArms && !grenade)
            {
                return 0; // (an autocannon's round on it, not yet setting it off: the block takes it)
            }
        }
    }
    // (no part in its way: the armour alone)
    if (crossed.empty())
    {
        const float armour = VehicleFaceArmor(this, dir, shaped);
        LOG_INFO(AI, "{}: {} ({:.0f} mm) on {:.0f} mm, no part in its way: {}", static_cast<const char*>(GetDebugName()), name, pen,
                 armour, pen <= armour ? "stopped" : "through");
        return pen <= armour ? 0.0f : hit * OvermatchFactor(pen, armour);
    }
    if (owner)
    {
        _componentKiller = owner;
    }
    _lastCombat = Glob.time.toFloat();
    // (fire venting up out of a rack's blowout panels for a while)
    auto vent = [&](const TankType::Component& c, float seconds)
    {
        _ventLeft = seconds;
        _ventAt = Vector3((c.min.X() + c.max.X()) * 0.5f, c.max.Y(), (c.min.Z() + c.max.Z()) * 0.5f);
        _ventTurret = c.turret;
    };
    const char* me = static_cast<const char*>(GetDebugName());
    auto note = [&](const TankType::Component& c, const char* what)
    { LOG_INFO(AI, "{}: {} struck by {} ({:.0f} mm): {}", me, static_cast<const char*>(c.name), name, pen, what); };
    auto fuelFire = [&](const TankType::Component& c, bool inside)
    {
        _fireLeft = inside ? 60.0f : GRandGen.Gauss(25.0f, 40.0f, 60.0f);
        _fireHurt = inside ? 1.0f / 50 : 0; // (inside it spreads: the tank lost in under a minute)
        // (burning on top of it, where the flames show; the hull round it charred)
        // (on the hull's top over it, the engine deck's grilles: the flames
        // spread across its footprint; the engine's a little forward of its
        // box's middle, its front +z)
        _fireAt = Vector3((c.min.X() + c.max.X()) * 0.5f, c.deck, (c.min.Z() + c.max.Z()) * 0.5f + (c.kind == Kind::Engine ? 0.35f : 0.0f));
        _fireSpread = Vector3((c.max.X() - c.min.X()) * 0.4f, 0, (c.max.Z() - c.min.Z()) * 0.4f);
        for (int i = 0; i < 6; i++)
        {
            const Vector3 at(c.min.X() + (c.max.X() - c.min.X()) * (-0.15f + 1.3f * GRandGen.RandomValue()), c.deck + 0.8f,
                             c.min.Z() + (c.max.Z() - c.min.Z()) * (-0.15f + 1.3f * GRandGen.RandomValue()));
            AddHitMark(at, Vector3(0, -1, 0), 5); // (HitDecals::Scorch)
        }
        if (SmokeSourceVehicle* smoke = new SmokeSourceOnVehicle(GLOB_SCENE->Preloaded(CloudletBasic), 1, 1.5f,
                                                                 nullptr, this, _fireAt))
        {
            smoke->SetClimbRate(-0.8f, 0, 4);
            smoke->SetSourceTimes(0, _fireLeft, 6);
            smoke->SetColor(Color(0.08f, 0.08f, 0.07f));
            smoke->SetPosition(PositionModelToWorld(_fireAt));
            smoke->SetTimes(1, 5);
            smoke->SetFades(1.0f, 0.5f, 5);
            EffectTuning::TuneSmokeColumn(*smoke, EffectTuning::HatchFireSmoke); // (the owner 12-09)
            GLOB_WORLD->AddAnimal(smoke);
        }
    };

    // (outside: what it strikes before it reaches anything inside, at the
    // armour's face; those on the far side it never reaches from outside)
    float inside = 1e9f;
    for (const Crossing& x : crossed)
    {
        if (!Outside(parts[x.index].kind))
        {
            inside = std::min(inside, x.in);
        }
    }
    bool struckOutside = false;
    for (const Crossing& x : crossed)
    {
        const auto& c = parts[x.index];
        // (a round spent on the way: nothing beyond)
        if (!Outside(c.kind) || x.in > inside || pen <= 0)
        {
            continue;
        }
        switch (c.kind)
        {
            case Kind::TrackL:
            case Kind::TrackR:
            {
                if (!cannon)
                {
                    break; // (a rifle's or a machine gun's round: nothing to a track)
                }
                const HitPoint& track = c.kind == Kind::TrackL ? type->_trackLHit : type->_trackRHit;
                const float now = GetHitCont(track);
                ChangeHit(track.GetIndex(), heavy || ammo->hit >= 100 ? 1.0f : floatMin(now + 0.25f, 1.0f));
                pen -= 40; // (the track's links and road wheels in the way)
                note(c, heavy ? "broken" : "damaged");
                struckOutside = true;
                break;
            }
            case Kind::SightGunner:
            case Kind::SightCommander:
                if (pen >= 20)
                {
                    _sightHit[c.kind == Kind::SightGunner ? 0 : 1] = 1;
                    note(c, "destroyed");
                    struckOutside = true;
                }
                break;
            case Kind::FuelExternal:
                if (pen >= 20)
                {
                    _fuel = floatMax(_fuel * 0.8f, 0.0f);
                    const float chance = smallArms ? 0.15f : shaped || ammo->explosive ? 0.6f : 0.3f;
                    const bool fire = GRandGen.RandomValue() < chance;
                    if (fire && _fireLeft <= 0)
                    {
                        fuelFire(c, false);
                    }
                    note(c, fire ? "fuel lost, on fire" : "fuel lost");
                    struckOutside = true;
                }
                break;
            case Kind::GunMantle:
                if (cannon)
                {
                    if (!_mantleHit)
                    {
                        _mantleError = (GRandGen.RandomValue() - 0.5f) * 0.008f;
                    }
                    _mantleHit = true;
                    note(c, "elevation impaired, the gun's lay off");
                    struckOutside = true;
                }
                break;
            case Kind::Skirt:
                if (cannon)
                {
                    pen -= 25; // (the skirt's plate, spaced off the hull)
                    note(c, "through the skirt");
                    struckOutside = true;
                }
                break;
            case Kind::SightCitv:
                if (pen >= 20)
                {
                    _sightHit[2] = 1;
                    note(c, "destroyed");
                    struckOutside = true;
                }
                break;
            case Kind::IrLight:
                // (a lamp: its glass and reflector broken by anything heavier than a splinter)
                if (pen >= 2)
                {
                    _irHit[1] = 1;
                    note(c, "smashed, the gunner's night sight unlit");
                    struckOutside = true;
                }
                break;
            case Kind::Composite:
                // (its armour faces ahead: a round from within 60 degrees of the
                // front, the turret's of its own front)
                if (heavy && _soakLeft[x.index] > 0 && (c.turret ? dirT : dir).Z() < -0.5f)
                {
                    // (a sabot head on through a weaker cheek now and then)
                    if (c.turret && !shaped && GRandGen.RandomValue() < type->_compositeLeak)
                    {
                        LOG_INFO(AI, "{}: {} pierced by {} ({} left)", me, static_cast<const char*>(c.name), name,
                                 _soakLeft[x.index]);
                        break;
                    }
                    _soakLeft[x.index]--;
                    LOG_INFO(AI, "{}: {} stops {} ({} more)", me, static_cast<const char*>(c.name), name,
                             _soakLeft[x.index]);
                    return 0; // (stopped in the armour: only what it struck outside hurt)
                }
                break;
            default:
                break;
        }
    }
    // the armour: through it, or not
    const float armour = VehicleFaceArmor(this, dir, shaped);
    if (pen <= armour)
    {
        LOG_INFO(AI, "{}: {} ({:.0f} mm) stopped by {:.0f} mm", me, name, pen, armour);
        return 0;
    }
    // (through: the harder the further it beat the armour, its spall and
    // what is left of it the more; just through, little)
    const float through = OvermatchFactor(pen, armour);
    LOG_INFO(AI, "{}: {} through {:.0f} mm with {:.0f} mm ({:.0%} inside)", me, name, armour, pen, through);
    pen -= armour;
    // (inside: the crew and parts in its way, as long as it still goes)
    for (const Crossing& x : crossed)
    {
        const auto& c = parts[x.index];
        // (tests: GP_TEST_COMPONENT_STOP=<name>: the round spent on that part, nothing beyond it)
        const char* stop = std::getenv("GP_TEST_COMPONENT_STOP");
        if (stop && &x != &crossed[0] && std::string(static_cast<const char*>(parts[(&x)[-1].index].name)) == stop)
        {
            pen = 0;
        }
        if (Outside(c.kind) || pen <= 0)
        {
            continue;
        }
        // (a rack with no blowout panels, the M60's: its rounds go up as any)
        const Kind kind = !type->_blowoutPanels && (c.kind == Kind::ReadyRack || c.kind == Kind::SpareRack)
                              ? Kind::AmmoInternal
                              : c.kind;
        switch (kind)
        {
            case Kind::CrewDriver:
            case Kind::CrewGunner:
            case Kind::CrewCommander:
            {
                Person* man = c.kind == Kind::CrewDriver ? Driver() : c.kind == Kind::CrewGunner ? Gunner() : Commander();
                if (man && !man->IsDammageDestroyed())
                {
                    // (killed outright by a round well through; by one just
                    // through, often only wounded by its spall)
                    const bool killed = GRandGen.RandomValue() < 0.3f + 0.7f * through;
                    man->DirectDammage(shot, owner, man->Position(), killed ? floatMax(hit, 500.0f) : 2.0f);
                    note(c, killed ? "killed" : "wounded");
                }
                pen -= 5;
                break;
            }
            case Kind::AmmoInternal:
            case Kind::Carousel:
            {
                // (the carousel low in the hull: a round grazing it jams the
                // autoloader; one through it sets it off, as the rounds racked
                // in the turret)
                const float size = std::min(c.max.X() - c.min.X(), c.max.Z() - c.min.Z());
                if (c.kind == Kind::Carousel && x.out - x.in < floatMax(0.5f, size * 0.3f) &&
                    GRandGen.RandomValue() >= type->_carouselToss)
                {
                    if (!_carouselJammed)
                    {
                        _carouselJammed = true;
                        // (the carousel's rounds out of reach: only those racked by hand left)
                        int lost = 22;
                        for (int i = 0; i < NMagazines() && lost > 0; i++)
                        {
                            Magazine* magazine = GetMagazine(i);
                            if (magazine && magazine->_type && magazine->_type->_modes.Size() > 0 &&
                                magazine->_type->_modes[0]->_ammo &&
                                magazine->_type->_modes[0]->_ammo->_simulation == AmmoShotShell)
                            {
                                const int take = std::min<int>(lost, magazine->_ammo);
                                magazine->_ammo = magazine->_ammo - take;
                                lost -= take;
                            }
                        }
                    }
                    note(c, "the autoloader jammed");
                }
                else if (GRandGen.RandomValue() < 0.4f + 0.6f * through)
                {
                    const bool open = _commanderHidden < 0.5f || _gunnerHidden < 0.5f;
                    // (hatches open: the fire vents through them, the turret
                    // often staying on; shut: it goes, after a few seconds)
                    StartCookOff(GRandGen.Gauss(1.5f, 3.5f, 7.0f), open ? GRandGen.RandomValue() < 0.35f : true);
                    note(c, open ? "the ammunition on fire, the hatches open" : "the ammunition cooking off");
                }
                else
                {
                    // (a spent fragment: the rounds scorched, not set off)
                    note(c, "struck, the rounds did not go up");
                }
                pen = 0;
                break;
            }
            case Kind::FuelInternal:
            {
                _fuelHits++;
                _fuel = floatMax(_fuel * 0.6f, 0.0f);
                // (the M1's: a HEAT round into it again tossing the turret)
                if (type->_fuelToss && _fuelHits >= 2 && shaped)
                {
                    StartCookOff(GRandGen.Gauss(1.0f, 2.0f, 4.0f), true);
                    note(c, "struck again by HEAT: the fire reaching the ammunition");
                    pen = 0;
                    break;
                }
                // (the first hit leaks it; another may set it alight)
                const bool fire = _fuelHits >= 2 && _fireLeft <= 0 && GRandGen.RandomValue() < 0.5f;
                if (fire)
                {
                    fuelFire(c, true);
                }
                note(c, fire ? "fuel lost, on fire" : "fuel lost");
                pen -= 30;
                break;
            }
            case Kind::CrewLoader:
                if (_loaderHit < 0)
                {
                    _loaderHit = Glob.time.toFloat();
                    note(c, "the loader hit: the gun not loaded for a minute");
                }
                pen -= 5;
                break;
            case Kind::ReadyRack:
            {
                // (its blast door open, the loader taking a round out, just after
                // a shot: the rounds go up into the turret; shut, they vent out
                // of the blowout panels above, the crew safe, the gun unfed)
                const float since = Glob.time.toFloat() - _lastMainShot;
                if (since >= 0.6f && since <= 1.6f)
                {
                    StartCookOff(GRandGen.Gauss(0.3f, 0.8f, 1.5f), true);
                    note(c, "struck with its door open: the turret goes");
                }
                else if (!_readyRackHit)
                {
                    _readyRackHit = true;
                    for (int i = 0; i < NMagazines(); i++)
                    {
                        if (Magazine* magazine = GetMagazine(i); MainGunMagazine(magazine))
                        {
                            magazine->_ammo = 0;
                        }
                    }
                    vent(c, 12.0f);
                    note(c, "the ready rack burns out through its blowout panels: the gun unfed");
                }
                pen = 0;
                break;
            }
            case Kind::SpareRack:
                if (_spareLeft != 0)
                {
                    _spareLeft = 0;
                    vent(c, 12.0f);
                    // (the turret's roof charred above it)
                    ChangeHit(type->_turretHit.GetIndex(), floatMax(GetHitCont(type->_turretHit), 0.6f));
                    note(c, "the spare rack burns out through its blowout panels");
                }
                pen = 0;
                break;
            case Kind::Engine:
                ChangeHit(type->_engineHit.GetIndex(), 1.0f);
                // (its fuel and oil alight more often than not: burning on the deck
                // for a while, the tank not lost to it)
                if (_fireLeft <= 0 && GRandGen.RandomValue() < 0.6f)
                {
                    fuelFire(c, false);
                    note(c, "destroyed, on fire");
                }
                else
                {
                    note(c, "destroyed");
                }
                pen = 0; // (it stops the round)
                break;
            case Kind::Transmission:
                _transmissionHit = true;
                note(c, "destroyed: immobile");
                pen -= 40;
                break;
            case Kind::TurretRing:
                if (heavy)
                {
                    _ringBroken = true;
                    note(c, "jammed: the turret no longer traverses");
                }
                pen -= 20;
                break;
            default:
                break;
        }
    }
    return hit * through;
}

std::vector<FieldRepair::Fault> Tank::Faults() const
{
    using namespace FieldRepair;
    std::vector<Fault> faults = base::Faults();
    auto part = [&](Part p, float hurt)
    {
        if (hurt >= Worth)
        {
            faults.push_back(FaultOf(p, hurt));
        }
    };
    const TankType* type = Type();
    part(Part::TrackL, GetHitCont(type->_trackLHit));
    part(Part::TrackR, GetHitCont(type->_trackRHit));
    part(Part::Turret, GetHitCont(type->_turretHit));
    part(Part::Gun, GetHitCont(type->_gunHit));
    if (GetTotalDammage() <= 0.1f) // (else listed already)
    {
        part(Part::Hull, GetHitCont(type->_hullHit));
    }
    part(Part::IrCommander, _irHit[0] >= 1 ? 1.0f : 0.0f);
    part(Part::IrGunner, _irHit[1] >= 1 ? 1.0f : 0.0f);
    part(Part::CommanderGun, _comGunHit >= 1 ? 1.0f : 0.0f);
    part(Part::Transmission, _transmissionHit ? 1.0f : 0.0f);
    part(Part::TurretRing, _ringBroken ? 1.0f : 0.0f);
    part(Part::Mantle, _mantleHit ? 1.0f : 0.0f);
    part(Part::Autoloader, _carouselJammed ? 1.0f : 0.0f);
    return faults;
}

void Tank::SetPartHit(FieldRepair::Part part, float hurt)
{
    using FieldRepair::Part;
    const TankType* type = Type();
    switch (part)
    {
        case Part::TrackL: ChangeHit(type->_trackLHit.GetIndex(), hurt); break;
        case Part::TrackR: ChangeHit(type->_trackRHit.GetIndex(), hurt); break;
        case Part::IrCommander: _irHit[0] = hurt; break;
        case Part::IrGunner: _irHit[1] = hurt; break;
        default: base::SetPartHit(part, hurt); break;
    }
}

// (its parts too; not what burnt out or blew off: a rack, its composite's and
// reactive armour)
void Tank::Repair(float ammount)
{
    base::Repair(ammount);
    _irHit[0] = _irHit[1] = _comGunHit = 0;
    _transmissionHit = _ringBroken = _mantleHit = _carouselJammed = false;
    _mantleError = 0;
    _fuelHits = 0;
}

void Tank::StartCookOff(float delay, bool toss)
{
    if (_cookOffLeft >= 0 || _isDead)
    {
        return;
    }
    // (a test's: GP_TEST_COOKOFF=<s>, always that long)
    static const char* fixed = std::getenv("GP_TEST_COOKOFF");
    _cookOffLeft = fixed ? static_cast<float>(atof(fixed)) : delay;
    _cookOffToss = toss;
    _cookOffNext = _cookOffSpark = _cookOffHatch = 0;
    // (the sparks, the gun's flame and the hatches' each starting a fraction
    // of a second apart, in no set order)
    _cookOffAge = 0;
    float starts[3] = {0, GRandGen.Gauss(0.2f, 0.3f, 0.45f), 0};
    starts[2] = starts[1] + GRandGen.Gauss(0.2f, 0.3f, 0.45f);
    for (int i = 2; i > 0; i--)
    {
        std::swap(starts[i], starts[std::min(i, static_cast<int>(GRandGen.RandomValue() * (i + 1)))]);
    }
    std::copy(starts, starts + 3, _cookOffStart);
    for (float& edge : _hatchEdge)
    {
        edge = GRandGen.RandomValue() * 2 * H_PI;
    }
}

void Tank::SimulateComponents(float deltaT)
{
    if (Type()->_components.empty())
    {
        return;
    }
    // (its blocks' blast ready before the first goes: no stall then)
    if (!Type()->_era.empty())
    {
        EraSources();
    }
    // a test: GP_TEST_COMPONENT=<box name>[:<delay s>]: that part struck by
    // a 125 mm sabot through its middle from outside, once, after the delay
    static const char* test = std::getenv("GP_TEST_COMPONENT");
    static bool tested = false;
    if (test && !tested && !_isDead && Glob.time.toFloat() > (strchr(test, ':') ? atof(strchr(test, ':') + 1) : 5.0))
    {
        const std::string part(test, strchr(test, ':') ? strchr(test, ':') - test : strlen(test));
        for (const auto& c : Type()->_components)
        {
            if (std::string(static_cast<const char*>(c.name)) != part)
            {
                continue;
            }
            // (GP_TEST_COMPONENT=<name>:<delay>:<count>: struck so many times, 1.5 s apart)
            static int done = 0;
            const char* countAt = strchr(test, ':') ? strchr(strchr(test, ':') + 1, ':') : nullptr;
            const int count = countAt ? std::max(1, atoi(countAt + 1)) : 1;
            static float next = 0;
            if (Glob.time.toFloat() < next)
            {
                break;
            }
            next = Glob.time.toFloat() + 1.5f;
            tested = ++done >= count;
            const Vector3 middle = (c.min + c.max) * 0.5f;
            const Vector3 at = c.turret ? TurretTransform().FastTransform(middle) : middle;
            // (level, from just outside it: the front's parts (the glacis, the
            // mantle, the turret's cheeks) from ahead, the rest from the side
            // they are nearest)
            const bool front = c.kind == Kind::Composite || c.kind == Kind::GunMantle;
            const Vector3 side = front ? Vector3(0, 0, 1) : Vector3(at.X() >= 0 ? 1.0f : -1.0f, 0, 0); // (its front +z)
            const float half = front ? (c.max.Z() - c.min.Z()) * 0.5f : (c.max.X() - c.min.X()) * 0.5f;
            const Vector3 worldAt = PositionModelToWorld(at + side * (half + 3.0f));
            const Vector3 travel = DirectionModelToWorld(-side) * 1600;
            const AmmoType* ammo = dynamic_cast<const AmmoType*>(VehicleTypes.New(std::getenv("GP_TEST_COMPONENT_AMMO")
                                                                                   ? std::getenv("GP_TEST_COMPONENT_AMMO")
                                                                                   : "Shell125"));
            LOG_INFO(AI, "{}: test: {} struck", static_cast<const char*>(GetDebugName()), part);
            // (GP_TEST_DOOROPEN: as if its gun had just fired, the ready rack's door open)
            if (std::getenv("GP_TEST_DOOROPEN"))
            {
                _lastMainShot = Glob.time.toFloat() - 1.0f;
            }
            if (ammo)
            {
                ComponentHit(nullptr, nullptr, ammo, worldAt, travel, ammo->hit);
            }
            break;
        }
    }
    // the parts it threw that burn where they came down, a while each
    // (TankOrCar::ShedWreckParts), dying down over their last few seconds;
    // the wreck's own fires or not
    for (size_t i = 0; i < _debrisFires.size();)
    {
        DebrisFire& f = _debrisFires[i];
        const float at = Glob.time.toFloat();
        if (!f.thing || at >= f.end)
        {
            _debrisFires.erase(_debrisFires.begin() + i);
            continue;
        }
        if (at >= f.start)
        {
            const float strength = floatMin(1.0f, (f.end - at) / 5.0f);
            for (f.next -= deltaT; f.next <= 0; f.next += 0.22f)
            {
                SteadyFlame(f.thing->Position() + VUp * (0.2f + 0.3f * f.size) + Jitter(0.25f * f.size), VZero,
                            f.size * (0.4f + 0.6f * strength));
            }
        }
        i++;
    }
    if (_isDead)
    {
        _cookOffLeft = -1;
        _fireLeft = 0;
        return;
    }
    const TankType* type = Type();
    const float now = Glob.time.toFloat();
    // the M1's racks: its gun's rounds held to the ready rack's, the spare
    // rack's set; topped up from it after a while out of action
    if (type->_readyRack > 0)
    {
        auto readyRounds = [&]()
        {
            int n = 0;
            for (int i = 0; i < NMagazines(); i++)
            {
                if (const Magazine* magazine = GetMagazine(i); MainGunMagazine(magazine))
                {
                    n += magazine->_ammo;
                }
            }
            return n;
        };
        if (_spareLeft < 0)
        {
            _spareLeft = type->_spareRack;
            _lastCombat = now;
            for (int over = readyRounds() - type->_readyRack; over > 0;)
            {
                Magazine* fullest = nullptr;
                for (int i = 0; i < NMagazines(); i++)
                {
                    Magazine* magazine = GetMagazine(i);
                    if (MainGunMagazine(magazine) && magazine->_ammo > 0 && (!fullest || magazine->_ammo > fullest->_ammo))
                    {
                        fullest = magazine;
                    }
                }
                if (!fullest)
                {
                    break;
                }
                fullest->_ammo = fullest->_ammo - 1;
                over--;
            }
        }
        else if (!_readyRackHit && _spareLeft > 0 &&
                 now - _lastCombat > (std::getenv("GP_TEST_RACKREFILL") ? atof(std::getenv("GP_TEST_RACKREFILL")) : type->_rackRefill))
        {
            int moved = 0;
            for (int ready = readyRounds(); ready < type->_readyRack && _spareLeft > 0; ready++)
            {
                Magazine* emptiest = nullptr;
                for (int i = 0; i < NMagazines(); i++)
                {
                    Magazine* magazine = GetMagazine(i);
                    if (MainGunMagazine(magazine) && magazine->_ammo < magazine->_type->_maxAmmo &&
                        (!emptiest || magazine->_ammo * emptiest->_type->_maxAmmo < emptiest->_ammo * magazine->_type->_maxAmmo))
                    {
                        emptiest = magazine;
                    }
                }
                if (!emptiest)
                {
                    break;
                }
                emptiest->_ammo = emptiest->_ammo + 1;
                _spareLeft--;
                moved++;
            }
            _lastCombat = now;
            if (moved > 0)
            {
                LOG_INFO(AI, "{}: {} rounds moved from the spare rack to the ready rack ({} left)",
                         static_cast<const char*>(GetDebugName()), moved, _spareLeft);
            }
        }
    }
    // (the loader struck: for a minute nobody loads the gun)
    if (_loaderHit >= 0 && now < _loaderHit + 60)
    {
        for (int i = 0; i < NMagazines(); i++)
        {
            if (Magazine* magazine = GetMagazine(i); MainGunMagazine(magazine))
            {
                magazine->_reload = floatMax(magazine->_reload, _loaderHit + 60 - now);
            }
        }
    }
    // fire venting up out of a rack's blowout panels: tall jets, straight up
    if (_ventLeft > 0)
    {
        _ventLeft -= deltaT;
        const Vector3 at = PositionModelToWorld(_ventTurret ? TurretTransform().FastTransform(_ventAt) : _ventAt);
        const float strength = floatMin(1.0f, _ventLeft / 4.0f);
        for (_ventNext -= deltaT; _ventNext <= 0; _ventNext += 0.035f)
        {
            // (a jet standing on the panels, as the hatches' do: along them,
            // not flung)
            Vector3 across = Jitter(0.4f);
            across[1] = 0;
            JetFlame(at + across, VZero, 1.2f + 0.6f * strength);
        }
    }
    // burning fuel: flames where it burns; inside, the fire spreading
    if (_fireLeft > 0)
    {
        _fireLeft -= deltaT;
        for (_fireNext -= deltaT; _fireNext <= 0; _fireNext += 0.09f)
        {
            // (somewhere over its footprint, standing on the deck)
            const Vector3 spot = _fireAt + Vector3(_fireSpread.X() * (GRandGen.RandomValue() * 2 - 1), 0.3f,
                                                   _fireSpread.Z() * (GRandGen.RandomValue() * 2 - 1));
            SteadyFlame(PositionModelToWorld(spot), Speed(), 1.0f);
        }
        if (_fireHurt > 0)
        {
            const float now = GetHitCont(type->_hullHit) + _fireHurt * deltaT;
            ChangeHit(type->_hullHit.GetIndex(), floatMin(now, 1.0f));
            if (now >= 1 && _cookOffLeft < 0)
            {
                StartCookOff(0.5f, true); // (the fire reaching the ammunition)
            }
        }
    }
    // a wreck burning on, the flames standing where they burn: its turret
    // gone, a big fire in the turret ring; still on, flames out of its hatches
    if (IsDammageDestroyed() && _wreckFireLeft < 0)
    {
        _wreckFireLeft = GRandGen.Gauss(60.0f, 120.0f, 180.0f);
    }
    if (_wreckFireLeft > 0 && (_cookOffLeft < 0 || _cookOffAge > _cookOffStart[2] + 2))
    {
        _wreckFireLeft -= deltaT;
        const float strength = floatMin(1.0f, _wreckFireLeft / 40.0f); // (dying down over its last 40 s)
        const TankType* type = Type();
        for (_wreckFireNext -= deltaT; _wreckFireNext <= 0; _wreckFireNext += 0.18f + 0.3f * (1 - strength))
        {
            if (TurretGone())
            {
                Vector3 ring = type->_mainTurret._yAxis;
                for (const auto& c : type->_components)
                {
                    if (c.kind == Kind::TurretRing)
                    {
                        ring = Vector3((c.min.X() + c.max.X()) * 0.5f, c.max.Y(), (c.min.Z() + c.max.Z()) * 0.5f);
                    }
                }
                SteadyFlame(PositionModelToWorld(ring) + Jitter(0.7f), Speed(), 2.4f * (0.4f + 0.6f * strength));
            }
            else
            {
                const Matrix4 turret = TurretTransform();
                for (const char* point : {"osa_poklop_commander", "osa_poklop_gunner"})
                {
                    if (Shape* mem = _shape->MemoryLevel(); mem && mem->PointIndex(point) >= 0)
                    {
                        SteadyFlame(PositionModelToWorld(turret.FastTransform(_shape->MemoryPoint(point))) + Jitter(0.15f),
                                    Speed(), 1.0f * (0.4f + 0.6f * strength));
                    }
                }
            }
        }
    }
    if (_cookOffLeft < 0)
    {
        return;
    }
    // the ammunition burning: sparks spewing sideways from the turret ring,
    // smoke and flame out of the barrel and the hatches' seams (out of the
    // open hatches in columns); then the turret goes, or the fire burns out
    _cookOffLeft -= deltaT;
    _cookOffAge += deltaT;
    // (none piled up before its start)
    if (_cookOffAge < _cookOffStart[0])
    {
        _cookOffSpark = 0;
    }
    if (_cookOffAge < _cookOffStart[1])
    {
        _cookOffNext = 0;
    }
    if (_cookOffAge < _cookOffStart[2])
    {
        _cookOffHatch = 0;
    }
    const Matrix4 turret = TurretTransform(), gun = GunTurretTransform();
    const bool open = _commanderHidden < 0.5f || _gunnerHidden < 0.5f;
    Vector3 ring = type->_mainTurret._yAxis;
    float ringR = 1.1f;
    for (const auto& c : type->_components)
    {
        if (c.kind == Kind::TurretRing)
        {
            // (just above the deck, out at the turret's skirt: the gap the
            // sparks spray out of, not under the turret's overhang)
            ring = Vector3((c.min.X() + c.max.X()) * 0.5f, c.max.Y() + 0.08f, (c.min.Z() + c.max.Z()) * 0.5f);
            ringR = floatMax(c.max.X() - c.min.X(), c.max.Z() - c.min.Z()) * 0.5f + 0.15f;
        }
    }
    const Vector3 muzzle = PositionModelToWorld(gun.FastTransform(type->_mainTurret._pos));
    const Vector3 bore = DirectionModelToWorld(gun.Rotate(type->_mainTurret._dir));
    Vector3 hatches[2];
    int nHatches = 0;
    for (const char* point : {"osa_poklop_commander", "osa_poklop_gunner"})
    {
        if (Shape* mem = _shape->MemoryLevel(); mem && mem->PointIndex(point) >= 0)
        {
            hatches[nHatches++] = PositionModelToWorld(turret.FastTransform(_shape->MemoryPoint(point)));
        }
    }
    // (the gun's flame: a jet out of the muzzle, about 50 degrees off the
    // vertical, forward along the barrel)
    Vector3 ahead = bore - VUp * bore.DotProduct(VUp);
    ahead = ahead.SquareSize() > 1e-4f ? ahead.Normalized() : bore;
    const Vector3 muzzleJet = VUp * 0.643f + ahead * 0.766f;
    for (_cookOffNext -= deltaT; _cookOffAge >= _cookOffStart[1] && _cookOffNext <= 0; _cookOffNext += 0.025f)
    {
        JetFlame(muzzle, muzzleJet, 1.35f);
    }
    // (the hatches': open, columns out of them; shut, small tongues out of
    // a seam at one edge, licking off to that side)
    for (_cookOffHatch -= deltaT; _cookOffAge >= _cookOffStart[2] && _cookOffHatch <= 0; _cookOffHatch += 0.05f)
    {
        for (int h = 0; h < nHatches; h++)
        {
            if (open)
            {
                JetFlame(hatches[h], VZero, 1.5f);
            }
            else
            {
                const Vector3 edge = DirectionModelToWorld(
                    turret.Rotate(Vector3(std::cos(_hatchEdge[h]), 0, std::sin(_hatchEdge[h]))));
                JetFlame(hatches[h] + edge * 0.3f, VUp + edge * 0.8f, 0.9f);
            }
        }
    }
    if (_cookOffToss && _cookOffAge >= _cookOffStart[0])
    {
        for (_cookOffSpark -= deltaT; _cookOffSpark <= 0; _cookOffSpark += 0.003f) // (from its start: set by the check above)
        {
            const float a = GRandGen.RandomValue() * 2 * H_PI;
            const Vector3 out = turret.Rotate(Vector3(std::cos(a), 0, std::sin(a)));
            const Vector3 at = PositionModelToWorld(turret.FastTransform(ring) + out * ringR);
            Spark(at, Speed() + DirectionModelToWorld(out) * (5 + 6 * GRandGen.RandomValue()) + VUp * (1 + 2.5f * GRandGen.RandomValue()));
        }
    }
    if (_cookOffLeft < 0)
    {
        LOG_INFO(AI, "{}: the ammunition goes up{}", static_cast<const char*>(GetDebugName()),
                 _cookOffToss ? ", the turret tossed" : ", the turret stays on");
        _forceToss = _cookOffToss ? 1 : 0;
        _cookOffLeft = -1;
        SetDammage(1.0f);
    }
}
