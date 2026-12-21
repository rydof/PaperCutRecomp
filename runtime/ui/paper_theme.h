#pragma once

#include "imgui.h"

// Snipperclips Paper-Craft Theme palette
namespace PaperColors {
    constexpr ImVec4 CreamPaper   = ImVec4(0.980f, 0.965f, 0.925f, 1.00f); // #FAF6EC
    constexpr ImVec4 CardSurface  = ImVec4(1.000f, 1.000f, 1.000f, 1.00f); // #FFFFFF
    constexpr ImVec4 KraftBorder  = ImVec4(0.847f, 0.808f, 0.722f, 1.00f); // #D8CEB8
    constexpr ImVec4 InkText      = ImVec4(0.149f, 0.161f, 0.220f, 1.00f); // #262938
    constexpr ImVec4 MutedInk     = ImVec4(0.450f, 0.455f, 0.500f, 1.00f);
    constexpr ImVec4 SnipCoral    = ImVec4(0.922f, 0.369f, 0.333f, 1.00f); // #EB5E55
    constexpr ImVec4 ClipGold     = ImVec4(0.961f, 0.761f, 0.259f, 1.00f); // #F5C242
    constexpr ImVec4 PaperTeal    = ImVec4(0.180f, 0.769f, 0.714f, 1.00f); // #2EC4B6
    constexpr ImVec4 SoftCream    = ImVec4(0.950f, 0.929f, 0.878f, 1.00f);
    constexpr ImVec4 HoverCream   = ImVec4(0.925f, 0.898f, 0.835f, 1.00f);
}

struct PaperFonts {
    ImFont *regular = nullptr;
    ImFont *bold    = nullptr;
    ImFont *title   = nullptr;
    ImFont *small   = nullptr;
    ImFont *mono    = nullptr;
};

const PaperFonts &paper_fonts(void);
void paper_theme_apply(float scale);
void paper_draw_graph_bg(ImDrawList *dl, ImVec2 p0, ImVec2 p1, float grid_step);
void paper_draw_dashed_line(ImDrawList *dl, ImVec2 p0, ImVec2 p1, ImU32 col, float thickness);
void paper_draw_cutout_chars(ImDrawList *dl, ImVec2 center, float size);
void paper_draw_card_shadow(ImDrawList *dl, ImVec2 p0, ImVec2 p1, float rounding);
bool paper_pill_tab(const char *label, bool active, ImVec4 accent);
bool paper_button_auto(const char *label, float min_w = 0.0f, float height = 0.0f);
void paper_progress_panel(const char *stage, const char *detail, float fraction, ImVec4 accent, bool active);
