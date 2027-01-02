#include <Poseidon/World/Entities/Weapons/WeaponHandling.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Poseidon::WeaponHandling
{
namespace
{
constexpr float Pi = 3.14159265f;
constexpr float DegToRad = Pi / 180.0f;

// Length of the stock breathing loop (People\breath), used when it isn't playing.
constexpr float DefaultBreathLength = 1.16f;

// Pistol-calibre muzzle velocity: primary weapons below this are SMGs.
constexpr float SmgMaxInitSpeed = 500;

// The gun closes in on the aim no faster than it can brake at half its
// acceleration (sqrt(accel * error)), leaving room for frame steps. Within
// SettleRange of the aim it eases in linearly instead, which needs at most
// full acceleration to follow.
constexpr float SettleRange = 0.01f;
constexpr float MaxFollowStep = 1.0f / 60;
// Braking authority over the acceleration (see StepFollow).
constexpr float BrakeFactor = 3;
// The least of its acceleration a gun has, on the aim (see accelRampDeg).
constexpr float MinRampAccel = 0.25f;

// Recoil left when a bipod rests on the ground or on cover.
constexpr float BipodRecoil = 1.0f / 6;

// Random jitter at rest. Pistols and SMGs have none; walking still adds some.
constexpr float RestingJitterAmount = 0.005f;

// Infantry machine guns shoot about 5 MOA groups, typical for a GPMG on its
// bipod; their configs' 0.0007 dispersion shoots about 2.5 MOA, like a rifle.
constexpr float MachineGunGroupMoa = 5;

// clang-format off
constexpr Tuning BuiltIn = {
    {
        //                   zone accel speed sway  jitter               rested winded  recoil s/k/p       bipod        spread group ramp
        /* Light         */ {0.0f, 0.0f, 0.0f, 0.7f,  0.0f,                0.0f, 2.4f, {1.0f, 0.9f, 0.8f}, BipodRecoil, 1.0f, 0.0f, 0.0f},
        /* Rifle         */ {3.0f, 4.0f, 3.3f, 1.0f,  RestingJitterAmount, 1.0f, 4.0f, {1.0f, 0.8f, 0.6f}, BipodRecoil, 1.0f, 0.0f, 3.0f},
        /* RifleAttached */ {5.0f, 2.5f, 2.8f, 1.2f,  RestingJitterAmount, 1.4f, 5.0f, {1.0f, 0.8f, 0.6f}, BipodRecoil, 1.0f, 0.0f, 3.5f},
        /* LightLauncher */ {6.0f, 2.1f, 2.6f, 1.35f, RestingJitterAmount, 1.7f, 5.6f, {1.0f, 0.9f, 0.8f}, BipodRecoil, 1.0f, 0.0f, 4.0f},
        /* MachineGun    */ {8.0f, 1.5f, 2.0f, 1.8f,  RestingJitterAmount, 2.6f, 7.5f, {1.0f, 0.8f, 0.6f}, BipodRecoil, 1.0f, MachineGunGroupMoa, 5.0f},
        /* Launcher      */ {9.0f, 1.1f, 1.6f, 2.2f,  RestingJitterAmount, 3.2f, 9.0f, {1.0f, 0.9f, 0.8f}, BipodRecoil, 1.0f, 0.0f, 6.0f},
    },
    {0.85f, 0.6f, 0.38f}, // random sway by stance (a little less than it was)
    {1.0f, 0.55f, 0.3f}, // breathing sway by stance
    0.0025f,             // breathing amplitude
    0.45f,               // side-to-side part of the figure of eight
    4.5f,                // seconds per breath at rest
    0.15f,               // winded wears off about 6.7x slower than stamina
    1.5f,                // recoil at a run, relative to standing still
    0.25f,               // aim left higher after a shot, degrees per unit of recoil
    0.12f,               // and to one side, up to
    {0.0f, 0.0f, 0.0f},  // first-person camera adjustment
    0.0f,                // stop on both axes when crossing either aim line
    {},
    0,
};
// clang-format on

Tuning Live = BuiltIn;

constexpr const char* ClassNames[HandlingClassCount] = {"light",         "rifle",      "rifleAttached",
                                                        "lightLauncher", "machineGun", "launcher"};
constexpr const char* ClassLabels[HandlingClassCount] = {"Pistol / SMG", "Rifle",       "Rifle + GL / scope",
                                                         "LAW / RPG",    "Machine gun", "Heavy launcher"};

bool EqualsNoCase(const char* a, const char* b)
{
    for (; *a && *b; a++, b++)
    {
        if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b)))
        {
            return false;
        }
    }
    return *a == *b;
}

const ClassTuning& Get(HandlingClass handling)
{
    return Live.classes[static_cast<int>(handling)];
}

int StanceIndex(Stance stance)
{
    return static_cast<int>(stance);
}

// Prone, or resting the weapon on cover, steadies it the same way.
Stance Rested(Stance stance, bool cover)
{
    return cover ? Stance::Prone : stance;
}

// The tuning file's field names for a row.
struct Field
{
    const char* key;
    float& (*get)(ClassTuning&);
};

const Field Fields[] = {
    {"floatZone", [](ClassTuning& t) -> float& { return t.floatZoneDeg; }},
    {"accel", [](ClassTuning& t) -> float& { return t.accel; }},
    {"maxSpeed", [](ClassTuning& t) -> float& { return t.maxSpeed; }},
    {"sway", [](ClassTuning& t) -> float& { return t.sway; }},
    {"jitter", [](ClassTuning& t) -> float& { return t.jitter; }},
    {"breathRested", [](ClassTuning& t) -> float& { return t.breathRested; }},
    {"breathWinded", [](ClassTuning& t) -> float& { return t.breathWinded; }},
    {"recoilStanding", [](ClassTuning& t) -> float& { return t.recoil[0]; }},
    {"recoilKneeling", [](ClassTuning& t) -> float& { return t.recoil[1]; }},
    {"recoilProne", [](ClassTuning& t) -> float& { return t.recoil[2]; }},
    {"recoilBipod", [](ClassTuning& t) -> float& { return t.bipodRecoil; }},
    {"spread", [](ClassTuning& t) -> float& { return t.spread; }},
    {"minGroupMoa", [](ClassTuning& t) -> float& { return t.minGroupMoa; }},
    {"accelRamp", [](ClassTuning& t) -> float& { return t.accelRampDeg; }},
};

struct GlobalField
{
    const char* key;
    float& (*get)(Tuning&);
};

const GlobalField GlobalFields[] = {
    {"swayStanding", [](Tuning& t) -> float& { return t.swayStance[0]; }},
    {"swayKneeling", [](Tuning& t) -> float& { return t.swayStance[1]; }},
    {"swayProne", [](Tuning& t) -> float& { return t.swayStance[2]; }},
    {"breathStanding", [](Tuning& t) -> float& { return t.breathStance[0]; }},
    {"breathKneeling", [](Tuning& t) -> float& { return t.breathStance[1]; }},
    {"breathProne", [](Tuning& t) -> float& { return t.breathStance[2]; }},
    {"breathAmplitude", [](Tuning& t) -> float& { return t.breathAmplitude; }},
    {"breathTurnRatio", [](Tuning& t) -> float& { return t.breathTurnRatio; }},
    {"restedBreathPeriod", [](Tuning& t) -> float& { return t.restedBreathPeriod; }},
    {"windedRecovery", [](Tuning& t) -> float& { return t.windedRecovery; }},
    {"recoilMoving", [](Tuning& t) -> float& { return t.recoilMoving; }},
    {"recoilShiftUp", [](Tuning& t) -> float& { return t.recoilShiftUp; }},
    {"recoilShiftSide", [](Tuning& t) -> float& { return t.recoilShiftSide; }},
    {"cameraRight", [](Tuning& t) -> float& { return t.cameraOffset[0]; }},
    {"cameraUp", [](Tuning& t) -> float& { return t.cameraOffset[1]; }},
    {"cameraForward", [](Tuning& t) -> float& { return t.cameraOffset[2]; }},
    {"stopBothAxes", [](Tuning& t) -> float& { return t.stopBothAxes; }},
};

bool SetField(ClassTuning& row, const char* key, float value)
{
    for (const Field& field : Fields)
    {
        if (EqualsNoCase(field.key, key))
        {
            field.get(row) = value;
            return true;
        }
    }
    return false;
}

// (what a row's weight sets: ForWeapon)
bool IsMotion(const char* key)
{
    for (const char* motion : {"accel", "maxSpeed", "accelRamp", "breathRested", "breathWinded"})
    {
        if (EqualsNoCase(motion, key))
        {
            return true;
        }
    }
    return false;
}

void WriteRow(std::FILE* file, const char* prefix, const ClassTuning& row, bool motion = true)
{
    ClassTuning copy = row;
    for (const Field& field : Fields)
    {
        if (motion || !IsMotion(field.key))
        {
            std::fprintf(file, "%s.%s = %g\n", prefix, field.key, field.get(copy));
        }
    }
}

WeaponTuning* FindWeapon(Tuning& tuning, const char* weapon)
{
    for (int i = 0; i < tuning.weaponCount; i++)
    {
        if (EqualsNoCase(tuning.weapons[i].name, weapon))
        {
            return &tuning.weapons[i];
        }
    }
    return nullptr;
}

WeaponTuning* AddWeapon(Tuning& tuning, const char* weapon, const ClassTuning& from)
{
    if (WeaponTuning* existing = FindWeapon(tuning, weapon))
    {
        return existing;
    }
    if (tuning.weaponCount >= MaxWeaponOverrides || std::strlen(weapon) >= sizeof(tuning.weapons[0].name))
    {
        return nullptr;
    }
    WeaponTuning& entry = tuning.weapons[tuning.weaponCount++];
    std::strcpy(entry.name, weapon);
    entry.params = from;
    entry.ownMotion = true;
    return &entry;
}

char* Trim(char* text)
{
    while (std::isspace(static_cast<unsigned char>(*text)))
    {
        text++;
    }
    char* end = text + std::strlen(text);
    while (end > text && std::isspace(static_cast<unsigned char>(end[-1])))
    {
        *--end = 0;
    }
    return text;
}
} // namespace

const Tuning& DefaultTuning()
{
    return BuiltIn;
}

Tuning& CurrentTuning()
{
    return Live;
}

const char* HandlingClassName(HandlingClass handling)
{
    return ClassNames[static_cast<int>(handling)];
}

const char* HandlingClassLabel(HandlingClass handling)
{
    return ClassLabels[static_cast<int>(handling)];
}

const ClassTuning& Params(HandlingClass handling, const char* weapon)
{
    if (weapon && Live.weaponCount > 0)
    {
        if (const WeaponTuning* entry = FindWeapon(Live, weapon))
        {
            return entry->params;
        }
    }
    return Get(handling);
}

ClassTuning* FindOverride(const char* weapon)
{
    WeaponTuning* entry = FindWeapon(Live, weapon);
    return entry ? &entry->params : nullptr;
}

ClassTuning* AddOverride(const char* weapon, HandlingClass handling, float weight)
{
    const ClassTuning& row = Get(handling);
    WeaponTuning* entry = AddWeapon(Live, weapon, weight > 0 ? MotionByWeight(row, handling, weight) : row);
    return entry ? &entry->params : nullptr;
}

ClassTuning* EditOverride(const char* weapon, HandlingClass handling, float weight)
{
    WeaponTuning* entry = FindWeapon(Live, weapon);
    if (!entry)
    {
        return AddOverride(weapon, handling, weight);
    }
    if (!entry->ownMotion)
    {
        entry->params = MotionByWeight(entry->params, handling, weight);
        entry->ownMotion = true;
    }
    return &entry->params;
}

float TypicalWeight(const WeaponTraits& traits, HandlingClass handling)
{
    switch (handling)
    {
        case HandlingClass::Light:
            return traits.handGun ? 1.1f : 3.3f;
        case HandlingClass::Rifle:
            return RifleKg;
        case HandlingClass::RifleAttached:
            return 5.2f;
        case HandlingClass::LightLauncher:
            return 5.5f;
        case HandlingClass::MachineGun:
            return MachineGunKg;
        case HandlingClass::Launcher:
            return 15;
    }
    return RifleKg;
}

ClassTuning MotionByWeight(const ClassTuning& row, HandlingClass handling, float weight)
{
    if (handling == HandlingClass::Light)
    {
        weight *= CompactPart;
    }
    if (handling == HandlingClass::LightLauncher || handling == HandlingClass::Launcher)
    {
        weight = std::max(weight, LauncherLeastKg);
    }
    // the rows by weight: how slow each is to turn (its inertia is what the weight
    // adds to, not the acceleration), never less than a lighter one's
    struct Motion
    {
        float inertia, slowness, ramp, rested, winded;
    };
    constexpr HandlingClass rows[] = {HandlingClass::Light, HandlingClass::Rifle, HandlingClass::MachineGun,
                                      HandlingClass::Launcher};
    constexpr float at[] = {LightKg, RifleKg, MachineGunKg, LauncherKg};
    Motion motion[4] = {};
    for (int i = 0; i < 4; i++)
    {
        const ClassTuning& r = Get(rows[i]);
        motion[i] = {r.accel > 0 ? 1 / r.accel : 0, r.accel > 0 && r.maxSpeed > 0 ? 1 / r.maxSpeed : 0, r.accelRampDeg,
                     r.breathRested, r.breathWinded};
        if (i > 0)
        {
            const Motion& less = motion[i - 1];
            Motion& m = motion[i];
            m = {std::max(m.inertia, less.inertia), std::max(m.slowness, less.slowness), std::max(m.ramp, less.ramp),
                 std::max(m.rested, less.rested), std::max(m.winded, less.winded)};
        }
    }
    int i = 0;
    while (i < 2 && weight > at[i + 1])
    {
        i++;
    }
    const float part = std::clamp((weight - at[i]) / (at[i + 1] - at[i]), 0.0f, 1.0f);
    auto between = [&](float Motion::*value)
    { return motion[i].*value + (motion[i + 1].*value - motion[i].*value) * part; };
    ClassTuning out = row;
    const float inertia = between(&Motion::inertia), slowness = between(&Motion::slowness);
    out.accel = inertia > 1e-4f ? 1 / inertia : 0; // (none: it follows the aim at once)
    out.maxSpeed = slowness > 1e-4f ? 1 / slowness : 0;
    out.accelRampDeg = between(&Motion::ramp);
    out.breathRested = between(&Motion::rested);
    out.breathWinded = between(&Motion::winded);
    return out;
}

float Quickness(float balance, bool foregrip)
{
    const float out = (TurnedAbout + balance) / (TurnedAbout + UsualBalance);
    return std::clamp(1 / (out * out), 0.65f, 1.8f) * (foregrip ? ForegripQuicker : 1.0f);
}

Kick KickOf(float weight, bool foregrip)
{
    Kick kick;
    // (inversely as its weight, the owner 12-31: a light gun of a big round kicks up hard)
    const float share = std::clamp(RifleKg / std::max(weight, 0.1f), KickLeast, KickMost);
    kick.aside = std::max(1 - share, 0.0f);
    kick.up = share * (foregrip ? ForegripKick : 1.0f);
    kick.seen = kick.up * std::min(share, 1.0f);
    kick.back = std::min(share, 1.0f);
    return kick;
}

ClassTuning ForWeapon(HandlingClass handling, const char* weapon, float weight, float quickness)
{
    ClassTuning row;
    if (const WeaponTuning* entry = weapon && Live.weaponCount > 0 ? FindWeapon(Live, weapon) : nullptr)
    {
        row = entry->ownMotion ? entry->params : MotionByWeight(entry->params, handling, weight);
    }
    else
    {
        row = MotionByWeight(Get(handling), handling, weight);
    }
    row.quickness = quickness;
    return row;
}

void RemoveOverride(const char* weapon)
{
    WeaponTuning* entry = FindWeapon(Live, weapon);
    if (!entry)
    {
        return;
    }
    WeaponTuning* last = &Live.weapons[Live.weaponCount - 1];
    std::copy(entry + 1, last + 1, entry);
    Live.weaponCount--;
}

bool SaveTuning(const char* path, const Tuning& tuning)
{
    std::FILE* file = std::fopen(path, "w");
    if (!file)
    {
        return false;
    }
    Tuning copy = tuning;
    std::fprintf(file, "# Weapon handling tuning (dev panel, Weapons tab). Lines are key = value;\n"
                       "# missing keys keep the built-in value. Angles in degrees, inertia in rad/s^2.\n\n");
    // (weapons' own rows hold their inertia and breathing only where set since
    // weapons had weights: older ones' were copies of their class's)
    std::fprintf(file, "global.weights = 1\n");
    for (const GlobalField& field : GlobalFields)
    {
        std::fprintf(file, "global.%s = %g\n", field.key, field.get(copy));
    }
    for (int i = 0; i < HandlingClassCount; i++)
    {
        std::fprintf(file, "\n");
        WriteRow(file, ClassNames[i], copy.classes[i]);
    }
    for (int i = 0; i < copy.weaponCount; i++)
    {
        char prefix[80];
        std::snprintf(prefix, sizeof(prefix), "weapon.%s", copy.weapons[i].name);
        std::fprintf(file, "\n");
        WriteRow(file, prefix, copy.weapons[i].params, copy.weapons[i].ownMotion);
    }
    bool ok = std::ferror(file) == 0;
    ok = std::fclose(file) == 0 && ok;
    return ok;
}

bool LoadTuning(const char* path, Tuning& tuning)
{
    std::FILE* file = std::fopen(path, "r");
    if (!file)
    {
        return false;
    }
    Tuning loaded = BuiltIn;
    bool weights = false;
    char line[256];
    while (std::fgets(line, sizeof(line), file))
    {
        if (char* comment = std::strchr(line, '#'))
        {
            *comment = 0;
        }
        char* equals = std::strchr(line, '=');
        if (!equals)
        {
            continue;
        }
        *equals = 0;
        char* key = Trim(line);
        char* valueText = Trim(equals + 1);
        char* end = nullptr;
        float value = std::strtof(valueText, &end);
        if (end == valueText || !std::isfinite(value))
        {
            continue;
        }
        char* dot = std::strchr(key, '.');
        if (!dot)
        {
            continue;
        }
        *dot = 0;
        const char* group = key;
        char* rest = dot + 1;
        if (EqualsNoCase(group, "global"))
        {
            weights = weights || (EqualsNoCase(rest, "weights") && value != 0);
            for (const GlobalField& field : GlobalFields)
            {
                if (EqualsNoCase(field.key, rest))
                {
                    field.get(loaded) = value;
                }
            }
        }
        else if (EqualsNoCase(group, "weapon"))
        {
            // weapon.<class name>.<field>
            char* fieldDot = std::strrchr(rest, '.');
            if (!fieldDot)
            {
                continue;
            }
            *fieldDot = 0;
            // a weapon row starts from the rifle row; saved files list every field
            const bool known = FindWeapon(loaded, rest) != nullptr;
            WeaponTuning* entry = AddWeapon(loaded, rest, loaded.classes[static_cast<int>(HandlingClass::Rifle)]);
            if (entry)
            {
                entry->ownMotion = (known && entry->ownMotion) || (weights && IsMotion(fieldDot + 1));
                SetField(entry->params, fieldDot + 1, value);
            }
        }
        else
        {
            HandlingClass handling;
            if (ParseHandling(group, handling))
            {
                SetField(loaded.classes[static_cast<int>(handling)], rest, value);
            }
        }
    }
    std::fclose(file);
    tuning = loaded;
    return true;
}

HandlingClass Classify(const WeaponTraits& traits)
{
    if (traits.launcher)
    {
        bool light = traits.magazineSlots > 0 && traits.magazineSlots <= LightLauncherMaxSlots;
        return light ? HandlingClass::LightLauncher : HandlingClass::Launcher;
    }
    if (traits.handGun)
    {
        return HandlingClass::Light;
    }
    if (traits.magazineAmmo >= MachineGunMinAmmo)
    {
        return HandlingClass::MachineGun;
    }
    if (traits.initSpeed > 0 && traits.initSpeed < SmgMaxInitSpeed)
    {
        return HandlingClass::Light; // SMG
    }
    if (traits.muzzles > 1 || traits.minOpticsZoom <= SniperZoomMax)
    {
        return HandlingClass::RifleAttached;
    }
    return HandlingClass::Rifle;
}

bool ParseHandling(const char* text, HandlingClass& out)
{
    if (!text)
    {
        return false;
    }
    if (EqualsNoCase(text, "light"))
    {
        out = HandlingClass::Light;
    }
    else if (EqualsNoCase(text, "rifle"))
    {
        out = HandlingClass::Rifle;
    }
    else if (EqualsNoCase(text, "rifleAttached") || EqualsNoCase(text, "rifleGL"))
    {
        out = HandlingClass::RifleAttached;
    }
    else if (EqualsNoCase(text, "lightLauncher"))
    {
        out = HandlingClass::LightLauncher;
    }
    else if (EqualsNoCase(text, "machineGun") || EqualsNoCase(text, "heavy"))
    {
        out = HandlingClass::MachineGun;
    }
    else if (EqualsNoCase(text, "launcher"))
    {
        out = HandlingClass::Launcher;
    }
    else
    {
        return false;
    }
    return true;
}

bool HasBipod(const WeaponTraits& traits, HandlingClass handling)
{
    if (traits.launcher || traits.handGun || handling == HandlingClass::Launcher ||
        handling == HandlingClass::LightLauncher)
    {
        return false;
    }
    if (handling == HandlingClass::MachineGun)
    {
        return true;
    }
    return traits.minOpticsZoom <= SniperZoomMax;
}

float FloatZone(const ClassTuning& params)
{
    return params.floatZoneDeg * DegToRad;
}

float FloatZone(HandlingClass handling)
{
    return FloatZone(Get(handling));
}

bool InstantFollow(const ClassTuning& params)
{
    return params.accel <= 0;
}

bool InstantFollow(HandlingClass handling)
{
    return InstantFollow(Get(handling));
}

FollowLimits Follow(const ClassTuning& params)
{
    return {params.accel * QuickerAccel * params.quickness,
            params.maxSpeed * QuickerSpeed * std::sqrt(params.quickness), params.accelRampDeg * DegToRad};
}

FollowLimits Follow(HandlingClass handling)
{
    return Follow(Get(handling));
}

void StepFollow(float& pos, float& speed, float target, float targetSpeed, const FollowLimits& limits, float deltaT)
{
    if (limits.accel <= 0 || deltaT <= 0)
    {
        pos = target;
        speed = targetSpeed;
        return;
    }
    int steps = static_cast<int>(std::ceil(deltaT / MaxFollowStep));
    float dt = deltaT / steps;
    for (int i = 0; i < steps; i++)
    {
        // Where the aim will be at the end of this step.
        float aim = target - targetSpeed * dt * (steps - 1 - i);
        float error = aim - pos;
        float absError = std::fabs(error);
        // On the aim, and the aim moving no harder than the gun can: it stays on
        // it. (Easing in as below it fell behind a slowly swaying aim, caught up,
        // stopped on it and fell behind again, over and over: the heavier guns
        // and all with a magnified scope shook, standing still.)
        const float needed = error / dt;
        if (std::fabs(needed) <= limits.maxSpeed && std::fabs(needed - speed) <= limits.accel * dt)
        {
            pos = aim;
            speed = needed;
            continue;
        }
        // Full acceleration far from the aim, less (down to MinRampAccel of it)
        // as the gun closes in, so it eases onto the aim rather than arriving hard.
        float accel = limits.accel;
        if (limits.rampRange > 0)
        {
            accel *= std::clamp(absError / limits.rampRange, MinRampAccel, 1.0f);
        }
        float settle = std::sqrt(accel / SettleRange);
        // Fastest closing speed from which the gun can still brake to a stop on the aim.
        float closing = std::min(std::sqrt(accel * absError), settle * absError);
        // Matching the aim's speed only while still catching up: once the gun
        // is on the aim, a stale aim speed (the mouse just stopped) would carry
        // it past and make it wobble before settling.
        float lead = targetSpeed * std::min(1.0f, absError / SettleRange);
        float wanted = lead + std::copysign(closing, error);
        // Arms stop a gun harder than they swing it: braking gets BrakeFactor
        // times the acceleration.
        float change = wanted - speed;
        bool braking = change * speed < 0;
        float maxChange = accel * dt * (braking ? BrakeFactor : 1);
        speed = std::clamp(speed + std::clamp(change, -maxChange, maxChange), -limits.maxSpeed, limits.maxSpeed);
        float next = pos + speed * dt;
        // Never past the aim: a gun that would cross it stops on it, keeping
        // only as much speed as the aim itself has in that direction.
        if (error * (aim - next) <= 0 && next != pos)
        {
            next = aim;
            speed = speed * targetSpeed > 0 ? std::copysign(std::min(std::fabs(speed), std::fabs(targetSpeed)), speed) : 0;
        }
        pos = next;
    }
    // Settled: stop creeping.
    if (std::fabs(target - pos) < 1e-4f && std::fabs(speed - targetSpeed) < limits.accel * deltaT)
    {
        pos = target;
        speed = targetSpeed;
    }
}

// Down on a knee, his elbow on the other one: steadier again than the tuning's own share
// for the stance (the player's tuning file may have that one)
constexpr float KneelingSteady = 0.56f;
// (and lying down a little too, for that to stay the steadiest)
constexpr float ProneSteady = 0.87f;
static float StanceSteady(Stance stance)
{
    return stance == Stance::Kneeling ? KneelingSteady : stance == Stance::Prone ? ProneSteady : 1.0f;
}

float SwayFactor(const ClassTuning& params, Stance stance, bool bipod, bool cover)
{
    stance = Rested(stance, cover);
    if (bipod && stance == Stance::Prone)
    {
        return 0;
    }
    return params.sway * Live.swayStance[StanceIndex(stance)] * StanceSteady(stance);
}

float HeavyStandingFactor()
{
    const float standing = Live.swayStance[StanceIndex(Stance::Standing)];
    return standing > 1e-4f ? HeavyStandingSway / standing : 1.0f;
}

float SwayFactor(HandlingClass handling, Stance stance, bool bipod, bool cover)
{
    return SwayFactor(Get(handling), stance, bipod, cover);
}

SwayOffset BreathingSway(const ClassTuning& params, Stance stance, bool bipod, bool cover, float winded, float phase)
{
    stance = Rested(stance, cover);
    if (bipod && stance == Stance::Prone)
    {
        return {0, 0};
    }
    // even a short sprint leaves you noticeably out of breath
    float breathless = std::sqrt(std::clamp(winded, 0.0f, 1.0f));
    float amplitude =
        Live.breathAmplitude * (params.breathRested + (params.breathWinded - params.breathRested) * breathless);
    amplitude *= Live.breathStance[StanceIndex(stance)] * StanceSteady(stance);
    float angle = 2 * Pi * phase;
    // A slow figure of eight: up and down with each breath, side to side twice.
    return {amplitude * std::sin(angle), amplitude * Live.breathTurnRatio * std::sin(2 * angle)};
}

SwayOffset BreathingSway(HandlingClass handling, Stance stance, bool bipod, bool cover, float winded, float phase)
{
    return BreathingSway(Get(handling), stance, bipod, cover, winded, phase);
}

float RestingJitter(const ClassTuning& params)
{
    return params.jitter;
}

float RestingJitter(HandlingClass handling)
{
    return RestingJitter(Get(handling));
}

float BreathPeriod(float soundLength, float soundFreq, float winded)
{
    if (soundLength <= 0)
    {
        soundLength = DefaultBreathLength;
    }
    if (soundFreq <= 0)
    {
        soundFreq = 1;
    }
    winded = std::clamp(winded, 0.0f, 1.0f);
    // The breathing sound's own tempo (same playback rate as Man::SimulateSound).
    float soundPeriod = soundLength / (soundFreq * (winded + 1) * 0.5f);
    // Calm and slow at rest, panting in time with the sound when winded.
    float rested = std::max(Live.restedBreathPeriod, 0.1f);
    return rested + (soundPeriod - rested) * std::sqrt(winded);
}

float UpdateWinded(float winded, float tired, float recovery, float deltaT)
{
    if (tired >= winded)
    {
        return tired;
    }
    return std::max(tired, winded - recovery * Live.windedRecovery * deltaT);
}

float Dispersion(const ClassTuning& params, float configDispersion)
{
    return std::max(configDispersion * params.spread, params.minGroupMoa * DispersionPerGroupMoa);
}

float Dispersion(HandlingClass handling, float configDispersion)
{
    return Dispersion(Get(handling), configDispersion);
}

float RecoilFactor(const ClassTuning& params, bool bipod, Stance stance, bool cover)
{
    // a bipod resting on the ground or on cover takes the place of the stance
    if (bipod && Rested(stance, cover) == Stance::Prone)
    {
        return params.bipodRecoil;
    }
    return params.recoil[StanceIndex(stance)];
}

float RecoilFactor(HandlingClass handling, bool bipod, Stance stance, bool cover)
{
    return RecoilFactor(Get(handling), bipod, stance, cover);
}
} // namespace Poseidon::WeaponHandling

namespace Poseidon::WeaponHandling
{
float MovingRecoil(float speed)
{
    constexpr float RunSpeed = 4.5f;
    float t = std::clamp(speed / RunSpeed, 0.0f, 1.0f);
    return 1 + (Live.recoilMoving - 1) * t;
}

AimShift RecoilShift(float recoilFactor, float random, const Kick& kick)
{
    // bigger or smaller by up to a third, to the left or right
    float side = random * 2 - 1;
    float size = recoilFactor * (0.67f + 0.66f * std::fabs(side));
    // (what a heavy one does not go up goes to the side)
    const float aside = Live.recoilShiftSide + kick.aside * Live.recoilShiftUp;
    return {Live.recoilShiftUp * DegToRad * size * kick.up, aside * DegToRad * recoilFactor * side};
}
} // namespace Poseidon::WeaponHandling

namespace Poseidon::WeaponHandling
{
float ZeroRange(float muzzleVelocity)
{
    return muzzleVelocity >= 600 ? 300.0f : muzzleVelocity >= 330 ? 100.0f : 25.0f;
}

void ZeroedDirection(const float muzzle[3], const float eye[3], const float sight[3], float range,
                     float muzzleVelocity, float airFriction, float coefGravity, float out[3])
{
    constexpr float G = 9.81f;
    const float target[3] = {eye[0] + sight[0] * range, eye[1] + sight[1] * range, eye[2] + sight[2] * range};
    float dir[3] = {target[0] - muzzle[0], target[1] - muzzle[1], target[2] - muzzle[2]};
    const float length = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (length < 1e-3f || muzzleVelocity <= 0)
    {
        out[0] = sight[0], out[1] = sight[1], out[2] = sight[2];
        return;
    }
    const float line[3] = {dir[0] / length, dir[1] / length, dir[2] / length};
    for (float& d : dir)
    {
        d /= length;
    }
    // fly the round, then aim off by where it passed the target, a few times
    for (int pass = 0; pass < 4; pass++)
    {
        float p[3] = {muzzle[0], muzzle[1], muzzle[2]};
        float v[3] = {dir[0] * muzzleVelocity, dir[1] * muzzleVelocity, dir[2] * muzzleVelocity};
        constexpr float dt = 0.002f;
        for (int step = 0; step < 20000; step++)
        {
            const float along = (p[0] - muzzle[0]) * line[0] + (p[1] - muzzle[1]) * line[1] + (p[2] - muzzle[2]) * line[2];
            if (along >= length)
            {
                break;
            }
            const float speed = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            for (int k = 0; k < 3; k++)
            {
                float a = v[k] * speed * airFriction;
                if (k == 1)
                {
                    a -= coefGravity * G;
                }
                p[k] += v[k] * dt;
                v[k] += a * dt;
            }
        }
        float aim[3];
        for (int k = 0; k < 3; k++)
        {
            aim[k] = dir[k] * length + (target[k] - p[k]);
        }
        const float n = std::sqrt(aim[0] * aim[0] + aim[1] * aim[1] + aim[2] * aim[2]);
        for (int k = 0; k < 3; k++)
        {
            dir[k] = aim[k] / n;
        }
    }
    out[0] = dir[0], out[1] = dir[1], out[2] = dir[2];
}

float LeadDirection(const float muzzle[3], const float target[3], const float targetVelocity[3],
                    const float shooterVelocity[3], float muzzleVelocity, float airFriction, float coefGravity,
                    float out[3])
{
    constexpr float G = 9.81f;
    // where the round is aimed (from the muzzle), and its time of flight
    float aim[3] = {target[0] - muzzle[0], target[1] - muzzle[1], target[2] - muzzle[2]};
    const float length = std::sqrt(aim[0] * aim[0] + aim[1] * aim[1] + aim[2] * aim[2]);
    if (length < 1e-3f || muzzleVelocity <= 0)
    {
        out[0] = 0, out[1] = 0, out[2] = 1;
        if (length >= 1e-3f)
        {
            out[0] = aim[0] / length, out[1] = aim[1] / length, out[2] = aim[2] / length;
        }
        return 0;
    }
    float time = length / muzzleVelocity;
    // fly the round, then aim off by where it passed the target (where the
    // target will be by then), a few times
    for (int pass = 0; pass < 5; pass++)
    {
        const float meet[3] = {target[0] + targetVelocity[0] * time - muzzle[0],
                               target[1] + targetVelocity[1] * time - muzzle[1],
                               target[2] + targetVelocity[2] * time - muzzle[2]};
        const float meetLength = std::sqrt(meet[0] * meet[0] + meet[1] * meet[1] + meet[2] * meet[2]);
        if (meetLength < 1e-3f)
        {
            break;
        }
        const float line[3] = {meet[0] / meetLength, meet[1] / meetLength, meet[2] / meetLength};
        const float n = std::sqrt(aim[0] * aim[0] + aim[1] * aim[1] + aim[2] * aim[2]);
        float p[3] = {0, 0, 0};
        float v[3];
        for (int k = 0; k < 3; k++)
        {
            v[k] = shooterVelocity[k] + aim[k] / n * muzzleVelocity;
        }
        constexpr float dt = 0.005f;
        float t = 0, along = 0;
        bool reached = false;
        for (int step = 0; step < 2000; step++)
        {
            const float speed = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            const float next[3] = {p[0] + v[0] * dt, p[1] + v[1] * dt, p[2] + v[2] * dt};
            const float nextAlong = next[0] * line[0] + next[1] * line[1] + next[2] * line[2];
            if (nextAlong >= meetLength)
            {
                // (the last step cut where it reaches the target's distance)
                const float f = nextAlong > along ? (meetLength - along) / (nextAlong - along) : 0;
                for (int k = 0; k < 3; k++)
                {
                    p[k] += v[k] * dt * f;
                }
                t += dt * f;
                reached = true;
                break;
            }
            for (int k = 0; k < 3; k++)
            {
                float a = v[k] * speed * airFriction;
                if (k == 1)
                {
                    a -= coefGravity * G;
                }
                p[k] = next[k];
                v[k] += a * dt;
            }
            t += dt;
            along = nextAlong;
        }
        if (!reached)
        {
            break; // (out of its reach: aimed as it was)
        }
        for (int k = 0; k < 3; k++)
        {
            aim[k] += meet[k] - p[k];
        }
        time = t;
    }
    const float n = std::sqrt(aim[0] * aim[0] + aim[1] * aim[1] + aim[2] * aim[2]);
    out[0] = aim[0] / n, out[1] = aim[1] / n, out[2] = aim[2] / n;
    return time;
}
} // namespace Poseidon::WeaponHandling
