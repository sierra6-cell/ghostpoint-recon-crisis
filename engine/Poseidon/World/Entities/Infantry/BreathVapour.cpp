#include <Poseidon/World/Entities/Infantry/BreathVapour.hpp>

#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>
#if __has_include(<Poseidon/World/Season.hpp>)
#include <Poseidon/World/Season.hpp>
#define GP_BREATH_SEASON 1
#endif

#include <Random/randomGen.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <unordered_map>

namespace Poseidon
{
namespace
{
// the air now (C): the season's where it is kept, else from the date and the
// hour (about -2 C late in January, 21 in July; warmest mid-afternoon, less
// swing under cloud)
float AirTemperature()
{
    static const char* forced = std::getenv("GHOSTPOINT_BREATH_TEMP");
    if (forced && *forced)
        return static_cast<float>(std::atof(forced));
#ifdef GP_BREATH_SEASON
    if (Season().on)
        return Season().airTemp;
#endif
    const float pi = 3.14159265f;
    const float d = std::clamp(Glob.clock.GetTimeInYear() * 365.0f, 0.0f, 364.99f);
    const float hour = 24.0f * Glob.clock.GetTimeOfDay();
    const float overcast = GLandscape ? std::clamp(1.0f - GLandscape->SkyThrough(), 0.0f, 1.0f) : 0.5f;
    const float mean = 9.5f - 11.5f * std::cos(2 * pi * (d - 20) / 365.0f);
    return mean + 4.0f * (1 - 0.6f * overcast) * std::cos(2 * pi * (hour - 15) / 24.0f);
}

struct Breath
{
    float next = 0;   // the next breath out (game time)
    float second = -1; // a second, thinner puff of the same breath
};
} // namespace

void SimulateBreath(Man* man, float deltaT)
{
    static const bool off = std::getenv("GHOSTPOINT_NO_BREATH") != nullptr;
    if (off || !man || deltaT <= 0 || man->IsDammageDestroyed() || !GLOB_WORLD || !GLOB_SCENE ||
        !GLOB_SCENE->GetCamera())
        return;
    static std::unordered_map<const Man*, Breath> breaths;
    static float lastTime = -1;
    const float now = Glob.time.toFloat();
    if (now < lastTime - 1 || now > lastTime + 60)
        breaths.clear(); // (a new mission, or time skipped)
    lastTime = now;
    // (once a second or so is enough to know the air)
    static float air = 20, airAt = -100;
    if (std::fabs(now - airAt) > 1)
    {
        air = AirTemperature();
        airAt = now;
    }
    const float cold = std::clamp((7.0f - air) / 12.0f, 0.0f, 1.0f); // (7 C: barely; -5 C: plain)
    if (cold <= 0)
        return;
    const Vector3 mouth = man->CameraPosition();
    const float camDist2 = mouth.Distance2(GLOB_SCENE->GetCamera()->Position());
    if (camDist2 > Square(35.0f) || camDist2 < Square(0.35f))
        return; // (far off; or the camera's own man, seen from inside his head)
    if (man->Brain() && man->Brain()->GetVehicleIn())
        return;
    Breath& b = breaths[man];
    const float speed = man->ObjectSpeed().Size();
    if (b.next <= 0)
        b.next = now + 3.5f * GRandGen.RandomValue();
    LODShapeWithShadow* shape = GLOB_SCENE->Preloaded(CloudletBasic);
    if (!shape)
        return;
    static Ref<CloudletTTable> white;
    if (!white)
    {
        white = new CloudletTTable();
        white->Add(10000, HWhite);
    }
    auto puff = [&](float k)
    {
        // (out of his mouth, a hand in front of his face, the way he looks)
        Vector3 dir = man->GetEyeDirection();
        if (dir.SquareSize() < 1e-4f)
            dir = man->Direction();
        dir.Normalize();
        Cloudlet* c = new Cloudlet(shape, 1.0f, 0.0f);
        c->SetFades(0.08f, 1.0f);
        c->SetTimeToLive(1.3f + 0.4f * GRandGen.RandomValue());
        c->SetGrowUp(0.9f, 0.32f + 0.12f * cold);
        c->SetGrowFrom(0.25f);
        c->SetAlpha(k * (0.09f + 0.16f * cold));
        c->SetSpeed(man->ObjectSpeed() + dir * (0.55f + 0.25f * GRandGen.RandomValue()) + VUp * 0.05f);
        c->SetClimbRate(0.15f, -0.2f, 0.3f);
        c->SetSideSpeed(0, 0, 0.8f, 0.8f);
        c->SetColor(Color(1, 1, 1, 0));
        c->SetTemperature(0, 0, white);
        c->SetPosition(mouth + dir * 0.12f - VUp * 0.06f);
        GLOB_WORLD->AddCloudlet(c);
    };
    if (b.second > 0 && now >= b.second)
    {
        puff(0.6f);
        b.second = -1;
    }
    if (now >= b.next)
    {
        static const bool dbg = std::getenv("GPDBG_BREATH") != nullptr;
        if (dbg)
            LOG_INFO(Graphics, "GPDBG breath air {:.1f}C cold {:.2f} dist {:.1f} m", air, cold, std::sqrt(camDist2));
        puff(1.0f);
        b.second = now + 0.22f;
        // (about every 3.5 s at rest, every 1.6 s running hard)
        const float period = speed > 3.0f ? 1.6f : speed > 1.0f ? 2.5f : 3.5f;
        b.next = now + period * (0.85f + 0.3f * GRandGen.RandomValue());
    }
}
} // namespace Poseidon
