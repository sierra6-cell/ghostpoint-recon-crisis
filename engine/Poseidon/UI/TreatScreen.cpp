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
#include <Poseidon/UI/SoldierPicture.hpp>
#include <Poseidon/Graphics/Textures/Image.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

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

// His picture (UI/SoldierPicture.hpp), made when the screen opens, and its
// texture: painted again when his wounds or what was done for them change.
SoldierPicture::Picture s_picture;
std::vector<SoldierPicture::Point> s_marks; // his wounds on it
unsigned int s_texture = 0;
uint32_t s_painted = 0;
WeaponSelect::TextureMaker s_makeTexture = nullptr;
WeaponSelect::TextureFreer s_freeTexture = nullptr;

void FreeTexture()
{
    if (s_texture && s_freeTexture)
    {
        s_freeTexture(s_texture);
    }
    s_texture = 0;
}

void MakePicture(Man* man)
{
    FreeTexture();
    SoldierPicture::Mesh mesh;
    if (!man || !man->BodyMesh(mesh))
    {
        mesh = SoldierPicture::PlainFigure();
    }
    s_picture = SoldierPicture::Render(mesh, std::clamp(int(ImGui::GetIO().DisplaySize.y * 0.85f), 600, 1600));
}

void PaintPicture(const State& state, bool dead)
{
    const uint32_t key = SoldierPicture::PaintKey(state, dead);
    if ((s_texture && key == s_painted) || !s_picture.Valid() || !s_makeTexture)
    {
        return;
    }
    FreeTexture();
    s_painted = key;
    s_marks.clear();
    for (size_t i = 0; i < state.injuries.size(); i++)
    {
        s_marks.push_back(SoldierPicture::WoundPoint(s_picture, state, i));
    }
    s_texture = s_makeTexture(SoldierPicture::Paint(s_picture, state, dead).data(), s_picture.width, s_picture.height);
}

// What is at his own wound nearest the click, within `reach`; -1: nothing.
int WoundAt(SoldierPicture::Point at, float reach)
{
    int nearest = -1;
    for (size_t i = 0; i < s_marks.size(); i++)
    {
        const float d = SoldierPicture::Away(s_marks[i], at);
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
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(6, 20, 8, 242)); // (the fight still shows behind it)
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
    PaintPicture(state, dead);
    const float fit = std::min(room.x / std::max(1, s_picture.width), room.y / std::max(1, s_picture.height));
    const ImVec2 corner(at.x + (room.x - s_picture.width * fit) / 2, at.y + (room.y - s_picture.height * fit) / 2);
    if (s_texture)
    {
        ImDrawList* list = ImGui::GetWindowDrawList();
        list->AddImage(static_cast<ImTextureID>(s_texture), corner, ImVec2(corner.x + s_picture.width * fit, corner.y + s_picture.height * fit));
        for (size_t i = 0; i < s_marks.size() && i < state.injuries.size(); i++)
        {
            if (state.injuries[i].found)
            {
                const bool on = int(i) == s_wound;
                list->AddCircle(ImVec2(corner.x + (s_picture.headX + s_marks[i].y * s_picture.length) * fit,
                                       corner.y + (s_picture.midY - s_marks[i].x * s_picture.length) * fit),
                                0.045f * s_picture.length * fit, on ? GreenTheme::Accent : GreenTheme::Ink, 32, (on ? 3.0f : 1.5f) * scale);
            }
        }
    }
    ImGui::InvisibleButton("##place", ImVec2(std::max(1.0f, room.x), std::max(1.0f, room.y)));
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !s_working && !dead)
    {
        const SoldierPicture::Point click{(s_picture.midY - (io.MousePos.y - corner.y) / fit) / s_picture.length,
                                          ((io.MousePos.x - corner.x) / fit - s_picture.headX) / s_picture.length};
        const int wound = WoundAt(click, 0.075f);
        Place place;
        const bool body = SoldierPicture::PlaceAt(s_picture, click, place);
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
        ImGui::TextColored(ImColor(GreenTheme::Dim), "Click a wound to see what it is.");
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

// (automated tests: GP_TEST_TREAT=<folder> saves there the picture of every
// kind of soldier in the mission, unhurt and with each treatment on him, 20 s
// in; then a man of the player's squad beside him is hit, and the screen opens
// on him)
void Test(const char* folder)
{
    static float from = -1;
    static bool saved = false, hit = false, opened = false;
    Man* me = GWorld ? dynamic_cast<Man*>(GWorld->PlayerOn()) : nullptr;
    if (!me || !me->Brain() || !me->Brain()->GetGroup() || me->Brain()->GetVehicleIn() || opened)
    {
        return;
    }
    from = from < 0 || from > Now() ? Now() : from;
    if (Now() < from + 20)
    {
        return;
    }
    AIGroup* group = me->Brain()->GetGroup();
    if (!saved)
    {
        saved = true;
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        State hurt;
        const auto wound = [&](Region region, Side side, Kind kind, float minutes, int dressings, bool tourniquet, bool splinted)
        {
            Injury i;
            i.place = {region, side};
            i.kind = kind;
            i.minutes = minutes;
            i.dressings = dressings;
            i.tourniquet = tourniquet;
            i.splinted = splinted;
            hurt.injuries.push_back(i);
        };
        wound(Region::Forearm, Side::Left, Kind::Artery, 4, 0, false, false);
        wound(Region::UpperArm, Side::Right, Kind::Flesh, 30, 1, false, false);
        wound(Region::Chest, Side::Right, Kind::Lung, 10, 1, false, false);
        wound(Region::Abdomen, Side::Middle, Kind::Internal, 12, 0, false, false);
        wound(Region::Thigh, Side::Left, Kind::Artery, 4, 0, true, false);
        wound(Region::Calf, Side::Right, Kind::Bone, 40, 1, false, true);
        wound(Region::Face, Side::Middle, Kind::Airway, 12, 0, false, false);
        std::set<std::string> done;
        for (int i = 0; i < GWorld->NVehicles() && done.size() < 40; i++)
        {
            Man* man = dynamic_cast<Man*>(GWorld->GetVehicle(i));
            if (!man || !done.insert(static_cast<const char*>(man->Type()->GetName())).second)
            {
                continue;
            }
            SoldierPicture::Mesh mesh;
            const bool whole = man->BodyMesh(mesh);
            const SoldierPicture::Picture picture = SoldierPicture::Render(whole ? mesh : SoldierPicture::PlainFigure(), 900);
            const std::string name = std::string(folder) + "/" + static_cast<const char*>(man->Type()->GetName());
            for (const bool wounded : {false, true})
            {
                Image::FromRGBA(picture.width, picture.height, SoldierPicture::Paint(picture, wounded ? hurt : State(), false))
                    .Save(name + (wounded ? "_hurt.png" : ".png"));
            }
            LOG_INFO(UI, "Treat test: {} {}, {}x{}", name, whole ? "drawn from his model" : "has no body: plain", picture.width, picture.height);
        }
    }
    for (int i = 1; i <= MAX_UNITS_PER_GROUP; i++)
    {
        AIUnit* unit = group->UnitWithID(i);
        Man* man = unit ? dynamic_cast<Man*>(unit->GetPerson()) : nullptr;
        if (!man || man == me || unit->GetVehicleIn())
        {
            continue;
        }
        if (!hit)
        {
            hit = true;
            man->SetPosition(me->Position() + me->Direction() * 1.5f);
            for (int shot = 0; shot < 5 && !man->IsCasualty() && !man->IsDammageDestroyed(); shot++)
            {
                man->DoDammage(nullptr, Vector3(0.05f, 0.9f, 0), 12, 0.3f, "BulletSingleE");
            }
            LOG_INFO(UI, "Treat test: {} hit, {}", static_cast<const char*>(man->Type()->GetName()),
                     man->IsCasualty() ? "down" : man->IsDammageDestroyed() ? "dead" : "still up");
            return;
        }
        if (man->IsCasualty() && Now() > from + 25)
        {
            opened = true;
            LOG_INFO(UI, "Treat test: screen {}", Open(me, man) ? "open" : "refused");
            return;
        }
    }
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
    MakePicture(casualty);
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
    s_picture = {};
    s_marks.clear();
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

void SetTextureFunctions(WeaponSelect::TextureMaker make, WeaponSelect::TextureFreer free)
{
    s_makeTexture = make;
    s_freeTexture = free;
}

void Draw()
{
    static const char* const test = std::getenv("GP_TEST_TREAT");
    if (test && !s_open)
    {
        Test(test);
    }
    if (!s_open)
    {
        FreeTexture(); // (not as it closes: the frame then under way still shows it)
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
