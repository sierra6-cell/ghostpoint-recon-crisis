
#include <map>
#include <string>
#include <Poseidon/Core/Config/EngineConfig.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Downwash.hpp>
#include <Poseidon/Graphics/Rendering/Effects/HeatHaze.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Poseidon/Graphics/Rendering/Effects/StandingSheet.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/AI/VehicleAI.hpp>
#include <Poseidon/AI/AI.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/World/Season.hpp>
#include <Random/randomGen.hpp>
#include <Poseidon/World/Entities/Weapons/Weapons.hpp>
#include <Poseidon/Network/Network.hpp>
#include <Poseidon/Game/Commands/GameStateExt.hpp>
#include <cmath>
#include <Poseidon/Foundation/Common/FltOpts.hpp>
#include <Poseidon/Foundation/Containers/BoolArray.hpp>
#include <Poseidon/Foundation/Containers/StreamArray.hpp>
#include <Poseidon/Foundation/Math/MathDefs.hpp>
#include <Poseidon/Foundation/Math/MathOpt.hpp>

using namespace Poseidon;
namespace Poseidon
{
// How much slower smoke and dust sources run with this many particles about.
static float ParticleCrowding()
{
    return GWorld ? 1.0f + 3.0f * float(GWorld->NCloudlets()) / EffectTuning::MaxCloudlets : 1.0f;
}

using Poseidon::Foundation::Time;

#define DEBUG_NAME(x) (x) ? (const char*)(x)->GetDebugName() : "<null>"

DEFINE_FAST_ALLOCATOR(Smoke)

static VehicleNonAIType* SmokeType()
{
    static Ref<VehicleNonAIType> type;
    if (type)
    {
        return type;
    }
    type = VehicleTypes.New("smoke");
    return type;
}

Smoke::Smoke(LODShapeWithShadow* shape, VehicleNonAIType* type, float duration, float loopedDuration)
    : Vehicle(shape, type, -1), _animation(0), _animationSpeed(1 / duration), _invisible(false), _firstLoop(true),
      _timeToLive(loopedDuration ? loopedDuration : 0), _alpha(1.0), _fadeValue(0), _fadeIn(0), _fadeInTime(0),
      _fadeInInv(1000), _fadeOut(0), _fadeOutTime(0), _fadeOutInv(1000), _born(Glob.time.toFloat()), _life0(loopedDuration ? loopedDuration : 0)
{
    Object::_type = TypeTempVehicle;
    _constantColor = PackedColorRGB(_constantColor, 0);
    SetSimulationPrecision(1.0 / 5);
}

Color GroundDustColor(Vector3Par pos)
{
    const Color earth(0.51f, 0.46f, 0.33f);
    Texture* texture = nullptr;
    if (GLandscape)
    {
        GLandscape->RoadSurfaceY(pos.X(), pos.Z(), nullptr, nullptr, &texture);
    }
    if (!texture)
    {
        return earth;
    }
    const Color ground = texture->GetColor();
    if (std::getenv("GPDBG_DUST"))
    {
        static int logged = 0;
        if (logged++ < 5)
        {
            LOG_INFO(Graphics, "GPDBG dust ground {:.2f} {:.2f} {:.2f} at {:.0f} {:.0f}", ground.R(), ground.G(), ground.B(), pos.X(), pos.Z());
        }
    }
    const float lum = std::clamp(ground.R() * 0.3f + ground.G() * 0.59f + ground.B() * 0.11f, 0.15f, 0.9f);
    // (dust is lighter than what it rose from, grass or not: dry earth's, a
    // third of its hue the ground's own; a little lighter over bright
    // ground, sand, than over dark)
    const float k = 0.45f / lum, bright = 1.05f + 0.5f * (lum - 0.3f);
    auto mix = [&](float g, float e) { return std::clamp((0.3f * g * k + 0.7f * e) * bright, 0.0f, 1.0f); };
    return Color(mix(ground.R(), earth.R()), mix(ground.G(), earth.G()), mix(ground.B(), earth.B()));
}

// One burst of it: the explosion's sheet once through at `pos` (its foot), `size` m
// across, over `seconds`.
static bool BurstAt(Vector3Par pos, float size, float seconds)
{
    LODShapeWithShadow* sheet = GRParticleShape("cloudletExpl");
    if (!sheet || !GLOB_WORLD)
    {
        return false;
    }
    static Ref<CloudletTTable> white;
    if (!white)
    {
        white = new CloudletTTable();
        white->Add(10000, HWhite);
    }
    Cloudlet* burst = new Cloudlet(sheet, 1.0f, 0.5f);
    burst->SetStill();
    burst->SetFades(0.03f, 0.35f * seconds);
    burst->SetTimeToLive(0.65f * seconds);
    burst->SetGrowUp(0.15f, size); // (the sheet's own blast swells, from its frame's foot)
    burst->SetGrowFrom(0.8f);
    burst->SetAlpha(1.0f);
    burst->SetSpeed(VZero);
    burst->SetClimbRate(0, 0, 0);
    burst->SetColor(Color(1, 1, 1, 0));
    burst->SetTemperature(1700, -900 / seconds, white); // (a thermal sight's: hot, cooling)
    burst->SetPosition(pos + VUp * (0.43f * size));
    GLOB_WORLD->AddCloudlet(burst);
    return true;
}

// A puff put at `pos` to stay there, its sheet played once over `seconds`, then
// `lingering` as it fades; none if the mod has no such sheet.
static Cloudlet* StandingPuff(const char* key, Vector3Par pos, float size, float seconds, float lingering)
{
    LODShapeWithShadow* sheet = GRParticleShape(key);
    if (!sheet || !GLOB_WORLD)
    {
        return nullptr;
    }
    static auto& white = *new Ref<CloudletTTable>(); // (never freed, as the shapes)
    if (!white)
    {
        white = new CloudletTTable();
        white->Add(10000, HWhite);
    }
    Cloudlet* puff = new Cloudlet(sheet, 1.0f, 0.5f);
    puff->SetStill();
    puff->SetFades(0.02f, lingering);
    puff->SetTimeToLive(seconds);
    puff->SetFlipbookRate((0.02f + seconds + lingering) / (seconds + 0.5f * lingering));
    puff->SetGrowUp(seconds + lingering, size);
    puff->SetGrowFrom(0.85f);
    puff->SetAlpha(1.0f);
    puff->SetSpeed(VZero);
    puff->SetClimbRate(0, 0, 0);
    puff->SetColor(Color(1, 1, 1, 0));
    puff->SetTemperature(300, 0, white);
    puff->SetPosition(pos);
    return puff;
}

// Sparks flung up and out in a fan, falling in arcs.
static void SparkFan(Vector3Par pos, int count, float speed)
{
    static CloudletSource* sparks = nullptr; // (never freed, as Shots' SparkBurst)
    if (!sparks)
    {
        sparks = new CloudletSource();
        sparks->Load(Pars >> "CfgCloudlets" >> "Explosion");
        EffectTuning::SetupSparks(*sparks);
    }
    for (int i = 0; i < count; i++)
    {
        const float azimuth = GRandGen.RandomValue() * 2 * H_PI, tilt = 1.45f * std::sqrt(GRandGen.RandomValue());
        const Vector3 dir(std::sin(tilt) * std::cos(azimuth), std::cos(tilt), std::sin(tilt) * std::sin(azimuth));
        sparks->SetSize(EffectTuning::FanSparkSize * (0.5f + GRandGen.RandomValue()));
        sparks->SetTimes(0.35f + 0.9f * GRandGen.RandomValue(), 0.2f);
        GLOB_WORLD->AddCloudlet(sparks->Drop(pos, dir * (speed * (0.3f + 0.9f * GRandGen.RandomValue()))));
    }
}

// The dust driven out along the ground by a burst there (CfgGRParticles blastDust), `wide`
// m across, behind it, so seen to either side.
static void BlastDust(Vector3Par pos, float wide, float seconds)
{
    Vector3 away = VZero;
    if (GLOB_SCENE && GLOB_SCENE->GetCamera())
    {
        away = pos - GLOB_SCENE->GetCamera()->Position();
        away = away.SquareSize() > 1 ? away.Normalized() * 0.6f : VZero;
    }
    if (Cloudlet* dust = StandingPuff("blastDust", pos + VUp * (0.42f * wide) + away, wide, 1.6f * seconds, 2.4f * seconds))
    {
        const float snow = Season().snow;
        Color tint = snow > 0.3f ? Color(0.92f, 0.94f, 0.97f) : GroundDustColor(pos);
        tint.SetA(0);
        dust->SetColor(tint);
        dust->SetAlpha(EffectTuning::BlastDustThick);
        GLOB_WORLD->AddCloudlet(dust);
    }
}

// A plain puff of smoke, put exactly (never thinned), that swells from `from` of its
// size and thins away, its own speed dying (`drag` of it a second) into a little of the wind.
static void SmokePuff(Vector3Par pos, Vector3Par speed, float size, float from, ColorVal color, float alpha, float in,
                      float lives, float out, float drift, float drag = 0.5f)
{
    static auto& white = *new Ref<CloudletTTable>();
    if (!white)
    {
        white = new CloudletTTable();
        white->Add(10000, HWhite);
    }
    Cloudlet* puff = new Cloudlet(GLOB_SCENE->Preloaded(CloudletBasic), 1.0f, 0.5f);
    const Vector3 wind = GLandscape ? GLandscape->GetWind() * drift : VZero;
    puff->SetExact(true);
    puff->SetFades(in, out);
    puff->SetTimeToLive(lives);
    puff->SetGrowUp(in + lives + out, size);
    puff->SetGrowFrom(from);
    puff->SetAlpha(alpha);
    puff->SetSpeed(speed);
    puff->SetClimbRate(0, 0, 10);
    puff->SetDrag(drag, wind.X(), wind.Z());
    puff->SetColor(Color(color.R(), color.G(), color.B(), 0));
    puff->SetTemperature(300, 0, white);
    puff->SetPosition(pos);
    GLOB_WORLD->AddCloudlet(puff);
}

static Color Grey(float shade)
{
    return Color(shade, shade * 0.98f, shade * 0.96f);
}

// Dust and smoke driven out along the ground from a vehicle that blew up, all round, and
// hiding it: fast at first, slowing within a second or two, and settling as the rising
// column takes over (CloudClears). `size` m across the blast.
static void RollingCloud(Vector3Par pos, float size, bool onGround)
{
    using namespace EffectTuning;
    const auto random = [](float from, float to) { return from + (to - from) * GRandGen.RandomValue(); };
    const float snow = Season().snow;
    const Color ground = snow > 0.3f ? Color(0.86f, 0.88f, 0.91f) : GroundDustColor(pos);
    const auto dusty = [&](float share, float shade)
    {
        const float s = 1 - share;
        return Color(ground.R() * share + shade * s, ground.G() * share + shade * s, ground.B() * share + shade * s);
    };
    // over the wreck itself, darker
    float angle = GRandGen.RandomValue() * 2 * H_PI;
    for (int i = 0; i < CloudOver; i++, angle += 2.4f)
    {
        const Vector3 dir(std::cos(angle), 0, std::sin(angle));
        const float wide = size * random(0.3f, 0.38f);
        SmokePuff(pos + dir * (i == 0 ? 0.0f : random(1.0f, 2.8f)) + VUp * (0.26f * wide), dir * random(0.5f, 1.5f), wide, 0.45f,
                  onGround ? dusty(0.35f, 0.1f) : Grey(0.1f), CloudThick, 0.15f, random(1.4f, 2.0f), CloudSettles, 0.15f);
    }
    if (!onGround)
    {
        return;
    }
    // and out from it, two rolls of it, the second slower
    for (int roll = 0; roll < 2; roll++)
    {
        const int puffs = roll == 0 ? CloudRound : CloudRound * 2 / 3;
        angle = GRandGen.RandomValue() * 2 * H_PI;
        for (int i = 0; i < puffs; i++, angle += 2 * H_PI / puffs)
        {
            const float a = angle + random(-0.2f, 0.2f);
            const Vector3 dir(std::cos(a), 0, std::sin(a));
            const float wide = size * random(0.24f, 0.34f);
            const float speed = size * CloudSpeed * CloudDrag * random(0.8f, 1.2f) * (roll == 0 ? 1.0f : 0.5f);
            SmokePuff(pos + dir * 1.5f + VUp * (0.2f * wide), dir * speed, wide, 0.3f, dusty(random(0.55f, 0.8f), 0.14f),
                      CloudThick * (roll == 0 ? 0.8f : 1.0f), 0.1f, random(0.7f, 1.3f), CloudSettles * random(0.7f, 1.0f), 0.25f,
                      CloudDrag);
        }
    }
}

bool AnchoredBlast(Vector3Par pos, float size, float seconds, bool dust)
{
    seconds *= 0.95f + 0.1f * GRandGen.RandomValue();
    if (!BurstAt(pos, size, seconds))
    {
        return false;
    }
    // (two smaller ones into it, for no two blasts to look the same)
    float angle = GRandGen.RandomValue() * 2 * H_PI;
    for (int i = 0; i < 2; i++, angle += 2.2f + GRandGen.RandomValue() * 1.8f)
    {
        const float small = size * (0.45f + 0.2f * GRandGen.RandomValue());
        const Vector3 off(std::cos(angle) * 0.26f * size, 0.02f * size * GRandGen.RandomValue(), std::sin(angle) * 0.26f * size);
        BurstAt(pos + off, small, seconds * (0.7f + 0.25f * GRandGen.RandomValue()));
    }
    if (dust)
    {
        BlastDust(pos, EffectTuning::BlastDustWide * size, seconds);
    }
    SparkFan(pos + VUp * 0.5f, toInt(EffectTuning::FanSparks * std::min(size / 12.0f, 1.8f)), 7 + 0.9f * size);
    return true;
}

// What a destroyed vehicle had aboard to go off: 0 nothing (a horn's is no ammunition), 1
// small arms' only, 2 shells, rockets or missiles.
static int AmmunitionAboard(const Object* object)
{
    const EntityAI* vehicle = dyn_cast<const EntityAI>(object);
    int most = 0;
    for (int i = 0; vehicle && i < vehicle->NMagazines(); i++)
    {
        const Magazine* magazine = vehicle->GetMagazine(i);
        const MagazineType* type = magazine ? magazine->_type.GetRef() : nullptr;
        if (type && type->_maxAmmo > 0 && type->_modes.Size() > 0 && type->_modes[0] && type->_modes[0]->_ammo)
        {
            most = std::max(most, EffectTuning::PopsOf(type->_modes[0]->_ammo->hit, type->_modes[0]->_ammo->indirectHit));
        }
    }
    return most;
}

// (a shell's burst big enough: above a grenade's and an autocannon round's)
bool BigBlast(float exSize)
{
    static const float big = std::getenv("GP_EXPL_BIG") ? static_cast<float>(std::atof(std::getenv("GP_EXPL_BIG"))) : 0.8f;
    if (std::getenv("GPDBG_EXPL"))
    {
        LOG_INFO(Graphics, "GPDBG expl blast size {:.2f}", exSize);
    }
    return exSize >= big;
}

bool KeepPuff(Entity* object)
{
    Cloudlet* puff = dynamic_cast<Cloudlet*>(object);
    if (puff && puff->Exact())
    {
        return true; // (put exactly: kept as it is)
    }
    if (!puff || !GLOB_SCENE || !Pars.FindEntry("CfgGRParticles"))
    {
        return true;
    }
    // (a share kept, evenly: so many a second of each kind, each so much larger)
    struct Thin
    {
        float keep, grow, due;
    };
    // (Yev 12-08: fewer and larger still, the flipbooks shown at a size their
    // animation reads at; kept share x size squared as before, the same cover)
    static Thin smoke{0.3f, 1.85f, 0}, flame{0.25f, 2.0f, 0}, fireball{0.2f, 1.8f, 0};
    const LODShapeWithShadow* shape = puff->GetShape();
    Thin* thin = shape == GLOB_SCENE->Preloaded(CloudletBasic)   ? &smoke
                 : shape == GLOB_SCENE->Preloaded(CloudletFire)  ? &flame
                 : shape == GRParticleShape("cloudletFired")      ? &fireball
                                                                  : nullptr;
    if (!thin)
    {
        return true;
    }
    thin->due += thin->keep;
    if (thin->due < 1)
    {
        return false;
    }
    thin->due -= 1;
    // a flame stands where it burns (a wreck's, a deck's, burning ground's, a
    // burning vehicle's): no speed of its own, no climbing, no wander; only
    // the smoke above it rises and drifts
    if (thin == &flame)
    {
        puff->SetSpeed(VZero);
        puff->SetClimbRate(0, 0, 0);
        puff->SetSideSpeed(0, 0, 0, 0);
    }
    puff->ScaleSize(thin->grow);
    // an explosion: a moment's flash where it goes off (a big one's fire and smoke
    // are AnchoredBlast's, a small one's its own smoke lingering after)
    if (thin == &fireball)
    {
        if (std::getenv("GPDBG_EXPL"))
        {
            LOG_INFO(Graphics, "GPDBG expl puff size {:.2f}", puff->Size());
        }
        puff->SetFades(0.02f, 0.3f);
        puff->SetTimeToLive(0.12f);
        puff->SetSpeed(VZero);
        puff->SetClimbRate(0, 0, 0);
        puff->SetSideSpeed(0, 0, 0, 0);
    }
    return true;
}

LODShapeWithShadow* GRParticleShape(const char* key)
{
    // (never freed: a shape must not outlive the renderer at exit)
    static auto& loaded = *new std::map<std::string, Ref<LODShapeWithShadow>>();
    if (const auto it = loaded.find(key); it != loaded.end())
    {
        return it->second;
    }
    Ref<LODShapeWithShadow> shape;
    if (const ParamEntry* mod = Pars.FindEntry("CfgGRParticles"))
    {
        if (const ParamEntry* model = mod->FindEntry(key))
        {
            RStringB name = *model;
            shape = Shapes.New(name, false, false);
            if (shape && shape->NLevels() > 0)
            {
                shape->OrSpecial(ClampU | ClampV | NoZWrite | IsAlpha | IsAlphaFog | NoShadow | IsColored);
            }
            else
            {
                shape = nullptr;
            }
        }
    }
    loaded.emplace(key, shape);
    return shape;
}

LODShapeWithShadow* GRCraterShape(int pick)
{
    static int count = -1;
    const auto shape = [](int i) { return GRParticleShape(("crater" + std::to_string(i + 1)).c_str()); };
    if (count < 0)
    {
        for (count = 0; count < 16 && shape(count); count++)
        {
            shape(count)->OrSpecial(OnSurface);
        }
    }
    return count > 0 ? shape(std::abs(pick) % count) : nullptr;
}

// (its whole life: faded in, lived, faded out; a looped one by its loop)
float Smoke::FlipbookPhase() const
{
    if (_loopHeld)
    {
        return _loopOffset;
    }
    if (_loopPeriod > 0)
    {
        const float turns = Glob.time.toFloat() / _loopPeriod + _loopOffset;
        return turns - std::floor(turns);
    }
    const float life = _fadeIn + _life0 + _fadeOut;
    if (life <= 0.01f)
    {
        return _animation;
    }
    return std::clamp((Glob.time.toFloat() - _born) / life * _flipRate, 0.0f, 1.0f);
}

Smoke::~Smoke() = default;

SmokeSource::SmokeSource(LODShapeWithShadow* shape, float density, float size)
    : CloudletSource(shape, 0.3 / density), _density(density), _size(size), _sourceSize(size), _inOutDensity(1),
      _timeToLive(30), _color(HWhite), _in(1), _inTime(0), _inInv(1), _out(1), _outTime(1), _outInv(1),
      _speed(Vector3(0, 1.5 + size * 2, 0))
{
    CloudletSource::SetSize(size);
}

const float MinGeneralize = 1.0;

} // namespace Poseidon
bool EnableVisualEffects(const Poseidon::Foundation::Vector3P& effPos, SimulationImportance prec);
bool GetPos(Poseidon::Foundation::Vector3P&, const class GameValue&);
namespace Poseidon
{

SmokeSource::~SmokeSource()
{
    if (_column)
    {
        _column->FadeNow(4.0f);
    }
}

bool SmokeSource::Simulate(Vector3Par pos, Vector3Par speed, float deltaT, SimulationImportance prec)
{
    if (_inTime > 0)
    {
        _inTime -= deltaT;
        _inOutDensity = 1 - _inTime * _inInv;
    }
    else if (_timeToLive > 0)
    {
        _timeToLive -= deltaT;
        _inOutDensity = 1;
    }
    else if (_outTime > 0)
    {
        _outTime -= deltaT;
        _inOutDensity = _outTime * _outInv;
    }
    else
    {
        return true;
    }
    if (_standing > 0 && EnableVisualEffects(pos, prec))
    {
        // one column for as long as it smokes
        using namespace EffectTuning;
        _standingNext -= deltaT;
        if (_column && _column->RefCounter() <= 1)
        {
            _column = nullptr; // (the world has let it go)
        }
        if (_standingNext <= 0 && !_column && GLOB_WORLD)
        {
            // (a sheet of tall frames, twice as high as wide; else of square ones)
            const bool slim = GRParticleShape("smokeColumnTall") != nullptr;
            const float wide = slim ? 0.5f * _standing : _standing;
            _column = StandingPuff(slim ? "smokeColumnTall" : "smokeColumn", pos, wide, std::max(_timeToLive, 0.1f),
                                   std::max(_outTime, 1.0f));
            if (_column)
            {
                _column->SetFadeIn(std::max(ColumnIn, _inTime)); // (as thick as the smoke gets, not as it is yet)
                _column->SetFlipbookLoop(ColumnLoop, GRandGen.RandomValue());
                _column->SetGrowUp(ColumnGrow, wide); // (rising from the wreck to its height)
                _column->SetGrowFrom(0.3f);
                _column->SetStanding(pos - VUp * 0.5f, _standing, 1.0f);
                _column->SetCarriedOn();
                _column->SetColor(Color(_cloudletColor.R(), _cloudletColor.G(), _cloudletColor.B(), 0));
                _column->SetAlpha(_timeToLive > 0 ? 1.0f : _inOutDensity);
                _column->SetSimulationPrecision(0.02f);
                GLOB_WORLD->AddCloudlet(_column);
            }
        }
    }
    else if (EnableVisualEffects(pos, prec))
    {
        _nextTime -= deltaT;
        while (_nextTime <= 0)
        {
            const Camera& camera = *GLOB_SCENE->GetCamera();
            float dist = camera.Position().Distance(pos);
            float invZoom = camera.Left();

            _generalize = dist * invZoom * GScene->GetSmokeGeneralization();

            saturate(_generalize, MinGeneralize, 3);
            _nextTime += _interval * _generalize * _generalize * ParticleCrowding();
            float size05 = 0.5 * _sourceSize;
            Vector3Val windSpeed = GLandscape->GetWind() * _wind;
            if (_fixedSpots > 0)
            {
                // (fires that stay where they burn: each place fed a flame,
                // only a little jitter, Yev 12-19; fed as often far off too,
                // or its flames stop overlapping and it flickers out)
                _nextTime = std::min(_nextTime, _interval * 1.2f);
                // (one batch a step, each flame living past the step, so a
                // wreck simulated only now and then keeps burning instead of
                // its batch going out all at once: the popping, Yev 12-19)
                const float keepDuration = GetDuration();
                CloudletSource::SetTimes(std::max(keepDuration, deltaT * 1.6f), GetAnimPeriod());
                if (_spotOffsets.empty())
                {
                    for (int k = 0; k < _fixedSpots; k++)
                    {
                        const float reach = k == 0 ? 0.25f : 0.65f;
                        _spotOffsets.push_back(Vector3((GRandGen.RandomValue() * 2 - 1) * reach * _sourceSize * _across,
                                                       GRandGen.RandomValue() * 0.25f * _sourceSize,
                                                       (GRandGen.RandomValue() * 2 - 1) * reach * _sourceSize * _across));
                        _spotScales.push_back(k == 0 ? 1.0f : 0.55f + 0.35f * GRandGen.RandomValue());
                    }
                }
                for (size_t k = 0; k < _spotOffsets.size(); k++)
                {
                    const Vector3 jitter((GRandGen.RandomValue() - 0.5f) * 0.25f, 0.0f,
                                         (GRandGen.RandomValue() - 0.5f) * 0.25f);
                    const Vector3 lick((GRandGen.RandomValue() - 0.5f) * 0.2f, _speed[1] + GRandGen.RandomValue() * 0.2f,
                                       (GRandGen.RandomValue() - 0.5f) * 0.2f);
                    CloudletSource::SetSize((GRandGen.RandomValue() * 0.4f + 2) * _size * 2 * _spotScales[k]);
                    CloudletSource::SetAlpha(_inOutDensity * _density * 0.7);
                    Cloudlet* flame = Drop(pos + _spotOffsets[k] + jitter, lick);
                    // (every one kept: thinned to one in four, one count shared
                    // by every fire, a spot could go without for a second and
                    // pop, Yev 12-19; the size the thinning would have given it)
                    flame->SetExact(true);
                    flame->SetSpeed(VZero);
                    flame->SetClimbRate(0, 0, 0);
                    flame->SetSideSpeed(0, 0, 0, 0);
                    flame->ScaleSize(2.0f);
                    GLOB_WORLD->AddCloudlet(flame);
                }
                CloudletSource::SetTimes(keepDuration, GetAnimPeriod());
                _nextTime = std::max(_nextTime, _interval * 0.5f);
                break;
            }
            Vector3 speed((GRandGen.RandomValue() * (1 + _sourceSize) - (0.5 + size05)) * _spread * _across + _speed[0],
                          (GRandGen.RandomValue() - 0.5) * _spread + _speed[1],
                          (GRandGen.RandomValue() * (1 + _sourceSize) - (0.5 + size05)) * _spread * _across + _speed[2]);
            Vector3 offset((GRandGen.RandomValue() * 2 - 1) * _sourceSize * _across,
                           (GRandGen.RandomValue() * 2 - 1) * _sourceSize,
                           (GRandGen.RandomValue() * 2 - 1) * _sourceSize * _across);
            CloudletSource::SetSize((GRandGen.RandomValue() + 2) * _size * 2);
            CloudletSource::SetAlpha(_inOutDensity * _density * 0.7);
            //  simulate cloudlet source
            Cloudlet* cloudlet = Drop(pos + offset, speed);
            cloudlet->SetSpeed(speed + windSpeed);
            if (_drag > 0)
            {
                cloudlet->SetDrag(_drag, windSpeed[0], windSpeed[2]);
            }
            GLOB_WORLD->AddCloudlet(cloudlet);
        }
    }
    return false;
}

LSError Smoke::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    PARAM_CHECK(ar.Serialize("animation", _animation, 1))
    PARAM_CHECK(ar.Serialize("animationSpeed", _animationSpeed, 1))
    PARAM_CHECK(ar.Serialize("timeToLive", _timeToLive, 1))
    PARAM_CHECK(ar.Serialize("firstLoop", _firstLoop, 1))
    PARAM_CHECK(ar.Serialize("invisible", _invisible, 1))
    PARAM_CHECK(ar.Serialize("alpha", _alpha, 1))
    PARAM_CHECK(ar.Serialize("fadeValue", _fadeValue, 1))
    PARAM_CHECK(ar.Serialize("fadeIn", _fadeIn, 1))
    PARAM_CHECK(ar.Serialize("fadeInTime", _fadeInTime, 1))
    PARAM_CHECK(ar.Serialize("fadeOut", _fadeOut, 1))
    PARAM_CHECK(ar.Serialize("fadeOutTime", _fadeOutTime, 1))
    if (ar.IsLoading() && ar.GetPass() == ParamArchive::PassFirst)
    {
        _fadeInInv = 1.0f / _fadeIn;
        _fadeOutInv = 1.0f / _fadeOut;
    }
    return LSOK;
}

void SmokeSource::Load(const ParamEntry& cls)
{
    base::Load(cls);

    _density = cls >> "density";
    _size = cls >> "cloudletSize";
    _sourceSize = cls >> "size";
    _timeToLive = cls >> "timeToLive";
    float in = cls >> "in";
    SetIn(in);
    float out = cls >> "out";
    SetOut(out);
    _speed[1] = cls >> "initYSpeed";
}

LSError SmokeSource::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    PARAM_CHECK(ar.Serialize("color", _color, 1))
    PARAM_CHECK(ar.Serialize("speed", _speed, 1))
    PARAM_CHECK(ar.Serialize("density", _density, 1))
    PARAM_CHECK(ar.Serialize("size", _size, 1))
    PARAM_CHECK(ar.Serialize("sourceSize", _sourceSize, 1, 0))
    PARAM_CHECK(ar.Serialize("inOutDensity", _inOutDensity, 1, 1))
    PARAM_CHECK(ar.Serialize("timeToLive", _timeToLive, 1))
    PARAM_CHECK(ar.Serialize("in", _in, 1))
    PARAM_CHECK(ar.Serialize("inTime", _inTime, 1))
    PARAM_CHECK(ar.Serialize("out", _out, 1))
    PARAM_CHECK(ar.Serialize("outTime", _outTime, 1))
    if (ar.IsLoading() && ar.GetPass() == ParamArchive::PassFirst)
    {
        _inInv = 1.0f / _in;
        _outInv = 1.0f / _out;
    }

    return LSOK;
}

DEFINE_FAST_ALLOCATOR(SmokeSourceVehicle)
DEFINE_CASTING(SmokeSourceVehicle)

SmokeSourceVehicle::SmokeSourceVehicle(LODShapeWithShadow* shape, float density, float size, EntityAI* owner)
    : Vehicle(nullptr, VehicleTypes.New("SmokeSource"), -1), _darkFire(GLOB_SCENE->Preloaded(CloudletBasic), 0.05),
      _minExplosionFactor(0.5), _maxExplosionFactor(0.75), _exploded(false), _lightTime(0), _owner(owner),
      SmokeSource(shape, density, size)
{
    Object::_type = TypeTempVehicle;
    SetSimulationPrecision(_interval);
    _fire.Load(Pars >> "CfgCloudlets" >> "Explosion");
    _fire.SetSize(size);
    _darkFire.SetSize(size);
    _darkFire.SetColor(Color(0.15, 0.15, 0.10));
    // the ammunition cooking off: flames spewing upwards, sparks flying
    _cookOff.Load(Pars >> "CfgCloudlets" >> "Explosion");
    _cookOff.SetTimes(EffectTuning::CookOffDuration, _cookOff.GetAnimPeriod());
    _cookOff.SetFades(0.05f, 0.01f, EffectTuning::CookOffFadeOut);
    _cookOff.SetTemperatures(EffectTuning::FireInitT, EffectTuning::FireDeltaT);
    _cookOff.SetColor(EffectTuning::FireTint);
    _cookOff.SetClimbRate(-3.0f, -5.0f, 25.0f);
    _cookOff.SetFlipbookRate(EffectTuning::ExplosionFlip);
    _sparks.Load(Pars >> "CfgCloudlets" >> "Explosion");
    EffectTuning::SetupSparks(_sparks);
    // then flames at the smoke's foot
    _embers.SetShape(GLOB_SCENE->Preloaded(CloudletFire));
    _embers.ResetTemperatureTable();
    _embers.SetColor(EffectTuning::EmberColor);
    _embers.SetDensity(EffectTuning::EmberAlpha / 0.7f);
    _embers.SetInterval(EffectTuning::EmberInterval);
    _embers.SetTimes(0.5f, 0.5f);
    _embers.SetFades(0.2f, 0.05f, 0.4f);
    _embers.SetClimbRate(0.0f, 0.0f, 0.0f); // (standing where they burn, not drifting up)
    // (in one to three places that stay put, not flaring up anywhere over the
    // wreck and going out again, Yev 12-19)
    _embers.SetFixedSpots(2 + (GRandGen.RandomValue() < 0.5f ? 1 : 0)); // (several fires on the wreck, Yev 12-19)
}

void SmokeSourceVehicle::Sound(bool inside, float deltaT) {}

void SmokeSourceVehicle::UnloadSound() {}

#pragma warning(disable : 4723)

void SmokeSourceVehicle::Explode(Time time)
{
    if (_explosionTime > time + 30)
    {
        _explosionTime = time;
    }
    SimulateExplosion();
}

bool SmokeSourceVehicle::ExplosionFinished() const
{
    if (!_exploded)
    {
        return false;
    }
    if (_fire.Active() || _darkFire.Active())
    {
        return false;
    }
    return true;
}

LSError SmokeSourceVehicle::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    PARAM_CHECK(SmokeSource::Serialize(ar))
    PARAM_CHECK(ar.Serialize("_lightTime", _lightTime, 1))
    PARAM_CHECK(ar.SerializeRef("_owner", _owner, 1))
    PARAM_CHECK(ar.Serialize("_fire", _fire, 1))
    PARAM_CHECK(ar.Serialize("_darkFire", _darkFire, 1))
    PARAM_CHECK(ar.Serialize("_minExplosionFactor", _minExplosionFactor, 1, 0.5))
    PARAM_CHECK(ar.Serialize("_maxExplosionFactor", _maxExplosionFactor, 1, 0.75))
    PARAM_CHECK(ar.Serialize("_exploded", _exploded, 1))
    PARAM_CHECK(ar.Serialize("_explosionTime", _explosionTime, 1, TIME_MIN));

    return LSOK;
}


void SmokeSourceVehicle::SimulateExplosion()
{
    if (!_exploded && _explosionTime <= Glob.time)
    {
        _exploded = true;
        VehicleNonAIType* vType = VehicleTypes.New("FuelExplosion");
        AmmoType* aType = dynamic_cast<AmmoType*>(vType);
        if (!aType)
        {
            Fail("No explosion type");
            return;
        }
        AmmoType type = *aType;
        if (GetObject())
        {
            float gauss = GRandGen.RandomValue() + GRandGen.RandomValue();
            float randomFactor = gauss * (_maxExplosionFactor - _minExplosionFactor) + _minExplosionFactor;

            float hit = GetObject()->GetExplosives() * randomFactor;
            float indirectRatio = type.indirectHit / type.hit;
            type.hit = hit;
            type.indirectHit = indirectRatio * hit;
        }
        if (type.hit > 50)
        {
            // change fire and darkFire parameters based on type.hit value
            float fireSize = type.hit * 0.001;
            float fireTime = type.hit * 0.002;
            saturate(fireSize, 0.25, 1.25);
            saturate(fireTime, 0.25, 1.25);
            // a larger fireball, its puffs spread wider and fewer (irregular),
            // more transparent
            const float bigFire = fireSize * EffectTuning::VehicleFireSize;
            _fire.SetSize(bigFire, bigFire * EffectTuning::VehicleFireSpread);
            _darkFire.SetSize(bigFire, bigFire * EffectTuning::VehicleFireSpread);
            _fire.SetAlpha(EffectTuning::VehicleFireAlpha);
            _darkFire.SetAlpha(EffectTuning::VehicleFireAlpha);
            _fire.SetInterval(_fire.GetInterval() * EffectTuning::VehicleFireInterval);
            _darkFire.SetInterval(_darkFire.GetInterval() * EffectTuning::VehicleFireInterval);
            _fire.SetTemperatures(EffectTuning::FireInitT, EffectTuning::FireDeltaT);
            _fire.SetColor(EffectTuning::FireTint);
            _fire.SetTimes(EffectTuning::VehicleFireDuration, _fire.GetAnimPeriod());
            _fire.SetBurst(EffectTuning::VehicleFireBurst);
            _darkFire.SetBurst(EffectTuning::VehicleFireBurst);
            _fire.SetFlipbookRate(EffectTuning::ExplosionFlip);
            _darkFire.SetFlipbookRate(EffectTuning::ExplosionFlip);
            _darkFire.SetTimes(EffectTuning::VehicleFireDuration, _darkFire.GetAnimPeriod());
            _fire.Start(fireTime);
            // (its fire and smoke: one blast standing where it went off, on the ground
            // if that is right under it)
            Vector3 foot = Position() - VUp * 0.5f;
            const float ground = GLandscape->RoadSurfaceY(foot.X(), foot.Z());
            _blastOnGround = foot.Y() - ground < 4;
            if (_blastOnGround)
            {
                foot = Vector3(foot.X(), ground - 0.2f, foot.Z());
            }
            _blastSize = EffectTuning::VehicleBlastSize * (15 + 9 * fireSize);
            if (!AnchoredBlast(foot, _blastSize, EffectTuning::VehicleBlastTime, false))
            {
                _darkFire.Start(fireTime);
                _blastSize = 0;
            }
            _blastFoot = foot;
            _cloudDelay = _blastSize > 0 ? EffectTuning::CloudDelay : -1;
            // (its ammunition going off now and then as it burns)
            if (const int pops = AmmunitionAboard(GetObject()))
            {
                _popsLeft = toInt((pops > 1 ? EffectTuning::PopsHeavy : EffectTuning::PopsLight) *
                                  (0.7f + 0.6f * GRandGen.RandomValue()));
                _popsHeavy = pops > 1;
                _popNext = EffectTuning::PopsFrom + GRandGen.RandomValue();
            }
            SetSimulationPrecision(0.03f);
            // the vehicle blowing up: its shockwave spreading out, its halo with it
            // (HeatHaze: graphics' own, not BlastHalo; Yev 12-19)
            {
                const Vector3 at = Position() + VUp * 1.0f;
                const float p[3] = {at.X(), at.Y(), at.Z()};
                Poseidon::HeatHaze::AddShock(p, 14.0f + 16.0f * fireSize, 0.8f, Glob.time.toFloat());
            }
            // the ammunition cooking off as the fireball dies down
            _cookOffSize = bigFire;
            _cookOffDelay = EffectTuning::CookOffDelay;
            _cookOffTime = EffectTuning::CookOffTimeMin +
                           (EffectTuning::CookOffTimeMax - EffectTuning::CookOffTimeMin) * GRandGen.RandomValue();
            // then black smoke billowing out of the wreck for minutes, rising high
            float rndTime = GRandGen.RandomValue() * 0.4 + 0.8;
            SetSourceTimes(0, EffectTuning::VehicleSmokeLive * rndTime, EffectTuning::VehicleSmokeOut * rndTime);
            SetColor(EffectTuning::VehicleSmokeColor * (0.8f + 0.4f * GRandGen.RandomValue()));
            SetDensity(EffectTuning::VehicleSmokeDensity);
            // (from the wreck's own size, not the size its burning-out smoke
            // was tuned to: the two had multiplied, Yev 12-10)
            SmokeSource::SetSize(_sourceSize * EffectTuning::VehicleSmokeSize, _sourceSize);
            SetTimes(EffectTuning::VehicleSmokeCloudletTime, 3.0f);
            // (a column, Yev 12-08: born small and thin over the wreck, so it
            // stays in sight, swelling and darkening as it rises, drifting downwind)
            SetGrowFrom(EffectTuning::VehicleSmokeGrowFrom);
            SetFades(EffectTuning::VehicleSmokeGrowUp, EffectTuning::VehicleSmokeFadeIn,
                     EffectTuning::VehicleSmokeCloudletFade);
            SetColumn(EffectTuning::VehicleSmokeAcross, EffectTuning::VehicleSmokeWind);
            SetClimbRate(EffectTuning::VehicleSmokeLift, 0, EffectTuning::VehicleSmokeRise);
            // (fewer, larger, rising slowly; Yev 12-09)
            SetRise(EffectTuning::VehicleSmokeBirthRise, EffectTuning::VehicleSmokeSpread);
            SetDrag(EffectTuning::VehicleSmokeDrag);
            SetFlipbookRate(EffectTuning::VehicleSmokeFlip);
            SmokeSource::SetInterval(SmokeSource::GetInterval() * EffectTuning::VehicleSmokeInterval);
            if (GRParticleShape("smokeColumn"))
            {
                SetColor(EffectTuning::ColumnColor * (0.8f + 0.5f * GRandGen.RandomValue()));
                _standingNext = EffectTuning::CloudClears; // (as the blast's own cloud thins)
                SetStandingColumn(EffectTuning::ColumnHeight * (0.8f + 0.6f * fireSize) * (0.9f + 0.2f * GRandGen.RandomValue()));
            }
            // (much aboard: it burns out in one tall jet of fire)
            if (fireSize > EffectTuning::JetFrom)
            {
                _jetSize = EffectTuning::JetHeight * (0.7f + 0.4f * fireSize) * (0.8f + 0.4f * GRandGen.RandomValue());
            }
            // with flames still licking at its foot
            _burning = true;
            _embers.SetSize(EffectTuning::EmberSize * EffectTuning::WreckFireSize, 0.5f * _sourceSize);
            _embers.SetSourceTimes(0, EffectTuning::EmberLive * rndTime, EffectTuning::EmberOut);
            // sound of explosion
            const ParamEntry& par = Pars >> "CfgDestroy" >> "EngineHit";
            SoundPars soundPars;
            GetValue(soundPars, par >> "sound");
            float rndFreq = GRandGen.RandomValue() * 0.1 + 0.95;
            IWave* sound = GSoundScene->OpenAndPlayOnce(soundPars.name, Position(), VZero, soundPars.vol,
                                                        soundPars.freq * rndFreq);
            if (sound)
            {
                GSoundScene->SimulateSpeedOfSound(sound);
                GSoundScene->AddSound(sound);
            }
            PoseidonAssert(_owner);
            if (IsLocal())
            {
                GLOB_LAND->ExplosionDammage(_owner, nullptr, GetObject(), Position(), VUp, &type);
            }
        }
        else if (GetObject())
        {
            // (a wreck with little in it to blow up: a smaller shockwave all
            // the same, so every vehicle that blows has one, Yev 12-19)
            const Vector3 at = Position() + VUp * 1.0f;
            const float p[3] = {at.X(), at.Y(), at.Z()};
            Poseidon::HeatHaze::AddShock(p, 12.0f, 0.7f, Glob.time.toFloat(), 0.8f);
        }
    }
}

// Its ammunition going off in the fire, one round or a few at a time, each somewhere else on
// the wreck: a grenade's flash and bang, and burning pieces flung up out of it in arcs, each
// trailing smoke.
void SmokeSourceVehicle::SimulatePops(float deltaT, SimulationImportance prec)
{
    using namespace EffectTuning;
    if (_popsLeft > 0 && (_popNext -= deltaT) <= 0)
    {
        _popsLeft--;
        _popNext = PopInterval(GRandGen.RandomValue(), GRandGen.RandomValue());
        float off[3];
        PopOffset(GRandGen.RandomValue(), GRandGen.RandomValue(), GRandGen.RandomValue(), off);
        const Vector3 at = Position() + VUp * 0.6f + Vector3(off[0], off[1], off[2]);
        if (::EnableVisualEffects(Position(), prec))
        {
            // (the flash a hand grenade's or an M203 round's burst is, here only: seen, no harm)
            auto* flash = new Explosion(nullptr, nullptr, _popsHeavy ? PopFlashHeavy : PopFlashLight);
            flash->SetPosition(at);
            GLOB_WORLD->AddAnimal(flash);
            SparkFan(at, _popsHeavy ? 10 : 8, 9);
            const int pieces = 2 + toIntFloor(GRandGen.RandomValue() * (_popsHeavy ? 5 : 3));
            for (int i = 0; i < pieces && _flung.size() < 16; i++)
            {
                const float azimuth = GRandGen.RandomValue() * 2 * H_PI, tilt = 0.12f + 0.65f * GRandGen.RandomValue();
                const float speed = FlungSpeedMin + (FlungSpeedMax - FlungSpeedMin) * GRandGen.RandomValue();
                Flung piece;
                piece.speed = Vector3(std::sin(tilt) * std::cos(azimuth), std::cos(tilt), std::sin(tilt) * std::sin(azimuth)) * speed;
                piece.pos = at;
                piece.left = FlungTime * (0.7f + 0.6f * GRandGen.RandomValue());
                piece.whole = piece.left;
                // (the spark itself falls as `piece` does here)
                _sparks.SetSize(FlungSize * (0.8f + 0.5f * GRandGen.RandomValue()));
                _sparks.SetTimes(piece.left, 0.2f);
                _sparks.SetTemperatures(2600.0f, -900.0f / piece.left);
                Cloudlet* spark = _sparks.Drop(piece.pos, piece.speed);
                spark->SetSideSpeed(0, 0, 0, 0);
                GLOB_WORLD->AddCloudlet(spark);
                _flung.push_back(piece);
            }
            SetupSparks(_sparks);
        }
        const ParamEntry* grenade = (Pars >> "CfgAmmo").FindEntry("GrenadeHand");
        if (const ParamEntry* sound = grenade ? grenade->FindEntry("soundHit") : nullptr)
        {
            SoundPars pars;
            GetValue(pars, *sound);
            IWave* wave = GSoundScene->OpenAndPlayOnce(pars.name, at, VZero, pars.vol * (_popsHeavy ? 0.6f : 0.3f),
                                                       pars.freq * ((_popsHeavy ? 1.0f : 1.3f) + 0.35f * GRandGen.RandomValue()));
            if (wave)
            {
                GSoundScene->SimulateSpeedOfSound(wave);
                GSoundScene->AddSound(wave);
            }
        }
    }
    for (size_t i = 0; i < _flung.size();)
    {
        Flung& piece = _flung[i];
        piece.left -= deltaT;
        piece.speed[1] = std::max(piece.speed[1] - 9.8f * deltaT, -25.0f);
        piece.pos += piece.speed * deltaT;
        if (piece.left <= 0 || piece.pos.Y() < GLandscape->SurfaceY(piece.pos.X(), piece.pos.Z()))
        {
            _flung[i] = _flung.back();
            _flung.pop_back();
            continue;
        }
        if ((piece.puff -= deltaT) <= 0)
        {
            piece.puff = FlungPuffEvery;
            const float left = piece.left / piece.whole; // (thinner as it burns out)
            SmokePuff(piece.pos, piece.speed * 0.08f + VUp * 0.2f, FlungPuffSize * (0.8f + 0.5f * GRandGen.RandomValue()), 0.2f,
                      Grey(FlungPuffShade), 0.2f + 0.35f * left, 0.04f, 0.3f, 1.6f + 1.2f * GRandGen.RandomValue(), 0.4f);
        }
        i++;
    }
    if (_exploded && !_settled && _popsLeft <= 0 && _flung.empty() && _cookOffDelay <= 0 && _cookOffTime <= 0)
    {
        _settled = true;
        SetSimulationPrecision(0.15f);
    }
}

void SmokeSourceVehicle::Simulate(float deltaT, SimulationImportance prec)
{
    SimulateExplosion();
    bool canDelete = false;
    if (SmokeSource::Simulate(Position(), Speed(), deltaT, prec))
    {
        canDelete = true;
    }
    if (_cloudDelay > 0 && (_cloudDelay -= deltaT) <= 0 && ::EnableVisualEffects(Position(), prec))
    {
        RollingCloud(_blastFoot, _blastSize, _blastOnGround);
    }
    SimulatePops(deltaT, prec);
    if (_cookOffDelay > 0)
    {
        _cookOffDelay -= deltaT;
        if (_cookOffDelay <= 0 && _jetSize > 0)
        {
            const float lasts = EffectTuning::JetTime * (0.6f + 0.8f * GRandGen.RandomValue());
            if (Cloudlet* jet = StandingPuff("fireJet", Position(), _jetSize, lasts, 1.2f))
            {
                jet->SetFadeIn(0.25f);
                jet->SetGrowUp(0.35f, _jetSize);
                jet->SetGrowFrom(0.3f);
                jet->SetFlipbookLoop(EffectTuning::JetLoop, GRandGen.RandomValue());
                jet->SetStanding(Position() + VUp * 0.8f, _jetSize, 0.25f);
                Ref<CloudletTTable> plain = new CloudletTTable();
                plain->Add(10000, HWhite);
                jet->SetTemperature(1900, 0, plain);
                GLOB_WORLD->AddCloudlet(jet);
                _cookOffTime = std::max(_cookOffTime, lasts);
            }
            _jetSize = 0;
        }
    }
    else if (_cookOffTime > 0)
    {
        // the ammunition cooking off: flames spewing up in a wide cone, sparks
        // flying every way
        _cookOffTime -= deltaT;
        const bool visible = ::EnableVisualEffects(Position(), prec);
        auto upwards = [](float maxTilt)
        {
            const float azimuth = GRandGen.RandomValue() * 2 * H_PI;
            const float tilt = GRandGen.RandomValue() * maxTilt;
            return Vector3(sinf(tilt) * cosf(azimuth), cosf(tilt), sinf(tilt) * sinf(azimuth));
        };
        // (with the blast's own sheet, its fire hides them)
        const bool sheet = GRParticleShape("cloudletExpl") != nullptr;
        for (_cookOffNext -= deltaT; _cookOffNext <= 0; _cookOffNext += EffectTuning::CookOffInterval)
        {
            if (!visible || sheet)
            {
                continue;
            }
            const float speed = EffectTuning::CookOffSpeedMin +
                                (EffectTuning::CookOffSpeedMax - EffectTuning::CookOffSpeedMin) * GRandGen.RandomValue();
            _cookOff.SetSize(EffectTuning::CookOffSize * (0.6f + 0.8f * GRandGen.RandomValue()) *
                             floatMax(_cookOffSize * 0.4f, 1.0f));
            Cloudlet* flame = _cookOff.Drop(Position(), Speed() + upwards(0.6f) * speed);
            flame->SetSideSpeed(0, 0, 4, 4);
            GLOB_WORLD->AddCloudlet(flame);
        }
        for (_sparkNext -= deltaT; _sparkNext <= 0; _sparkNext += EffectTuning::SparkInterval)
        {
            if (!visible)
            {
                continue;
            }
            const float speed = EffectTuning::SparkSpeedMin +
                                (EffectTuning::SparkSpeedMax - EffectTuning::SparkSpeedMin) * GRandGen.RandomValue();
            Cloudlet* spark = _sparks.Drop(Position(), Speed() + upwards(1.4f) * speed);
            spark->SetSideSpeed(0, 0, 0.5f, 0.5f);
            GLOB_WORLD->AddCloudlet(spark);
        }
    }
    if (_burning && _embers.Simulate(Position(), Speed(), deltaT, prec))
    {
        _burning = false;
    }
    if (_fire.Active() || _darkFire.Active())
    {
        _fire.Simulate(Position(), Speed(), 0.8, deltaT);
        _darkFire.Simulate(Position(), Speed(), 0.8, deltaT);
    }
    else if (_exploded)
    {
        if (canDelete)
        {
            _delete = true;
        }
    }

    if ((_fire.Active() || _burning) && prec <= SimulateInvisibleNear && (ENGINE_CONFIG.lights & LIGHT_EXPLO))
    {
        if (!_light)
        {
            _light = new LightPoint(HBlack, HBlack);
            GLOB_SCENE->AddLight(_light);
            if (!_fire.Active())
            {
                _lightTime = 2.0f; // come upon still burning: no fireball
            }
        }
    }
    if (_light)
    {
        // the fireball's light, then flickering with the ammunition cooking
        // off, then the flames at the wreck's foot for as long as they burn
        _lightTime += deltaT * 1.0;
        const float blast = floatMax(1 - fabs(_lightTime - 1), 0);
        const bool cookingOff = _cookOffDelay <= 0 && _cookOffTime > 0;
        const float k = floatMin(EffectTuning::FireLightFlicker * deltaT, 1.0f);
        _lightFlicker += ((0.55f + 0.45f * GRandGen.RandomValue()) - _lightFlicker) * k;
        float level = blast * 1.3f, radius = EffectTuning::WreckBlastLightRadius;
        if (cookingOff && _lightFlicker > level)
        {
            level = _lightFlicker, radius = EffectTuning::CookOffLightRadius;
        }
        if (_burning && EffectTuning::WreckFireLightLevel * _lightFlicker > level)
        {
            level = EffectTuning::WreckFireLightLevel * _lightFlicker, radius = EffectTuning::WreckFireLightRadius;
        }
        const float* c = level > blast * 1.3f ? EffectTuning::FireLightColor : EffectTuning::FlashLightColor;
        const Color col(c[0], c[1], c[2]);
        _light->SetPosition(Position() + VUp * 1.0f);
        _light->SetDiffuse(col * level);
        _light->SetAmbient(col * (level * 0.2f));
        _light->SetBrightness(radius * (1.0f / 50)); // LightPoint: 50 m per unit
        _light->SetDayStrength(blast > 0 ? EffectTuning::BlastLightDay : EffectTuning::FireLightDay);
        if (_lightTime >= 2.0 && _cookOffTime <= 0 && !_burning)
        {
            _light.Free();
        }
    }
}

DEFINE_FAST_ALLOCATOR(SmokeSourceOnVehicle)

SmokeSourceOnVehicle::SmokeSourceOnVehicle(LODShapeWithShadow* shape, float density, float size, EntityAI* owner,
                                           Object* vehicle, Vector3Par position)
    : SmokeSourceVehicle(shape, density, size, owner), AttachedOnVehicle(vehicle, position, Vector3(0, 0, 1))
{
    _explosionTime = TIME_MAX;
}

void SmokeSourceOnVehicle::UpdatePosition()
{
    if (_vehicle != nullptr)
    {
        Matrix4 toWorld = _vehicle->WorldTransform();
        Matrix4 transf;
        transf.SetPosition(toWorld.FastTransform(_pos));
        transf.SetDirectionAndUp(toWorld.Rotate(_dir), toWorld.DirectionUp());
        Move(transf);
    }
}

LSError SmokeSourceOnVehicle::Serialize(ParamArchive& ar)
{
    // Note: PARAM_CHECK(AttachedOnVehicle::Serialize(ar))
    PARAM_CHECK(SmokeSourceVehicle::Serialize(ar))

    return LSOK;
}

DEFINE_FAST_ALLOCATOR(ObjectDestructed)

const float DestroyerTimeToLive = 2;

ObjectDestructed::ObjectDestructed(LODShapeWithShadow* shape)
    : Vehicle(shape, VehicleTypes.New("ObjectDestructed"), -1), _destroy(nullptr), _anim(0),
      _speed(1.0 / DestroyerTimeToLive), _dust(GLOB_SCENE->Preloaded(CloudletBasic), 2.0, 0.5)
{
    _soundPars.name = RString(nullptr);
    // dust parameters
    _dust.SetClimbRate(-0.5, -1, 1);
    _dust.SetSpeed(Vector3(0, 0.2, 0));
    _dust.SetColor(Color(0.51, 0.46, 0.33) * 0.5);
    float timeToLive = DestroyerTimeToLive;
    _dust.SetSourceTimes(timeToLive * 0.4, timeToLive * 0.2, timeToLive * 0.4);
    _dust.SetFades(0.8, 0.2, 1.5);
    _dust.SetTimes(0.5, 1.0);
}

ObjectDestructed::ObjectDestructed(Object* destroy, const SoundPars& soundPars, float timeToLive, float size)
    : Vehicle(nullptr, VehicleTypes.New("ObjectDestructed"), -1), _destroy(destroy), _anim(0), _speed(1 / timeToLive),
      _dust(GLOB_SCENE->Preloaded(CloudletBasic), 2.0, destroy->GetShape()->GeometrySphere() * 0.2),
      _soundPars(soundPars)
{
    if (_soundPars.name.GetLength() > 0)
    {
        IWave* sound = GSoundScene->OpenAndPlayOnce(_soundPars.name, destroy->Position(), destroy->ObjectSpeed());
        if (sound)
        {
            _sound = sound;
            GSoundScene->SimulateSpeedOfSound(sound);
            GSoundScene->AddSound(sound);
        }
    }
    // dust parameters
    _dust.SetClimbRate(-0.5, -1, 1);
    _dust.SetSpeed(Vector3(0, 0.2, 0));
    _dust.SetColor(Color(0.51, 0.46, 0.33) * 0.5);
    _dust.SetSourceTimes(timeToLive * 0.4, timeToLive * 0.2, timeToLive * 0.4);
    _dust.SetFades(0.8, 0.2, 1.5);
    _dust.SetTimes(0.5, 1.0);
}

void ObjectDestructed::Simulate(float deltaT, SimulationImportance prec)
{
    if (!EnableVisualEffects(prec))
    {
        _anim = 1;
    }
    if (!_destroy || !_destroy->GetShape())
    {
        _delete = true;
        return;
    }
    _anim += _speed * deltaT * 2;
    if (_anim >= 1)
    {
        _anim = 1;
        _delete = true;
    }
    // check object destruction class
    // apply special destruction for trees
    _destroy->SetDestroyed(_anim);
    _dust.Simulate(Position(), Speed(), deltaT, prec);
}

void ObjectDestructed::Sound(bool inside, float deltaT)
{
    if (_sound)
    {
        _sound->SetVolume(_soundPars.vol, _soundPars.freq); // volume, frequency
        _sound->SetPosition(Position(), Speed());
    }
}

void ObjectDestructed::UnloadSound() {}

LSError ObjectDestructed::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    PARAM_CHECK(ar.Serialize("soundPars", _soundPars, 1))
    PARAM_CHECK(ar.SerializeRef("destroy", _destroy, 1))
    PARAM_CHECK(ar.Serialize("anim", _anim, 1))
    PARAM_CHECK(ar.Serialize("destSpeed", _speed, 1))
    PARAM_CHECK(ar.Serialize("Dust", _dust, 1))
    return LSOK;
}

NetworkMessageType ObjectDestructed::GetNMType(NetworkMessageClass cls) const
{
    switch (cls)
    {
        case NMCCreate:
            return NMTCreateObjectDestructed;
        case NMCUpdateDammage:
            return NMTNone;
        default:
            return base::GetNMType(cls);
    }
}

class IndicesCreateObjectDestructed : public IndicesCreateVehicle
{
    typedef IndicesCreateVehicle base;

  public:
    int destroy;
    int timeToLive;
    int soundName;
    int soundVolume;
    int soundFrequency;

    IndicesCreateObjectDestructed();
    NetworkMessageIndices* Clone() const override { return new IndicesCreateObjectDestructed; }
    void Scan(NetworkMessageFormatBase* format) override;
};

IndicesCreateObjectDestructed::IndicesCreateObjectDestructed()
{
    destroy = -1;
    timeToLive = -1;
    soundName = -1;
    soundVolume = -1;
    soundFrequency = -1;
}

void IndicesCreateObjectDestructed::Scan(NetworkMessageFormatBase* format)
{
    base::Scan(format);

    SCAN(destroy)
    SCAN(timeToLive)
    SCAN(soundName)
    SCAN(soundVolume)
    SCAN(soundFrequency)
}

} // namespace Poseidon
NetworkMessageIndices* GetIndicesCreateObjectDestructed()
{
    return new Poseidon::IndicesCreateObjectDestructed();
}
namespace Poseidon
{

NetworkMessageFormat& ObjectDestructed::CreateFormat(NetworkMessageClass cls, NetworkMessageFormat& format)
{
    switch (cls)
    {
        case NMCCreate:
            base::CreateFormat(cls, format);
            format.Add("destroy", NDTRef, NCTNone, DEFVALUENULL, DOC_MSG("Destroying object"));
            format.Add("timeToLive", NDTFloat, NCTNone, DEFVALUE(float, 2), DOC_MSG("Time to live"));
            format.Add("soundName", NDTString, NCTNone, DEFVALUE(RString, RString(nullptr)),
                       DOC_MSG("ID of played sound"));
            format.Add("soundVolume", NDTFloat, NCTNone, DEFVALUE(float, 1), DOC_MSG("Volume of played sound"));
            format.Add("soundFrequency", NDTFloat, NCTNone, DEFVALUE(float, 1), DOC_MSG("Pitch of played sound"));
            break;
        default:
            base::CreateFormat(cls, format);
            break;
    }
    return format;
}

TMError ObjectDestructed::TransferMsg(NetworkMessageContext& ctx)
{
    switch (ctx.GetClass())
    {
        case NMCCreate:
            if (ctx.IsSending())
            {
                TMCHECK(base::TransferMsg(ctx))

                PoseidonAssert(dynamic_cast<const IndicesCreateObjectDestructed*>(ctx.GetIndices()))
                    const IndicesCreateObjectDestructed* indices =
                        static_cast<const IndicesCreateObjectDestructed*>(ctx.GetIndices());

                ITRANSF_REF(destroy)
                float timeToLive = 1.0 / _speed;
                TMCHECK(ctx.IdxTransfer(indices->timeToLive, timeToLive))
                TMCHECK(ctx.IdxTransfer(indices->soundName, _soundPars.name))
                TMCHECK(ctx.IdxTransfer(indices->soundVolume, _soundPars.vol))
                TMCHECK(ctx.IdxTransfer(indices->soundFrequency, _soundPars.freq))
            }
            break;
        default:
            TMCHECK(base::TransferMsg(ctx))
            break;
    }
    return TMOK;
}

ObjectDestructed* ObjectDestructed::CreateObject(NetworkMessageContext& ctx)
{
    base* veh = base::CreateObject(ctx);
    ObjectDestructed* destroyer = dyn_cast<ObjectDestructed>(veh);
    if (!destroyer)
    {
        return nullptr;
    }

    PoseidonAssert(dynamic_cast<const IndicesCreateObjectDestructed*>(ctx.GetIndices()))
        const IndicesCreateObjectDestructed* indices =
            static_cast<const IndicesCreateObjectDestructed*>(ctx.GetIndices());

    float timeToLive;
    if (ctx.IdxTransferRef(indices->destroy, destroyer->_destroy) != TMOK)
    {
        return nullptr;
    }
    if (ctx.IdxTransfer(indices->timeToLive, timeToLive) != TMOK)
    {
        return nullptr;
    }
    if (ctx.IdxTransfer(indices->soundName, destroyer->_soundPars.name) != TMOK)
    {
        return nullptr;
    }
    if (ctx.IdxTransfer(indices->soundVolume, destroyer->_soundPars.vol) != TMOK)
    {
        return nullptr;
    }
    if (ctx.IdxTransfer(indices->soundFrequency, destroyer->_soundPars.freq) != TMOK)
    {
        return nullptr;
    }

    destroyer->_speed = 1.0 / timeToLive;
    destroyer->_dust.SetSourceTimes(timeToLive * 0.4, timeToLive * 0.2, timeToLive * 0.4);
    if (destroyer->_soundPars.name.GetLength() > 0)
    {
        IWave* sound =
            GSoundScene->OpenAndPlayOnce(destroyer->_soundPars.name, destroyer->Position(), destroyer->Speed());
        if (sound)
        {
            destroyer->_sound = sound;
            GSoundScene->SimulateSpeedOfSound(sound);
            GSoundScene->AddSound(sound);
        }
    }
    return destroyer;
}

void Cloudlet::Draw(int level, ClipFlags clipFlags, const FrameBase& frame)
{
#if !ALPHA_SPLIT
    PoseidonAssert(level != LOD_INVISIBLE);
    // a flame's hot air shimmering over it (HeatHaze.hpp); a muzzle's tiny
    // flash none, a fading flame less
    if (GLOB_SCENE && _shape == GLOB_SCENE->Preloaded(CloudletFire))
    {
        const float size = _size * _growSize;
        const float alpha = _constantColor.A8() * (1.0f / 255);
        if (size > 0.35f && alpha > 0.05f)
        {
            const Vector3 at = frame.Position();
            const float pos[3] = {at.X(), at.Y(), at.Z()};
            Poseidon::HeatHaze::AddFlame(pos, std::min(size * 0.7f, 12.0f), std::min(1.0f, 0.4f + alpha * 0.6f));
        }
    }
    DrawDecal(level, clipFlags, frame);
#endif
}

#if ALPHA_SPLIT
void Cloudlet::DrawAlpha(int level, ClipFlags clipFlags)
{
    PoseidonAssert(level != LOD_INVISIBLE);
    DrawDecal(clipFlags, pos);
}
#endif

void Smoke::Simulate(float deltaT, SimulationImportance prec)
{
    _animation += deltaT * _animationSpeed;
    while (_animation >= 1.0)
    {
        _animation -= 1.0, _firstLoop = false;
    }
    if (_fadeInTime > 0)
    {
        _fadeValue = 1 - _fadeInTime * _fadeInInv;
        _fadeInTime -= deltaT;
    }
    else if (_timeToLive > 0)
    {
        _fadeValue = 1.0;
        _timeToLive -= deltaT;
    }
    else if (_fadeOutTime > 0)
    {
        _fadeValue = _fadeOutTime * _fadeOutInv;
        _fadeOutTime -= deltaT;
        _firstLoop = false; // if fading is valid, we never wait for loop
    }
    else
    {
        if (_firstLoop)
        {
            _fadeValue = 1;
        }
        else
        {
            _fadeValue = 0;
            _invisible = true;
            _delete = true;
        }
    }
    int alpha255 = toIntFloor(_alpha * _fadeValue * 255);
    if (alpha255 > 255)
    {
        alpha255 = 255;
    }
    if (alpha255 < 0)
    {
        alpha255 = 0;
    }
    _constantColor = PackedColorRGB(_constantColor, alpha255);
}

bool Smoke::IsAnimated(int level) const
{
    return true;
}
bool Smoke::IsAnimatedShadow(int level) const
{
    return true;
}

void Smoke::Animate(int level)
{
    // animate all animated textures
    Shape* shape = _shape->Level(level);
    if (!shape)
    {
        return;
    }
    if (shape->NFaces() <= 0)
    {
        return;
    }
    // normal smoke is single-LOD single face object
    Poly& face = shape->Face(shape->BeginFaces());
    if (face.Special() & ::IsAnimated)
    {
        face.AnimateTexture(_animation);
    }
}

void Smoke::Deanimate(int level)
{
    // unanimated smoke is nonsense and should never exist
}

LSError CloudletTItem::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(ar.Serialize("maxT", maxT, 1, 0))
    PARAM_CHECK(ar.Serialize("color", color, 1, Color(HBlack)))
    return LSOK;
}

int CloudletTTable::Add(float maxT, Color color)
{
    int index = base::Add();
    Set(index).maxT = maxT;
    Set(index).color = color;
    return index;
}

Color CloudletTTable::GetColor(float t) const
{
    // linear interpolation in table
    if (Size() == 0)
    {
        Log("Empty CloudletTTable");
        return HWhite;
    }

    if (t <= Get(0).maxT)
    {
        return Get(0).color;
    }
    int index = -1;
    for (int i = 1; i < Size(); i++)
    {
        if (t <= Get(i).maxT)
        {
            index = i;
            break;
        }
    }
    if (index < 0)
    {
        return Get(Size() - 1).color;
    }
    float t0 = Get(index - 1).maxT;
    float t1 = Get(index).maxT;
    float coef = (t - t0) / (t1 - t0);
    return Get(index - 1).color * (1.0 - coef) + Get(index).color * coef;
}

DEFINE_FAST_ALLOCATOR(Cloudlet)

namespace
{
void ApplyCloudletShapeSpecials(LODShapeWithShadow* shape)
{
    if (!shape)
        return;

    shape->OrSpecial(ClampU | ClampV | NoZWrite | IsAlpha | IsAlphaFog | NoShadow | IsColored | IsAlphaOrdered);
}
} // namespace

// basic element from which smoke trails are built
Cloudlet::Cloudlet(LODShapeWithShadow* shape, float duration, float loopedDuration)
    : Smoke(shape, SmokeType(), duration, loopedDuration), _size(1), _growSize(0), _growUpTime(0), _growUpInv(1), _growFrom(0),
      _accY(-0.8), _minYSpeed(0), _maxYSpeed(5), _xSpeed0(0), _zSpeed0(0), _xFriction(0), _zFriction(0), _t(0), _dt(0),
      _cloudletColor(HWhite)
{
    ApplyCloudletShapeSpecials(shape);
}

SimulationImportance Cloudlet::WorstImportance() const
{
    return SimulateVisibleFar;
}

float Cloudlet::CloudletClippingCoef() const
{
    return _clipCoef;
}

SimulationImportance Cloudlet::BestImportance() const
{
    return SimulateVisibleFar;
}

void Cloudlet::Simulate(float deltaT, SimulationImportance prec)
{
    if (_growUpTime > 0)
    {
        _growSize = _growFrom + (1 - _growFrom) * (1 - _growUpTime * _growUpInv);
        _growUpTime -= deltaT;
    }
    else
    {
        _growSize = 1;
    }
    // simulate acceleration
    _speed[1] += _accY * deltaT;
    Friction(_speed[0], _xFriction, 0, deltaT);
    Friction(_speed[2], _zFriction, 0, deltaT);
    if (_drag > 0)
    {
        const float k = std::min(_drag * deltaT, 1.0f);
        _speed[0] += (_dragX - _speed[0]) * k;
        _speed[2] += (_dragZ - _speed[2]) * k;
    }
    Limit(_speed[1], _minYSpeed, _maxYSpeed);
    // (in a rotor's downwash: carried with the air it drives)
    if (const Vector3 air = _still ? VZero : Downwash::Velocity(Position(), Glob.time.toFloat()); air.SquareSize() > 0.01f)
    {
        _speed += (air - _speed) * std::min(deltaT * 2.5f, 1.0f);
    }
    SetOrientScaleOnly(_growSize * _size);
    SetPosition(Position() + _speed * deltaT);
    if (_height > 0 && GLandscape)
    {
        // (smoke rising as fast as EffectTuning::ColumnRise, carried as far as the wind
        // goes meanwhile; a gust of a second or two hardly bends it)
        const Vector3 air = GLandscape->GetWind();
        Vector3 drift = Vector3(air.X(), 0, air.Z()) * (_windLean / EffectTuning::ColumnRise);
        if (drift.SquareSize() > 1.2f * 1.2f)
        {
            drift = drift.Normalized() * 1.2f;
        }
        _drift = _drifts ? _drift + (drift - _drift) * std::min(EffectTuning::ColumnBends * deltaT, 1.0f) : drift;
        _drifts = true;
        SetPosition(_foot + VUp * (0.5f * _height * _growSize));
    }

    _t += _dt * deltaT;
    _constantColor = PackedColor(_cloudletColor * _cloudletTTable->GetColor(_t));

    Smoke::Simulate(deltaT, prec);
}

int Cloudlet::StandingSheets(StandingSheet* sheets) const
{
    if (_height <= 0 || _growSize <= 0)
    {
        return 0;
    }
    using namespace EffectTuning;
    StandingSheet own;
    own.foot = _foot;
    own.tall = _height * _growSize;
    own.wide = _size * _growSize;
    own.drift = _drift;
    own.reach = 1.5f * _height;
    own.phase = FlipbookPhase();
    own.column = own.tall;
    own.glow = 1;
    int n = 0;
    if (_carriedOn && ColumnPuffs > 0)
    {
        // (the farther up, drawn first: the thin smoke carried on above, then the puffs from
        // the highest down, then the steady one on the wreck)
        const float now = Glob.time.toFloat();
        StandingSheet above = own;
        above.from = ColumnUpperFrom * own.tall;
        above.tall = ColumnUpperSize * own.tall;
        above.wide = ColumnUpperSize * own.wide;
        above.alpha = ColumnUpperThick;
        above.column = above.from + above.tall;
        above.glow = 0;
        const float turns = now / (1.5f * ColumnLoop) + _loopOffset + 0.4f;
        above.phase = turns - std::floor(turns);
        sheets[n++] = above;
        StandingSheet puffs[ColumnPuffs];
        float age[ColumnPuffs];
        for (int k = 0; k < ColumnPuffs; k++)
        {
            const float seed = _loopOffset * 7.31f + 1.618f * float(k);
            const float a = now / ColumnPuffRise + float(k) / float(ColumnPuffs) + _loopOffset;
            age[k] = a - std::floor(a);
            StandingSheet& p = puffs[k];
            p = own;
            p.tall = ColumnPuffTall * own.tall * (0.8f + 0.5f * age[k]);
            p.from = age[k] * (own.tall - 0.5f * p.tall) - 0.15f * p.tall;
            p.from = std::max(p.from, 0.0f);
            p.wide = own.wide * (ColumnPuffWide + ColumnPuffSpread * age[k]);
            // (in at the foot, thinning toward the top, gone as the next comes up)
            p.alpha = std::min(1.0f, age[k] / 0.12f) * std::min(1.0f, (1 - age[k]) / 0.3f) * (1 - 0.35f * age[k]);
            p.turn = ColumnPuffTurn * std::sin(now * (0.05f + 0.02f * float(k)) + seed);
            const float aside = ColumnPuffAside * p.wide;
            p.offset = Vector3(std::sin(seed * 2.1f), 0, std::cos(seed * 2.1f)) * aside;
            const float loop = now / (ColumnLoop * (0.9f + 0.15f * float(k))) + seed;
            p.phase = loop - std::floor(loop);
            p.glow = 0.6f;
        }
        for (int done = 0; done < ColumnPuffs; done++)
        {
            int highest = -1;
            for (int k = 0; k < ColumnPuffs; k++)
            {
                if (age[k] >= 0 && (highest < 0 || age[k] > age[highest]))
                {
                    highest = k;
                }
            }
            sheets[n++] = puffs[highest];
            age[highest] = -1;
        }
        // (the steady one: the foot of the column on the wreck, never a gap there)
        own.tall *= 0.45f;
        own.wide *= ColumnPuffWide + 0.15f;
        sheets[n++] = own;
        return n;
    }
    if (_carriedOn)
    {
        // (the farther up, drawn first)
        StandingSheet above = own;
        above.from = ColumnUpperFrom * own.tall;
        above.tall = ColumnUpperSize * own.tall;
        above.wide = ColumnUpperSize * own.wide;
        above.alpha = ColumnUpperThick;
        const float turns = Glob.time.toFloat() / (1.5f * ColumnLoop) + _loopOffset + 0.4f;
        above.phase = turns - std::floor(turns);
        sheets[n++] = above;
    }
    sheets[n++] = own;
    return n;
}

void Cloudlet::FadeNow(float time)
{
    if (_fadeInTime > 0 || _timeToLive > 0)
    {
        // (from as thick as it is now)
        _alpha *= _fadeInTime > 0 ? 1 - _fadeInTime * _fadeInInv : 1.0f;
        _fadeInTime = 0;
        _timeToLive = 0;
        SetFadeOut(time);
    }
    else if (_fadeOutTime > time)
    {
        _alpha *= _fadeOutTime * _fadeOutInv;
        SetFadeOut(time);
    }
}

float Cloudlet::ThermalHeat() const
{
    const float hot = std::clamp((_t - 300.0f) / 1000.0f, 0.0f, 1.0f);
    const bool flame = GLOB_SCENE && _shape == GLOB_SCENE->Preloaded(CloudletFire);
    return flame ? std::max(hot, 0.85f) : hot;
}

void Cloudlet::SetTemperature(float t, float dt, CloudletTTable* table)
{
    _t = t;
    _dt = dt;
    _cloudletTTable = table;
}

CloudletSource::CloudletSource(LODShapeWithShadow* shape, float interval)
    : // cloudlet generator
      _cloudletShape(shape), _interval(interval), _nextTime(0),

      // cloudlett parameters
      _cloudletDuration(1.0), _cloudletAnimPeriod(3.0), _cloudletSize(1), _cloudletAlpha(1), _cloudletGrowUp(1.0),
      _cloudletFadeIn(0.5), _cloudletFadeOut(2.0), _cloudletSpeed(VZero), _cloudletColor(HWhite), _cloudletInitT(0),
      _cloudletDeltaT(0),

      _generalize(1.0),

      _lastPositionValid(false)
{
    SetClimbRate(0, -10, +10);
    _cloudletTTable = new CloudletTTable();
    _cloudletTTable->Resize(1);
    _cloudletTTable->Set(0).maxT = 10000;
    _cloudletTTable->Set(0).color = HWhite;
}

void CloudletSource::ResetTemperatureTable()
{
    _cloudletTTable = new CloudletTTable();
    _cloudletTTable->Resize(1);
    _cloudletTTable->Set(0).maxT = 10000;
    _cloudletTTable->Set(0).color = HWhite;
    _cloudletInitT = 0;
    _cloudletDeltaT = 0;
}

Cloudlet* CloudletSource::Drop(Vector3Par pos, Vector3Par speed)
{
    Cloudlet* cloudlet = new Cloudlet(_cloudletShape, _cloudletAnimPeriod, _cloudletDuration);
    cloudlet->SetFades(_cloudletFadeIn, _cloudletFadeOut);
    cloudlet->SetGrowUp(_cloudletGrowUp, _cloudletSize * _generalize);
    cloudlet->SetGrowFrom(_cloudletGrowFrom);
    cloudlet->SetFlipbookRate(_cloudletFlipRate);
    cloudlet->SetAlpha(_cloudletAlpha);
    cloudlet->SetClipCoef(_cloudletClipCoef);
    cloudlet->SetSpeed(_cloudletSpeed + speed);
    cloudlet->SetClimbRate(_cloudletAccY, _cloudletMinYSpeed, _cloudletMaxYSpeed);
    Color colorA0 = _cloudletColor;
    colorA0.SetA(0);
    cloudlet->SetColor(PackedColor(colorA0));
    float delta = _cloudletDeltaT * (0.7 + 0.6 * GRandGen.RandomValue());
    cloudlet->SetTemperature(_cloudletInitT, delta, _cloudletTTable);
    cloudlet->SetPosition(pos);
    return cloudlet;
}

void CloudletSource::Simulate(Vector3Par pos, Vector3Par speed, float deltaT)
{
    _nextTime -= deltaT;
    if (_nextTime <= 0)
    {
        _nextTime = _interval;
        Cloudlet* cloudlet = Drop(pos, speed);
        GLOB_WORLD->AddCloudlet(cloudlet);
    }
}

void CloudletSource::Load(const ParamEntry& cls)
{
    _interval = cls >> "interval";
    _cloudletDuration = cls >> "cloudletDuration";
    _cloudletAnimPeriod = cls >> "cloudletAnimPeriod";
    _cloudletSize = cls >> "cloudletSize";
    _cloudletAlpha = cls >> "cloudletAlpha";
    _cloudletGrowUp = cls >> "cloudletGrowUp";
    _cloudletFadeIn = cls >> "cloudletFadeIn";
    _cloudletFadeOut = cls >> "cloudletFadeOut";
    _cloudletAccY = cls >> "cloudletAccY";
    _cloudletMinYSpeed = cls >> "cloudletMinYSpeed";
    _cloudletMaxYSpeed = cls >> "cloudletMaxYSpeed";
    _cloudletColor = ::GetColor(cls >> "cloudletColor");
    _cloudletInitT = cls >> "initT";
    _cloudletDeltaT = cls >> "deltaT";
    const ParamEntry& table = cls >> "Table";
    int n = table.GetEntryCount();
    _cloudletTTable->Resize(n);
    for (int i = 0; i < n; i++)
    {
        const ParamEntry& item = table.GetEntry(i);
        _cloudletTTable->Set(i).maxT = item >> "maxT";
        _cloudletTTable->Set(i).color = ::GetColor(item >> "color");
    }
    _cloudletShape = Shapes.New(GetShapeName(cls >> "cloudletShape"), false, false);
    // (the stock puff and flame, cl_basic and cl_fire, as the scene draws its own:
    // a mod's flipbooks, CfgGRParticles)
    if (_cloudletShape && GLOB_SCENE)
    {
        std::string name = static_cast<const char*>(_cloudletShape->Name());
        for (char& c : name)
        {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (name.find("cl_basic") != std::string::npos && GLOB_SCENE->Preloaded(CloudletBasic))
        {
            _cloudletShape = GLOB_SCENE->Preloaded(CloudletBasic);
        }
        else if (name.find("cl_fire.") != std::string::npos && GLOB_SCENE->Preloaded(CloudletFire))
        {
            _cloudletShape = GLOB_SCENE->Preloaded(CloudletFire);
        }
        else if (name.find("missilesmoke") != std::string::npos && GLOB_SCENE->Preloaded(CloudletBasic))
        {
            _cloudletShape = GLOB_SCENE->Preloaded(CloudletBasic); // (a missile's, a rocket's trail)
        }
        else if (name.find("cl_fired") != std::string::npos && GRParticleShape("cloudletFired"))
        {
            _cloudletShape = GRParticleShape("cloudletFired");
        }
    }
    ApplyCloudletShapeSpecials(_cloudletShape);
}

LSError CloudletSource::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(ar.Serialize("interval", _interval, 1))
    PARAM_CHECK(ar.Serialize("nextTime", _nextTime, 1))

    // parameters of cloudlets
    if (ar.IsSaving())
    {
        RString name;
        if (_cloudletShape)
        {
            name = _cloudletShape->Name();
        }
        PARAM_CHECK(ar.Serialize("cloudletShape", name, 1))
    }
    else if (ar.GetPass() == ParamArchive::PassFirst)
    {
        RString name;
        PARAM_CHECK(ar.Serialize("cloudletShape", name, 1))
        if (name.GetLength() > 0)
        {
            _cloudletShape = Shapes.New(name, false, true);
        }
        else
        {
            _cloudletShape = nullptr;
        }
    }

    if (ar.IsSaving())
    {
        PARAM_CHECK(ar.Serialize("cloudletTTable", *_cloudletTTable, 1))
    }
    else if (ar.GetPass() == ParamArchive::PassFirst)
    {
        _cloudletTTable = new CloudletTTable;
        PARAM_CHECK(ar.Serialize("cloudletTTable", *_cloudletTTable, 1))
    }

    PARAM_CHECK(ar.Serialize("cloudletDuration", _cloudletDuration, 1))
    PARAM_CHECK(ar.Serialize("cloudletAnimPeriod", _cloudletAnimPeriod, 1))
    PARAM_CHECK(ar.Serialize("cloudletSize", _cloudletSize, 1))
    PARAM_CHECK(ar.Serialize("cloudletAlpha", _cloudletAlpha, 1))
    PARAM_CHECK(ar.Serialize("cloudletGrowUp", _cloudletGrowUp, 1))
    PARAM_CHECK(ar.Serialize("cloudletFadeIn", _cloudletFadeIn, 1))
    PARAM_CHECK(ar.Serialize("cloudletFadeOut", _cloudletFadeOut, 1))
    PARAM_CHECK(ar.Serialize("cloudletAccY", _cloudletAccY, 1))
    PARAM_CHECK(ar.Serialize("cloudletMinYSpeed", _cloudletMinYSpeed, 1))
    PARAM_CHECK(ar.Serialize("cloudletMaxYSpeed", _cloudletMaxYSpeed, 1))
    PARAM_CHECK(ar.Serialize("cloudletColor", _cloudletColor, 1))
    PARAM_CHECK(ar.Serialize("cloudletSpeed", _cloudletSpeed, 1))
    PARAM_CHECK(ar.Serialize("generalize", _generalize, 1))
    PARAM_CHECK(ar.Serialize("cloudletInitT", _cloudletInitT, 1, 0))
    PARAM_CHECK(ar.Serialize("cloudletDeltaT", _cloudletDeltaT, 1, 0))

    /* Note: ?? serialize
    Vector3 _lastPosition;
    bool _lastPositionValid;
    */
    return LSOK;
}

void DustSource::Init()
{
    SetClimbRate(-2, -3, 3);
    SetColor(Color(0.51, 0.46, 0.33));
    SetFades(0.2, 0.2, 1);
    SetTimes(0.5, 1.0);
    SetAlpha(0.6);
    SetSize(0.5);
    _generalizeFactor = 1;
    _maxGeneralize = 3;
    _windCoef = 0.5;
}

DustSource::DustSource(LODShapeWithShadow* shape, float interval) : CloudletSource(shape, interval)
{
    Init();
}

DustSource::DustSource(float interval)
    : CloudletSource(GLOB_SCENE->Preloaded(CloudletBasic), interval), _maxGeneralize(3)
{
    Init();
}

void DustSource::Load(const ParamEntry& cls)
{
    base::Load(cls);
    _size = cls >> "size";
    _sourceSize = cls >> "sourceSize";
}

LSError DustSource::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    PARAM_CHECK(ar.Serialize("size", _size, 1))
    PARAM_CHECK(ar.Serialize("sourceSize", _sourceSize, 1))
    PARAM_CHECK(ar.Serialize("maxGeneralize", _maxGeneralize, 1))
    PARAM_CHECK(ar.Serialize("windCoef", _windCoef, 1))
    return LSOK;
}

WaterSource::WaterSource(LODShapeWithShadow* shape, float interval) : DustSource(shape, interval)
{
    SetClimbRate(-3, -0.1, 2);
    SetColor(HWhite);
    SetFades(0.5, 0.2, 1.3);
    SetTimes(0.5, 1.0);
    SetSize(0.1);
}

WaterSource::WaterSource(float interval) : DustSource(GLOB_SCENE->Preloaded(CloudletWater), interval)
{
    SetClimbRate(-3, -0.1, 2);
    SetColor(HWhite);
    SetFades(0.5, 0.2, 1.3);
    SetTimes(0.5, 1.0);
    SetSize(0.1);
}

void ExhaustSource::Init()
{
    SetClimbRate(-2, -2, 2);
    Color color(0.2, 0.2, 0.5);
    SetColor(color);
    base::SetSize(0.3, 0.1);
    SetFades(0.1, 0.2, 1);
    SetTimes(0.1, 1.0);
}

ExhaustSource::ExhaustSource(LODShapeWithShadow* shape, float interval) : base(shape, interval)
{
    Init();
}

ExhaustSource::ExhaustSource(float interval) : base(GLOB_SCENE->Preloaded(CloudletBasic), interval)
{
    Init();
}

void ExhaustSource::SetSize(float size)
{
    base::SetSize(0.3 * size, 0.1 * size);
}

void DustSource::Simulate(Vector3Par pos, Vector3Par speed, float density, float deltaT)
{
    if (density < 0.01)
    {
        return; // no dust
    }
    _nextTime -= deltaT;
    while (_nextTime <= 0)
    {
        const Camera& camera = *GLOB_SCENE->GetCamera();
        float dist = camera.Position().Distance(pos);
        float invZoom = camera.Left();

        _generalize = dist * invZoom * GScene->GetSmokeGeneralization();

        saturate(_generalize, MinGeneralize, _maxGeneralize);
        _nextTime += _interval * _generalize * _generalize * ParticleCrowding();
        const float size2 = 2 * _size;
        const float size05 = 0.5 * _size;
        Vector3Val windSpeed = GLandscape->GetWind() * _windCoef;
        Vector3 cSpeed((GRandGen.RandomValue() * (1 + _size) - (0.5 + size05)) * 2 * _scatter,
                       GRandGen.RandomValue() * _scatter + size2 * 1,
                       (GRandGen.RandomValue() * (1 + _size) - (0.5 + size05)) * 2 * _scatter);
        Vector3 offset((GRandGen.RandomValue() * 2 - 1) * _sourceSize, (GRandGen.RandomValue() * 2 - 1) * _sourceSize,
                       (GRandGen.RandomValue() * 2 - 1) * _sourceSize);
        float cSize = floatMax(_size, _size * 3 * density);
        CloudletSource::SetSize(floatMax((GRandGen.RandomValue() + 2) * cSize, _minSize));
        // simulate cloudlet source
        Cloudlet* cloudlet = Drop(pos + offset, cSpeed * density * 0.5 + windSpeed + speed);
        cloudlet->SetClimbRate(_cloudletAccY, _cloudletMinYSpeed, _cloudletMaxYSpeed);
        if (_drag > 0)
        {
            cloudlet->SetSideSpeed(0, 0, 0, 0);
            cloudlet->SetDrag(_drag, windSpeed[0], windSpeed[2]);
        }
        else
        {
            cloudlet->SetSideSpeed(0, 0, 1.5, 1.5);
        }
        GLOB_WORLD->AddCloudlet(cloudlet);
    }
}

void WeaponCloudsSource::Init()
{
    _generalizeFactor = 2;
    SetSize(0.2, 0.2);
    SetClimbRate(+0.4, +0.2, +0.8);
    SetFades(0.1, 0.01, 0.3);
    SetTimes(0.3, 1.0);
}

WeaponCloudsSource::WeaponCloudsSource(LODShapeWithShadow* shape, float interval)
    : DustSource(shape, interval), _timeToLive(-1)
{
    Init();
}
WeaponCloudsSource::WeaponCloudsSource(float interval)
    : DustSource(GLOB_SCENE->Preloaded(CloudletBasic), interval), _timeToLive(-1)
{
    Init();
}

void WeaponCloudsSource::Start(float time)
{
    _timeToLive = time;
}

void WeaponCloudsSource::Simulate(Vector3Par pos, Vector3Par speed, float density, float deltaT)
{
    if (_timeToLive < 0)
    {
        return;
    }
    _timeToLive -= deltaT;

    if (density < 0.01)
    {
        return; // no dust
    }
    _nextTime -= deltaT;
    while (_nextTime <= 0)
    {
        const Camera& camera = *GLOB_SCENE->GetCamera();
        float dist = camera.Position().Distance(pos);
        float invZoom = camera.Left();

        _generalize = dist * invZoom * GScene->GetSmokeGeneralization();

        saturate(_generalize, MinGeneralize, _maxGeneralize);
        _nextTime += _interval * _generalize * _generalize * ParticleCrowding();

        const float size = GetSize();
        const float size2 = 2 * size;
        const float size05 = 0.5 * size;
        Vector3 cSpeed((GRandGen.RandomValue() * (1 + size) - (0.5 + size05)) * 2,
                       GRandGen.RandomValue() * 1 + size2 * 1,
                       (GRandGen.RandomValue() * (1 + size) - (0.5 + size05)) * 2);
        const float sourceSize = GetSourceSize();
        Vector3 offset((GRandGen.RandomValue() * 2 - 1) * sourceSize, (GRandGen.RandomValue() * 2 - 1) * sourceSize,
                       (GRandGen.RandomValue() * 2 - 1) * sourceSize);
        float cSize = floatMax(size, size * 3 * density);
        CloudletSource::SetSize((GRandGen.RandomValue() + 2) * cSize);
        // simulate cloudlet source
        Cloudlet* cloudlet = Drop(pos + offset, speed);
        if (_lean.SquareSize() > 1e-6f)
        {
            cloudlet->SetLean(_lean);
        }

        float newSize = GetSize() * _generalize * (0.5 + 1.0 * GRandGen.RandomValue());
        cloudlet->SetGrowUp(_cloudletGrowUp, newSize);
        Vector3 dir = cloudlet->Position() - pos;
        saturateMax(dir[1], 0);

        float speed2 = _burst * dir.Size();
        saturateMin(speed2, 25);
        dir.Normalize();

        cloudlet->SetSpeed(speed + speed2 * dir);

        cloudlet->SetClimbRate(_cloudletAccY * density * 1.5, _cloudletMinYSpeed, _cloudletMaxYSpeed);
        cloudlet->SetSideSpeed(0, 0, 1.5, 1.5);
        if (_lean.SquareSize() > 1e-6f)
        {
            // (a muzzle's flash along the barrel: carried out along it with the
            // round's blast, no climb, no drift up or aside; it had left a thin
            // wisp standing half a metre up; Yev 12-03)
            cloudlet->SetClimbRate(0, 0, 0);
            cloudlet->SetSideSpeed(0, 0, 0, 0);
            cloudlet->SetSpeed(VZero);
            // (its sheet tilted along the barrel, its base at the muzzle and its
            // tip out ahead of it, drawn `size` either side of its middle; one
            // frame of the flame held, not played, so it never lifts off its
            // base or curls up as a fire's does; put as it is, never thinned
            // or enlarged; Yev 12-03)
            const float length = newSize * 1.3f;
            cloudlet->SetGrowUp(_cloudletGrowUp, length);
            cloudlet->SetPosition(pos + offset * 0.3f + _lean.Normalized() * length);
            cloudlet->SetFlipbookLoop(0, GRandGen.RandomValue());
            cloudlet->SetExact(true);
        }
        GLOB_WORLD->AddCloudlet(cloudlet);
    }
}

LSError WeaponCloudsSource::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    PARAM_CHECK(ar.Serialize("timeToLive", _timeToLive, 1))
    return LSOK;
}

WeaponLightSource::WeaponLightSource()
{
    Init();
}

void WeaponLightSource::Init()
{
    _timeToLight = -1;
}

void WeaponLightSource::Start(float time, float intensity, bool mGun)
{
    float lightTime = time * 3;
    _timeToLight = lightTime;
    _invTotalTimeToLight = 1 / lightTime;
    _lightIntensity = intensity;
    _lightMGun = mGun;
}

bool WeaponLightSource::Active() const
{
    return _timeToLight >= 0 || _light;
}

void WeaponLightSource::Simulate(Vector3Par pos, float deltaT)
{
    if (_timeToLight < 0)
    {
        _light.Free();
    }
    else
    {
        _timeToLight -= deltaT;
        // simulate light
        if (ENGINE_CONFIG.lights & LIGHT_EXPLO)
        {
            if (!_light)
            {
                const float* c = EffectTuning::FlashLightColor;
                _light = new LightPoint(Color(c[0], c[1], c[2]), Color(c[0], c[1], c[2]) * 0.15f);
                _light->SetDayStrength(EffectTuning::MuzzleLightDay);
                GLOB_SCENE->AddLight(_light);
            }
            if (_light)
            {
                // the light's reach in metres: a short flick round the muzzle,
                // a tank gun's flash lighting the ground round it
                float animation = _timeToLight * _invTotalTimeToLight;
                float radius;
                if (_lightMGun)
                {
                    // the stock gives soldiers 0.004 and vehicles 0.4
                    radius = _lightIntensity < 0.05f ? EffectTuning::MuzzleLightRadius
                                                     : EffectTuning::VehicleMGunLightRadius;
                    radius *= GRandGen.PlusMinus(0.8, 0.2) * floatMin(animation * 1.5f, 1.0f);
                }
                else
                {
                    radius = EffectTuning::CannonLightRadius * (0.5 - fabs(animation - 0.5)) * 2.0 *
                             floatMin(_lightIntensity, 1.0f);
                }

                saturateMax(radius, 0);
                _light->SetPosition(pos);
                _light->SetBrightness(radius * (1.0f / 50)); // LightPoint: 50 m per unit
            }
        }
    }
}

LSError WeaponLightSource::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(ar.Serialize("timeToLight", _timeToLight, 1))
    PARAM_CHECK(ar.Serialize("invTotalTimeToLight", _invTotalTimeToLight, 1))
    PARAM_CHECK(ar.Serialize("lightIntensity", _lightIntensity, 1))

    return LSOK;
}

WeaponFireSource::WeaponFireSource(float interval) : WeaponCloudsSource(GLOB_SCENE->Preloaded(CloudletFire), interval)
{
    Init();
}

WeaponFireSource::WeaponFireSource(LODShapeWithShadow* shape, float interval) : WeaponCloudsSource(shape, interval)
{
    Init();
}

void WeaponFireSource::Init()
{
    _generalizeFactor = 1;
    SetSize(0.5, 0.5);
    SetClimbRate(+0.4, +0.2, +0.8);
    SetFades(0.2, 0.01, 0.5);
    SetTimes(0.2, 1.0);
}

LSError WeaponFireSource::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    PARAM_CHECK(base2::Serialize(ar))
    return LSOK;
}

void WeaponFireSource::Simulate(Vector3Par pos, Vector3Par speed, float density, float deltaT)
{
    // simulate light
    base2::Simulate(pos, deltaT);
    // simulate clouds
    base::Simulate(pos, speed, density, deltaT);
}

void WeaponFireSource::Start(float time, float intensity, bool lightMGun)
{
    base2::Start(time, intensity, lightMGun);
    base::Start(time);
}

bool WeaponFireSource::Active() const
{
    return _timeToLive >= 0 || base2::Active();
}

DEFINE_FAST_ALLOCATOR(Crater)
DEFINE_CASTING(Crater)

Crater::Crater(LODShapeWithShadow* shape, VehicleNonAIType* type, float timeToLive, float size, bool smoke, bool blood,
               bool water)
    : Smoke(shape, type, timeToLive, timeToLive)
{
    Init(timeToLive, size, smoke, blood, water);
}

void Crater::Init(float timeToLive, float size, bool smoke, bool blood, bool water)
{
    _isSmoke = smoke;
    _isWater = water;
    _isBlood = blood && ENGINE_CONFIG.blood;
    _size = size;

    // set crater parameters
    SetFades(0.1, timeToLive * 0.6);
    if (_isBlood)
    {
        // blood
        _dustTimeToLive = 0.1;
        _dust.Load(Pars >> "CfgCloudlets" >> "CraterBlood");
        EffectTuning::TuneBlood(_dust);
        EffectTuning::SetupBloodDrops(_bloodDrops);

        float angle = 2.0 * H_PI * GRandGen.RandomValue();
        Vector3 dir(sin(angle), 0, cos(angle));

        _dust.SetSpeed(-VUp * 0.5 + dir * 0.5);
        _dust.SetWindCoef(0);
    }
    else if (_isWater)
    {
        // water
        _dustTimeToLive = 0.3;
        _dust.Load(Pars >> "CfgCloudlets" >> "CraterWater");
        _dust.SetSpeed(3.0 * VUp);
        _dust.SetWindCoef(0.1);
    }
    else if (_isSmoke)
    {
        // big explosion
        float timeSize = floatMin(size * 2, timeToLive);
        saturate(timeSize, 0.2, 1.0);
        _dustTimeToLive = timeSize;
        _dust.Load(Pars >> "CfgCloudlets" >> "CraterDustBig");
        _dust.SetSpeed(VUp * 10 * size);
        _dust.SetSize(size, size * 1.5);
        // set smoke parameters
        float cloudletSize = size;
        saturate(cloudletSize, 0.5, 1.2);
        _smoke1.Load(Pars >> "CfgCloudlets" >> "CraterSmoke1");
        _smoke1.SetSize(2.0 * cloudletSize, 1.5 * size);
        _smoke1.SetColor(_smoke1.GetColor() * GRandGen.RandomValue());
        _smoke2.Load(Pars >> "CfgCloudlets" >> "CraterSmoke2");
        _smoke2.SetSize(2.0 * cloudletSize, 1.5 * size);
        _smoke2.SetColor(_smoke2.GetColor() * (0.6 + 0.4 * GRandGen.RandomValue()));
        _smoke3.Load(Pars >> "CfgCloudlets" >> "CraterSmoke3");
        _smoke3.SetSize(1.0 * cloudletSize, 1.5 * size);
        _smoke3.SetColor(_smoke3.GetColor() * (0.6 + 0.4 * GRandGen.RandomValue()));
        // smoke like the guns', lingering; the third source not at all; pale
        // dust thrown along the ground (simulated below), hanging like the
        // vehicles' dust
        EffectTuning::TuneBlastSmoke(_smoke1, cloudletSize);
        EffectTuning::TuneBlastSmoke(_smoke2, cloudletSize);
        _smoke3.SetSourceTimes(0, 0, 0);
        EffectTuning::TuneBlastDust(_dust, size);
    }
    else
    {
        // small explosion
        float timeSize = floatMin(size * 100, timeToLive);
        saturate(timeSize, 0.2, 2.0);

        _dustTimeToLive = 0.1 * timeSize;

        _dust.Load(Pars >> "CfgCloudlets" >> "CraterDustSmall");
        _dust.SetFades(0.6 * timeSize, 0, 0.6 * timeSize);
        _dust.SetTimes(0.2 * timeSize, 1.0 * timeSize);

        _dust.SetSpeed(VUp * 2 * timeSize);
        _dust.SetClimbRate(-3.8, -20 * timeSize, 10 * timeSize);
        _dust.SetSize(20 * size, 2 * size);
        EffectTuning::TuneImpactDust(_dust);
    }
}

float Crater::ThermalHeat() const
{
    return _scorched ? 0.4f * std::exp(-std::max(Glob.time.toFloat() - _born, 0.0f) / EffectTuning::ScorchCool) : 0.4f;
}

void Crater::SetCannonShell()
{
    if (!_isSmoke)
    {
        return;
    }
    float cloudletSize = _size;
    saturate(cloudletSize, 0.5, 1.2);
    EffectTuning::TuneCannonSmoke(_smoke1, cloudletSize);
    _smoke2.SetSourceTimes(0, 0, 0);
    // a little dust, settling soon
    _dustTimeToLive = floatMin(_dustTimeToLive, EffectTuning::CannonSmokeEmit);
    _dust.SetSize(_dust.GetSize() * EffectTuning::CannonSmokeSize, _dust.GetSourceSize());
    _dust.SetFades(EffectTuning::CannonSmokeGrowUp, 0.2f, EffectTuning::CannonSmokeFadeOut);
}

void Crater::SetMetalStrike(float smoke)
{
    if (_isSmoke || _isBlood || _isWater)
    {
        return;
    }
    // a thin grey haze off the metal, smaller than dust and drifting slowly up,
    // as much as `smoke` makes it
    _dust.SetColor(EffectTuning::MetalStrikeSmokeColor);
    _dust.SetAlpha(EffectTuning::MetalStrikeSmokeAlpha * smoke);
    _dust.SetSize(_dust.GetSize() * EffectTuning::MetalStrikeSmokeSize * (0.6f + 0.4f * smoke), _dust.GetSourceSize());
    _dust.SetSpeed(VUp * EffectTuning::MetalStrikeSmokeRise);
    _dust.SetClimbRate(0.0f, 0.0f, EffectTuning::MetalStrikeSmokeRise);
    _dust.SetFades(_dust.GetGrowUp(), _dust.GetFadeIn(), EffectTuning::MetalStrikeSmokeTime);
}

void Crater::Simulate(float deltaT, SimulationImportance prec)
{
    // consider: server-side simulation?
    if (prec > SimulateVisibleFar && !_scorched)
    {
        _delete = true;
        return;
    }
    if (_isBlood && !_bloodSprayed)
    {
        // drops sprayed out of the wound, mostly onwards along the bullet's path
        _bloodSprayed = true;
        for (int i = 0; i < EffectTuning::BloodDropCount; i++)
        {
            Vector3 random(GRandGen.RandomValue() * 2 - 1, GRandGen.RandomValue() * 2 - 1,
                           GRandGen.RandomValue() * 2 - 1);
            Vector3 dir = Direction() * EffectTuning::BloodDropForward + random;
            dir.Normalize();
            float speed = EffectTuning::BloodDropMinSpeed +
                          (EffectTuning::BloodDropMaxSpeed - EffectTuning::BloodDropMinSpeed) * GRandGen.RandomValue();
            _bloodDrops.SetSize(EffectTuning::BloodDropSize * (0.6f + 0.8f * GRandGen.RandomValue()));
            GLOB_WORLD->AddCloudlet(_bloodDrops.Drop(Position(), Speed() + dir * speed));
        }
    }
    if (_isSmoke)
    {
        _smoke1.Simulate(Position(), Speed(), deltaT, prec);
        _smoke2.Simulate(Position(), Speed(), deltaT, prec);
        _smoke3.Simulate(Position(), Speed(), deltaT, prec);
    }
    if (_dustTimeToLive > 0)
    {
        const float scale = 0.8;
        Vector3 up((GRandGen.RandomValue() * 6 * scale - 3 * scale) * _size, 10 * scale * _size,
                   (GRandGen.RandomValue() * 6 * scale - 3 * scale) * _size);
        float density = floatMax(_size, 0.02);
        _dustTimeToLive -= deltaT;
        if (!_isSmoke)
        {
            _dust.Simulate(Position(), Speed() + up, density, deltaT);
        }
        else
        {
            // a blast's dust thrown out along the ground
            const float angle = GRandGen.RandomValue() * 2 * H_PI;
            const Vector3 out(cosf(angle) * EffectTuning::BlastDustOutward, 0.5f,
                              sinf(angle) * EffectTuning::BlastDustOutward);
            _dust.Simulate(Position(), Speed() + out, density, deltaT);
        }
    }
    Smoke::Simulate(deltaT, prec);
}

LSError Crater::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    PARAM_CHECK(ar.Serialize("isSmoke", _isSmoke, 1, false))
    PARAM_CHECK(ar.Serialize("isBlood", _isBlood, 1, false))
    PARAM_CHECK(ar.Serialize("isWater", _isWater, 1, false))
    PARAM_CHECK(ar.Serialize("smoke", _smoke1, 1))
    PARAM_CHECK(ar.Serialize("smoke2", _smoke2, 1))
    PARAM_CHECK(ar.Serialize("smoke3", _smoke3, 1))
    PARAM_CHECK(ar.Serialize("dust", _dust, 1))
    PARAM_CHECK(ar.Serialize("size", _size, 1))
    PARAM_CHECK(ar.Serialize("dustTimeToLive", _dustTimeToLive, 1))
    return LSOK;
}

NetworkMessageType Crater::GetNMType(NetworkMessageClass cls) const
{
    switch (cls)
    {
        case NMCCreate:
            return NMTCreateCrater;
        case NMCUpdateDammage:
        case NMCUpdateGeneric:
            return NMTNone;
        default:
            return base::GetNMType(cls);
    }
}

class IndicesCreateCrater : public IndicesCreateVehicle
{
    typedef IndicesCreateVehicle base;

  public:
    int timeToLive;
    int size;
    int isSmoke;
    int isBlood;
    int isWater;
    int alpha;

    IndicesCreateCrater();
    NetworkMessageIndices* Clone() const override { return new IndicesCreateCrater; }
    void Scan(NetworkMessageFormatBase* format) override;
};

IndicesCreateCrater::IndicesCreateCrater()
{
    timeToLive = -1;
    size = -1;
    isSmoke = -1;
    isBlood = -1;
    isWater = -1;
    alpha = -1;
}

void IndicesCreateCrater::Scan(NetworkMessageFormatBase* format)
{
    base::Scan(format);

    SCAN(timeToLive)
    SCAN(size)
    SCAN(isSmoke)
    SCAN(isBlood)
    SCAN(isWater)
    SCAN(alpha)
}

} // namespace Poseidon
NetworkMessageIndices* GetIndicesCreateCrater()
{
    return new Poseidon::IndicesCreateCrater();
}
namespace Poseidon
{

NetworkMessageFormat& Crater::CreateFormat(NetworkMessageClass cls, NetworkMessageFormat& format)
{
    switch (cls)
    {
        case NMCCreate:
            base::CreateFormat(cls, format);
            format.Add("timeToLive", NDTFloat, NCTNone, DEFVALUE(float, 20), DOC_MSG("Time to live"));
            format.Add("size", NDTFloat, NCTNone, DEFVALUE(float, 1), DOC_MSG("Size"));
            format.Add("isSmoke", NDTBool, NCTNone, DEFVALUE(bool, true), DOC_MSG("Source of smoke"));
            format.Add("isBlood", NDTBool, NCTNone, DEFVALUE(bool, false), DOC_MSG("Source of blood"));
            format.Add("isWater", NDTBool, NCTNone, DEFVALUE(bool, false), DOC_MSG("Source of water"));
            format.Add("alpha", NDTFloat, NCTNone, DEFVALUE(float, 1), DOC_MSG("Transparency"));
            break;
        default:
            base::CreateFormat(cls, format);
            break;
    }
    return format;
}

TMError Crater::TransferMsg(NetworkMessageContext& ctx)
{
    switch (ctx.GetClass())
    {
        case NMCCreate:
            if (ctx.IsSending())
            {
                TMCHECK(base::TransferMsg(ctx))

                PoseidonAssert(dynamic_cast<const IndicesCreateCrater*>(ctx.GetIndices()))
                    const IndicesCreateCrater* indices = static_cast<const IndicesCreateCrater*>(ctx.GetIndices());

                ITRANSF(timeToLive)
                ITRANSF(size)
                ITRANSF(isSmoke)
                ITRANSF(isBlood)
                ITRANSF(isWater)
                ITRANSF(alpha)
            }
            break;
        default:
            TMCHECK(base::TransferMsg(ctx))
            break;
    }
    return TMOK;
}

Crater* Crater::CreateObject(NetworkMessageContext& ctx)
{
    Vehicle* veh = base::CreateObject(ctx);
    Crater* crater = dyn_cast<Crater>(veh);
    if (!crater)
    {
        return nullptr;
    }

    PoseidonAssert(dynamic_cast<const IndicesCreateCrater*>(ctx.GetIndices())) const IndicesCreateCrater* indices =
        static_cast<const IndicesCreateCrater*>(ctx.GetIndices());

    float timeToLive, size, alpha;
    bool smoke, blood, water;
    if (ctx.IdxTransfer(indices->timeToLive, timeToLive) != TMOK)
    {
        return nullptr;
    }
    if (ctx.IdxTransfer(indices->size, size) != TMOK)
    {
        return nullptr;
    }
    if (ctx.IdxTransfer(indices->isSmoke, smoke) != TMOK)
    {
        return nullptr;
    }
    if (ctx.IdxTransfer(indices->isBlood, blood) != TMOK)
    {
        return nullptr;
    }
    if (ctx.IdxTransfer(indices->isWater, water) != TMOK)
    {
        return nullptr;
    }
    if (ctx.IdxTransfer(indices->alpha, alpha) != TMOK)
    {
        return nullptr;
    }

    crater->SetTimeToLive(timeToLive);
    crater->_animationSpeed = 1.0 / timeToLive;
    crater->SetAlpha(alpha);
    crater->Init(timeToLive, size, smoke, blood, water);
    return crater;
}

DEFINE_FAST_ALLOCATOR(CraterOnVehicle)
DEFINE_CASTING(CraterOnVehicle)

CraterOnVehicle::CraterOnVehicle(LODShapeWithShadow* shape, VehicleNonAIType* type, float timeToLive, float size,
                                 Object* vehicle, Vector3Par position, Vector3Par direction)
    : Crater(shape, type, timeToLive, size, false, dyn_cast<VehicleWithBrain>(vehicle) != nullptr),
      AttachedOnVehicle(vehicle, position, direction)
{
    if (_vehicle != nullptr)
    {
        Matrix4 toWorld = _vehicle->WorldTransform();
        Matrix4 transf;
        transf.SetPosition(toWorld.FastTransform(_pos));
        transf.SetDirectionAndUp(toWorld.Rotate(_dir), toWorld.DirectionUp());
        Vehicle::SetTransform(transf);
    }
}

// used for serialization only
CraterOnVehicle::CraterOnVehicle(LODShapeWithShadow* shape, VehicleNonAIType* type)
    : Crater(shape, type), AttachedOnVehicle(nullptr, VZero, VForward)
{
    if (_vehicle != nullptr)
    {
        Matrix4 toWorld = _vehicle->WorldTransform();
        Matrix4 transf;
        transf.SetPosition(toWorld.FastTransform(_pos));
        transf.SetDirectionAndUp(toWorld.Rotate(_dir), toWorld.DirectionUp());
        Vehicle::SetTransform(transf);
    }
}

void CraterOnVehicle::UpdatePosition()
{
    if (_vehicle != nullptr)
    {
        Matrix4 toWorld = _vehicle->WorldTransform();
        Matrix4 transf;
        transf.SetPosition(toWorld.FastTransform(_pos));
        transf.SetDirectionAndUp(toWorld.Rotate(_dir), toWorld.DirectionUp());
        Move(transf);
    }
}

LSError CraterOnVehicle::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(AttachedOnVehicle::Serialize(ar))
    PARAM_CHECK(Crater::Serialize(ar))
    return LSOK;
}

NetworkMessageType CraterOnVehicle::GetNMType(NetworkMessageClass cls) const
{
    switch (cls)
    {
        case NMCCreate:
            return NMTCreateCraterOnVehicle;
        default:
            return base::GetNMType(cls);
    }
}

class IndicesCreateCraterOnVehicle : public IndicesCreateCrater
{
    typedef IndicesCreateCrater base;

  public:
    int vehicle;
    int pos;
    int dir;

    IndicesCreateCraterOnVehicle();
    NetworkMessageIndices* Clone() const override { return new IndicesCreateCraterOnVehicle; }
    void Scan(NetworkMessageFormatBase* format) override;
};

IndicesCreateCraterOnVehicle::IndicesCreateCraterOnVehicle()
{
    vehicle = -1;
    pos = -1;
    dir = -1;
}

void IndicesCreateCraterOnVehicle::Scan(NetworkMessageFormatBase* format)
{
    base::Scan(format);

    SCAN(vehicle)
    SCAN(pos)
    SCAN(dir)
}

} // namespace Poseidon
NetworkMessageIndices* GetIndicesCreateCraterOnVehicle()
{
    return new Poseidon::IndicesCreateCraterOnVehicle();
}
namespace Poseidon
{

NetworkMessageFormat& CraterOnVehicle::CreateFormat(NetworkMessageClass cls, NetworkMessageFormat& format)
{
    switch (cls)
    {
        case NMCCreate:
            base::CreateFormat(cls, format);
            format.Add("vehicle", NDTRef, NCTNone, DEFVALUENULL, DOC_MSG("Attached vehicle (where this crater is)"));
            format.Add("pos", NDTVector, NCTNone, DEFVALUE(Vector3, VZero), DOC_MSG("Position on vehicle"));
            format.Add("dir", NDTVector, NCTNone, DEFVALUE(Vector3, VUp), DOC_MSG("Orientation on vehicle"));
            break;
        default:
            base::CreateFormat(cls, format);
            break;
    }
    return format;
}

TMError CraterOnVehicle::TransferMsg(NetworkMessageContext& ctx)
{
    switch (ctx.GetClass())
    {
        case NMCCreate:
            if (ctx.IsSending())
            {
                TMCHECK(base::TransferMsg(ctx))
            }
            {
                PoseidonAssert(dynamic_cast<const IndicesCreateCraterOnVehicle*>(ctx.GetIndices()))
                    const IndicesCreateCraterOnVehicle* indices =
                        static_cast<const IndicesCreateCraterOnVehicle*>(ctx.GetIndices());

                ITRANSF_REF(vehicle)
                ITRANSF(pos)
                ITRANSF(dir)
            }
            break;
        default:
            TMCHECK(base::TransferMsg(ctx))
            break;
    }
    return TMOK;
}

CraterOnVehicle* CraterOnVehicle::CreateObject(NetworkMessageContext& ctx)
{
    base* veh = base::CreateObject(ctx);
    CraterOnVehicle* crater = dyn_cast<CraterOnVehicle>(veh);
    if (!crater)
    {
        return nullptr;
    }

    if (crater->TransferMsg(ctx) != TMOK)
    {
        return nullptr;
    }
    return crater;
}

DEFINE_FAST_ALLOCATOR(Slop)
DEFINE_CASTING(Slop)

Slop::Slop(LODShapeWithShadow* shape, VehicleNonAIType* type, const Matrix4& trans, float timeToLive, float size)
    : Smoke(shape, type, timeToLive, timeToLive)
{
    _growSize = 0;
    _origTransform = trans;

    Init(timeToLive, size);
}

void Slop::Init(float timeToLive, float size)
{
    float fadeIn = 0;
    float fadeOut = 0.25 * timeToLive;
    SetFades(fadeIn, fadeOut);

    float growUp = 0.11 * timeToLive;
    SetGrowUp(growUp, size);

    SetTimeToLive(timeToLive - fadeIn - fadeOut);
}

void Slop::Simulate(float deltaT, SimulationImportance prec)
{
    _animation += deltaT * _animationSpeed;
    if (_animation >= 1.0)
    {
        _animation = 1.0;
    }

    if (_growUpTime > 0)
    {
        _growSize = 1 - _growUpTime * _growUpInv;
        _growUpTime -= deltaT;
    }
    else
    {
        _growSize = 1;
    }

    float scale = _growSize * _size;
    saturateMax(scale, 0.1);

    Matrix4 trans;
    trans.SetOrientation(_origTransform.Orientation() * scale);
    trans.SetPosition(_origTransform.Position());
    SetTransform(trans);

    if (_fadeInTime > 0)
    {
        _fadeValue = 1 - _fadeInTime * _fadeInInv;
        _fadeInTime -= deltaT;
    }
    else if (_timeToLive > 0)
    {
        _fadeValue = 1.0;
        _timeToLive -= deltaT;
    }
    else if (_fadeOutTime > 0)
    {
        _fadeValue = _fadeOutTime * _fadeOutInv;
        _fadeOutTime -= deltaT;
        _firstLoop = false; // if fading is valid, we never wait for loop
    }
    else
    {
        if (_firstLoop)
        {
            _fadeValue = 1;
        }
        else
        {
            _fadeValue = 0;
            _invisible = true;
            _delete = true;
        }
    }
    int alpha255 = toIntFloor(_alpha * _fadeValue * 255);
    saturate(alpha255, 0, 255);
    _constantColor = PackedColorRGB(_constantColor, alpha255);

    Entity::Simulate(deltaT, prec);
}

DEFINE_FAST_ALLOCATOR(Explosion)

// Lazy initialization to avoid SIOF
static const RStringB& GetExplosionName()
{
    static const RStringB ExplosionName = "Explosion";
    return ExplosionName;
}

Explosion::Explosion(LODShapeWithShadow* shape, Vehicle* owner, float duration)
    : Vehicle(nullptr, VehicleTypes.New(GetExplosionName()), -1), _soundDone(false), _exSize(duration), _owner(owner)
{
    SetSimulationPrecision(1.0 / 5);
    float coef = (1.0 / 0.6) * _exSize;
    float invCoef = 1.0 / coef;
    _fire.Load(Pars >> "CfgCloudlets" >> "Explosion");
    _fire.SetSize(_fire.GetSize(), coef * _fire.GetSourceSize());
    _fire.SetInterval(Square(invCoef) * _fire.GetInterval());
    // a very brief, irregular flash; below the smallest shell's (a cannon's),
    // smaller in proportion
    EffectTuning::TuneBlastFlash(_fire);
    const float small = floatMin(_exSize / EffectTuning::BlastFlashFullSize, 1.0f);
    _fire.SetSize(_fire.GetSize() * small, _fire.GetSourceSize());
    _fire.Start(duration * 0.05 * EffectTuning::BlastFlashTime);
    _minLightTime = EffectTuning::BlastFlashLight;
}

Explosion::~Explosion() = default;

void Explosion::Simulate(float deltaT, SimulationImportance prec)
{
    _minLightTime -= deltaT;

    // the core's size: from half the largest to the largest
    const float coreSize = _fire.GetSize() * EffectTuning::BlastCoreSize * (0.5f + 0.5f * floatMin(_exSize, 1.0f));
    if (!_coreDone)
    {
        // the flash lifted clear of the ground, its core at the blast point
        _coreDone = true;
        Vector3 pos = Position();
        const float minY = GLandscape->RoadSurfaceY(pos[0], pos[2]) + EffectTuning::BlastFlashLift * coreSize;
        if (pos[1] < minY)
        {
            pos[1] = minY;
            Move(pos);
        }
        if (prec <= SimulateInvisibleNear)
        {
            const float duration = _fire.GetDuration(), animPeriod = _fire.GetAnimPeriod();
            const float growUp = _fire.GetGrowUp(), fadeIn = _fire.GetFadeIn(), fadeOut = _fire.GetFadeOut();
            const Color tint = _fire.GetColor();
            _fire.SetTimes(EffectTuning::BlastCoreDuration, animPeriod);
            _fire.SetFades(growUp, fadeIn, EffectTuning::BlastCoreFadeOut);
            _fire.SetTemperatures(EffectTuning::BlastCoreInitT, EffectTuning::BlastCoreDeltaT);
            _fire.SetColor(EffectTuning::BlastCoreTint);
            Cloudlet* core = _fire.Drop(pos, Speed());
            core->SetGrowUp(growUp, coreSize);
            // the blast's hot air: a wide shimmer for a second or two (HeatHaze.hpp)
            {
                const float at[3] = {pos.X(), pos.Y(), pos.Z()};
                Poseidon::HeatHaze::AddBlast(at, std::clamp(coreSize * 1.6f, 1.0f, 18.0f), 1.0f,
                                             1.2f + 0.8f * floatMin(_exSize, 2.0f), Glob.time.toFloat());
            }
            if (_big) // (a heavy shell's)
            {
                // its shockwave spreading out, its halo with it (HeatHaze: graphics'
                // own, not BlastHalo; Yev 12-19)
                const float at[3] = {pos.X(), pos.Y(), pos.Z()};
                Poseidon::HeatHaze::AddShock(at, 18.0f + 14.0f * floatMin(_exSize, 1.5f), 0.85f, Glob.time.toFloat());
                // (its fire and smoke standing on the ground where it burst, or up where it did)
                const float ground = GLandscape->RoadSurfaceY(pos[0], pos[2]);
                AnchoredBlast(pos[1] - ground < 2 * coreSize ? Vector3(pos[0], ground - 0.3f, pos[2]) : pos,
                              EffectTuning::ShellBlastSize * (9 + 9 * floatMin(_exSize, 1.5f)), EffectTuning::ShellBlastTime,
                              pos[1] - ground < 2 * coreSize);
            }
            GLOB_WORLD->AddCloudlet(core);
            _fire.SetTimes(duration, animPeriod);
            _fire.SetFades(growUp, fadeIn, fadeOut);
            _fire.SetTemperatures(EffectTuning::FireInitT, EffectTuning::FireDeltaT);
            _fire.SetColor(tint);
        }
        else if (_big)
        {
            // (far off: no fire or smoke, but its shockwave still seen, Yev 12-19)
            const float at[3] = {pos.X(), pos.Y(), pos.Z()};
            Poseidon::HeatHaze::AddShock(at, 18.0f + 14.0f * floatMin(_exSize, 1.5f), 0.85f, Glob.time.toFloat());
        }
    }

    if (prec > SimulateInvisibleNear)
    {
        _delete = true;
    }
    else
    {
        if (_fire.Active())
        {
            _fire.Simulate(Position(), Speed(), _exSize * 0.7, deltaT);
        }
        if (!_fire.Active() && _minLightTime <= 0)
        {
            _delete = true;
        }
    }

    if (_delete || !_fire.Active())
    {
        if (GLOB_WORLD->CameraOn() == this && _owner != nullptr)
        {
            GLOB_WORLD->SwitchCameraTo(_owner, GLOB_WORLD->GetCameraType());
        }
    }

    if ((_fire.Active() || _minLightTime > 0) && prec <= SimulateInvisibleNear && (ENGINE_CONFIG.lights & LIGHT_EXPLO))
    {
        if (!_light)
        {
            _light = new LightPoint(HBlack, HBlack);
            GLOB_SCENE->AddLight(_light);
        }
        if (_light)
        {
            const float* c = EffectTuning::FlashLightColor;
            const Color col(c[0], c[1], c[2]);
            _light->SetPosition(Position() + VUp * 0.5f);
            _light->SetDiffuse(col * 1.4f);
            _light->SetAmbient(col * 0.25f);
            // its reach in metres, growing with the explosion (stock: 800 m x its size)
            const float radius = floatMin(EffectTuning::BlastLightRadiusMin + EffectTuning::BlastLightRadiusPerSize * _exSize,
                                          EffectTuning::BlastLightRadiusMax);
            _light->SetBrightness(radius * (1.0f / 50));
            _light->SetDayStrength(EffectTuning::BlastLightDay);
        }
    }
    else
    {
        _light.Free();
    }
}

void Explosion::Sound(bool inside, float deltaT) {}

LSError Explosion::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(base::Serialize(ar))
    PARAM_CHECK(ar.Serialize("_fire", _fire, 1))
    PARAM_CHECK(ar.Serialize("_soundDone", _soundDone, 1))
    /* Note: ?? serialize
    float _exSize;
    Ref<LightPoint> _light;
    OLink<Vehicle> _owner; // who owned the shot
    */
    return LSOK;
}

NetworkMessageType Explosion::GetNMType(NetworkMessageClass cls) const
{
    switch (cls)
    {
        case NMCCreate:
            return NMTCreateExplosion;
        case NMCUpdateGeneric:
        case NMCUpdateDammage:
            return NMTNone;
        default:
            return base::GetNMType(cls);
    }
}

class IndicesCreateExplosion : public IndicesCreateVehicle
{
    typedef IndicesCreateVehicle base;

  public:
    int owner;
    int duration;

    IndicesCreateExplosion();
    NetworkMessageIndices* Clone() const override { return new IndicesCreateExplosion; }
    void Scan(NetworkMessageFormatBase* format) override;
};

IndicesCreateExplosion::IndicesCreateExplosion()
{
    owner = -1;
    duration = -1;
}

void IndicesCreateExplosion::Scan(NetworkMessageFormatBase* format)
{
    base::Scan(format);

    SCAN(owner)
    SCAN(duration)
}

} // namespace Poseidon
NetworkMessageIndices* GetIndicesCreateExplosion()
{
    return new Poseidon::IndicesCreateExplosion();
}
namespace Poseidon
{

NetworkMessageFormat& Explosion::CreateFormat(NetworkMessageClass cls, NetworkMessageFormat& format)
{
    switch (cls)
    {
        case NMCCreate:
            base::CreateFormat(cls, format);
            format.Add("owner", NDTRef, NCTNone, DEFVALUENULL, DOC_MSG("Who is responsible for explosion"));
            format.Add("duration", NDTFloat, NCTNone, DEFVALUE(float, 1), DOC_MSG("Duration of explosion"));
            break;
        default:
            base::CreateFormat(cls, format);
            break;
    }
    return format;
}

TMError Explosion::TransferMsg(NetworkMessageContext& ctx)
{
    switch (ctx.GetClass())
    {
        case NMCCreate:
            if (ctx.IsSending())
            {
                TMCHECK(base::TransferMsg(ctx))

                PoseidonAssert(dynamic_cast<const IndicesCreateExplosion*>(ctx.GetIndices()))
                    const IndicesCreateExplosion* indices =
                        static_cast<const IndicesCreateExplosion*>(ctx.GetIndices());

                ITRANSF_REF(owner)
                TMCHECK(ctx.IdxTransfer(indices->duration, _exSize))
            }
            break;
        default:
            TMCHECK(base::TransferMsg(ctx))
            break;
    }
    return TMOK;
}

Explosion* Explosion::CreateObject(NetworkMessageContext& ctx)
{
    base* veh = base::CreateObject(ctx);
    Explosion* explosion = dyn_cast<Explosion>(veh);
    if (!explosion)
    {
        return nullptr;
    }

    PoseidonAssert(dynamic_cast<const IndicesCreateExplosion*>(ctx.GetIndices()))
        const IndicesCreateExplosion* indices = static_cast<const IndicesCreateExplosion*>(ctx.GetIndices());

    float duration;
    if (ctx.IdxTransferRef(indices->owner, explosion->_owner) != TMOK)
    {
        return nullptr;
    }
    if (ctx.IdxTransfer(indices->duration, duration) != TMOK)
    {
        return nullptr;
    }
    explosion->_exSize = duration;
    float invDuration = 1.0 / duration;
    explosion->_fire.SetSize(explosion->_fire.GetSize(), duration * explosion->_fire.GetSourceSize());
    explosion->_fire.SetInterval(Square(invDuration) * explosion->_fire.GetInterval());
    explosion->_fire.Start(duration * 0.05);
    return explosion;
}

RString GetString(const ParamEntry& cls, const char* name);

DEFINE_FAST_ALLOCATOR(CParticle)

CParticle::CParticle(LODShapeWithShadow* Shape, RString AnimationName, EParticleType PType, float TimerPeriod,
                     float LifeTime, Vector3Par Position, Vector3Par MoveVelocity, float RotationVelocity, float Weight,
                     float Volume, float Rubbing, AutoArray<float> Size, AutoArray<Color> PColor,
                     AutoArray<float> AnimationPhase, float RandomDirectionPeriod, float RandomDirectionIntensity,
                     RString OnTimerScript, RString BeforeDestroyScript)
    : Vehicle(Shape, SmokeType(), -1)
{
    // Create random orientation
    Matrix3 RX;
    RX.SetRotationX(((float)rand() / RAND_MAX) * 2.0f * H_PI);
    Matrix3 RY;
    RY.SetRotationY(((float)rand() / RAND_MAX) * 2.0f * H_PI);
    Matrix3 RZ;
    RZ.SetRotationZ(((float)rand() / RAND_MAX) * 2.0f * H_PI);
    Matrix3 Orientation = RZ * RY * RX;

    // Create random axis to rotate around
    Vector3 Dir(((float)rand()) / RAND_MAX, ((float)rand()) / RAND_MAX, ((float)rand()) / RAND_MAX);
    Vector3 Up;
    // The unlikely case - all 3 scalars are set to 0 - we will take a x axis (or anything else)
    if ((Dir[0] == 0.0f) && (Dir[1] == 0.0f) && (Dir[2] == 0.0f))
    {
        Dir[0] = 1.0f;
        Up = Vector3(0.0f, 1.0f, 0.0f);
    }
    else
    {
        Up = Dir.CrossProduct(Vector3(1.0f, 0.0f, 0.0f));
        // The unlikely case - Up lies on the x axis - we will use y axis for the scalar product (or anything else)
        if ((Up[0] == 0.0f) && (Up[1] == 0.0f) && (Up[2] == 0.0f))
        {
            Up = Dir.CrossProduct(Vector3(0.0f, 1.0f, 0.0f));
        }
    }
    Matrix3 RotOrientation0;
    RotOrientation0.SetDirectionAndUp(Dir, Up);
    _InvRotOrientation0 = RotOrientation0.InverseRotation();
    _RotOrientation0_m_Orientation = RotOrientation0 * Orientation;

    // Assign values
    _Type = PType;
    _TimerPeriod = TimerPeriod;
    _Lifetime = LifeTime;
    _Position = Position;
    _MoveVelocity = MoveVelocity;
    _RotationVelocity = RotationVelocity;
    _Weight = Weight;
    _Volume = Volume;
    _Rubbing = Rubbing;
    _Size = Size;
    _Color = PColor;
    _AnimationPhase = AnimationPhase;
    _RandomDirectionPeriod = RandomDirectionPeriod;
    _RandomDirectionIntensity = RandomDirectionIntensity;
    _OnTimerScript = OnTimerScript;
    _BeforeDestroyScript = BeforeDestroyScript;

    // Animation
    if (AnimationName.GetLength() > 0)
    {
        _Skeleton = new Skeleton();
        AnimationRTName Name;
        Name.name = GetAnimationName(AnimationName);
        Name.skeleton = _Skeleton;
        _Animation = new AnimationRT(Name, false);
        _Animation->Prepare(_shape, _Skeleton, _Weights, false);
    }

    // Alpha setting
    const int cloudletSpec = ClampU | ClampV | NoZWrite | IsAlpha | IsAlphaFog | NoShadow | IsColored;
    Shape->OrSpecial(cloudletSpec);

    // Initialize rest of the values
    _Age = 0.0f;
    _Rotation = 0.0f;
    _LastOnTimerScriptCalling = 0.0f;
}

CParticle::~CParticle() = default;

void CParticle::Simulate(float deltaT, SimulationImportance prec)
{
    float ShrinkedAge = _Age / _Lifetime;

    // --- Update age and return in case it exceeded lifetime. ---
    _Age += deltaT;
    if (_Age > _Lifetime)
    {
        // BeforeDestroy script calling
        if (_BeforeDestroyScript != RString(""))
        {
            // Create parameters of the script
            GameArrayType GA(3);
            GA.Resize(3);
            GA[0] = _Position[0];
            GA[1] = _Position[2];
            GA[2] = _Position[1] - GLandscape->SurfaceYAboveWater(_Position.X(), _Position.Z());
            GameValue GV(GA);
            // Create a instance of the script and call it
            Script* script = new Script(_BeforeDestroyScript, GV);
            GWorld->AddScript(script);
        }
        SetDelete();
        return;
    }

    // --- OnTimer script calling ---
    float Age_Minus_TimerPeriod = _Age - _TimerPeriod;
    while (_LastOnTimerScriptCalling < Age_Minus_TimerPeriod)
    {
        if (_OnTimerScript != RString(""))
        {
            // Create parameters of the script
            GameArrayType GA(3);
            GA.Resize(3);
            GA[0] = _Position[0];
            GA[1] = _Position[2];
            GA[2] = _Position[1] - GLandscape->SurfaceYAboveWater(_Position.X(), _Position.Z());
            GameValue GV(GA);
            // Create a instance of the script and call it
            Script* script = new Script(_OnTimerScript, GV);
            GWorld->AddScript(script);
        }
        _LastOnTimerScriptCalling += _TimerPeriod;
    }

    // --- Update position ---
    Vector3 MoveVelocity = _MoveVelocity;
    // Gravity
    MoveVelocity += Vector3(0.0f, -9.81f * deltaT, 0.0f);
    // Wind and rubbing
    Vector3 WindVelocity = GLandscape->GetWind();
    Vector3 WindMoveVelocity = (WindVelocity - _MoveVelocity);
    MoveVelocity += ((WindMoveVelocity * WindMoveVelocity.Size() * _Rubbing) / (_Weight + 1)) * deltaT;
    // Lift vector using lift force
    MoveVelocity += Vector3(0.0f, (_Volume * 9.81f * 1.275 / _Weight) * deltaT, 0.0f);
    // Random value
    if (((float)rand() / RAND_MAX) < (deltaT / _RandomDirectionPeriod))
    {
        float RIntensity = _RandomDirectionIntensity;
        MoveVelocity[0] += ((float)rand() / RAND_MAX) * RIntensity * 2 - RIntensity;
        MoveVelocity[1] += ((float)rand() / RAND_MAX) * RIntensity * 2 - RIntensity;
        MoveVelocity[2] += ((float)rand() / RAND_MAX) * RIntensity * 2 - RIntensity;
    }
    // Update position
    _Position += MoveVelocity * deltaT;
    _MoveVelocity = MoveVelocity;

    // --- Update orientation ---
    float RotationVelocity = _RotationVelocity;
    // Rubbing and weight
    RotationVelocity += (-RotationVelocity * _Rubbing / (_Weight + 1)) * deltaT;
    // Update rotation
    _Rotation += RotationVelocity * deltaT;
    _RotationVelocity = RotationVelocity;
    // Rotation
    Matrix3 RotZ;
    RotZ.SetRotationZ(_Rotation * 2 * H_PI);
    Matrix3 Orientation = _RotOrientation0_m_Orientation * RotZ * _InvRotOrientation0;

    // Size
    float AuxFloat;
    AA_GETVALUELINEAR(_Size, ShrinkedAge, AuxFloat);

    // --- Apply all transformations ---
    Matrix4 Trans;
    Trans.SetIdentity();
    Trans.SetOrientation(Orientation * AuxFloat);
    Trans.SetPosition(_Position);
    SetTransform(Trans);

    // --- Set color ---
    Color AuxColor;
    AA_GETVALUELINEAR(_Color, ShrinkedAge, AuxColor);
    _constantColor = PackedColor(AuxColor);
}

bool CParticle::IsAnimated(int level) const
{
    return true;
}

bool CParticle::IsAnimatedShadow(int level) const
{
    return true;
}

void CParticle::Animate(int level)
{
    // Get phase
    float Phase;
    AA_GETVALUELINEAR(_AnimationPhase, _Age / _Lifetime, Phase);
    // animate all animated textures
    Shape* shape = _shape->Level(level);
    if (!shape)
    {
        return;
    }
    if (shape->NFaces() <= 0)
    {
        return;
    }
    // normal smoke is single-LOD single face object
    Offset beg = shape->BeginFaces();
    Offset end = shape->EndFaces();
    for (Offset o = beg; o < end; shape->NextFace(o))
    {
        Poly& face = shape->Face(o);
        if (face.Special() & ::IsAnimated)
        {
            face.AnimateTexture(Phase);
        }
    }

    if (_Animation)
    {
        _Animation->Apply(_Weights, _shape, level, Phase);
    }
}

void CParticle::Deanimate(int level)
{
    // unanimated smoke is nonsense and should never exist

    if (_Animation)
    {
        _Animation->Apply(_Weights, _shape, level, 0);
    }
}

void CParticle::Draw(int level, ClipFlags clipFlags, const FrameBase& frame)
{
    PoseidonAssert(level != LOD_INVISIBLE);
    switch (_Type)
    {
        case PT_Billboard:
            DrawDecal(level, clipFlags, frame);
            break;
        case PT_SpaceObject:
            base::Draw(level, clipFlags, frame);
            break;
    }
}

bool GetVector3(Vector3& ret, GameValuePar oper)
{
    const GameArrayType& Array = oper;
    if (Array.Size() != 3)
    {
        return false;
    }
    if (Array[0].GetType() != GameScalar || Array[1].GetType() != GameScalar || Array[2].GetType() != GameScalar)
    {
        return false;
    }
    ret[0] = Array[0];
    ret[1] = Array[2];
    ret[2] = Array[1];
    return true;
}

bool GetColor(Color& ret, GameValuePar oper)
{
    const GameArrayType& Array = oper;
    if (Array.Size() != 4)
    {
        return false;
    }
    if (Array[0].GetType() != GameScalar || Array[1].GetType() != GameScalar || Array[2].GetType() != GameScalar ||
        Array[3].GetType() != GameScalar)
    {
        return false;
    }
    ret = ColorP(Array[0], Array[1], Array[2], Array[3]);
    return true;
}

bool IsParticleDropArgumentCountSupported(int count)
{
    return count == 18 || count == 19;
}

GameValue ParticleDrop(const GameState* state, GameValuePar oper1)
{
    // GetPos is the global ::GetPos (declared at file scope above).

    const GameArrayType& Array = oper1;

    // In case number of parameters doesn't match required number.
    if (!IsParticleDropArgumentCountSupported(Array.Size()))
    {
        state->SetError(EvalDim, Array.Size(), 19);
        return GameValue();
    }

    // Match the required types of parameters and get its values

    // ShapeName
    if (Array[0].GetType() != GameString)
    {
        state->TypeError(GameString, Array[0].GetType());
        return GameValue();
    }

    // AnimationName
    if (Array[1].GetType() != GameString)
    {
        state->TypeError(GameString, Array[1].GetType());
        return GameValue();
    }

    // _Type
    if (Array[2].GetType() != GameString)
    {
        state->TypeError(GameString, Array[2].GetType());
        return GameValue();
    }
    EParticleType ParticleType;
    RString STRPT = Array[2];
    if (STRPT == RString("Billboard"))
    {
        ParticleType = PT_Billboard;
    }
    else if (STRPT == RString("SpaceObject"))
    {
        ParticleType = PT_SpaceObject;
    }
    else
    {
        state->SetError(EvalGen);
        return GameValue();
    }

    // _TimerPeriod
    if (Array[3].GetType() != GameScalar)
    {
        state->TypeError(GameScalar, Array[3].GetType());
        return GameValue();
    }

    // _LifeTime
    if (Array[4].GetType() != GameScalar)
    {
        state->TypeError(GameScalar, Array[4].GetType());
        return GameValue();
    }

    // _MoveVelocity
    if (Array[6].GetType() != GameArray)
    {
        state->TypeError(GameArray, Array[6].GetType());
        return GameValue();
    }
    Vector3 MoveVelocity;
    if (!GetVector3(MoveVelocity, Array[6]))
    {
        state->SetError(EvalGen);
        return GameValue();
    }

    // _RotationVelocity
    if (Array[7].GetType() != GameScalar)
    {
        state->TypeError(GameScalar, Array[7].GetType());
        return GameValue();
    }

    // _Weight
    if (Array[8].GetType() != GameScalar)
    {
        state->TypeError(GameScalar, Array[8].GetType());
        return GameValue();
    }

    // _Volume
    if (Array[9].GetType() != GameScalar)
    {
        state->TypeError(GameScalar, Array[9].GetType());
        return GameValue();
    }

    // _Rubbing
    if (Array[10].GetType() != GameScalar)
    {
        state->TypeError(GameScalar, Array[10].GetType());
        return GameValue();
    }

    // _Size
    if (Array[11].GetType() != GameArray)
    {
        state->TypeError(GameArray, Array[11].GetType());
        return GameValue();
    }
    const GameArrayType& ArraySize = Array[11];
    AutoArray<float> Size(ArraySize.Size());
    Size.Resize(ArraySize.Size());
    for (int i = 0; i < ArraySize.Size(); i++)
    {
        if (ArraySize[i].GetType() != GameScalar)
        {
            state->TypeError(GameScalar, ArraySize[i].GetType());
            return GameValue();
        }
        Size[i] = ArraySize[i];
    }

    // _Color
    if (Array[12].GetType() != GameArray)
    {
        state->TypeError(GameArray, Array[12].GetType());
        return GameValue();
    }
    const GameArrayType& ArrayColor = Array[12];
    AutoArray<Color> PColor(ArrayColor.Size());
    PColor.Resize(ArrayColor.Size());
    for (int i = 0; i < ArrayColor.Size(); i++)
    {
        if (ArrayColor[i].GetType() != GameArray)
        {
            state->TypeError(GameArray, ArrayColor[i].GetType());
            return GameValue();
        }
        Color AuxColor;
        if (!GetColor(AuxColor, ArrayColor[i]))
        {
            state->SetError(EvalGen);
            return GameValue();
        }
        PColor[i] = AuxColor;
    }

    // _AnimationPhase
    if (Array[13].GetType() != GameArray)
    {
        state->TypeError(GameArray, Array[13].GetType());
        return GameValue();
    }
    const GameArrayType& ArrayAnimationPhase = Array[13];
    AutoArray<float> AnimationPhase(ArrayAnimationPhase.Size());
    AnimationPhase.Resize(ArrayAnimationPhase.Size());
    for (int i = 0; i < ArrayAnimationPhase.Size(); i++)
    {
        if (ArrayAnimationPhase[i].GetType() != GameScalar)
        {
            state->TypeError(GameScalar, ArrayAnimationPhase[i].GetType());
            return GameValue();
        }
        AnimationPhase[i] = ArrayAnimationPhase[i];
    }

    // _RandomDirectionPeriod
    if (Array[14].GetType() != GameScalar)
    {
        state->TypeError(GameScalar, Array[14].GetType());
        return GameValue();
    }

    // _RandomDirectionIntensity
    if (Array[15].GetType() != GameScalar)
    {
        state->TypeError(GameScalar, Array[15].GetType());
        return GameValue();
    }

    // OnTimer
    if (Array[16].GetType() != GameString)
    {
        state->TypeError(GameString, Array[16].GetType());
        return GameValue();
    }

    // BeforeDestroy
    if (Array[17].GetType() != GameString)
    {
        state->TypeError(GameString, Array[17].GetType());
        return GameValue();
    }

    // Object
    Vector3 Position;
    if (Array.Size() == 19 && Array[18].GetType() == GameObject)
    {
        const Object* pObject = static_cast<GameDataObject*>(Array[18].GetData())->GetObject();
        if (pObject == nullptr)
        {
            return GameValue();
        }
        if (Array[5].GetType() == GameArray)
        {
            if (!GetVector3(Position, Array[5]))
            {
                state->SetError(EvalGen);
                return GameValue();
            }
        }
        else if (Array[5].GetType() == GameString)
        {
            RString sPosition;
            sPosition = Array[5];
            Position = pObject->GetShape()->MemoryPoint(sPosition);
        }
        else
        {
            state->TypeError(GameArray, Array[5].GetType());
            return GameValue();
        }
        Position = pObject->PositionModelToWorld(Position);
        MoveVelocity = pObject->DirectionModelToWorld(MoveVelocity);
    }
    else
    {
        // In case there is no object assigned and position reference is not an array...
        if (Array[5].GetType() != GameArray)
        {
            state->TypeError(GameArray, Array[5].GetType());
            return GameValue();
        }
        else
        {
            if (!GetVector3(Position, Array[5]))
            {
                state->SetError(EvalGen);
                return GameValue();
            }
        }
    }

    LODShapeWithShadow* shape = Shapes.New(GetShapeName(Array[0]), false, false);
    if (shape)
    {
        CParticle* Particle = new CParticle(shape, Array[1], ParticleType, Array[3], Array[4], Position, MoveVelocity,
                                            Array[7], Array[8], Array[9], Array[10], Size, PColor, AnimationPhase,
                                            Array[14], Array[15], Array[16], Array[17]);
        GLOB_WORLD->AddCloudlet(Particle);
    }

    return GameValue();
}
} // namespace Poseidon

SmokeSourceVehicle::~SmokeSourceVehicle() {}
