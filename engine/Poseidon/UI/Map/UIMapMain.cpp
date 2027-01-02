#include <Poseidon/UI/Map/UIMap.hpp>
#include <Poseidon/Game/Campaign/Campaign.hpp>
#include <Poseidon/UI/Map/UIMapCommon.hpp>
#include <Poseidon/Core/Config/EngineConfig.hpp>
#include <Poseidon/Core/Config/UserConfig.hpp>
#include <Poseidon/Core/Version.hpp>
#include <Poseidon/Core/resincl.hpp>
#include <SDL3/SDL_scancode.h>
#include <Poseidon/Input/InputSubsystem.hpp>
#include <SDL3/SDL_keycode.h>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/Terrain/Roads.hpp>
#include <Poseidon/World/Detection/Detector.hpp>
#include <Poseidon/Game/Commands/GameStateExt.hpp>
#include <Poseidon/Network/Network.hpp>
#include <Poseidon/Game/Chat.hpp>
#include <Poseidon/UI/Locale/StringtableExt.hpp>
#include <Poseidon/Foundation/Strings/StrFormat.hpp>
#include <Poseidon/Game/UiActions.hpp>
#include <Poseidon/Dev/Diag/DiagModes.hpp>
#include <Poseidon/Dev/Debug/DebugCheats.hpp>
#include <Poseidon/AI/AIRadio.hpp>
#include <Poseidon/AI/SquadControl.hpp>
#include <Poseidon/AI/CrewServed.hpp>
#include <Poseidon/UI/InGame/InGameUIImpl.hpp>
#include <float.h>
#include <limits.h>
#include <string.h>
#include <cmath>
#include <Poseidon/Foundation/Common/FltOpts.hpp>
#include <Poseidon/Foundation/Containers/Array.hpp>
#include <Poseidon/Foundation/Containers/BoolArray.hpp>
#include <Poseidon/Foundation/Enums/EnumNames.hpp>
#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <Poseidon/Foundation/Math/Math3DP.hpp>
#include <Poseidon/Foundation/Math/MathDefs.hpp>
#include <Poseidon/Foundation/Strings/RString.hpp>
#include <Poseidon/Foundation/Types/LLinks.hpp>
#include <Poseidon/Foundation/Types/Pointers.hpp>
#include <Poseidon/Foundation/platform.hpp>

using Poseidon::Foundation::EnumName;

using namespace Poseidon::Dev;

#define EXPOSURE_COEF 50.0F

using namespace Poseidon;
MainMapInfo GMainMapInfo;

CStaticMapMain::CStaticMapMain(ControlsContainer* parent, int idc, const ParamEntry& cls)
#if _ENABLE_CHEATS
    : CStaticMap(parent, idc, cls, 0.001, 0.5, 0.16)
#else
    : CStaticMap(parent, idc, cls, 0.05, 0.5, 0.16)
#endif
{
#if _ENABLE_CHEATS
    _showUnits = false;
    _showTargets = false;
    _showSensors = false;
    _showVariables = false;
#endif
    _activeMarker = -1;

    _infoCommand.Load(cls >> "Command");
    _colorActiveMarker = GetPackedColor(cls >> "ActiveMarker" >> "color");
    _sizeActiveMarker = cls >> "ActiveMarker" >> "size";

    _iconPosition = GEngine->TextBank()->Load(GetPictureName(Pars >> "CfgInGameUI" >> "Cursor" >> "mission"));

    GMainMapInfo.Clear();
}

namespace Poseidon
{
void SetCommandState(int id, CommandState state, AISubgroup* subgrp)
{
    AIGroup* grp = subgrp->GetGroup();
    for (int i = 0; i < GMainMapInfo.commands.Size();)
    {
        CommandInfo& cmd = GMainMapInfo.commands[i];
        if (cmd.grp == grp && cmd.id == id)
        {
            cmd.state = state;
            cmd.subgrp = subgrp;
            i++;
        }
        else if (cmd.subgrp == subgrp)
        {
            GMainMapInfo.commands.Delete(i);
        }
        else
        {
            i++;
        }
    }
}
} // namespace Poseidon

void AddUnitInfo(AIUnit* unit)
{
    if (!unit)
    {
        return;
    }
    DisplayMap* display = dynamic_cast<DisplayMainMap*>(GWorld->Map());
    if (!display)
    {
        return;
    }
    CStaticMapMain* map = display->GetMap();
    if (!map)
    {
        return;
    }
    map->AddUnitInfo(unit);
}

void AddEnemyInfo(TargetType* id, const VehicleType* type, int x, int z)
{
    if (!id)
    {
        return;
    }
    DisplayMap* display = dynamic_cast<DisplayMainMap*>(GWorld->Map());
    if (!display)
    {
        return;
    }
    CStaticMapMain* map = display->GetMap();
    if (!map)
    {
        return;
    }
    map->AddEnemyInfo(id, type, x, z);
}

void CStaticMapMain::AddUnitInfo(AIUnit* unit)
{
    PoseidonAssert(unit);
    int index = -1;
    for (int i = 0; i < GMainMapInfo.unitInfo.Size(); i++)
    {
        if (GMainMapInfo.unitInfo[i].unit == unit)
        {
            index = i;
            break;
        }
    }
    if (index < 0)
    {
        index = GMainMapInfo.unitInfo.Add();
    }
    MapUnitInfo& info = GMainMapInfo.unitInfo[index];
    info.unit = unit;
    info.time = Glob.clock.GetTimeOfDay();
    if (info.time >= 1.0)
    {
        info.time--;
    }
    info.time *= 24;
    float coef = 100.0 / (LandGrid * LandRange);
    Vector3Val pos = unit->Position();
    info.x = toIntFloor(coef * pos.X());
    info.z = toIntFloor(coef * pos.Z());
}

void CStaticMapMain::AddEnemyInfo(TargetType* id, const VehicleType* type, int x, int z)
{
    PoseidonAssert(id);
    int index = -1;
    for (int i = 0; i < GMainMapInfo.enemyInfo.Size(); i++)
    {
        if (GMainMapInfo.enemyInfo[i].id == id)
        {
            index = i;
            break;
        }
    }
    if (index < 0)
    {
        index = GMainMapInfo.enemyInfo.Add();
    }
    MapEnemyInfo& info = GMainMapInfo.enemyInfo[index];
    info.id = id;
    info.type = type;
    info.time = Glob.clock.GetTimeOfDay();
    if (info.time >= 1.0)
    {
        info.time--;
    }
    info.time *= 24;
    info.x = x;
    info.z = z;
}

template <>
const EnumName* Poseidon::Foundation::GetEnumNames(CommandState dummy)
{
    static const EnumName CommandStateNames[] = {EnumName(CSSent, "SENT"), EnumName(CSReceived, "RECEIVED"),
                                                 EnumName(CSSucceed, "SUCCEED"), EnumName(CSFailed, "FAILED"),
                                                 EnumName()};
    return CommandStateNames;
}

LSError CommandInfo::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(ar.SerializeRef("Group", grp, 1))
    PARAM_CHECK(ar.Serialize("id", id, 1))
    PARAM_CHECK(ar.SerializeEnum("state", state, 1))
    PARAM_CHECK(ar.SerializeRef("Subgroup", subgrp, 1))
    PARAM_CHECK(ar.Serialize("position", position, 1))
    return LSOK;
}

LSError MapUnitInfo::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(ar.SerializeRef("Unit", unit, 1))
    PARAM_CHECK(ar.Serialize("time", time, 1))
    PARAM_CHECK(ar.Serialize("x", x, 1))
    PARAM_CHECK(ar.Serialize("z", z, 1))
    return LSOK;
}

LSError MapEnemyInfo::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(ar.SerializeRef("Target", id, 1))
    PARAM_CHECK(Poseidon::Serialize(ar, "type", type, 1))
    PARAM_CHECK(ar.Serialize("time", time, 1))
    PARAM_CHECK(ar.Serialize("x", x, 1))
    PARAM_CHECK(ar.Serialize("z", z, 1))
    return LSOK;
}

LSError MainMapInfo::Serialize(ParamArchive& ar)
{
    PARAM_CHECK(ar.Serialize("Commands", commands, 1))
    PARAM_CHECK(ar.Serialize("UnitInfo", unitInfo, 1))
    PARAM_CHECK(ar.Serialize("EnemyInfo", enemyInfo, 1))
    return LSOK;
}

void MainMapInfo::Clear()
{
    unitInfo.Clear();
    enemyInfo.Clear();
    commands.Clear();
}

LSError SerializeMapInfo(ParamArchive& ar, RString name, int minVersion)
{
    PARAM_CHECK(ar.Serialize(name, GMainMapInfo, minVersion))
    return LSOK;
}

LSError CStaticMapMain::Serialize(ParamArchive& ar)
{
    return LSOK;
}

void CStaticMapMain::DrawCommands()
{
    for (int i = 0; i < GMainMapInfo.commands.Size();)
    {
        CommandInfo& cmd = GMainMapInfo.commands[i];
        if (cmd.state == CSFailed ||                       // command failed
            (cmd.state != CSSent && cmd.subgrp == nullptr) // subgroup destroyed
        )
        {
            GMainMapInfo.commands.Delete(i);
        }
        else
        {
            DrawCoord pt = WorldToScreen(cmd.position);
            DrawSign(_infoCommand.icon, _infoCommand.color, pt, _infoCommand.size, _infoCommand.size, 0);
            if (cmd.subgrp)
            {
                pt.x += 0.015;

                char buffer[256];
                PackedBoolArray list = cmd.subgrp->GetUnitsList();
                CreateUnitsList(list, buffer);
                float h = _size;
                float w = GEngine->GetTextWidth(_size, _font, buffer);

                // FIX clipping
                if (pt.x + w < _x || pt.y + 0.5 * h < _y || pt.x > _x + _w || pt.y - 0.5 * h > _y + _h)
                {
                    i++;
                    continue;
                }
                GEngine->DrawText(Point2DFloat(pt.x, pt.y - 0.5 * h), _size, Rect2DFloat(_x, _y, _w, _h), _font,
                                  _ftColor, buffer);
            }
            i++;
        }
    }
}

void CStaticMapMain::DrawMarkers()
{
    int n = markersMap.Size();
    for (int i = 0; i < n; i++)
    {
        ArcadeMarkerInfo& mInfo = markersMap[i];
        switch (mInfo.markerType)
        {
            case MTIcon:
            {
                if (mInfo.size == 0)
                {
                    break;
                }
                if (!mInfo.icon)
                {
                    break;
                }
                DrawSign(mInfo.icon, mInfo.color, mInfo.position, mInfo.size * mInfo.a, mInfo.size * mInfo.b,
                         mInfo.angle * (H_PI / 180.0), Localize(mInfo.text));
            }
            break;
            case MTRectangle:
                FillRectangle(mInfo.position, mInfo.a, mInfo.b, mInfo.angle, mInfo.color, mInfo.fill);
                break;
            case MTEllipse:
                FillEllipse(mInfo.position, mInfo.a, mInfo.b, mInfo.angle, mInfo.color, mInfo.fill);
                break;
        }
    }
}

void CStaticMapMain::DrawSensors()
{
    int n = sensorsMap.Size();
    for (int i = 0; i < n; i++)
    {
        Vehicle* veh = sensorsMap[i];
        Detector* det = dyn_cast<Detector>(veh);
        if (!det)
        {
            continue;
        }
        PackedColor color = _colorSensor;
        if (!det->IsActive())
        {
            color.SetA8(color.A8() / 2);
        }

        float angle = (180 / H_PI) * atan2(det->_sinAngle, det->_cosAngle);
        if (det->_rectangular)
        {
            DrawRectangle(det->Position(), det->_a, det->_b, angle, color);
        }
        else
        {
            DrawEllipse(det->Position(), det->_a, det->_b, angle, color);
        }
        DrawSign(_iconSensor, color, det->Position(), 16, 16, 0);
    }
}

DrawCoord CStaticMapMain::GetWaypointPosition(const ArcadeWaypointInfo& wInfo)
{
    // do not update waypoints position
    // waypoints are now only signs in map
    Point3 pos = wInfo.position;

    return WorldToScreen(pos);
}

void CStaticMapMain::DrawWaypoints(AICenter* center, AIGroup* myGroup)
{
#if _ENABLE_CHEATS
    if (_showUnits)
    {
        EntityAI* veh = dyn_cast<EntityAI>(GWorld->CameraOn());
        if (!veh)
            return;
        myGroup = veh->GetGroup();
        if (!myGroup)
            return;
        center = myGroup->GetCenter();
    }
#endif

    int index = INT_MAX;
    if (myGroup->GetCurrent())
    {
        index = myGroup->GetCurrent()->_fsm->Var(0);
    }

    int m = myGroup->NWaypoints();

#if _ENABLE_CHEATS
    if (!_showUnits)
#endif
    {
        int nshow = 0;
        for (int j = 1; j < m; j++)
        {
            const ArcadeWaypointInfo& wInfo = myGroup->GetWaypoint(j);
            bool wpShow = wInfo.showWP == ShowAlways || wInfo.showWP == ShowEasy && USER_CONFIG.easyMode;
            if (wpShow)
            {
                nshow++;
            }
        }
        if (nshow == 0)
        {
            return;
        }
    }

    // lines
    if (m > 1)
    {
        const ArcadeWaypointInfo& wInfo = myGroup->GetWaypoint(0);
        DrawCoord pt1 = GetWaypointPosition(wInfo);
        for (int j = 1; j < m; j++)
        {
            const ArcadeWaypointInfo& wInfo = myGroup->GetWaypoint(j);
            bool wpShow = wInfo.showWP == ShowAlways || wInfo.showWP == ShowEasy && USER_CONFIG.easyMode;
            if (
#if _ENABLE_CHEATS
                !_showUnits &&
#endif
                !wpShow)
            {
                continue;
            }
            // draw line
            DrawCoord pt2 = GetWaypointPosition(wInfo);
            GLOB_ENGINE->DrawLine(Line2DPixel(pt1.x * _wScreen, pt1.y * _hScreen, pt2.x * _wScreen, pt2.y * _hScreen),
                                  _colorActiveMission, _colorActiveMission, _clipRect);
            pt1 = pt2;
        }
    }

    // waypoints
    for (int j = 0; j < m; j++)
    {
        const ArcadeWaypointInfo& wInfo = myGroup->GetWaypoint(j);
        bool wpShow = wInfo.showWP == ShowAlways || wInfo.showWP == ShowEasy && USER_CONFIG.easyMode;
        if (j > 0 &&
#if _ENABLE_CHEATS
            !_showUnits &&
#endif
            !wpShow)
        {
            continue;
        }
        MapTypeInfo& info = j < index ? _infoWaypointCompleted : _infoWaypoint;
        DrawCoord pt = GetWaypointPosition(wInfo);
        DrawSign(info.icon, info.color, pt, info.size, info.size, 0);
        if (wInfo.HasEffect())
        {
            pt.x += 0.015;
            DrawSign(_iconCamera, _colorCamera, pt, 12, 12, 0);
        }
    }
}

// Ghost Recon fire team routes: a line from the team leader through the
// waypoints still to go, in the team's colour, each labelled (A1, A2, B1...)
// with an arrow where a facing was set.
namespace
{
PackedColor TeamColor(Team team)
{
    return team == Squad::Alpha     ? PackedColor(Color(0.85, 0.12, 0.08, 1))
           : team == Squad::Bravo   ? PackedColor(Color(0.08, 0.6, 0.12, 1))
           : team == Squad::Charlie ? PackedColor(Color(0.15, 0.35, 0.95, 1))
                                    : PackedColor(Color(1.0, 0.62, 0.08, 1)); // the whole squad: amber
}

// the fire team's number (Alpha-1 to Alpha-3), S for the squad
// the other squads (an SFC's orders): Bravo purple, Charlie cyan
PackedColor OtherSquadColor(int squad)
{
    return squad == 0 ? PackedColor(Color(0.72, 0.35, 0.95, 1)) : PackedColor(Color(0.1, 0.8, 0.85, 1));
}

char TeamLetter(Team team)
{
    return team == Squad::Alpha ? '1' : team == Squad::Bravo ? '2' : team == Squad::Charlie ? '3' : 'S';
}

// A waypoint's orders where they differ from the usual (Assault, stance left
// to the soldiers, normal pace), e.g. "Recon, Crouch, Walk".
std::string OrdersNote(const Squad::Orders& orders)
{
    std::string note;
    auto add = [&](const char* part)
    {
        if (!note.empty())
        {
            note += ", ";
        }
        note += part;
    };
    if (orders.rules != Squad::Rules::Assault)
    {
        add(Squad::RulesName(orders.rules));
    }
    if (orders.stance != Squad::Stance::Auto)
    {
        add(Squad::StanceName(orders.stance));
    }
    if (orders.pace != Squad::Pace::Normal)
    {
        add(Squad::PaceName(orders.pace));
    }
    if (orders.formation != Squad::Formation::Wedge)
    {
        add(Squad::FormationName(orders.formation));
    }
    if (orders.spacing != Squad::Spacing::Normal)
    {
        add(Squad::SpacingName(orders.spacing));
    }
    return note;
}
} // namespace

bool CStaticMapMain::TeamPointSelected()
{
    if (_teamPointIndex < 0)
    {
        return false;
    }
    const std::vector<Squad::RoutePoint>& route = Squad::Route(Team(_teamPointTeam));
    // a waypoint reached (or the route changed) ends the selection
    if (route.size() != _teamPointCount || _teamPointIndex >= int(route.size()))
    {
        _teamPointIndex = -1;
        return false;
    }
    return true;
}

void CStaticMapMain::DrawTeamRoutes(AIGroup* myGroup)
{
    const bool selected = TeamPointSelected();
    // the other squads' routes (an SFC's orders): from their middle, a
    // diamond at each waypoint, a dotted circle round a Suppress one
    for (int s = 0; s < Campaign::OrderableSquads(); s++)
    {
        float cx = 0, cz = 0;
        const std::vector<Campaign::SquadWaypoint> route = Campaign::OrderableSquadRoute(s);
        if (route.empty() || !Campaign::OrderableSquadCentre(s, cx, cz))
        {
            continue;
        }
        const PackedColor color = OtherSquadColor(s);
        DrawCoord prev = WorldToScreen(Vector3(cx, 0, cz));
        for (size_t i = 0; i < route.size(); i++)
        {
            const Vector3 p(route[i].x, 0, route[i].z);
            const DrawCoord pt = WorldToScreen(p);
            const float x0 = prev.x * _wScreen, y0 = prev.y * _hScreen, x1 = pt.x * _wScreen, y1 = pt.y * _hScreen;
            const float len = std::max(1.0f, sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0)));
            for (float d = 0; d < len; d += route[i].suppress ? 9 : len)
            {
                const float e = floatMin(d + (route[i].suppress ? 4 : len), len);
                GLOB_ENGINE->DrawLine(Line2DPixel(x0 + (x1 - x0) * d / len, y0 + (y1 - y0) * d / len,
                                                  x0 + (x1 - x0) * e / len, y0 + (y1 - y0) * e / len),
                                      color, color, _clipRect);
            }
            const float r = 7;
            const float px[4] = {x1, x1 + r, x1, x1 - r}, py[4] = {y1 - r, y1, y1 + r, y1};
            for (int k = 0; k < 4; k++)
            {
                GLOB_ENGINE->DrawLine(Line2DPixel(px[k], py[k], px[(k + 1) % 4], py[(k + 1) % 4]), color, color,
                                      _clipRect);
            }
            if (route[i].suppress)
            {
                const Vector3 from = ScreenToWorld(prev);
                const float dist = sqrtf((p.X() - from.X()) * (p.X() - from.X()) + (p.Z() - from.Z()) * (p.Z() - from.Z()));
                const float radius = Squad::SuppressRadius(dist);
                const float rp = fabsf(WorldToScreen(p + Vector3(radius, 0, 0)).x - pt.x) * _wScreen;
                for (int k = 0; k < 36; k += 2)
                {
                    const float a0 = 6.2831853f * k / 36, a1 = 6.2831853f * (k + 1) / 36;
                    GLOB_ENGINE->DrawLine(Line2DPixel(x1 + rp * cosf(a0), y1 + rp * sinf(a0), x1 + rp * cosf(a1),
                                                      y1 + rp * sinf(a1)),
                                          color, color, _clipRect);
                }
            }
            char label[16];
            snprintf(label, sizeof(label), "%c%d", Campaign::OrderableSquadName(s)[0], int(i) + 1);
            GEngine->DrawText(Point2DFloat(pt.x + 0.012f, pt.y - 0.5f * _size), _size, Rect2DFloat(_x, _y, _w, _h),
                              _font, color, label);
            prev = pt;
        }
    }
    // the whole squad sent somewhere: an amber line there from the squad's
    // middle, and its waypoint
    Vector3 dest;
    if (Squad::SquadDestination(myGroup, dest))
    {
        Vector3 sum = VZero;
        int n = 0;
        for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
        {
            if (AIUnit* unit = myGroup->UnitWithID(id))
            {
                sum += unit->Position();
                n++;
            }
        }
        if (n > 0)
        {
            const PackedColor amber = TeamColor(TeamMain);
            const DrawCoord a = WorldToScreen(sum / float(n));
            const DrawCoord b = WorldToScreen(dest);
            const float x0 = a.x * _wScreen, y0 = a.y * _hScreen, x1 = b.x * _wScreen, y1 = b.y * _hScreen;
            GLOB_ENGINE->DrawLine(Line2DPixel(x0, y0, x1, y1), amber, amber, _clipRect);
            const float r = 8;
            const float px[4] = {x1, x1 + r, x1, x1 - r}, py[4] = {y1 - r, y1, y1 + r, y1};
            for (int k = 0; k < 4; k++)
            {
                GLOB_ENGINE->DrawLine(Line2DPixel(px[k], py[k], px[(k + 1) % 4], py[(k + 1) % 4]), amber, amber,
                                      _clipRect);
            }
            const float h = _size;
            GEngine->DrawText(Point2DFloat(b.x + 0.012f, b.y - 0.5f * h), h, Rect2DFloat(_x, _y, _w, _h), _font, amber,
                              "Squad");
        }
    }
    for (Team team : Squad::FireTeams)
    {
        const std::vector<Squad::RoutePoint>& route = Squad::Route(team);
        if (route.empty())
        {
            continue;
        }
        const PackedColor color = TeamColor(team);
        DrawCoord prev;
        bool hasPrev = false;
        if (AIUnit* leader = Squad::TeamLeaderOf(myGroup, team))
        {
            prev = WorldToScreen(leader->Position());
            hasPrev = true;
        }
        for (size_t i = 0; i < route.size(); i++)
        {
            DrawCoord pt = WorldToScreen(route[i].position);
            if (hasPrev)
            {
                const float x0 = prev.x * _wScreen, y0 = prev.y * _hScreen;
                const float x1 = pt.x * _wScreen, y1 = pt.y * _hScreen;
                if (route[i].orders.rules == Squad::Rules::Suppress)
                {
                    // the area the rounds go into (SuppressRadius, from where it is fired from)
                    const Vector3 from = ScreenToWorld(prev);
                    const Vector3 d = route[i].position - from;
                    const float radius = Squad::SuppressRadius(sqrtf(d.X() * d.X() + d.Z() * d.Z()));
                    const DrawCoord edge = WorldToScreen(route[i].position + Vector3(radius, 0, 0));
                    const float rp = fabsf(edge.x - pt.x) * _wScreen;
                    constexpr int n = 36;
                    for (int k = 0; k < n; k += 2)
                    {
                        const float a0 = 6.2831853f * k / n, a1 = 6.2831853f * (k + 1) / n;
                        GLOB_ENGINE->DrawLine(Line2DPixel(x1 + rp * cosf(a0), y1 + rp * sinf(a0), x1 + rp * cosf(a1),
                                                          y1 + rp * sinf(a1)),
                                              color, color, _clipRect);
                    }
                    // fired at, not gone to: a dotted line
                    const float len = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
                    const float dash = 4, gap = 5;
                    for (float s = 0; s < len; s += dash + gap)
                    {
                        const float e = floatMin(s + dash, len);
                        GLOB_ENGINE->DrawLine(Line2DPixel(x0 + (x1 - x0) * s / len, y0 + (y1 - y0) * s / len,
                                                          x0 + (x1 - x0) * e / len, y0 + (y1 - y0) * e / len),
                                              color, color, _clipRect);
                    }
                }
                else
                {
                    GLOB_ENGINE->DrawLine(Line2DPixel(x0, y0, x1, y1), color, color, _clipRect);
                }
            }
            {
                // a diamond in the team's colour; the waypoint the panel edits
                // gets a white one round it
                const bool editing = selected && _teamPointTeam == team && _teamPointIndex == int(i);
                const PackedColor white(Color(1, 1, 1, 1));
                for (float r : editing ? std::initializer_list<float>{7, 11} : std::initializer_list<float>{7})
                {
                    const PackedColor c = r > 7 ? white : color;
                    const float cx = pt.x * _wScreen, cy = pt.y * _hScreen;
                    const float px[4] = {cx, cx + r, cx, cx - r}, py[4] = {cy - r, cy, cy + r, cy};
                    for (int k = 0; k < 4; k++)
                    {
                        GLOB_ENGINE->DrawLine(Line2DPixel(px[k], py[k], px[(k + 1) % 4], py[(k + 1) % 4]), c, c,
                                              _clipRect);
                    }
                }
            }

            if (route[i].facing.SquareSize() > 0)
            {
                // a fixed-length arrow on screen, whatever the zoom
                DrawCoord tip = WorldToScreen(route[i].position + route[i].facing * 10.0f);
                float ax = (tip.x - pt.x) * _wScreen, ay = (tip.y - pt.y) * _hScreen;
                const float len = sqrtf(ax * ax + ay * ay);
                if (len > 1e-3f)
                {
                    const float arrow = 40, head = 11;
                    ax /= len;
                    ay /= len;
                    const float x0 = pt.x * _wScreen, y0 = pt.y * _hScreen;
                    const float x1 = x0 + ax * arrow, y1 = y0 + ay * arrow;
                    GLOB_ENGINE->DrawLine(Line2DPixel(x0, y0, x1, y1), color, color, _clipRect);
                    for (float side : {-1.0f, 1.0f})
                    {
                        const float hx = -ax * 0.87f + side * -ay * 0.5f, hy = -ay * 0.87f + side * ax * 0.5f;
                        GLOB_ENGINE->DrawLine(Line2DPixel(x1, y1, x1 + hx * head, y1 + hy * head), color, color,
                                              _clipRect);
                    }
                }
            }

            char label[8];
            snprintf(label, sizeof(label), "%c.%d", TeamLetter(team), int(i) + 1);
            const float h = _size;
            const float tx = pt.x + 0.012f, ty = pt.y - 0.5f * h;
            if (tx < _x + _w && ty < _y + _h && tx + GEngine->GetTextWidth(h, _font, label) > _x && ty + h > _y)
            {
                GEngine->DrawText(Point2DFloat(tx, ty), h, Rect2DFloat(_x, _y, _w, _h), _font, color, label);
                // the waypoint's orders, smaller, after its name
                const std::string note = OrdersNote(route[i].orders);
                if (!note.empty())
                {
                    const float nh = 0.022f;
                    GEngine->DrawText(
                        Point2DFloat(tx + GEngine->GetTextWidth(h, _font, label) + 0.006f, pt.y - 0.5f * nh), nh,
                        Rect2DFloat(_x, _y, _w, _h), _font, color, note.c_str());
                }
            }
            prev = pt;
            hasPrev = true;
        }
    }
}

namespace
{
// Neither a fire team nor the whole squad picked (the panel's Team buttons, or
// a team's key): the map gives no orders.
bool NobodySelected()
{
    return Squad::SelectedTeam() == TeamMain && !Squad::WholeSquadSelected();
}
} // namespace

// With a fire team selected (; or '), a click on the map gives that team a
// waypoint: a new route, or with Shift the next waypoint of its route. Alt
// faces the team at the end of its route towards the click. Returns true
// when the click was used.
bool CStaticMapMain::TeamMapClick(float x, float y)
{
    if (DebugCheats::Cmd_MapTeleport::IsActive())
    {
        return false;
    }
    AIUnit* me = GetMyUnit();
    AIGroup* myGroup = me ? me->GetGroup() : nullptr;
    if (!myGroup || myGroup->Leader() != me)
    {
        return false;
    }
    auto& input = InputSubsystem::Instance();
    const bool shift = input.IsKeyDown(SDL_SCANCODE_LSHIFT) || input.IsKeyDown(SDL_SCANCODE_RSHIFT);
    // A click on a waypoint (any team's) selects it for the squad panel, and its team.
    if (!shift)
    {
        for (Team t : Squad::FireTeams)
        {
            const std::vector<Squad::RoutePoint>& route = Squad::Route(t);
            for (size_t i = 0; i < route.size(); i++)
            {
                DrawCoord pt = WorldToScreen(route[i].position);
                if (fabsf((pt.x - x) * _wScreen) <= 10 && fabsf((pt.y - y) * _hScreen) <= 10)
                {
                    Squad::SelectOrderTeam(myGroup, t);
                    _teamPointTeam = t;
                    _teamPointIndex = int(i);
                    _teamPointCount = route.size();
                    return true;
                }
            }
        }
    }
    const Team team = Squad::SelectedTeam();
    Vector3 pos = ScreenToWorld(DrawCoord(x, y));
    // an SFC's other squad: its waypoint (or Suppress waypoint) there
    if (_otherSquad >= 0 && _otherSquad < Campaign::OrderableSquads())
    {
        Campaign::OrderSquadWaypoint(_otherSquad, pos.X(), pos.Z(), shift, _suppressPlace);
        _suppressPlace = false;
        return true;
    }
    if (_suppressPlace)
    {
        // the Suppress button down: a Suppress waypoint where clicked (with
        // Shift, after the team's route)
        _suppressPlace = false;
        const int index = Squad::AddSuppressPoint(myGroup, team, pos, shift);
        if (index < 0)
        {
            return true;
        }
        _teamPointTeam = team;
        _teamPointIndex = index;
        _teamPointCount = Squad::Route(team).size();
        return true;
    }
    if (NobodySelected())
    {
        return false; // no order: a click is only a click (a marker with a double click)
    }
    if (team == TeamMain && !input.IsKeyDown(SDL_SCANCODE_LALT) && !input.IsKeyDown(SDL_SCANCODE_RALT))
    {
        // the whole squad there: bounding overwatch, or straight there when
        // ordered to move fast
        pos[1] = GLandscape->SurfaceYAboveWater(pos.X(), pos.Z());
        return Squad::AdvanceSquad(myGroup, pos);
    }
    if (team != Squad::Alpha && team != Squad::Bravo && team != Squad::Charlie)
    {
        return false;
    }
    if (input.IsKeyDown(SDL_SCANCODE_LALT) || input.IsKeyDown(SDL_SCANCODE_RALT))
    {
        const std::vector<Squad::RoutePoint>& route = Squad::Route(team);
        if (route.empty())
        {
            return false; // the usual watch order
        }
        Squad::SetRouteFacing(team, int(route.size()) - 1, pos - route.back().position);
        return true;
    }
    const int index = Squad::AddRoutePoint(myGroup, team, pos, shift);
    if (index < 0)
    {
        return false;
    }
    // the new waypoint is the one the panel edits
    _teamPointTeam = team;
    _teamPointIndex = index;
    _teamPointCount = Squad::Route(team).size();
    _teamDrag = true;
    _teamDragTeam = team;
    _teamDragIndex = index;
    _teamDragStart = Squad::Route(team)[index].position;
    return true;
}

// The squad panel, top right of the map: rows of buttons for the fire team the
// orders go to, its rules of engagement, stance and pace, and team orders.
// With a waypoint selected (clicked, or just placed) the rules, stance and
// pace buttons set that waypoint's orders, which the team takes up on the leg
// to it; otherwise they order the team now (and its new waypoints get them).
namespace
{
enum class PanelRow
{
    Team,
    Rules,
    Stance,
    Pace,
    Formation,
    Spacing,
    Order,
};

// The ROE row's last button: not a rule but an order, a fighting retreat
// (Squad::OrderRetreat), lit while the team falls back.
constexpr int RetreatButton = 100;
// The Team row's other squads (an SFC's orders): Bravo, Charlie, and back to Alpha
constexpr int OtherSquadButton = 60;
constexpr int OtherAlphaButton = 50;

// A button shown: with another squad ordered, only its orders (ROE but the
// retreat, speed, STOP and clear route) and the squads; else the fire teams'
// and the other squads there are.
bool ButtonShown(PanelRow row, int value, bool other, int squads)
{
    if (row == PanelRow::Team)
    {
        if (value >= OtherSquadButton)
        {
            return value - OtherSquadButton < squads;
        }
        return other ? value == OtherAlphaButton : value != OtherAlphaButton;
    }
    if (!other)
    {
        return true;
    }
    switch (row)
    {
        case PanelRow::Rules:
            return value != RetreatButton;
        case PanelRow::Pace:
            return true;
        case PanelRow::Order:
            return value == 0 || value == 2;
        default:
            return false;
    }
}

// The Order row's last button: the selected fire team's M2 (CrewServed),
// deployed where its route ends or packed up again; lit while it is busy.
constexpr int GunButton = 3;
const char* GunButtonLabel(CrewServed::TeamGunState state)
{
    switch (state)
    {
        case CrewServed::TeamGunState::Parts:
            return "Deploy M2";
        case CrewServed::TeamGunState::Deployed:
            return "Pack up M2";
        case CrewServed::TeamGunState::Busy:
            return "M2 ...";
        default:
            return "M2";
    }
}

// a button: drawn as an icon (DrawPanelIcon) or as its label, with its tip
// shown while the mouse is over it
struct PanelButtonDef
{
    int value;
    const char* label;
    const char* tip;
    bool icon;
};

struct PanelButton
{
    PanelRow row;
    int value;
    const char* label;
    const char* tip;
    bool icon;
    float x, y, w, h; // screen fractions
};

// text height of the panel (screen fraction): smaller than the map's own
constexpr float PanelTextH = 0.024f;
// the height of a row of buttons (screen fraction), room for an icon
constexpr float PanelRowH = 0.042f;

struct PanelLayout
{
    float x, y, w, h;     // the panel
    float titleY, labelW; // the title line, the row names' column
    float rowH;
    std::vector<PanelButton> buttons;
};

struct PanelRowDef
{
    PanelRow row;
    const char* name;
    std::vector<PanelButtonDef> buttons;
};

static_assert(int(Squad::Rules::ReturnFire) == Campaign::SquadRulesReturnFire);

const std::vector<PanelRowDef>& PanelRows()
{
    static const std::vector<PanelRowDef> rows = {
        {PanelRow::Team,
         "Team",
         {{Squad::Alpha, "A-1", "Alpha-1: orders to fire team 1", false},
          {Squad::Bravo, "A-2", "Alpha-2: orders to fire team 2", false},
          {Squad::Charlie, "A-3", "Alpha-3: orders to fire team 3", false},
          {TeamMain, "Squad", "Squad: orders to the whole squad", false},
          {OtherAlphaButton, "Alpha", "Alpha: back to your own squad's orders", false},
          {OtherSquadButton, "Bravo", "Bravo: orders to the whole Bravo squad", false},
          {OtherSquadButton + 1, "Charlie", "Charlie: orders to the whole Charlie squad", false}}},
        {PanelRow::Rules,
         "ROE",
         {{int(Squad::Rules::Recon), "Recon", "Recon: move quietly, weapons down, hold fire", true},
          {int(Squad::Rules::ReturnFire), "Return Fire",
           "Return Fire: hold fire until fired at, then fire back only at those who did", true},
          {int(Squad::Rules::Assault), "Assault", "Assault: move with purpose, engage what they see", true},
          {int(Squad::Rules::Aggressive), "Aggressive", "Aggressive: weapons up, fire at will, covering fire", true},
          {int(Squad::Rules::Suppress), "Suppress",
           "Suppress: no movement, suppressive fire only. Click the map where (Shift+click: after the route)", true},
          {RetreatButton, "Retreat", "Retreat: smoke, then a fighting retreat away from the enemy", true}}},
        {PanelRow::Stance,
         "Stance",
         {{int(Squad::Stance::Auto), "Auto", "Auto: the soldiers choose their stance", true},
          {int(Squad::Stance::Up), "Stand", "Standing", true},
          {int(Squad::Stance::Crouch), "Crouch", "Kneeling", true},
          {int(Squad::Stance::Prone), "Prone", "Prone", true}}},
        {PanelRow::Pace,
         "Speed",
         {{int(Squad::Pace::Walk), "Slow", "Slow: walk", true},
          {int(Squad::Pace::Normal), "Normal", "Normal pace", true},
          {int(Squad::Pace::Fast), "Fast", "Fast: run (no bounding)", true}}},
        {PanelRow::Formation,
         "Formation",
         {{int(Squad::Formation::File), "File", "Column: one behind the other", true},
          {int(Squad::Formation::Staggered), "Staggered", "Staggered column", true},
          {int(Squad::Formation::Wedge), "Wedge", "Wedge", true},
          {int(Squad::Formation::Line), "Line", "Line", true}}},
        {PanelRow::Spacing,
         "Spacing",
         {{int(Squad::Spacing::Tight), "Tight", "Tight spacing", true},
          {int(Squad::Spacing::Normal), "Normal", "Normal spacing", true},
          {int(Squad::Spacing::Wide), "Wide", "Wide spacing", true}}},
        // (the last: a fire team's M2, deployed or packed up: its label as it stands, GunButtonLabel)
        {PanelRow::Order,
         "Route",
         {{0, "STOP", "Stop: hold where they are", false},
          {1, "Regroup", "Regroup on me", false},
          {2, "Clear route", "Clear the route, and hold where they are", false},
          {GunButton, "Pack up M2", "The fire team's M2: deploy it where its route ends, or pack it up", false}}},
    };
    return rows;
}

// the STOP button: a red hexagon before the word
constexpr float StopSignW = 0.9f; // (of the row height)

PanelLayout LayoutPanel(float mapX, float mapY, float mapW, float mapH, float textH, Font* font, float wScreen,
                        float hScreen, bool other = false, int squads = 0)
{
    PanelLayout l;
    const float padX = 0.006f, gap = 0.003f;
    l.rowH = PanelRowH;
    // an icon button: half again as wide as it is high (on screen)
    const float iconW = PanelRowH * 1.55f * hScreen / std::max(wScreen, 1.0f);
    float labelW = 0;
    for (const auto& row : PanelRows())
    {
        labelW = std::max(labelW, GEngine->GetTextWidth(textH, font, row.name));
    }
    l.labelW = labelW + 2 * padX;
    l.titleY = 0;
    float y = gap + PanelTextH + 0.008f + gap;
    float rowW = 0;
    for (const auto& row : PanelRows())
    {
        if (std::none_of(row.buttons.begin(), row.buttons.end(),
                         [&](const PanelButtonDef& b) { return ButtonShown(row.row, b.value, other, squads); }))
        {
            continue;
        }
        float x = gap + l.labelW;
        for (const auto& b : row.buttons)
        {
            if (!ButtonShown(row.row, b.value, other, squads))
            {
                continue;
            }
            float w = iconW;
            if (!b.icon)
            {
                w = std::max(iconW, GEngine->GetTextWidth(textH, font, b.label) + 2 * padX);
                if (row.row == PanelRow::Order && b.value == 0)
                {
                    w += StopSignW * PanelRowH * hScreen / std::max(wScreen, 1.0f);
                }
                if (row.row == PanelRow::Order && b.value == GunButton)
                {
                    w = std::max(iconW, GEngine->GetTextWidth(textH, font, "Pack up M2") + 2 * padX);
                }
            }
            l.buttons.push_back({row.row, b.value, b.label, b.tip, b.icon, x, y, w, l.rowH});
            x += w + gap;
        }
        rowW = std::max(rowW, x);
        y += l.rowH + gap;
    }
    l.w = rowW + gap;
    l.h = y;
    l.x = mapX + mapW - l.w - 0.01f;
    l.y = mapY + mapH - 0.14f - l.h; // above the squad bar
    l.titleY = l.y + gap;
    for (PanelButton& b : l.buttons)
    {
        b.x += l.x;
        b.y += l.y;
    }
    return l;
}

// The panel's icons, drawn with lines in a space 1.5 wide and 1 high, centred
// in the button: little soldiers (facing right) for the rules and stances,
// rounds, chevrons for the speed, dots for the formations and spacing.
struct IconPen
{
    float ox, oy, s; // pixels: the icon space's origin, one unit
    PackedColor color;
    Rect2DPixel clip;

    // (bold: a few pixels thick, side by side across the line)
    void Line(float u0, float v0, float u1, float v1) const
    {
        const float x0 = ox + u0 * s, y0 = oy + v0 * s, x1 = ox + u1 * s, y1 = oy + v1 * s;
        const float len = std::max(std::hypot(x1 - x0, y1 - y0), 1e-3f);
        const float nx = -(y1 - y0) / len, ny = (x1 - x0) / len;
        const int strokes = std::clamp(static_cast<int>(std::lround(s * 0.06f)), 2, 4);
        for (int k = 0; k < strokes; k++)
        {
            const float o = k - 0.5f * (strokes - 1);
            GLOB_ENGINE->DrawLine(Line2DPixel(x0 + nx * o, y0 + ny * o, x1 + nx * o, y1 + ny * o), color, color, clip);
        }
    }
    void Circle(float u, float v, float r) const
    {
        constexpr int n = 10;
        for (int k = 0; k < n; k++)
        {
            const float a0 = 6.2831853f * k / n, a1 = 6.2831853f * (k + 1) / n;
            Line(u + r * cosf(a0), v + r * sinf(a0), u + r * cosf(a1), v + r * sinf(a1));
        }
    }
    void Dot(float u, float v, float r) const
    {
        const float rr = std::max(1.5f, r * s);
        MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
        GEngine->Draw2D(mip, color, Rect2DPixel(ox + u * s - rr, oy + v * s - rr, 2 * rr, 2 * rr), clip);
    }
    // a rifle round lying on its side, pointing right (the way the soldier
    // fires), its base at `u`, its middle at height `v`, `len` long
    void Round(float u, float v, float len) const
    {
        const float w = 0.09f, top = v - w / 2, bottom = v + w / 2;
        const float shoulder = u + len * 0.7f;
        Line(u, top, shoulder, top);
        Line(u, bottom, shoulder, bottom);
        Line(shoulder, top, u + len, v);
        Line(shoulder, bottom, u + len, v);
        Line(u, top, u, bottom);
        Line(shoulder - len * 0.08f, top, shoulder - len * 0.08f, bottom);
    }
};

enum class Pose
{
    WalkLowered, // walking, rifle pointed at the ground
    WalkLow,     // walking, rifle at the low ready
    WalkHigh,    // walking, rifle up, aimed
    Stand,
    Kneel,
    Prone,
};

// The user's silhouettes for the little soldiers (gr\ui\stance_*.paa: the mod's
// BuildStanceIcons), white on clear, 2:1, the figure's feet on the bottom; null
// where the mod has none (the line figures drawn instead).
Texture* StanceIcon(Pose pose)
{
    static Ref<Texture> icons[4];
    static bool loaded = false;
    if (!loaded)
    {
        loaded = true;
        const char* names[4] = {"gr\\ui\\stance_lowered.paa", "gr\\ui\\stance_raised.paa", "gr\\ui\\stance_kneel.paa",
                                "gr\\ui\\stance_prone.paa"};
        for (int k = 0; k < 4; k++)
        {
            if (QIFStreamB::FileExist(names[k]))
            {
                icons[k] = GlobLoadTexture(RStringB(names[k]));
            }
        }
    }
    switch (pose)
    {
        case Pose::WalkLowered:
            return icons[0].GetRef();
        case Pose::Kneel:
            return icons[2].GetRef();
        case Pose::Prone:
            return icons[3].GetRef();
        default:
            return icons[1].GetRef();
    }
}

// A little soldier in a box of `size` at (u0, v0).
void DrawSoldier(const IconPen& pen, float u0, float v0, float size, Pose pose)
{
    // (the user's silhouette, where the mod has it: twice as wide as high, its
    // middle the box's)
    if (Texture* icon = StanceIcon(pose))
    {
        const float hgt = size * pen.s, wid = 2 * hgt;
        const float cx = pen.ox + (u0 + 0.5f * size) * pen.s, top = pen.oy + v0 * pen.s;
        MipInfo mip = GEngine->TextBank()->UseMipmap(icon, 0, 0);
        GEngine->Draw2D(mip, pen.color, Rect2DPixel(cx - 0.5f * wid, top, wid, hgt), pen.clip);
        return;
    }
    auto L = [&](float a, float b, float c, float d)
    { pen.Line(u0 + a * size, v0 + b * size, u0 + c * size, v0 + d * size); };
    auto head = [&](float u, float v) { pen.Circle(u0 + u * size, v0 + v * size, 0.075f * size); };
    switch (pose)
    {
        case Pose::Prone:
            head(0.82f, 0.7f);
            L(0.74f, 0.78f, 0.3f, 0.84f);
            L(0.3f, 0.84f, 0.02f, 0.85f);
            L(0.3f, 0.84f, 0.05f, 0.93f);
            L(0.68f, 0.76f, 1.02f, 0.72f); // rifle
            L(0.72f, 0.79f, 0.82f, 0.86f);
            return;
        case Pose::Kneel:
            head(0.45f, 0.3f);
            L(0.45f, 0.38f, 0.42f, 0.66f);
            L(0.42f, 0.66f, 0.66f, 0.66f);
            L(0.66f, 0.66f, 0.66f, 0.95f);
            L(0.42f, 0.66f, 0.34f, 0.95f);
            L(0.34f, 0.95f, 0.14f, 0.95f);
            L(0.38f, 0.48f, 0.86f, 0.48f); // rifle
            L(0.45f, 0.44f, 0.64f, 0.48f);
            return;
        default:
            break;
    }
    const bool walking = pose != Pose::Stand;
    const float hip = 0.56f;
    head(pose == Pose::WalkHigh ? 0.5f : 0.45f, 0.11f);
    L(pose == Pose::WalkHigh ? 0.48f : 0.45f, 0.19f, 0.42f, hip);
    if (walking)
    {
        L(0.42f, hip, 0.26f, 0.96f);
        L(0.42f, hip, 0.6f, 0.96f);
    }
    else
    {
        L(0.42f, hip, 0.36f, 0.96f);
        L(0.42f, hip, 0.5f, 0.96f);
    }
    switch (pose)
    {
        case Pose::WalkLowered:
            L(0.36f, 0.36f, 0.74f, 0.7f); // rifle, muzzle down
            L(0.45f, 0.26f, 0.42f, 0.42f);
            L(0.45f, 0.26f, 0.6f, 0.56f);
            break;
        case Pose::WalkHigh:
            L(0.4f, 0.21f, 0.98f, 0.19f); // rifle, shouldered
            L(0.47f, 0.26f, 0.68f, 0.21f);
            break;
        default:
            L(0.38f, 0.42f, 0.86f, 0.52f); // rifle at the low ready
            L(0.45f, 0.26f, 0.44f, 0.44f);
            L(0.45f, 0.26f, 0.66f, 0.47f);
            break;
    }
}

void DrawPanelIcon(const IconPen& pen, PanelRow row, int value)
{
    switch (row)
    {
        case PanelRow::Rules:
            if (value == int(Squad::Rules::Recon))
            {
                DrawSoldier(pen, 0, 0, 1, Pose::WalkLowered);
                pen.Circle(1.18f, 0.5f, 0.2f); // no shooting
                pen.Line(1.04f, 0.36f, 1.32f, 0.64f);
            }
            else if (value == int(Squad::Rules::ReturnFire))
            {
                // a round in, one back
                DrawSoldier(pen, 0, 0, 1, Pose::WalkLow);
                pen.Round(1.0f, 0.64f, 0.42f);
                pen.Line(1.42f, 0.34f, 1.0f, 0.34f);
                pen.Line(1.0f, 0.34f, 1.12f, 0.24f);
                pen.Line(1.0f, 0.34f, 1.12f, 0.44f);
            }
            else if (value == int(Squad::Rules::Assault))
            {
                DrawSoldier(pen, 0, 0, 1, Pose::WalkLow);
                pen.Round(1.0f, 0.5f, 0.42f);
            }
            else if (value == int(Squad::Rules::Aggressive))
            {
                DrawSoldier(pen, -0.05f, 0, 1, Pose::WalkHigh);
                pen.Round(1.0f, 0.38f, 0.42f);
                pen.Round(1.0f, 0.62f, 0.42f);
            }
            else if (value == int(Squad::Rules::Suppress))
            {
                for (int k = 0; k < 5; k++)
                {
                    pen.Round(0.35f, 0.14f + 0.18f * k, 0.8f);
                }
            }
            else
            {
                // back, away: an arrow, and smoke
                pen.Line(1.0f, 0.5f, 0.12f, 0.5f);
                pen.Line(0.12f, 0.5f, 0.32f, 0.32f);
                pen.Line(0.12f, 0.5f, 0.32f, 0.68f);
                pen.Circle(1.18f, 0.42f, 0.12f);
                pen.Circle(1.3f, 0.6f, 0.1f);
                pen.Circle(1.08f, 0.62f, 0.09f);
            }
            return;
        case PanelRow::Stance:
            if (value == int(Squad::Stance::Auto))
            {
                DrawSoldier(pen, 0.0f, 0.3f, 0.6f, Pose::Stand);
                DrawSoldier(pen, 0.42f, 0.3f, 0.6f, Pose::Kneel);
                DrawSoldier(pen, 0.88f, 0.3f, 0.6f, Pose::Prone);
            }
            else
            {
                const Pose pose = value == int(Squad::Stance::Up)       ? Pose::Stand
                                  : value == int(Squad::Stance::Crouch) ? Pose::Kneel
                                                                        : Pose::Prone;
                DrawSoldier(pen, pose == Pose::Prone ? 0.25f : 0.35f, 0, 1, pose);
            }
            return;
        case PanelRow::Pace:
        {
            const int n = value + 1;
            const float w = 0.24f, x0 = 0.75f - 0.5f * (n * w - 0.06f);
            for (int k = 0; k < n; k++)
            {
                const float x = x0 + k * w;
                pen.Line(x, 0.28f, x + 0.18f, 0.5f);
                pen.Line(x + 0.18f, 0.5f, x, 0.72f);
            }
            return;
        }
        case PanelRow::Formation:
        {
            static const float file[][2] = {{0.75f, 0.18f}, {0.75f, 0.5f}, {0.75f, 0.82f}};
            static const float staggered[][2] = {{0.6f, 0.15f}, {0.9f, 0.38f}, {0.6f, 0.62f}, {0.9f, 0.85f}};
            static const float wedge[][2] = {{0.75f, 0.3f}, {0.45f, 0.55f}, {1.05f, 0.55f}, {0.15f, 0.8f}, {1.35f, 0.8f}};
            static const float line[][2] = {{0.2f, 0.5f}, {0.57f, 0.5f}, {0.93f, 0.5f}, {1.3f, 0.5f}};
            auto dots = [&](const float (*p)[2], int n)
            {
                for (int k = 0; k < n; k++)
                {
                    pen.Dot(p[k][0], p[k][1], 0.07f);
                }
            };
            if (value == int(Squad::Formation::File))
            {
                dots(file, 3);
            }
            else if (value == int(Squad::Formation::Staggered))
            {
                dots(staggered, 4);
            }
            else if (value == int(Squad::Formation::Wedge))
            {
                dots(wedge, 5);
            }
            else
            {
                dots(line, 4);
            }
            return;
        }
        case PanelRow::Spacing:
        {
            const float gap = value == int(Squad::Spacing::Tight) ? 0.14f : value == int(Squad::Spacing::Normal) ? 0.3f : 0.5f;
            for (int k = -1; k <= 1; k++)
            {
                pen.Dot(0.75f + k * gap, 0.5f, 0.06f);
            }
            pen.Line(0.75f - gap - 0.14f, 0.32f, 0.75f - gap - 0.14f, 0.68f);
            pen.Line(0.75f + gap + 0.14f, 0.32f, 0.75f + gap + 0.14f, 0.68f);
            return;
        }
        default:
            return;
    }
}
} // namespace

void CStaticMapMain::DrawSquadPanel(AIGroup* myGroup)
{
    const Team team = Squad::SelectedTeam();
    const bool point = TeamPointSelected();
    const Squad::Orders& orders =
        point ? Squad::Route(Team(_teamPointTeam))[_teamPointIndex].orders : Squad::TeamOrders(team);
    const float h = PanelTextH;
    const float w2 = _wScreen, h2 = _hScreen;
    if (static bool picked = false; !picked && getenv("GP_TEST_SQUADS") && Campaign::OrderableSquads() > 0)
    {
        picked = true; // (automated tests: Bravo's orders on the panel)
        _otherSquad = 0;
    }
    const int squads = Campaign::OrderableSquads();
    if (_otherSquad >= squads)
    {
        _otherSquad = -1;
    }
    const bool other = _otherSquad >= 0;
    const PanelLayout l = LayoutPanel(_x, _y, _w, _h, h, _font, w2, h2, other, squads);
    MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
    auto box = [&](float x, float y, float w, float bh, PackedColor color)
    { GEngine->Draw2D(mip, color, Rect2DPixel(x * w2, y * h2, w * w2, bh * h2), _clipRect); };
    auto outline = [&](float x, float y, float w, float bh, PackedColor color)
    {
        const float x0 = x * w2, y0 = y * h2, x1 = (x + w) * w2, y1 = (y + bh) * h2;
        GLOB_ENGINE->DrawLine(Line2DPixel(x0, y0, x1, y0), color, color, _clipRect);
        GLOB_ENGINE->DrawLine(Line2DPixel(x1, y0, x1, y1), color, color, _clipRect);
        GLOB_ENGINE->DrawLine(Line2DPixel(x1, y1, x0, y1), color, color, _clipRect);
        GLOB_ENGINE->DrawLine(Line2DPixel(x0, y1, x0, y0), color, color, _clipRect);
    };
    const PackedColor panel(Color(0, 0, 0, 0.6f));
    const PackedColor idle(Color(0.06f, 0.06f, 0.06f, 0.85f));
    const PackedColor white(Color(1, 1, 1, 1));
    const PackedColor grey(Color(0.45f, 0.45f, 0.45f, 1));
    // the colour of the team the orders go to: outlines and symbols, and the
    // fill of what is on
    const PackedColor teamColor = other   ? OtherSquadColor(_otherSquad)
                                  : point ? TeamColor(Team(_teamPointTeam))
                                          : TeamColor(team);
    box(l.x, l.y, l.w, l.h, panel);

    // the title: what the panel is editing
    char title[96];
    if (other)
    {
        snprintf(title, sizeof(title), _suppressPlace ? "%s: click where to suppress" : "%s orders",
                 Campaign::OrderableSquadName(_otherSquad));
    }
    else if (point)
    {
        snprintf(title, sizeof(title), "Waypoint %c.%d (%s)", TeamLetter(Team(_teamPointTeam)), _teamPointIndex + 1,
                 Squad::TeamName(Team(_teamPointTeam)));
    }
    else if (_suppressPlace)
    {
        snprintf(title, sizeof(title), "%s: click where to suppress", Squad::TeamName(team));
    }
    else
    {
        snprintf(title, sizeof(title), NobodySelected() ? "Select a team or Squad" : "%s orders", Squad::TeamName(team));
    }
    GEngine->DrawText(Point2DFloat(l.x + 0.006f, l.titleY + 0.004f), h, Rect2DFloat(_x, _y, _w, _h), _font, teamColor,
                      title);

    // the mouse, for the tips
    const float mx = 0.5f + InputSubsystem::Instance().GetCursorX() * 0.5f;
    const float my = 0.5f + InputSubsystem::Instance().GetCursorY() * 0.5f;
    const PanelButton* hover = nullptr;

    PanelRow lastRow = PanelRow::Order;
    bool first = true;
    for (const PanelButton& b : l.buttons)
    {
        if (first || b.row != lastRow)
        {
            for (const auto& row : PanelRows())
            {
                if (row.row == b.row)
                {
                    GEngine->DrawText(Point2DFloat(l.x + 0.006f, b.y + 0.5f * (b.h - h)), h,
                                      Rect2DFloat(_x, _y, _w, _h), _font, white, row.name);
                }
            }
            first = false;
            lastRow = b.row;
        }
        if (mx >= b.x && mx <= b.x + b.w && my >= b.y && my <= b.y + b.h)
        {
            hover = &b;
        }
        bool on = false;
        switch (b.row)
        {
            case PanelRow::Team:
                // (Squad only when picked: with nobody selected, no button is)
                on = b.value >= OtherSquadButton ? b.value - OtherSquadButton == _otherSquad
                     : b.value == OtherAlphaButton ? false
                     : other                       ? false
                     : b.value == int(TeamMain)    ? Squad::WholeSquadSelected()
                                                   : b.value == int(team);
                break;
            case PanelRow::Rules:
                on = b.value == RetreatButton                                   ? Squad::IsRetreating(team)
                     : b.value == int(Squad::Rules::Suppress) && _suppressPlace ? true
                     : other ? b.value == Campaign::OrderableSquadRules(_otherSquad)
                             : b.value == int(orders.rules);
                break;
            case PanelRow::Stance:
                on = b.value == int(orders.stance);
                break;
            case PanelRow::Pace:
                on = other ? b.value == Campaign::OrderableSquadPace(_otherSquad) : b.value == int(orders.pace);
                break;
            case PanelRow::Formation:
                on = b.value == int(orders.formation);
                break;
            case PanelRow::Spacing:
                on = b.value == int(orders.spacing);
                break;
            default:
                break;
        }
        const bool noTeam = !other && !point && b.row != PanelRow::Team && NobodySelected();
        on = on && !noTeam;
        const char* label = b.label;
        PackedColor color = b.row != PanelRow::Team         ? teamColor
                            : b.value >= OtherSquadButton   ? OtherSquadColor(b.value - OtherSquadButton)
                            : b.value == OtherAlphaButton   ? TeamColor(TeamMain)
                                                            : TeamColor(Team(b.value));
        bool disabled = noTeam;
        if (b.row == PanelRow::Order && b.value == GunButton)
        {
            const CrewServed::TeamGunState gun = CrewServed::TeamGun(team);
            label = GunButtonLabel(gun);
            on = gun == CrewServed::TeamGunState::Busy;
            disabled = noTeam || gun == CrewServed::TeamGunState::None;
        }
        if (disabled)
        {
            color = grey;
        }
        box(b.x, b.y, b.w, b.h, on ? color : idle);
        outline(b.x, b.y, b.w, b.h, color);
        const PackedColor ink = on ? white : color;
        if (b.icon)
        {
            IconPen pen;
            pen.s = 0.78f * b.h * h2;
            pen.ox = (b.x + 0.5f * b.w) * w2 - 0.75f * pen.s;
            pen.oy = (b.y + 0.5f * b.h) * h2 - 0.5f * pen.s;
            pen.color = ink;
            pen.clip = _clipRect;
            DrawPanelIcon(pen, b.row, b.value);
            continue;
        }
        float textX = b.x;
        float textW = b.w;
        if (b.row == PanelRow::Order && b.value == 0)
        {
            // a red hexagon before STOP
            const float r = 0.36f * b.h * h2;
            const float cx = b.x * w2 + 0.006f * w2 + r, cy = (b.y + 0.5f * b.h) * h2;
            const PackedColor red(Color(0.85f, 0.08f, 0.05f, 1));
            for (float dy = -0.866f * r; dy <= 0.866f * r; dy += 1.0f)
            {
                const float half = r - fabsf(dy) / 1.732f;
                GLOB_ENGINE->DrawLine(Line2DPixel(cx - half, cy + dy, cx + half, cy + dy), red, red, _clipRect);
            }
            const float used = (0.012f * w2 + 2 * r) / w2;
            textX += used;
            textW -= used;
        }
        const float tw = GEngine->GetTextWidth(h, _font, label);
        GEngine->DrawText(Point2DFloat(textX + 0.5f * (textW - tw), b.y + 0.5f * (b.h - h)), h,
                          Rect2DFloat(_x, _y, _w, _h), _font, ink, label);
    }

    // the tip of the button under the mouse, above it (kept on the map)
    if (hover && hover->tip)
    {
        const float th = 0.022f;
        const float tw = GEngine->GetTextWidth(th, _font, hover->tip) + 0.012f;
        float tx = std::min(mx + 0.01f, _x + _w - tw - 0.005f);
        tx = std::max(tx, _x + 0.005f);
        const float ty = std::max(_y, my - th - 0.02f);
        box(tx, ty, tw, th + 0.008f, PackedColor(Color(0, 0, 0, 0.85f)));
        outline(tx, ty, tw, th + 0.008f, teamColor);
        GEngine->DrawText(Point2DFloat(tx + 0.006f, ty + 0.004f), th, Rect2DFloat(_x, _y, _w, _h), _font, white,
                          hover->tip);
    }
}

bool CStaticMapMain::SquadPanelClick(float x, float y)
{
    AIUnit* me = GetMyUnit();
    AIGroup* myGroup = me ? me->GetGroup() : nullptr;
    if (!myGroup || myGroup->Leader() != me || myGroup->NUnits() <= 1)
    {
        return false;
    }
    const int squads = Campaign::OrderableSquads();
    const bool other = _otherSquad >= 0 && _otherSquad < squads;
    const PanelLayout l = LayoutPanel(_x, _y, _w, _h, PanelTextH, _font, _wScreen, _hScreen, other, squads);
    if (x < l.x || x > l.x + l.w || y < l.y || y > l.y + l.h)
    {
        return false;
    }
    for (const PanelButton& b : l.buttons)
    {
        if (x < b.x || x > b.x + b.w || y < b.y || y > b.y + b.h)
        {
            continue;
        }
        const Team team = Squad::SelectedTeam();
        const bool suppressButton = b.row == PanelRow::Rules && b.value == int(Squad::Rules::Suppress);
        if (!suppressButton)
        {
            _suppressPlace = false; // (any other button: no Suppress waypoint after all)
        }
        // the other squads: picked (pressed again: back to Alpha), and their orders
        if (b.row == PanelRow::Team && (b.value >= OtherSquadButton || b.value == OtherAlphaButton))
        {
            const int pick = b.value >= OtherSquadButton ? b.value - OtherSquadButton : -1;
            _otherSquad = pick == _otherSquad ? -1 : pick;
            _teamPointIndex = -1;
            return true;
        }
        if (other)
        {
            _teamPointIndex = -1;
            if (b.row == PanelRow::Rules && b.value == int(Squad::Rules::Suppress))
            {
                _suppressPlace = !_suppressPlace;
                if (_suppressPlace && GWorld->UI())
                {
                    GWorld->UI()->ShowHint("Suppress: click the map where to fire (Shift+click: after the route)");
                }
                return true;
            }
            _suppressPlace = false;
            if (b.row == PanelRow::Rules)
            {
                Campaign::OrderSquadRules(_otherSquad, b.value);
            }
            else if (b.row == PanelRow::Pace)
            {
                Campaign::OrderSquadPace(_otherSquad, b.value);
            }
            else if (b.row == PanelRow::Order)
            {
                Campaign::OrderSquadStop(_otherSquad, b.value == 2);
            }
            return true;
        }
        if (b.row == PanelRow::Team)
        {
            // pressed again: deselected
            Squad::ToggleOrderTeam(myGroup, Team(b.value));
            _teamPointIndex = -1;
        }
        else if (NobodySelected() && !TeamPointSelected())
        {
            if (GWorld->UI())
            {
                GWorld->UI()->ShowHint("Select a team or the squad first");
            }
        }
        else if (b.row == PanelRow::Rules && b.value == RetreatButton)
        {
            // smoke and a fighting retreat, away from the nearest enemy
            _teamPointIndex = -1;
            Squad::OrderRetreat(myGroup, team);
        }
        else if (b.row == PanelRow::Order && b.value == GunButton)
        {
            // the fire team's M2: deployed where its route ends (or here), or
            // packed up; a deploy not yet begun called off
            _teamPointIndex = -1;
            switch (CrewServed::TeamGun(team))
            {
                case CrewServed::TeamGunState::Parts:
                    CrewServed::OrderDeploy(team);
                    break;
                case CrewServed::TeamGunState::Deployed:
                    CrewServed::OrderPackUp(team);
                    break;
                case CrewServed::TeamGunState::Busy:
                    CrewServed::CancelDeploy(team);
                    break;
                default:
                    break;
            }
        }
        else if (b.row == PanelRow::Order)
        {
            _teamPointIndex = -1;
            if (b.value == 2)
            {
                // clear the route(s), and the team holds where it is
                Squad::StopPlans(team);
                Squad::OrderHold(myGroup, team);
            }
            else
            {
                Squad::StopPlans(team);
                if (b.value == 0)
                {
                    Squad::OrderHold(myGroup, team);
                }
                else
                {
                    Squad::OrderRegroup(myGroup, team);
                }
            }
        }
        else
        {
            const bool point = TeamPointSelected();
            if (suppressButton && !point)
            {
                // Suppress is a waypoint's: the next click on the map places
                // it (pressed again: not)
                if (team != Squad::Alpha && team != Squad::Bravo && team != Squad::Charlie)
                {
                    _suppressPlace = false;
                    if (GWorld->UI())
                    {
                        GWorld->UI()->ShowHint("Suppress: pick a fire team first");
                    }
                    return true;
                }
                _suppressPlace = !_suppressPlace;
                if (_suppressPlace && GWorld->UI())
                {
                    GWorld->UI()->ShowHint("Suppress: click the map where to fire (Shift+click: after the route)");
                }
                return true;
            }
            _suppressPlace = false;
            Squad::Orders orders =
                point ? Squad::Route(Team(_teamPointTeam))[_teamPointIndex].orders : Squad::TeamOrders(team);
            if (b.row == PanelRow::Rules)
            {
                orders.rules = Squad::Rules(b.value);
            }
            else if (b.row == PanelRow::Stance)
            {
                orders.stance = Squad::Stance(b.value);
            }
            else if (b.row == PanelRow::Formation)
            {
                orders.formation = Squad::Formation(b.value);
            }
            else if (b.row == PanelRow::Spacing)
            {
                orders.spacing = Squad::Spacing(b.value);
            }
            else
            {
                orders.pace = Squad::Pace(b.value);
            }
            if (point)
            {
                Squad::SetRoutePointOrders(myGroup, Team(_teamPointTeam), _teamPointIndex, orders);
            }
            else
            {
                Squad::OrderAll(myGroup, team, orders);
            }
        }
        return true;
    }
    return true; // the panel's background: nothing, but not a map click either
}

void CStaticMapMain::DrawLabel(struct SignInfo& info, PackedColor color)
{
    AICenter* myCenter = GetMyCenter();

    RString text;
    Point3 pos;
    switch (info._type)
    {
        case signNone:
            break;
        case signUnit:
            if (info._unit)
            {
                text = info._unit->GetGroup()->GetName();
                pos = info._unit->Position();
            }
            break;
        case signVehicle:
            if (myCenter && info._id != nullptr)
            {
                const AITargetInfo* enemy = myCenter->FindTargetInfo(info._id);
                if (enemy)
                {
                    text = enemy->_type->GetDisplayName();
                    pos = enemy->_realPos;
                }
            }
            break;
        case signStatic:
            if (myCenter && info._id != nullptr)
            {
                const AITargetInfo* building = myCenter->FindTargetInfo(info._id);
                if (building)
                {
                    text = building->_type->GetDisplayName();
                    pos = building->_realPos;
                }
            }
            break;
        case signArcadeWaypoint:
            if (myCenter)
            {
                if (info._indexGroup < 0 || info._indexGroup >= myCenter->NGroups())
                {
                    break;
                }
                AIGroup* group = myCenter->GetGroup(info._indexGroup);
                if (group)
                {
                    PoseidonAssert(info._index < group->NWaypoints());
                    const ArcadeWaypointInfo& wInfo = group->GetWaypoint(info._index);
                    text = LocalizeString(IDS_AC_MOVE + wInfo.type - ACMOVE);
                    pos = wInfo.position;
                }
            }
            break;
        case signArcadeSensor:
        {
            Vehicle* veh = sensorsMap[info._index];
            Detector* det = dyn_cast<Detector>(veh);
            if (!det)
            {
                break;
            }
            pos = det->Position();
            if (det->GetText().GetLength() > 0)
            {
                text = det->GetText();
            }
            else
            {
                text = LocalizeString(IDS_SENSOR);
            }
            ArcadeSensorType type = (ArcadeSensorType)det->GetAction();
            if (type != ASTNone)
            {
                text = text + RString(" (") + LocalizeString(IDS_SENSORTYPE_NONE + type) + RString(")");
            }
        }
        break;
    }

    if (text.GetLength() > 0)
    {
        DrawCoord posMap = WorldToScreen(pos);

        // place label
        float w = GLOB_ENGINE->GetTextWidth(_sizeLabel, _fontLabel, text);
        float h = _sizeLabel;
        posMap.x -= 0.5 * w;
        posMap.y -= 0.01 + h;

        MipInfo mip = GLOB_ENGINE->TextBank()->UseMipmap(nullptr, 0, 0);
        GLOB_ENGINE->Draw2D(mip, _colorLabelBackground,
                            Rect2DPixel(posMap.x * _wScreen, posMap.y * _hScreen, w * _wScreen, h * _hScreen),
                            _clipRect);

        GLOB_ENGINE->DrawText(posMap, _sizeLabel, Rect2DFloat(_x, _y, _w, _h), _fontLabel, color, text);
    }
}

void CStaticMapMain::DrawExposureEnemy(AICenter* center, float x, float y, float xStep, float yStep, int i, int j,
                                       int iStep, int jStep)
{
    Draw2DPars pars;
    int maxAlpha8 = 0;
    const float coef = 0.5 / (256 * EXPOSURE_COEF);

    float alpha = coef * center->GetExposureOptimistic(i, j);
    int alpha8TL = toIntFloor(alpha * 255);
    alpha = coef * center->GetExposureOptimistic(i + iStep, j);
    int alpha8TR = toIntFloor(alpha * 255);
    alpha = coef * center->GetExposureOptimistic(i, j + jStep);
    int alpha8BL = toIntFloor(alpha * 255);
    alpha = coef * center->GetExposureOptimistic(i + iStep, j + jStep);
    int alpha8BR = toIntFloor(alpha * 255);

    if (maxAlpha8 <= alpha8TL)
    {
        if (alpha8TL > 255)
        {
            alpha8TL = 255;
        }
        maxAlpha8 = alpha8TL;
    }
    else if (alpha8TL < 0)
    {
        alpha8TL = 0;
    }
    if (maxAlpha8 <= alpha8TR)
    {
        if (alpha8TR > 255)
        {
            alpha8TR = 255;
        }
        maxAlpha8 = alpha8TR;
    }
    else if (alpha8TR < 0)
    {
        alpha8TR = 0;
    }
    if (maxAlpha8 <= alpha8BL)
    {
        if (alpha8BL > 255)
        {
            alpha8BL = 255;
        }
        maxAlpha8 = alpha8BL;
    }
    else if (alpha8BL < 0)
    {
        alpha8BL = 0;
    }
    if (maxAlpha8 <= alpha8BR)
    {
        if (alpha8BR > 255)
        {
            alpha8BR = 255;
        }
        maxAlpha8 = alpha8BR;
    }
    else if (alpha8BR < 0)
    {
        alpha8BR = 0;
    }

    if (maxAlpha8 > 0)
    {
        pars.SetColor(_colorExposureEnemy);
        // TL
        pars.colorTL.SetA8(alpha8TL);
        // TR
        pars.colorTR.SetA8(alpha8TR);
        // BL
        pars.colorBL.SetA8(alpha8BL);
        // BR
        pars.colorBR.SetA8(alpha8BR);

        pars.SetU(0, 0);
        pars.SetV(0, 0);
        pars.vTL += 1;
        pars.uTR += 1;
        pars.vTR += 1;
        pars.uBR += 1;

        Rect2DPixel rect(x * _wScreen, y * _hScreen, xStep * _wScreen, yStep * _hScreen);

        pars.mip = GLOB_ENGINE->TextBank()->UseMipmap(nullptr, 0, 0);
        pars.spec = NoZBuf | IsAlpha | IsAlphaFog | NoClamp;
        GLOB_ENGINE->Draw2D(pars, rect, _clipRect);

        // draw exposure text

        // draw text information about the field
        if (xStep > 0.05f)
        {
            float exposure = center->GetExposureOptimistic(i, j - 1);
            if (exposure > 0)
            {
                float ty = y;
                float tsize = xStep * 5 * _fontNames->Height();
                // float tsize = 0.2;
                ty += tsize;
                ty += tsize;
                ty += tsize;
                GEngine->DrawTextF(Point2DFloat(x, ty), tsize, Rect2DFloat(x, y, xStep, yStep), _fontNames, _colorNames,
                                   "enemy %.0f", exposure);
                ty += tsize;
            }
        }
    }
}

void CStaticMapMain::DrawExposureUnknown(AICenter* center, float x, float y, float xStep, float yStep, int i, int j,
                                         int iStep, int jStep)
{
    Draw2DPars pars;
    int maxAlpha8 = 0;
    const float coef = 0.5 / (256 * EXPOSURE_COEF);

    float alpha = coef * center->GetExposureUnknown(i, j);
    int alpha8TL = toIntFloor(alpha * 255);
    alpha = coef * center->GetExposureUnknown(i + iStep, j);
    int alpha8TR = toIntFloor(alpha * 255);
    alpha = coef * center->GetExposureUnknown(i, j + jStep);
    int alpha8BL = toIntFloor(alpha * 255);
    alpha = coef * center->GetExposureUnknown(i + iStep, j + jStep);
    int alpha8BR = toIntFloor(alpha * 255);

    if (maxAlpha8 <= alpha8TL)
    {
        if (alpha8TL > 255)
        {
            alpha8TL = 255;
        }
        maxAlpha8 = alpha8TL;
    }
    else if (alpha8TL < 0)
    {
        alpha8TL = 0;
    }
    if (maxAlpha8 <= alpha8TR)
    {
        if (alpha8TR > 255)
        {
            alpha8TR = 255;
        }
        maxAlpha8 = alpha8TR;
    }
    else if (alpha8TR < 0)
    {
        alpha8TR = 0;
    }
    if (maxAlpha8 <= alpha8BL)
    {
        if (alpha8BL > 255)
        {
            alpha8BL = 255;
        }
        maxAlpha8 = alpha8BL;
    }
    else if (alpha8BL < 0)
    {
        alpha8BL = 0;
    }
    if (maxAlpha8 <= alpha8BR)
    {
        if (alpha8BR > 255)
        {
            alpha8BR = 255;
        }
        maxAlpha8 = alpha8BR;
    }
    else if (alpha8BR < 0)
    {
        alpha8BR = 0;
    }

    if (maxAlpha8 > 0)
    {
        pars.SetColor(_colorExposureUnknown);
        // TL
        pars.colorTL.SetA8(alpha8TL);
        // TR
        pars.colorTR.SetA8(alpha8TR);
        // BL
        pars.colorBL.SetA8(alpha8BL);
        // BR
        pars.colorBR.SetA8(alpha8BR);

        pars.vTL += 1;
        pars.uTR += 1;
        pars.vTR += 1;
        pars.uBR += 1;

        Rect2DPixel rect(x, y, xStep, yStep);

        pars.mip = GLOB_ENGINE->TextBank()->UseMipmap(nullptr, 0, 0);
        pars.spec = NoZBuf | IsAlpha | IsAlphaFog | NoClamp;
        GLOB_ENGINE->Draw2D(pars, rect, _clipRect);
    }
}

inline PackedColor CostToColor(float cost)
{
    static const float int1 = 1.0;
    static const float invint1 = (1.0 / int1);
    static const float int2 = 4.0;
    static const float invint2 = (1.0 / int2);
    static const float int12 = int1 + int2;

    static const float alpha = 0.5;
    static const Color colorR(1, 0, 0, alpha);
    static const Color colorG(0, 1, 0, alpha);
    static const Color colorY(1, 1, 0, alpha);

    saturateMin(cost, int12);
    if (cost <= int1)
    {
        return PackedColor(colorY * (cost * invint1) + colorG * (1 - cost * invint1));
    }
    else
    {
        cost -= int1;
        return PackedColor(colorR * (cost * invint2) + colorY * (1 - cost * invint2));
    }
}

void CStaticMapMain::DrawCost(AISubgroup* subgroup, float invCost, float x, float y, float xStep, float yStep, int i,
                              int j, int iStep, int jStep)
{
    GeographyInfo geogr = GLOB_LAND->GetGeography(i, j - 1);

    Draw2DPars pars;
    pars.SetU(0, 0);
    pars.SetV(0, 0);
    pars.vTL += 1;
    pars.uTR += 1;
    pars.vTR += 1;
    pars.uBR += 1;

    float cost;
    if (iStep == 1 && jStep == -1)
    {
        // ALL
        cost = subgroup->GetFieldCost(i, j + jStep) * invCost;
        pars.SetColor(CostToColor(cost));
    }
    else
    {
        // TL
        cost = subgroup->GetFieldCost(i, j) * invCost;
        pars.colorTL = CostToColor(cost);
        // TR
        cost = subgroup->GetFieldCost(i + iStep, j) * invCost;
        pars.colorTR = CostToColor(cost);
        // BL
        cost = subgroup->GetFieldCost(i, j + jStep) * invCost;
        pars.colorBL = CostToColor(cost);
        // BR
        cost = subgroup->GetFieldCost(i + iStep, j + jStep) * invCost;
        pars.colorBR = CostToColor(cost);
    }

    pars.mip = GLOB_ENGINE->TextBank()->UseMipmap(nullptr, 0, 0);
    pars.spec = NoZBuf | IsAlpha | IsAlphaFog | NoClamp;
    Rect2DPixel rect(x * _wScreen, y * _hScreen, xStep * _wScreen, yStep * _hScreen);
    GEngine->Draw2D(pars, rect, _clipRect);

    // draw text information about the field
    if (xStep > 0.05f)
    {
        float ty = y;
        float tsize = xStep * 5 * _fontNames->Height();
        // float tsize = 0.2;
        GEngine->DrawTextF(Point2DFloat(x, ty), tsize, Rect2DFloat(x, y, xStep, yStep), _fontNames, _colorNames,
                           "softObj %d", geogr.u.howManyObjects);
        ty += tsize;

        if (geogr.u.howManyHardObjects > 0)
        {
            GEngine->DrawTextF(Point2DFloat(x, ty), tsize, Rect2DFloat(x, y, xStep, yStep), _fontNames, _colorNames,
                               "hardObj %d", geogr.u.howManyHardObjects);
            ty += tsize;
        }

        GEngine->DrawTextF(Point2DFloat(x, ty), tsize, Rect2DFloat(x, y, xStep, yStep), _fontNames, _colorNames,
                           "grad %d", geogr.u.gradient);
        ty += tsize;

        if (geogr.u.forestOuter)
        {
            GEngine->DrawText(Point2DFloat(x, ty), tsize, Rect2DFloat(x, y, xStep, yStep), _fontNames, _colorNames,
                              "Outer forest");
            ty += tsize;
        }

        if (geogr.u.forestInner)
        {
            GEngine->DrawText(Point2DFloat(x, ty), tsize, Rect2DFloat(x, y, xStep, yStep), _fontNames, _colorNames,
                              "Inner forest");
            ty += tsize;
        }

        if (geogr.u.road)
        {
            GEngine->DrawText(Point2DFloat(x, ty), tsize, Rect2DFloat(x, y, xStep, yStep), _fontNames, _colorNames,
                              "Road");
            ty += tsize;
        }
        if (geogr.u.track)
        {
            GEngine->DrawText(Point2DFloat(x, ty), tsize, Rect2DFloat(x, y, xStep, yStep), _fontNames, _colorNames,
                              "Track");
            ty += tsize;
        }

        if (geogr.u.waterDepth > 0)
        {
            GEngine->DrawTextF(Point2DFloat(x, ty), tsize, Rect2DFloat(x, y, xStep, yStep), _fontNames, _colorNames,
                               "Water %d", geogr.u.waterDepth);
            ty += tsize;
        }
        if (geogr.u.full)
        {
            GEngine->DrawText(Point2DFloat(x, ty), tsize, Rect2DFloat(x, y, xStep, yStep), _fontNames, _colorNames,
                              "Square full");
            ty += tsize;
        }
    }

    if (iStep == 1 && jStep == -1)
    {
        RoadList& roadList = GRoadNet->GetRoadList(i, j - 1);
        int i, j, n = roadList.Size();
        if (n > 0)
        {
            bool found = false;
            for (i = 0; i < n; i++)
            {
                RoadLink* item = roadList[i];
                for (j = 0; j < item->NConnections(); j++)
                {
                    if (!item->Connections()[j])
                    {
                        found = true;
                        break;
                    }
                }
                if (found)
                {
                    break;
                }
            }
            PackedColor color = PackedColor(found ? Color(1, .2, .2, 1) : Color(1, 1, 1, 1));
            GLOB_ENGINE->DrawLine(
                Line2DPixel(x * _wScreen, y * _hScreen, (x + xStep) * _wScreen, (y + yStep) * _hScreen), color, color,
                _clipRect);
            GLOB_ENGINE->DrawLine(
                Line2DPixel(x * _wScreen, (y + yStep) * _hScreen, (x + xStep) * _wScreen, y * _hScreen), color, color,
                _clipRect);
        }
    }
}

void CStaticMapMain::DrawInfo()
{
    if (_scaleX > 0.2)
    {
        return;
    }

    float coef = 100.0;   // width of field in global coord.
    float invCoef = 0.01; // 1.0 / coef;

    int xFrom = toIntFloor(-_mapX * _scaleX * coef);
    int zFrom = toIntFloor((_invScaleY - (_h - _mapY)) * _scaleY * coef);
    int xTo = toIntFloor((_w - _mapX) * _scaleX * coef);
    int zTo = toIntFloor((_invScaleY - (-_mapY)) * _scaleY * coef);

    float xBeg = _x + _mapX + xFrom * _invScaleX * invCoef;
    float zBeg = _y + _mapY + (_invScaleY - zFrom * _invScaleY * invCoef);
    float xFld = _invScaleX * invCoef;
    float zFld = _invScaleY * invCoef;

    float zAct = zBeg;
    for (int z = zFrom; z <= zTo; z++)
    {
        float xAct = xBeg;
        for (int x = xFrom; x <= xTo; x++)
        {
            DrawInfo(xAct, zAct - zFld, xFld, zFld, x, z);
            xAct += xFld;
        }
        zAct -= zFld;
    }
}

void CStaticMapMain::DrawInfo(float x, float y, float xStep, float yStep, int i, int j)
{
    static const int maxSubgroups = 3;
    static const int maxEnemies = 3;

    float tsize = xStep * 6 * _fontNames->Height();
    float ty = y + 0.5 * (yStep - (maxSubgroups + 1) * tsize);

    int indices[maxEnemies];
    for (int l = 0; l < maxEnemies; l++)
    {
        indices[l] = -1;
    }
    for (int k = 0; k < GMainMapInfo.enemyInfo.Size(); k++)
    {
        MapEnemyInfo& info = GMainMapInfo.enemyInfo[k];
        if (info.x != i || info.z != j)
        {
            continue;
        }
        for (int l = 0; l < maxEnemies; l++)
        {
            if (indices[l] < 0)
            {
                indices[l] = k;
                break;
            }
            else
            {
                float kCost = info.type->GetCost();
                float lCost = GMainMapInfo.enemyInfo[indices[l]].type->GetCost();
                if (kCost >= lCost)
                {
                    for (int i = maxEnemies - 1; i > l; i--)
                    {
                        indices[i] = indices[i - 1];
                    }
                    indices[l] = k;
                    break;
                }
            }
        }
    }
    if (indices[0] >= 0)
    {
        float left = x;
        float maxTime = 0;
        for (int l = 0; l < maxEnemies; l++)
        {
            int k = indices[l];
            if (k < 0)
            {
                break;
            }
            MapEnemyInfo& info = GMainMapInfo.enemyInfo[k];
            saturateMax(maxTime, info.time);
        }
        int hour = toIntFloor(maxTime);
        int minute = toIntFloor(60.0 * (maxTime - hour));
        GEngine->DrawTextF(Point2DFloat(x, ty), tsize, Rect2DFloat(x, y, xStep, yStep), _fontNames, _colorEnemy,
                           "% 2d:%02d", hour, minute);
        left += GEngine->GetTextWidthF(tsize, _fontNames, "% 2d:%02d", hour, minute);
        float height = tsize;
        float width = height * (_hScreen / _wScreen);
        for (int l = 0; l < maxEnemies; l++)
        {
            int k = indices[l];
            if (k < 0)
            {
                break;
            }
            MapEnemyInfo& info = GMainMapInfo.enemyInfo[k];
            Texture* texture = info.type->GetIcon();
            MipInfo mip = GEngine->TextBank()->UseMipmap(texture, 0, 0);
            GEngine->Draw2D(mip, _colorEnemy,
                            Rect2DPixel(left * _wScreen, ty * _hScreen, width * _wScreen, height * _hScreen),
                            Rect2DPixel(x * _wScreen, y * _hScreen, xStep * _wScreen, yStep * _hScreen));
            left += width;
        }
        ty += height;
    }

    // newest infos first
    int n = 0;
    for (int k = GMainMapInfo.unitInfo.Size() - 1; k >= 0; k--)
    {
        MapUnitInfo& info = GMainMapInfo.unitInfo[k];
        AIUnit* unit = info.unit;
        if (!unit)
        {
            GMainMapInfo.unitInfo.Delete(k);
            continue;
        }
        if (info.x != i || info.z != j)
        {
            continue;
        }
        int hour = toIntFloor(info.time);
        int minute = toIntFloor(60.0 * (info.time - hour));
        GEngine->DrawTextF(Point2DFloat(x, ty), tsize, Rect2DFloat(x, y, xStep, yStep), _fontNames, _colorFriendly,
                           "% 2d:%02d %d", hour, minute, unit->ID());
        ty += tsize;
        n++;
        if (n >= maxSubgroups)
        {
            break;
        }
    }
}

AIUnit* CStaticMapMain::GetMyUnit()
{
    return GLOB_WORLD->FocusOn();
}

AICenter* CStaticMapMain::GetMyCenter()
{
    AIUnit* me = GetMyUnit();
    AIGroup* myGroup = me ? me->GetGroup() : nullptr;
    AICenter* myCenter = myGroup ? myGroup->GetCenter() : nullptr;

    if (myCenter)
    {
        return myCenter;
    }

    switch (Glob.header.playerSide)
    {
        case TEast:
            return GLOB_WORLD->GetEastCenter();
        case TWest:
            return GLOB_WORLD->GetWestCenter();
        case TGuerrila:
            return GLOB_WORLD->GetGuerrilaCenter();
        default:
            Fail("Side");
            return nullptr;
    }
}

void CStaticMapMain::DrawExposure()
{
#if _ENABLE_CHEATS
    if (!_show)
        return;
#endif

    AICenter* myCenter = GetMyCenter();
    if (!myCenter)
    {
        return;
    }

    float invLandRange = 1.0 / LandRange;
    float ptsLand = 800.0 * _invScaleX * invLandRange; // avoid dependece on video resolution
    float invPtsLand = 1.0 / ptsLand;

    int iStep = toIntCeil(ptsPerSquareExp * invPtsLand);
    float xStep = iStep * invLandRange * _invScaleX;
    int jStep = iStep;
    float yStep = jStep * invLandRange * _invScaleY;
    int iMin = iStep * toIntFloor(-_mapX / xStep);
    float xMin = _x - fmod(-_mapX, xStep);
    int jMin = LandRange - jStep * toIntFloor(-_mapY / yStep);
    float yMin = _y - fmod(-_mapY, yStep);

    float y = yMin;
    int j = jMin;
    while (j >= 0 && y <= _y + _h)
    {
        float x = xMin;
        int i = iMin;
        while (i < LandRange && x <= _x + _w)
        {
            DrawExposureEnemy(myCenter, x, y, xStep, yStep, i, j, iStep, -jStep);
            DrawExposureUnknown(myCenter, x, y, xStep, yStep, i, j, iStep, -jStep);
            i += iStep;
            x += xStep;
        }
        j -= jStep;
        y += yStep;
    }
}

void CStaticMapMain::DrawCost()
{
    AIUnit* me = GetMyUnit();
    if (!me)
    {
        return;
    }
    AISubgroup* mySubgroup = me->GetSubgroup();
    if (!mySubgroup)
    {
        return;
    }

    GeographyInfo geogr;
    geogr.packed = 0;
    float costNormal = -FLT_MAX;
    for (int i = 0; i < mySubgroup->NUnits(); i++)
    {
        AIUnit* unit = mySubgroup->GetUnit(i);
        if (!unit || !unit->IsUnit())
        {
            continue;
        }
        float cost = unit->GetVehicle()->GetCost(geogr) * unit->GetVehicle()->GetFieldCost(geogr);
        if (cost > costNormal)
        {
            costNormal = cost;
        }
    }
    float invCost = 1.0 / (costNormal * LandGrid);

    float invLandRange = 1.0 / LandRange;
    float ptsLand = 800.0 * _invScaleX * invLandRange; // avoid dependece on video resolution
    float invPtsLand = 1.0 / ptsLand;

    int iStep = toIntCeil(ptsPerSquareCost * invPtsLand);
    float xStep = iStep * invLandRange * _invScaleX;
    int jStep = iStep;
    float yStep = jStep * invLandRange * _invScaleY;
    int iMin = iStep * toIntFloor(-_mapX / xStep);
    float xMin = _x - fmod(-_mapX, xStep);
    int jMin = LandRange - jStep * toIntFloor(-_mapY / yStep);
    float yMin = _y - fmod(-_mapY, yStep);

    float y = yMin;
    int j = jMin;
    while (j >= 0 && y <= _y + _h)
    {
        float x = xMin;
        int i = iMin;
        while (i < LandRange && x <= _x + _w)
        {
            // get geography info
            DrawCost(mySubgroup, invCost, x, y, xStep, yStep, i, j, iStep, -jStep);
            i += iStep;
            x += xStep;
        }
        j -= jStep;
        y += yStep;
    }
}

void CStaticMapMain::DrawUnits(AICenter* center)
{
    if (!center)
    {
        return;
    }
    AICenter* myCenter = GetMyCenter();
    if (!myCenter)
    {
        return;
    }

    PackedColor colorAlive;
    PackedColor colorDead;
    TargetSide side = center->GetSide();
    if (myCenter->IsFriendly(side))
    {
        colorAlive = _colorFriendly;
        colorDead = PackedColor(Color(0, 1, 1));
    }
    else if (myCenter->IsEnemy(side))
    {
        colorAlive = _colorEnemy;
        colorDead = PackedColor(Color(1, 1, 0));
    }
    else if (myCenter->IsNeutral(side))
    {
        colorAlive = _colorNeutral;
        colorDead = PackedColor(Color(1, 0, 1));
    }
    else
    {
        colorAlive = _colorUnknown;
        colorDead = PackedColor(Color(1, 0, 1));
    }

    for (int i = 0; i < center->NGroups(); i++)
    {
        AIGroup* grp = center->GetGroup(i);
        if (!grp)
        {
            continue;
        }
        for (int j = 0; j < MAX_UNITS_PER_GROUP; j++)
        {
            AIUnit* unit = grp->UnitWithID(j + 1);
            if (!unit)
            {
                continue;
            }
            int size = 10;
            if (unit->IsGroupLeader())
            {
                size = 16;
            }
            PackedColor color = colorAlive;
            if (unit->GetLifeState() != AIUnit::LSAlive)
            {
                color = colorDead;
            }
            Vector3 dir = unit->GetVehicle()->Direction();
            float azimut = atan2(dir.X(), dir.Z());
            DrawSign(unit->GetVehicle()->GetIcon(), color, unit->Position(), size, size, azimut);
        }
    }
}

void CStaticMapMain::DrawExt(float alpha)
{
    CStaticMap::DrawExt(alpha);

#if _ENABLE_CHEATS
    if (!_show)
        return;

    if (_showUnits || _showTargets)
        DrawExposure();
    if (CHECK_DIAG(DECostMap))
        DrawCost();
#endif

    AIUnit* me = GetMyUnit();
    AIGroup* myGroup = me ? me->GetGroup() : nullptr;
    AICenter* myCenter = GetMyCenter();
    if (!myCenter)
    {
        return;
    }

    DrawCommands();
    DrawMarkers();
#if _ENABLE_CHEATS
    if (_showSensors)
        DrawSensors();
#endif
    if (myGroup)
    {
        DrawWaypoints(myCenter, myGroup);
        DrawTeamRoutes(myGroup);
        if (myGroup->Leader() == me && myGroup->NUnits() > 1)
        {
            DrawSquadPanel(myGroup);
        }
    }

    // Dev-panel show-all-units cheat — independent of the legacy
    // _showUnits (which is _ENABLE_CHEATS-only).  Draws every AICenter
    // unconditionally so the player sees ALL sides regardless of
    // fog-of-war / side filtering.
    if (DebugCheats::Cmd_ShowAllUnits::IsActive())
    {
        DrawUnits(GWorld->GetWestCenter());
        DrawUnits(GWorld->GetEastCenter());
        DrawUnits(GWorld->GetGuerrilaCenter());
        DrawUnits(GWorld->GetCivilianCenter());
        DrawUnits(GWorld->GetLogicCenter());
    }
#if _ENABLE_CHEATS
    if (_showUnits)
    {
        DrawUnits(GWorld->GetWestCenter());
        DrawUnits(GWorld->GetEastCenter());
        DrawUnits(GWorld->GetGuerrilaCenter());
        DrawUnits(GWorld->GetCivilianCenter());
        DrawUnits(GWorld->GetLogicCenter());
    }
    else if (_showTargets)
    {
        // draw targets
        int n = myCenter->NTargets();
        for (int i = 0; i < n; i++)
        {
            const AITargetInfo& info = myCenter->GetTarget(i);
            if (info._vanished)
                continue;
            Object* objTgt = info._idExact;
            EntityAI* veh = dyn_cast<EntityAI>(objTgt);
            if (!veh)
                continue;
            // const VehicleType *type = veh->GetType(info.FadingTypeAccuracy());
            // TargetSide side = veh->GetTargetSide(info.FadingSideAccuracy());
            const VehicleType* type = info._type;
            TargetSide side = info._destroyed ? TCivilian : info._side;

            // if (info._disappeared) side = TCivilian;

            int size = 16;
            int alpha8 = 255;
            if (!type->IsKindOf(GLOB_WORLD->Preloaded(VTypeStrategic)))
            {
                if (!type->IsKindOf(GLOB_WORLD->Preloaded(VTypeAllVehicles)))
                    continue;
                float alpha = info.FadingPositionAccuracy();
                if (alpha < 0.1)
                    continue;
                alpha8 = toIntFloor(alpha * 255);
                if (alpha8 < 0)
                    alpha8 = 0;
                if (alpha8 > 255)
                    alpha8 = 255;
            }

            PackedColor color;
            if (side == TCivilian)
                color = _colorCivilian;
            else if (myCenter->IsFriendly(side))
                color = _colorFriendly;
            else if (myCenter->IsEnemy(side))
                color = _colorEnemy;
            else if (myCenter->IsNeutral(side))
                color = _colorNeutral;
            else
                color = _colorUnknown;
            color.SetA8(alpha8);

            float azimut = atan2(info._dir.X(), info._dir.Z());
            DrawSign(type->GetIcon(), color, info._realPos, size, size, azimut);
        }
    }
    else
#endif
        if (USER_CONFIG.IsEnabled(DTMap))
    {
        if (myGroup)
        {
            int n = myGroup->GetTargetList().Size();
            for (int i = 0; i < n; i++)
            {
                const Target* target = myGroup->GetTargetList()[i];
                if (!target->IsKnownBy(me) || target->vanished || target->destroyed)
                {
                    continue;
                }

                const VehicleType* type = target->type;
                if (!type->IsKindOf(GWorld->Preloaded(VTypeAllVehicles)) &&
                    !type->IsKindOf(GWorld->Preloaded(VTypeStrategic)))
                {
                    continue;
                }

                // visibility
                float visible = target->FadingSpotability();
                if (visible <= 0.01)
                {
                    continue;
                }
                saturateMin(visible, 1);

                // color
                TargetSide side = target->side;
                PackedColor color;
                if (side == TCivilian)
                {
                    color = _colorCivilian;
                }
                else if (myCenter->IsFriendly(side))
                {
                    color = _colorFriendly;
                }
                else if (myCenter->IsEnemy(side))
                {
                    color = _colorEnemy;
                }
                else if (myCenter->IsNeutral(side))
                {
                    color = _colorNeutral;
                }
                else
                {
                    color = _colorUnknown;
                }
                color.SetA8(toIntFloor(color.A8() * visible));

                int size = 16;
                Vector3 pos = target->AimingPosition();
                Vector3 dir = VZero; // ???
                float azimut = atan2(dir.X(), dir.Z());
                DrawSign(target->type->GetIcon(), color, target->position, size, size, azimut);
            }
        }
    }
    else
    {
        DrawInfo();
    }

    // draw selected units
#if _ENABLE_CHEATS
    if (_showUnits && myGroup && me == myGroup->Leader() || USER_CONFIG.IsEnabled(DTMap))
    {
        for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
        {
            AIUnit* unit = Poseidon::GetSelectedUnit(i);
            if (!unit)
                continue;
            Point3 pos = unit->Position();
            DrawCoord posMap = WorldToScreen(pos);
            bool draw = DrawSign(_iconSelect, _colorSelect, posMap, 16, 16, 0);
            if (draw)
            {
                float x = posMap.x + 0.015;
                float y = posMap.y - 0.015;
                GLOB_ENGINE->DrawTextF(Point2DFloat(x, y), _sizeUnits, _fontUnits, _colorSelect, "%d", i + 1);
            }
        }
    }
#endif

    // draw myself
    if (
#if _ENABLE_CHEATS
        _showUnits ||
#endif
        USER_CONFIG.IsEnabled(DTMap))
    {
        Object* myVehicle = nullptr;
        if (me)
        {
            myVehicle = me->GetVehicle();
        }
        else if (GLOB_WORLD->CameraOn())
        {
            myVehicle = GLOB_WORLD->CameraOn();
        }

        if (myVehicle)
        {
            Point3 pos = myVehicle->Position();
            bool draw = DrawSign(_iconPlayer, _colorMe, pos, 16, 16, 0);
            if (draw)
            {
                // draw orientation
                Vector3 dir = myVehicle->Direction();
                dir[1] = 0;
                dir.Normalize();
                DrawCoord ptB = WorldToScreen(pos);
                DrawCoord ptE;
                ptE.x = ptB.x + 0.02 * dir.X();
                ptE.y = ptB.y - 0.02 * dir.Z();
                GLOB_ENGINE->DrawLine(
                    Line2DPixel(ptB.x * _wScreen, ptB.y * _hScreen, ptE.x * _wScreen, ptE.y * _hScreen), _colorMe,
                    _colorMe, _clipRect);
            }
        }
    }
    else if (me)
    {
        const VehicleType* type = me->GetVehicle()->GetType();
        if (type->IsKindOf(GWorld->Preloaded(VTypeAir)) || type->IsKindOf(GWorld->Preloaded(VTypeTank)))
        {
            PackedColor color = PackedColor(Color(0, 0, 0, 1));
            const float h1 = 4.0 * _hScreen * (1.0 / 480);
            const float w1 = 4.0 * _wScreen * (1.0 / 640);
            const float h2 = 8.0 * _hScreen * (1.0 / 480);
            const float w2 = 8.0 * _wScreen * (1.0 / 640);
            DrawCoord pt = WorldToScreen(me->Position());
            pt.x *= _wScreen;
            pt.y *= _hScreen;
            GEngine->DrawLine(Line2DPixel(_clipRect.x, pt.y, pt.x - w1, pt.y), color, color, _clipRect);
            GEngine->DrawLine(Line2DPixel(pt.x + w1, pt.y, _clipRect.x + _clipRect.w, pt.y), color, color, _clipRect);
            GEngine->DrawLine(Line2DPixel(pt.x, _clipRect.y, pt.x, pt.y - h1), color, color, _clipRect);
            GEngine->DrawLine(Line2DPixel(pt.x, pt.y + h1, pt.x, _clipRect.y + _clipRect.h), color, color, _clipRect);
            MipInfo mip = GEngine->TextBank()->UseMipmap(_iconPosition, 0, 0);
            GEngine->Draw2D(mip, color, Rect2DPixel(toInt(pt.x - w2) + 0.5, toInt(pt.y - h2) + 0.5, 2 * w2, 2 * h2));
        }
    }

    //	if (_showTargets || _showUnits || USER_CONFIG.easyMode)
    {
        DrawLabel(_infoMove, _colorInfoMove);
    }
#if _ENABLE_CHEATS
    if (_showUnits || _showTargets)
    {
        // draw labels
        // draw my path
        AIUnit* myPilot = me ? me->GetVehicle()->PilotUnit() : nullptr;
        if (myPilot)
        {
            int n = myPilot->GetPlanner().GetPlanSize();
            int m = myPilot->GetPlanner().FindBestIndex(me->Position());
            PackedColor color = PackedColor(Color(0, 1, 1));
            for (int i = 0; i < m; i++)
            {
                Point3 pos;
                myPilot->GetPlanner().GetPlanPosition(i, pos);
                DrawSign(nullptr, color, pos, 2, 2, 0);
            }
            for (int i = m; i < n; i++)
            {
                Point3 pos;
                myPilot->GetPlanner().GetPlanPosition(i, pos);
                DrawSign(nullptr, _colorPath, pos, 2, 2, 0);
            }
        }

        int n = sensorsMap.Size();
        for (int i = 0; i < n; i++)
        {
            Vehicle* veh = sensorsMap[i];
            if (!veh)
                continue;
            Detector* sensor = dyn_cast<Detector>(veh);
            PoseidonAssert(sensor);
            if (!sensor)
                continue;
            if (!sensor->IsCountdown())
                continue;
            GLOB_ENGINE->DrawTextF(Point2DFloat(_x, _y), 1.5 * _font->Height(), _font, _ftColor, "COUNTDOWN: %.0f",
                                   sensor->GetCountdown());
        }

        // draw camera positions of multiplayer players
        const AutoArray<PlayerIdentity>* identities = GetNetworkManager().GetIdentities();
        if (identities)
            for (int i = 0; i < identities->Size(); i++)
            {
                int dpnid = identities->Get(i).dpnid;
                Vector3 pos = GetNetworkManager().GetCameraPosition(dpnid);
                if (pos.SquareSize() > 0.01)
                {
                    DrawSign(nullptr, PackedColor(Color(1, 0.8, 0, 1)), pos, 2, 2, 0);
                }
            }
    }
#endif

    if (_activeMarker >= 0)
    {
        const float rectH2 = 0.5 * _sizeActiveMarker * _hScreen * (1.0 / 480);
        const float rectW2 = 0.5 * _sizeActiveMarker * _wScreen * (1.0 / 640);
        ArcadeMarkerInfo& mInfo = markersMap[_activeMarker];
        DrawCoord pt = WorldToScreen(mInfo.position);
        pt.x *= _wScreen;
        pt.y *= _hScreen;
        GEngine->DrawLine(Line2DPixel(pt.x - rectW2, pt.y - rectH2, pt.x + rectW2, pt.y - rectH2), _colorActiveMarker,
                          _colorActiveMarker, _clipRect);
        GEngine->DrawLine(Line2DPixel(pt.x + rectW2, pt.y - rectH2, pt.x + rectW2, pt.y + rectH2), _colorActiveMarker,
                          _colorActiveMarker, _clipRect);
        GEngine->DrawLine(Line2DPixel(pt.x + rectW2, pt.y + rectH2, pt.x - rectW2, pt.y + rectH2), _colorActiveMarker,
                          _colorActiveMarker, _clipRect);
        GEngine->DrawLine(Line2DPixel(pt.x - rectW2, pt.y + rectH2, pt.x - rectW2, pt.y - rectH2), _colorActiveMarker,
                          _colorActiveMarker, _clipRect);
        GEngine->DrawLine(Line2DPixel(_clipRect.x, pt.y, pt.x - rectW2, pt.y), _colorActiveMarker, _colorActiveMarker,
                          _clipRect);
        GEngine->DrawLine(Line2DPixel(pt.x + rectW2, pt.y, _clipRect.x + _clipRect.w, pt.y), _colorActiveMarker,
                          _colorActiveMarker, _clipRect);
        GEngine->DrawLine(Line2DPixel(pt.x, _clipRect.y, pt.x, pt.y - rectH2), _colorActiveMarker, _colorActiveMarker,
                          _clipRect);
        GEngine->DrawLine(Line2DPixel(pt.x, pt.y + rectH2, pt.x, _clipRect.y + _clipRect.h), _colorActiveMarker,
                          _colorActiveMarker, _clipRect);
    }

#if _ENABLE_CHEATS
    if (_showVariables)
    {
        float top = _y + 0.2;
        float left = _x + 0.02;
        const VarBankType& vars = GWorld->GetGameState()->GetVariables();
        if (vars.NItems() > 0)
        {
            // !!! avoid GetTable when NItems == 0
            for (int i = 0; i < vars.NTables(); i++)
            {
                for (int j = 0; j < vars.GetTable(i).Size(); j++)
                {
                    GameVariable& var = vars.GetTable(i)[j];
                    if (GWorld->GetGameState()->IsVisible(var))
                        continue;
                    GLOB_ENGINE->DrawTextF(Point2DFloat(left, top), _sizeLabel, _fontLabel,
                                           PackedColor(Color(0, 0, 0, 1)), "%s = %s", (const char*)var.GetName(),
                                           (const char*)var.GetValueText());
                    top += _sizeLabel;
                }
            }
        }
    }
#endif

    DrawLegend();
}

// simulation
void CStaticMapMain::Center()
{
    Point3 pt = _defaultCenter;
    if (GLOB_WORLD->FocusOn())
    {
        pt = GLOB_WORLD->FocusOn()->Position();
    }
    else if (GLOB_WORLD->CameraOn())
    {
        pt = GLOB_WORLD->CameraOn()->Position();
    }
    CStaticMap::Center(pt);
}

void CStaticMapMain::FindUnit(AICenter* center, Vector3Par pt, SignInfo& info, float& minDist)
{
    if (!center)
    {
        return;
    }

    for (int i = 0; i < center->NGroups(); i++)
    {
        AIGroup* grp = center->GetGroup(i);
        if (!grp)
        {
            continue;
        }
        for (int j = 0; j < MAX_UNITS_PER_GROUP; j++)
        {
            AIUnit* unit = grp->UnitWithID(j + 1);
            if (!unit)
            {
                continue;
            }
            float dist = (pt - unit->Position()).SquareSizeXZ();
            if (dist < minDist)
            {
                minDist = dist;
                info._type = signUnit;
                info._unit = unit;
            }
        }
    }
}

void CStaticMapMain::FindWaypoint(AICenter* myCenter, AIGroup* myGroup, Vector3Par pt, SignInfo& info, float& minDist)
{
#if _ENABLE_CHEATS
    if (_showUnits)
    {
        EntityAI* veh = dyn_cast<EntityAI>(GWorld->CameraOn());
        if (!veh)
            return;
        myGroup = veh->GetGroup();
        if (!myGroup)
            return;
        myCenter = myGroup->GetCenter();
    }
#endif

    int i = myGroup->ID() - 1;
    int m = myGroup->NWaypoints();

#if _ENABLE_CHEATS
    if (!_showUnits)
#endif
    {
        int nshow = 0;
        for (int j = 1; j < m; j++)
        {
            const ArcadeWaypointInfo& wInfo = myGroup->GetWaypoint(j);
            bool wpShow = wInfo.showWP == ShowAlways || wInfo.showWP == ShowEasy && USER_CONFIG.easyMode;
            if (wpShow)
            {
                nshow++;
            }
        }
        if (nshow == 0)
        {
            return;
        }
    }

    // waypoints
    for (int j = 0; j < m; j++)
    {
        const ArcadeWaypointInfo& wInfo = myGroup->GetWaypoint(j);
        bool wpShow = wInfo.showWP == ShowAlways || wInfo.showWP == ShowEasy && USER_CONFIG.easyMode;
        if (j > 0 &&
#if _ENABLE_CHEATS
            !_showUnits &&
#endif
            !wpShow)
        {
            continue;
        }
        float dist = (pt - wInfo.position).SquareSizeXZ();
        if (dist < minDist)
        {
            minDist = dist;
            info._type = signArcadeWaypoint;
            info._indexGroup = i;
            info._index = j;
        }
    }
}

SignInfo CStaticMapMain::FindSign(float x, float y)
{
    AIUnit* me = GetMyUnit();
    AIGroup* myGroup = me ? me->GetGroup() : nullptr;
    AICenter* myCenter = GetMyCenter();

    struct SignInfo info;
    info._type = signNone;
    info._unit = nullptr;
    info._id = nullptr;
    if (!myCenter)
    {
        return info;
    }

    Point3 pt = ScreenToWorld(DrawCoord(x, y));
    float sizeLand = LandGrid * LandRange;
    float dist, minDist = 0.02 * sizeLand * _scaleX;
    minDist *= minDist;

#if _ENABLE_CHEATS
    if (_showSensors)
    {
        for (int i = 0; i < sensorsMap.Size(); i++)
        {
            Vehicle* veh = sensorsMap[i];
            Detector* det = dyn_cast<Detector>(veh);
            if (!det)
                continue;

            dist = (pt - det->Position()).SquareSizeXZ();
            if (dist < minDist)
            {
                minDist = dist;
                info._type = signArcadeSensor;
                info._index = i;
            }
        }
    }

    if (_showUnits)
    {
        FindUnit(GWorld->GetWestCenter(), pt, info, minDist);
        FindUnit(GWorld->GetEastCenter(), pt, info, minDist);
        FindUnit(GWorld->GetGuerrilaCenter(), pt, info, minDist);
        FindUnit(GWorld->GetCivilianCenter(), pt, info, minDist);
        FindUnit(GWorld->GetLogicCenter(), pt, info, minDist);
    }
    else if (_showTargets)
    {
        // draw targets
        int n = myCenter->NTargets();
        for (int i = 0; i < n; i++)
        {
            const AITargetInfo& target = myCenter->GetTarget(i);
            if (target._vanished)
                continue;
            Object* objTgt = target._idExact;
            EntityAI* veh = dyn_cast<EntityAI>(objTgt);
            if (!veh)
                continue;
            const VehicleType* type = veh->GetType(target.FadingTypeAccuracy());
            //			TargetSide side = veh->GetTargetSide(target.FadingSideAccuracy());

            if (!type->IsKindOf(GLOB_WORLD->Preloaded(VTypeStrategic)))
            {
                if (!type->IsKindOf(GLOB_WORLD->Preloaded(VTypeAllVehicles)))
                    continue;
                float alpha = target.FadingPositionAccuracy();
                if (alpha < 0.1)
                    continue;
            }

            dist = (pt - target._realPos).SquareSizeXZ();
            if (dist < minDist)
            {
                if (target._type->IsKindOf(GLOB_WORLD->Preloaded(VTypeStatic)))
                {
                    minDist = dist;
                    info._type = signStatic;
                    info._id = target._idExact;
                }
                else
                {
                    minDist = dist;
                    info._type = signVehicle;
                    info._id = target._idExact;
                }
            }
        }
    }
    else
#endif
        if (USER_CONFIG.IsEnabled(DTMap))
    {
        if (myGroup)
        {
            int n = myGroup->GetTargetList().Size();
            for (int i = 0; i < n; i++)
            {
                const Target* target = myGroup->GetTargetList()[i];
                if (!target->IsKnownBy(me) || target->vanished || target->destroyed)
                {
                    continue;
                }

                // visibility
                float visible = target->FadingSpotability();
                if (visible <= 0.01)
                {
                    continue;
                }

                dist = (pt - target->AimingPosition()).SquareSizeXZ();
                if (dist < minDist)
                {
                    if (target->type->IsKindOf(GLOB_WORLD->Preloaded(VTypeStatic)))
                    {
                        minDist = dist;
                        info._type = signStatic;
                        info._id = target->idExact;
                    }
                    else
                    {
                        minDist = dist;
                        info._type = signVehicle;
                        info._id = target->idExact;
                    }
                }
            }
        }
    }

    // check waypoints
    if (myGroup)
    {
        FindWaypoint(myCenter, myGroup, pt, info, minDist);
    }

    // check markers
    int n = markersMap.Size();
    for (int i = 0; i < n; i++)
    {
        ArcadeMarkerInfo& mInfo = markersMap[i];
        dist = (pt - mInfo.position).SquareSizeXZ();
        if (dist < minDist)
        {
            minDist = dist;
            info._type = signArcadeMarker;
            info._index = i;
        }
    }

    return info;
}

void CStaticMapMain::IssueMove(float x, float y)
{
    AIUnit* me = GetMyUnit();
    AIGroup* myGroup = me ? me->GetGroup() : nullptr;
    if (!myGroup)
    {
        return;
    }

    PackedBoolArray list = Poseidon::ListSelectedUnits();
    if (me == myGroup->Leader() && !list.IsEmpty())
    {
        // command for units
        Command cmd;
        cmd._message = Command::Move;
        cmd._context = Command::CtxUI;
        cmd._destination = ScreenToWorld(DrawCoord(x, y));
        cmd._destination[1] = GLOB_LAND->RoadSurfaceY(cmd._destination[0], cmd._destination[2]);
        myGroup->SendCommand(cmd, list);

        int index = GMainMapInfo.commands.Add();
        GMainMapInfo.commands[index].grp = myGroup;
        GMainMapInfo.commands[index].id = cmd._id;
        GMainMapInfo.commands[index].state = CSSent;
        GMainMapInfo.commands[index].position = cmd._destination;
        Poseidon::ClearSelectedUnits();
    }
    else
    {
        Transport* veh = me->GetVehicleIn();
        if (veh && veh->CommanderUnit() == me && veh->PilotUnit() != me)
        {
            // command for vehicle
            Vector3 pos = ScreenToWorld(DrawCoord(x, y));
            pos[1] = GLOB_LAND->RoadSurfaceYAboveWater(pos[0], pos[2]);
            veh->SendMove(pos);
        }
    }
}

void CStaticMapMain::IssueWatch(float x, float y)
{
    AIUnit* me = GetMyUnit();
    AIGroup* myGroup = me ? me->GetGroup() : nullptr;
    if (!myGroup)
    {
        return;
    }

    PackedBoolArray list = Poseidon::ListSelectedUnits();
    if (me == myGroup->Leader() && !list.IsEmpty())
    {
        // command for units
        Vector3 pos;
        pos = ScreenToWorld(DrawCoord(x, y));
        pos[1] = GLOB_LAND->RoadSurfaceYAboveWater(pos[0], pos[2]);
        myGroup->SendState(new RadioMessageWatchPos(myGroup, list, pos));
        Poseidon::ClearSelectedUnits();
    }
}

void CStaticMapMain::IssueAttack(TargetType* target)
{
    AIUnit* me = GetMyUnit();
    AIGroup* myGroup = me ? me->GetGroup() : nullptr;
    if (myGroup && me == myGroup->Leader())
    {
        PackedBoolArray list = Poseidon::ListSelectedUnits();
        Command cmd;
        cmd._message = Command::AttackAndFire;
        cmd._context = Command::CtxUI;
        cmd._target = target;
        myGroup->SendCommand(cmd, list);
        Poseidon::ClearSelectedUnits();
    }
}

void CStaticMapMain::IssueGetIn(TargetType* target)
{
    AIUnit* me = GetMyUnit();
    AIGroup* myGroup = me ? me->GetGroup() : nullptr;
    if (myGroup && me == myGroup->Leader())
    {
        PackedBoolArray list = Poseidon::ListSelectedUnits();
        Command cmd;
        cmd._message = Command::GetIn;
        cmd._context = Command::CtxUI;
        cmd._target = target;
        myGroup->SendCommand(cmd, list);
        Poseidon::ClearSelectedUnits();
    }
}

bool CStaticMapMain::OnKeyDown(unsigned nChar, unsigned nRepCnt, unsigned nFlags)
{
    if (nChar == 0)
    {
        return false;
    }

    if (CStaticMap::OnKeyDown(nChar, nRepCnt, nFlags))
    {
        return true;
    }

    switch (nChar)
    {
        case SDLK_DELETE:
        {
            if (_infoMove._type == signArcadeMarker)
            {
                const char* userDefined = "_user_defined";
                RString name = markersMap[_infoMove._index].name;
                if (strnicmp(name, userDefined, strlen(userDefined)) == 0)
                {
                    GetNetworkManager().MarkerDelete(name);
                    markersMap.Delete(_infoMove._index);
                    _infoClick._type = signNone;
                    _infoClickCandidate._type = signNone;
                    _infoMove._type = signNone;
                    _dragging = false;
                    _selecting = false;
                }
            }
            return true;
        }
    }
    return false;
}

void CStaticMapMain::ProcessCheats()
{
#if _ENABLE_CHEATS
    auto& input = InputSubsystem::Instance();
    if (input.GetCheat1ToDo(SDL_SCANCODE_A))
    {
        _showUnits = !_showUnits;
    }
    if (input.GetCheat2ToDo(SDL_SCANCODE_A))
    {
        _showSensors = !_showSensors;
    }
    if (input.GetCheat1ToDo(SDL_SCANCODE_D))
    {
        _showTargets = !_showTargets;
    }
    if (input.GetCheat2ToDo(SDL_SCANCODE_V))
    {
        _showVariables = !_showVariables;
    }
#endif
    CStaticMap::ProcessCheats();
}

void CStaticMapMain::OnLButtonDown(float x, float y)
{
    _teamClickUsed = false;
    // the squad panel's buttons
    if (SquadPanelClick(x, y))
    {
        _teamClickUsed = true;
        return;
    }
    _infoClick = FindSign(x, y);
    switch (_infoClick._type)
    {
        case signArcadeWaypoint:
        {
            AICenter* center = GetMyCenter();
            if (!center)
            {
                break;
            }
            if (_infoClick._indexGroup < 0)
            {
                break;
            }
            PoseidonAssert(_infoClick._indexGroup < center->NGroups());
            AIGroup* group = center->GetGroup(_infoClick._indexGroup);
            if (!group)
            {
                break;
            }
            const ArcadeWaypointInfo& wInfo = group->GetWaypoint(_infoClick._index);
            bool wpShow = wInfo.showWP == ShowAlways || wInfo.showWP == ShowEasy && USER_CONFIG.easyMode;
            if (
#if _ENABLE_CHEATS
                !_showUnits &&
#endif
                !wpShow)
            {
                break;
            }

            _dragging = true;
            _lastPos = ScreenToWorld(DrawCoord(x, y));
        }
            return; // avoid IssueMove
    }

    //	IssueMove(x, y);

    // a fire team selected: the click is a waypoint of its route (no IssueMove)
    _teamClickUsed = TeamMapClick(x, y);
}

extern RString GMapOnSingleClick;

void CStaticMapMain::OnLButtonClick(float x, float y)
{
    if (_teamClickUsed)
    {
        _teamClickUsed = false;
        return;
    }
    if (!_dragging)
    {
        // Click-to-teleport cheat — if active, snap the player's
        // vehicle (the soldier when on foot, the transport when
        // crewed) to the clicked world point and swallow the click so
        // the normal move/watch handler doesn't also fire.  Same
        // entity-resolution rule the setPos SQF operator uses for
        // soldiers in vehicles.
        if (DebugCheats::Cmd_MapTeleport::IsActive() && GWorld)
        {
            Person* player = GWorld->GetRealPlayer();
            if (player && player->Brain())
            {
                EntityAI* veh = player->Brain()->GetVehicle();
                if (veh)
                {
                    Vector3 pos = ScreenToWorld(DrawCoord(x, y));
                    if (GLandscape)
                        pos[1] = GLandscape->SurfaceYAboveWater(pos[0], pos[2]) + 0.5f;
                    Matrix4 trans = veh->Transform();
                    trans.SetPosition(pos);
                    veh->Move(trans);
                    return;
                }
            }
        }

        bool alt = InputSubsystem::Instance().IsKeyDown(SDL_SCANCODE_LALT);
        bool shift = InputSubsystem::Instance().IsKeyDown(SDL_SCANCODE_LSHIFT);
        bool issueMove = true;
        if (GMapOnSingleClick.GetLength() > 0)
        {
            Vector3 pos = ScreenToWorld(DrawCoord(x, y));
            GameState* state = GWorld->GetGameState();
            GameValue value = state->CreateGameValue(GameArray);
            GameArrayType& array = value;
            AIUnit* me = GetMyUnit();
            AIGroup* myGroup = me ? me->GetGroup() : nullptr;
            if (myGroup && me == myGroup->Leader())
            {
                for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
                {
                    AIUnit* unit = Poseidon::GetSelectedUnit(i);
                    if (unit)
                    {
                        array.Add(GameValueExt(unit->GetPerson()));
                    }
                }
            }

            GameValue posValue = state->CreateGameValue(GameArray);
            GameArrayType& posArray = posValue;
            posArray.Realloc(3);
            posArray.Add(pos[0]);
            posArray.Add(pos[2]);
            posArray.Add(pos[1] - GLandscape->SurfaceYAboveWater(pos[0], pos[2]));

            GameVarSpace vars;
            state->BeginContext(&vars);
            state->VarSetLocal("_units", value, true);
            state->VarSetLocal("_pos", posArray, true);
            state->VarSetLocal("_alt", alt, true);
            state->VarSetLocal("_shift", shift, true);
            issueMove = !state->EvaluateMultipleBool(GMapOnSingleClick);
            state->EndContext();
        }

        if (issueMove)
        {
            if (alt)
            {
                IssueWatch(x, y);
            }
            else
            {
                IssueMove(x, y);
            }
        }
    }
}

void CStaticMapMain::OnLButtonDblClick(float x, float y)
{
    _parent->CreateChild(new DisplayInsertMarker(_parent, x, y, _x, _y, _w, _h, _parent->SimulationEnabled()));
}

void CStaticMapMain::OnLButtonUp(float x, float y)
{
    _teamDrag = false;
    if (_dragging)
    {
        _dragging = false;

        PoseidonAssert(_infoClick._type == signArcadeWaypoint);
        AICenter* center = GetMyCenter();
        if (!center)
        {
            return;
        }
        if (_infoClick._indexGroup < 0)
        {
            return;
        }
        PoseidonAssert(_infoClick._indexGroup < center->NGroups());
        AIGroup* group = center->GetGroup(_infoClick._indexGroup);
        if (!group)
        {
            return;
        }
        if (!group->GetCurrent())
        {
            return;
        }

        int& index = group->GetCurrent()->_fsm->Var(0);
        if (index == _infoClick._index)
        {
            AIGroupContext ctx(group);
            ctx._fsm = group->GetCurrent()->_fsm;
            ctx._task = const_cast<Mission*>(group->GetMission());
            ctx._fsm->SetState(1, &ctx);
        }
    }
}

void CStaticMapMain::OnMouseHold(float x, float y, bool active)
{
    if (_teamDrag)
    {
        // dragging away from the new waypoint: the team faces that way there
        DrawCoord start = WorldToScreen(_teamDragStart);
        if (fabs(x - start.x) + fabs(y - start.y) > 0.01f)
        {
            Squad::SetRouteFacing(Team(_teamDragTeam), _teamDragIndex, ScreenToWorld(DrawCoord(x, y)) - _teamDragStart);
        }
    }
    if (_dragging)
    {
        PoseidonAssert(_infoClick._type == signArcadeWaypoint);
        AICenter* center = GetMyCenter();
        if (!center)
        {
            return;
        }
        if (_infoClick._indexGroup < 0)
        {
            return;
        }
        PoseidonAssert(_infoClick._indexGroup < center->NGroups());
        AIGroup* group = center->GetGroup(_infoClick._indexGroup);
        if (!group)
        {
            return;
        }
        ArcadeWaypointInfo& wInfo = group->GetWaypoint(_infoClick._index);

        Vector3 curPos = ScreenToWorld(DrawCoord(x, y));
        Vector3 offset = curPos - _lastPos;

        Vector3 pos = wInfo.position + offset;
        pos[1] = GLOB_LAND->RoadSurfaceYAboveWater(pos[0], pos[2]);
        wInfo.position = pos;

        _lastPos = curPos;
    }

    CStaticMap::OnMouseHold(x, y);
}
