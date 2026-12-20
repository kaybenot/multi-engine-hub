// The look of the editor's default theme ("Multi": dark greys, a blue accent, square everywhere), so the hub and
// the editor feel like one product. Colors copied from multiTheme() in the engine's editor/src/EditorUi.cpp.
#include "Theme.h"

#include <cstring>
#include <imgui.h>

namespace hub {
namespace {
struct NamedColor {
    const char* name;  // ImGui::GetStyleColorName (names, not enum values: they differ between ImGui versions)
    unsigned rgba;
};
constexpr NamedColor kColors[] = {
    {"Border", 0x161618ffu},
    {"BorderShadow", 0x00000000u},
    {"Button", 0x3a3c42ffu},
    {"ButtonActive", 0x4a90f0ccu},
    {"ButtonHovered", 0x4d5158ffu},
    {"CheckMark", 0x4a90f0ffu},
    {"CheckboxSelectedBg", 0x28323cffu},
    {"ChildBg", 0x1e1f2200u},
    {"DockingEmptyBg", 0x191a1cffu},
    {"DockingPreview", 0x4a90f099u},
    {"DragDropTarget", 0x4a90f0ffu},
    {"DragDropTargetBg", 0x00000000u},
    {"FrameBg", 0x323439ffu},
    {"FrameBgActive", 0x494b53ffu},
    {"FrameBgHovered", 0x3f4147ffu},
    {"Header", 0x4a90f059u},
    {"HeaderActive", 0x4a90f0a6u},
    {"HeaderHovered", 0x4a90f080u},
    {"InputTextCursor", 0xffffffffu},
    {"MenuBarBg", 0x1e1e21ffu},
    {"ModalWindowDimBg", 0xcccccc59u},
    {"NavCursor", 0x4a90f0ffu},
    {"NavWindowingDimBg", 0xcccccc33u},
    {"NavWindowingHighlight", 0xffffffb3u},
    {"PlotHistogram", 0xe6b300ffu},
    {"PlotHistogramHovered", 0xff9900ffu},
    {"PlotLines", 0x9c9c9cffu},
    {"PlotLinesHovered", 0xff6e59ffu},
    {"PopupBg", 0x292b2efau},
    {"ResizeGrip", 0x4a90f033u},
    {"ResizeGripActive", 0x4a90f0ffu},
    {"ResizeGripHovered", 0x4a90f099u},
    {"ScrollbarBg", 0x24252800u},
    {"ScrollbarGrab", 0x4b4e56ffu},
    {"ScrollbarGrabActive", 0x4a90f0ffu},
    {"ScrollbarGrabHovered", 0x5f636cffu},
    {"Separator", 0x141416ffu},
    {"SeparatorActive", 0x4a90f0ffu},
    {"SeparatorHovered", 0x4a90f0b3u},
    {"SliderGrab", 0x4382d8ffu},
    {"SliderGrabActive", 0x4a90f0ffu},
    {"Tab", 0x1d1e20ffu},
    {"TabDimmed", 0x1d1e20ffu},
    {"TabDimmedSelected", 0x222326ffu},
    {"TabDimmedSelectedOverline", 0x4a90f000u},
    {"TabHovered", 0x323438ffu},
    {"TabSelected", 0x242528ffu},
    {"TabSelectedOverline", 0x4a90f0ffu},
    {"TableBorderLight", 0x1d1e20ffu},
    {"TableBorderStrong", 0x161618ffu},
    {"TableHeaderBg", 0x2b2c30ffu},
    {"TableRowBg", 0x00000000u},
    {"TableRowBgAlt", 0xffffff06u},
    {"Text", 0xdee0e4ffu},
    {"TextDisabled", 0x7a7b7dffu},
    {"TextLink", 0x4296faffu},
    {"TextSelectedBg", 0x4a90f059u},
    {"TitleBg", 0x1d1e20ffu},
    {"TitleBgActive", 0x202124ffu},
    {"TitleBgCollapsed", 0x1d1e20ffu},
    {"TreeLines", 0x6e6e8080u},
    {"UnsavedMarker", 0xffffffffu},
    {"WindowBg", 0x242528ffu},
};

ImVec4 toVec(unsigned rgba) {
    return ImVec4(((rgba >> 24) & 0xff) / 255.0f, ((rgba >> 16) & 0xff) / 255.0f, ((rgba >> 8) & 0xff) / 255.0f, (rgba & 0xff) / 255.0f);
}
}  // namespace

ImVec4 accentColor(float alpha) { return ImVec4(0x4a / 255.0f, 0x90 / 255.0f, 0xf0 / 255.0f, alpha); }
ImVec4 goodColor() { return ImVec4(0.42f, 0.80f, 0.45f, 1.0f); }
ImVec4 warnColor() { return ImVec4(0.95f, 0.72f, 0.30f, 1.0f); }
ImVec4 badColor() { return ImVec4(0.95f, 0.40f, 0.38f, 1.0f); }

void applyTheme(float scale) {
    ImGuiStyle style;
    ImGui::StyleColorsDark(&style);
    for (int i = 0; i < ImGuiCol_COUNT; ++i) {
        const char* name = ImGui::GetStyleColorName(i);
        for (const NamedColor& c : kColors)
            if (std::strcmp(c.name, name) == 0) style.Colors[i] = toVec(c.rgba);
    }
    style.WindowRounding = style.ChildRounding = style.FrameRounding = style.PopupRounding = 0.0f;
    style.ScrollbarRounding = style.GrabRounding = style.TabRounding = 0.0f;
    style.WindowBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.FramePadding = ImVec2(5.09f, 3.09f);
    style.ItemSpacing = ImVec2(6.86f, 3.86f);
    style.CellPadding = ImVec2(6.0f, 4.0f);
    style.WindowPadding = ImVec2(10.0f, 10.0f);
    style.Colors[ImGuiCol_PlotHistogram] = accentColor(0.85f);  // progress bars
    style.ScaleAllSizes(scale);
    ImGui::GetStyle() = style;
}

}  // namespace hub
