#pragma once
#include <imgui.h>

namespace hub {
void applyTheme(float scale);
ImVec4 accentColor(float alpha = 1.0f);
ImVec4 goodColor();
ImVec4 warnColor();
ImVec4 badColor();
}  // namespace hub
