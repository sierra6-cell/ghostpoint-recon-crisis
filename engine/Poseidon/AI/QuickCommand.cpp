#include <Poseidon/AI/QuickCommand.hpp>
#include <Poseidon/AI/FieldRepair.hpp>
#include <Poseidon/AI/QuickCommandWheel.hpp>
#include <Poseidon/AI/SquadControl.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/Core/Config/UserConfig.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/Input/InputSubsystem.hpp>
#include <Poseidon/Input/TapHold.hpp>
#include <Poseidon/UI/InGame/InGameUI.hpp>
#include <Poseidon/UI/InGame/InGameUIImpl.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/World/Entities/Vehicles/Transport.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/World.hpp>

#include <cstdio>
#include <Poseidon/AI/FirstAid.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>
#include <string>
#include <vector>

namespace Poseidon::QuickCommand
{
namespace
{
enum class Page
{
    Orders,
    Rules,
    Posture,
};

enum class Act
{
    None,
    Move,
    Assault,
    Engage,
    Aid,
    Repair,
    Suppress,
    Regroup,
    Hold,
    FallBack,
    GetIn,
    GetOut,
    RulesPage,
    PosturePage,
    Back,
    SetRules,
    SetStance,
    SetPace,
};

struct Item
{
    Act act = Act::None;
    int value = 0;
    std::string label;
    bool now = false; // (what the team is on)
};

// What is under the marker.
struct Seen
{
    OLink<EntityAI> enemy, vehicle; // a known enemy; a friendly or empty vehicle with room
    std::string enemyName, vehicleName;
    OLink<Man> casualty; // one of ours down where it points
};

bool s_open = false;
Page s_page = Page::Orders;
Team s_team = TeamMain;
float s_x = 0, s_y = 0;      // the pointer, in wheel radii
bool s_keyDown = false;      // the key that opened it, not let go yet
bool s_targetTapped = false;
Foundation::UITime s_updated, s_opened;
TapHold s_key;
Vector3 s_point = VZero;
Seen s_seen;

// The mouse's travel across the wheel, against its travel in the view.
constexpr float PointerSpeed = 7;
// Let go sooner than this, the key only opened the menu.
constexpr float HeldOpen = 0.25f;

const PackedColor Ink(110, 215, 100, 230), Bright(170, 255, 140, 245), Faint(110, 215, 100, 110), Red(240, 60, 45, 245),
    Shade(8, 16, 8, 150);

void Hint(const std::string& text)
{
    if (GWorld->UI())
    {
        GWorld->UI()->ShowHint(text.c_str());
    }
}

bool InTeam(AIGroup* group, int slot, Team team)
{
    AIUnit* unit = group->UnitWithID(slot + 1);
    return unit && unit->GetLifeState() == AIUnit::LSAlive && unit->GetPerson() && unit->GetPerson() != GWorld->PlayerOn() &&
           (team == TeamMain || GetTeam(slot) == team);
}

PackedBoolArray Members(AIGroup* group, Team team)
{
    PackedBoolArray list;
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (InTeam(group, i, team))
        {
            list.Set(i, true);
        }
    }
    return list;
}

bool SomeoneIn(AIGroup* group, Team team)
{
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (InTeam(group, i, team))
        {
            return true;
        }
    }
    return false;
}

bool SomeoneAboard(AIGroup* group, Team team)
{
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (InTeam(group, i, team) && group->UnitWithID(i + 1)->GetVehicleIn())
        {
            return true;
        }
    }
    return false;
}

// The next team with anyone in it to order, the whole squad among them.
Team NextTeam(AIGroup* group, Team team, int step)
{
    static const Team order[] = {TeamMain, Squad::Alpha, Squad::Bravo, Squad::Charlie};
    int at = 0;
    for (int i = 0; i < 4; i++)
    {
        at = order[i] == team ? i : at;
    }
    for (int i = 0; i < 4; i++)
    {
        at = (at + step + 4) % 4;
        if (SomeoneIn(group, order[at]))
        {
            return order[at];
        }
    }
    return TeamMain;
}

// The enemy or the vehicle nearest the view's middle, of those the squad knows.
Seen LookAt(AIGroup* group)
{
    Seen seen;
    const Camera* camera = GScene ? GScene->GetCamera() : nullptr;
    AICenter* center = group->GetCenter();
    Person* player = GWorld->PlayerOn();
    if (!camera || !center || !player || !player->Brain())
    {
        return seen;
    }
    const EntityAI* own = player->Brain()->GetVehicle();
    float bestEnemy = -1, bestVehicle = -1;
    const TargetList& targets = group->GetTargetList();
    for (int i = 0; i < targets.Size(); i++)
    {
        const Target* t = targets[i];
        if (!t || !t->idExact || !t->type || t->destroyed || t->vanished || !t->IsKnown() || t->idExact == own)
        {
            continue;
        }
        const Vector3 to = t->AimingPosition() - camera->Position();
        const float dist = to.Size();
        if (dist < 0.5f)
        {
            continue;
        }
        const float cosine = to.DotProduct(camera->Direction()) / dist;
        if (!UnderMarker(cosine))
        {
            continue;
        }
        const std::string name = static_cast<const char*>(t->type->GetDisplayName());
        if (center->IsEnemy(t->side))
        {
            // (lost sight of for long: no longer there, for all he knows)
            if (cosine > bestEnemy && Glob.time - t->lastSeen < 60)
            {
                bestEnemy = cosine;
                seen.enemy = t->idExact;
                seen.enemyName = name;
            }
        }
        else if (const Transport* veh = dyn_cast<Transport>(t->idExact.GetLink());
                 veh && dist < 150 && cosine > bestVehicle && !veh->IsDammageDestroyed() &&
                 (veh->QCanIGetInAny() || FieldRepair::CanSend(group, veh)))
        {
            bestVehicle = cosine;
            seen.vehicle = t->idExact;
            seen.vehicleName = name;
        }
    }
    return seen;
}

std::vector<Item> Items(AIGroup* group)
{
    const Squad::Orders& now = Squad::TeamOrders(s_team);
    auto rules = [&](Squad::Rules r) { return Item{Act::SetRules, int(r), Squad::RulesName(r), now.rules == r}; };
    auto stance = [&](Squad::Stance s) { return Item{Act::SetStance, int(s), Squad::StanceName(s), now.stance == s}; };
    auto pace = [&](Squad::Pace p, const char* name) { return Item{Act::SetPace, int(p), name, now.pace == p}; };
    switch (s_page)
    {
        case Page::Rules:
            return {rules(Squad::Rules::Assault),    {}, rules(Squad::Rules::Aggressive), {}, {Act::Back, 0, "Back"}, {},
                    rules(Squad::Rules::Recon), rules(Squad::Rules::ReturnFire)};
        case Page::Posture:
            return {stance(Squad::Stance::Up),
                    pace(Squad::Pace::Fast, "Move fast"),
                    pace(Squad::Pace::Normal, "Normal speed"),
                    pace(Squad::Pace::Walk, "Walk"),
                    {Act::Back, 0, "Back"},
                    stance(Squad::Stance::Prone),
                    stance(Squad::Stance::Crouch),
                    stance(Squad::Stance::Auto)};
        default:
            break;
    }
    return {{Act::Move, 0, "Move there"},
            s_seen.enemy      ? Item{Act::Engage, 0, "Engage " + s_seen.enemyName}
            : s_seen.casualty ? Item{Act::Aid, 0, "Aid " + FirstAid::NameOf(s_seen.casualty)}
            : s_seen.vehicle && FieldRepair::CanSend(group, s_seen.vehicle)
                ? Item{Act::Repair, 0, "Repair " + s_seen.vehicleName}
                              : Item{Act::Assault, 0, "Assault there"},
            {Act::Suppress, 0, s_seen.enemy ? "Suppress " + s_seen.enemyName : "Suppress there"},
            {Act::Regroup, 0, "Regroup on me"},
            {Act::Hold, 0, "Hold"},
            s_seen.vehicle                  ? Item{Act::GetIn, 0, "Get in " + s_seen.vehicleName}
            : SomeoneAboard(group, s_team) ? Item{Act::GetOut, 0, "Get out"}
                                           : Item{Act::FallBack, 0, "Fall back"},
            {Act::RulesPage, 0, std::string("Rules: ") + Squad::RulesName(now.rules)},
            {Act::PosturePage, 0, "Stance, speed"}};
}

void Close()
{
    s_open = false;
    s_seen = Seen();
}

// Gives the order; whether the menu closes on it.
bool Give(AIGroup* group, const Item& item)
{
    const std::string who = Squad::TeamName(s_team);
    char metres[24];
    Person* player = GWorld->PlayerOn();
    snprintf(metres, sizeof(metres), " (%.0f m)", player ? s_point.Distance(player->Position()) : 0.0f);
    Squad::Orders orders = Squad::TeamOrders(s_team);
    bool ok = true;
    std::string said;
    auto command = [&](Command::Message message, EntityAI* target)
    {
        Squad::StopPlans(s_team);
        Command cmd;
        cmd._message = message;
        cmd._context = Command::CtxUI;
        cmd._target = target;
        group->SendCommand(cmd, Members(group, s_team));
    };
    switch (item.act)
    {
        case Act::RulesPage:
        case Act::PosturePage:
        case Act::Back:
            s_page = item.act == Act::RulesPage ? Page::Rules : item.act == Act::PosturePage ? Page::Posture : Page::Orders;
            s_x = s_y = 0;
            return false;
        case Act::Move:
        {
            bool bounding = false;
            ok = Squad::AdvanceTeam(group, s_team, s_point, &bounding);
            said = (bounding ? "bounding forward" : "move") + std::string(metres);
            break;
        }
        case Act::Assault:
            // at the double, firing at what they see
            orders.rules = Squad::Rules::Assault;
            orders.pace = Squad::Pace::Fast;
            orders.stance = Squad::Stance::Auto;
            ok = Squad::OrderAll(group, s_team, orders) && Squad::AdvanceTeam(group, s_team, s_point);
            said = "assault" + std::string(metres);
            break;
        case Act::Engage:
            ok = s_seen.enemy && SomeoneIn(group, s_team);
            if (ok)
            {
                command(Command::AttackAndFire, s_seen.enemy);
            }
            said = "engage " + s_seen.enemyName;
            break;
        case Act::Aid:
            // (the medic, else the nearest rifleman: it tells who goes)
            FirstAid::CallForAid(s_seen.casualty);
            return true;
        case Act::Repair:
            // (the squad's engineer)
            FieldRepair::Send(group, s_seen.vehicle);
            return true;
        case Act::Suppress:
        {
            const Vector3 at = s_seen.enemy ? s_seen.enemy->Position() : s_point;
            ok = false;
            for (Team team : Squad::FireTeams)
            {
                if ((s_team == TeamMain || s_team == team) && SomeoneIn(group, team))
                {
                    ok = Squad::AddSuppressPoint(group, team, at, false) >= 0 || ok;
                }
            }
            said = "suppress" + (s_seen.enemy ? " " + s_seen.enemyName : std::string(metres));
            break;
        }
        case Act::Regroup:
            Squad::StopPlans(s_team);
            ok = Squad::OrderRegroup(group, s_team);
            said = "regroup on me";
            break;
        case Act::Hold:
            Squad::StopPlans(s_team);
            ok = Squad::OrderHold(group, s_team);
            said = "hold position";
            break;
        case Act::FallBack:
            ok = Squad::OrderRetreat(group, s_team);
            said = "fall back";
            break;
        case Act::GetIn:
            ok = s_seen.vehicle && SomeoneIn(group, s_team);
            if (ok)
            {
                command(Command::GetIn, s_seen.vehicle);
            }
            said = "get in " + s_seen.vehicleName;
            break;
        case Act::GetOut:
            command(Command::GetOut, nullptr);
            said = "get out";
            break;
        case Act::SetRules:
            orders.rules = Squad::Rules(item.value);
            ok = Squad::OrderAll(group, s_team, orders);
            said = "rules of engagement " + item.label;
            break;
        case Act::SetStance:
            orders.stance = Squad::Stance(item.value);
            ok = Squad::OrderAll(group, s_team, orders);
            said = "stance " + item.label;
            break;
        case Act::SetPace:
            orders.pace = Squad::Pace(item.value);
            ok = Squad::OrderAll(group, s_team, orders);
            said = item.label;
            break;
        default:
            return false;
    }
    Hint(ok ? who + ": " + said : who + ": nobody to order");
    return true;
}

// Whether the key does something else tapped: a vehicle's next target, or that
// of a weapon that locks on.
bool KeyShared(const Person* player, const EntityAI* vehicle)
{
    if (vehicle != player)
    {
        return true;
    }
    const int slot = vehicle->SelectedWeapon();
    const MuzzleType* muzzle =
        slot >= 0 && slot < vehicle->NMagazineSlots() ? vehicle->GetMagazineSlot(slot)._muzzle : nullptr;
    return muzzle && (muzzle->_canBeLocked == 2 || (muzzle->_canBeLocked == 1 && USER_CONFIG.IsEnabled(DTAutoGuideAT)));
}
} // namespace

bool IsOpen()
{
    // (not brought up to date: a cutscene, the pause menu, him dead)
    return s_open && Glob.uiTime - s_updated < 0.5f;
}

bool TargetTapped()
{
    const bool tapped = s_targetTapped;
    s_targetTapped = false;
    return tapped;
}

void Update(AIGroup* group, bool leader)
{
    const float since = Glob.uiTime - s_updated;
    s_updated = Glob.uiTime;
    s_targetTapped = false;
    auto& input = InputSubsystem::Instance();
    Person* player = GWorld->PlayerOn();
    AIUnit* me = player ? player->Brain() : nullptr;
    const EntityAI* vehicle = me ? me->GetVehicle() : nullptr;
    const bool allowed = leader && vehicle && SomeoneIn(group, TeamMain) && !GWorld->HasMap() && !GWorld->GetPlayerSuspended();
    if (!allowed || since > 0.5f)
    {
        Close();
    }
    if (!allowed)
    {
        s_key.Update(false, false, false, since);
        return;
    }

    const bool down = input.GetAction(UALockTargets) > 0;
    const bool pressed = input.GetActionToDo(UALockTargets); // (taken: not the next target too)
    if (!s_open)
    {
        bool open = pressed;
        if (KeyShared(player, vehicle))
        {
            s_targetTapped = s_key.Update(down, pressed, true, since);
            open = s_key.Held();
        }
        // (held on after an order was given with it: not again till pressed)
        if (!open || (s_keyDown && down && !pressed))
        {
            s_keyDown = s_keyDown && down;
            return;
        }
        s_open = true;
        s_keyDown = true;
        s_opened = Glob.uiTime;
        s_page = Page::Orders;
        s_x = s_y = 0;
        s_team = SomeoneIn(group, Squad::SelectedTeam()) ? Squad::SelectedTeam() : TeamMain;
    }
    else if (pressed)
    {
        Close();
        s_keyDown = true;
        return;
    }

    // the team: the wheel, or the teams' own keys
    const float scroll = input.ConsumeCursorScroll();
    if (scroll != 0)
    {
        s_team = NextTeam(group, s_team, scroll < 0 ? +1 : -1);
    }
    for (Team team : Squad::FireTeams)
    {
        const UserAction key = team == Squad::Alpha ? UATeamAlpha : team == Squad::Bravo ? UATeamBravo : UATeamCharlie;
        if (input.GetActionToDo(key) && SomeoneIn(group, team))
        {
            s_team = s_team == team ? TeamMain : team;
        }
    }
    if (!SomeoneIn(group, s_team))
    {
        s_team = TeamMain;
    }

    // the right button held looks round as ever, and only that (no sight up, no
    // zoom: World.cpp); without it the mouse picks
    input.TakeMouseRightPress();
    if (!input.IsMouseButtonDown(1))
    {
        const float dx = input.ConsumeCursorDeltaX(), dy = input.ConsumeCursorDeltaY();
        Push(s_x, s_y, dx * PointerSpeed, dy * PointerSpeed * (input.IsReverseMouse() ? -1.f : 1.f));
    }
    s_point = Squad::AimedPoint();
    s_seen = LookAt(group);
    s_seen.casualty = s_seen.enemy ? nullptr : FirstAid::NearestCasualty(s_point, 4);

    const bool click = input.TakeMouseLeft(); // (his weapon does not fire)
    bool letGo = false;
    if (s_keyDown && !down)
    {
        s_keyDown = false;
        letGo = Glob.uiTime - s_opened > HeldOpen;
    }
    if (!click && !letGo)
    {
        return;
    }
    const int slot = SlotAt(s_x, s_y);
    const std::vector<Item> items = Items(group);
    if (slot < 0 || items[slot].act == Act::None)
    {
        if (click)
        {
            Close();
        }
        return;
    }
    if (Give(group, items[slot]))
    {
        Close();
    }
}

void Draw(Font* font)
{
    Person* player = GWorld->PlayerOn();
    AIUnit* me = player ? player->Brain() : nullptr;
    AIGroup* group = me ? me->GetGroup() : nullptr;
    if (!IsOpen() || !group || !font)
    {
        return;
    }
    const float w = GEngine->Width2D(), h = GEngine->Height2D();
    const Rect2DPixel clip(0, 0, w, h);
    const MipInfo plain = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
    const float thick = std::max(1.0f, h / 540);
    auto line = [&](float x0, float y0, float x1, float y1, PackedColor color)
    {
        const float len = std::max(std::hypot(x1 - x0, y1 - y0), 1e-3f);
        const float nx = -(y1 - y0) / len, ny = (x1 - x0) / len;
        const int strokes = static_cast<int>(std::lround(thick));
        for (int k = 0; k < strokes; k++)
        {
            const float o = k - 0.5f * (strokes - 1);
            GEngine->DrawLine(Line2DPixel(x0 + nx * o, y0 + ny * o, x1 + nx * o, y1 + ny * o), color, color, clip);
        }
    };
    auto arc = [&](float cx, float cy, float r, float from, float to, PackedColor color)
    {
        const int n = std::max(2, static_cast<int>(std::ceil((to - from) * 6)));
        for (int k = 0; k < n; k++)
        {
            const float a = from + (to - from) * k / n, b = from + (to - from) * (k + 1) / n;
            line(cx + r * std::cos(a), cy + r * std::sin(a), cx + r * std::cos(b), cy + r * std::sin(b), color);
        }
    };
    constexpr float turn = 6.2831853f;
    const float size = 0.026f, small = 0.022f;
    auto text = [&](float cx, float cy, float textSize, PackedColor color, const std::string& what)
    {
        const float tw = GEngine->GetTextWidth(textSize, font, what.c_str());
        GEngine->DrawText(Point2DFloat(cx / w - 0.5f * tw, cy / h - 0.5f * textSize), textSize, font, color, what.c_str());
    };

    // where the orders go: a ring in the middle of the view, a bracket on each
    // side; red with a known enemy under it
    {
        const float cx = 0.5f * w, cy = 0.5f * h, r = 0.04f * h, side = 1.45f * r, arm = 0.4f * r;
        const PackedColor color = s_seen.enemy ? Red : Bright;
        arc(cx, cy, r, 0, turn, color);
        for (float s : {-1.f, 1.f})
        {
            line(cx + s * side, cy - r, cx + s * side, cy + r, color);
            line(cx + s * side, cy - r, cx + s * (side - arm), cy - r, color);
            line(cx + s * side, cy + r, cx + s * (side - arm), cy + r, color);
        }
        char metres[32];
        const Vector3 at = s_seen.enemy ? s_seen.enemy->Position() : s_point;
        snprintf(metres, sizeof(metres), "%.0f m", at.Distance(player->Position()));
        text(cx, cy + 1.5f * r, small, color,
             s_seen.enemy     ? s_seen.enemyName + "  " + metres
             : s_seen.vehicle ? s_seen.vehicleName + "  " + metres
                              : std::string(metres));
    }

    // the wheel, round the marker: what he looks at stays clear inside it (the
    // owner 12-28)
    const float r = 0.24f * h, cx = 0.5f * w, cy = 0.5f * h;
    const std::vector<Item> items = Items(group);
    const int picked = SlotAt(s_x, s_y);
    text(cx, cy - 0.32f * r, size, Bright, Squad::TeamName(s_team));
    // (the way the mouse has pushed: a stroke between the marker and the orders)
    if (picked >= 0)
    {
        const float len = std::max(std::hypot(s_x, s_y), 1e-3f), ux = s_x / len, uy = s_y / len;
        line(cx + 0.45f * r * ux, cy + 0.45f * r * uy, cx + 0.72f * r * ux, cy + 0.72f * r * uy, Bright);
    }
    for (int i = 0; i < Slots; i++)
    {
        const Item& item = items[i];
        if (item.act == Act::None)
        {
            continue;
        }
        const float a = turn * i / Slots;
        // (wider than high: the labels lie across)
        const float x = cx + 1.25f * r * std::sin(a), y = cy - r * std::cos(a);
        const bool here = i == picked;
        const bool hostile = item.act == Act::Engage || (item.act == Act::Suppress && s_seen.enemy);
        const PackedColor color = hostile ? Red : here || item.now ? Bright : Ink;
        const float tw = GEngine->GetTextWidth(size, font, item.label.c_str()) * w + 0.02f * h, th = (size + 0.014f) * h;
        GEngine->Draw2D(plain, here ? PackedColor(40, 90, 36, 215) : Shade, Rect2DPixel(x - 0.5f * tw, y - 0.5f * th, tw, th),
                        clip);
        if (here || item.now)
        {
            const float x0 = x - 0.5f * tw, x1 = x + 0.5f * tw, y0 = y - 0.5f * th, y1 = y + 0.5f * th;
            const PackedColor edge = here ? Bright : Faint;
            line(x0, y0, x1, y0, edge);
            line(x1, y0, x1, y1, edge);
            line(x1, y1, x0, y1, edge);
            line(x0, y1, x0, y0, edge);
        }
        text(x, y, size, color, item.label);
    }
    text(cx, cy + 1.22f * r, small * 0.85f, Faint, "click: order   wheel: team   hold right: look");
}
} // namespace Poseidon::QuickCommand
