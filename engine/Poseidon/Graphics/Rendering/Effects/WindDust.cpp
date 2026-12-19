#include <Poseidon/Graphics/Rendering/Effects/WindDust.hpp>

#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/Season.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/World.hpp>

#include <cmath>
#include <cstdlib>

namespace Poseidon
{
Color GroundDustColor(Vector3Par pos);

namespace WindDust
{
namespace
{
constexpr int Gusts = 3;            // at once, at most
constexpr float Nearest = 12, Farthest = 85; // m from the eye

struct Gust
{
    Vector3 pos = VZero;
    float left = 0; // s it goes on lifting
    float next = 0;
};
Gust GGusts[Gusts];
float GNext = 3, GSinceRain = DryAfter, GLast = 0;

// How readily the ground at `pos` gives dust: bare earth, sand and tracks do, grass hardly.
float Bare(Vector3Par pos)
{
    Texture* texture = nullptr;
    GLandscape->RoadSurfaceY(pos.X(), pos.Z(), nullptr, nullptr, &texture);
    if (!texture)
    {
        return 0.5f;
    }
    const Color ground = texture->GetColor();
    return std::clamp(0.35f + (ground.R() * 1.03f - ground.G()) * 6, 0.2f, 1.0f);
}

void Drop(CloudletSource& source, Vector3Par pos, Vector3Par wind, float lifted, bool snow)
{
    source.SetColor(snow ? Color(0.93f, 0.95f, 0.98f) : GroundDustColor(pos) * 1.1f);
    source.SetSize(3.5f + 4.0f * GRandGen.RandomValue());
    source.SetAlpha((snow ? 0.13f : 0.10f) * (0.5f + 0.5f * lifted));
    const float share = 0.45f + 0.25f * GRandGen.RandomValue();
    Cloudlet* puff = source.Drop(pos, wind * share + VUp * (0.15f + 0.35f * GRandGen.RandomValue()));
    puff->SetExact(true); // (few already: not thinned out)
    GLOB_WORLD->AddCloudlet(puff);
}
} // namespace

void Simulate(float deltaT)
{
    static const bool off = std::getenv("GHOSTPOINT_NO_WIND_DUST") != nullptr;
    if (off || !GLandscape || !GLOB_WORLD || !GScene || !GScene->GetCamera() || deltaT <= 0)
    {
        return;
    }
    const float now = Glob.time.toFloat();
    if (now < GLast) // (another mission, an earlier save)
    {
        GSinceRain = DryAfter;
        for (Gust& gust : GGusts)
        {
            gust.left = 0;
        }
    }
    GLast = now;
    const float rain = GLandscape->GetRainDensity();
    GSinceRain = rain > 0.02f ? 0 : GSinceRain + deltaT;
    Vector3 wind = GLandscape->GetWind();
    wind[1] = 0;
    const float speed = wind.Size();
    const SeasonState& season = Season();
    const bool snow = season.snow > 0.15f;
    const float lifted = Lifted(speed, rain, GSinceRain, season.snow,
                                std::max({season.melt, season.meltWet, season.persistPuddles}));
    if (lifted <= 0 || speed < 0.1f)
    {
        return;
    }
    static CloudletSource* source = nullptr;
    if (!source)
    {
        source = new CloudletSource(); // (never freed, like the other effects' sources)
        source->Load(Pars >> "CfgCloudlets" >> "Explosion");
        source->SetShape(GLOB_SCENE->Preloaded(CloudletBasic));
        source->ResetTemperatureTable();
        source->SetTimes(2.5f, 0.5f);
        source->SetFades(0.6f, 0.9f, 3.0f);
        source->SetGrowFrom(0.5f);
        source->SetClimbRate(0.0f, -0.2f, 0.6f);
    }
    const Vector3 ahead = wind * (1 / speed);
    const Vector3 eye = GScene->GetCamera()->Position();
    GNext -= deltaT * (0.3f + 0.7f * lifted);
    if (GNext <= 0)
    {
        GNext = 1.5f + 5.0f * GRandGen.RandomValue();
        for (Gust& gust : GGusts)
        {
            if (gust.left > 0)
            {
                continue;
            }
            // (as often as not where he looks)
            const Vector3 look = GScene->GetCamera()->Direction();
            const float looking = std::atan2(look.X(), look.Z());
            const float angle = GRandGen.RandomValue() < 0.6f ? looking + GRandGen.PlusMinus(0, 0.6f)
                                                              : GRandGen.RandomValue() * 2 * H_PI;
            const float away = Nearest + (Farthest - Nearest) * GRandGen.RandomValue();
            const Vector3 pos(eye.X() + std::sin(angle) * away, 0, eye.Z() + std::cos(angle) * away);
            if (snow || GRandGen.RandomValue() < Bare(pos))
            {
                gust.pos = pos;
                gust.left = 0.8f + 1.8f * GRandGen.RandomValue();
                gust.next = 0;
            }
            break;
        }
    }
    for (Gust& gust : GGusts)
    {
        if (gust.left <= 0)
        {
            continue;
        }
        gust.left -= deltaT;
        gust.pos += wind * deltaT; // (it runs along the ground)
        for (gust.next -= deltaT; gust.next <= 0; gust.next += 0.22f)
        {
            Vector3 at = gust.pos + ahead.CrossProduct(VUp) * GRandGen.PlusMinus(0, 4.0f);
            const float ground = GLandscape->SurfaceY(at.X(), at.Z());
            at[1] = ground + 0.7f + 0.6f * GRandGen.RandomValue();
            // (not off the sea, nor up on a roof or inside from it)
            if (GLandscape->SurfaceYAboveWater(at.X(), at.Z()) <= ground + 0.05f && eye.Y() - ground < 60)
            {
                Drop(*source, at, wind, lifted, snow);
            }
        }
    }
}
} // namespace WindDust
} // namespace Poseidon
