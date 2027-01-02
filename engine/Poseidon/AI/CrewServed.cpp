#include <Poseidon/AI/CrewServed.hpp>

#include <Poseidon/AI/CrewServedModel.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/AI/SquadControl.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Foundation/Logging/Logging.hpp>
#include <Poseidon/Game/Commands/GameStateExt.hpp>
#include <Poseidon/Game/UiActions.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/UI/InGame/InGameUI.hpp>
#include <Poseidon/UI/InGame/InGameUIImpl.hpp>
#include <Poseidon/World/Entities/Infantry/MoveActions.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>
#include <Poseidon/World/Entities/Vehicles/Transport.hpp>
#include <Poseidon/World/Entities/Weapons/Weapons.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/World.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace Poseidon::CrewServed
{
namespace
{
// --- small helpers ------------------------------------------------------------

float GameNow()
{
    return Glob.time.toFloat();
}

Vec2 Flat(Vector3Par v)
{
    return {v.X(), v.Z()};
}

Vector3 Ground(Vec2 p)
{
    const float y = GLandscape ? GLandscape->SurfaceYAboveWater(p.x, p.z) : 0;
    return Vector3(p.x, y, p.z);
}

std::string ScriptPos(Vec2 p)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "[%.1f,%.1f,0]", p.x, p.z);
    return buf;
}

// Runs `script` with `man` as gpcsMan and `vehicle` as gpcsVeh.
void Script(EntityAI* man, EntityAI* vehicle, const std::string& script)
{
    GameState* state = GWorld ? GWorld->GetGameState() : nullptr;
    if (!state)
    {
        return;
    }
    if (man)
    {
        state->VarSet("gpcsman", GameValueExt(static_cast<Object*>(man)));
    }
    if (vehicle)
    {
        state->VarSet("gpcsveh", GameValueExt(static_cast<Object*>(vehicle)));
    }
    state->Execute(script.c_str());
}

void Hint(const std::string& text)
{
    if (GWorld && GWorld->UI())
    {
        GWorld->UI()->ShowHint(RString(text.c_str()));
    }
}

AIUnit* BrainOf(const EntityAI* ai)
{
    const Person* person = dyn_cast<Person>(const_cast<EntityAI*>(ai));
    return person ? person->Brain() : nullptr;
}

bool Alive(const EntityAI* ai)
{
    if (!ai || ai->IsDammageDestroyed())
    {
        return false;
    }
    const AIUnit* unit = BrainOf(ai);
    return unit && unit->GetLifeState() == AIUnit::LSAlive;
}

bool OnFoot(const EntityAI* ai)
{
    const AIUnit* unit = BrainOf(ai);
    return unit && unit->IsFreeSoldier();
}

bool IsPlayer(const EntityAI* ai)
{
    return ai && GWorld && ai == GWorld->PlayerOn();
}

AIGroup* PlayerGroup()
{
    Person* player = GWorld ? GWorld->PlayerOn() : nullptr;
    AIUnit* unit = player ? player->Brain() : nullptr;
    return unit ? unit->GetGroup() : nullptr;
}

// The weapon in his hands (null: none).
const WeaponType* InHands(const EntityAI* ai)
{
    const int s = ai ? ai->SelectedWeapon() : -1;
    if (s < 0 || s >= ai->NMagazineSlots())
    {
        return nullptr;
    }
    return ai->GetMagazineSlot(s)._weapon;
}

bool HasWeapon(const EntityAI* ai, const std::string& name)
{
    for (int i = 0; ai && i < ai->NWeaponSystems(); i++)
    {
        const WeaponType* w = ai->GetWeaponSystem(i);
        if (w && stricmp(w->GetName(), name.c_str()) == 0)
        {
            return true;
        }
    }
    return false;
}

// Whether `magazine` loads into one of `weapon`'s muzzles.
bool Loads(const WeaponType* weapon, const MagazineType* magazine)
{
    for (int m = 0; weapon && m < weapon->_muzzles.Size(); m++)
    {
        const MuzzleType* muzzle = weapon->_muzzles[m];
        if (muzzle && muzzle->CanUse(magazine))
        {
            return true;
        }
    }
    return false;
}

// Rounds `ai` carries for `weapon` (not in a weapon of his own).
int RoundsFor(const EntityAI* ai, const WeaponType* weapon)
{
    int n = 0;
    for (int i = 0; ai && weapon && i < ai->NMagazines(); i++)
    {
        const Magazine* m = ai->GetMagazine(i);
        if (m && m->_ammo > 0 && Loads(weapon, m->_type) && !ai->IsMagazineUsed(m))
        {
            n++;
        }
    }
    return n;
}

template <class F>
void ForEachMember(AIGroup* group, F f)
{
    for (int id = 1; group && id <= MAX_UNITS_PER_GROUP; id++)
    {
        AIUnit* unit = group->UnitWithID(id);
        Person* person = unit ? unit->GetPerson() : nullptr;
        if (person)
        {
            f(id, unit, person);
        }
    }
}

// --- the loaded weapon: gunners and their assistants --------------------------

struct Pair
{
    OLink<EntityAI> gunner;
    OLink<EntityAI> loader; // null: nobody to help him
    const LoadedWeapon* weapon = nullptr;
    int loaderId = -1;   // his slot in the group
    bool beside = false; // the loader within reach
    bool held = false;   // the loader ordered to his side (not following the team)
    bool stanceSet = false;
    int stance = -1; // the stance he was last told (UnitPosition)
    float nextOrder = 0;
    float nextFeed = 0;
    float lastKeep = 0; // when KeepLoaderBeside last ran
};
std::vector<Pair> s_pairs;
// The AI's move orders stop a soldier within a couple of metres; the
// assistant covers the last of it to the gunner's side at a walk
constexpr float CloseInRange = 4.5f; // m
constexpr float CloseInSpeed = 1.5f; // m/s
OLink<AIGroup> s_pairsGroup;
bool s_feeding = false; // FeedGunner reloading the round it handed over

const Pair* PairOf(const EntityAI* gunner)
{
    for (const Pair& p : s_pairs)
    {
        if (p.gunner == gunner)
        {
            return &p;
        }
    }
    return nullptr;
}

void ReleaseLoader(Pair& p)
{
    EntityAI* loader = p.loader;
    if (p.held && Alive(loader) && !IsPlayer(loader))
    {
        Script(loader, nullptr, "gpcsman doFollow (leader gpcsman)");
        if (AIUnit* unit = BrainOf(loader))
        {
            unit->SetUnitPosition(UPAuto);
        }
    }
    p.held = false;
    p.stanceSet = false;
    p.stance = -1;
}

// The assistant keeps close at the gunner's right while the gunner has the
// weapon in his hands: ordered there himself (a team's move order the AI can
// sit on; a soldier's own goes at once), in the gunner's stance (standing,
// kneeling or lying with him).
void KeepLoaderBeside(Pair& p, float now)
{
    EntityAI* gunner = p.gunner;
    EntityAI* loader = p.loader;
    const WeaponType* hands = InHands(gunner);
    const bool active =
        loader && Alive(gunner) && OnFoot(gunner) && hands && stricmp(hands->GetName(), p.weapon->weapon) == 0;
    if (!active || IsPlayer(loader))
    {
        if (p.held)
        {
            ReleaseLoader(p);
        }
        return;
    }
    const Vec2 spot = LoaderSpot(Flat(gunner->Position()), Flat(gunner->Direction()));
    const float off = Distance(Flat(loader->Position()), spot);
    AIUnit* unit = BrainOf(loader);
    if (!unit)
    {
        return;
    }
    const float dt = std::clamp(now - p.lastKeep, 0.0f, 0.2f);
    p.lastKeep = now;
    const bool gunnerStill = std::hypot(gunner->Speed().X(), gunner->Speed().Z()) < 0.3f;
    if (off > 0.2f && off <= CloseInRange && gunnerStill)
    {
        // the last of the way to his spot at the gunner's shoulder
        const Vec2 at = Flat(loader->Position());
        const float step = std::min(off, CloseInSpeed * dt);
        const Vec2 to{at.x + (spot.x - at.x) / off * step, at.z + (spot.z - at.z) / off * step};
        // (at his height over the ground, as he stood)
        loader->Move(Vector3(to.x, loader->Position().Y() + Ground(to).Y() - Ground(at).Y(), to.z));
        p.held = true;
    }
    if (off > CloseInRange && now >= p.nextOrder)
    {
        // (aimed a little past his spot: the order stops him short of it)
        const Vec2 at = Flat(loader->Position());
        const Vec2 past{spot.x + (spot.x - at.x) / off * 2, spot.z + (spot.z - at.z) / off * 2};
        Script(loader, nullptr, "gpcsman doMove " + ScriptPos(past));
        p.nextOrder = now + 2;
        p.held = true;
        if (p.stanceSet && off > 5)
        {
            unit->SetUnitPosition(UPAuto); // up to move
            p.stanceSet = false;
            p.stance = UPAuto;
        }
        if (off <= 2.5f)
        {
            unit->SetWatchPosition(gunner->Position() + gunner->Direction() * 100);
        }
    }
    if (off <= 2.5f)
    {
        const Man* man = dyn_cast<Man>(gunner);
        const WeaponHandling::Stance his = man ? man->GetHandlingStance() : WeaponHandling::Stance::Kneeling;
        const UnitPosition stance = his == WeaponHandling::Stance::Prone      ? UPDown
                                    : his == WeaponHandling::Stance::Standing ? UPUp
                                                                              : UPMiddle;
        if (p.stance != stance)
        {
            unit->SetUnitPosition(stance);
            unit->SetWatchPosition(gunner->Position() + gunner->Direction() * 100);
            p.stance = stance;
        }
        p.stanceSet = true;
        p.held = true;
    }
}

// Once the weapon is fired the assistant loads the next round: his, handed
// over, the reload run at the assisted pace.
void FeedGunner(Pair& p, float now)
{
    EntityAI* gunner = p.gunner;
    if (!p.beside || !Alive(gunner) || !OnFoot(gunner) || now < p.nextFeed)
    {
        return;
    }
    const int s = gunner->SelectedWeapon();
    if (s < 0 || s >= gunner->NMagazineSlots())
    {
        return;
    }
    const MagazineSlot& slot = gunner->GetMagazineSlot(s);
    if (!slot._weapon || stricmp(slot._weapon->GetName(), p.weapon->weapon) != 0)
    {
        return;
    }
    if (slot._magazine && slot._magazine->_ammo > 0)
    {
        return;
    }
    if (gunner->IsActionInProgress(MFReload) || (slot._magazine && slot._magazine->_reloadMagazine > 0))
    {
        return;
    }
    p.nextFeed = now + 1;
    const int index = TakeLoaderRound(gunner, s);
    if (index >= 0)
    {
        // (his reload would take another round from the assistant otherwise)
        s_feeding = true;
        gunner->ReloadMagazine(s, index);
        s_feeding = false;
        LOG_INFO(AI, "Crew served: {} loads {}'s {}", (const char*)p.loader->GetDebugName(),
                 (const char*)gunner->GetDebugName(), p.weapon->weapon);
    }
}

void UpdatePairs(AIGroup* group, float now)
{
    if (group != s_pairsGroup.GetLink())
    {
        for (Pair& p : s_pairs)
        {
            ReleaseLoader(p);
        }
        s_pairs.clear();
        s_pairsGroup = group;
    }
    // the squad's gunners
    std::vector<Pair> pairs;
    ForEachMember(group,
                  [&](int, AIUnit*, Person* person)
                  {
                      for (int i = 0; i < person->NWeaponSystems(); i++)
                      {
                          const WeaponType* w = person->GetWeaponSystem(i);
                          const LoadedWeapon* loaded = w ? FindLoaded((const char*)w->GetName()) : nullptr;
                          if (!loaded)
                          {
                              continue;
                          }
                          Pair p;
                          p.gunner = person;
                          p.weapon = loaded;
                          if (const Pair* old = PairOf(person))
                          {
                              p = *old;
                          }
                          pairs.push_back(p);
                          break;
                      }
                  });
    // their assistants
    for (Pair& p : pairs)
    {
        EntityAI* gunner = p.gunner;
        const Ref<WeaponType> weapon = WeaponTypes.New(p.weapon->weapon);
        const AIUnit* gunnerUnit = BrainOf(gunner);
        std::vector<LoaderCandidate> candidates;
        ForEachMember(group,
                      [&](int id, AIUnit* unit, Person* person)
                      {
                          if (person == gunner)
                          {
                              return;
                          }
                          // (another gunner's assistant is his, not this one's)
                          for (const Pair& other : pairs)
                          {
                              if (&other != &p && other.loader == person)
                              {
                                  return;
                              }
                          }
                          LoaderCandidate c;
                          c.id = id;
                          c.pos = Flat(person->Position());
                          c.alive = Alive(person);
                          c.onFoot = unit->IsFreeSoldier();
                          c.sameTeam = gunnerUnit && GetTeam(id - 1) == GetTeam(gunnerUnit->ID() - 1);
                          c.rounds = RoundsFor(person, weapon);
                          c.hasLauncher = HasWeapon(person, p.weapon->weapon);
                          candidates.push_back(c);
                      });
        const int id = PickLoader(Flat(gunner->Position()), candidates, p.loaderId);
        AIUnit* loaderUnit = id > 0 ? group->UnitWithID(id) : nullptr;
        EntityAI* loader = loaderUnit ? loaderUnit->GetPerson() : nullptr;
        if (loader != p.loader.GetLink())
        {
            ReleaseLoader(p);
            p.loader = loader;
            if (loader)
            {
                LOG_INFO(AI, "Crew served: {} is {}'s assistant", (const char*)loader->GetDebugName(),
                         (const char*)gunner->GetDebugName());
            }
        }
        p.loaderId = id;
        p.beside = loader && Alive(gunner) &&
                   Distance(Flat(loader->Position()), Flat(gunner->Position())) <= p.weapon->loaderRange;
    }
    // gunners gone (killed, the weapon dropped): their assistants back to the team
    for (Pair& old : s_pairs)
    {
        bool kept = false;
        for (const Pair& p : pairs)
        {
            kept = kept || p.gunner == old.gunner.GetLink();
        }
        if (!kept)
        {
            ReleaseLoader(old);
        }
    }
    s_pairs = std::move(pairs);
    for (Pair& p : s_pairs)
    {
        KeepLoaderBeside(p, now);
        FeedGunner(p, now);
    }
}

// --- the deployed weapon ------------------------------------------------------

// The boxes an ammunition part holds (issued full; what was left when the
// gun was packed up).
struct AmmoCount
{
    OLink<EntityAI> carrier;
    int boxes = 0;
};
std::vector<AmmoCount> s_ammo;

int BoxesOf(const DeployedWeapon& w, EntityAI* carrier)
{
    for (const AmmoCount& a : s_ammo)
    {
        if (a.carrier == carrier)
        {
            return a.boxes;
        }
    }
    return w.ammoBoxes;
}

// A mortar team's packs: the rounds each bearer carries (issued: his part's
// packRounds[]; packed up: what was left)
struct PackRounds
{
    OLink<EntityAI> carrier;
    std::vector<std::string> rounds;
};
std::vector<PackRounds> s_packs;

// Whether a part carries a mortar's rounds (packRounds[]).
bool CarriesRounds(const std::string& part)
{
    const ParamEntry* weapon = (Pars >> "CfgWeapons").FindEntry(part.c_str());
    return weapon && weapon->FindEntry("packRounds");
}

std::vector<std::string> RoundsOf(const std::string& part, EntityAI* carrier)
{
    for (const PackRounds& p : s_packs)
    {
        if (p.carrier == carrier)
        {
            return p.rounds;
        }
    }
    std::vector<std::string> issued;
    const ParamEntry* weapon = (Pars >> "CfgWeapons").FindEntry(part.c_str());
    if (const ParamEntry* list = weapon ? weapon->FindEntry("packRounds") : nullptr)
    {
        for (int i = 0; i < list->GetSize(); i++)
        {
            issued.push_back(static_cast<const char*>(RStringB((*list)[i])));
        }
    }
    return issued;
}

void SetRounds(EntityAI* carrier, std::vector<std::string> rounds)
{
    for (PackRounds& p : s_packs)
    {
        if (p.carrier == carrier)
        {
            p.rounds = std::move(rounds);
            return;
        }
    }
    s_packs.push_back({carrier, std::move(rounds)});
}

void SetBoxes(EntityAI* carrier, int boxes)
{
    for (AmmoCount& a : s_ammo)
    {
        if (a.carrier == carrier)
        {
            a.boxes = boxes;
            return;
        }
    }
    s_ammo.push_back({carrier, boxes});
}

// A team member's work at a gun (setting it up, packing it up): the medic's,
// kneeling over it with both hands (the stock moves, retargeted for the Ghost
// Recon soldiers), or back up from it. (Not the player: he moves himself.)
// `move`: "CombatToMedic" to start, "Medic" (its loop) to keep at it,
// "MedicToCombat" to stop.
void AtWork(EntityAI* man, const char* move)
{
    if (Alive(man) && !IsPlayer(man) && OnFoot(man))
    {
        Script(man, nullptr, std::string("gpcsman playMove \"") + move + "\"");
    }
}
// While working, the loop given again this often (s): the AI's own stance
// would otherwise stand him up between its loops
constexpr float WorkMoveEvery = 3;

struct Setup
{
    const DeployedWeapon* weapon = nullptr;
    Vec2 gun;
    Vec2 facing;
    OLink<EntityAI> role[3];              // Role order: gunner, assistant, ammunition bearer
    std::vector<OLink<EntityAI>> carrier; // per part
    SetupClock clock;
    float nextHint = 0;
    float nextWork = 0; // when the work's move is given again
};
std::vector<Setup> s_setups;

struct Emplacement
{
    const DeployedWeapon* weapon = nullptr;
    OLink<EntityAI> gun;
    OLink<EntityAI> role[3];
    std::vector<OLink<EntityAI>> carrier; // who gets each part back
    bool packing = false;
    float packed = 0;
    OLink<EntityAI> packer;
    float nextHint = 0;
};
std::vector<Emplacement> s_guns;
float s_lastUpdate = 0;

bool BusyWithSetup(const EntityAI* ai)
{
    for (const Setup& s : s_setups)
    {
        for (const auto& r : s.role)
        {
            if (r == ai)
            {
                return true;
            }
        }
    }
    return false;
}

Emplacement* EmplacementOf(const EntityAI* gun)
{
    for (Emplacement& e : s_guns)
    {
        if (e.gun == gun)
        {
            return &e;
        }
    }
    return nullptr;
}

std::vector<Carrier> Carriers(AIGroup* group)
{
    std::vector<Carrier> soldiers;
    ForEachMember(group,
                  [&](int id, AIUnit* unit, Person* person)
                  {
                      Carrier c;
                      c.id = id;
                      c.pos = Flat(person->Position());
                      c.alive = Alive(person);
                      c.onFoot = unit->IsFreeSoldier() && !BusyWithSetup(person);
                      for (int i = 0; i < person->NWeaponSystems(); i++)
                      {
                          if (const WeaponType* w = person->GetWeaponSystem(i))
                          {
                              c.weapons.push_back((const char*)w->GetName());
                          }
                      }
                      soldiers.push_back(std::move(c));
                  });
    return soldiers;
}

EntityAI* Member(AIGroup* group, int id)
{
    AIUnit* unit = id > 0 && group ? group->UnitWithID(id) : nullptr;
    return unit ? unit->GetPerson() : nullptr;
}

// The deployed weapon whose part `man` has in his hands, and the carriers of
// its parts round him; null when he can't set it up here.
const DeployedWeapon* SetupOffer(Man* man, PartCarriers* carriersOut)
{
    const WeaponType* hands = InHands(man);
    const DeployedWeapon* w = hands ? FindByPart((const char*)hands->GetName()) : nullptr;
    AIUnit* unit = man->Brain();
    AIGroup* group = unit ? unit->GetGroup() : nullptr;
    if (!w || !group || !unit->IsFreeSoldier() || BusyWithSetup(man))
    {
        return nullptr;
    }
    const PartCarriers carriers = FindCarriers(*w, Flat(man->Position()), Carriers(group), unit->ID());
    if (!CanSetUp(*w, carriers))
    {
        return nullptr;
    }
    if (carriersOut)
    {
        *carriersOut = carriers;
    }
    return w;
}

// The team (`man`, who becomes its gunner, and the carriers of the parts) to
// their spots round a gun just ahead of him, facing `facing`.
void BeginSetup(EntityAI* man, AIUnit* unit, AIGroup* group, const DeployedWeapon* w, const PartCarriers& carriers,
                Vec2 facing)
{
    Setup s;
    s.weapon = w;
    s.facing = Unit(facing);
    const Vec2 at = Flat(man->Position());
    s.gun = {at.x + s.facing.x * 0.9f, at.z + s.facing.z * 0.9f}; // he is at the gunner's spot already
    const std::vector<int> roles = AssignRoles(carriers, unit->ID());
    for (int r = 0; r < 3; r++)
    {
        s.role[r] = Member(group, roles[r]);
    }
    for (int id : carriers.carrier)
    {
        s.carrier.push_back(Member(group, id));
    }
    // the team to its spots
    for (int r = 0; r < 3; r++)
    {
        EntityAI* member = s.role[r];
        if (!member || IsPlayer(member))
        {
            continue;
        }
        const Vec2 spot = TeamSpot(static_cast<Role>(r), s.gun, s.facing);
        Script(member, nullptr, "gpcsman doMove " + ScriptPos(spot));
        if (AIUnit* u = BrainOf(member))
        {
            u->SetUnitPosition(UPAuto);
        }
    }
    LOG_INFO(AI, "Crew served: {} sets up the {} at [{:.0f}, {:.0f}]", (const char*)man->GetDebugName(), w->name,
             s.gun.x, s.gun.z);
    Hint(std::string("Setting up the ") + w->displayName + ": the team is moving to the gun.");
    s_setups.push_back(std::move(s));
}

void StartSetup(Man* man)
{
    PartCarriers carriers;
    const DeployedWeapon* w = SetupOffer(man, &carriers);
    AIUnit* unit = man->Brain();
    AIGroup* group = unit ? unit->GetGroup() : nullptr;
    if (!w || !group)
    {
        return;
    }
    BeginSetup(man, unit, group, w, carriers, Flat(man->Direction()));
}

// The gun put down at the spot, its belts the team's boxes, its gunner in it.
void FinishSetup(Setup& s)
{
    const DeployedWeapon& w = *s.weapon;
    Ref<Entity> veh = GLandscape ? NewNonAIVehicle(w.vehicle, nullptr) : nullptr;
    EntityAI* gun = veh ? dyn_cast<EntityAI>(veh.GetRef()) : nullptr;
    if (!gun)
    {
        LOG_WARN(AI, "Crew served: no vehicle {} for the {}", w.vehicle, w.name);
        Hint(std::string("The ") + w.displayName + " can't be set up (no " + w.vehicle + ").");
        return;
    }
    float dx, dz;
    const float y = GLandscape->SurfaceYAboveWater(s.gun.x, s.gun.z, &dx, &dz);
    Matrix3 orient;
    orient.SetUpAndDirection(Vector3(-dx, 1, -dz), Vector3(s.facing.x, 0, s.facing.z));
    Matrix4 transform;
    transform.SetOrientation(orient);
    transform.SetPosition(Vector3(s.gun.x, y, s.gun.z));
    veh->PlaceOnSurface(transform);
    veh->SetTransform(transform);
    veh->Init(transform);
    GWorld->AddVehicle(veh);

    // the parts off the team's backs
    int boxes = w.readyBoxes;
    std::vector<std::string> rounds; // (a mortar's: every pack's)
    for (size_t p = 0; p < s.carrier.size() && p < w.parts.size(); p++)
    {
        EntityAI* carrier = s.carrier[p];
        if (!carrier || !HasWeapon(carrier, w.parts[p]))
        {
            continue;
        }
        if (w.mixedRounds && CarriesRounds(w.parts[p]))
        {
            const std::vector<std::string> pack = RoundsOf(w.parts[p], carrier);
            rounds.insert(rounds.end(), pack.begin(), pack.end());
            SetRounds(carrier, {});
        }
        else if (!w.mixedRounds && stricmp(w.parts[p].c_str(), w.ammoPart) == 0)
        {
            boxes = w.ammoAdds ? w.readyBoxes + BoxesOf(w, carrier) : BoxesOf(w, carrier);
        }
        carrier->RemoveWeapon(RStringB(w.parts[p].c_str()));
    }
    if (w.mixedRounds)
    {
        gun->RemoveAllMagazines();
        for (const std::string& round : rounds)
        {
            gun->AddMagazine(RStringB(round.c_str()), true);
        }
        gun->AutoReloadAll();
        boxes = static_cast<int>(rounds.size());
    }
    // its belts: the team's boxes
    const MagazineSlot* slot = gun->NMagazineSlots() > 0 ? &gun->GetMagazineSlot(0) : nullptr;
    const MuzzleType* muzzle = slot ? slot->_muzzle.GetRef() : nullptr;
    const MagazineType* belt = muzzle ? (muzzle->_typicalMagazine        ? muzzle->_typicalMagazine.GetRef()
                                         : muzzle->_magazines.Size() > 0 ? muzzle->_magazines[0].GetRef()
                                                                         : nullptr)
                                      : nullptr;
    if (belt && !w.mixedRounds)
    {
        const RStringB name = belt->GetName();
        gun->RemoveAllMagazines();
        for (int i = 0; i < boxes; i++)
        {
            gun->AddMagazine(name, true);
        }
        gun->AutoReloadAll();
    }

    Emplacement e;
    e.weapon = s.weapon;
    e.gun = gun;
    for (int r = 0; r < 3; r++)
    {
        e.role[r] = s.role[r];
    }
    e.carrier = s.carrier;

    // up from the work; then the gunner in, the assistant prone at its left, the
    // bearer behind
    for (const auto& r : s.role)
    {
        AtWork(r, "MedicToCombat");
    }
    EntityAI* gunner = s.role[static_cast<int>(Role::Gunner)];
    if (Alive(gunner))
    {
        Script(gunner, gun, "gpcsman moveInGunner gpcsveh");
    }
    for (Role r : {Role::Assistant, Role::AmmoBearer})
    {
        EntityAI* member = s.role[static_cast<int>(r)];
        AIUnit* unit = BrainOf(member);
        if (!Alive(member) || !unit || IsPlayer(member))
        {
            continue;
        }
        Script(member, nullptr, "gpcsman doMove " + ScriptPos(TeamSpot(r, s.gun, s.facing)));
        unit->SetUnitPosition(UPDown);
        unit->SetWatchPosition(Ground({s.gun.x + s.facing.x * 200, s.gun.z + s.facing.z * 200}));
    }
    LOG_INFO(AI, "Crew served: the {} is up, {} {}", w.name, boxes, w.mixedRounds ? "rounds" : "boxes");
    Hint(std::string("The ") + w.displayName + " is up (" + std::to_string(boxes) +
         (w.mixedRounds ? " rounds)." : " boxes)."));
    s_guns.push_back(std::move(e));
}

void UpdateSetups(float now, float dt)
{
    for (size_t i = 0; i < s_setups.size();)
    {
        Setup& s = s_setups[i];
        EntityAI* gunner = s.role[static_cast<int>(Role::Gunner)];
        // the gun's own parts' carriers (receiver, tripod) must stay with it
        bool broken = !Alive(gunner) || !OnFoot(gunner) ||
                      Distance(Flat(gunner->Position()), TeamSpot(Role::Gunner, s.gun, s.facing)) > 6;
        for (int p = 0; p < s.weapon->partsNeeded && p < static_cast<int>(s.carrier.size()); p++)
        {
            broken = broken || !Alive(s.carrier[p]) || !OnFoot(s.carrier[p]);
        }
        if (broken)
        {
            Hint(std::string("Setting up the ") + s.weapon->displayName + " stopped.");
            for (const auto& r : s.role)
            {
                if (Working(s.clock))
                {
                    AtWork(r, "MedicToCombat");
                }
                if (Alive(r) && !IsPlayer(r))
                {
                    Script(r, nullptr, "gpcsman doFollow (leader gpcsman)");
                    if (AIUnit* u = BrainOf(r))
                    {
                        u->SetUnitPosition(UPAuto);
                    }
                }
            }
            s_setups.erase(s_setups.begin() + i);
            continue;
        }
        bool allThere = true;
        for (int r = 0; r < 3; r++)
        {
            EntityAI* member = s.role[r];
            if (Alive(member) &&
                Distance(Flat(member->Position()), TeamSpot(static_cast<Role>(r), s.gun, s.facing)) > AtSpot)
            {
                allThere = false;
            }
        }
        const bool wasWorking = Working(s.clock);
        Advance(s.clock, dt, allThere);
        if (Working(s.clock) && (!wasWorking || now >= s.nextWork))
        {
            // kneeling at the work, as a medic over a wounded man
            for (const auto& r : s.role)
            {
                AtWork(r, wasWorking ? "Medic" : "CombatToMedic");
            }
            s.nextWork = now + WorkMoveEvery;
        }
        if (Working(s.clock) && now >= s.nextHint && IsPlayer(gunner))
        {
            char text[96];
            std::snprintf(text, sizeof text, "Setting up the %s: %d%%", s.weapon->displayName,
                          static_cast<int>(Progress(*s.weapon, s.clock) * 100));
            Hint(text);
            s.nextHint = now + 1;
        }
        if (Progress(*s.weapon, s.clock) >= 1)
        {
            Setup done = std::move(s);
            s_setups.erase(s_setups.begin() + i);
            FinishSetup(done);
            continue;
        }
        i++;
    }
}

int BeltsLeft(const EntityAI* gun)
{
    int n = 0;
    for (int i = 0; gun && i < gun->NMagazines(); i++)
    {
        const Magazine* m = gun->GetMagazine(i);
        n += m && m->_ammo > 0 ? 1 : 0;
    }
    return n;
}

// Packed up: the gun gone, its parts back on the team (each with whoever
// carried it, alive and near; otherwise the one packing it).
void FinishPacking(Emplacement& e)
{
    const DeployedWeapon& w = *e.weapon;
    EntityAI* gun = e.gun;
    const int boxes = BeltsLeft(gun);
    EntityAI* packer = e.packer;
    // (a mortar's rounds left, shared out between its packs)
    std::vector<std::string> left;
    for (int i = 0; w.mixedRounds && gun && i < gun->NMagazines(); i++)
    {
        const Magazine* m = gun->GetMagazine(i);
        if (m && m->_ammo > 0 && m->_type)
        {
            left.push_back(static_cast<const char*>(m->_type->GetName()));
        }
    }
    int packs = 0, pack = 0;
    for (const std::string& part : w.parts)
    {
        packs += w.mixedRounds && CarriesRounds(part) ? 1 : 0;
    }
    for (size_t p = 0; p < w.parts.size(); p++)
    {
        EntityAI* to = p < e.carrier.size() ? e.carrier[p].GetLink() : nullptr;
        if (!Alive(to) || !OnFoot(to) || (gun && Distance(Flat(to->Position()), Flat(gun->Position())) > 30))
        {
            // the ammunition goes only with ammunition left
            if (stricmp(w.parts[p].c_str(), w.ammoPart) == 0 && to == nullptr)
            {
                continue;
            }
            to = packer;
        }
        if (!Alive(to))
        {
            continue;
        }
        if (to->AddWeapon(RStringB(w.parts[p].c_str())) < 0)
        {
            to->AddWeapon(RStringB(w.parts[p].c_str()), true);
        }
        if (w.mixedRounds && CarriesRounds(w.parts[p]))
        {
            // (this pack's share: every packs-th round from its own)
            std::vector<std::string> share;
            for (size_t r = pack; r < left.size(); r += std::max(packs, 1))
            {
                share.push_back(left[r]);
            }
            pack++;
            SetRounds(to, std::move(share));
        }
        else if (stricmp(w.parts[p].c_str(), w.ammoPart) == 0)
        {
            // the ready ones (the spare missiles) go back on the others' backs
            SetBoxes(to, w.ammoAdds ? std::max(0, boxes - w.readyBoxes) : boxes);
        }
    }
    for (const auto& r : e.role)
    {
        AtWork(r, "MedicToCombat");
        if (Alive(r) && !IsPlayer(r))
        {
            Script(r, nullptr, "gpcsman doFollow (leader gpcsman)");
            if (AIUnit* u = BrainOf(r))
            {
                u->SetUnitPosition(UPAuto);
            }
        }
    }
    if (gun)
    {
        gun->SetDelete();
    }
    LOG_INFO(AI, "Crew served: the {} is packed up, {} {} left", w.name, boxes, w.mixedRounds ? "rounds" : "boxes");
    Hint(std::string("The ") + w.displayName + " is packed up.");
}

void UpdateGuns(float now, float dt)
{
    for (size_t i = 0; i < s_guns.size();)
    {
        Emplacement& e = s_guns[i];
        Transport* gun = dyn_cast<Transport>(e.gun.GetLink());
        if (!gun || gun->IsDammageDestroyed())
        {
            s_guns.erase(s_guns.begin() + i); // destroyed: its parts with it
            continue;
        }
        if (e.packing)
        {
            if (!Alive(e.packer) || Distance(Flat(e.packer->Position()), Flat(gun->Position())) > 6)
            {
                e.packing = false;
                Hint(std::string("Packing up the ") + e.weapon->displayName + " stopped.");
            }
            else if (!gun->Gunner())
            {
                // (the gunner out first)
                e.packed += dt;
                if (now >= e.nextHint && IsPlayer(e.packer))
                {
                    char text[96];
                    std::snprintf(text, sizeof text, "Packing up the %s: %d%%", e.weapon->displayName,
                                  static_cast<int>(std::min(1.0f, e.packed / e.weapon->packTime) * 100));
                    Hint(text);
                    e.nextHint = now + 1;
                }
                if (e.packed >= e.weapon->packTime)
                {
                    Emplacement done = std::move(e);
                    s_guns.erase(s_guns.begin() + i);
                    FinishPacking(done);
                    continue;
                }
            }
        }
        i++;
    }
}

// A gun of a team's kind that no team set up (placed in the mission): its
// kind (null: none).
const DeployedWeapon* PlacedKind(const EntityAI* vehicle)
{
    return vehicle && !EmplacementOf(vehicle) && vehicle->GetType()
               ? FindByVehicle(static_cast<const char*>(vehicle->GetType()->GetName()))
               : nullptr;
}

void StartPacking(EntityAI* vehicle, AIUnit* unit)
{
    Emplacement* e = EmplacementOf(vehicle);
    Transport* gun = dyn_cast<Transport>(vehicle);
    // (one placed in the mission: taken on by the group packing it, its parts
    // shared out among them, the nearest first, the one packing it first of all)
    if (!e && gun && unit)
    {
        if (const DeployedWeapon* w = PlacedKind(vehicle))
        {
            Emplacement placed;
            placed.weapon = w;
            placed.gun = vehicle;
            std::vector<std::pair<float, EntityAI*>> near;
            ForEachMember(unit->GetGroup(),
                          [&](int, AIUnit*, Person* person)
                          {
                              EntityAI* man = person;
                              if (man != unit->GetPerson() && Alive(man) && OnFoot(man))
                              {
                                  const float d = Distance(Flat(man->Position()), Flat(vehicle->Position()));
                                  if (d < 30)
                                  {
                                      near.push_back({d, man});
                                  }
                              }
                          });
            std::sort(near.begin(), near.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            placed.carrier.push_back(unit->GetPerson());
            for (size_t p = 1; p < w->parts.size(); p++)
            {
                placed.carrier.push_back(p - 1 < near.size() ? near[p - 1].second : unit->GetPerson());
            }
            s_guns.push_back(std::move(placed));
            e = &s_guns.back();
            LOG_INFO(AI, "Crew served: a placed {} taken on to be packed up", w->name);
        }
    }
    if (!e || !gun || e->packing || !unit)
    {
        return;
    }
    e->packing = true;
    e->packed = 0;
    e->packer = unit->GetPerson();
    if (Person* gunner = gun->Gunner())
    {
        Script(gunner, gun, "gpcsman action [\"GETOUT\", gpcsveh]");
    }
    // the rest of the team kneels at it to help, as a medic over a wounded man
    for (const auto& r : e->role)
    {
        AtWork(r, "CombatToMedic");
    }
    Hint(std::string("Packing up the ") + e->weapon->displayName + ".");
}

// --- a fire team's gun, ordered from the map -----------------------------------

bool InTeam(const EntityAI* ai, Team team)
{
    const AIUnit* unit = BrainOf(ai);
    return Alive(ai) && unit && unit->GetGroup() == PlayerGroup() && GetTeam(unit->ID() - 1) == team;
}

// The team's soldier (not the player) to set its gun up, its gunner: the one
// with the gun itself (the receiver), else any with a part; null: none.
EntityAI* TeamCarrier(AIGroup* group, Team team, const DeployedWeapon** weapon)
{
    EntityAI* best = nullptr;
    int bestPart = 1 << 20;
    ForEachMember(group,
                  [&](int id, AIUnit* unit, Person* person)
                  {
                      if (GetTeam(id - 1) != team || IsPlayer(person) || !Alive(person) || !unit->IsFreeSoldier() ||
                          BusyWithSetup(person))
                      {
                          return;
                      }
                      for (int i = 0; i < person->NWeaponSystems(); i++)
                      {
                          const WeaponType* wt = person->GetWeaponSystem(i);
                          int part = 0;
                          const DeployedWeapon* w = wt ? FindByPart((const char*)wt->GetName(), &part) : nullptr;
                          if (w && part < bestPart)
                          {
                              best = person;
                              bestPart = part;
                              *weapon = w;
                          }
                      }
                  });
    return best;
}

Emplacement* TeamEmplacement(Team team)
{
    for (Emplacement& e : s_guns)
    {
        for (const auto& r : e.role)
        {
            if (InTeam(r, team))
            {
                return &e;
            }
        }
    }
    return nullptr;
}

bool TeamSettingUp(Team team)
{
    for (const Setup& s : s_setups)
    {
        for (const auto& r : s.role)
        {
            if (InTeam(r, team))
            {
                return true;
            }
        }
    }
    return false;
}

// "Deploy": once the team is at the end of its route (or at once, with none)
// and has stopped, its carrier sets the gun up there, facing the way the
// route's end was ordered to face (or the way he faces).
struct PendingDeploy
{
    Team team;
    Vec2 facing; // zero: his own
    float since = 0;
    bool gathering = false; // the other carriers ordered to him
};
std::vector<PendingDeploy> s_deploys;
constexpr float DeployGiveUp = 120; // s

bool DeployPending(Team team)
{
    return std::any_of(s_deploys.begin(), s_deploys.end(), [&](const PendingDeploy& d) { return d.team == team; });
}

void UpdateDeploys(AIGroup* group, float now)
{
    for (size_t i = 0; i < s_deploys.size();)
    {
        PendingDeploy& d = s_deploys[i];
        const DeployedWeapon* w = nullptr;
        EntityAI* man = TeamCarrier(group, d.team, &w);
        bool done = !man || now - d.since > DeployGiveUp;
        if (!man)
        {
            Hint(std::string(Squad::TeamName(d.team)) + " has nobody left to set up its gun.");
        }
        else if (done)
        {
            Hint(std::string(Squad::TeamName(d.team)) + " could not set up the " + w->displayName +
                 ": its parts are not together.");
        }
        else if (Squad::Route(d.team).empty() && std::hypot(man->Speed().X(), man->Speed().Z()) < 0.5f)
        {
            AIUnit* unit = BrainOf(man);
            const PartCarriers carriers = FindCarriers(*w, Flat(man->Position()), Carriers(group), unit->ID());
            if (CanSetUp(*w, carriers))
            {
                const Vec2 facing = d.facing.x != 0 || d.facing.z != 0 ? d.facing : Flat(man->Direction());
                BeginSetup(man, unit, group, w, carriers, facing);
                done = true;
            }
            else if (!d.gathering)
            {
                // the rest of the parts to him (whoever in the squad has them)
                for (const std::string& part : w->parts)
                {
                    ForEachMember(group,
                                  [&](int, AIUnit* u, Person* person)
                                  {
                                      if (person != man && !IsPlayer(person) && Alive(person) && u->IsFreeSoldier() &&
                                          HasWeapon(person, part))
                                      {
                                          Script(person, nullptr, "gpcsman doMove " + ScriptPos(Flat(man->Position())));
                                      }
                                  });
                }
                d.gathering = true;
            }
        }
        if (done)
        {
            s_deploys.erase(s_deploys.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        i++;
    }
}

// --- actions ------------------------------------------------------------------

// The engine's action types for these (after the stock ones: saved values
// keep their meaning).
const UIActionType ActionSetUp = ATDeployWeapon;
const UIActionType ActionPackUp = ATPackWeapon;
} // namespace

void Update()
{
    const float now = GameNow();
    float dt = now - s_lastUpdate;
    s_lastUpdate = now;
    if (dt < 0 || dt > 1)
    {
        dt = 0; // a new mission, a loaded game
    }
    AIGroup* group = PlayerGroup();
    if (!group || !GWorld || GWorld->GetMode() == GModeNetware)
    {
        if (!s_pairs.empty() || !s_setups.empty() || !s_guns.empty() || !s_deploys.empty())
        {
            s_pairs.clear();
            s_setups.clear();
            s_guns.clear();
            s_ammo.clear();
            s_deploys.clear();
        }
        s_pairsGroup = nullptr;
        return;
    }
    UpdatePairs(group, now);
    UpdateDeploys(group, now);
    UpdateSetups(now, dt);
    UpdateGuns(now, dt);
    // (tests: the player sets up what he has in his hands after GP_TEST_CSSETUP
    // seconds, packs up the gun after GP_TEST_CSPACK; once each)
    if (const char* at = std::getenv("GP_TEST_CSSETUP"); at && now > std::atof(at))
    {
        static bool done = false;
        if (!done && GWorld->PlayerOn())
        {
            done = true;
            Man* man = dyn_cast<Man>(GWorld->PlayerOn());
            const WeaponType* hands = InHands(man);
            AIUnit* unit = man ? man->Brain() : nullptr;
            const DeployedWeapon* w = hands ? FindByPart((const char*)hands->GetName()) : nullptr;
            int found = 0;
            if (w && unit && unit->GetGroup())
            {
                const PartCarriers carriers = FindCarriers(*w, Flat(man->Position()), Carriers(unit->GetGroup()), unit->ID());
                for (int id : carriers.carrier)
                {
                    found += id >= 0 ? 1 : 0;
                }
            }
            LOG_INFO(AI, "GP test: in hands {}, kind {}, free {}, carriers {}", hands ? (const char*)hands->GetName() : "-",
                     w ? w->name : "-", unit && unit->IsFreeSoldier(), found);
            LOG_INFO(AI, "GP test: set up: {}", SetUp(man));
        }
    }
    if (const char* at = std::getenv("GP_TEST_CSPACK"); at && now > std::atof(at) && !s_guns.empty())
    {
        static bool done = false;
        if (!done && GWorld->PlayerOn())
        {
            done = true;
            StartPacking(s_guns.front().gun.GetLink(), GWorld->PlayerOn()->Brain());
            LOG_INFO(AI, "GP test: packing up the {}", s_guns.empty() ? "nothing" : s_guns.front().weapon->name);
        }
    }
}

TeamGunState TeamGun(Team team)
{
    AIGroup* group = PlayerGroup();
    if (!group || team == TeamMain)
    {
        return TeamGunState::None;
    }
    if (DeployPending(team) || TeamSettingUp(team))
    {
        return TeamGunState::Busy;
    }
    if (const Emplacement* e = TeamEmplacement(team))
    {
        return e->packing ? TeamGunState::Busy : TeamGunState::Deployed;
    }
    const DeployedWeapon* w = nullptr;
    return TeamCarrier(group, team, &w) ? TeamGunState::Parts : TeamGunState::None;
}

bool OrderDeploy(Team team)
{
    if (TeamGun(team) != TeamGunState::Parts)
    {
        return false;
    }
    PendingDeploy d;
    d.team = team;
    d.since = GameNow();
    const std::vector<Squad::RoutePoint>& route = Squad::Route(team);
    if (!route.empty())
    {
        d.facing = Flat(route.back().facing);
    }
    s_deploys.push_back(d);
    Hint(std::string(Squad::TeamName(team)) +
         (route.empty() ? ": setting up the gun here." : ": setting up the gun at the end of its route."));
    return true;
}

// The gun packed by its crew: the first of them `ours` allows.
// (the assistant packs it, the gunner getting out to help; else whoever is left)
template <class Ours>
bool PackByCrew(Emplacement* e, const Ours& ours)
{
    if (!e || e->packing)
    {
        return false;
    }
    EntityAI* packer = nullptr;
    for (int r :
         {static_cast<int>(Role::Assistant), static_cast<int>(Role::AmmoBearer), static_cast<int>(Role::Gunner)})
    {
        if (!packer && ours(e->role[r]))
        {
            packer = e->role[r];
        }
    }
    AIUnit* unit = packer ? BrainOf(packer) : nullptr;
    if (!unit)
    {
        return false;
    }
    StartPacking(e->gun, unit);
    return true;
}

bool OrderPackUp(Team team)
{
    return PackByCrew(TeamEmplacement(team), [&](const EntityAI* man) { return InTeam(man, team); });
}

bool PackUp(const EntityAI* gunner)
{
    for (Emplacement& e : s_guns)
    {
        if (gunner && e.gun && e.role[static_cast<int>(Role::Gunner)] == gunner)
        {
            return PackByCrew(&e, [](const EntityAI* man) { return Alive(man); });
        }
    }
    return false;
}

bool CancelDeploy(Team team)
{
    const size_t before = s_deploys.size();
    s_deploys.erase(
        std::remove_if(s_deploys.begin(), s_deploys.end(), [&](const PendingDeploy& d) { return d.team == team; }),
        s_deploys.end());
    return s_deploys.size() != before;
}

float ReloadSpeed(const EntityAI* man)
{
    const Pair* p = PairOf(man);
    if (!p || !p->beside)
    {
        return 1;
    }
    const WeaponType* hands = InHands(man);
    return hands && stricmp(hands->GetName(), p->weapon->weapon) == 0 ? p->weapon->reloadSpeed : 1;
}

float ReloadTimeFactor(const EntityAI* ai)
{
    if (const float speed = ReloadSpeed(ai); speed != 1)
    {
        return 1 / speed;
    }
    for (const Emplacement& e : s_guns)
    {
        if (e.gun != ai)
        {
            continue;
        }
        const EntityAI* assistant = e.role[static_cast<int>(Role::Assistant)];
        if (Alive(assistant) && OnFoot(assistant) &&
            Distance(Flat(assistant->Position()), Flat(ai->Position())) <= e.weapon->assistantRange)
        {
            return e.weapon->reloadFactor;
        }
    }
    return 1;
}

float Steady(const EntityAI* man)
{
    const Pair* p = PairOf(man);
    if (!p || !p->beside)
    {
        return 1;
    }
    const WeaponType* hands = InHands(man);
    const EntityAI* loader = p->loader;
    const bool holding =
        Alive(loader) && Distance(Flat(loader->Position()), Flat(man->Position())) <= p->weapon->holdRange;
    return holding && hands && stricmp(hands->GetName(), p->weapon->weapon) == 0 ? p->weapon->steady : 1;
}

bool Assisted(const EntityAI* man)
{
    return ReloadSpeed(man) != 1;
}

float AloneHold(const EntityAI* man, const WeaponType* weapon)
{
    if (!weapon || Assisted(man))
    {
        return 0;
    }
    const LoadedWeapon* w = FindLoaded(static_cast<const char*>(weapon->GetName()));
    return w ? w->aloneHold : 0;
}

int TakeLoaderRound(EntityAI* gunner, int slotIndex)
{
    const Pair* p = PairOf(gunner);
    EntityAI* loader = p ? p->loader.GetLink() : nullptr;
    if (!p || !p->beside || !Alive(loader) || slotIndex < 0 || slotIndex >= gunner->NMagazineSlots())
    {
        return -1;
    }
    // (only for the loaded weapon: not his rifle, from the assistant's rifle magazines)
    const MagazineSlot& slot = gunner->GetMagazineSlot(slotIndex);
    const MuzzleType* muzzle = slot._muzzle;
    if (s_feeding || !muzzle || !slot._weapon || stricmp(slot._weapon->GetName(), p->weapon->weapon) != 0)
    {
        return -1;
    }
    for (int i = 0; i < loader->NMagazines(); i++)
    {
        Ref<Magazine> m = const_cast<Magazine*>(loader->GetMagazine(i));
        if (!m || m->_ammo <= 0 || !muzzle->CanUse(m->_type) || loader->IsMagazineUsed(m))
        {
            continue;
        }
        loader->RemoveMagazine(m);
        return gunner->AddMagazine(m, true);
    }
    return -1;
}

void AddOwnActions(Man* man, UIActions& actions, AIUnit* unit)
{
    if (!man || !unit || unit->GetPerson() != man || PlayerGroup() == nullptr || unit->GetGroup() != PlayerGroup())
    {
        return;
    }
    if (const DeployedWeapon* w = SetupOffer(man, nullptr))
    {
        (void)w;
        actions.Add(ActionSetUp, man, 0.6f, 0, true, true);
    }
}

void AddVehicleActions(EntityAI* vehicle, UIActions& actions, AIUnit* unit)
{
    Emplacement* e = EmplacementOf(vehicle);
    if ((!e && !PlacedKind(vehicle)) || (e && e->packing) || !unit || unit->GetGroup() != PlayerGroup())
    {
        return;
    }
    Person* person = unit->GetPerson();
    const bool inIt = unit->GetVehicleIn() == vehicle;
    if (!inIt && (!unit->IsFreeSoldier() || Distance(Flat(person->Position()), Flat(vehicle->Position())) > 4))
    {
        return;
    }
    actions.Add(ActionPackUp, vehicle, 0.45f, 0, true, true);
}

bool SetUp(Man* man)
{
    if (!man || !SetupOffer(man, nullptr))
    {
        return false;
    }
    StartSetup(man);
    return true;
}

bool OnGun(const EntityAI* ai)
{
    for (const Emplacement& e : s_guns)
    {
        if (e.role[static_cast<int>(Role::Gunner)] == ai && e.gun)
        {
            return true;
        }
    }
    return false;
}

bool Perform(const UIAction& action, AIUnit* unit)
{
    if (action.type == ActionSetUp)
    {
        if (Man* man = dyn_cast<Man>(action.target.GetLink()))
        {
            StartSetup(man);
        }
        return true;
    }
    if (action.type == ActionPackUp)
    {
        StartPacking(action.target.GetLink(), unit);
        return true;
    }
    return false;
}

RString ActionName(const UIAction& action)
{
    if (action.type == ActionSetUp)
    {
        EntityAI* target = action.target.GetLink();
        const WeaponType* hands = InHands(target);
        const DeployedWeapon* w = hands ? FindByPart((const char*)hands->GetName()) : nullptr;
        return RString((std::string("Set up ") + (w ? w->displayName : "the gun")).c_str());
    }
    if (action.type == ActionPackUp)
    {
        const Emplacement* e = EmplacementOf(action.target.GetLink());
        const DeployedWeapon* w = e ? e->weapon : PlacedKind(action.target.GetLink());
        return RString((std::string("Pack up ") + (w ? w->displayName : "the gun")).c_str());
    }
    return RString();
}
} // namespace Poseidon::CrewServed
