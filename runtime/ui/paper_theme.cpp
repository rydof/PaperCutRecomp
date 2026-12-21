#include "paper_theme.h"

#include <cmath>
#include <cstdio>

static bool file_exists(const char *path) {
    FILE *f = std::fopen(path, "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
}

static PaperFonts g_paper_fonts;

const PaperFonts &paper_fonts(void) {
    return g_paper_fonts;
}

static ImFont *load_first_font(ImGuiIO &io, const char *const *paths, size_t count, float size_px) {
    for (size_t i = 0; i < count; i++) {
        if (file_exists(paths[i])) {
            ImFont *f = io.Fonts->AddFontFromFileTTF(paths[i], size_px);
            if (f) return f;
        }
    }
    return nullptr;
}

void paper_theme_apply(float scale) {
    if (scale <= 0.0f) scale = 1.0f;

    ImGuiStyle &s = ImGui::GetStyle();
    s = ImGuiStyle();

    // Rounded cutout panels & modern tactile paper-craft spacing
    s.WindowRounding    = 14.0f;
    s.ChildRounding     = 14.0f;
    s.FrameRounding     = 10.0f;
    s.PopupRounding     = 10.0f;
    s.ScrollbarRounding = 8.0f;
    s.GrabRounding      = 8.0f;
    s.TabRounding       = 10.0f;

    s.WindowBorderSize  = 1.0f;
    s.ChildBorderSize   = 1.0f;
    s.FrameBorderSize   = 1.0f;
    s.PopupBorderSize   = 1.0f;

    s.WindowPadding     = ImVec2(22.0f, 18.0f);
    s.FramePadding      = ImVec2(14.0f, 9.0f);
    s.ItemSpacing       = ImVec2(12.0f, 10.0f);
    s.ItemInnerSpacing  = ImVec2(8.0f, 6.0f);
    s.ScrollbarSize     = 12.0f;
    s.GrabMinSize       = 14.0f;

    ImVec4 *c = s.Colors;
    c[ImGuiCol_Text]                  = PaperColors::InkText;
    c[ImGuiCol_TextDisabled]          = PaperColors::MutedInk;
    c[ImGuiCol_WindowBg]              = PaperColors::CreamPaper;
    c[ImGuiCol_ChildBg]               = PaperColors::CardSurface;
    c[ImGuiCol_PopupBg]               = PaperColors::CardSurface;
    c[ImGuiCol_Border]                = ImVec4(0.76f, 0.70f, 0.60f, 0.55f);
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
    const float font_px = 17.5f * scale;
    const char *regular_paths[] = {
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
    };
    const char *bold_paths[] = {
        "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",
        "/usr/share/fonts/noto/NotoSans-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
    };
    const char *mono_paths[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf",
    };

    g_paper_fonts.regular = load_first_font(io, regular_paths, sizeof(regular_paths) / sizeof(regular_paths[0]), font_px);
    if (!g_paper_fonts.regular) {
        ImFontConfig cfg;
        cfg.SizePixels = font_px;
        g_paper_fonts.regular = io.Fonts->AddFontDefault(&cfg);
    }

    g_paper_fonts.bold = load_first_font(io, bold_paths, sizeof(bold_paths) / sizeof(bold_paths[0]), font_px);
    if (!g_paper_fonts.bold) g_paper_fonts.bold = g_paper_fonts.regular;

    g_paper_fonts.title = load_first_font(io, bold_paths, sizeof(bold_paths) / sizeof(bold_paths[0]), 26.0f * scale);
    if (!g_paper_fonts.title) g_paper_fonts.title = g_paper_fonts.bold;

    g_paper_fonts.small = load_first_font(io, regular_paths, sizeof(regular_paths) / sizeof(regular_paths[0]), 14.5f * scale);
    if (!g_paper_fonts.small) g_paper_fonts.small = g_paper_fonts.regular;

    g_paper_fonts.mono = load_first_font(io, mono_paths, sizeof(mono_paths) / sizeof(mono_paths[0]), 14.5f * scale);
    if (!g_paper_fonts.mono) g_paper_fonts.mono = g_paper_fonts.small;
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

void paper_draw_card_shadow(ImDrawList *dl, ImVec2 p0, ImVec2 p1, float rounding) {
    if (!dl) return;
    dl->AddRectFilled(ImVec2(p0.x + 1.0f, p0.y + 2.0f), ImVec2(p1.x + 1.0f, p1.y + 3.0f),
                      IM_COL32(38, 41, 56, 12), rounding);
    dl->AddRectFilled(ImVec2(p0.x + 2.0f, p0.y + 4.0f), ImVec2(p1.x + 2.0f, p1.y + 6.0f),
                      IM_COL32(38, 41, 56, 18), rounding);
    dl->AddRectFilled(ImVec2(p0.x + 3.0f, p0.y + 7.0f), ImVec2(p1.x + 3.0f, p1.y + 10.0f),
                      IM_COL32(38, 41, 56, 10), rounding);
}

bool paper_pill_tab(const char *label, bool active, ImVec4 accent) {
    ImGui::PushID(label);
    ImVec2 text_sz = ImGui::CalcTextSize(label, nullptr, true);
    const float w = text_sz.x + 32.0f;
    const float h = text_sz.y + 16.0f;
    bool pressed = ImGui::InvisibleButton("##pill_tab", ImVec2(w, h));
    bool hovered = ImGui::IsItemHovered();

    ImVec2 p0 = ImGui::GetItemRectMin();
    ImVec2 p1 = ImGui::GetItemRectMax();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    float rounding = h * 0.5f;

    ImVec4 bg = active ? PaperColors::CardSurface
                       : (hovered ? PaperColors::HoverCream : PaperColors::SoftCream);
    dl->AddRectFilled(p0, p1, ImGui::GetColorU32(bg), rounding);
    if (active) {
        dl->AddRect(p0, p1, ImGui::GetColorU32(accent), rounding, 0, 1.5f);
        float bar_w = w * 0.52f;
        float bar_x0 = (p0.x + p1.x - bar_w) * 0.5f;
        dl->AddRectFilled(ImVec2(bar_x0, p1.y - 4.0f), ImVec2(bar_x0 + bar_w, p1.y - 1.0f),
                          ImGui::GetColorU32(accent), 2.0f);
    } else {
        dl->AddRect(p0, p1, ImGui::GetColorU32(ImVec4(0.76f, 0.70f, 0.60f, hovered ? 0.85f : 0.45f)),
                    rounding, 0, 1.0f);
    }

    ImVec2 text_pos(p0.x + (w - text_sz.x) * 0.5f, p0.y + (h - text_sz.y) * 0.5f);
    ImU32 text_col = ImGui::GetColorU32(active ? PaperColors::InkText : PaperColors::MutedInk);
    dl->AddText(text_pos, text_col, label);
    ImGui::PopID();
    return pressed;
}

bool paper_button_auto(const char *label, float min_w, float height) {
    const ImGuiStyle &s = ImGui::GetStyle();
    ImVec2 text_sz = ImGui::CalcTextSize(label, nullptr, true);
    float w = text_sz.x + s.FramePadding.x * 2.0f + 12.0f;
    if (w < min_w) w = min_w;
    float h = height > 0.0f ? height : (text_sz.y + s.FramePadding.y * 2.0f);
    return ImGui::Button(label, ImVec2(w, h));
}

void paper_progress_panel(const char *stage, const char *detail, float fraction, ImVec4 accent, bool active) {
    if (!stage) stage = "Build";
    if (!detail) detail = "";
    if (!(fraction > 0.0f)) fraction = 0.0f;
    if (fraction > 1.0f) fraction = 1.0f;

    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float width = ImGui::GetContentRegionAvail().x;
    if (width < 160.0f) width = 160.0f;
    const float height = 72.0f;
    ImVec2 p1(p0.x + width, p0.y + height);

    paper_draw_card_shadow(dl, p0, p1, 12.0f);
    dl->AddRectFilled(p0, p1, ImGui::GetColorU32(PaperColors::SoftCream), 12.0f);
    dl->AddRect(p0, p1, ImGui::GetColorU32(PaperColors::KraftBorder), 12.0f, 0, 1.5f);

    const PaperFonts &fonts = paper_fonts();
    ImFont *stage_font = fonts.bold ? fonts.bold : ImGui::GetFont();
    ImFont *detail_font = fonts.small ? fonts.small : ImGui::GetFont();
    float stage_px = stage_font ? stage_font->FontSize : 17.0f;
    float detail_px = detail_font ? detail_font->FontSize : 14.0f;

    char pct_text[16];
    int pct = (int)(fraction * 100.0f + 0.5f);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    std::snprintf(pct_text, sizeof(pct_text), "%d%%", pct);

    float inner_x0 = p0.x + 14.0f;
    float inner_x1 = p1.x - 14.0f;
    ImVec2 pct_sz = stage_font ? stage_font->CalcTextSizeA(stage_px, 1000.0f, 0.0f, pct_text)
                               : ImVec2(40.0f, stage_px);

    dl->PushClipRect(ImVec2(inner_x0, p0.y + 4.0f), ImVec2(inner_x1, p1.y - 4.0f), true);
    if (stage_font) {
        dl->AddText(stage_font, stage_px, ImVec2(inner_x0, p0.y + 8.0f),
                    ImGui::GetColorU32(PaperColors::InkText), stage);
        dl->AddText(stage_font, stage_px, ImVec2(inner_x1 - pct_sz.x, p0.y + 8.0f),
                    ImGui::GetColorU32(PaperColors::InkText), pct_text);
    }

    ImVec2 t0(inner_x0, p0.y + 31.0f);
    ImVec2 t1(inner_x1, t0.y + 14.0f);
    dl->AddRectFilled(t0, t1, IM_COL32(228, 220, 204, 255), 7.0f);
    float fill_w = (t1.x - t0.x) * fraction;
    if (fill_w > 0.5f) {
        float fill_r = fill_w < 14.0f ? fill_w * 0.5f : 7.0f;
        dl->AddRectFilled(t0, ImVec2(t0.x + fill_w, t1.y), ImGui::GetColorU32(accent), fill_r);
        if (active) {
            dl->PushClipRect(t0, ImVec2(t0.x + fill_w, t1.y), true);
            const ImU32 stripe_col = IM_COL32(255, 255, 255, 55);
            float stripe_gap = 18.0f;
            float offset = std::fmod((float)ImGui::GetTime() * 36.0f, stripe_gap);
            for (float x = t0.x - 16.0f + offset; x < t0.x + fill_w + 16.0f; x += stripe_gap) {
                dl->AddQuadFilled(ImVec2(x, t1.y), ImVec2(x + 5.0f, t1.y),
                                  ImVec2(x + 11.0f, t0.y), ImVec2(x + 6.0f, t0.y), stripe_col);
            }
            dl->PopClipRect();
        }
    }
    dl->AddRect(t0, t1, ImGui::GetColorU32(PaperColors::KraftBorder), 7.0f, 0, 1.0f);

    if (detail_font) {
        dl->AddText(detail_font, detail_px, ImVec2(inner_x0, p0.y + 51.0f),
                    ImGui::GetColorU32(PaperColors::MutedInk), detail);
    }
    dl->PopClipRect();

    ImGui::Dummy(ImVec2(width, height));
}
