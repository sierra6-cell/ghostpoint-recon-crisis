// Tests for bodies: real rounds and blasts at soldiers, at set times, with the
// player as the one who fired (so the damage counts as from a shooter).
//   GP_TEST_SHOOT=<n>:<at s>:<from deg>:<height m>[:<ammo>][;...]
//     a round into the n-th nearest living soldier to the player (1 nearest),
//     flying level from 4 m out on the compass bearing <from> (0 north, 90
//     east), at <height> above his feet. Default ammo Bullet7_6W.
//   GP_TEST_BLAST=<n>:<at s>:<offset m>:<from deg>[:<ammo>][;...]
//     an explosion on the ground <offset> m from the n-th nearest soldier on
//     that bearing. Default ammo: the first of GrenadeHand, Grenade, Shell73.
//   <n> as d<n> (GP_TEST_SHOOT=d1:...): the n-th nearest dead body instead,
//     the round coming down onto his middle from 3 m out, 2.5 m up (height
//     unused); GPDBG_RAGDOLL logs the hit on the body.
//   GP_TEST_TAKEWEAPON=<at s>[;...]: the player takes the nearest body's
//     first weapon he can carry, wherever it lies; logs both men's weapons
//     before and after.
// Each line logs what it did and to whom.

#include <Poseidon/World/Entities/Infantry/SoldierOldCommon.hpp>
#include <Poseidon/World/Entities/Infantry/Ragdoll.hpp>
#include <Poseidon/World/Entities/Weapons/Shots.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>
#include <Poseidon/Network/Network.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace Poseidon
{
namespace
{
struct TestEvent
{
    bool blast = false;
    bool dead = false;
    bool take = false;
    int n = 1;
    float at = 0;
    float a = 0, b = 0; // shoot: from, height; blast: offset, from
    std::string ammo;
    bool done = false;
};

void ParseEvents(const char* env, bool blast, std::vector<TestEvent>& out)
{
    if (!env)
    {
        return;
    }
    std::string all(env);
    size_t start = 0;
    while (start < all.size())
    {
        size_t end = all.find(';', start);
        if (end == std::string::npos)
        {
            end = all.size();
        }
        std::string item = all.substr(start, end - start);
        start = end + 1;
        std::vector<std::string> f;
        size_t s = 0;
        while (s <= item.size())
        {
            size_t e = item.find(':', s);
            if (e == std::string::npos)
            {
                e = item.size();
            }
            f.push_back(item.substr(s, e - s));
            s = e + 1;
        }
        if (f.size() < 4)
        {
            continue;
        }
        TestEvent ev;
        ev.blast = blast;
        ev.dead = !f[0].empty() && (f[0][0] == 'd' || f[0][0] == 'D');
        ev.n = std::max(1, atoi(f[0].c_str() + (ev.dead ? 1 : 0)));
        ev.at = float(atof(f[1].c_str()));
        ev.a = float(atof(f[2].c_str()));
        ev.b = float(atof(f[3].c_str()));
        if (f.size() > 4)
        {
            ev.ammo = f[4];
        }
        out.push_back(ev);
    }
}

const AmmoType* FindAmmo(const std::string& wanted, const char* const* fallback)
{
    if (!wanted.empty())
    {
        return dynamic_cast<const AmmoType*>(VehicleTypes.New(wanted.c_str()));
    }
    for (int i = 0; fallback[i]; i++)
    {
        if (Pars.FindEntry("CfgAmmo") && (Pars >> "CfgAmmo").FindEntry(fallback[i]))
        {
            return dynamic_cast<const AmmoType*>(VehicleTypes.New(fallback[i]));
        }
    }
    return nullptr;
}

Man* NthNearest(Man* player, int n, bool dead = false)
{
    std::vector<std::pair<float, Man*>> men;
    for (int i = 0; i < GWorld->NVehicles(); i++)
    {
        Man* m = dyn_cast<Man>(GWorld->GetVehicle(i));
        if (!m || m == player || !m->IsInLandscape() || (m->IsDead() || m->IsDammageDestroyed()) != dead)
        {
            continue;
        }
        men.emplace_back(m->Position().Distance2(player->Position()), m);
    }
    std::sort(men.begin(), men.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    return int(men.size()) >= n ? men[n - 1].second : nullptr;
}

Vector3 Bearing(float deg)
{
    const float r = deg * 3.14159265f / 180.0f;
    return Vector3(std::sin(r), 0, std::cos(r));
}
} // namespace

void Man::RunBodyTests()
{
    static std::vector<TestEvent> events;
    static bool parsed = false;
    if (!parsed)
    {
        parsed = true;
        ParseEvents(std::getenv("GP_TEST_SHOOT"), false, events);
        ParseEvents(std::getenv("GP_TEST_BLAST"), true, events);
        if (const char* take = std::getenv("GP_TEST_TAKEWEAPON"))
        {
            std::string all(take);
            for (size_t s = 0; s < all.size();)
            {
                size_t e = all.find(';', s);
                e = e == std::string::npos ? all.size() : e;
                TestEvent ev;
                ev.take = true;
                ev.at = float(atof(all.substr(s, e - s).c_str()));
                events.push_back(ev);
                s = e + 1;
            }
        }
    }
    if (events.empty())
    {
        return;
    }
    const float now = Glob.time.toFloat();
    for (size_t k = 0; k < events.size(); k++)
    {
        TestEvent& ev = events[k];
        if (ev.done || now < ev.at)
        {
            continue;
        }
        ev.done = true;
        if (ev.take)
        {
            Man* body = NthNearest(this, 1, true);
            if (!body)
            {
                LOG_INFO(Physics, "Body test {}: no body to take a weapon from", k + 1);
                continue;
            }
            auto list = [](Man* m) {
                std::string w;
                for (int i = 0; i < m->NWeaponSystems(); i++)
                {
                    w += std::string(i ? ", " : "") + (const char*)m->GetWeaponSystem(i)->GetName();
                }
                return w.empty() ? std::string("none") : w;
            };
            LOG_INFO(Physics, "Body test {}: before: player [{}], body {:.1f} m off [{}]", k + 1, list(this),
                     body->Position().Distance(Position()), list(body));
            bool took = false;
            for (int i = 0; i < body->NWeaponSystems() && !took; i++)
            {
                const WeaponType* weapon = body->GetWeaponSystem(i);
                const std::string wname = (const char*)weapon->GetName();
                if (weapon->_scope < 1 || wname == "Throw" || wname == "Put" || wname.rfind("Stroke", 0) == 0)
                {
                    continue;
                }
                // (scope < 2: the game offers no Take action for it)
                took = body->Supply(this, ATTakeWeapon, 0, 0, weapon->GetName());
                LOG_INFO(Physics, "Body test {}: take {} (scope {}{}): {}", k + 1, (const char*)weapon->GetName(), weapon->_scope,
                         weapon->_scope < 2 ? ", no Take action offered in game" : "", took ? "taken" : "refused");
            }
            LOG_INFO(Physics, "Body test {}: after: player [{}], body [{}]", k + 1, list(this), list(body));
            continue;
        }
        Man* target = NthNearest(this, ev.n, ev.dead);
        if (!target)
        {
            LOG_INFO(Physics, "Body test {}: no {} soldier number {} near the player", k + 1, ev.dead ? "dead" : "living", ev.n);
            continue;
        }
        const Vector3 feet = target->Position();
        if (!ev.blast)
        {
            static const char* const bullets[] = {"Bullet7_6W", "Bullet7_6E", "Bullet7_6G", nullptr};
            const AmmoType* ammo = FindAmmo(ev.ammo, bullets);
            if (!ammo)
            {
                LOG_INFO(Physics, "Body test {}: no such ammo '{}'", k + 1, ev.ammo);
                continue;
            }
            const Vector3 from = Bearing(ev.a);
            const Vector3 aim = ev.dead && target->_ragdoll ? target->_ragdoll->Centre() : feet + Vector3(0, ev.dead ? 0.2f : ev.b, 0);
            const Vector3 start = ev.dead ? aim + from * 3.0f + Vector3(0, 2.5f, 0) : aim + from * 4.0f;
            const Vector3 dir = (aim - start).Normalized();
            Shot* shot = NewShot(this, ammo, nullptr);
            if (!shot)
            {
                continue;
            }
            shot->SetOrient(dir, VUp);
            shot->SetSpeed(dir * 850.0f);
            shot->SetPosition(start);
            GWorld->AddFastVehicle(shot);
            LOG_INFO(Physics, "Body test {}: {} shot at {} [{:.1f},{:.1f},{:.1f}] from {:.0f} deg, {:.2f} m up, facing {:.0f} deg",
                     k + 1, (const char*)ammo->GetName(), (const char*)target->GetType()->GetName(), feet.X(), feet.Y(),
                     feet.Z(), ev.a, ev.b,
                     std::atan2(target->Direction().X(), target->Direction().Z()) * 180.0f / 3.14159265f);
        }
        else
        {
            static const char* const blasts[] = {"GrenadeHand", "Grenade", "HandGrenade", "Shell73", nullptr};
            const AmmoType* ammo = FindAmmo(ev.ammo, blasts);
            if (!ammo)
            {
                LOG_INFO(Physics, "Body test {}: no such ammo '{}'", k + 1, ev.ammo);
                continue;
            }
            Vector3 at = feet + Bearing(ev.b) * ev.a;
            if (GLandscape)
            {
                at[1] = GLandscape->RoadSurfaceY(at + Vector3(0, 0.5f, 0)) + 0.05f;
            }
            if (ammo->explosive)
            {
                float size = ammo->hit * 0.003f;
                saturate(size, 0.25f, 1.0f); // (Shots.cpp's MinExplosion, MaxExplosion)
                Explosion* explosion = new Explosion(nullptr, this, size);
                explosion->SetPosition(at);
                GWorld->AddAnimal(explosion);
                GetNetworkManager().CreateVehicle(explosion, VLTAnimal, "", -1);
            }
            GLandscape->ExplosionDammage(this, nullptr, nullptr, at, VUp, ammo);
            LOG_INFO(Physics, "Body test {}: {} blast {:.1f} m from {} [{:.1f},{:.1f},{:.1f}] on bearing {:.0f} deg", k + 1,
                     (const char*)ammo->GetName(), ev.a, (const char*)target->GetType()->GetName(), feet.X(), feet.Y(),
                     feet.Z(), ev.b);
        }
    }
}
} // namespace Poseidon
