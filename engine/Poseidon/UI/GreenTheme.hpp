#pragma once

// The campaign and gear screens' look, in the green of Delta Force's menus:
// near-black green panels, bright green text, lines and pictures. (Include
// imgui.h before this.)

#include <utility>

namespace Poseidon::GreenTheme
{
// text and lines
inline constexpr ImU32 Accent = IM_COL32(170, 255, 140, 255); // titles, the selection
inline constexpr ImU32 Ink = IM_COL32(110, 215, 100, 255);    // ordinary text, pictures
inline constexpr ImU32 Dim = IM_COL32(70, 145, 70, 255);      // notes, row names
inline constexpr ImU32 Line = IM_COL32(45, 115, 50, 255);     // borders, separators
// panels and buttons
inline constexpr ImU32 Screen = IM_COL32(2, 10, 4, 255);   // a screen's background
inline constexpr ImU32 Panel = IM_COL32(6, 20, 8, 250);    // a pop-up's
inline constexpr ImU32 Tile = IM_COL32(8, 24, 10, 255);    // a tile, a list row
inline constexpr ImU32 Hover = IM_COL32(18, 48, 22, 255);  // ... under the mouse
inline constexpr ImU32 Picked = IM_COL32(26, 74, 30, 255); // ... selected
inline constexpr ImU32 Button = IM_COL32(14, 40, 16, 255);
inline constexpr ImU32 ButtonHover = IM_COL32(26, 72, 30, 255);
inline constexpr ImU32 ButtonOn = IM_COL32(40, 120, 44, 255); // a choice that is on, the main button
inline constexpr ImU32 ButtonOnHover = IM_COL32(60, 160, 64, 255);

constexpr int PushedColours = 28;

// ImGui's own widgets (buttons, headers, frames, separators...) in the
// theme's colours, till Pop.
inline void Push()
{
    const std::pair<ImGuiCol, ImU32> colours[PushedColours] = {
        {ImGuiCol_Text, Ink},
        {ImGuiCol_TextDisabled, Dim},
        {ImGuiCol_WindowBg, Screen},
        {ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0)},
        {ImGuiCol_PopupBg, Panel},
        {ImGuiCol_Border, Line},
        {ImGuiCol_FrameBg, Tile},
        {ImGuiCol_FrameBgHovered, Hover},
        {ImGuiCol_FrameBgActive, Picked},
        {ImGuiCol_Button, Button},
        {ImGuiCol_ButtonHovered, ButtonHover},
        {ImGuiCol_ButtonActive, ButtonOn},
        {ImGuiCol_Header, Picked},
        {ImGuiCol_HeaderHovered, Hover},
        {ImGuiCol_HeaderActive, ButtonOn},
        {ImGuiCol_Separator, Line},
        {ImGuiCol_CheckMark, Accent},
        {ImGuiCol_CheckboxSelectedBg, Picked},
        {ImGuiCol_SliderGrab, ButtonOn},
        {ImGuiCol_SliderGrabActive, ButtonOnHover},
        {ImGuiCol_ScrollbarBg, Screen},
        {ImGuiCol_ScrollbarGrab, Line},
        {ImGuiCol_Tab, Button},
        {ImGuiCol_TabHovered, ButtonHover},
        {ImGuiCol_TabSelected, ButtonOn},
        {ImGuiCol_TabSelectedOverline, Accent},
        {ImGuiCol_NavCursor, Accent},
        {ImGuiCol_ModalWindowDimBg, IM_COL32(0, 8, 2, 170)},
    };
    for (const auto& [col, colour] : colours)
    {
        ImGui::PushStyleColor(col, colour);
    }
}

inline void Pop()
{
    ImGui::PopStyleColor(PushedColours);
}
} // namespace Poseidon::GreenTheme
