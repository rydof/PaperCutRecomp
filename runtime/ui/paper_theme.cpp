#include "paper_theme.h"

#include <cmath>
#include <cstdio>

static bool file_exists(const char *path) {
    FILE *f = std::fopen(path, "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
}

void paper_theme_apply(float scale) {
    if (scale <= 0.0f) scale = 1.0f;

    ImGuiStyle &s = ImGui::GetStyle();
    s = ImGuiStyle();

    // Rounded cutout panels & tactile paper-craft spacing
    s.WindowRounding    = 14.0f;
    s.ChildRounding     = 12.0f;
    s.FrameRounding     = 8.0f;
    s.PopupRounding     = 10.0f;
    s.ScrollbarRounding = 8.0f;
    s.GrabRounding      = 8.0f;
    s.TabRounding       = 8.0f;

    s.WindowBorderSize  = 2.0f;
    s.ChildBorderSize   = 1.5f;
    s.FrameBorderSize   = 1.5f;
    s.PopupBorderSize   = 1.5f;

    s.WindowPadding     = ImVec2(18.0f, 16.0f);
    s.FramePadding      = ImVec2(12.0f, 7.0f);
    s.ItemSpacing       = ImVec2(10.0f, 8.0f);
    s.ItemInnerSpacing  = ImVec2(8.0f, 6.0f);
    s.ScrollbarSize     = 12.0f;
    s.GrabMinSize       = 14.0f;

    ImVec4 *c = s.Colors;
    c[ImGuiCol_Text]                  = PaperColors::InkText;
    c[ImGuiCol_TextDisabled]          = PaperColors::MutedInk;
    c[ImGuiCol_WindowBg]              = PaperColors::CreamPaper;
    c[ImGuiCol_ChildBg]               = PaperColors::CardSurface;
    c[ImGuiCol_PopupBg]               = PaperColors::CardSurface;
    c[ImGuiCol_Border]                = PaperColors::KraftBorder;
    c[ImGuiCol_BorderShadow]          = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);

    c[ImGuiCol_FrameBg]               = PaperColors::SoftCream;
    c[ImGuiCol_FrameBgHovered]        = PaperColors::HoverCream;
    c[ImGuiCol_FrameBgActive]         = PaperColors::KraftBorder;

    c[ImGuiCol_TitleBg]               = PaperColors::SnipCoral;
    c[ImGuiCol_TitleBgActive]         = PaperColors::SnipCoral;
    c[ImGuiCol_TitleBgCollapsed]      = PaperColors::KraftBorder;

    c[ImGuiCol_MenuBarBg]             = PaperColors::SoftCream;
    c[ImGuiCol_ScrollbarBg]           = PaperColors::CreamPaper;
    c[ImGuiCol_ScrollbarGrab]         = PaperColors::KraftBorder;
    c[ImGuiCol_ScrollbarGrabHovered]  = PaperColors::PaperTeal;
    c[ImGuiCol_ScrollbarGrabActive]   = PaperColors::SnipCoral;

    c[ImGuiCol_CheckMark]             = PaperColors::SnipCoral;
    c[ImGuiCol_SliderGrab]            = PaperColors::PaperTeal;
    c[ImGuiCol_SliderGrabActive]      = PaperColors::SnipCoral;

    c[ImGuiCol_Button]                = PaperColors::PaperTeal;
    c[ImGuiCol_ButtonHovered]         = ImVec4(0.220f, 0.830f, 0.775f, 1.00f);
    c[ImGuiCol_ButtonActive]          = ImVec4(0.140f, 0.660f, 0.610f, 1.00f);

    c[ImGuiCol_Header]                = PaperColors::ClipGold;
    c[ImGuiCol_HeaderHovered]         = ImVec4(0.980f, 0.810f, 0.350f, 1.00f);
    c[ImGuiCol_HeaderActive]          = PaperColors::SnipCoral;

    c[ImGuiCol_Separator]             = PaperColors::KraftBorder;
    c[ImGuiCol_SeparatorHovered]      = PaperColors::PaperTeal;
    c[ImGuiCol_SeparatorActive]       = PaperColors::SnipCoral;

    c[ImGuiCol_ResizeGrip]            = PaperColors::KraftBorder;
    c[ImGuiCol_ResizeGripHovered]     = PaperColors::PaperTeal;
    c[ImGuiCol_ResizeGripActive]      = PaperColors::SnipCoral;

    c[ImGuiCol_Tab]                   = PaperColors::SoftCream;
    c[ImGuiCol_TabHovered]            = PaperColors::ClipGold;
    c[ImGuiCol_TabSelected]           = PaperColors::CardSurface;
    c[ImGuiCol_TabDimmed]             = PaperColors::CreamPaper;
    c[ImGuiCol_TabDimmedSelected]     = PaperColors::SoftCream;

    c[ImGuiCol_PlotLines]             = PaperColors::PaperTeal;
    c[ImGuiCol_PlotLinesHovered]      = PaperColors::SnipCoral;
    c[ImGuiCol_PlotHistogram]         = PaperColors::ClipGold;
    c[ImGuiCol_PlotHistogramHovered]  = PaperColors::SnipCoral;

    c[ImGuiCol_TextSelectedBg]        = ImVec4(0.180f, 0.769f, 0.714f, 0.30f);
    c[ImGuiCol_NavCursor]             = PaperColors::SnipCoral;

    s.ScaleAllSizes(scale);

    ImGuiIO &io = ImGui::GetIO();
    io.Fonts->Clear();
    const float font_px = 18.0f * scale;
    const char *candidates[] = {
        "/usr/share/fonts/truetype/noto/NotoSans-Medium.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
    };
    bool loaded = false;
    for (const char *path : candidates) {
        if (file_exists(path)) {
            if (io.Fonts->AddFontFromFileTTF(path, font_px) != nullptr) {
                loaded = true;
                break;
            }
        }
    }
    if (!loaded) {
        ImFontConfig cfg;
        cfg.SizePixels = font_px;
        io.Fonts->AddFontDefault(&cfg);
    }
}

void paper_draw_graph_bg(ImDrawList *dl, ImVec2 p0, ImVec2 p1, float grid_step) {
    if (!dl || grid_step <= 1.0f) return;
    dl->AddRectFilled(p0, p1, ImGui::GetColorU32(PaperColors::CreamPaper));

    const ImU32 minor_col = IM_COL32(216, 206, 184, 70);
    const ImU32 major_col = IM_COL32(216, 206, 184, 130);

    int ix = 0;
    for (float x = p0.x; x <= p1.x; x += grid_step, ++ix) {
        ImU32 col = (ix % 4 == 0) ? major_col : minor_col;
        dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), col, 1.0f);
    }
    int iy = 0;
    for (float y = p0.y; y <= p1.y; y += grid_step, ++iy) {
        ImU32 col = (iy % 4 == 0) ? major_col : minor_col;
        dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), col, 1.0f);
    }
}

void paper_draw_dashed_line(ImDrawList *dl, ImVec2 p0, ImVec2 p1, ImU32 col, float thickness) {
    if (!dl) return;
    float dx = p1.x - p0.x;
    float dy = p1.y - p0.y;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1.0f) return;

    float ux = dx / len;
    float uy = dy / len;
    const float dash = 8.0f;
    const float gap = 6.0f;

    for (float t = 0.0f; t < len; t += dash + gap) {
        float t_end = t + dash;
        if (t_end > len) t_end = len;
        dl->AddLine(ImVec2(p0.x + ux * t, p0.y + uy * t),
                    ImVec2(p0.x + ux * t_end, p0.y + uy * t_end),
                    col, thickness);
    }
}

void paper_draw_cutout_chars(ImDrawList *dl, ImVec2 center, float size) {
    if (!dl || size <= 2.0f) return;
    const ImU32 ink = ImGui::GetColorU32(PaperColors::InkText);
    const ImU32 white = IM_COL32(255, 255, 255, 255);
    const ImU32 shadow = IM_COL32(38, 41, 56, 35);

    // Snip (coral-red rounded arch cutout on the left)
    ImVec2 s0(center.x - size * 0.95f, center.y - size * 0.45f);
    ImVec2 s1(center.x - size * 0.10f, center.y + size * 0.50f);
    dl->AddRectFilled(ImVec2(s0.x + 3.0f, s0.y + 4.0f), ImVec2(s1.x + 3.0f, s1.y + 4.0f), shadow, size * 0.35f);
    dl->AddRectFilled(s0, s1, ImGui::GetColorU32(PaperColors::SnipCoral), size * 0.35f);
    dl->AddRect(s0, s1, ink, size * 0.35f, 0, 2.0f);

    // Snip eyes & smile
    float sx = (s0.x + s1.x) * 0.5f;
    float sy = (s0.y + s1.y) * 0.46f;
    float er = size * 0.08f;
    dl->AddCircleFilled(ImVec2(sx - size * 0.14f, sy), er, white);
    dl->AddCircleFilled(ImVec2(sx + size * 0.14f, sy), er, white);
    dl->AddCircleFilled(ImVec2(sx - size * 0.13f, sy), er * 0.5f, ink);
    dl->AddCircleFilled(ImVec2(sx + size * 0.15f, sy), er * 0.5f, ink);

    // Clip (sunny-gold capsule cutout on the right)
    ImVec2 c0(center.x + size * 0.10f, center.y - size * 0.38f);
    ImVec2 c1(center.x + size * 0.95f, center.y + size * 0.50f);
    dl->AddRectFilled(ImVec2(c0.x + 3.0f, c0.y + 4.0f), ImVec2(c1.x + 3.0f, c1.y + 4.0f), shadow, size * 0.38f);
    dl->AddRectFilled(c0, c1, ImGui::GetColorU32(PaperColors::ClipGold), size * 0.38f);
    dl->AddRect(c0, c1, ink, size * 0.38f, 0, 2.0f);

    // Clip eyes
    float cx = (c0.x + c1.x) * 0.5f;
    float cy = (c0.y + c1.y) * 0.48f;
    dl->AddCircleFilled(ImVec2(cx - size * 0.14f, cy), er, white);
    dl->AddCircleFilled(ImVec2(cx + size * 0.14f, cy), er, white);
    dl->AddCircleFilled(ImVec2(cx - size * 0.15f, cy), er * 0.5f, ink);
    dl->AddCircleFilled(ImVec2(cx + size * 0.13f, cy), er * 0.5f, ink);
}
