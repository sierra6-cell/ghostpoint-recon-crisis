#include <Poseidon/UI/TreatScreen.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/AI/FirstAid.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/Game/Commands/GameStateExt.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>
#include <Poseidon/World/World.hpp>

// (Logging.hpp's DebugLog macro would collide with ImGui::DebugLog)
#ifdef DebugLog
#undef DebugLog
#endif
#include <imgui.h>
#include <Poseidon/UI/GreenTheme.hpp>
#include <Poseidon/UI/TreatDiagram.hpp>

#include <algorithm>
#include <string>

namespace Poseidon::TreatScreen
{
namespace
{
using namespace Casualty;

constexpr float Reach = 4.5f; // m: farther from him the screen closes

OLink<Man> s_helper, s_man;
bool s_open = false, s_grab = false;
int s_tool = -1;  // the one picked up
int s_wound = -1; // the one shown
std::string s_said;
// a tool in use
bool s_working = false;
Tool s_using = Tool::Dressing;
Place s_place;
float s_from = 0, s_until = 0;

float Now()
{
    return Glob.time.toFloat();
}

void Play(Man* man, const char* move)
{
    if (GameState* state = GWorld ? GWorld->GetGameState() : nullptr)
    {
        state->VarSet("gpaidman", GameValueExt(static_cast<Object*>(man)));
        state->Execute((std::string("gpaidman playMove \"") + move + "\"").c_str());
    }
}

void Begin(bool medic, State& state, Tool tool, Place place)
{
    State trial = state;
    s_using = tool;
    s_place = place;
    s_working = true;
    s_from = Now();
    s_until = s_from + Use(trial, tool, place).seconds * (medic ? 0.7f : 1.0f);
    s_said = std::string(ToolName(tool)) + "...";
}

// What is at his own wound nearest the click, within `reach`; -1: nothing.
int WoundAt(const State& state, float x, float y, float reach)
{
    int nearest = -1;
    for (size_t i = 0; i < state.injuries.size(); i++)
    {
        const TreatDiagram::Point p = TreatDiagram::WoundPoint(state, i);
        const float d = TreatDiagram::Away(p, {x, y});
        if (d < reach)
        {
            reach = d;
            nearest = int(i);
        }
    }
    return nearest;
}

// The screen itself; true: he leaves him.
bool DrawPanel(const std::string& name, State& state, const Kit& his, const Kit& mine, bool medic, bool dead)
{
    const ImGuiIO& io = ImGui::GetIO();
    const float scale = std::clamp(io.DisplaySize.y / 1080.0f, 0.75f, 2.0f);
    const ImVec2 size(std::min(io.DisplaySize.x - 40, 1180 * scale), std::min(io.DisplaySize.y - 40, 620 * scale));
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x / 2, io.DisplaySize.y / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    GreenTheme::Push();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(6, 20, 8, 225)); // (the fight still shows behind it)
    ImGui::Begin("##treat", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::SetWindowFontScale(scale);

    // who, and his condition
    ImGui::TextColored(ImColor(GreenTheme::Accent), "%s", name.empty() ? "Casualty" : name.c_str());
    ImGui::SameLine();
    ImGui::TextColored(ImColor(GreenTheme::Dim), dead ? "died of his wounds" : IsStable(state) ? "stable" : "not stable: getting worse");
    const float condition = dead ? 0.0f : state.condition / 100;
    const ImU32 bar = condition > 0.6f ? GreenTheme::ButtonOn : condition > 0.3f ? IM_COL32(190, 150, 30, 255) : IM_COL32(190, 45, 35, 255);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Condition");
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, bar);
    ImGui::ProgressBar(condition, ImVec2(-1, 0), std::to_string(int(condition * 100 + 0.5f)).c_str());
    ImGui::PopStyleColor();
    ImGui::Separator();

    // the tools at hand: his own are used first
    const float foot = ImGui::GetFrameHeightWithSpacing() * 4.2f;
    const float toolsWide = 250 * scale;
    ImGui::BeginChild("##tools", ImVec2(toolsWide, -foot));
    ImGui::BeginDisabled(s_working || dead);
    for (int t = 0; t < int(Tool::Count); t++)
    {
        const Tool tool = Tool(t);
        const int count = NeedsKit(tool) ? Left(his, tool) + Left(mine, tool) : -1;
        if (count == 0 && !(t < SoldierTools))
        {
            continue; // (the medic's, and none here)
        }
        if (tool == Tool::Occlusive)
        {
            ImGui::Separator();
        }
        ImGui::BeginDisabled(count == 0);
        const std::string label = std::string(ToolName(tool)) + (count >= 0 ? "  x" + std::to_string(count) : "");
        const bool picked = s_tool == t;
        ImGui::PushStyleColor(ImGuiCol_Button, picked ? GreenTheme::ButtonOn : GreenTheme::Button);
        if (ImGui::Button((label + "##" + std::to_string(t)).c_str(), ImVec2(-1, 0)))
        {
            if (IsGeneral(tool))
            {
                s_tool = t;
                Begin(medic, state, tool, {});
            }
            else
            {
                s_tool = picked ? -1 : t;
                s_said = picked ? "" : std::string(ToolName(tool)) + ": click where it goes.";
            }
        }
        ImGui::PopStyleColor();
        ImGui::EndDisabled();
    }
    ImGui::EndDisabled();
    ImGui::EndChild();
    ImGui::SameLine();

    // the body, his head to the left
    ImGui::BeginChild("##body", ImVec2(0, -foot));
    const ImVec2 at = ImGui::GetCursorScreenPos(), room = ImGui::GetContentRegionAvail();
    TreatDiagram::View view = TreatDiagram::Fit(at, room);
    TreatDiagram::Draw(ImGui::GetWindowDrawList(), view, state, s_wound, float(ImGui::GetTime()), dead);
    ImGui::InvisibleButton("##place", ImVec2(std::max(1.0f, room.x), std::max(1.0f, room.y)));
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !s_working && !dead)
    {
        const TreatDiagram::Point click = TreatDiagram::FromScreen(view, io.MousePos);
        const int wound = WoundAt(state, click.x, click.y, 0.075f);
        Place place;
        const bool body = TreatDiagram::PlaceAt(click, place);
        if (wound >= 0)
        {
            state.injuries[wound].found = true;
            s_wound = wound;
            place = state.injuries[wound].place;
        }
        if (s_tool >= 0 && (wound >= 0 || body))
        {
            Begin(medic, state, Tool(s_tool), place);
        }
        else if (wound < 0)
        {
            s_wound = -1;
            s_said = body ? "Nothing at the " + PlaceName(place) + "." : "";
        }
        else
        {
            s_said.clear();
        }
    }
    ImGui::EndChild();
    ImGui::Separator();

    // the wound, in words: what did it, where, what it does to him now
    if (s_wound >= 0 && s_wound < int(state.injuries.size()))
    {
        const Injury& injury = state.injuries[s_wound];
        ImGui::TextColored(ImColor(GreenTheme::Accent), "%s", CauseText(injury).c_str());
        ImGui::SameLine();
        ImGui::TextColored(ImColor(GreenTheme::Ink), " %s", PlaceText(injury).c_str());
        ImGui::TextColored(ImColor(GreenTheme::Ink), "%s", EffectsText(state, injury).c_str());
    }
    else
    {
        ImGui::TextColored(ImColor(GreenTheme::Dim), "No wound looked at yet.");
        ImGui::TextUnformatted("");
    }
    if (s_working)
    {
        const float part = (Now() - s_from) / std::max(0.1f, s_until - s_from);
        ImGui::ProgressBar(std::clamp(part, 0.0f, 1.0f), ImVec2(size.x - 220 * scale, 0), s_said.c_str());
    }
    else
    {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImColor(GreenTheme::Accent), "%s", dead ? "He is dead." : s_said.c_str());
    }
    ImGui::SameLine(size.x - 190 * scale);
    const bool leave = ImGui::Button("Leave him", ImVec2(-1, 0));
    ImGui::End();
    ImGui::PopStyleColor();
    GreenTheme::Pop();
    return leave;
}
} // namespace

bool IsOpen()
{
    return s_open;
}

bool Open(Man* helper, Man* casualty)
{
    if (s_open || !helper || !casualty || !casualty->IsCasualty())
    {
        return false;
    }
    s_open = true;
    s_helper = helper;
    s_man = casualty;
    s_tool = s_wound = -1;
    s_working = false;
    s_said = "Look him over: click where he may be hit.";
    s_grab = GEngine && GEngine->IsMouseGrabbed();
    if (GEngine)
    {
        GEngine->SetMouseGrab(false);
    }
    FirstAid::PlayerTreats(casualty, true);
    Play(helper, "CombatToMedic");
    return true;
}

void Close()
{
    if (!s_open)
    {
        return;
    }
    s_open = false;
    s_working = false;
    FirstAid::PlayerTreats(nullptr, false);
    if (GEngine)
    {
        GEngine->SetMouseGrab(s_grab);
    }
    Man* helper = s_helper;
    if (helper && helper->Brain() && helper->Brain()->GetLifeState() == AIUnit::LSAlive)
    {
        Play(helper, "MedicToCombat");
    }
    s_helper = nullptr;
    s_man = nullptr;
}

void Draw()
{
    if (!s_open)
    {
        return;
    }
    Man* me = s_helper;
    Man* man = s_man;
    if (!me || !man || !GWorld || GWorld->PlayerOn() != me || !me->Brain() ||
        me->Brain()->GetLifeState() != AIUnit::LSAlive || me->Position().Distance2(man->Position()) > Square(Reach) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        Close(); // (hit himself, the mission over, or moved off)
        return;
    }
    const bool dead = !man->IsCasualty();
    State& state = man->GetCasualty();
    Kit& his = man->GetAidKit();
    Kit& mine = me->GetAidKit();
    if (s_working && (dead || Now() >= s_until))
    {
        s_working = false;
        if (!dead)
        {
            const Result done = Use(state, s_using, s_place);
            if (done.helped || s_using == Tool::Morphine)
            {
                Spend(his, mine, s_using);
            }
            s_said = done.text;
            if (!Has(his, mine, s_using) || IsGeneral(s_using))
            {
                s_tool = -1;
            }
        }
    }

    if (DrawPanel(static_cast<const char*>(man->GetInfo()._name), state, his, mine, me->IsMedic(), dead))
    {
        Close();
    }
}
} // namespace Poseidon::TreatScreen
