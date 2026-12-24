#pragma once

#include <string>

#include <imgui.h>

namespace eq::ui {

// Palette shared by the theme and the UI code.
inline const ImVec4 kAccent(0.36f, 0.55f, 0.94f, 1.0f); // Interactive blue.
inline const ImVec4 kGold(0.91f, 0.72f, 0.32f, 1.0f);   // Artisan's Prize.
inline const ImVec4 kGreen(0.40f, 0.80f, 0.50f, 1.0f);
inline const ImVec4 kYellow(0.93f, 0.79f, 0.36f, 1.0f);
inline const ImVec4 kOrange(0.95f, 0.56f, 0.32f, 1.0f);
inline const ImVec4 kGrey(0.56f, 0.59f, 0.65f, 1.0f);
inline const ImVec4 kCyan(0.40f, 0.78f, 0.90f, 1.0f);
inline const ImVec4 kRed(0.86f, 0.33f, 0.33f, 1.0f);

// Segoe Fluent / MDL2 icon code points.
enum class Icon : unsigned {
    Add = 0xE710,
    Settings = 0xE713,
    Filter = 0xE71C,
    Search = 0xE721,
    Refresh = 0xE72C,
    Delete = 0xE74D,
    Save = 0xE74E,
    Folder = 0xE8B7,
    Download = 0xE896,
    Copy = 0xE8C8,
    Library = 0xE8F1,
    Star = 0xE734,
    StarFilled = 0xE735,
};

// Loads Segoe UI (regular, semibold) with the Windows icon font merged in.
// Falls back to the built-in font when the system fonts are missing.
void LoadFonts(float baseSize);
// Applies the dark theme. Call before ImGuiStyle::ScaleAllSizes().
void ApplyTheme();

// "<icon>  text", or just "text" when the icon font is unavailable.
std::string WithIcon(Icon icon, const char* text);

// Semibold text, optionally larger than the base size.
void PushBold(float sizeFactor = 1.0f);
void PopBold();
void Heading(const char* text, float sizeFactor = 1.15f);

// Rounded, tinted label used for statuses and legends.
void Pill(const char* text, const ImVec4& color);
// Same look as Pill, but brightens on hover and returns true when clicked.
bool PillButton(const char* text, const ImVec4& color);
// Filled accent button for the main action in an area.
bool PrimaryButton(const char* label, const ImVec2& size = ImVec2(0.0f, 0.0f));
// Red button for destructive actions such as clearing a list.
bool DangerButton(const char* label, const ImVec2& size = ImVec2(0.0f, 0.0f));
// Button tinted with `color` so it stands out from plain buttons.
bool TintedButton(const char* label, const ImVec4& color, const ImVec2& size = ImVec2(0.0f, 0.0f));
// Button with a red count badge inside its right edge. While `pulse` is set and
// count > 0, its outline glows on and off to catch the eye.
bool BadgeButton(const char* label, int count, bool pulse);
// Button that stays highlighted while `active` (segmented control).
bool ToggleButton(const char* label, bool active);
// Progress bar with a custom fill color and height.
void ColoredProgress(float fraction, const ImVec4& color, const char* overlay, float height = 0.0f);

} // namespace eq::ui
