#include <Poseidon/UI/MedevacForm.hpp>

#include <Poseidon/World/Entities/Infantry/Casualty.hpp>

// (Logging.hpp's DebugLog macro would collide with ImGui::DebugLog)
#ifdef DebugLog
#undef DebugLog
#endif
#include <imgui.h>
#include <Poseidon/UI/GreenTheme.hpp>

#include <algorithm>
#include <cstring>

namespace Poseidon::MedevacForm
{
const char* VehicleName(int vehicle)
{
    static const char* const names[] = {"UH-60 Black Hawk", "M113 ambulance", "HMMWV"};
    return names[std::clamp(vehicle, 0, int(VehicleCount) - 1)];
}

namespace
{
// A line of the request: its number and name, what follows beside it.
void Line(const char* number, const char* name, float x)
{
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImColor(GreenTheme::Dim), "%s", number);
    ImGui::SameLine(x * 0.1f);
    ImGui::TextUnformatted(name);
    ImGui::SameLine(x);
}

void Choice(const char* label, int& value, int is)
{
    ImGui::RadioButton(label, &value, is);
}
} // namespace

Answer Draw(Form& form)
{
    Answer answer = Answer::None;
    const ImGuiIO& io = ImGui::GetIO();
    const float scale = std::clamp(io.DisplaySize.y / 1080.0f, 0.75f, 2.0f);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x / 2, io.DisplaySize.y / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(io.DisplaySize.x - 40, 860 * scale), 0), ImGuiCond_Always);
    GreenTheme::Push();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, GreenTheme::Panel);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1); // (the choices not made show too)
    ImGui::Begin("##medevac", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::SetWindowFontScale(1.3f * scale);
    ImGui::TextColored(ImColor(GreenTheme::Accent), "MEDEVAC REQUEST");
    ImGui::SetWindowFontScale(scale);
    ImGui::Separator();
    const float x = 260 * scale;

    Line("1", "Pickup grid", x);
    ImGui::SetNextItemWidth(130 * scale);
    if (ImGui::InputTextWithHint("##grid", "8 figures", form.grid, 9, ImGuiInputTextFlags_CharsDecimal))
    {
        answer = Answer::Moved;
    }
    Line("2", "Frequency, callsign", x);
    ImGui::Text("41.50 MHz, %s", form.callsign.c_str());

    Line("3", "Patients", x);
    int count[4] = {};
    for (const Patient& p : form.patients)
    {
        count[std::clamp(p.precedence, 0, 3)]++;
    }
    std::string summary;
    for (int k = 0; k < 4; k++)
    {
        if (count[k])
        {
            summary += (summary.empty() ? "" : ", ") + std::to_string(count[k]) + " " +
                       Casualty::PrecedenceText(Casualty::Precedence(k));
        }
    }
    ImGui::TextUnformatted(summary.empty() ? "nobody at that grid" : summary.c_str());
    for (const Patient& p : form.patients)
    {
        ImGui::SetCursorPosX(x);
        ImGui::TextColored(ImColor(GreenTheme::Dim), "%s: %s, %s, %d m from the grid", p.name.c_str(),
                           Casualty::PrecedenceText(Casualty::Precedence(std::clamp(p.precedence, 0, 3))),
                           p.stable ? "stable" : "getting worse", p.away);
    }
    Line("4", "Special equipment", x);
    ImGui::TextUnformatted("None");
    Line("5", "Litter or walking", x);
    ImGui::Text("%d litter", int(form.patients.size()));

    Line("6", "Security at pickup", x);
    Choice("No enemy", form.security, NoEnemy);
    ImGui::SameLine();
    Choice("Possible enemy", form.security, PossibleEnemy);
    ImGui::SameLine();
    Choice("Enemy in area", form.security, EnemyInArea);

    Line("7", "Marking", x);
    Choice("Green smoke", form.marking, Smoke);
    ImGui::SameLine();
    Choice("IR strobe", form.marking, Strobe);
    ImGui::SameLine();
    Choice("None", form.marking, NoMarking);

    Line("8", "Nationality", x);
    ImGui::TextUnformatted("US military");
    Line("9", "Contamination", x);
    ImGui::TextUnformatted("None");
    ImGui::Separator();

    for (int v = 0; v < VehicleCount; v++)
    {
        if (v == 0)
        {
            Line("", "Vehicle", x);
        }
        else
        {
            ImGui::SetCursorPosX(x);
        }
        ImGui::BeginDisabled(!form.cannot[v].empty());
        Choice(VehicleName(v), form.vehicle, v);
        ImGui::EndDisabled();
        if (!form.cannot[v].empty())
        {
            ImGui::SameLine();
            ImGui::TextColored(ImColor(GreenTheme::Dim), "(%s)", form.cannot[v].c_str());
        }
    }
    if (!form.error.empty())
    {
        ImGui::TextColored(ImVec4(0.9f, 0.3f, 0.25f, 1), "%s", form.error.c_str());
    }
    ImGui::Separator();
    const bool can = !form.patients.empty() && form.cannot[form.vehicle].empty();
    ImGui::BeginDisabled(!can);
    if (ImGui::Button("Send", ImVec2(140 * scale, 0)))
    {
        answer = Answer::Send;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(140 * scale, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        answer = Answer::Cancel;
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    GreenTheme::Pop();
    return answer;
}
} // namespace Poseidon::MedevacForm
