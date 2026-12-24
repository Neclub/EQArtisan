#include "ui/Theme.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>

#include <imgui_internal.h>

namespace eq::ui {

namespace {

ImFont* gBold = nullptr;
bool gHasIcons = false;

ImVec4 Rgb(int r, int g, int b, float a = 1.0f) {
    return ImVec4(static_cast<float>(r) / 255.0f, static_cast<float>(g) / 255.0f, static_cast<float>(b) / 255.0f, a);
}

ImVec4 WithAlpha(const ImVec4& c, float a) {
    return ImVec4(c.x, c.y, c.z, a);
}

ImVec4 Lighten(const ImVec4& c, float amount) {
    return ImVec4(c.x + (1.0f - c.x) * amount, c.y + (1.0f - c.y) * amount, c.z + (1.0f - c.z) * amount, c.w);
}

ImVec4 Darken(const ImVec4& c, float amount) {
    return ImVec4(c.x * (1.0f - amount), c.y * (1.0f - amount), c.z * (1.0f - amount), c.w);
}

const char* FirstExisting(std::initializer_list<const char*> paths) {
    for (const char* path : paths) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(path, ec)) {
            return path;
        }
    }
    return nullptr;
}

bool MergeIcons(float baseSize) {
    const char* path = FirstExisting({"C:/Windows/Fonts/SegoeIcons.ttf", "C:/Windows/Fonts/segmdl2.ttf"});
    if (!path) {
        return false;
    }
    ImFontConfig cfg;
    cfg.MergeMode = true;
    cfg.GlyphOffset.y = baseSize * 0.12f;
    return ImGui::GetIO().Fonts->AddFontFromFileTTF(path, baseSize * 0.9f, &cfg) != nullptr;
}

} // namespace

void LoadFonts(float baseSize) {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::GetStyle().FontSizeBase = baseSize;

    const char* regular = FirstExisting({"C:/Windows/Fonts/segoeui.ttf"});
    if (!regular || !io.Fonts->AddFontFromFileTTF(regular, baseSize)) {
        io.Fonts->AddFontDefault();
        return;
    }
    gHasIcons = MergeIcons(baseSize);

    if (const char* bold = FirstExisting({"C:/Windows/Fonts/seguisb.ttf", "C:/Windows/Fonts/segoeuib.ttf"})) {
        gBold = io.Fonts->AddFontFromFileTTF(bold, baseSize);
        if (gBold && gHasIcons) {
            MergeIcons(baseSize);
        }
    }
}

void ApplyTheme() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowPadding = ImVec2(14.0f, 12.0f);
    s.FramePadding = ImVec2(10.0f, 6.0f);
    s.CellPadding = ImVec2(8.0f, 5.0f);
    s.ItemSpacing = ImVec2(10.0f, 8.0f);
    s.ItemInnerSpacing = ImVec2(7.0f, 6.0f);
    s.IndentSpacing = 18.0f;
    s.ScrollbarSize = 12.0f;
    s.GrabMinSize = 10.0f;

    s.WindowRounding = 8.0f;
    s.ChildRounding = 6.0f;
    s.FrameRounding = 6.0f;
    s.PopupRounding = 8.0f;
    s.ScrollbarRounding = 8.0f;
    s.GrabRounding = 6.0f;
    s.TabRounding = 6.0f;

    s.WindowBorderSize = 1.0f;
    s.ChildBorderSize = 1.0f;
    s.PopupBorderSize = 1.0f;
    s.FrameBorderSize = 1.0f;
    s.TabBorderSize = 0.0f;
    s.TabBarBorderSize = 1.0f;
    s.TabBarOverlineSize = 2.0f;
    s.SeparatorTextBorderSize = 1.0f;
    s.SeparatorTextPadding = ImVec2(0.0f, 4.0f);
    s.DockingSeparatorSize = 3.0f;
    s.WindowMenuButtonPosition = ImGuiDir_None;

    // Layers step up in clear increments so panels, controls and text stay
    // distinct instead of melting into one grey haze.
    const ImVec4 bg = Rgb(20, 23, 29);
    const ImVec4 bgDeep = Rgb(13, 15, 19);
    const ImVec4 surface = Rgb(34, 39, 49);
    const ImVec4 surfaceHi = Rgb(46, 53, 66);
    const ImVec4 surfaceHi2 = Rgb(58, 67, 83);
    const ImVec4 border = Rgb(60, 69, 86);
    const ImVec4 divider = Rgb(44, 50, 62);

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = Rgb(236, 239, 244);
    c[ImGuiCol_TextDisabled] = Rgb(150, 158, 173);
    c[ImGuiCol_WindowBg] = bg;
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = Rgb(26, 30, 38, 0.99f);
    c[ImGuiCol_Border] = border;
    c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = surface;
    c[ImGuiCol_FrameBgHovered] = surfaceHi;
    c[ImGuiCol_FrameBgActive] = surfaceHi2;
    c[ImGuiCol_TitleBg] = bgDeep;
    c[ImGuiCol_TitleBgActive] = bgDeep;
    c[ImGuiCol_TitleBgCollapsed] = bgDeep;
    c[ImGuiCol_MenuBarBg] = bgDeep;
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = surfaceHi2;
    c[ImGuiCol_ScrollbarGrabHovered] = Lighten(surfaceHi2, 0.12f);
    c[ImGuiCol_ScrollbarGrabActive] = kAccent;
    c[ImGuiCol_CheckMark] = Lighten(kAccent, 0.25f);
    c[ImGuiCol_CheckboxSelectedBg] = WithAlpha(kAccent, 0.22f);
    c[ImGuiCol_SliderGrab] = kAccent;
    c[ImGuiCol_SliderGrabActive] = Lighten(kAccent, 0.2f);
    c[ImGuiCol_Button] = surfaceHi;
    c[ImGuiCol_ButtonHovered] = surfaceHi2;
    c[ImGuiCol_ButtonActive] = WithAlpha(kAccent, 0.8f);
    c[ImGuiCol_Header] = WithAlpha(kAccent, 0.26f);
    c[ImGuiCol_HeaderHovered] = WithAlpha(kAccent, 0.34f);
    c[ImGuiCol_HeaderActive] = WithAlpha(kAccent, 0.46f);
    c[ImGuiCol_Separator] = divider;
    c[ImGuiCol_SeparatorHovered] = WithAlpha(kAccent, 0.6f);
    c[ImGuiCol_SeparatorActive] = kAccent;
    c[ImGuiCol_ResizeGrip] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ResizeGripHovered] = WithAlpha(kAccent, 0.5f);
    c[ImGuiCol_ResizeGripActive] = kAccent;
    c[ImGuiCol_InputTextCursor] = c[ImGuiCol_Text];
    c[ImGuiCol_Tab] = surface;
    c[ImGuiCol_TabHovered] = surfaceHi2;
    c[ImGuiCol_TabSelected] = surfaceHi2;
    c[ImGuiCol_TabSelectedOverline] = kAccent;
    c[ImGuiCol_TabDimmed] = bgDeep;
    c[ImGuiCol_TabDimmedSelected] = surface;
    c[ImGuiCol_TabDimmedSelectedOverline] = WithAlpha(kAccent, 0.0f);
    c[ImGuiCol_DockingPreview] = WithAlpha(kAccent, 0.5f);
    c[ImGuiCol_DockingEmptyBg] = bgDeep;
    c[ImGuiCol_PlotLines] = kAccent;
    c[ImGuiCol_PlotLinesHovered] = kGold;
    c[ImGuiCol_PlotHistogram] = kAccent;
    c[ImGuiCol_PlotHistogramHovered] = Lighten(kAccent, 0.2f);
    c[ImGuiCol_TableHeaderBg] = Rgb(36, 42, 54);
    c[ImGuiCol_TableBorderStrong] = border;
    c[ImGuiCol_TableBorderLight] = divider;
    c[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TableRowBgAlt] = ImVec4(1, 1, 1, 0.04f);
    c[ImGuiCol_TextLink] = Lighten(kAccent, 0.35f);
    c[ImGuiCol_TextSelectedBg] = WithAlpha(kAccent, 0.35f);
    c[ImGuiCol_DragDropTarget] = kGold;
    c[ImGuiCol_NavCursor] = kAccent;
    c[ImGuiCol_NavWindowingHighlight] = ImVec4(1, 1, 1, 0.7f);
    c[ImGuiCol_NavWindowingDimBg] = ImVec4(0, 0, 0, 0.5f);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.55f);
}

std::string WithIcon(Icon icon, const char* text) {
    if (!gHasIcons) {
        return text;
    }
    const unsigned cp = static_cast<unsigned>(icon);
    std::string out;
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
    if (text[0] != '\0' && text[0] != '#') {
        out += "  ";
    }
    out += text;
    return out;
}

void PushBold(float sizeFactor) {
    ImGui::PushFont(gBold, ImGui::GetStyle().FontSizeBase * sizeFactor);
}

void PopBold() {
    ImGui::PopFont();
}

void Heading(const char* text, float sizeFactor) {
    PushBold(sizeFactor);
    ImGui::TextUnformatted(text);
    PopBold();
}

void Pill(const char* text, const ImVec4& color) {
    const float padX = ImGui::GetFontSize() * 0.5f;
    const ImVec2 textSize = ImGui::CalcTextSize(text);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 max(pos.x + textSize.x + padX * 2.0f, pos.y + textSize.y);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(pos, max, ImGui::GetColorU32(WithAlpha(color, 0.20f)), textSize.y * 0.5f);
    draw->AddRect(pos, max, ImGui::GetColorU32(WithAlpha(color, 0.45f)), textSize.y * 0.5f);
    draw->AddText(ImVec2(pos.x + padX, pos.y), ImGui::GetColorU32(Lighten(color, 0.15f)), text);
    ImGui::Dummy(ImVec2(max.x - pos.x, max.y - pos.y));
}

bool PillButton(const char* text, const ImVec4& color) {
    const float padX = ImGui::GetFontSize() * 0.5f;
    const ImVec2 textSize = ImGui::CalcTextSize(text, nullptr, true);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 size(textSize.x + padX * 2.0f, textSize.y);
    const bool pressed = ImGui::InvisibleButton(text, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();
    if (hovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    const ImVec2 max(pos.x + size.x, pos.y + size.y);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float fill = held ? 0.45f : hovered ? 0.32f : 0.20f;
    draw->AddRectFilled(pos, max, ImGui::GetColorU32(WithAlpha(color, fill)), textSize.y * 0.5f);
    draw->AddRect(pos, max, ImGui::GetColorU32(WithAlpha(color, hovered ? 0.8f : 0.45f)), textSize.y * 0.5f);
    draw->AddText(ImVec2(pos.x + padX, pos.y), ImGui::GetColorU32(Lighten(color, hovered ? 0.35f : 0.15f)), text,
                  ImGui::FindRenderedTextEnd(text));
    return pressed;
}

bool PrimaryButton(const char* label, const ImVec2& size) {
    ImGui::PushStyleColor(ImGuiCol_Button, Darken(kAccent, 0.22f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Darken(kAccent, 0.08f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, kAccent);
    ImGui::PushStyleColor(ImGuiCol_Border, Lighten(kAccent, 0.2f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(5);
    return pressed;
}

bool DangerButton(const char* label, const ImVec2& size) {
    ImGui::PushStyleColor(ImGuiCol_Button, Darken(kRed, 0.25f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Darken(kRed, 0.10f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, kRed);
    ImGui::PushStyleColor(ImGuiCol_Border, Lighten(kRed, 0.2f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(5);
    return pressed;
}

bool TintedButton(const char* label, const ImVec4& color, const ImVec2& size) {
    ImGui::PushStyleColor(ImGuiCol_Button, WithAlpha(color, 0.28f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, WithAlpha(color, 0.42f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, WithAlpha(color, 0.56f));
    ImGui::PushStyleColor(ImGuiCol_Border, WithAlpha(color, 0.75f));
    ImGui::PushStyleColor(ImGuiCol_Text, Lighten(color, 0.55f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(5);
    return pressed;
}

bool BadgeButton(const char* label, int count, bool pulse) {
    if (count <= 0) {
        return ImGui::Button(label);
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const std::string number = std::to_string(count);
    const float font = ImGui::GetFontSize();
    const ImVec2 numberSize = ImGui::CalcTextSize(number.c_str());
    const float badgeH = font * 1.15f;
    const float badgeW = std::max(badgeH, numberSize.x + font * 0.75f);
    const float gap = font * 0.5f;
    const ImVec2 labelSize = ImGui::CalcTextSize(label, nullptr, true);
    const ImVec2 size(labelSize.x + gap + badgeW + style.FramePadding.x * 2.0f, ImGui::GetFrameHeight());

    // Label sits left; the badge fills the space reserved on the right.
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
    const bool pressed = TintedButton(label, kYellow, size);
    ImGui::PopStyleVar();

    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 badgeMin(max.x - style.FramePadding.x - badgeW, (min.y + max.y - badgeH) * 0.5f);
    const ImVec2 badgeMax(badgeMin.x + badgeW, badgeMin.y + badgeH);
    draw->AddRectFilled(badgeMin, badgeMax, ImGui::GetColorU32(kRed), badgeH * 0.5f);
    draw->AddText(ImVec2((badgeMin.x + badgeMax.x - numberSize.x) * 0.5f, (badgeMin.y + badgeMax.y - numberSize.y) * 0.5f),
                  IM_COL32_WHITE, number.c_str());

    if (pulse) {
        // Soft glow that breathes about once a second.
        const float wave = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 4.0f);
        const float grow = 1.0f + wave * 2.0f;
        draw->AddRect(ImVec2(min.x - grow, min.y - grow), ImVec2(max.x + grow, max.y + grow),
                      ImGui::GetColorU32(WithAlpha(kYellow, 0.25f + 0.55f * wave)), style.FrameRounding + grow, 0, 1.5f);
    }
    return pressed;
}

bool ToggleButton(const char* label, bool active) {
    if (active) {
        ImGui::PushStyleColor(ImGuiCol_Button, WithAlpha(kAccent, 0.45f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, WithAlpha(kAccent, 0.55f));
        ImGui::PushStyleColor(ImGuiCol_Border, Lighten(kAccent, 0.2f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    }
    const bool pressed = ImGui::Button(label);
    if (active) {
        ImGui::PopStyleColor(4);
    }
    return pressed;
}

void ColoredProgress(float fraction, const ImVec4& color, const char* overlay, float height) {
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, color);
    ImGui::ProgressBar(fraction, ImVec2(-FLT_MIN, height), overlay);
    ImGui::PopStyleColor();
}

} // namespace eq::ui
