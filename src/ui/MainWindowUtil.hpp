#pragma once

// Helpers shared by the MainWindow*.cpp files, which split the UI by feature.

#include "ui/MainWindow.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_internal.h>

#include "core/Currency.hpp"
#include "core/TextUtil.hpp"
#include "core/ZoneRoutes.hpp"
#include "ui/Theme.hpp"

#ifdef _WIN32
#include <windows.h>
#include <shobjidl.h>
#endif

namespace eq {

namespace fs = std::filesystem;

namespace mwutil {

using ui::Icon;
using ui::kAccent;
using ui::kCyan;
using ui::kGold;
using ui::kGreen;
using ui::kGrey;
using ui::kOrange;
using ui::kRed;
using ui::kYellow;

#ifndef EQ_APP_VERSION
#define EQ_APP_VERSION "0.0.0"
#endif
inline constexpr const char* kAppVersion = EQ_APP_VERSION;

inline constexpr const char* kRecipesWindow = "Recipes";
inline constexpr int kAllTradeskills = 0; // selectedTradeskill value that lists every shown tradeskill.

inline constexpr int kPlanLimits[] = {10, 25, 50, 100, 0};
inline constexpr const char* kPlanLimitLabels[] = {"10", "25", "50", "100", "All"};

inline ImVec4 StatusColor(Craftability c) {
    switch (c) {
    case Craftability::CanCraft: return kGreen;
    case Craftability::BuyMissing: return kYellow;
    case Craftability::NeedsFarm: return kOrange;
    case Craftability::NoData: return kGrey;
    case Craftability::ScribeBook: return kCyan;
    }
    return kGrey;
}

inline std::string BookZoneName(const std::string& zone) {
    return zone == "PoK" ? std::string("Plane of Knowledge") : zone;
}

inline void HelpMarker(const char* text) {
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::BeginItemTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

// Puts the next item on the current line, pushed against the right edge.
// When the line has no room left for it, the item starts a new line instead.
inline void SameLineRightAligned(float itemWidth) {
    const float lineEnd = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + ImGui::GetStyle().ItemSpacing.x;
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - itemWidth;
    if (right >= lineEnd) {
        ImGui::SameLine(right);
    }
}

// Keeps the next item on the current line when `width` still fits there, otherwise
// lets it start a new line, so rows of buttons, pills and text wrap in narrow windows.
inline void SameLineIfFits(float width, float spacing = -1.0f) {
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float gap = spacing < 0.0f ? ImGui::GetStyle().ItemSpacing.x : spacing;
    if (ImGui::GetItemRectMax().x + gap + width <= right) {
        ImGui::SameLine(0.0f, gap);
    }
}

// SameLineIfFits for wrapping text: it stays on the line while a short run of it fits.
inline void SameLineForText(const char* text, float spacing = -1.0f) {
    SameLineIfFits(std::min(ImGui::CalcTextSize(text).x, ImGui::GetFontSize() * 8.0f), spacing);
}

inline float ButtonWidth(const char* label) {
    return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
}

inline float PillWidth(const char* text) {
    return ImGui::CalcTextSize(text).x + ImGui::GetFontSize();
}

// Selectable whose text wraps at the right edge of the column or window instead of being cut off.
inline bool WrappedSelectable(const char* id, const char* text, const ImVec4& color) {
    const float wrapWidth = std::max(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize());
    const ImVec2 size = ImGui::CalcTextSize(text, nullptr, false, wrapWidth);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::Selectable(id, false, ImGuiSelectableFlags_AllowOverlap, size);
    ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(), pos, ImGui::GetColorU32(color), text,
                                        nullptr, wrapWidth);
    return clicked;
}

// Checkbox with its explanation on the line below, for option popups.
inline bool OptionCheckbox(const char* label, bool* value, const char* description) {
    const bool changed = ImGui::Checkbox(label, value);
    ImGui::Indent(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 24.0f);
    ImGui::TextDisabled("%s", description);
    ImGui::PopTextWrapPos();
    ImGui::Unindent(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
    return changed;
}

inline bool InputString(const char* label, const char* hint, std::string& value) {
    char buffer[1024];
    const size_t n = std::min(value.size(), sizeof(buffer) - 1);
    value.copy(buffer, n);
    buffer[n] = '\0';
    if (ImGui::InputTextWithHint(label, hint, buffer, sizeof(buffer))) {
        value = buffer;
        return true;
    }
    return false;
}

// Red circle with a white X, sitting on the right inside the last search box.
// Call right after the input. Clears `value` and returns true when clicked.
inline bool DrawSearchClearButton(const char* id, std::string& value, ImVec2 boxMin, ImVec2 boxMax) {
    if (value.empty()) {
        return false;
    }
    const float boxH = boxMax.y - boxMin.y;
    const float size = std::max(12.0f, boxH - 8.0f);
    const ImVec2 pos(boxMax.x - size - 4.0f, boxMin.y + (boxH - size) * 0.5f);
    ImGui::SetCursorScreenPos(pos);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(size, size));
    const bool hovered = ImGui::IsItemHovered();
    ImGui::SetItemTooltip("Clear search");
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 center(pos.x + size * 0.5f, pos.y + size * 0.5f);
    const float radius = size * 0.5f;
    draw->AddCircleFilled(center, radius, ImGui::GetColorU32(hovered ? kRed : ImVec4(kRed.x, kRed.y, kRed.z, 0.88f)));
    const float arm = radius * 0.42f;
    const ImU32 white = IM_COL32(255, 255, 255, 255);
    draw->AddLine(ImVec2(center.x - arm, center.y - arm), ImVec2(center.x + arm, center.y + arm), white, 1.6f);
    draw->AddLine(ImVec2(center.x + arm, center.y - arm), ImVec2(center.x - arm, center.y + arm), white, 1.6f);
    if (clicked) {
        value.clear();
        ImGui::ClearActiveID();
    }
    return clicked;
}

inline std::string NowClock() {
    const std::time_t t = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%H:%M:%S", &local);
    return buffer;
}

inline std::string FileStamp() {
    const std::time_t t = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%S", &local);
    return buffer;
}

inline std::string DateText(std::int64_t unixSeconds) {
    const std::time_t t = static_cast<std::time_t>(unixSeconds);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M", &local);
    return buffer;
}

inline std::string TrivialText(int trivial) {
    return trivial < 0 ? std::string("?") : std::to_string(trivial);
}

// Text turned 90 degrees clockwise and centred on `center`, for the side tabs.
inline void AddVerticalText(ImDrawList* draw, ImVec2 center, ImU32 color, const char* text) {
    const ImVec2 size = ImGui::CalcTextSize(text);
    // Glyphs are clipped while still horizontal, so lay them out mid-screen, then rotate them into place.
    const ImVec2 layout = ImGui::GetMainViewport()->GetCenter();
    draw->PushClipRectFullScreen();
    const int start = draw->VtxBuffer.Size;
    draw->AddText(ImVec2(layout.x - size.x * 0.5f, layout.y - size.y * 0.5f), color, text);
    for (int i = start; i < draw->VtxBuffer.Size; ++i) {
        ImVec2& p = draw->VtxBuffer[i].pos;
        const float dx = p.x - layout.x;
        const float dy = p.y - layout.y;
        p = ImVec2(center.x - dy, center.y + dx);
    }
    draw->PopClipRect();
}

inline ImGuiDir OppositeDir(ImGuiDir dir) {
    switch (dir) {
    case ImGuiDir_Left: return ImGuiDir_Right;
    case ImGuiDir_Right: return ImGuiDir_Left;
    case ImGuiDir_Up: return ImGuiDir_Down;
    case ImGuiDir_Down: return ImGuiDir_Up;
    default: return dir;
    }
}

inline void DrawZamItemLink(const std::string& itemName, int itemId = 0, int zamItemId = 0) {
    const std::string url = ZamItemUrl(itemName, itemId, zamItemId);
    ImGui::TextLinkOpenURL("ZAM", url.c_str());
    ImGui::SetItemTooltip("Open %s on ZAM to see every zone, mob or vendor and choose where to farm",
                          itemName.c_str());
}

inline void DrawEqtcItemLink(const std::string& itemName, int eqtcItemId = 0) {
    const std::string url = EqtcItemUrl(itemName, eqtcItemId);
    ImGui::TextLinkOpenURL("EQTC", url.c_str());
    ImGui::SetItemTooltip(eqtcItemId > 0 ? "Open %s on EQ Traders Corner" : "Search EQ Traders Corner for %s",
                          itemName.c_str());
}

inline const char* MobTooltipLabel(const std::string& action) {
    if (action == "Vendor") {
        return "Sold by";
    }
    if (action == "Quest") {
        return "Source";
    }
    if (action == "Spell") {
        return "Spell";
    }
    if (action == "Ground" || action == "Forage" || action == "Fish") {
        return "Note";
    }
    return "Drops from";
}

#ifdef _WIN32
// Shows the Windows folder picker. Returns an empty string if cancelled.
inline std::string BrowseForFolder(const std::string& startDir) {
    std::string result;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        DWORD options = 0;
        dialog->GetOptions(&options);
        dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        dialog->SetTitle(L"Select your EverQuest folder");
        if (!startDir.empty()) {
            const std::wstring wide = fs::path(startDir).wstring();
            IShellItem* folder = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(wide.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
                dialog->SetFolder(folder);
                folder->Release();
            }
        }
        if (SUCCEEDED(dialog->Show(nullptr))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                    const std::u8string u8 = fs::path(path).u8string();
                    result.assign(reinterpret_cast<const char*>(u8.c_str()), u8.size());
                    CoTaskMemFree(path);
                }
                item->Release();
            }
        }
        dialog->Release();
    }
    if (SUCCEEDED(init)) {
        CoUninitialize();
    }
    return result;
}
#endif

// Where update installers are downloaded: the Windows temp folder, or the app's data folder if that is unavailable.
inline fs::path UpdateDownloadDir(const fs::path& appDir) {
    std::error_code ec;
    const fs::path temp = fs::temp_directory_path(ec);
    return ec || temp.empty() ? appDir / "updates" : temp / "EQArtisan";
}

// Playable races by the codes the catalog uses in recipes.req_race.
struct RaceOption {
    const char* code;
    const char* name;
};
inline constexpr RaceOption kRaces[] = {
    {"BAR", "Barbarian"}, {"DEF", "Dark Elf"}, {"DRK", "Drakkin"},  {"DWF", "Dwarf"},
    {"ERU", "Erudite"},   {"FRG", "Froglok"},  {"GNM", "Gnome"},    {"HEF", "Half Elf"},
    {"HFL", "Halfling"},  {"HIE", "High Elf"}, {"HUM", "Human"},    {"IKS", "Iksar"},
    {"OGR", "Ogre"},      {"TRL", "Troll"},    {"VAH", "Vah Shir"}, {"ELF", "Wood Elf"},
};

inline std::string DefaultEverQuestDir() {
    const char* candidates[] = {
        "C:/Users/Public/Daybreak Game Company/Installed Games/EverQuest",
        "C:/Program Files (x86)/Steam/steamapps/common/EverQuest",
        "C:/EverQuest",
    };
    for (const char* candidate : candidates) {
        std::error_code ec;
        if (fs::is_directory(candidate, ec)) {
            return candidate;
        }
    }
    return {};
}

} // namespace mwutil

} // namespace eq
