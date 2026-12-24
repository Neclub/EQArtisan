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

namespace {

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
constexpr const char* kAppVersion = EQ_APP_VERSION;

constexpr const char* kRecipesWindow = "Recipes";
constexpr int kAllTradeskills = 0; // selectedTradeskill value that lists every shown tradeskill.

constexpr int kPlanLimits[] = {10, 25, 50, 100, 0};
constexpr const char* kPlanLimitLabels[] = {"10", "25", "50", "100", "All"};

ImVec4 StatusColor(Craftability c) {
    switch (c) {
    case Craftability::CanCraft: return kGreen;
    case Craftability::BuyMissing: return kYellow;
    case Craftability::NeedsFarm: return kOrange;
    case Craftability::NoData: return kGrey;
    case Craftability::ScribeBook: return kCyan;
    }
    return kGrey;
}

std::string BookZoneName(const std::string& zone) {
    return zone == "PoK" ? std::string("Plane of Knowledge") : zone;
}

void HelpMarker(const char* text) {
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
void SameLineRightAligned(float itemWidth) {
    const float lineEnd = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + ImGui::GetStyle().ItemSpacing.x;
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - itemWidth;
    if (right >= lineEnd) {
        ImGui::SameLine(right);
    }
}

// Keeps the next item on the current line when `width` still fits there, otherwise
// lets it start a new line, so rows of buttons, pills and text wrap in narrow windows.
void SameLineIfFits(float width, float spacing = -1.0f) {
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float gap = spacing < 0.0f ? ImGui::GetStyle().ItemSpacing.x : spacing;
    if (ImGui::GetItemRectMax().x + gap + width <= right) {
        ImGui::SameLine(0.0f, gap);
    }
}

// SameLineIfFits for wrapping text: it stays on the line while a short run of it fits.
void SameLineForText(const char* text, float spacing = -1.0f) {
    SameLineIfFits(std::min(ImGui::CalcTextSize(text).x, ImGui::GetFontSize() * 8.0f), spacing);
}

float ButtonWidth(const char* label) {
    return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
}

float PillWidth(const char* text) {
    return ImGui::CalcTextSize(text).x + ImGui::GetFontSize();
}

// Selectable whose text wraps at the right edge of the column or window instead of being cut off.
bool WrappedSelectable(const char* id, const char* text, const ImVec4& color) {
    const float wrapWidth = std::max(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize());
    const ImVec2 size = ImGui::CalcTextSize(text, nullptr, false, wrapWidth);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::Selectable(id, false, ImGuiSelectableFlags_AllowOverlap, size);
    ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(), pos, ImGui::GetColorU32(color), text,
                                        nullptr, wrapWidth);
    return clicked;
}

// Checkbox with its explanation on the line below, for option popups.
bool OptionCheckbox(const char* label, bool* value, const char* description) {
    const bool changed = ImGui::Checkbox(label, value);
    ImGui::Indent(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 24.0f);
    ImGui::TextDisabled("%s", description);
    ImGui::PopTextWrapPos();
    ImGui::Unindent(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
    return changed;
}

bool InputString(const char* label, const char* hint, std::string& value) {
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

std::string NowClock() {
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

std::string FileStamp() {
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

std::string DateText(std::int64_t unixSeconds) {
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

std::string TrivialText(int trivial) {
    return trivial < 0 ? std::string("?") : std::to_string(trivial);
}

// Text turned 90 degrees clockwise and centred on `center`, for the side tabs.
void AddVerticalText(ImDrawList* draw, ImVec2 center, ImU32 color, const char* text) {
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

ImGuiDir OppositeDir(ImGuiDir dir) {
    switch (dir) {
    case ImGuiDir_Left: return ImGuiDir_Right;
    case ImGuiDir_Right: return ImGuiDir_Left;
    case ImGuiDir_Up: return ImGuiDir_Down;
    case ImGuiDir_Down: return ImGuiDir_Up;
    default: return dir;
    }
}

void DrawZamItemLink(const std::string& itemName, int itemId = 0, int zamItemId = 0) {
    const std::string url = ZamItemUrl(itemName, itemId, zamItemId);
    ImGui::TextLinkOpenURL("ZAM", url.c_str());
    ImGui::SetItemTooltip("Open %s on ZAM to see every zone, mob or vendor and choose where to farm",
                          itemName.c_str());
}

const char* MobTooltipLabel(const std::string& action) {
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
std::string BrowseForFolder(const std::string& startDir) {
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

// Where update installers are downloaded: the Windows temp folder, or next to the exe if that is unavailable.
fs::path UpdateDownloadDir(const fs::path& appDir) {
    std::error_code ec;
    const fs::path temp = fs::temp_directory_path(ec);
    return ec || temp.empty() ? appDir / "updates" : temp / "EQArtisansPrizeTracker";
}

// Playable races by the codes the catalog uses in recipes.req_race.
struct RaceOption {
    const char* code;
    const char* name;
};
constexpr RaceOption kRaces[] = {
    {"BAR", "Barbarian"}, {"DEF", "Dark Elf"}, {"DRK", "Drakkin"},  {"DWF", "Dwarf"},
    {"ERU", "Erudite"},   {"FRG", "Froglok"},  {"GNM", "Gnome"},    {"HEF", "Half Elf"},
    {"HFL", "Halfling"},  {"HIE", "High Elf"}, {"HUM", "Human"},    {"IKS", "Iksar"},
    {"OGR", "Ogre"},      {"TRL", "Troll"},    {"VAH", "Vah Shir"}, {"ELF", "Wood Elf"},
};

std::string DefaultEverQuestDir() {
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

} // namespace

MainWindow::MainWindow(fs::path appDir)
    : appDir_(std::move(appDir)),
      configPath_(appDir_ / AppConfig::DefaultPath()),
      iniPath_((appDir_ / "imgui_layout_v3.ini").string()) {}

void MainWindow::Initialize() {
    cfg_.Load(configPath_);
    if (cfg_.eqDirectory.empty()) {
        cfg_.eqDirectory = DefaultEverQuestDir();
    }
    lastSavedConfig_ = cfg_.Serialize();
    dashboardShown_ = cfg_.showDashboard ? 1.0f : 0.0f;
    lookupShown_ = cfg_.showLookup ? 1.0f : 0.0f;
    resultsShown_ = cfg_.showResults ? 1.0f : 0.0f;
    LoadDatabase();
    RefreshCharacterList();
    if (!cfg_.character.empty()) {
        LoadCharacter();
    }
    updater_.SetWakeCallback([] { glfwPostEmptyEvent(); });
    if (cfg_.checkForUpdates) {
        updater_.StartCheck(kAppVersion);
        updatePromptPending_ = true;
    }
}

void MainWindow::Shutdown() {
    cfg_.Save(configPath_);
}

fs::path MainWindow::DatabasePath() const {
    if (!cfg_.databasePath.empty()) {
        return fs::path(cfg_.databasePath);
    }
    return appDir_ / "data" / "eq_tradeskills.db";
}

void MainWindow::SetStatus(const std::string& text) {
    status_ = "[" + NowClock() + "] " + text;
}

void MainWindow::LoadDatabase() {
    const fs::path path = DatabasePath();
    if (!db_.Open(path)) {
        SetStatus("Database error: " + db_.LastError());
        return;
    }
    if (db_.CountRecipes() == 0) {
        const fs::path seed = appDir_ / "data" / "seed_sample.json";
        if (db_.ImportSeedJson(seed)) {
            SetStatus("Created a sample database from " + seed.filename().string() +
                      ". Run scripts/import_recipe_catalog.py for the full catalog.");
        } else {
            SetStatus("Database is empty and the sample seed failed: " + db_.LastError());
        }
    }
    if (!db_.LoadCatalog(catalog_)) {
        SetStatus("Could not load catalog: " + db_.LastError());
        return;
    }
    engine_.SetCatalog(&catalog_);
    expansions_ = engine_.Expansions();
    ++dataGeneration_;
    if (status_.empty()) {
        SetStatus("Loaded " + std::to_string(catalog_.recipes.size()) + " recipes from " + path.filename().string());
    }
}

void MainWindow::RefreshCharacterList() {
    characters_ = EQFileParser::FindCharacters(cfg_.eqDirectory);
    altCandidates_ = EQFileParser::FindAltCandidates(cfg_.eqDirectory, cfg_.character);
}

void MainWindow::LoadCharacter() {
    if (cfg_.character.empty() || cfg_.eqDirectory.empty()) {
        return;
    }
    if (booksCharacter_ != cfg_.character) {
        booksCharacter_ = cfg_.character;
        booksAnswered_.clear();
        missingBooksSeen_ = false;
        missingBooksPulseUntil_ = ImGui::GetTime() + 5.0;
    }
    // Alts: other characters on this server with an inventory file that are ticked in Settings.
    altCandidates_ = EQFileParser::FindAltCandidates(cfg_.eqDirectory, cfg_.character);
    std::vector<std::string> alts;
    for (const auto& name : altCandidates_) {
        if (cfg_.extraInventoryCharacters.count(name) > 0) {
            alts.push_back(name);
        }
    }
    character_ = EQFileParser::LoadCharacter(cfg_.eqDirectory, cfg_.character, alts);
    characterLoaded_ = true;
    if (logCharacter_ != cfg_.character) {
        logCharacter_ = cfg_.character;
        sessionLearned_.clear();
        sessionMade_.clear();
        guideStepsDone_.clear();
        guideStepToOpen_.clear();
        sessionPurchases_.clear();
        sessionGains_.clear();
    }
    // Purchases and gains stay in the bags until an inventory dump written after them is loaded.
    if (character_.hasInventory && (!sessionPurchases_.empty() || !sessionGains_.empty())) {
        std::error_code ec;
        const auto written = fs::last_write_time(EQFileParser::InventoryPath(cfg_.eqDirectory, cfg_.character), ec);
        if (!ec) {
            const auto dumpTime = std::chrono::clock_cast<std::chrono::system_clock>(written);
            std::erase_if(sessionPurchases_, [&](const SessionPurchase& p) { return p.when <= dumpTime; });
            std::erase_if(sessionGains_, [&](const SessionGain& g) { return g.when <= dumpTime; });
        }
    }
    if (!sessionPurchases_.empty() || !sessionGains_.empty()) {
        for (const auto& purchase : sessionPurchases_) {
            ApplyPurchase(purchase);
        }
        for (const auto& gain : sessionGains_) {
            ApplyGain(gain);
        }
        character_.RebuildHoldings();
    }
    // Recipes learned in game since the last recipe dump stay learned across reloads; once a
    // fresh dump lists one, the log copy is no longer needed.
    for (auto it = sessionLearned_.begin(); it != sessionLearned_.end();) {
        it = ApplyLearned(*it) ? std::next(it) : sessionLearned_.erase(it);
    }
    engine_.SetCharacter(&character_);
    ConfirmPendingSkillReadings();
    watcher_.Watch(cfg_.eqDirectory, cfg_.character, alts);
    if (logWatcher_.Path() != EQFileParser::LogPath(cfg_.eqDirectory, cfg_.character)) {
        RestartLogWatcher();
    }
    lastReload_ = NowClock();
    ++dataGeneration_;

    size_t learned = 0;
    for (const auto& [skill, list] : character_.learnedBySkill) {
        learned += list.size();
    }
    std::string text = "Loaded " + cfg_.character + ": " + std::to_string(learned) + " learned recipes";
    text += character_.hasInventory ? ", " + std::to_string(character_.inventory.size()) + " inventory stacks"
                                    : ", no inventory file (run /outputfile inventory)";
    if (!character_.altCharacters.empty()) {
        text += ", " + std::to_string(character_.altCharacters.size()) + " alt inventor" +
                (character_.altCharacters.size() == 1 ? "y" : "ies");
    }
    if (character_.hasRealEstate) {
        text += ", housing crates";
    }
    if (character_.hasGuildBank) {
        text += ", guild bank";
    }
    SetStatus(text);
}

void MainWindow::RestartLogWatcher() {
    if (cfg_.watchLog && !cfg_.character.empty() && !cfg_.eqDirectory.empty()) {
        logWatcher_.Start(EQFileParser::LogPath(cfg_.eqDirectory, cfg_.character));
    } else {
        logWatcher_.Stop();
    }
}

bool MainWindow::ApplyLearned(int recipeId) {
    const auto recipe = catalog_.recipes.find(recipeId);
    const Tradeskill* skill = recipe == catalog_.recipes.end() ? nullptr : catalog_.FindTradeskill(recipe->second.tradeskillId);
    if (!skill) {
        return false;
    }
    auto& list = character_.learnedBySkill[skill->name];
    const std::string key = NormalizeName(recipe->second.name);
    for (const auto& learned : list) {
        if (learned.id == recipeId || NormalizeName(learned.name) == key) {
            return false;
        }
    }
    list.push_back(LearnedRecipe{recipeId, recipe->second.name});
    return true;
}

void MainWindow::ApplyPurchase(const SessionPurchase& purchase) {
    character_.inventory.push_back(
        InventoryEntry{"Bought (EverQuest log)", purchase.itemName, purchase.itemId, purchase.count, InventoryBucket::Inventory});
}

void MainWindow::ApplyGain(const SessionGain& gain) {
    character_.inventory.push_back(
        InventoryEntry{gain.how + " (EverQuest log)", gain.itemName, gain.itemId, gain.count, InventoryBucket::Inventory});
}

void MainWindow::PollLog() {
    if (!characterLoaded_ || !cfg_.watchLog) {
        return;
    }
    std::string learnedNames;
    std::string boughtNames;
    std::string gainedNames;
    std::string skillNotes;
    bool changed = false;
    bool bought = false;
    bool gotItems = false;
    bool countsStale = false; // Recipes learned in this batch are not in the engine's counts yet.
    for (const auto& event : logWatcher_.Poll(kReloadIntervalSeconds)) {
        if (event.kind == LogEvent::Kind::SkillUp) {
            const Tradeskill* skill = catalog_.FindTradeskillByName(event.name);
            if (!skill || event.count <= skill->baseCap || event.count > skill->maxCap) {
                continue; // Only post-cap values say anything about the recipe curve.
            }
            if (countsStale) {
                engine_.SetCharacter(&character_);
                countsStale = false;
            }
            SaveSkillReading(*skill, event.count, true);
            skillNotes += (skillNotes.empty() ? "" : ", ") + skill->name + " " + std::to_string(event.count);
            continue;
        }
        if (event.kind == LogEvent::Kind::Fashioned) {
            ++sessionMade_[NormalizeName(event.name)];
            continue;
        }
        if (event.kind == LogEvent::Kind::Purchased) {
            const int itemId = engine_.ResolveItemByName(event.name, &plan_);
            if (itemId == 0) {
                continue;
            }
            SessionPurchase purchase{itemId, catalog_.ItemName(itemId), event.count, event.merchant, event.priceCp,
                                     std::chrono::system_clock::now()};
            if (purchase.itemName.empty()) {
                purchase.itemName = event.name;
            }
            ApplyPurchase(purchase);
            sessionPurchases_.push_back(std::move(purchase));
            bought = true;
            boughtNames += (boughtNames.empty() ? "" : ", ") + std::to_string(event.count) + " " + event.name;
            continue;
        }
        if (event.kind == LogEvent::Kind::Looted || event.kind == LogEvent::Kind::Foraged ||
            event.kind == LogEvent::Kind::Fished || event.kind == LogEvent::Kind::PickedUp) {
            const int itemId = engine_.ResolveItemByName(event.name, &plan_);
            if (itemId == 0) {
                continue; // Not a tradeskill item the catalog knows.
            }
            const char* how = event.kind == LogEvent::Kind::Looted    ? "Looted"
                              : event.kind == LogEvent::Kind::Foraged ? "Foraged"
                              : event.kind == LogEvent::Kind::Fished  ? "Fished"
                                                                      : "Picked up";
            SessionGain gain{itemId, catalog_.ItemName(itemId), event.count, how, std::chrono::system_clock::now()};
            if (gain.itemName.empty()) {
                gain.itemName = event.name;
            }
            ApplyGain(gain);
            sessionGains_.push_back(std::move(gain));
            gotItems = true;
            gainedNames += (gainedNames.empty() ? "" : ", ") + std::to_string(event.count) + " " + event.name;
            continue;
        }
        std::set<int> preferred(cfg_.queuedRecipes.begin(), cfg_.queuedRecipes.end());
        for (const auto& [id, qty] : cfg_.craftQueue) {
            preferred.insert(id);
        }
        if (selectedRecipe_ != 0) {
            preferred.insert(selectedRecipe_);
        }
        const int id = engine_.ResolveLearnedRecipe(event.name, preferred);
        if (id == 0 || !ApplyLearned(id)) {
            continue;
        }
        sessionLearned_.insert(id);
        changed = true;
        countsStale = true;
        learnedNames += (learnedNames.empty() ? "" : ", ") + event.name;
    }
    if (bought || gotItems) {
        character_.RebuildHoldings();
    }
    if (changed || bought || gotItems) {
        engine_.SetCharacter(&character_);
        ++dataGeneration_;
    }
    if (changed) {
        SetStatus("Learned " + learnedNames + " (from the EverQuest log)");
    } else if (bought) {
        SetStatus("Bought " + boughtNames + " (from the EverQuest log); the shopping list is updated");
    } else if (gotItems) {
        SetStatus("Got " + gainedNames + " (from the EverQuest log); now counted as in your bags");
    } else if (!skillNotes.empty()) {
        SetStatus("Skill check from the EverQuest log: " + skillNotes);
    }
}

void MainWindow::SaveSkillReading(const Tradeskill& skill, int actual, bool fromLog) {
    SkillReading reading;
    reading.character = cfg_.character;
    reading.skill = skill.name;
    reading.actual = actual;
    reading.known = engine_.Progress(skill.id).knownCount;
    reading.when = std::chrono::duration_cast<std::chrono::seconds>(
                       std::chrono::system_clock::now().time_since_epoch()).count();
    reading.fromLog = fromLog;
    reading.pending = fromLog;
    RecordSkillReading(cfg_.skillReadings, std::move(reading));
}

void MainWindow::ConfirmPendingSkillReadings() {
    const auto mine = [&](const SkillReading& r) { return r.pending && r.character == cfg_.character; };
    if (std::none_of(cfg_.skillReadings.begin(), cfg_.skillReadings.end(), mine)) {
        return;
    }
    std::map<std::string, std::chrono::system_clock::time_point> dumpWritten;
    for (const auto& dump : EQFileParser::FindRecipeDumps(cfg_.eqDirectory, cfg_.character)) {
        std::error_code ec;
        const auto written = fs::last_write_time(dump.path, ec);
        if (!ec) {
            dumpWritten[dump.canonicalSkillName] = std::chrono::clock_cast<std::chrono::system_clock>(written);
        }
    }
    std::vector<SkillReading> confirmed;
    std::erase_if(cfg_.skillReadings, [&](const SkillReading& r) {
        if (!mine(r)) {
            return false;
        }
        const auto dump = dumpWritten.find(r.skill);
        if (dump == dumpWritten.end() ||
            dump->second < std::chrono::system_clock::time_point(std::chrono::seconds(r.when))) {
            return false;
        }
        const Tradeskill* skill = catalog_.FindTradeskillByName(r.skill);
        if (!skill) {
            return false;
        }
        SkillReading fresh = r;
        fresh.pending = false;
        fresh.known = engine_.Progress(skill->id).knownCount;
        confirmed.push_back(std::move(fresh));
        return true;
    });
    for (auto& reading : confirmed) {
        RecordSkillReading(cfg_.skillReadings, std::move(reading));
    }
}

int MainWindow::MadeThisSession(const Recipe& recipe) const {
    if (sessionMade_.empty()) {
        return 0;
    }
    auto it = sessionMade_.find(NormalizeName(catalog_.ItemName(recipe.outputItemId)));
    if (it == sessionMade_.end()) {
        it = sessionMade_.find(NormalizeName(recipe.name));
    }
    return it == sessionMade_.end() ? 0 : it->second;
}

void MainWindow::AutoSaveConfig() {
    const double now = ImGui::GetTime();
    if (now - lastConfigCheck_ < 3.0) {
        return;
    }
    lastConfigCheck_ = now;
    std::string current = cfg_.Serialize();
    if (current != lastSavedConfig_ && cfg_.Save(configPath_)) {
        lastSavedConfig_ = std::move(current);
    }
}

bool MainWindow::MissingBooksPulsing() const {
    if (Crafting() || missingBooksSeen_ || ImGui::GetTime() >= missingBooksPulseUntil_) {
        return false;
    }
    for (const MissingBook& b : missingBooks_) {
        if (!missingBooksPrizeOnly_ || b.prizeRecipes > 0) {
            return true;
        }
    }
    return false;
}

double MainWindow::IdleWaitSeconds() const {
    // Active animations and one-shot next-frame UI requests run at full refresh rate.
    if (dashboardShown_ != (cfg_.showDashboard ? 1.0f : 0.0f) ||
        resultsShown_ != (cfg_.showResults ? 1.0f : 0.0f) ||
        lookupShown_ != (cfg_.showLookup ? 1.0f : 0.0f)) {
        return 0.0;
    }
    if (MissingBooksPulsing() || updater_.GetState() == UpdateChecker::State::Downloading) {
        return 0.0;
    }
    if (openBookPopup_ || (updatePromptPending_ && !updater_.Busy()) || guideFocus_ || shoppingFocus_ ||
        shoppingSetOpen_ >= 0 || !guideStepToOpen_.empty()) {
        return 0.0;
    }

    double wait = (characterLoaded_ && (cfg_.autoReload || cfg_.watchLog)) ? 1.0 : 3.0;
    if (ImGui::GetIO().WantTextInput) {
        // Keep the text cursor blinking normally while a search/input box is focused.
        wait = std::min(wait, 0.45);
    }
    const double now = ImGui::GetTime();
    for (double copiedAt : {bookWaypointCopiedAt_, shoppingCopiedAt_}) {
        const double elapsed = now - copiedAt;
        if (elapsed >= 0.0 && elapsed < 5.0) {
            wait = std::min(wait, std::max(0.05, 5.0 - elapsed + 0.02));
        }
    }
    return wait;
}

std::string MainWindow::SaveExport(const std::string& kind, const std::string& content) {
    const fs::path dir = appDir_ / "exports";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string who = cfg_.character.empty() ? std::string("character") : cfg_.character;
    const fs::path file = dir / (who + "-" + kind + "-" + FileStamp() + ".csv");
    std::ofstream out(file, std::ios::binary);
    out << content;
    if (!out) {
        SetStatus("Could not write " + file.string());
        return {};
    }
    SetStatus("Saved " + file.string());
    return file.string();
}

bool MainWindow::IsSkillShown(const Tradeskill& skill) const {
    if (!RecipeEngine::IsSkillAvailable(skill, cfg_)) {
        return false;
    }
    if (cfg_.hideMaxed && engine_.Progress(skill.id).isMaxed) {
        return false;
    }
    return true;
}

std::string MainWindow::SkillName(int tradeskillId) const {
    const Tradeskill* skill = catalog_.FindTradeskill(tradeskillId);
    return skill ? skill->name : std::string();
}

std::vector<KnownRow> MainWindow::KnownRows() const {
    if (cfg_.selectedTradeskill != kAllTradeskills) {
        return engine_.KnownRecipes(cfg_.selectedTradeskill);
    }
    std::vector<KnownRow> rows;
    for (const auto& skill : catalog_.tradeskills) {
        if (IsSkillShown(skill)) {
            auto known = engine_.KnownRecipes(skill.id);
            rows.insert(rows.end(), known.begin(), known.end());
        }
    }
    return rows;
}

void MainWindow::DrawQuantityInput(const Recipe& recipe) {
    const int step = std::max(1, recipe.outputQuantity);
    const auto it = cfg_.craftQueue.find(recipe.id);
    int* value = nullptr;
    if (it != cfg_.craftQueue.end()) {
        value = &it->second;
    } else {
        // Not queued yet: the amount waits here until "Add to queue".
        if (pendingMakeRecipe_ != recipe.id) {
            pendingMakeRecipe_ = recipe.id;
            pendingMake_ = step;
        }
        value = &pendingMake_;
    }
    ImGui::PushID(recipe.id);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.0f);
    if (ImGui::InputInt("##qty", value, step, step * 10)) {
        *value = std::clamp(*value, 1, 100000);
    }
    if (recipe.outputQuantity > 1) {
        const long long combines = (it->second + recipe.outputQuantity - 1) / recipe.outputQuantity;
        ImGui::SetItemTooltip("%lld combine%s at %d per combine makes %lld.", combines, combines == 1 ? "" : "s",
                              recipe.outputQuantity, combines * recipe.outputQuantity);
    } else {
        ImGui::SetItemTooltip("How many to make.");
    }
    ImGui::PopID();
}

void MainWindow::MakeMax(const Recipe& recipe) {
    const int yield = std::max(1, recipe.outputQuantity);
    // Each run is a full trial plan, so keep the scan short; the Make box tops out at 100000 items.
    const int maxRuns = std::min(1000, 100000 / yield);
    const MakeCountReadout readout = engine_.CountInventoryRuns(recipe.id, cfg_, maxRuns, true);
    if (!readout.hasData) {
        SetStatus("No component list for " + recipe.name + ", so Max can't be worked out");
        return;
    }
    if (readout.runsFromStock == 0) {
        SetStatus("Max: you don't have the farmed materials for even one " + recipe.name + " (" +
                  std::to_string(readout.missingDropped) + " to farm)");
        return;
    }
    if (readout.capped) {
        SetStatus("Max: nothing farmed limits " + recipe.name + " (everything can be bought), so the amount "
                  "was left as is");
        return;
    }

    const int items = readout.runsFromStock * yield;
    if (const auto it = cfg_.craftQueue.find(recipe.id); it != cfg_.craftQueue.end()) {
        it->second = items;
    } else {
        pendingMakeRecipe_ = recipe.id;
        pendingMake_ = items;
        QueueAdd(recipe.id);
        guideOnQueue_ = true;
    }
    std::string message = "Max: " + std::to_string(items) + " x " + recipe.name + " (" +
                          std::to_string(readout.runsFromStock) + " combine" +
                          (readout.runsFromStock == 1 ? "" : "s") + ")";
    if (readout.needsVendor) {
        planSource_ = PlanSource::Queue;
        if (!shoppingOpen_) {
            shoppingSetOpen_ = 2;
        }
        shoppingOpen_ = true;
        shoppingFocus_ = true;
        message += "; vendor items are on the shopping list";
    }
    SetStatus(message);
}

bool MainWindow::InQueue(int recipeId) const {
    return Crafting() ? cfg_.craftQueue.count(recipeId) > 0 : cfg_.queuedRecipes.count(recipeId) > 0;
}

void MainWindow::QueueAdd(int recipeId) {
    if (!Crafting()) {
        cfg_.queuedRecipes.insert(recipeId);
        return;
    }
    const auto it = catalog_.recipes.find(recipeId);
    const int amount = pendingMakeRecipe_ == recipeId
                           ? pendingMake_
                           : (it == catalog_.recipes.end() ? 1 : std::max(1, it->second.outputQuantity));
    cfg_.craftQueue.emplace(recipeId, amount);
}

void MainWindow::QueueRemove(int recipeId) {
    if (Crafting()) {
        cfg_.craftQueue.erase(recipeId);
    } else {
        cfg_.queuedRecipes.erase(recipeId);
    }
}

void MainWindow::QueueClear() {
    if (Crafting()) {
        cfg_.craftQueue.clear();
    } else {
        cfg_.queuedRecipes.clear();
    }
}

size_t MainWindow::QueueSize() const {
    return Crafting() ? cfg_.craftQueue.size() : cfg_.queuedRecipes.size();
}

std::vector<int> MainWindow::QueuedIds() const {
    if (!Crafting()) {
        return {cfg_.queuedRecipes.begin(), cfg_.queuedRecipes.end()};
    }
    std::vector<int> ids;
    for (const auto& [id, count] : cfg_.craftQueue) {
        ids.push_back(id);
    }
    return ids;
}

RecipeEngine::Quantities MainWindow::QueueQuantities() const {
    return Crafting() ? RecipeEngine::Quantities(cfg_.craftQueue.begin(), cfg_.craftQueue.end())
                      : RecipeEngine::Quantities{};
}

void MainWindow::RefreshRowsIfNeeded() {
    std::ostringstream key;
    key << dataGeneration_ << '|' << cfg_.selectedTradeskill << '|' << cfg_.haveMaterialsOnly << cfg_.usesMyDrops
        << cfg_.pokOnly
        << cfg_.skipBugged << cfg_.skipUserSkipped << cfg_.includeBank << cfg_.includeSharedBank
        << cfg_.includeDepot << cfg_.includeHoard << cfg_.includeKeyring << cfg_.includeAlts << cfg_.includeRealEstate
        << cfg_.includeGuildBank << cfg_.isShaman << cfg_.isRogue << cfg_.isGnome << cfg_.race << '|'
        << cfg_.canCastEnchant
        << static_cast<int>(cfg_.subCombineMode) << static_cast<int>(cfg_.sourceFilter) << '|' << cfg_.minTrivial
        << '|' << cfg_.maxTrivial << '|' << cfg_.expansionFilter << '|' << cfg_.searchText << '|'
        << cfg_.userSkippedRecipes.size() << '|' << cfg_.craftBookRecipes << cfg_.hideMaxed << '|'
        << static_cast<int>(cfg_.appMode) << '|';
    for (const auto& [outId, recId] : cfg_.preferredSubRecipes) {
        key << outId << '=' << recId << ',';
    }
    if (key.str() == rowsKey_) {
        return;
    }
    rowsKey_ = key.str();
    auto rowsFor = [&](int skillId) {
        return Crafting() ? engine_.AllRecipes(skillId, cfg_) : engine_.UnknownRecipes(skillId, cfg_);
    };
    if (cfg_.selectedTradeskill == kAllTradeskills) {
        unknownRows_.clear();
        for (const auto& skill : catalog_.tradeskills) {
            if (IsSkillShown(skill)) {
                auto rows = rowsFor(skill.id);
                unknownRows_.insert(unknownRows_.end(), rows.begin(), rows.end());
            }
        }
    } else {
        unknownRows_ = rowsFor(cfg_.selectedTradeskill);
    }
    SortRows();
    knownRows_ = KnownRows();
    toolRows_ = engine_.Tools(cfg_.selectedTradeskill == kAllTradeskills ? 0 : cfg_.selectedTradeskill, cfg_);
}

void MainWindow::SortRows() {
    const int column = sortColumn_;
    const bool ascending = sortAscending_;
    auto statusRank = [](Craftability c) { return c == Craftability::ScribeBook ? -1 : static_cast<int>(c); };
    std::stable_sort(unknownRows_.begin(), unknownRows_.end(), [&](const RecipeRow& a, const RecipeRow& b) {
        int cmp = 0;
        switch (column) {
        case 0: cmp = a.recipe->name.compare(b.recipe->name); break;
        case 1: cmp = (a.recipe->trivial > b.recipe->trivial) - (a.recipe->trivial < b.recipe->trivial); break;
        case 2: cmp = statusRank(a.status) - statusRank(b.status); break;
        case 3: cmp = (a.missingCostCp > b.missingCostCp) - (a.missingCostCp < b.missingCostCp); break;
        case 4: cmp = a.recipe->container.compare(b.recipe->container); break;
        case 5:
            cmp = RecipeEngine::ExpansionRank(a.recipe->expansion) - RecipeEngine::ExpansionRank(b.recipe->expansion);
            break;
        case 6: cmp = SkillName(a.recipe->tradeskillId).compare(SkillName(b.recipe->tradeskillId)); break;
        default: break;
        }
        if (cmp == 0) {
            cmp = a.recipe->name.compare(b.recipe->name);
        }
        return ascending ? cmp < 0 : cmp > 0;
    });
}

std::vector<int> MainWindow::QueueOrder() const {
    std::vector<const Recipe*> recipes;
    for (int id : QueuedIds()) {
        const auto it = catalog_.recipes.find(id);
        if (it != catalog_.recipes.end() && (Crafting() || !engine_.IsKnown(id))) {
            recipes.push_back(&it->second);
        }
    }
    std::sort(recipes.begin(), recipes.end(), [&](const Recipe* a, const Recipe* b) {
        const Tradeskill* sa = catalog_.FindTradeskill(a->tradeskillId);
        const Tradeskill* sb = catalog_.FindTradeskill(b->tradeskillId);
        const std::string& na = sa ? sa->name : a->name;
        const std::string& nb = sb ? sb->name : b->name;
        return std::tie(na, a->trivial, a->name) < std::tie(nb, b->trivial, b->name);
    });
    std::vector<int> ids;
    for (const Recipe* r : recipes) {
        ids.push_back(r->id);
    }
    return cfg_.groupByContainer ? engine_.OrderByContainer(ids) : ids;
}

std::vector<int> MainWindow::PlanRecipeIds() const {
    if (planSource_ == PlanSource::Queue) {
        // Same order as the crafting guide, so both share owned items out the same way.
        std::vector<int> ids = QueueOrder();
        if (!Crafting() && cfg_.subCombineMode == SubCombineMode::Recursive) {
            // Already made as a sub-combine of another queued recipe; planning it again would buy twice.
            std::erase_if(ids, [&](int id) { return guides_.learnedInSteps.count(id) > 0; });
        }
        return ids;
    }
    std::vector<int> ids;
    const int limit = kPlanLimits[planLimitIndex_];
    for (const auto& row : unknownRows_) {
        if (limit > 0 && static_cast<int>(ids.size()) >= limit) {
            break;
        }
        if (row.status != Craftability::NoData) {
            ids.push_back(row.recipe->id);
        }
    }
    return ids;
}

void MainWindow::RefreshPlanIfNeeded() {
    const std::vector<int> ids = PlanRecipeIds();
    std::ostringstream key;
    const bool fromQueue = planSource_ == PlanSource::Queue;
    const RecipeEngine::Quantities wanted = fromQueue ? QueueQuantities() : RecipeEngine::Quantities{};
    key << rowsKey_ << '|' << static_cast<int>(planSource_) << '|' << cfg_.batchReservation << '|';
    for (int id : ids) {
        const auto q = wanted.find(id);
        key << id << 'x' << (q == wanted.end() ? 1 : q->second) << ',';
    }
    if (key.str() == planKey_) {
        return;
    }
    planKey_ = key.str();
    plan_ = engine_.BuildPlan(ids, cfg_, wanted);
    for (const auto& book : plan_.books) {
        if (!booksAnswered_.count(book.key)) {
            openBookPopup_ = true;
            break;
        }
    }
}

void MainWindow::DrawBookVendor(const BookNeed& book, bool fitText) {
    const ImVec2 size = fitText ? ImGui::CalcTextSize(book.vendor.c_str()) : ImVec2(0.0f, 0.0f);
    ImGui::PushID(book.key.c_str());
    if (ImGui::Selectable(book.vendor.c_str(), false, ImGuiSelectableFlags_None, size) && !book.loc.empty()) {
        CopyWaypoint(book.loc, book.vendor);
        bookWaypointCopied_ = "Copied \"/waypoint " + book.loc + "\" for " + book.vendor +
                              ". Paste it into EverQuest chat.";
        bookWaypointCopiedAt_ = ImGui::GetTime();
    }
    ImGui::PopID();
    if (book.loc.empty()) {
        ImGui::SetItemTooltip("No location known for %s", book.vendor.c_str());
    } else {
        ImGui::SetItemTooltip("Click to copy: /waypoint %s\nPaste it into EverQuest chat to get a marker to follow.",
                              book.loc.c_str());
    }
}

void MainWindow::DrawBookWaypointNote() {
    if (ImGui::GetTime() - bookWaypointCopiedAt_ < 5.0) {
        ImGui::TextColored(kGreen, "%s", bookWaypointCopied_.c_str());
    } else {
        ImGui::TextDisabled("Click a vendor name to copy its /waypoint.");
    }
}

void MainWindow::DrawBookList() {
    for (const auto& book : plan_.books) {
        ImGui::BulletText("%s", book.title.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("-");
        ImGui::SameLine();
        DrawBookVendor(book, true);
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::TextDisabled(", %s - teaches %zu recipe%s in this plan", BookZoneName(book.zone).c_str(),
                            book.recipeIds.size(), book.recipeIds.size() == 1 ? "" : "s");
        if (ImGui::BeginItemTooltip()) {
            for (int id : book.recipeIds) {
                const auto it = catalog_.recipes.find(id);
                ImGui::TextUnformatted(it == catalog_.recipes.end() ? std::to_string(id).c_str()
                                                                    : it->second.name.c_str());
            }
            ImGui::EndTooltip();
        }
    }
}

void MainWindow::DrawBookPopup() {
    constexpr const char* kPopup = "Buy these recipe books first";
    if (openBookPopup_) {
        openBookPopup_ = false;
        if (!plan_.books.empty()) {
            ImGui::OpenPopup(kPopup);
        }
    }
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    ImGui::TextUnformatted("These recipes can be learned by scribing a recipe book, so there is no need to craft them.");
    ImGui::TextUnformatted("Buy and scribe these books before crafting anything else:");
    ImGui::Spacing();
    DrawBookList();
    ImGui::Spacing();
    DrawBookWaypointNote();
    ImGui::TextColored(kYellow, "Scribe the books, then run /outputfile recipes in game.");
    ImGui::TextColored(kGrey, "Book recipes stay out of the shopping list either way.");
    ImGui::Spacing();
    if (ImGui::Button("I scribed them - reload recipes")) {
        RefreshCharacterList();
        LoadCharacter();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Continue without books")) {
        for (const auto& book : plan_.books) {
            booksAnswered_.insert(book.key);
        }
        SetStatus("Book recipes left out of the plan. See the Books tab in Results.");
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void MainWindow::DrawMissingBooks() {
    if (!missingBooksOpen_) {
        return;
    }

    const float font = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(font * 60.0f, font * 34.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(font * 36.0f, font * 16.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (!ImGui::Begin("Missing Recipe Books###missingBooks", &missingBooksOpen_,
                      ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        missingBooksOpen_ = false;
    }

    std::vector<const MissingBook*> shown;
    std::int64_t totalCp = 0;
    int unknownPrices = 0;
    int recipes = 0;
    int prizeRecipes = 0;
    for (const MissingBook& b : missingBooks_) {
        if ((missingBooksPrizeOnly_ && b.prizeRecipes == 0) || (missingBooksHideOwned_ && b.owned > 0)) {
            continue;
        }
        shown.push_back(&b);
        recipes += static_cast<int>(b.book.recipeIds.size());
        prizeRecipes += b.prizeRecipes;
        if (b.owned > 0) {
            continue;
        }
        if (b.priceCp > 0) {
            totalCp += b.priceCp;
        } else if (!b.isFree) {
            ++unknownPrices;
        }
    }

    ImGui::Checkbox("Only books that help Artisan's Prize", &missingBooksPrizeOnly_);
    ImGui::SetItemTooltip("Hide books whose unlearned recipes don't count toward the 350 post-cap points.");
    ImGui::SameLine();
    ImGui::Checkbox("Hide books I already own", &missingBooksHideOwned_);
    ImGui::SetItemTooltip("Owned books are in your bags, bank or depot but not scribed yet.");
    ImGui::SameLine();
    if (ImGui::Button(ui::WithIcon(Icon::Copy, "Copy list").c_str())) {
        std::ostringstream text;
        std::string vendor;
        for (const MissingBook* b : shown) {
            if (b->owned > 0) {
                continue;
            }
            if (b->book.vendor != vendor) {
                vendor = b->book.vendor;
                text << vendor << " (" << BookZoneName(b->book.zone) << ")";
                if (!b->book.loc.empty()) {
                    text << " /waypoint " << b->book.loc;
                }
                text << ":\n";
            }
            text << "  " << b->book.title << " - "
                 << (b->isFree ? std::string("Free")
                               : (b->priceCp > 0 ? FormatCopper(b->priceCp) : std::string("price unknown")))
                 << '\n';
        }
        ImGui::SetClipboardText(text.str().c_str());
        SetStatus("Missing book list copied to the clipboard");
    }
    ImGui::SameLine();
    if (ImGui::Button(ui::WithIcon(Icon::Refresh, "I scribed some - reload").c_str())) {
        RefreshCharacterList();
        LoadCharacter();
    }
    ImGui::SetItemTooltip("Scribe the books in game, run /outputfile recipes, then click this.");

    ImGui::AlignTextToFramePadding();
    ui::PushBold();
    ImGui::Text("%zu book%s", shown.size(), shown.size() == 1 ? "" : "s");
    ui::PopBold();
    ImGui::SameLine();
    ImGui::TextDisabled("teach %d recipe%s you don't know (%d count toward Artisan's Prize).  To buy:", recipes,
                        recipes == 1 ? "" : "s", prizeRecipes);
    ImGui::SameLine();
    ImGui::TextColored(kGold, "%s", FormatCopper(totalCp).c_str());
    if (unknownPrices > 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("+ %d with no known price", unknownPrices);
    }
    if (shown.empty()) {
        ImGui::TextDisabled(missingBooks_.empty() ? "You know every recipe taught by a recipe book."
                                                  : "Nothing left with these filters.");
        ImGui::End();
        return;
    }
    DrawBookWaypointNote();

    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    int markScribedBook = -1; // Index into `shown` of the row whose "Mark scribed" button was clicked.
    if (ImGui::BeginTable("missingBooks", 8, flags)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Book", ImGuiTableColumnFlags_WidthStretch, 2.2f);
        ImGui::TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("New recipes", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Price", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Vendor", ImGuiTableColumnFlags_WidthStretch, 1.3f);
        ImGui::TableSetupColumn("Location", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Scribed already?", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        for (size_t row = 0; row < shown.size(); ++row) {
            const MissingBook* b = shown[row];
            ImGui::PushID(b->book.key.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Selectable(b->book.title.c_str(), false,
                              ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap);
            if (ImGui::BeginItemTooltip()) {
                ImGui::TextUnformatted("Teaches:");
                for (int id : b->book.recipeIds) {
                    const Recipe& r = catalog_.recipes.at(id);
                    ImGui::TextColored(RecipeEngine::Qualifies(r) ? kGreen : kGrey, "  %s  (%s)", r.name.c_str(),
                                       TrivialText(r.trivial).c_str());
                }
                ImGui::TextDisabled("Green recipes count toward Artisan's Prize.");
                ImGui::EndTooltip();
            }
            ImGui::TableNextColumn();
            std::string skills;
            for (int id : b->tradeskillIds) {
                if (const Tradeskill* s = catalog_.FindTradeskill(id)) {
                    skills += (skills.empty() ? "" : ", ") + s->name;
                }
            }
            ImGui::TextUnformatted(skills.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%zu", b->book.recipeIds.size());
            if (b->prizeRecipes != static_cast<int>(b->book.recipeIds.size())) {
                ImGui::SameLine();
                ImGui::TextDisabled("(%d count)", b->prizeRecipes);
            }
            ImGui::TableNextColumn();
            if (b->isFree) {
                ImGui::TextUnformatted("Free");
            } else if (b->priceCp > 0) {
                ImGui::TextUnformatted(FormatCopper(b->priceCp).c_str());
            } else {
                ImGui::TextDisabled("unknown");
            }
            ImGui::TableNextColumn();
            DrawBookVendor(b->book, false);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(BookZoneName(b->book.zone).c_str());
            ImGui::TableNextColumn();
            if (b->owned > 0) {
                ImGui::TextColored(kGreen, "Owned - scribe it");
            } else {
                ImGui::TextColored(kYellow, "Buy");
            }
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Mark scribed")) {
                markScribedBook = static_cast<int>(row);
            }
            ImGui::SetItemTooltip("Already scribed this book in game? Click to count its recipes as learned.\n"
                                  "This lasts until you run /outputfile recipes (or restart the app), so use that\n"
                                  "for the real list.");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (markScribedBook >= 0) {
        const MissingBook& b = *shown[static_cast<size_t>(markScribedBook)];
        int marked = 0;
        for (int id : b.book.recipeIds) {
            if (ApplyLearned(id)) {
                sessionLearned_.insert(id);
                ++marked;
            }
        }
        engine_.SetCharacter(&character_);
        ++dataGeneration_;
        SetStatus("Marked " + b.book.title + " as scribed (" + std::to_string(marked) + " recipe" +
                  (marked == 1 ? "" : "s") + "). Run /outputfile recipes in game to make it permanent.");
    }
    ImGui::End();
}

void MainWindow::Draw() {
    if (characterLoaded_ && cfg_.autoReload && watcher_.Poll(kReloadIntervalSeconds)) {
        LoadCharacter();
    }
    PollLog();

    RefreshRowsIfNeeded();
    RefreshGuidesIfNeeded();
    RefreshPlanIfNeeded();
    std::ostringstream booksKey;
    booksKey << dataGeneration_ << '|' << cfg_.isShaman << cfg_.isRogue << cfg_.isGnome << cfg_.race << '|'
             << cfg_.pokOnly;
    if (booksKey.str() != missingBooksKey_) {
        missingBooksKey_ = booksKey.str();
        missingBooks_ = engine_.MissingBooks(cfg_);
    }

    // Side bars shrink the viewport work area, so draw them before the dockspace.
    // Order matters: the dashboard spans the full height, results run under the
    // recipes and item lookup, and item lookup sits above results.
    DrawToolbar();
    DrawStatusBar();
    DrawEdgePanel("dashboard", "Dashboard", ImGuiDir_Left, cfg_.showDashboard, dashboardShown_, cfg_.dashboardWidth,
                  &MainWindow::DrawDashboard);
    DrawEdgePanel("results", "Results", ImGuiDir_Down, cfg_.showResults, resultsShown_, cfg_.resultsHeight,
                  &MainWindow::DrawResults);
    DrawEdgePanel("lookup", "Item Lookup", ImGuiDir_Right, cfg_.showLookup, lookupShown_, cfg_.lookupWidth,
                  &MainWindow::DrawItemLookup);

    const ImGuiID dockspaceId = ImGui::GetID("MainDockspace");
    if (!layoutChecked_) {
        layoutChecked_ = true;
        if (ImGui::DockBuilderGetNode(dockspaceId) == nullptr) {
            BuildDefaultLayout(dockspaceId);
        }
    }
    ImGui::DockSpaceOverViewport(dockspaceId, ImGui::GetMainViewport());

    DrawRecipes();
    DrawCraftGuide();
    DrawShoppingWindow();
    if (!Crafting()) {
        DrawMissingBooks();
        DrawBookPopup();
        DrawSkillReadingsWindow();
    }
    DrawUpdatePopup();

    AutoSaveConfig();
}

void MainWindow::BuildDefaultLayout(unsigned int dockspaceId) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, viewport->WorkSize);
    ImGui::DockBuilderDockWindow(kRecipesWindow, dockspaceId);
    ImGui::DockBuilderFinish(dockspaceId);
}

void MainWindow::DrawToolbar() {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float padY = style.FramePadding.y + 4.0f;
    const float height = ImGui::GetFrameHeight() + padY * 2.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(style.WindowPadding.x, padY));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_TitleBg));
    const bool open = ImGui::BeginViewportSideBar("##toolbar", ImGui::GetMainViewport(), ImGuiDir_Up, height,
                                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    if (!open) {
        ImGui::End();
        return;
    }

    // Title, vertically centred against the frame-height widgets.
    ui::PushBold(1.15f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(kGold, "Artisan's Prize");
    ui::PopBold();
    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 1.5f);

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, style.ItemSpacing.y));
    if (ui::ToggleButton("Crafting mode", Crafting())) {
        cfg_.appMode = AppMode::Crafting;
    }
    ImGui::SetItemTooltip("General crafting: pick any recipe, known or not, set how many to make, and get the\n"
                          "shopping list and crafting guide for that amount. Each mode keeps its own queue.");
    ImGui::SameLine();
    if (ui::ToggleButton("AP mode", !Crafting())) {
        cfg_.appMode = AppMode::Prize;
    }
    ImGui::SetItemTooltip("Artisan's Prize: find recipes you haven't made yet and learn them for skill points.");
    ImGui::PopStyleVar();
    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 1.5f);

    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Character");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 11.0f);
    if (ImGui::BeginCombo("##character", cfg_.character.empty() ? "Select..." : cfg_.character.c_str())) {
        for (const auto& name : characters_) {
            if (ImGui::Selectable(name.c_str(), name == cfg_.character)) {
                cfg_.character = name;
                cfg_.queuedRecipes.clear();
                LoadCharacter();
            }
        }
        if (characters_.empty()) {
            ImGui::TextDisabled("No dump files found. Set the EverQuest folder in Settings.");
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button(ui::WithIcon(Icon::Refresh, "Reload").c_str())) {
        RefreshCharacterList();
        LoadCharacter();
    }
    ImGui::SetItemTooltip("Re-read this character's recipe and inventory dumps.");
    ImGui::SameLine();
    ImGui::Checkbox("Auto-reload", &cfg_.autoReload);
    ImGui::SetItemTooltip("Check the dump files every 2 seconds and reload when EverQuest rewrites them.");
    ImGui::SameLine();
    if (ImGui::Checkbox("Watch log", &cfg_.watchLog)) {
        RestartLogWatcher();
    }
    if (ImGui::BeginItemTooltip()) {
        ImGui::TextUnformatted("Follow the EverQuest chat log (turn logging on in game with /log on).");
        ImGui::TextUnformatted("Recipes you learn are marked learned within a few seconds, without a new");
        ImGui::TextUnformatted("recipe dump, and each combine you make is counted in the Crafting Guide.");
        ImGui::TextUnformatted("Items you buy from merchants come off the shopping list straight away.");
        if (!sessionLearned_.empty()) {
            ImGui::TextColored(kGreen, "Learned from the log this session: %zu", sessionLearned_.size());
        }
        ImGui::EndTooltip();
    }

    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 1.5f);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
    InputString("##search", ui::WithIcon(Icon::Search, "Search recipes or components").c_str(), cfg_.searchText);
    ImGui::SetItemTooltip("Type a recipe, component or drop name.\n"
                          "Use a comma to match both words, ! to leave one out,\n"
                          "or OR to match either.");
    if (!Crafting()) {
        ImGui::SameLine();
        int bookCount = 0;
        for (const MissingBook& b : missingBooks_) {
            bookCount += !missingBooksPrizeOnly_ || b.prizeRecipes > 0 ? 1 : 0;
        }
        if (ui::BadgeButton(ui::WithIcon(Icon::Library, "Missing books").c_str(), bookCount, MissingBooksPulsing())) {
            missingBooksOpen_ = !missingBooksOpen_;
            missingBooksSeen_ = true;
        }
        if (bookCount > 0) {
            ImGui::SetItemTooltip("You're missing %d recipe book%s that teach recipes you haven't learned.\n"
                                  "Click to see them and where to buy them.",
                                  bookCount, bookCount == 1 ? "" : "s");
        } else {
            ImGui::SetItemTooltip("You have every recipe book you need.");
        }
    }

    // Settings, right-aligned.
    const std::string settingsLabel = ui::WithIcon(Icon::Settings, "Settings");
    const float settingsWidth = ImGui::CalcTextSize(settingsLabel.c_str()).x + style.FramePadding.x * 2.0f;
    SameLineRightAligned(settingsWidth);
    if (ui::TintedButton(settingsLabel.c_str(), kGold)) {
        ImGui::OpenPopup("settings");
    }
    ImGui::SetItemTooltip("EverQuest folder, class and race, storage and shopping options.");
    DrawSettingsPopup();
    ImGui::End();
}

void MainWindow::DrawSettingsPopup() {
    const float font = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(font * 50.0f, font * 24.0f));
    if (!ImGui::BeginPopup("settings")) {
        return;
    }

    struct Page {
        const char* name;
        void (MainWindow::*body)();
    };
    static const Page kPages[] = {
        {"General", &MainWindow::DrawGeneralSettings},
        {"Storage", &MainWindow::DrawStorageSettings},
        {"Alt inventories", &MainWindow::DrawAltSettings},
        {"Shopping and display", &MainWindow::DrawDisplaySettings},
        {"Updates", &MainWindow::DrawUpdateSettings},
    };
    constexpr int kPageCount = static_cast<int>(sizeof(kPages) / sizeof(kPages[0]));
    settingsPage_ = std::clamp(settingsPage_, 0, kPageCount - 1);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_TitleBg));
    ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.0f, 0.5f));
    if (ImGui::BeginChild("##settingsNav", ImVec2(font * 11.0f, 0.0f), ImGuiChildFlags_Borders)) {
        ImGui::TextDisabled("SETTINGS");
        ImGui::Spacing();
        for (int i = 0; i < kPageCount; ++i) {
            if (ImGui::Selectable(kPages[i].name, settingsPage_ == i, 0, ImVec2(0.0f, font * 1.7f))) {
                settingsPage_ = i;
            }
        }
        // Close button pinned to the bottom of the category list.
        const float closeHeight = ImGui::GetFrameHeight();
        const float bottomY = ImGui::GetWindowHeight() - closeHeight - ImGui::GetStyle().WindowPadding.y;
        if (bottomY > ImGui::GetCursorPosY()) {
            ImGui::SetCursorPosY(bottomY);
        }
        if (ui::TintedButton("Close", kGold, ImVec2(-FLT_MIN, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::SetItemTooltip("Close settings (Esc also works).");
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::SameLine();
    if (ImGui::BeginChild("##settingsPage", ImVec2(0.0f, 0.0f))) {
        ImGui::PushTextWrapPos(0.0f);
        (this->*kPages[settingsPage_].body)();
        ImGui::PopTextWrapPos();
    }
    ImGui::EndChild();
    ImGui::EndPopup();
}

void MainWindow::DrawGeneralSettings() {
    ui::Heading("EverQuest folder");
    ImGui::TextDisabled("Where /outputfile recipes and /outputfile inventory write their files.");
#ifdef _WIN32
    const std::string browse = ui::WithIcon(Icon::Folder, "Browse...");
    const float browseWidth = ImGui::CalcTextSize(browse.c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    ImGui::SetNextItemWidth(-(browseWidth + ImGui::GetStyle().ItemSpacing.x));
#else
    ImGui::SetNextItemWidth(-FLT_MIN);
#endif
    if (InputString("##eqdir", "C:/.../EverQuest", cfg_.eqDirectory)) {
        RefreshCharacterList();
    }
#ifdef _WIN32
    ImGui::SameLine();
    if (ImGui::Button(browse.c_str())) {
        const std::string chosen = BrowseForFolder(cfg_.eqDirectory);
        if (!chosen.empty()) {
            cfg_.eqDirectory = chosen;
            RefreshCharacterList();
        }
    }
#endif
    ImGui::TextDisabled("%zu character%s found", characters_.size(), characters_.size() == 1 ? "" : "s");

    ImGui::Spacing();
    ui::Heading("Class and race");
    ImGui::TextDisabled("Restricted skills only count when the matching toggle is on\n"
                        "or the character already knows recipes in them.");
    ImGui::Checkbox("Shaman (Alchemy)", &cfg_.isShaman);
    ImGui::SameLine();
    ImGui::Checkbox("Rogue (Poison)", &cfg_.isRogue);
    ImGui::SameLine();
    if (ImGui::Checkbox("Gnome (Tinkering)", &cfg_.isGnome)) {
        if (cfg_.isGnome) {
            cfg_.race = "GNM";
        } else if (cfg_.race == "GNM") {
            cfg_.race.clear();
        }
    }

    const char* raceName = "Not set";
    for (const auto& r : kRaces) {
        if (cfg_.race == r.code) {
            raceName = r.name;
        }
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Race");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0f);
    if (ImGui::BeginCombo("##race", raceName)) {
        if (ImGui::Selectable("Not set", cfg_.race.empty())) {
            cfg_.race.clear();
        }
        for (const auto& r : kRaces) {
            if (ImGui::Selectable(r.name, cfg_.race == r.code)) {
                cfg_.race = r.code;
                cfg_.isGnome = cfg_.race == "GNM";
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    HelpMarker("Hides cultural recipes only another race can make (for example the race-only robes in\n"
               "Tailoring). Not set: every race's recipes show, except Gnome-only ones (see Gnome).");
    OptionCheckbox("I can cast enchant spells", &cfg_.canCastEnchant,
                   "Plan Enchanter metal and clay enchantment spells/abilities (Enchant Silver, Enchant Clay, etc.)\n"
                   "from their unenchanted bars instead of marking the enchanted bar missing. Never changes 350 counts.\n"
                   "Not set: Enchanted Refined/Honed bars still plan the Refined/Honed bar to hand to an Enchanter.");
}

void MainWindow::DrawStorageSettings() {
    ui::Heading("Count items stored in");
    ImGui::TextDisabled("Storage that counts as owned. Items found there show on the Bank and Depot tabs.");
    ImGui::Checkbox("Bank", &cfg_.includeBank);
    ImGui::SameLine();
    ImGui::Checkbox("Shared bank", &cfg_.includeSharedBank);
    ImGui::SameLine();
    ImGui::Checkbox("Dragon's Hoard", &cfg_.includeHoard);
    ImGui::SameLine();
    ImGui::Checkbox("Depot", &cfg_.includeDepot);
    ImGui::SameLine();
    ImGui::Checkbox("Keyring tools", &cfg_.includeKeyring);
    ImGui::Checkbox("Housing crates", &cfg_.includeRealEstate);
    ImGui::SetItemTooltip("Items stored (not placed) on your housing plots, from /outputfile realestate on any\n"
                          "character of this server. Used after your bags, bank and depot.");
    ImGui::SameLine();
    ImGui::Checkbox("Guild bank", &cfg_.includeGuildBank);
    ImGui::SetItemTooltip("Items in the guild bank, from /outputfile guildbank. It belongs to the guild,\n"
                          "so it is used last, after alts. Off by default.");
    if (characterLoaded_) {
        std::string housing;
        for (const auto& name : character_.realEstateCharacters) {
            housing += (housing.empty() ? "" : ", ") + name;
        }
        ImGui::TextDisabled("Housing files (this server): %s   Guild bank file: %s",
                            housing.empty() ? "none" : housing.c_str(), character_.hasGuildBank ? "found" : "none");
    }
}

void MainWindow::DrawAltSettings() {
    ui::Heading("Alt inventories (backup)");
    ImGui::TextDisabled("Other characters on this server. Their bags, bank and depot are only used after\n"
                        "everything this character owns. Run /outputfile inventory on each alt.");
    ImGui::Checkbox("Use alt stock as backup", &cfg_.includeAlts);
    if (altCandidates_.empty()) {
        ImGui::TextDisabled("No other characters with an inventory file were found.");
    }
    for (const auto& alt : altCandidates_) {
        bool checked = cfg_.extraInventoryCharacters.count(alt) > 0;
        if (ImGui::Checkbox(alt.c_str(), &checked)) {
            if (checked) {
                cfg_.extraInventoryCharacters.insert(alt);
            } else {
                cfg_.extraInventoryCharacters.erase(alt);
            }
            LoadCharacter();
        }
    }
}

void MainWindow::DrawDisplaySettings() {
    ui::Heading("Shopping and display");
    OptionCheckbox("Have materials only", &cfg_.haveMaterialsOnly,
                   "Only show recipes you can combine right now. Returned tools need one copy.");
    OptionCheckbox("Uses my drops", &cfg_.usesMyDrops,
                   "Only show recipes that consume at least one non-vendor item you already own.");
    OptionCheckbox("PoK only", &cfg_.pokOnly,
                   "Only show recipes whose missing components are all sold in Plane of Knowledge, and "
                   "only shop at PoK vendors. Anything else moves to the Missing tab.");
    OptionCheckbox("Hide maxed skills", &cfg_.hideMaxed, "Hide tradeskills already at 350 (250 for Fishing).");
}

void MainWindow::DrawUpdateSettings() {
    using State = UpdateChecker::State;
    ui::Heading("Updates");
    ImGui::TextDisabled("You have version %s.", kAppVersion);
    ImGui::Checkbox("Check for updates on startup", &cfg_.checkForUpdates);
    ImGui::SameLine();
    ImGui::BeginDisabled(updater_.Busy());
    if (ImGui::Button(ui::WithIcon(Icon::Refresh, "Check now").c_str())) {
        updater_.StartCheck(kAppVersion);
        updatePromptPending_ = true;
    }
    ImGui::EndDisabled();

    switch (updater_.GetState()) {
    case State::Idle: break;
    case State::Checking: ImGui::TextDisabled("Checking GitHub..."); break;
    case State::UpToDate: ImGui::TextColored(kGreen, "You have the latest version."); break;
    case State::CheckFailed:
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
        ImGui::TextColored(kOrange, "Could not check for updates: %s", updater_.Error().c_str());
        ImGui::PopTextWrapPos();
        break;
    case State::UpdateAvailable:
    case State::Downloading:
    case State::Downloaded:
    case State::DownloadFailed:
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(kGold, "Version %s is available.", updater_.Release().version.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Show")) {
            updatePromptPending_ = true;
        }
        break;
    }
}

void MainWindow::DrawUpdatePopup() {
    using State = UpdateChecker::State;
    constexpr const char* kPopup = "Update available";
    const State state = updater_.GetState();
    if (updatePromptPending_ && !updater_.Busy()) {
        updatePromptPending_ = false;
        if (state != State::Idle && state != State::UpToDate && state != State::CheckFailed) {
            installAttempted_ = false;
            ImGui::OpenPopup(kPopup);
        }
    }

    const float font = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    const ReleaseInfo release = updater_.Release();
    const std::string title = "Version " + release.version + " is available";
    ui::Heading(title.c_str(), 1.2f);
    ImGui::TextDisabled("You have version %s.", kAppVersion);
    if (!release.notes.empty()) {
        ImGui::SeparatorText("What's new");
        if (ImGui::BeginChild("notes", ImVec2(font * 36.0f, font * 12.0f), ImGuiChildFlags_Borders)) {
            ImGui::TextWrapped("%s", release.notes.c_str());
        }
        ImGui::EndChild();
    }
    if (!release.pageUrl.empty()) {
        ImGui::TextLinkOpenURL("View the release on GitHub", release.pageUrl.c_str());
    }
    ImGui::Spacing();

    switch (state) {
    case State::Downloading: {
        const float progress = updater_.Progress();
        char overlay[32];
        if (progress >= 0.0f) {
            std::snprintf(overlay, sizeof(overlay), "%.0f%%", progress * 100.0f);
        } else {
            std::snprintf(overlay, sizeof(overlay), "Downloading...");
        }
        // A negative fraction draws an animated bar for downloads of unknown size.
        ImGui::ProgressBar(progress >= 0.0f ? progress : -static_cast<float>(ImGui::GetTime()),
                           ImVec2(font * 36.0f, 0.0f), overlay);
        if (ImGui::Button("Cancel")) {
            updater_.CancelDownload();
        }
        break;
    }
    case State::Downloaded: {
        const fs::path msi = updater_.InstallerPath();
        if (!installAttempted_) {
            installAttempted_ = true;
            if (LaunchInstaller(msi)) {
                cfg_.Save(configPath_);
                wantsQuit_ = true;
            }
        }
        if (wantsQuit_) {
            ImGui::TextUnformatted("Starting the installer. The app will close now.");
        } else {
            ImGui::PushTextWrapPos(font * 36.0f);
            ImGui::TextColored(kOrange, "Could not start the installer. Run it yourself from:\n%s",
                               msi.string().c_str());
            ImGui::PopTextWrapPos();
            if (ImGui::Button("Close")) {
                ImGui::CloseCurrentPopup();
            }
        }
        break;
    }
    case State::DownloadFailed:
        ImGui::PushTextWrapPos(font * 36.0f);
        ImGui::TextColored(kOrange, "Download failed: %s", updater_.Error().c_str());
        ImGui::PopTextWrapPos();
        if (!release.installerUrl.empty() && ui::PrimaryButton("Try again")) {
            updater_.StartDownload(UpdateDownloadDir(appDir_));
        }
        ImGui::SameLine();
        if (ImGui::Button("Not now")) {
            ImGui::CloseCurrentPopup();
        }
        break;
    default:
        if (release.installerUrl.empty()) {
            ImGui::TextColored(kYellow, "This release has no installer attached. Get it from the release page.");
            if (ImGui::Button("Close")) {
                ImGui::CloseCurrentPopup();
            }
            break;
        }
        ImGui::PushTextWrapPos(font * 36.0f);
        ImGui::TextDisabled("Do you want to download and install it now? The app closes while the installer runs. "
                            "Your settings, queue and layout are kept.");
        ImGui::PopTextWrapPos();
        if (ui::PrimaryButton(ui::WithIcon(Icon::Download, "Download and install").c_str())) {
            updater_.StartDownload(UpdateDownloadDir(appDir_));
        }
        ImGui::SameLine();
        if (ImGui::Button("Not now")) {
            ImGui::CloseCurrentPopup();
        }
        break;
    }
    ImGui::EndPopup();
}

void MainWindow::DrawStatusBar() {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float height = ImGui::GetTextLineHeight() + 12.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(style.WindowPadding.x, 6.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_TitleBg));
    const bool open = ImGui::BeginViewportSideBar("##statusbar", ImGui::GetMainViewport(), ImGuiDir_Down, height,
                                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    if (open) {
        ImGui::TextDisabled("%s", status_.c_str());

        std::string info = lastReload_.empty() ? std::string() : "Last load " + lastReload_ + "   |   ";
        info += std::to_string(catalog_.recipes.size()) + " recipes   |   " +
                std::to_string(catalog_.vendors.size()) + " vendors";
        SameLineRightAligned(ImGui::CalcTextSize(info.c_str()).x);
        ImGui::TextDisabled("%s", info.c_str());
    }
    ImGui::End();
}

void MainWindow::DrawEdgePanel(const char* id, const char* title, int dirValue, bool& open, float& shown,
                               float& size, void (MainWindow::*body)()) {
    const ImGuiDir dir = static_cast<ImGuiDir>(dirValue);
    const bool horizontal = dir == ImGuiDir_Down || dir == ImGuiDir_Up; // Size is a height.
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImGuiStyle& style = ImGui::GetStyle();
    const float font = ImGui::GetFontSize();

    const float viewportExtent = horizontal ? viewport->Size.y : viewport->Size.x;
    if (size <= 0.0f) {
        size = viewportExtent * (horizontal ? 0.38f : dir == ImGuiDir_Left ? 0.18f : 0.27f);
    }
    const float minSize = font * (horizontal ? 8.0f : 14.0f);
    const float maxSize = std::max(minSize, viewportExtent * (horizontal ? 0.7f : 0.45f));
    size = std::clamp(size, minSize, maxSize);

    // Ease toward the target at the same speed whatever the frame rate.
    const float target = open ? 1.0f : 0.0f;
    const float dt = std::min(ImGui::GetIO().DeltaTime, 0.05f);
    shown += (target - shown) * std::min(1.0f, dt * 12.0f);
    if (std::abs(target - shown) < 0.002f) {
        shown = target;
    }

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoSavedSettings;
    char name[64];

    // The tab on the window edge.
    const float tab = horizontal ? ImGui::GetFrameHeight() : font * 1.6f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_TitleBg));
    std::snprintf(name, sizeof(name), "##%sTab", id);
    if (ImGui::BeginViewportSideBar(name, viewport, dir, tab, flags)) {
        const ImVec2 pos = ImGui::GetWindowPos();
        const ImVec2 area = ImGui::GetWindowSize();
        ImGui::SetCursorScreenPos(pos);
        if (ImGui::InvisibleButton("toggle", area)) {
            open = !open;
        }
        const bool hovered = ImGui::IsItemHovered();
        ImGui::SetItemTooltip("%s %s", open ? "Hide" : "Show", title);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (hovered) {
            draw->AddRectFilled(pos, ImVec2(pos.x + area.x, pos.y + area.y), ImGui::GetColorU32(ImGuiCol_HeaderHovered));
        }
        const ImU32 color = ImGui::GetColorU32(hovered ? ImGuiCol_Text : ImGuiCol_TextDisabled);
        // The arrow points the way the panel moves on click.
        const ImGuiDir arrow = open ? dir : OppositeDir(dir);
        const float arrowSize = font * 0.7f;
        const ImVec2 text = ImGui::CalcTextSize(title);
        if (horizontal) {
            const float width = arrowSize + style.ItemInnerSpacing.x + text.x;
            const float x = pos.x + (area.x - width) * 0.5f;
            ImGui::RenderArrow(draw, ImVec2(x, pos.y + (area.y - arrowSize) * 0.5f), color, arrow, 0.7f);
            draw->AddText(ImVec2(x + arrowSize + style.ItemInnerSpacing.x, pos.y + (area.y - text.y) * 0.5f), color,
                          title);
        } else {
            const float top = pos.y + font * 0.6f;
            ImGui::RenderArrow(draw, ImVec2(pos.x + (area.x - arrowSize) * 0.5f, top), color, arrow, 0.7f);
            AddVerticalText(draw, ImVec2(pos.x + area.x * 0.5f, top + arrowSize + font * 0.6f + text.x * 0.5f), color,
                            title);
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();

    // The panel, slid in by `shown`. Its content keeps full size and is clipped, so it
    // glides toward the edge instead of squashing.
    const float extent = std::floor(size * shown);
    if (extent < 1.0f) {
        ImGui::PopStyleVar(2);
        return;
    }
    std::snprintf(name, sizeof(name), "##%sPanel", id);
    const bool visible = ImGui::BeginViewportSideBar(name, viewport, dir, extent, flags);
    ImGui::PopStyleVar(2);
    if (visible) {
        const ImVec2 pos = ImGui::GetWindowPos();
        const ImVec2 area = ImGui::GetWindowSize();
        const float grip = std::max(4.0f, font * 0.3f);
        ImVec2 gripPos = pos;
        ImVec2 gripSize = horizontal ? ImVec2(area.x, grip) : ImVec2(grip, area.y);
        ImVec2 bodyPos = horizontal ? ImVec2(pos.x, pos.y + grip) : ImVec2(pos.x + grip, pos.y);
        const ImVec2 bodySize = horizontal ? ImVec2(area.x, size - grip) : ImVec2(size - grip, area.y);
        if (dir == ImGuiDir_Left) {
            gripPos = ImVec2(pos.x + extent - grip, pos.y);
            bodyPos = ImVec2(pos.x + extent - size, pos.y);
        }

        ImGui::SetCursorScreenPos(bodyPos);
        if (ImGui::BeginChild("body", bodySize, ImGuiChildFlags_AlwaysUseWindowPadding)) {
            ui::Heading(title);
            (this->*body)();
        }
        ImGui::EndChild();

        ImGui::SetCursorScreenPos(gripPos);
        ImGui::InvisibleButton("resize", gripSize);
        const bool gripHot = ImGui::IsItemHovered() || ImGui::IsItemActive();
        if (gripHot) {
            ImGui::SetMouseCursor(horizontal ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_ResizeEW);
        }
        if (ImGui::IsItemActive() && shown >= 1.0f) {
            const ImVec2 delta = ImGui::GetIO().MouseDelta;
            size += dir == ImGuiDir_Left ? delta.x : dir == ImGuiDir_Right ? -delta.x : -delta.y;
            size = std::clamp(size, minSize, maxSize);
        }
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (gripHot) {
            draw->AddRectFilled(gripPos, ImVec2(gripPos.x + gripSize.x, gripPos.y + gripSize.y),
                                ImGui::GetColorU32(ImGui::IsItemActive() ? ImGuiCol_SeparatorActive
                                                                         : ImGuiCol_SeparatorHovered));
        } else {
            // A hairline on the edge that touches the recipes area.
            const float lineX = dir == ImGuiDir_Left ? gripPos.x + gripSize.x - 1.0f : gripPos.x;
            const ImVec2 a = horizontal ? ImVec2(gripPos.x, gripPos.y) : ImVec2(lineX, gripPos.y);
            const ImVec2 b = horizontal ? ImVec2(gripPos.x + gripSize.x, gripPos.y + 1.0f)
                                        : ImVec2(lineX + 1.0f, gripPos.y + gripSize.y);
            draw->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_Border));
        }
    }
    ImGui::End();
}

void MainWindow::DrawDashboard() {
    if (!Crafting()) {
        DrawPrizeSummary();
    }
    DrawSkillTable();
    ImGui::Spacing();
    ImGui::TextDisabled("Catalog: %s", catalog_.source.empty() ? "(none)" : catalog_.source.c_str());
}

void MainWindow::DrawPrizeSummary() {
    const int points = engine_.ArtisanPrizePoints(cfg_);
    const int shown = std::min(points, kArtisanPrizeCap);
    const float fraction = static_cast<float>(shown) / static_cast<float>(kArtisanPrizeCap);
    ImGui::TextDisabled("ARTISAN'S PRIZE");
    const float lineY = ImGui::GetCursorPosY();
    ui::PushBold(2.2f);
    ImGui::TextColored(kGold, "%d", shown);
    const float bigHeight = ImGui::GetTextLineHeight();
    ui::PopBold();
    ImGui::SameLine();
    ImGui::SetCursorPosY(lineY + bigHeight * 0.92f - ImGui::GetTextLineHeight());
    ImGui::TextDisabled("/ %d points", kArtisanPrizeCap);
    ui::ColoredProgress(fraction, points >= kArtisanPrizeCap ? kGreen : kGold, "", ImGui::GetFontSize() * 0.6f);
    if (points >= kArtisanPrizeCap) {
        ImGui::TextColored(kGreen, "Prize maxed. Extra points (%d) are not needed.", points - kArtisanPrizeCap);
    } else {
        ImGui::Text("%d post-cap points to go", kArtisanPrizeCap - points);
    }
    ImGui::TextDisabled("Augment strength: about %.0f%% of maximum", fraction * 100.0f);
    HelpMarker("The Artisan's Prize augment grows with your total post-cap tradeskill points and reaches full "
               "strength at 420. This preview assumes stats scale evenly with points.");
    ImGui::Spacing();
}

void MainWindow::DrawSkillTable() {
    ImGui::SeparatorText("Tradeskills");
    bool openSkillCheck = false;
    if (ImGui::BeginTable("skills", Crafting() ? 3 : 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthStretch, 1.1f);
        ImGui::TableSetupColumn("Level", ImGuiTableColumnFlags_WidthStretch, 1.1f);
        ImGui::TableSetupColumn("Known", ImGuiTableColumnFlags_WidthStretch, 0.5f);
        if (!Crafting()) {
            ImGui::TableSetupColumn("Next", ImGuiTableColumnFlags_WidthStretch, 0.4f);
            ImGui::TableSetupColumn("Game", ImGuiTableColumnFlags_WidthStretch, 0.55f);
        }
        ImGui::TableHeadersRow();
        if (!Crafting()) {
            ImGui::SetItemTooltip("Your real skill in game. Click a row's cell to type it in; skill-ups past the\n"
                                  "cap (300, Fishing 200) in the EverQuest log are saved automatically.\n"
                                  "Green: the app's estimate agrees. Orange: it is off by the number shown.");
        }
        for (const auto& skill : catalog_.tradeskills) {
            if (!IsSkillShown(skill)) {
                continue;
            }
            const SkillProgress p = engine_.Progress(skill.id);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(skill.id);
            if (ImGui::Selectable(skill.name.c_str(), cfg_.selectedTradeskill == skill.id,
                                  ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) {
                cfg_.selectedTradeskill = skill.id;
            }
            if (ImGui::BeginItemTooltip()) {
                if (const ProgressionCurve* curve = FindProgressionCurve(skill.name)) {
                    if (curve->IsFrontLoaded()) {
                        ImGui::Text("%s: %d known recipes (front loaded, ~%.1f per point after %d)",
                                    skill.name.c_str(), p.knownCount, curve->lateRecipesPerPoint,
                                    skill.baseCap + curve->frontPoints);
                    } else {
                        ImGui::Text("%s: %d known recipes (~%.1f per point)", skill.name.c_str(), p.knownCount,
                                    static_cast<double>(curve->recipesForMax) / kMaxPostCapPoints);
                    }
                    ImGui::TextDisabled("Estimated: the game does not publish this skill's recipe curve.");
                } else {
                    ImGui::Text("%s: %d known recipes (%d per point)", skill.name.c_str(), p.knownCount,
                                skill.recipesPerPoint);
                }
                ImGui::Text("%d more recipes to reach %d", p.recipesToMaxCap, skill.maxCap);
                ImGui::Text("Catalog: %d qualifying, %d not learned", p.catalogQualifying, p.catalogUnknown);
                ImGui::EndTooltip();
            }
            ImGui::PopID();
            ImGui::TableNextColumn();
            char level[32];
            std::snprintf(level, sizeof(level), "%d / %d", p.effectiveSkill, skill.maxCap);
            const float levelFraction =
                skill.maxCap > 0 ? static_cast<float>(p.effectiveSkill) / static_cast<float>(skill.maxCap) : 0.0f;
            ui::ColoredProgress(levelFraction, p.isMaxed ? kGreen : kAccent, level, ImGui::GetTextLineHeight());
            ImGui::TableNextColumn();
            ImGui::Text("%d", p.knownCount);
            if (Crafting()) {
                continue;
            }
            ImGui::TableNextColumn();
            if (p.isMaxed) {
                ImGui::TextColored(kGreen, "max");
            } else {
                ImGui::Text("%d", p.recipesToNextPoint);
            }

            ImGui::TableNextColumn();
            const SkillReading* last = nullptr;
            for (auto it = cfg_.skillReadings.rbegin(); it != cfg_.skillReadings.rend(); ++it) {
                if (it->character == cfg_.character && it->skill == skill.name) {
                    last = &*it;
                    break;
                }
            }
            std::string label = "set";
            ImVec4 color = kGrey;
            int predicted = 0;
            if (last && last->pending) {
                label = std::to_string(last->actual) + "?";
            } else if (last) {
                predicted = ComputeProgress(skill, last->known).effectiveSkill;
                const int diff = last->actual - predicted;
                label = std::to_string(last->actual);
                if (diff != 0) {
                    label += (diff > 0 ? " +" : " ") + std::to_string(diff);
                }
                color = diff == 0 ? kGreen : kOrange;
            }
            ImGui::PushID(skill.id);
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            if (ImGui::Selectable((label + "##game").c_str())) {
                skillCheckId_ = skill.id;
                skillCheckValue_ = last ? last->actual : p.effectiveSkill;
                openSkillCheck = true;
            }
            ImGui::PopStyleColor();
            ImGui::PopID();
            if (last && last->pending) {
                ImGui::SetItemTooltip("%s reached %d in game (from the log, %s).\nWaiting for /outputfile recipes so "
                                      "the known count is exact\n(recipe books teach recipes without a log line).\n"
                                      "Click to type a value instead.",
                                      skill.name.c_str(), last->actual, DateText(last->when).c_str());
            } else if (last) {
                ImGui::SetItemTooltip("In game %d with %d known recipes (%s, %s).\nThe app's curve gives %d at that "
                                      "count.%s\nClick to enter a new value.",
                                      last->actual, last->known, last->fromLog ? "from the log" : "typed in",
                                      DateText(last->when).c_str(), predicted,
                                      last->actual == predicted ? "" : " The estimate is off for this skill.");
            } else {
                ImGui::SetItemTooltip("Click to type your real %s skill and check the app's estimate.",
                                      skill.name.c_str());
            }
        }
        ImGui::EndTable();
    }
    if (Crafting()) {
        return;
    }
    if (openSkillCheck) {
        ImGui::OpenPopup("skillcheck");
    }
    DrawSkillCheckPopup();
    if (!cfg_.skillReadings.empty() && ImGui::SmallButton("Skill checks...")) {
        skillReadingsOpen_ = true;
    }
}

void MainWindow::DrawSkillCheckPopup() {
    if (!ImGui::BeginPopup("skillcheck")) {
        return;
    }
    const Tradeskill* skill = catalog_.FindTradeskill(skillCheckId_);
    if (!skill) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const SkillProgress p = engine_.Progress(skill->id);
    ui::Heading((skill->name + " in game").c_str());
    ImGui::TextDisabled("Type the value from the Skills window in EverQuest.\n"
                        "Reload fresh recipe dumps first so the known count is right.");
    ImGui::Text("Known recipes now: %d    The app estimates: %d", p.knownCount, p.effectiveSkill);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }
    const bool enter = ImGui::InputInt("##actual", &skillCheckValue_, 1, 5, ImGuiInputTextFlags_EnterReturnsTrue);
    skillCheckValue_ = std::clamp(skillCheckValue_, 0, skill->maxCap);
    const bool valid = skillCheckValue_ >= skill->baseCap;
    if (!valid) {
        ImGui::TextColored(kOrange, "Only %d to %d checks the recipe curve.", skill->baseCap, skill->maxCap);
    }
    ImGui::BeginDisabled(!valid);
    if (ui::PrimaryButton("Save") || (enter && valid)) {
        SaveSkillReading(*skill, skillCheckValue_, false);
        const int diff = skillCheckValue_ - p.effectiveSkill;
        SetStatus(diff == 0 ? skill->name + " matches the app's estimate (" + std::to_string(p.effectiveSkill) + ")"
                            : skill->name + " is " + std::to_string(skillCheckValue_) + " in game; the app estimates " +
                                  std::to_string(p.effectiveSkill) + ". Saved under Skill checks.");
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void MainWindow::DrawSkillReadingsWindow() {
    if (!skillReadingsOpen_) {
        return;
    }
    const float font = ImGui::GetFontSize();
    ImGui::SetNextWindowSize(ImVec2(font * 46.0f, font * 22.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Skill checks", &skillReadingsOpen_)) {
        ImGui::End();
        return;
    }
    struct Row {
        size_t index;
        const Tradeskill* skill;
        int predicted;
        KnownRange range;
    };
    std::vector<Row> rows;
    int matches = 0;
    int waiting = 0;
    for (size_t i = cfg_.skillReadings.size(); i-- > 0;) {
        const SkillReading& r = cfg_.skillReadings[i];
        const Tradeskill* skill = catalog_.FindTradeskillByName(r.skill);
        if (!skill) {
            continue;
        }
        const int predicted = ComputeProgress(*skill, r.known).effectiveSkill;
        waiting += r.pending ? 1 : 0;
        matches += !r.pending && predicted == r.actual ? 1 : 0;
        rows.push_back({i, skill, predicted, KnownRangeForSkill(*skill, r.actual)});
    }
    const int checked = static_cast<int>(rows.size()) - waiting;
    ImGui::TextWrapped("Real in-game skill next to the learned recipe count at that moment. When the app's "
                       "estimate is off, \"Curve expects\" shows the recipe counts the app links to that skill; "
                       "copy the list to tune kProgressionCurves (ROADMAP #25). Skill-ups from the log wait for "
                       "the next /outputfile recipes, because recipe books teach recipes without a log line.");
    ImGui::Text("%d checked, ", checked);
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::TextColored(matches == checked ? kGreen : kOrange, "%d match the estimate", matches);
    if (waiting > 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("(%d waiting for a recipe dump)", waiting);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(ui::WithIcon(Icon::Copy, "Copy").c_str())) {
        std::ostringstream text;
        text << "Character\tSkill\tIn game\tKnown\tApp says\tDiff\tCurve expects\tFrom\tDate\n";
        for (const Row& row : rows) {
            const SkillReading& r = cfg_.skillReadings[row.index];
            text << r.character << '\t' << r.skill << '\t' << r.actual << '\t' << r.known << '\t' << row.predicted
                 << '\t' << (r.actual - row.predicted) << '\t' << row.range.min << '-'
                 << (row.range.max < 0 ? std::string("up") : std::to_string(row.range.max)) << '\t'
                 << (r.pending ? "log (waiting)" : r.fromLog ? "log" : "typed") << '\t' << DateText(r.when) << '\n';
        }
        ImGui::SetClipboardText(text.str().c_str());
        SetStatus("Copied " + std::to_string(rows.size()) + " skill checks");
    }

    int removeIndex = -1;
    if (ImGui::BeginTable("readings", 9, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Borders |
                                             ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Character");
        ImGui::TableSetupColumn("Skill");
        ImGui::TableSetupColumn("In game");
        ImGui::TableSetupColumn("Known");
        ImGui::TableSetupColumn("App says");
        ImGui::TableSetupColumn("Curve expects");
        ImGui::TableSetupColumn("From");
        ImGui::TableSetupColumn("Date", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("##remove");
        ImGui::TableHeadersRow();
        for (const Row& row : rows) {
            const SkillReading& r = cfg_.skillReadings[row.index];
            const bool ok = r.actual == row.predicted;
            ImGui::PushID(static_cast<int>(row.index));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.character.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.skill.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%d", r.actual);
            ImGui::TableNextColumn();
            ImGui::Text("%d", r.known);
            ImGui::TableNextColumn();
            if (r.pending) {
                ImGui::TextDisabled("waiting");
                ImGui::SetItemTooltip("Run /outputfile recipes in game; the count is checked when the dump loads.");
            } else if (ok) {
                ImGui::TextColored(kGreen, "%d", row.predicted);
            } else {
                ImGui::TextColored(kOrange, "%d (%+d)", row.predicted, r.actual - row.predicted);
            }
            ImGui::TableNextColumn();
            if (row.range.max < 0) {
                ImGui::Text("%d+", row.range.min);
            } else {
                ImGui::Text("%d-%d", row.range.min, row.range.max);
            }
            ImGui::SetItemTooltip("Known recipe counts the app's curve links to %s %d.", r.skill.c_str(), r.actual);
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", r.pending ? "log (waiting)" : r.fromLog ? "log" : "typed");
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", DateText(r.when).c_str());
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("x")) {
                removeIndex = static_cast<int>(row.index);
            }
            ImGui::SetItemTooltip("Remove this reading");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (removeIndex >= 0) {
        cfg_.skillReadings.erase(cfg_.skillReadings.begin() + removeIndex);
    }
    ImGui::End();
}

void MainWindow::DrawRecipeLinks(const Recipe& recipe, bool withItemLink) {
    char url[160];
    bool any = false;
    if (recipe.eqtcItemId > 0) {
        std::snprintf(url, sizeof(url), "http://eqtraders.com/items/show_item.php?item=%d", recipe.eqtcItemId);
        ImGui::TextLinkOpenURL("EQTC", url);
        any = true;
    }
    if (recipe.zamRecipeId > 0) {
        if (any) {
            SameLineIfFits(ImGui::CalcTextSize("ZAM").x);
        }
        std::snprintf(url, sizeof(url), "https://everquest.allakhazam.com/db/recipe.html?recipe=%d",
                      recipe.zamRecipeId);
        ImGui::TextLinkOpenURL("ZAM", url);
        any = true;
    }
    // The finished item's EQResource page. Real EverQuest item ids are below 400,000; a few
    // catalog placeholders are far above that and have no page.
    if (withItemLink && recipe.outputItemId > 0 && recipe.outputItemId < 400000) {
        if (any) {
            SameLineIfFits(ImGui::CalcTextSize("EQResource").x);
        }
        std::snprintf(url, sizeof(url), "https://items.eqresource.com/items.php?id=%d", recipe.outputItemId);
        ImGui::TextLinkOpenURL("EQResource", url);
        ImGui::SetItemTooltip("Open the finished item on EQResource");
        any = true;
    }
    if (!any) {
        ImGui::TextDisabled("-");
    }
}

void MainWindow::DrawComponentTooltip(const Recipe& recipe) {
    ImGui::Text("%s (trivial %s, %s)", recipe.name.c_str(), TrivialText(recipe.trivial).c_str(),
                recipe.container.empty() ? "no container listed" : recipe.container.c_str());
    if (!recipe.HasComponentData()) {
        ImGui::TextColored(kGrey, "No component data in the catalog for this recipe.");
        return;
    }
    for (const auto& comp : recipe.components) {
        const int have = engine_.Available(comp.itemId, cfg_);
        const int need = comp.isReturned ? 1 : comp.quantity;
        const ImVec4 color = have >= need ? kGreen : (engine_.BestOffer(comp.itemId, cfg_) ? kYellow : kOrange);
        ImGui::TextColored(color, "%d x %s%s  (have %d)", comp.quantity, comp.itemName.c_str(),
                           comp.isReturned ? " [returned]" : "", have);
    }
}

void MainWindow::DrawRecipes() {
    if (!ImGui::Begin(kRecipesWindow)) {
        ImGui::End();
        return;
    }
    const Tradeskill* skill = catalog_.FindTradeskill(cfg_.selectedTradeskill);

    ui::PushBold(1.25f);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
    const bool allSkills = cfg_.selectedTradeskill == kAllTradeskills;
    const bool skillComboOpen =
        ImGui::BeginCombo("##tradeskill", skill ? skill->name.c_str() : (allSkills ? "All tradeskills" : "Select skill"));
    ui::PopBold();
    if (skillComboOpen) {
        if (ImGui::Selectable("All tradeskills", allSkills)) {
            cfg_.selectedTradeskill = kAllTradeskills;
        }
        ImGui::Separator();
        for (const auto& t : catalog_.tradeskills) {
            if (!IsSkillShown(t)) {
                continue;
            }
            if (ImGui::Selectable(t.name.c_str(), t.id == cfg_.selectedTradeskill)) {
                cfg_.selectedTradeskill = t.id;
            }
        }
        ImGui::EndCombo();
    }

    if (skill) {
        const SkillProgress p = engine_.Progress(skill->id);
        ImGui::SameLine(0.0f, ImGui::GetFontSize());
        ImGui::AlignTextToFramePadding();
        ImGui::Text("Skill %d / %d", p.effectiveSkill, skill->maxCap);
        ImGui::SameLine(0.0f, ImGui::GetFontSize());
        ImGui::TextDisabled("Known");
        ImGui::SameLine();
        ImGui::Text("%d", p.knownCount);
    }
    if (skill && !Crafting()) {
        const SkillProgress p = engine_.Progress(skill->id);
        ImGui::SameLine(0.0f, ImGui::GetFontSize());
        ImGui::TextDisabled("Not learned");
        ImGui::SameLine();
        ImGui::Text("%d", p.catalogUnknown);

        const float fraction = static_cast<float>(p.postCapPoints) / static_cast<float>(kMaxPostCapPoints);
        char overlay[96];
        std::snprintf(overlay, sizeof(overlay), "%d / %d post-cap points   |   %d recipes to next point",
                      p.postCapPoints, kMaxPostCapPoints, p.recipesToNextPoint);
        ui::ColoredProgress(fraction, kGold, overlay);
    }

    // Filters.
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Expansion");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0f);
    if (ImGui::BeginCombo("##expansion", cfg_.expansionFilter.empty() ? "All" : cfg_.expansionFilter.c_str())) {
        if (ImGui::Selectable("All", cfg_.expansionFilter.empty())) {
            cfg_.expansionFilter.clear();
        }
        for (const auto& e : expansions_) {
            if (ImGui::Selectable(e.c_str(), e == cfg_.expansionFilter)) {
                cfg_.expansionFilter = e;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(0.0f, ImGui::GetFontSize());
    ImGui::TextDisabled("Trivial");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
    ImGui::DragIntRange2("##trivial", &cfg_.minTrivial, &cfg_.maxTrivial, 1.0f, 0, 1000);
    ImGui::SetItemTooltip("Drag or double-click to type the lowest and highest trivial to show.");
    ImGui::SameLine(0.0f, ImGui::GetFontSize());
    ImGui::TextDisabled("Source");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.5f);
    const char* sources[] = {"Any", "Recipe books", "Freebie NPCs"};
    int source = static_cast<int>(cfg_.sourceFilter);
    if (ImGui::Combo("##source", &source, sources, IM_ARRAYSIZE(sources))) {
        cfg_.sourceFilter = static_cast<RecipeSourceFilter>(source);
    }
    ImGui::SetItemTooltip("Recipe books are scribed from PoK vendors. Freebie NPCs hand out recipes\n"
                          "(Crescent Reach, Abysmal Sea). Both are easy unknown recipes to pick up first.");
    ImGui::SameLine(0.0f, ImGui::GetFontSize());
    ImGui::Checkbox("Uses my drops", &cfg_.usesMyDrops);
    ImGui::SetItemTooltip("Only show recipes that consume at least one non-vendor item you already own -\n"
                          "ignores common merchant items such as Water Flask so you can clear bank clutter.");
    ImGui::SameLine(0.0f, ImGui::GetFontSize());
    if (ImGui::Button(ui::WithIcon(Icon::Filter, "Planning options").c_str())) {
        ImGui::OpenPopup("planningOptions");
    }
    if (ImGui::BeginPopup("planningOptions")) {
        ui::Heading("Planning options");
        bool recursive = cfg_.subCombineMode == SubCombineMode::Recursive;
        if (OptionCheckbox("Recursive sub-combines", &recursive,
                           "Components not sold anywhere are crafted from their own recipes, and those "
                           "ingredients are planned instead.")) {
            cfg_.subCombineMode = recursive ? SubCombineMode::Recursive : SubCombineMode::Direct;
        }
        OptionCheckbox("I can cast enchant spells", &cfg_.canCastEnchant,
                       "Plan Enchanter metal and clay enchantments (Enchant Silver, Enchant Clay, etc.) as an "
                       "Enchant step using the plain bar. Never changes 350 skill counts.\n"
                       "Not set: Enchanted Refined/Honed bars still plan the Refined/Honed bar to hand to an Enchanter.");
        OptionCheckbox("Batch reservation", &cfg_.batchReservation,
                       "An item you own is only used once across the whole plan. Turn off to check each "
                       "recipe against your full inventory.");
        ImGui::BeginDisabled(Crafting());
        OptionCheckbox("Craft book recipes", &cfg_.craftBookRecipes,
                       Crafting() ? "Crafting mode always crafts book recipes."
                                  : "Off: recipes taught by a recipe book show as 'Scribe book' and stay off the "
                                    "shopping list. Turn on to craft them anyway.");
        ImGui::EndDisabled();
        OptionCheckbox("Skip bugged", &cfg_.skipBugged, "Hide recipes the catalog flags as bugged.");
        OptionCheckbox("Skip skipped", &cfg_.skipUserSkipped, "Hide recipes you marked with Skip.");
        ImGui::EndPopup();
    }

    if (skill && !Crafting() && ImGui::CollapsingHeader("Recipe books and freebie NPCs")) {
        const auto reminders = engine_.Reminders(skill->id, cfg_);
        if (reminders.empty()) {
            ImGui::TextDisabled("No unscribed books or freebie recipes left for this skill.");
        }
        for (const auto& r : reminders) {
            std::string label = r.label;
            std::replace(label.begin(), label.end(), '_', ' ');
            ImGui::BulletText("%s %s - %d unknown recipe%s", r.isBook ? "Book:" : "Freebie:", label.c_str(),
                              r.unknownRecipes, r.unknownRecipes == 1 ? "" : "s");
        }
    }

    if (ImGui::BeginTabBar("recipeTabs")) {
        char unknownLabel[64];
        std::snprintf(unknownLabel, sizeof(unknownLabel), "%s (%zu)###unknown",
                      Crafting() ? "All recipes" : "Unknown", unknownRows_.size());
        if (ImGui::BeginTabItem(unknownLabel)) {
            DrawUnknownTable();
            ImGui::EndTabItem();
        }
        char knownLabel[64];
        std::snprintf(knownLabel, sizeof(knownLabel), "Known (%zu)###known", knownRows_.size());
        if (ImGui::BeginTabItem(knownLabel)) {
            DrawKnownTable();
            ImGui::EndTabItem();
        }
        char favoritesLabel[64];
        std::snprintf(favoritesLabel, sizeof(favoritesLabel), "Favorites (%zu)###favorites",
                      cfg_.favoriteRecipes.size());
        if (ImGui::BeginTabItem(favoritesLabel)) {
            DrawFavoritesTable();
            ImGui::EndTabItem();
        }
        char recentLabel[64];
        std::snprintf(recentLabel, sizeof(recentLabel), "Recent (%zu)###recent", cfg_.recentRecipes.size());
        if (ImGui::BeginTabItem(recentLabel)) {
            DrawRecentTable();
            ImGui::EndTabItem();
        }
        char toolsLabel[64];
        std::snprintf(toolsLabel, sizeof(toolsLabel), "Tools (%zu)###tools", toolRows_.size());
        if (ImGui::BeginTabItem(toolsLabel)) {
            DrawToolsTable();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void MainWindow::DrawUnknownTable() {
    if (ImGui::Button("Queue visible")) {
        const int limit = kPlanLimits[planLimitIndex_];
        int added = 0;
        for (const auto& row : unknownRows_) {
            if (limit > 0 && added >= limit) {
                break;
            }
            if (row.status != Craftability::NoData && !InQueue(row.recipe->id)) {
                QueueAdd(row.recipe->id);
                ++added;
            }
        }
        SetStatus("Queued " + std::to_string(added) + " recipes");
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 4.0f);
    ImGui::Combo("##limit", &planLimitIndex_, kPlanLimitLabels, IM_ARRAYSIZE(kPlanLimitLabels));
    ImGui::SetItemTooltip("How many visible recipes 'Queue visible' adds, and how many the 'Visible list' plan uses.");
    ImGui::SameLine();
    ImGui::BeginDisabled(unknownRows_.empty());
    if (ImGui::Button("Export CSV")) {
        SaveExport(Crafting() ? "recipes" : "unknown", engine_.UnknownCsv(unknownRows_));
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Save this list (with the current filters and sort) to exports\\ as a CSV file:\n"
                          "skill, name, trivial, expansion, source, missing cost, and EQTC/ZAM links.");
    const bool allSkills = cfg_.selectedTradeskill == kAllTradeskills;
    if (!Crafting()) {
        ImGui::SameLine();
        ImGui::BeginDisabled(allSkills);
        if (ui::PrimaryButton(ui::WithIcon(Icon::Add, "+1 Skill Point").c_str())) {
            const auto picked = engine_.SelectNextSkillPoint(cfg_.selectedTradeskill, cfg_);
            for (int id : picked) {
                cfg_.queuedRecipes.insert(id);
            }
            planSource_ = PlanSource::Queue;
            const Tradeskill* skill = catalog_.FindTradeskill(cfg_.selectedTradeskill);
            SetStatus(picked.empty()
                          ? std::string("Nothing to add: skill is maxed or no recipes with data match the filters")
                          : "Queued " + std::to_string(picked.size()) + " cheapest recipes for the next " +
                                (skill ? skill->name : std::string("skill")) + " point");
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip(allSkills ? "Pick a single tradeskill to use +1 Skill Point."
                                        : "Queue the cheapest unknown recipes (craftable now first, then cheapest to "
                                          "buy)\nneeded for the next post-cap point in the selected tradeskill.");

        auto queueScanButton = [&](const char* label, bool allowVendorBuys, const char* tooltip) {
            const float needed = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f +
                                 ImGui::GetStyle().ItemSpacing.x;
            if (ImGui::GetContentRegionAvail().x >= needed) {
                ImGui::SameLine();
            }
            if (ImGui::Button(label)) {
                const auto picked = engine_.SelectCraftableSet(cfg_.selectedTradeskill, cfg_, allowVendorBuys);
                for (int id : picked) {
                    cfg_.queuedRecipes.insert(id);
                }
                planSource_ = PlanSource::Queue;
                const Tradeskill* skill = catalog_.FindTradeskill(cfg_.selectedTradeskill);
                const std::string scope = allSkills ? "all available skills"
                                                    : (skill ? skill->name : std::string("selected skill"));
                SetStatus(picked.empty() ? "No additional craftable recipes found in " + scope
                                         : "Queued " + std::to_string(picked.size()) + " craftable recipe" +
                                               (picked.size() == 1 ? "" : "s") + " in " + scope);
            }
            ImGui::SetItemTooltip("%s", tooltip);
        };
        queueScanButton("Queue all I can make", false,
                        "Scan unknown recipes (easiest trivial first) and queue the largest set you can\n"
                        "combine right now from owned stock alone without double-counting shared items.");
        queueScanButton("Queue all I can make with vendor items", true,
                        "Scan unknown recipes (easiest trivial first) and queue the largest set you can\n"
                        "combine from owned stock plus vendor-sold items (respecting 'PoK only') without\n"
                        "double-counting shared drops.");
    }
    {
        const float clearWidth = ImGui::CalcTextSize("Clear queue").x + ImGui::GetFontSize() * 10.0f;
        if (ImGui::GetContentRegionAvail().x >= clearWidth) {
            ImGui::SameLine();
        }
    }
    ImGui::BeginDisabled(QueueSize() == 0);
    if (ui::DangerButton(ui::WithIcon(Icon::Delete, "Clear queue").c_str())) {
        QueueClear();
        SetStatus("Queue cleared");
    }
    ImGui::SameLine();
    if (ui::PrimaryButton("Crafting guide")) {
        OpenQueueGuide();
    }
    ImGui::SetItemTooltip("Step through every queued recipe, sub-combines included.");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%zu queued", QueueSize());
    const ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter |
                                  ImGuiTableFlags_BordersV | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY |
                                  ImGuiTableFlags_Hideable | ImGuiTableFlags_Reorderable;
    if (!ImGui::BeginTable("unknown", 11, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Q", ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthFixed, 0.0f, 99);
    ImGui::TableSetupColumn("Fav", ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthFixed, 0.0f, 96);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.0f, 0);
    ImGui::TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthFixed, 0.0f, 6);
    ImGui::TableSetupColumn("Trivial", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultSort, 0.0f, 1);
    ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 0.0f, 2);
    ImGui::TableSetupColumn("Missing cost", ImGuiTableColumnFlags_WidthFixed, 0.0f, 3);
    ImGui::TableSetupColumn("Container", ImGuiTableColumnFlags_WidthFixed, 0.0f, 4);
    ImGui::TableSetupColumn("Expansion", ImGuiTableColumnFlags_WidthFixed, 0.0f, 5);
    ImGui::TableSetupColumn("Links", ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthFixed, 0.0f, 98);
    ImGui::TableSetupColumn("Skip", ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_WidthFixed, 0.0f, 97);
    ImGui::TableSetColumnEnabled(3, allSkills);
    ImGui::TableHeadersRow();

    if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs()) {
        if (specs->SpecsDirty && specs->SpecsCount > 0) {
            sortColumn_ = static_cast<int>(specs->Specs[0].ColumnUserID);
            sortAscending_ = specs->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
            SortRows();
            specs->SpecsDirty = false;
        }
    }

    int skipRequest = 0;
    int unskipRequest = 0;
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(unknownRows_.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const RecipeRow& row = unknownRows_[static_cast<size_t>(i)];
            const Recipe& r = *row.recipe;
            ImGui::PushID(r.id);
            ImGui::TableNextRow();

            ImGui::TableNextColumn();
            bool queued = InQueue(r.id);
            if (ImGui::Checkbox("##q", &queued)) {
                if (queued) {
                    QueueAdd(r.id);
                } else {
                    QueueRemove(r.id);
                }
            }
            ImGui::TableNextColumn();
            FavoriteToggle(r.id);

            ImGui::TableNextColumn();
            if (ImGui::Selectable(r.name.c_str(), selectedRecipe_ == r.id, ImGuiSelectableFlags_AllowOverlap)) {
                OpenGuide(r.id);
            }
            if (ImGui::BeginItemTooltip()) {
                DrawComponentTooltip(r);
                ImGui::EndTooltip();
            }
            if (Crafting() && engine_.IsKnown(r.id)) {
                ImGui::SameLine();
                ui::Pill("learned", kGreen);
            }
            if (r.isCultural) {
                ImGui::SameLine();
                const std::string cultural = "cultural " + r.reqRace;
                ui::Pill(cultural.c_str(), kGrey);
            }

            if (ImGui::TableNextColumn()) {
                ImGui::TextUnformatted(SkillName(r.tradeskillId).c_str());
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(TrivialText(r.trivial).c_str());
            ImGui::TableNextColumn();
            ui::Pill(CraftabilityLabel(row.status), StatusColor(row.status));
            ImGui::TableNextColumn();
            if (row.status == Craftability::BuyMissing || row.missingCostCp > 0) {
                ImGui::TextUnformatted(FormatCopper(row.missingCostCp).c_str());
            } else {
                ImGui::TextDisabled("-");
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.container.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.expansion.c_str());
            ImGui::TableNextColumn();
            DrawRecipeLinks(r);
            ImGui::TableNextColumn();
            if (cfg_.userSkippedRecipes.count(r.id)) {
                if (ImGui::SmallButton("Unskip")) {
                    unskipRequest = r.id;
                }
            } else if (ImGui::SmallButton("Skip")) {
                skipRequest = r.id;
            }
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
    if (skipRequest != 0) {
        cfg_.userSkippedRecipes.insert(skipRequest);
        QueueRemove(skipRequest);
        SetStatus("Skipped recipe " + std::to_string(skipRequest) + ". Untick 'Skip skipped' to see it again.");
    }
    if (unskipRequest != 0) {
        cfg_.userSkippedRecipes.erase(unskipRequest);
        SetStatus("Recipe " + std::to_string(unskipRequest) + " is no longer skipped.");
    }
}

void MainWindow::DrawKnownTable() {
    const auto& rows = knownRows_;
    if (!characterLoaded_) {
        ImGui::TextDisabled("Select a character to see learned recipes.");
        return;
    }
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("known", 7, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Fav", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("ID", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Trivial", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Counts", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Catalog", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetColumnEnabled(3, cfg_.selectedTradeskill == kAllTradeskills);
    ImGui::TableHeadersRow();
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(rows.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const KnownRow& row = rows[static_cast<size_t>(i)];
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (row.recipe) {
                FavoriteToggle(row.recipe->id);
            }
            ImGui::TableNextColumn();
            ImGui::Text("%d", row.recipeId);
            ImGui::TableNextColumn();
            if (ImGui::Selectable(row.name.c_str(), row.recipe && selectedRecipe_ == row.recipe->id) && row.recipe) {
                OpenGuide(row.recipe->id);
            }
            if (ImGui::TableNextColumn()) {
                ImGui::TextUnformatted(SkillName(row.tradeskillId).c_str());
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.recipe ? TrivialText(row.recipe->trivial).c_str() : "?");
            ImGui::TableNextColumn();
            ImGui::TextColored(row.counts ? kGreen : kGrey, "%s", row.counts ? "yes" : "no");
            ImGui::TableNextColumn();
            if (!row.recipe) {
                ImGui::TextDisabled("not listed");
            } else if (row.recipe->isCultural) {
                ImGui::TextDisabled("cultural");
            } else {
                ImGui::TextDisabled("listed");
            }
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
}

void MainWindow::FavoriteToggle(int recipeId) {
    const bool favorite = cfg_.favoriteRecipes.count(recipeId) > 0;
    std::string label = ui::WithIcon(favorite ? Icon::StarFilled : Icon::Star, "##fav");
    if (label.rfind("##", 0) == 0) {
        label = (favorite ? "*" : "+") + label;
    }
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, favorite ? kGold : kGrey);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    if (ImGui::SmallButton(label.c_str())) {
        if (favorite) {
            cfg_.favoriteRecipes.erase(recipeId);
        } else {
            cfg_.favoriteRecipes.insert(recipeId);
        }
    }
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
    ImGui::SetItemTooltip(favorite ? "Remove from favorites" : "Add to favorites");
}

void MainWindow::DrawFavoritesTable() {
    std::vector<const Recipe*> favorites;
    for (int id : cfg_.favoriteRecipes) {
        const auto it = catalog_.recipes.find(id);
        if (it != catalog_.recipes.end()) {
            favorites.push_back(&it->second);
        }
    }
    if (favorites.empty()) {
        ImGui::TextDisabled("No favorites yet. Click the star next to a recipe in the Unknown or Known list.");
        return;
    }
    std::sort(favorites.begin(), favorites.end(), [&](const Recipe* a, const Recipe* b) {
        const std::string sa = SkillName(a->tradeskillId);
        const std::string sb = SkillName(b->tradeskillId);
        return std::tie(sa, a->trivial, a->name) < std::tie(sb, b->trivial, b->name);
    });
    DrawRecipeListTable("favorites", favorites);
}

void MainWindow::DrawRecentTable() {
    std::vector<const Recipe*> recent;
    for (int id : RecentOrder(cfg_.recentRecipes, static_cast<std::int64_t>(std::time(nullptr)))) {
        const auto it = catalog_.recipes.find(id);
        if (it != catalog_.recipes.end()) {
            recent.push_back(&it->second);
        }
    }
    if (recent.empty()) {
        ImGui::TextDisabled("Recipes you open show up here, most used and most recent first.");
        return;
    }
    if (ImGui::SmallButton("Clear")) {
        cfg_.recentRecipes.clear();
        return;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Ordered by how recently and how often you opened them.");
    DrawRecipeListTable("recent", recent);
}

void MainWindow::DrawToolsTable() {
    if (toolRows_.empty()) {
        ImGui::TextDisabled("No recipes in this skill and expansion use a tool.");
        return;
    }
    size_t missingCount = 0;
    for (const ToolRow& t : toolRows_) {
        missingCount += t.owned == 0 ? 1 : 0;
    }
    ImGui::Checkbox("Missing only", &toolsMissingOnly_);
    ImGui::SetItemTooltip("Only show tools you don't have in the storage counted under Settings.");
    ImGui::SameLine();
    ImGui::TextDisabled("%zu of %zu missing. Most used first; tools come back after each combine, so one is enough.",
                        missingCount, toolRows_.size());
    if (!characterLoaded_) {
        ImGui::TextColored(kOrange, "Select a character to see which tools you have.");
    }

    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("tools", 7, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Tool", ImGuiTableColumnFlags_WidthStretch, 2.0f);
    ImGui::TableSetupColumn("Used by", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Have", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Buy at", ImGuiTableColumnFlags_WidthStretch, 2.0f);
    ImGui::TableSetupColumn("Price", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Make or farm", ImGuiTableColumnFlags_WidthStretch, 2.0f);
    ImGui::TableSetupColumn("Links", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();
    for (const ToolRow& t : toolRows_) {
        if (toolsMissingOnly_ && t.owned > 0) {
            continue;
        }
        ImGui::PushID(t.itemId);
        ImGui::TableNextRow();

        ImGui::TableNextColumn();
        if (ImGui::Selectable(t.itemName.c_str(), lookupItem_ == t.itemId, ImGuiSelectableFlags_AllowOverlap)) {
            ShowInLookup(t.itemId, t.itemName);
        }
        ImGui::SetItemTooltip("Click to see every recipe that uses %s", t.itemName.c_str());

        ImGui::TableNextColumn();
        ImGui::Text("%d", t.recipeCount);
        ImGui::SetItemTooltip("Recipes in the selected skill and expansion that need it");

        ImGui::TableNextColumn();
        const ItemHoldings& h = t.holdings;
        if (t.owned > 0) {
            ImGui::TextColored(kGreen, "%d", t.owned);
        } else {
            ImGui::TextColored(kRed, "0");
        }
        const std::pair<const char*, int> buckets[] = {
            {"Inventory", h.inventory}, {"Keyring", h.keyring},     {"Bank", h.bank},
            {"Shared bank", h.sharedBank}, {"Dragon's Hoard", h.hoard}, {"Depot", h.depot},
            {"Real estate", h.realEstate}, {"Alts", h.alt},          {"Guild bank", h.guildBank},
        };
        if (std::any_of(std::begin(buckets), std::end(buckets), [](const auto& b) { return b.second > 0; }) &&
            ImGui::BeginItemTooltip()) {
            for (const auto& [name, count] : buckets) {
                if (count > 0) {
                    ImGui::Text("%s: %d", name, count);
                }
            }
            if (t.owned == 0) {
                ImGui::TextDisabled("Not in the storage counted under Settings.");
            }
            ImGui::EndTooltip();
        }

        ImGui::TableNextColumn();
        const ShoppingLine* best = t.vendors.empty() ? nullptr : &t.vendors.front();
        if (best) {
            char buyText[256];
            std::snprintf(buyText, sizeof(buyText), "%s (%s)", best->vendorName.c_str(), best->zoneShort.c_str());
            ImGui::PushStyleColor(ImGuiCol_Text, kYellow);
            if (ImGui::Selectable(buyText, false, ImGuiSelectableFlags_AllowOverlap) && !best->loc.empty()) {
                CopyWaypoint(best->loc, best->vendorName);
            }
            ImGui::PopStyleColor();
            if (ImGui::BeginItemTooltip()) {
                if (!best->loc.empty()) {
                    ImGui::TextColored(kGreen, "Click to copy: /waypoint %s", best->loc.c_str());
                } else {
                    ImGui::TextDisabled("No location known for this vendor.");
                }
                if (const char* route = FindZoneRoute(best->zoneShort)) {
                    ImGui::Text("How to get there: %s", route);
                }
                ImGui::Separator();
                ImGui::TextUnformatted("Sold by (PoK first):");
                for (const ShoppingLine& v : t.vendors) {
                    std::string text = v.vendorName + " - " + v.zoneFull + " - " +
                                       (v.isFree                ? std::string("Free")
                                        : v.priceEachCp > 0     ? FormatCopper(v.priceEachCp)
                                                                : std::string("price unknown"));
                    if (v.isLimited) {
                        text += " - limited stock";
                    }
                    if (!v.faction.empty()) {
                        text += " - needs " + v.faction + " faction";
                    }
                    ImGui::BulletText("%s", text.c_str());
                }
                ImGui::EndTooltip();
            }
            if (t.vendors.size() > 1) {
                ImGui::SameLine();
                ImGui::TextDisabled("+%zu", t.vendors.size() - 1);
            }
            if (!best->faction.empty()) {
                ImGui::SameLine();
                ui::Pill("Faction", kRed);
                ImGui::SetItemTooltip("Only sells to you at %s.", best->faction.c_str());
            }
        } else if (t.farmAction == "Vendor") {
            // The catalog only knows it is sold somewhere ("7 zones"), not by whom.
            ImGui::TextColored(kYellow, "Vendor: %s", t.farmZone.empty() ? "see ZAM" : t.farmZone.c_str());
            ImGui::SetItemTooltip("No vendor location in the catalog. Use the ZAM link to see who sells it.%s%s",
                                  t.farmMob.empty() ? "" : "\nSold by: ", t.farmMob.c_str());
        } else {
            ImGui::TextDisabled("not sold");
        }

        ImGui::TableNextColumn();
        if (!best) {
            ImGui::TextDisabled("-");
        } else if (best->isFree) {
            ImGui::TextColored(kGreen, "Free");
        } else if (best->priceEachCp > 0) {
            ImGui::TextUnformatted(FormatCopper(best->priceEachCp).c_str());
        } else {
            ImGui::TextDisabled("unknown");
        }

        ImGui::TableNextColumn();
        if (!t.makers.empty()) {
            const Recipe& maker = *t.makers.front();
            char makeText[256];
            std::snprintf(makeText, sizeof(makeText), "Make: %s %s", SkillName(maker.tradeskillId).c_str(),
                          TrivialText(maker.trivial).c_str());
            ImGui::PushStyleColor(ImGuiCol_Text, kCyan);
            if (ImGui::Selectable(makeText, selectedRecipe_ == maker.id, ImGuiSelectableFlags_AllowOverlap)) {
                OpenGuide(maker.id);
            }
            ImGui::PopStyleColor();
            if (ImGui::BeginItemTooltip()) {
                DrawComponentTooltip(maker);
                if (t.makers.size() > 1) {
                    ImGui::TextDisabled("%zu other recipes make it too (see Item Lookup).", t.makers.size() - 1);
                }
                ImGui::TextDisabled("Click to open the crafting guide.");
                ImGui::EndTooltip();
            }
            if (engine_.IsKnown(maker.id)) {
                ImGui::SameLine();
                ui::Pill("learned", kGreen);
            }
        } else if (!t.farmAction.empty() && t.farmAction != "Vendor") {
            ImGui::TextColored(kOrange, "%s%s%s", t.farmAction.c_str(), t.farmZone.empty() ? "" : ": ",
                               t.farmZone.c_str());
            if (!t.farmMob.empty()) {
                ImGui::SetItemTooltip("%s: %s", MobTooltipLabel(t.farmAction), t.farmMob.c_str());
            }
        } else {
            ImGui::TextDisabled("-");
        }

        ImGui::TableNextColumn();
        DrawZamItemLink(t.itemName, t.itemId, t.zamItemId);
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void MainWindow::DrawRecipeListTable(const char* tableId, const std::vector<const Recipe*>& recipes) {
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable(tableId, 9, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Fav", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Trivial", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Learned", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Missing cost", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Container", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("Links", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();
    for (const Recipe* r : recipes) {
        const RecipeRow row = engine_.Evaluate(*r, cfg_);
        ImGui::PushID(r->id);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        FavoriteToggle(r->id);
        ImGui::TableNextColumn();
        if (ImGui::Selectable(r->name.c_str(), selectedRecipe_ == r->id)) {
            OpenGuide(r->id);
        }
        if (ImGui::BeginItemTooltip()) {
            DrawComponentTooltip(*r);
            ImGui::EndTooltip();
        }
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(SkillName(r->tradeskillId).c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(TrivialText(r->trivial).c_str());
        ImGui::TableNextColumn();
        if (engine_.IsKnown(r->id)) {
            ImGui::TextColored(kGreen, "yes");
        } else {
            ImGui::TextDisabled("no");
        }
        ImGui::TableNextColumn();
        ui::Pill(CraftabilityLabel(row.status), StatusColor(row.status));
        ImGui::TableNextColumn();
        if (row.status == Craftability::BuyMissing || row.missingCostCp > 0) {
            ImGui::TextUnformatted(FormatCopper(row.missingCostCp).c_str());
        } else {
            ImGui::TextDisabled("-");
        }
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(r->container.c_str());
        ImGui::TableNextColumn();
        DrawRecipeLinks(*r);
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void MainWindow::ShowInLookup(int itemId, const std::string& name) {
    lookupItem_ = itemId;
    lookupText_ = name;
    lookupResults_ = engine_.SearchItems(lookupText_, 200);
    cfg_.showLookup = true;
}

void MainWindow::OpenGuide(int recipeId) {
    RecordRecentView(cfg_.recentRecipes, recipeId, static_cast<std::int64_t>(std::time(nullptr)));
    selectedRecipe_ = recipeId;
    guideOpen_ = true;
    guideFocus_ = true;
    guideOnQueue_ = false;
}

void MainWindow::OpenQueueGuide() {
    const auto& pages = guides_.pages;
    const bool onPage =
        std::any_of(pages.begin(), pages.end(), [&](const CraftGuide& g) { return g.recipe->id == selectedRecipe_; });
    if (!onPage) {
        selectedRecipe_ = pages.empty() ? 0 : pages.front().recipe->id;
    }
    guideOpen_ = true;
    guideFocus_ = true;
    guideOnQueue_ = true;
}

void MainWindow::RefreshGuidesIfNeeded() {
    const std::vector<int> ids = QueueOrder();
    const RecipeEngine::Quantities wanted = QueueQuantities();
    std::ostringstream key;
    key << rowsKey_ << '|' << cfg_.batchReservation << '|';
    for (int id : ids) {
        const auto q = wanted.find(id);
        key << id << 'x' << (q == wanted.end() ? 1 : q->second) << ',';
    }
    if (key.str() == guidesKey_) {
        return;
    }
    guidesKey_ = key.str();
    guides_ = engine_.BuildQueueGuides(ids, cfg_, wanted);
}

void MainWindow::DrawCraftGuide() {
    if (!guideOpen_) {
        return;
    }
    const auto& pages = guides_.pages;
    int page = -1;
    for (size_t i = 0; i < pages.size(); ++i) {
        if (pages[i].recipe->id == selectedRecipe_) {
            page = static_cast<int>(i);
        }
    }
    if (page < 0 && guideOnQueue_ && !pages.empty()) {
        // The recipe we were on left the queue (removed or learned): show the one that took its place.
        page = std::clamp(guidePage_, 0, static_cast<int>(pages.size()) - 1);
        selectedRecipe_ = pages[static_cast<size_t>(page)].recipe->id;
    }
    if (page >= 0) {
        guidePage_ = page;
        guideOnQueue_ = true;
    }

    const CraftGuide* guide = page >= 0 ? &pages[static_cast<size_t>(page)] : nullptr;
    if (!guide && catalog_.recipes.count(selectedRecipe_)) {
        const std::string key = rowsKey_ + '|' + std::to_string(selectedRecipe_);
        if (key != previewGuideKey_) {
            previewGuideKey_ = key;
            previewGuide_ = engine_.BuildCraftGuides({selectedRecipe_}, cfg_);
        }
        guide = previewGuide_.empty() ? nullptr : &previewGuide_.front();
    }

    char title[96];
    if (page >= 0) {
        std::snprintf(title, sizeof(title), "Crafting Guide  -  %d of %zu###craftGuide", page + 1, pages.size());
    } else {
        std::snprintf(title, sizeof(title), "Crafting Guide###craftGuide");
    }
    const float font = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(font * 54.0f, font * 40.0f), ImGuiCond_FirstUseEver);
    // Narrow enough to sit in a strip beside the game; everything inside wraps to fit.
    ImGui::SetNextWindowSizeConstraints(ImVec2(font * 16.0f, font * 10.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (guideFocus_) {
        ImGui::SetNextWindowFocus();
        guideFocus_ = false;
    }
    // Always its own OS window with a native title bar, so it can sit beside the game.
    ImGuiWindowClass windowClass;
    windowClass.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge;
    windowClass.ViewportFlagsOverrideClear = ImGuiViewportFlags_NoDecoration | ImGuiViewportFlags_NoTaskBarIcon;
    if (cfg_.guideOnTop) {
        windowClass.ViewportFlagsOverrideSet |= ImGuiViewportFlags_TopMost;
    } else {
        windowClass.ViewportFlagsOverrideClear |= ImGuiViewportFlags_TopMost;
    }
    ImGui::SetNextWindowClass(&windowClass);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool visible = ImGui::Begin(title, &guideOpen_,
                                      ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);
    ImGui::PopStyleVar(2);
    if (!visible) {
        ImGui::End();
        return;
    }
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        guideOpen_ = false;
    }
    ApplyGuideOnTop(ImGui::GetCurrentWindow());

    DrawGuidePager(page);
    ImGui::Separator();
    ImGui::Spacing();
    // The pager stays put; the recipe below scrolls as one piece, so a small window still reaches the steps.
    if (ImGui::BeginChild("guideBody", ImVec2(0.0f, 0.0f))) {
        ImGui::PushTextWrapPos(0.0f);
        DrawGuideBody(guide);
        ImGui::PopTextWrapPos();
    }
    ImGui::EndChild();
    ImGui::End();
}

void MainWindow::ApplyGuideOnTop(ImGuiWindow* guideWindow) {
    // The GLFW backend only reads ImGuiViewportFlags_TopMost when it creates an OS window,
    // so turning the option on or off while the guide is open is applied here directly.
    auto setOnTop = [](ImGuiViewport* viewport, bool onTop) {
        auto* window = static_cast<GLFWwindow*>(viewport->PlatformHandle);
        if (window && viewport != ImGui::GetMainViewport() &&
            (glfwGetWindowAttrib(window, GLFW_FLOATING) != 0) != onTop) {
            glfwSetWindowAttrib(window, GLFW_FLOATING, onTop ? GLFW_TRUE : GLFW_FALSE);
        }
    };
    setOnTop(guideWindow->Viewport, cfg_.guideOnTop);
    // Dropdowns that spill out of the guide get OS windows of their own; without this they
    // would open behind it. Tooltips are already kept on top by Dear ImGui.
    for (ImGuiViewport* viewport : ImGui::GetPlatformIO().Viewports) {
        const ImGuiWindow* owner = static_cast<ImGuiViewportP*>(viewport)->Window;
        if (owner && owner != guideWindow && owner->RootWindowPopupTree == guideWindow &&
            !(owner->Flags & ImGuiWindowFlags_Tooltip)) {
            setOnTop(viewport, cfg_.guideOnTop);
        }
    }
}

void MainWindow::DrawGuideBody(const CraftGuide* guide) {
    if (!guide) {
        const char* empty = "Every queued recipe is learned or comes from a recipe book. Nothing to craft.";
        if (QueueSize() == 0) {
            empty = Crafting() ? "Your queue is empty. Tick recipes in the All recipes list."
                               : "Your queue is empty. Tick recipes in the Unknown list or use +1 Skill Point.";
        }
        ImGui::TextDisabled("%s", empty);
        return;
    }
    const Recipe& r = *guide->recipe;
    DrawGuideHeader(*guide, InQueue(r.id));
    ImGui::Spacing();

    if (const auto host = guides_.learnedInSteps.find(r.id); host != guides_.learnedInSteps.end()) {
        const auto hostRecipe = catalog_.recipes.find(host->second);
        ImGui::TextColored(kCyan, "No page of its own: you learn it while making %s.",
                           hostRecipe == catalog_.recipes.end() ? "another queued recipe"
                                                                : hostRecipe->second.name.c_str());
        if (ImGui::Button("Go to that recipe")) {
            selectedRecipe_ = host->second;
            guideOnQueue_ = true;
        }
        return;
    }
    if (!Crafting() && engine_.IsKnown(r.id)) {
        ImGui::TextColored(kGreen, "You already know this recipe, so there is nothing to craft.");
        return;
    }
    if (guide->status == Craftability::ScribeBook) {
        std::string book = r.recipeBook;
        std::replace(book.begin(), book.end(), '_', ' ');
        ImGui::TextColored(kCyan, "Learned by scribing %s - no crafting needed.", book.c_str());
        ImGui::TextDisabled("Turn on 'Craft book recipes' in Planning options to craft it anyway.");
        return;
    }
    if (guide->status == Craftability::NoData) {
        ImGui::TextColored(kGrey, "The catalog has no component list for this recipe yet.");
        return;
    }
    if (guide->steps.size() > 1 && cfg_.subCombineMode == SubCombineMode::Direct) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(kYellow, "The shopping list leaves sub-combine ingredients out.");
        SameLineIfFits(ButtonWidth("Include them"));
        if (ImGui::SmallButton("Include them")) {
            cfg_.subCombineMode = SubCombineMode::Recursive;
        }
        ImGui::SetItemTooltip("Turns on Recursive sub-combines in Planning options.");
    }

    if (cfg_.guideTreeView) {
        ImGui::SeparatorText("Ingredient tree");
        ImGui::PushID(r.id);
        DrawGuideTree(*guide);
        ImGui::PopID();
        return;
    }

    char heading[64];
    std::snprintf(heading, sizeof(heading), "%zu step%s, in order", guide->steps.size(),
                  guide->steps.size() == 1 ? "" : "s");
    ImGui::SeparatorText(heading);
    ImGui::PushID(r.id);
    for (size_t i = 0; i < guide->steps.size(); ++i) {
        DrawGuideStep(guide->steps[i], static_cast<int>(i) + 1, static_cast<int>(guide->steps.size()), guide->steps);
    }
    ImGui::PopID();
}

void MainWindow::DrawGuidePager(int page) {
    const auto& pages = guides_.pages;
    const int count = static_cast<int>(pages.size());
    auto go = [&](int target) {
        guidePage_ = target;
        selectedRecipe_ = pages[static_cast<size_t>(target)].recipe->id;
        guideOnQueue_ = true;
    };
    const bool canPrev = page > 0;
    const bool canNext = count > 0 && page < count - 1;

    ImGui::BeginDisabled(!canPrev);
    if (ImGui::Button("<  Prev")) {
        go(page - 1);
    }
    ImGui::EndDisabled();
    char position[48];
    if (page >= 0) {
        std::snprintf(position, sizeof(position), "Recipe %d of %d", page + 1, count);
    } else {
        std::snprintf(position, sizeof(position), "%s", count > 0 ? "Not in the queue" : "Queue is empty");
    }
    SameLineIfFits(ImGui::CalcTextSize(position).x);
    ImGui::AlignTextToFramePadding();
    if (page >= 0) {
        ImGui::TextUnformatted(position);
    } else {
        ImGui::TextDisabled("%s", position);
    }
    SameLineIfFits(ButtonWidth("Next  >"));
    ImGui::BeginDisabled(!canNext);
    if (ImGui::Button("Next  >")) {
        go(page < 0 ? 0 : page + 1);
    }
    ImGui::EndDisabled();
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput) {
        if (canPrev && ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {
            go(page - 1);
        } else if (canNext && ImGui::IsKeyPressed(ImGuiKey_RightArrow)) {
            go(page < 0 ? 0 : page + 1);
        }
    }

    const float font = ImGui::GetFontSize();
    SameLineIfFits(font * 10.0f, font);
    ImGui::SetNextItemWidth(std::min(font * 16.0f, ImGui::GetContentRegionAvail().x));
    const char* jumpPreview = page >= 0 ? pages[static_cast<size_t>(page)].recipe->name.c_str() : "Jump to...";
    if (ImGui::BeginCombo("##jump", jumpPreview, ImGuiComboFlags_HeightLarge)) {
        for (int i = 0; i < count; ++i) {
            const CraftGuide& g = pages[static_cast<size_t>(i)];
            ImGui::PushID(i);
            char label[256];
            std::snprintf(label, sizeof(label), "%d. %s", i + 1, g.recipe->name.c_str());
            if (ImGui::Selectable(label, i == page, ImGuiSelectableFlags_AllowOverlap)) {
                go(i);
            }
            ImGui::SameLine();
            ImGui::TextColored(StatusColor(g.status), "%s", CraftabilityLabel(g.status));
            ImGui::PopID();
        }
        if (count == 0) {
            ImGui::TextDisabled("Nothing queued to craft.");
        }
        ImGui::EndCombo();
    }
    if (!guides_.bookRecipes.empty()) {
        const std::string pill = std::to_string(guides_.bookRecipes.size()) + " from books";
        SameLineIfFits(PillWidth(pill.c_str()));
        ui::Pill(pill.c_str(), kCyan);
        ImGui::SetItemTooltip("Queued recipes taught by a recipe book are scribed, not crafted, so they get no "
                              "page here. See the Books tab in Results.");
    }
    if (!guides_.learnedInSteps.empty()) {
        const std::string pill = std::to_string(guides_.learnedInSteps.size()) + " inside other recipes";
        SameLineIfFits(PillWidth(pill.c_str()));
        ui::Pill(pill.c_str(), kCyan);
        if (ImGui::BeginItemTooltip()) {
            ImGui::TextUnformatted("These queued recipes are sub-combines of other queued recipes.\n"
                                   "You learn them while working through those pages:");
            for (const auto& [id, host] : guides_.learnedInSteps) {
                ImGui::BulletText("%s  (in %s)", catalog_.recipes.at(id).name.c_str(),
                                  catalog_.recipes.at(host).name.c_str());
            }
            ImGui::EndTooltip();
        }
    }

    const ImGuiStyle& style = ImGui::GetStyle();
    SameLineIfFits(ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize("Keep on top").x, font);
    ImGui::Checkbox("Keep on top", &cfg_.guideOnTop);
    ImGui::SetItemTooltip("Keep this window above every other window, so it can stay over the game.\n"
                          "Make it narrow to leave room to play. Works with EverQuest in windowed mode.");

    // Queue action, right-aligned.
    const auto it = catalog_.recipes.find(selectedRecipe_);
    if (it == catalog_.recipes.end()) {
        return;
    }
    const int id = selectedRecipe_;
    const bool inQueue = InQueue(id);
    if (!inQueue && !Crafting() && engine_.IsKnown(id)) {
        return;
    }
    const char* label = inQueue ? "Remove from queue" : "Add to queue";
    const float buttonWidth = ButtonWidth(label);
    if (Crafting()) {
        // "Make [ n ] [-][+] [Max]  [Add to queue]", right-aligned as one group.
        const float inputWidth = font * 6.0f;
        const float maxWidth = ButtonWidth("Max");
        const float makeWidth = ImGui::CalcTextSize("Make").x + style.ItemSpacing.x + inputWidth + style.ItemSpacing.x +
                                maxWidth + style.ItemSpacing.x;
        SameLineRightAligned(makeWidth + buttonWidth);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Make");
        SameLineIfFits(inputWidth);
        DrawQuantityInput(it->second);
        SameLineIfFits(maxWidth);
        ImGui::BeginDisabled(!it->second.HasComponentData());
        if (ImGui::Button("Max")) {
            MakeMax(it->second);
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("Make as many as your farmed materials allow (sub-combines included).\n"
                              "Vendor items are counted as bought; if any are needed, the shopping\n"
                              "list opens. Adds the recipe to the queue.");
        SameLineIfFits(buttonWidth);
    } else {
        SameLineRightAligned(buttonWidth);
    }
    if (inQueue) {
        if (ImGui::Button(label)) {
            QueueRemove(id);
            SetStatus("Removed " + it->second.name + " from the queue");
        }
        ImGui::SetItemTooltip(Crafting() ? "Take this item off the crafting queue."
                                         : "Use this once the combine succeeds. Reloading after /outputfile recipes "
                                           "also\ndrops learned recipes from the guide automatically.");
    } else if (ui::PrimaryButton(label)) {
        QueueAdd(id);
        guideOnQueue_ = true;
        SetStatus("Queued " + it->second.name);
    }
}

void MainWindow::DrawGuideHeader(const CraftGuide& guide, bool inQueue) {
    const Recipe& r = *guide.recipe;
    const Tradeskill* skill = catalog_.FindTradeskill(r.tradeskillId);
    const float gap = ImGui::GetFontSize() * 1.5f;

    ImGui::PushTextWrapPos(0.0f);
    ui::Heading(r.name.c_str(), 1.3f);
    ImGui::PopTextWrapPos();
    ImGui::TextDisabled("%s  |  Trivial %s  |  Recipe %d%s%s", skill ? skill->name.c_str() : "",
                        TrivialText(r.trivial).c_str(), r.id, r.expansion.empty() ? "" : "  |  ",
                        r.expansion.c_str());

    const bool known = engine_.IsKnown(r.id);
    constexpr const char* kFarmPopup = "Needs Farming###needsFarming";
    if (known) {
        ui::Pill("Learned", kGreen);
    } else if (guide.status == Craftability::NeedsFarm && guide.itemsToFarm > 0) {
        if (ui::PillButton(CraftabilityLabel(guide.status), StatusColor(guide.status))) {
            ImGui::OpenPopup(kFarmPopup);
        }
        ImGui::SetItemTooltip("Click to see the %d item%s you need to farm.", guide.itemsToFarm,
                              guide.itemsToFarm == 1 ? "" : "s");
    } else {
        ui::Pill(CraftabilityLabel(guide.status), StatusColor(guide.status));
    }
    DrawFarmingPopup(kFarmPopup, guide);
    if (!inQueue && !known) {
        SameLineIfFits(PillWidth("Not queued"));
        ui::Pill("Not queued", kGrey);
    }
    if (r.isBugged) {
        SameLineIfFits(PillWidth("Bugged"));
        ui::Pill("Bugged", kOrange);
    }
    SameLineIfFits(ImGui::CalcTextSize("EQTC ZAM EQResource").x, ImGui::GetFontSize());
    DrawRecipeLinks(r, true);
    ImGui::Spacing();

    // The containers are what you need to have on hand, so make them stand out.
    const char* container = r.container.empty() ? "-" : r.container.c_str();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Container");
    SameLineForText(container);
    ui::PushBold(1.15f);
    ImGui::TextColored(kGold, "%s", container);
    ui::PopBold();
    std::vector<std::string> others;
    for (const CraftStep& step : guide.steps) {
        const std::string& c = step.recipe->container;
        if (!c.empty() && c != r.container && std::find(others.begin(), others.end(), c) == others.end()) {
            others.push_back(c);
        }
    }
    if (!others.empty()) {
        std::string list;
        list = "+ " + list;
        SameLineForText(list.c_str());
        ImGui::TextColored(kGold, "%s", list.c_str());
        ImGui::SetItemTooltip("Sub-combines in this guide use these containers too.");
    }

    // "Label value" pairs that stay together and move to the next line as a unit.
    auto stat = [&](const char* label, const std::string& value, const ImVec4& color, bool newLine) {
        const ImGuiStyle& style = ImGui::GetStyle();
        if (!newLine) {
            SameLineIfFits(ImGui::CalcTextSize(label).x + style.ItemSpacing.x + ImGui::CalcTextSize(value.c_str()).x,
                           gap);
        }
        ImGui::TextDisabled("%s", label);
        ImGui::SameLine();
        ImGui::TextColored(color, "%s", value.c_str());
    };
    const ImVec4 textColor = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    stat("Yield", std::to_string(r.outputQuantity), textColor, false);

    if (!guide.steps.empty()) {
        int combines = 0;
        for (const CraftStep& step : guide.steps) {
            combines += step.combines;
        }
        stat("Combines", std::to_string(combines), textColor, true);
        if (guide.buyCostCp > 0) {
            stat("To buy", FormatCopper(guide.buyCostCp), kGold, false);
        } else {
            stat("To buy", "nothing", kGreen, false);
        }
        if (guide.itemsToFarm > 0) {
            stat("To farm", std::to_string(guide.itemsToFarm) + (guide.itemsToFarm == 1 ? " item" : " items"),
                 kOrange, false);
        } else {
            stat("To farm", "nothing", kGreen, false);
        }
    }

    if (r.HasComponentData()) {
        const std::string rKey = rowsKey_ + '|' + std::to_string(r.id);
        if (rKey != makeReadoutKey_) {
            makeReadoutKey_ = rKey;
            makeReadout_ = engine_.CountInventoryRuns(r.id, cfg_);
        }
        if (makeReadout_.hasData) {
            if (makeReadout_.runsFromStock > 0) {
                ImGui::TextDisabled("From inventory");
                SameLineIfFits(ImGui::GetFontSize() * 8.0f);
                const int runs = makeReadout_.runsFromStock;
                if (r.outputQuantity > 1) {
                    ImGui::TextColored(kGreen, "You can make this %d%s time%s from inventory (%d%s items)", runs,
                                       makeReadout_.capped ? "+" : "", runs == 1 ? "" : "s", runs * r.outputQuantity,
                                       makeReadout_.capped ? "+" : "");
                } else {
                    ImGui::TextColored(kGreen, "You can make this %d%s time%s from inventory", runs,
                                       makeReadout_.capped ? "+" : "", runs == 1 ? "" : "s");
                }
            } else {
                ImGui::TextDisabled("Missing for one combine");
                SameLineIfFits(ImGui::GetFontSize() * 6.0f);
                std::string parts;
                if (makeReadout_.missingDropped > 0) {
                    parts += std::to_string(makeReadout_.missingDropped) + " dropped";
                }
                if (makeReadout_.missingVendor > 0) {
                    if (!parts.empty()) {
                        parts += ", ";
                    }
                    parts += std::to_string(makeReadout_.missingVendor) + " vendor";
                }
                ImGui::TextColored(makeReadout_.missingDropped > 0 ? kOrange : kYellow, "%s",
                                   parts.empty() ? "none" : parts.c_str());
            }
        }
    }

    auto detail = [](const char* label, const std::string& value, const ImVec4* color) {
        ImGui::TextDisabled("%s", label);
        SameLineForText(value.c_str());
        ImGui::PushTextWrapPos(0.0f);
        if (color) {
            ImGui::TextColored(*color, "%s", value.c_str());
        } else {
            ImGui::TextUnformatted(value.c_str());
        }
        ImGui::PopTextWrapPos();
    };
    if (!r.recipeBook.empty()) {
        std::string book = r.recipeBook;
        std::replace(book.begin(), book.end(), '_', ' ');
        detail("Recipe book", book, &kCyan);
    }
    if (!r.freebieNpc.empty()) {
        std::string npc = r.freebieNpc;
        std::replace(npc.begin(), npc.end(), '_', ' ');
        detail("Freebie NPC", npc, &kCyan);
    }
    if (!r.reqClass.empty() || !r.reqRace.empty()) {
        detail("Requires", r.reqClass + " " + r.reqRace, nullptr);
    }
    if (!r.notes.empty()) {
        detail("Notes", r.notes, nullptr);
    }

    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("View");
    ImGui::SameLine();
    if (ImGui::RadioButton("Steps", !cfg_.guideTreeView)) {
        cfg_.guideTreeView = false;
    }
    ImGui::SetItemTooltip("Numbered steps in crafting order, with a shopping table for each.");
    SameLineIfFits(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize("Tree").x);
    if (ImGui::RadioButton("Tree", cfg_.guideTreeView)) {
        cfg_.guideTreeView = true;
    }
    ImGui::SetItemTooltip("Every ingredient nested under the item it goes into, like ShareCraft.");
}

void MainWindow::DrawFarmingPopup(const char* popupId, const CraftGuide& guide) {
    if (!ImGui::BeginPopup(popupId)) {
        return;
    }
    struct FarmLine {
        int itemId = 0;
        std::string name;
        long long missing = 0;
        std::vector<std::string> usedIn;
    };
    // Sub-combines can need the same item, so total it per item.
    std::vector<FarmLine> lines;
    for (const CraftStep& step : guide.steps) {
        for (const StepPart& part : step.parts) {
            if (part.missing <= 0) {
                continue;
            }
            const int itemId = part.component->itemId;
            auto it = std::find_if(lines.begin(), lines.end(), [&](const FarmLine& l) { return l.itemId == itemId; });
            if (it == lines.end()) {
                lines.push_back(FarmLine{itemId, part.component->itemName, 0, {}});
                it = std::prev(lines.end());
            }
            it->missing += part.missing;
            if (std::find(it->usedIn.begin(), it->usedIn.end(), step.recipe->name) == it->usedIn.end()) {
                it->usedIn.push_back(step.recipe->name);
            }
        }
    }
    std::sort(lines.begin(), lines.end(), [](const FarmLine& a, const FarmLine& b) { return a.name < b.name; });

    ui::Heading("Needs Farming");
    ImGui::TextDisabled("No vendor sells these and you don't own enough. Click an item to look it up.");
    ImGui::Spacing();
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV |
                                  ImGuiTableFlags_SizingFixedFit;
    if (ImGui::BeginTable("farmList", 5, flags)) {
        ImGui::TableSetupColumn("Item");
        ImGui::TableSetupColumn("Need");
        ImGui::TableSetupColumn("Own");
        ImGui::TableSetupColumn("Where to get it");
        ImGui::TableSetupColumn("##zam");
        ImGui::TableHeadersRow();
        for (const FarmLine& line : lines) {
            const Item* item = catalog_.FindItem(line.itemId);
            ImGui::PushID(line.itemId);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(line.name.c_str())) {
                ShowInLookup(line.itemId, line.name);
                ImGui::CloseCurrentPopup();
            }
            if (ImGui::BeginItemTooltip()) {
                ImGui::TextUnformatted("Used in:");
                for (const std::string& recipe : line.usedIn) {
                    ImGui::BulletText("%s", recipe.c_str());
                }
                ImGui::EndTooltip();
            }
            ImGui::TableNextColumn();
            ImGui::TextColored(kOrange, "%lld", line.missing);
            ImGui::TableNextColumn();
            ImGui::Text("%d", engine_.Available(line.itemId, cfg_));
            ImGui::TableNextColumn();
            const std::string action = item && !item->farmAction.empty() ? item->farmAction : "Find";
            const bool hasZone = item && !item->farmZone.empty();
            if (hasZone) {
                ImGui::TextColored(kOrange, "%s: %s", action.c_str(), item->farmZone.c_str());
            } else {
                ImGui::TextColored(kOrange, "%s", action.c_str());
            }
            const char* route = hasZone ? FindZoneRoute(item->farmZone) : nullptr;
            const bool hasMob = item && !item->farmMob.empty();
            if ((route || hasMob) && ImGui::BeginItemTooltip()) {
                if (hasMob) {
                    ImGui::Text("%s: %s", MobTooltipLabel(action), item->farmMob.c_str());
                }
                if (route) {
                    ImGui::Text("How to get there:\n%s", route);
                }
                ImGui::EndTooltip();
            }
            ImGui::TableNextColumn();
            DrawZamItemLink(line.name, line.itemId, item ? item->zamItemId : 0);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndPopup();
}

void MainWindow::DrawGuideStep(const CraftStep& step, int number, int count, const std::vector<CraftStep>& steps) {
    const Recipe& r = *step.recipe;
    const bool isFinal = number == count;
    auto stepOf = [&](int recipeId) {
        for (size_t i = 0; i < steps.size(); ++i) {
            if (steps[i].recipe->id == recipeId) {
                return static_cast<int>(i) + 1;
            }
        }
        return 0;
    };

    // The header text is split in three so the quantity can be drawn in its own colour:
    // headPre + headNum + headPost. (headNum is empty when the step has no "make N" quantity.)
    const int made = step.combines * r.outputQuantity;
    const bool isEnchant = r.id < 0;
    const std::string madeText = std::to_string(made);
    std::string headPre;
    std::string headNum;
    std::string headPost;
    if (count == 1) {
        if (step.combines > 1) {
            headPre = "Make ";
            headNum = madeText;
            headPost = " x " + r.name;
        } else {
            headPre = "Combine " + r.name;
        }
    } else if (isFinal) {
        if (step.combines > 1) {
            headPre = "Step " + std::to_string(number) + "  -  Final: make ";
            headNum = madeText;
            headPost = " x " + r.name;
        } else {
            headPre = "Step " + std::to_string(number) + "  -  Final combine: " + r.name;
        }
    } else if (isEnchant) {
        headPre = "Step " + std::to_string(number) +
                  (r.enchanterHandOff ? "  -  Have an Enchanter enchant " : "  -  Enchant ");
        headNum = madeText;
        headPost = " x " + r.name;
    } else {
        headPre = "Step " + std::to_string(number) + "  -  Make ";
        headNum = madeText;
        headPost = " x " + r.name;
    }
    // The visible text is drawn by hand after the header, so the header itself only carries an ID.
    const char* label = "###step";
    ImGui::PushID(r.id);
    if (isFinal) {
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.35f));
    }
    // When the log shows a step's combines are all made, collapse it once and expand the next unfinished step.
    const std::string guideKey = std::to_string(steps.back().recipe->id) + ":";
    const std::string stepKey = guideKey + std::to_string(r.id);
    const auto stepDone = [&](const CraftStep& s) { return s.combines > 0 && MadeThisSession(*s.recipe) >= s.combines; };
    if (stepKey == guideStepToOpen_) {
        ImGui::SetNextItemOpen(true);
        guideStepToOpen_.clear();
    } else if (stepDone(step) && guideStepsDone_.insert(stepKey).second) {
        ImGui::SetNextItemOpen(false);
        for (size_t i = static_cast<size_t>(number); i < steps.size(); ++i) {
            if (!stepDone(steps[i])) {
                guideStepToOpen_ = guideKey + std::to_string(steps[i].recipe->id);
                break;
            }
        }
    }
    // Only the first step starts expanded; the rest start collapsed.
    const bool open = ImGui::CollapsingHeader(label, number == 1 ? ImGuiTreeNodeFlags_DefaultOpen : 0);
    if (isFinal) {
        ImGui::PopStyleColor();
    }
    {
        // Draw the header text over the (empty) header. The quantity is gold while still to make, green once made.
        const ImGuiStyle& style = ImGui::GetStyle();
        const ImVec2 rectMin = ImGui::GetItemRectMin();
        const ImVec2 rectMax = ImGui::GetItemRectMax();
        ImVec2 pos(rectMin.x + ImGui::GetFontSize() + style.FramePadding.x * 3.0f, rectMin.y + style.FramePadding.y);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImU32 textCol = ImGui::GetColorU32(ImGuiCol_Text);
        const ImU32 numCol = ImGui::GetColorU32(stepDone(step) ? kGreen : kGold);
        dl->PushClipRect(rectMin, rectMax, true);
        dl->AddText(pos, textCol, headPre.c_str());
        pos.x += ImGui::CalcTextSize(headPre.c_str()).x;
        if (!headNum.empty()) {
            dl->AddText(pos, numCol, headNum.c_str());
            pos.x += ImGui::CalcTextSize(headNum.c_str()).x;
            dl->AddText(pos, textCol, headPost.c_str());
        }
        dl->PopClipRect();
    }
    if (!open) {
        ImGui::PopID();
        return;
    }

    const Tradeskill* skill = catalog_.FindTradeskill(r.tradeskillId);
    ImGui::TextColored(kGold, "%s", r.container.empty() ? "No container listed" : r.container.c_str());
    char info[256];
    if (isEnchant) {
        std::snprintf(info, sizeof(info), "|  %s  |  %d cast%s, yields %d each",
                      r.enchanterHandOff ? "Enchanter hand-off" : "Enchant", step.combines,
                      step.combines == 1 ? "" : "s", r.outputQuantity);
    } else {
        std::snprintf(info, sizeof(info), "|  %s  |  Trivial %s  |  %d combine%s, yields %d each",
                      skill ? skill->name.c_str() : "", TrivialText(r.trivial).c_str(), step.combines,
                      step.combines == 1 ? "" : "s", r.outputQuantity);
    }
    SameLineForText(info);
    ImGui::TextDisabled("%s", info);
    if (const int done = MadeThisSession(r); done > 0) {
        const bool finished = done >= step.combines;
        const std::string progress =
            std::to_string(std::min(done, step.combines)) + " / " + std::to_string(step.combines) + " made";
        SameLineIfFits(PillWidth(progress.c_str()));
        ui::Pill(progress.c_str(), finished ? kGreen : kCyan);
        ImGui::SetItemTooltip("Successful combines of this item seen in the EverQuest log this session (%d in total).",
                              done);
    }
    if (!isFinal) {
        if (isEnchant && r.enchanterHandOff) {
            SameLineIfFits(PillWidth("Needs an Enchanter"));
            ui::Pill("Needs an Enchanter", kOrange);
            ImGui::SetItemTooltip("Only an Enchanter can cast this. Make the bar listed below (anyone can), give it\n"
                                  "to an Enchanter to enchant, then use the enchanted bar in the next step.\n"
                                  "Turn on \"I can cast enchant spells\" if you are the Enchanter.");
        } else if (isEnchant) {
            SameLineIfFits(PillWidth("Enchant spell"));
            ui::Pill("Enchant spell", kCyan);
            ImGui::SetItemTooltip("Caster enchantment step (does not count toward tradeskill 350).");
        } else {
            const bool known = engine_.IsKnown(r.id);
            if (!Crafting() && InQueue(r.id) && !known) {
                SameLineIfFits(PillWidth("In your queue"));
                ui::Pill("In your queue", kGreen);
                ImGui::SetItemTooltip("Making it here learns it, so it has no page of its own.");
            } else {
                SameLineIfFits(PillWidth(known ? "Learned" : "Not learned"));
                ui::Pill(known ? "Learned" : "Not learned", known ? kGreen : kCyan);
                if (!known) {
                    ImGui::SetItemTooltip("A successful combine also teaches you this sub-combine.");
                }
            }
        }
        std::string feeds;
        for (size_t i = 0; i < steps.size(); ++i) {
            for (const StepPart& part : steps[i].parts) {
                if (part.craftRecipeId == r.id) {
                    feeds += (feeds.empty() ? "" : ", ") + std::to_string(i + 1);
                    break;
                }
            }
        }
        if (!feeds.empty()) {
            feeds = "-> used in step " + feeds;
            SameLineForText(feeds.c_str());
            ImGui::TextDisabled("%s", feeds.c_str());
        }
    }
    if (!isEnchant) {
        SameLineIfFits(ImGui::CalcTextSize("EQTC ZAM EQResource").x, ImGui::GetFontSize());
        DrawRecipeLinks(r, true);
    }

    if (!isFinal && r.outputItemId > 0) {
        const auto alternates = engine_.AlternateSubRecipes(r.outputItemId, cfg_);
        if (alternates.size() >= 2) {
            const auto pinnedIt = cfg_.preferredSubRecipes.find(r.outputItemId);
            const int pinnedId = pinnedIt == cfg_.preferredSubRecipes.end() ? 0 : pinnedIt->second;
            auto formatAlt = [&](const Recipe& alt) {
                if (alt.id < 0) {
                    return alt.name + " (Enchant - " + alt.container + ")";
                }
                const Tradeskill* altSkill = catalog_.FindTradeskill(alt.tradeskillId);
                return alt.name + " (" + (altSkill ? altSkill->name : "Craft") + ", Trivial " +
                       TrivialText(alt.trivial) + ")";
            };
            std::string preview = "Auto (" + r.name + ")";
            if (pinnedId != 0) {
                for (const Recipe* alt : alternates) {
                    if (alt->id == pinnedId) {
                        preview = "Pinned: " + formatAlt(*alt);
                        break;
                    }
                }
            }
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("Sub-recipe");
            SameLineIfFits(ImGui::GetFontSize() * 12.0f);
            ImGui::SetNextItemWidth(std::min(ImGui::GetFontSize() * 26.0f, ImGui::GetContentRegionAvail().x));
            if (ImGui::BeginCombo("##altSubRecipe", preview.c_str())) {
                if (ImGui::Selectable("Auto (fewest missing, lowest vendor cost)", pinnedId == 0)) {
                    cfg_.preferredSubRecipes.erase(r.outputItemId);
                }
                for (const Recipe* alt : alternates) {
                    const std::string itemLabel = formatAlt(*alt) + "##alt" + std::to_string(alt->id);
                    if (ImGui::Selectable(itemLabel.c_str(), pinnedId == alt->id)) {
                        cfg_.preferredSubRecipes[r.outputItemId] = alt->id;
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SetItemTooltip("More than one recipe makes %s.\n"
                                  "Pin a preferred sub-recipe here (saved in your config) or leave on Auto.",
                                  catalog_.ItemName(r.outputItemId).c_str());
        }
    }

    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_SizingStretchProp;
    if (ImGui::BeginTable("parts", 4, flags)) {
        ImGui::TableSetupColumn("Item", ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("Need", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Owned", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("How to get it", ImGuiTableColumnFlags_WidthStretch, 4.0f);
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < step.parts.size(); ++i) {
            const StepPart& part = step.parts[i];
            const RecipeComponent& comp = *part.component;
            const ItemHoldings h = engine_.Holdings(comp.itemId);
            const int owned = engine_.Available(comp.itemId, cfg_);
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();

            ImGui::TableNextColumn();
            if (WrappedSelectable("##item", comp.itemName.c_str(), ImGui::GetStyleColorVec4(ImGuiCol_Text))) {
                ShowInLookup(comp.itemId, comp.itemName);
            }
            ImGui::SetItemTooltip("Click to see other recipes that use %s", comp.itemName.c_str());
            if (comp.isReturned) {
                SameLineIfFits(PillWidth("tool"));
                ui::Pill("tool", kGrey);
                ImGui::SetItemTooltip("Returned after the combine, so one is enough.");
            }

            ImGui::TableNextColumn();
            ImGui::Text("%lld", part.need);

            ImGui::TableNextColumn();
            if (owned >= part.need) {
                ImGui::TextColored(kGreen, "%d", owned);
            } else {
                ImGui::Text("%d", owned);
            }
            if (ImGui::BeginItemTooltip()) {
                ImGui::Text("Inventory %d, keyring %d", h.inventory, h.keyring);
                ImGui::Text("Bank %d, shared bank %d", h.bank, h.sharedBank);
                ImGui::Text("Dragon's Hoard %d, depot %d", h.hoard, h.depot);
                if (h.realEstate > 0) {
                    ImGui::Text("Housing crates %d", h.realEstate);
                }
                if (h.alt > 0) {
                    ImGui::Text("Other characters %d (backup)", h.alt);
                }
                if (h.guildBank > 0) {
                    ImGui::Text("Guild bank %d (used last)", h.guildBank);
                }
                ImGui::TextDisabled("Storage turned off in Settings does not count as owned.");
                ImGui::EndTooltip();
            }

            ImGui::TableNextColumn();
            if (part.toolCovered) {
                int toolStep = 0;
                for (size_t s = 0; s < steps.size() && toolStep == 0; ++s) {
                    for (const StepPart& other : steps[s].parts) {
                        if (other.component->itemId == comp.itemId && !other.toolCovered) {
                            toolStep = static_cast<int>(s) + 1;
                            break;
                        }
                    }
                }
                if (toolStep > 0) {
                    ImGui::TextDisabled("Same tool as step %d", toolStep);
                } else {
                    ImGui::TextDisabled("Tool already planned for an earlier queued recipe");
                }
            }
            if (part.fromStock > 0) {
                const bool pull = h.inventory + h.keyring < part.fromStock;
                ImGui::TextColored(kGreen, "Use %lld owned%s", part.fromStock, pull ? " (pull from bank/depot)" : "");
            }
            if (part.toBuy > 0) {
                const VendorOffer* offer = engine_.BestOffer(comp.itemId, cfg_);
                const auto v = offer ? catalog_.vendors.find(offer->vendorId) : catalog_.vendors.end();
                if (offer && v != catalog_.vendors.end()) {
                    const std::string costText =
                        offer->isFree ? "Free" : FormatCopper(offer->priceCp * part.toBuy);
                    char buyText[512];
                    std::snprintf(buyText, sizeof(buyText), "Buy %lld - %s - %s (%s)", part.toBuy,
                                  costText.c_str(), v->second.name.c_str(), v->second.zoneShortName.c_str());
                    ImGui::PushID(static_cast<int>(comp.itemId));
                    if (WrappedSelectable("##buy", buyText, kYellow) && v->second.hasLoc) {
                        char loc[96];
                        std::snprintf(loc, sizeof(loc), "%.0f, %.0f, %.0f", v->second.locY, v->second.locX,
                                      v->second.locZ);
                        CopyWaypoint(loc, v->second.name);
                    }
                    ImGui::PopID();
                    if (ImGui::BeginItemTooltip()) {
                        if (offer->isFree) {
                            ImGui::TextUnformatted("Free each");
                        } else {
                            ImGui::Text("%s each", FormatCopper(offer->priceCp).c_str());
                        }
                        if (offer->isLimited) {
                            ImGui::TextColored(kOrange, "Limited vendor stock per server/zone reset");
                        }
                        if (const std::string faction = v->second.FactionRequirement(); !faction.empty()) {
                            ImGui::TextColored(kRed, "Needs faction: %s", faction.c_str());
                        }
                        if (const char* route = FindZoneRoute(v->second.zoneShortName)) {
                            ImGui::Text("How to get there: %s", route);
                        }
                        if (v->second.hasLoc) {
                            ImGui::Text("Loc %.0f, %.0f, %.0f", v->second.locY, v->second.locX, v->second.locZ);
                            ImGui::TextColored(kGreen, "Click to copy: /waypoint %.0f, %.0f, %.0f", v->second.locY,
                                               v->second.locX, v->second.locZ);
                            ImGui::TextDisabled("Paste it into EverQuest chat to get a marker to follow.");
                        } else {
                            ImGui::TextDisabled("No location known for this vendor.");
                        }
                        if (!v->second.notes.empty()) {
                            ImGui::TextUnformatted(v->second.notes.c_str());
                        }
                        ImGui::EndTooltip();
                    }
                    if (offer->isLimited) {
                        SameLineIfFits(PillWidth("limited"));
                        ui::Pill("limited", kOrange);
                        ImGui::SetItemTooltip("Vendor starts with a limited stock per server/zone reset.");
                    }
                } else {
                    ImGui::TextColored(kYellow, "Buy %lld", part.toBuy);
                }
            }
            if (part.toCraft > 0) {
                const Recipe* maker = part.craftRecipeId < 0 ? catalog_.FindRecipe(part.craftRecipeId) : nullptr;
                const char* verb = part.craftRecipeId >= 0 ? "Craft"
                                   : (maker && maker->enchanterHandOff) ? "Enchanter enchants" : "Enchant";
                ImGui::TextColored(kCyan, "%s %lld in step %d", verb, part.toCraft, stepOf(part.craftRecipeId));
            }
            if (part.fromLeftover > 0) {
                ImGui::TextColored(kCyan, "Use %lld left over from an earlier combine", part.fromLeftover);
                ImGui::SetItemTooltip("A sub-combine already planned makes more than it needs; the extra covers this.");
            }
            if (part.missing > 0) {
                const Item* item = catalog_.FindItem(comp.itemId);
                if (item && !item->farmAction.empty()) {
                    ImGui::TextColored(kOrange, "%s %lld%s%s", item->farmAction.c_str(), part.missing,
                                       item->farmZone.empty() ? "" : " - ", item->farmZone.c_str());
                } else if (item && item->isVendorSold) {
                    ImGui::TextColored(kOrange, "Buy %lld outside PoK", part.missing);
                } else {
                    ImGui::TextColored(kOrange, "Find %lld - unknown source", part.missing);
                }
                if (item && !item->farmMob.empty()) {
                    ImGui::SetItemTooltip("%s: %s", MobTooltipLabel(item->farmAction), item->farmMob.c_str());
                }
                SameLineIfFits(ImGui::CalcTextSize("ZAM").x);
                DrawZamItemLink(comp.itemName, comp.itemId, item ? item->zamItemId : 0);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    ImGui::PopID();
}

void MainWindow::DrawGuideTree(const CraftGuide& guide) {
    if (guide.steps.empty()) {
        return;
    }
    std::map<int, const CraftStep*> stepsById;
    for (const CraftStep& step : guide.steps) {
        stepsById[step.recipe->id] = &step;
    }
    ImGui::TextDisabled("Amounts are per combine. Hover an ingredient for totals, click it to look it up.");
    if (ImGui::BeginChild("tree", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) {
        ImGui::PushTextWrapPos(0.0f);
        const CraftStep& root = guide.steps.back();
        DrawGuideTreeNode(root, root.combines * root.recipe->outputQuantity, stepsById, 0);
        ImGui::PopTextWrapPos();
    }
    ImGui::EndChild();
}

void MainWindow::DrawGuideTreeNode(const CraftStep& step, int amount,
                                   const std::map<int, const CraftStep*>& stepsById, int depth) {
    const Recipe& r = *step.recipe;
    std::string recipeTag;
    if (r.id < 0) {
        recipeTag = "(Enchant, " + r.container + ")";
    } else {
        const Tradeskill* skill = catalog_.FindTradeskill(r.tradeskillId);
        const std::string where = !r.container.empty() ? r.container : skill ? skill->name : "Craft";
        recipeTag = "(" + where + ", " + TrivialText(r.trivial) + ", Yield " + std::to_string(r.outputQuantity) + ")";
    }
    const bool open = ImGui::TreeNodeEx("##recipe",
                                        ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_DrawLinesToNodes |
                                            ImGuiTreeNodeFlags_SpanLabelWidth,
                                        "%dx %s", amount, r.name.c_str());
    ImGui::SetItemTooltip("%d combine%s in total", step.combines, step.combines == 1 ? "" : "s");
    SameLineForText(recipeTag.c_str());
    ImGui::TextColored(kGold, "%s", recipeTag.c_str());
    if (!open) {
        return;
    }

    for (size_t i = 0; i < step.parts.size(); ++i) {
        const StepPart& part = step.parts[i];
        const RecipeComponent& comp = *part.component;
        ImGui::PushID(static_cast<int>(i));
        const auto sub = part.toCraft > 0 ? stepsById.find(part.craftRecipeId) : stepsById.end();
        if (sub != stepsById.end() && sub->second != &step && depth < 32) {
            DrawGuideTreeNode(*sub->second, comp.quantity, stepsById, depth + 1);
            ImGui::PopID();
            continue;
        }

        ImGui::TreeNodeEx("##item",
                          ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen |
                              ImGuiTreeNodeFlags_SpanLabelWidth,
                          "%dx %s", comp.quantity, comp.itemName.c_str());
        if (ImGui::IsItemClicked()) {
            ShowInLookup(comp.itemId, comp.itemName);
        }
        ImGui::SetItemTooltip("Need %lld in total, own %d", part.need, engine_.Available(comp.itemId, cfg_));

        // The last source added is the hardest one, so it picks the colour.
        std::string tag;
        ImVec4 color = kGreen;
        auto add = [&](const std::string& source, const ImVec4& c) {
            tag += (tag.empty() ? "(" : ", ") + source;
            color = c;
        };
        if (part.toolCovered) {
            add("Tool, planned earlier", kGrey);
        }
        if (part.fromStock > 0) {
            add("Owned", kGreen);
        }
        if (part.fromLeftover > 0) {
            add("Leftover", kCyan);
        }
        if (part.toBuy > 0) {
            add("Buy", kYellow);
        }
        if (part.missing > 0) {
            const Item* item = catalog_.FindItem(comp.itemId);
            add(item && !item->farmAction.empty() ? item->farmAction : "Find", kOrange);
        }
        if (!tag.empty()) {
            tag += ')';
            SameLineForText(tag.c_str());
            ImGui::TextColored(color, "%s", tag.c_str());
        }
        if (comp.isReturned) {
            SameLineIfFits(PillWidth("tool"));
            ui::Pill("tool", kGrey);
            ImGui::SetItemTooltip("Returned after the combine, so one is enough.");
        }
        ImGui::PopID();
    }
    ImGui::TreePop();
}

void MainWindow::DrawItemLookup() {
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (InputString("##lookup", ui::WithIcon(Icon::Search, "Search any item...").c_str(), lookupText_)) {
        lookupResults_ = engine_.SearchItems(lookupText_, 200);
        lookupItem_ = 0;
    }
    if (ImGui::BeginChild("lookupItems", ImVec2(0.0f, ImGui::GetContentRegionAvail().y * 0.35f),
                          ImGuiChildFlags_Borders)) {
        for (const Item* item : lookupResults_) {
            ImGui::PushID(item->id);
            const int have = engine_.Available(item->id, cfg_);
            char label[256];
            std::snprintf(label, sizeof(label), "%s%s", item->name.c_str(), have > 0 ? "  (owned)" : "");
            if (ImGui::Selectable(label, lookupItem_ == item->id)) {
                lookupItem_ = item->id;
            }
            ImGui::PopID();
        }
        if (lookupResults_.empty()) {
            ImGui::TextDisabled(Trim(lookupText_).empty() ? "Type part of an item name." : "No items match.");
        }
    }
    ImGui::EndChild();

    if (lookupItem_ == 0) {
        return;
    }
    const Item* selectedItem = catalog_.FindItem(lookupItem_);
    const std::string itemName = catalog_.ItemName(lookupItem_);
    const auto making = engine_.RecipesMaking(lookupItem_);
    const auto using_ = engine_.RecipesUsing(lookupItem_);
    const auto containers = engine_.ContainerRecipesForDrop(lookupItem_);
    if (making.empty() && using_.empty() && containers.empty()) {
        ImGui::TextWrapped("No recipe makes or uses %s.", itemName.c_str());
        ImGui::SameLine();
        DrawZamItemLink(itemName, lookupItem_, selectedItem ? selectedItem->zamItemId : 0);
        return;
    }
    // Split the remaining height between the lists that have rows.
    const int lists = int(!making.empty()) + int(!using_.empty()) + int(!containers.empty());
    const float textRow = ImGui::GetTextLineHeightWithSpacing();
    const float listHeight =
        lists < 2 ? 0.0f
                  : std::max(textRow * 4.0f, (ImGui::GetContentRegionAvail().y - textRow * float(lists)) / float(lists));
    if (!containers.empty()) {
        ImGui::Text("Containers to make: %zu recipe%s", containers.size(), containers.size() == 1 ? "" : "s");
        ImGui::SetItemTooltip("%s goes into these crafted containers (No Skill combine).\n"
                              "Click a recipe to open its Crafting Guide.",
                              itemName.c_str());
        DrawLookupRecipeTable("lookupContainers", containers, listHeight);
    }
    if (!making.empty()) {
        ImGui::Text("Made by %zu recipe%s", making.size(), making.size() == 1 ? "" : "s");
        DrawLookupRecipeTable("lookupMaking", making, listHeight);
    }
    if (!using_.empty()) {
        ImGui::Text("Used in %zu recipe%s", using_.size(), using_.size() == 1 ? "" : "s");
        DrawLookupRecipeTable("lookupUsing", using_, listHeight);
    }
}

void MainWindow::DrawLookupRecipeTable(const char* id, const std::vector<const Recipe*>& recipes, float height) {
    {
        const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter |
                                      ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
        if (ImGui::BeginTable(id, 4, flags, ImVec2(0.0f, height))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Recipe", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Skill");
            ImGui::TableSetupColumn("Trivial");
            ImGui::TableSetupColumn("Known");
            ImGui::TableHeadersRow();
            for (const Recipe* r : recipes) {
                ImGui::PushID(r->id);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (ImGui::Selectable(r->name.c_str(), selectedRecipe_ == r->id)) {
                    OpenGuide(r->id);
                }
                ImGui::TableNextColumn();
                const Tradeskill* skill = catalog_.FindTradeskill(r->tradeskillId);
                ImGui::TextUnformatted(skill ? skill->name.c_str() : "");
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(TrivialText(r->trivial).c_str());
                ImGui::TableNextColumn();
                const bool known = engine_.IsKnown(r->id);
                ImGui::TextColored(known ? kGreen : kGrey, "%s", known ? "yes" : "no");
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
}

void MainWindow::DrawResults() {
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Plan for");
    ImGui::SameLine();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, ImGui::GetStyle().ItemSpacing.y));
    if (ui::ToggleButton("Queue", planSource_ == PlanSource::Queue)) {
        planSource_ = PlanSource::Queue;
    }
    ImGui::SameLine();
    if (ui::ToggleButton(Crafting() ? "Visible list" : "Visible unknown list", planSource_ == PlanSource::VisibleList)) {
        planSource_ = PlanSource::VisibleList;
    }
    ImGui::PopStyleVar();
    ImGui::SetItemTooltip("Queue: the recipes you ticked. Visible list: one combine each of the first N recipes in "
                          "the recipe list (N is the number next to 'Queue visible').");

    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 1.5f);
    ImGui::TextDisabled("Recipes");
    ImGui::SameLine();
    ui::PushBold();
    ImGui::Text("%zu", plan_.recipeIds.size());
    ui::PopBold();
    ImGui::SameLine(0.0f, ImGui::GetFontSize());
    ImGui::TextDisabled("Total to buy");
    ImGui::SameLine();
    ui::PushBold();
    ImGui::TextColored(kGold, "%s", FormatCopper(plan_.totalCostCp).c_str());
    ui::PopBold();
    HelpMarker("Prices are base vendor prices. Charisma and faction change what you actually pay.");
    if (!plan_.recipesWithoutData.empty()) {
        ImGui::SameLine();
        ui::Pill((std::to_string(plan_.recipesWithoutData.size()) + " without component data").c_str(), kGrey);
    }

    // A tab that needs the user's attention is tinted (selected or not) until it is empty.
    auto pushAlertTab = [](const ImVec4& c) {
        ImGui::PushStyleColor(ImGuiCol_Tab, ImVec4(c.x, c.y, c.z, 0.38f));
        ImGui::PushStyleColor(ImGuiCol_TabDimmed, ImVec4(c.x, c.y, c.z, 0.30f));
        ImGui::PushStyleColor(ImGuiCol_TabHovered, ImVec4(c.x, c.y, c.z, 0.70f));
        ImGui::PushStyleColor(ImGuiCol_TabSelected, ImVec4(c.x, c.y, c.z, 0.62f));
        ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected, ImVec4(c.x, c.y, c.z, 0.50f));
        ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, c);
        ImGui::PushStyleColor(ImGuiCol_TabDimmedSelectedOverline, c);
    };
    constexpr int kAlertTabColors = 7;

    if (ImGui::BeginTabBar("resultTabs")) {
        char label[64];
        std::snprintf(label, sizeof(label), "Shopping (%zu)###shopping", plan_.shopping.size());
        const bool mustShop = !plan_.shopping.empty();
        if (mustShop) {
            pushAlertTab(kGold);
        }
        const bool shoppingTab = ImGui::BeginTabItem(label);
        if (mustShop) {
            ImGui::PopStyleColor(kAlertTabColors);
            ImGui::SetItemTooltip("%zu item%s to buy from vendors (%s).", plan_.shopping.size(),
                                  plan_.shopping.size() == 1 ? "" : "s", FormatCopper(plan_.totalCostCp).c_str());
        }
        if (shoppingTab) {
            DrawShoppingTab();
            ImGui::EndTabItem();
        }
        std::snprintf(label, sizeof(label), "Bank (%zu)###bank", plan_.bank.size());
        if (ImGui::BeginTabItem(label)) {
            DrawPullTab(plan_.bank, "bank");
            ImGui::EndTabItem();
        }
        std::snprintf(label, sizeof(label), "Depot (%zu)###depot", plan_.depot.size());
        if (ImGui::BeginTabItem(label)) {
            DrawPullTab(plan_.depot, "depot");
            ImGui::EndTabItem();
        }
        if (!plan_.alts.empty()) {
            std::snprintf(label, sizeof(label), "Alts (%zu)###alts", plan_.alts.size());
            if (ImGui::BeginTabItem(label)) {
                DrawPullTab(plan_.alts, "alts");
                ImGui::EndTabItem();
            }
        }
        if (!plan_.storage.empty()) {
            std::snprintf(label, sizeof(label), "Housing & guild (%zu)###storage", plan_.storage.size());
            if (ImGui::BeginTabItem(label)) {
                DrawPullTab(plan_.storage, "storage");
                ImGui::EndTabItem();
            }
        }
        std::snprintf(label, sizeof(label), "Missing (%zu)###missing", plan_.missing.size());
        const bool hasMissing = !plan_.missing.empty();
        if (hasMissing) {
            pushAlertTab(kRed);
        }
        const bool missingTab = ImGui::BeginTabItem(label);
        if (hasMissing) {
            ImGui::PopStyleColor(kAlertTabColors);
            ImGui::SetItemTooltip("%zu item%s no vendor sells: farm, forage or get them from another player.",
                                  plan_.missing.size(), plan_.missing.size() == 1 ? "" : "s");
        }
        if (missingTab) {
            DrawMissingTab();
            ImGui::EndTabItem();
        }
        std::snprintf(label, sizeof(label), "Books (%zu)###books", plan_.books.size());
        if (ImGui::BeginTabItem(label)) {
            if (plan_.books.empty()) {
                ImGui::TextDisabled("No recipe books needed for this plan.");
            } else {
                if (ImGui::Button("Ask again")) {
                    booksAnswered_.clear();
                    openBookPopup_ = true;
                }
                HelpMarker("Shows the 'Buy these recipe books first' popup again.");
                ImGui::TextColored(kYellow, "Buy and scribe these, then run /outputfile recipes in game:");
                DrawBookList();
            }
            ImGui::EndTabItem();
        }
        std::snprintf(label, sizeof(label), "Queue (%zu)###queue", QueueSize());
        if (ImGui::BeginTabItem(label)) {
            DrawQueueTab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void MainWindow::DrawShoppingTab() {
    if (ui::PrimaryButton(ui::WithIcon(Icon::Library, "Open shopping list").c_str())) {
        if (!shoppingOpen_) {
            shoppingSetOpen_ = 2; // Fresh open: only the first merchant starts unfolded.
        }
        shoppingOpen_ = true;
        shoppingFocus_ = true;
    }
    ImGui::SetItemTooltip("Opens the list in its own window to keep beside EverQuest: merchants you can\n"
                          "collapse, click a merchant to copy its /waypoint, tick items as you buy them.");
    ImGui::SameLine();
    if (ImGui::Button(ui::WithIcon(Icon::Save, "Save CSV").c_str())) {
        SaveExport("shopping", RecipeEngine::ShoppingCsv(plan_));
    }
    ImGui::SameLine();
    ImGui::Checkbox("Group by zone and vendor", &groupShopping_);

    // One entry per vendor, in shopping-list order.
    std::vector<const ShoppingLine*> stops;
    for (const auto& s : plan_.shopping) {
        if (std::none_of(stops.begin(), stops.end(), [&](const ShoppingLine* x) { return x->vendorId == s.vendorId; })) {
            stops.push_back(&s);
        }
    }
    const ShoppingLine* selected = nullptr;
    for (const ShoppingLine* stop : stops) {
        if (stop->vendorId == waypointVendorId_) {
            selected = stop;
        }
    }
    if (!selected) {
        const auto firstWithLoc =
            std::find_if(stops.begin(), stops.end(), [](const ShoppingLine* x) { return !x->loc.empty(); });
        selected = firstWithLoc != stops.end() ? *firstWithLoc : nullptr;
        waypointVendorId_ = selected ? selected->vendorId : 0;
    }

    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 1.5f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Waypoint to");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
    const std::string preview = selected ? selected->vendorName + "  (" + selected->zoneShort + ")" : "No vendors";
    if (ImGui::BeginCombo("##waypointVendor", preview.c_str())) {
        for (const ShoppingLine* stop : stops) {
            ImGui::PushID(stop->vendorId);
            const std::string label = stop->vendorName + "  (" + stop->zoneShort + ")";
            ImGui::BeginDisabled(stop->loc.empty());
            if (ImGui::Selectable(label.c_str(), stop->vendorId == waypointVendorId_)) {
                waypointVendorId_ = stop->vendorId;
            }
            ImGui::EndDisabled();
            if (stop->loc.empty()) {
                ImGui::SameLine();
                ImGui::TextDisabled("no loc");
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!selected || selected->loc.empty());
    if (ImGui::Button(ui::WithIcon(Icon::Copy, "Copy /waypoint").c_str()) && selected) {
        CopyWaypoint(selected->loc, selected->vendorName);
    }
    ImGui::EndDisabled();
    if (selected && !selected->loc.empty()) {
        ImGui::SetItemTooltip("Copies: /waypoint %s\nPaste it into EverQuest chat to get a marker to follow.",
                              selected->loc.c_str());
    }

    if (!plan_.subCombines.empty()) {
        ImGui::TextColored(kCyan, "Sub-combines to make first:");
        for (const auto& s : plan_.subCombines) {
            ImGui::SameLine();
            ImGui::Text("%dx %s (%s);", s.combines, s.recipeName.c_str(), s.tradeskill.c_str());
        }
    }

    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("shopping", 7, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Price");
    ImGui::TableSetupColumn("Count");
    ImGui::TableSetupColumn("Total");
    ImGui::TableSetupColumn("Vendor");
    ImGui::TableSetupColumn("Zone");
    ImGui::TableSetupColumn("Loc");
    ImGui::TableHeadersRow();

    const ImU32 zoneBg = ImGui::GetColorU32(ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.24f));
    const ImU32 vendorBg = ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 0.06f));
    std::string zone;
    std::string vendor;
    for (size_t i = 0; i < plan_.shopping.size(); ++i) {
        const ShoppingLine& s = plan_.shopping[i];
        if (groupShopping_ && s.zoneFull != zone) {
            zone = s.zoneFull;
            vendor.clear();
            std::int64_t subtotal = 0;
            for (const auto& other : plan_.shopping) {
                subtotal += other.zoneFull == zone ? other.totalCp : 0;
            }
            ImGui::TableNextRow();
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, zoneBg);
            ImGui::TableNextColumn();
            ui::PushBold();
            ImGui::Text("%s", zone.c_str());
            ui::PopBold();
            ZoneRouteTooltip(s.zoneShort, s.zoneFull);
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(FormatCopper(subtotal).c_str());
        }
        if (groupShopping_ && s.vendorName != vendor) {
            vendor = s.vendorName;
            std::int64_t subtotal = 0;
            for (const auto& other : plan_.shopping) {
                subtotal += (other.zoneFull == zone && other.vendorName == vendor) ? other.totalCp : 0;
            }
            ImGui::TableNextRow();
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, vendorBg);
            ImGui::TableNextColumn();
            ImGui::PushID(s.vendorId);
            const std::string vendorLabel = "  " + vendor;
            if (ImGui::Selectable(vendorLabel.c_str(), waypointVendorId_ == s.vendorId, ImGuiSelectableFlags_AllowOverlap) &&
                !s.loc.empty()) {
                waypointVendorId_ = s.vendorId;
            }
            if (!s.faction.empty()) {
                ImGui::SameLine();
                ImGui::TextColored(kRed, "needs %s", s.faction.c_str());
            }
            if (ImGui::BeginItemTooltip()) {
                if (!s.vendorNotes.empty()) {
                    ImGui::TextUnformatted(s.vendorNotes.c_str());
                }
                ImGui::TextDisabled("%s", s.loc.empty() ? "No location known" : "Click to pick this vendor for the waypoint");
                ImGui::EndTooltip();
            }
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(FormatCopper(subtotal).c_str());
            ImGui::TableSetColumnIndex(6);
            if (s.loc.empty()) {
                ImGui::TextDisabled("no loc");
            } else {
                ImGui::TextUnformatted(s.loc.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("/waypoint")) {
                    waypointVendorId_ = s.vendorId;
                    CopyWaypoint(s.loc, s.vendorName);
                }
                ImGui::SetItemTooltip("Copy /waypoint %s", s.loc.c_str());
            }
            ImGui::PopID();
        }
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (groupShopping_) {
            ImGui::Indent();
        }
        ImGui::TextUnformatted(s.itemName.c_str());
        if (s.isLimited) {
            ImGui::SameLine();
            ui::Pill("limited", kOrange);
            ImGui::SetItemTooltip("Vendor starts with a limited stock per server/zone reset; if none are "
                                  "available, another player has already bought them.");
        }
        if (!s.faction.empty()) {
            ImGui::SameLine();
            ui::Pill("faction", kRed);
            ImGui::SetItemTooltip("%s only sells to you at %s faction.\nRaise that faction first, or this vendor "
                                  "will refuse to trade.",
                                  s.vendorName.c_str(), s.faction.c_str());
        }
        if (groupShopping_) {
            ImGui::Unindent();
        }
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.isFree ? "Free" : (s.priceEachCp > 0 ? FormatCopper(s.priceEachCp).c_str() : "unknown"));
        ImGui::TableNextColumn();
        ImGui::Text("%d", s.count);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.isFree ? "Free" : FormatCopper(s.totalCp).c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.vendorName.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.zoneShort.c_str());
        ZoneRouteTooltip(s.zoneShort, s.zoneFull);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.loc.c_str());
    }
    ImGui::EndTable();
}

void MainWindow::DrawShoppingWindow() {
    if (!shoppingOpen_) {
        return;
    }
    const float font = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(font * 34.0f, font * 40.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(font * 24.0f, font * 14.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (shoppingFocus_) {
        ImGui::SetNextWindowFocus();
        shoppingFocus_ = false;
    }
    // Its own OS window with a native title bar, like the Crafting Guide.
    ImGuiWindowClass windowClass;
    windowClass.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge;
    windowClass.ViewportFlagsOverrideClear = ImGuiViewportFlags_NoDecoration | ImGuiViewportFlags_NoTaskBarIcon;
    ImGui::SetNextWindowClass(&windowClass);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool visible = ImGui::Begin("Shopping List###shoppingList", &shoppingOpen_,
                                      ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);
    ImGui::PopStyleVar(2);
    if (!visible) {
        ImGui::End();
        return;
    }
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        shoppingOpen_ = false;
    }

    // Zone -> merchant -> lines, in shopping-list order.
    struct Merchant {
        const ShoppingLine* first = nullptr;
        std::vector<const ShoppingLine*> lines;
        std::int64_t totalCp = 0;
        int bought = 0;
    };
    struct Zone {
        const ShoppingLine* first = nullptr;
        std::vector<Merchant> merchants;
        std::int64_t totalCp = 0;
    };
    std::vector<Zone> zones;
    std::int64_t totalCp = 0;
    std::int64_t leftCp = 0;
    int boughtLines = 0;
    for (const ShoppingLine& s : plan_.shopping) {
        auto zone = std::find_if(zones.begin(), zones.end(), [&](const Zone& z) { return z.first->zoneFull == s.zoneFull; });
        if (zone == zones.end()) {
            zones.push_back({&s, {}, 0});
            zone = zones.end() - 1;
        }
        auto merchant = std::find_if(zone->merchants.begin(), zone->merchants.end(),
                                     [&](const Merchant& m) { return m.first->vendorId == s.vendorId; });
        if (merchant == zone->merchants.end()) {
            zone->merchants.push_back({&s, {}, 0, 0});
            merchant = zone->merchants.end() - 1;
        }
        const bool bought = shoppingBought_.count({s.vendorId, s.itemId}) > 0;
        merchant->lines.push_back(&s);
        merchant->totalCp += s.totalCp;
        merchant->bought += bought ? 1 : 0;
        zone->totalCp += s.totalCp;
        totalCp += s.totalCp;
        leftCp += bought ? 0 : s.totalCp;
        boughtLines += bought ? 1 : 0;
    }
    size_t merchantCount = 0;
    for (const Zone& z : zones) {
        merchantCount += z.merchants.size();
    }

    // Toolbar, like the Crafting Guide's pager row.
    if (ImGui::Button("Expand all")) {
        shoppingSetOpen_ = 1;
    }
    ImGui::SameLine();
    if (ImGui::Button("Collapse all")) {
        shoppingSetOpen_ = 0;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(shoppingBought_.empty());
    if (ImGui::Button("Clear ticks")) {
        shoppingBought_.clear();
    }
    ImGui::EndDisabled();
    const char* copyLabel = "Copy as text";
    SameLineRightAligned(ImGui::CalcTextSize(copyLabel).x + ImGui::GetStyle().FramePadding.x * 2.0f);
    if (ImGui::Button(copyLabel)) {
        ImGui::SetClipboardText(engine_.ShoppingText(plan_).c_str());
        SetStatus("Shopping list copied to the clipboard");
    }
    ImGui::Separator();
    ImGui::Spacing();

    // Header, like the Crafting Guide's recipe header.
    const float gap = ImGui::GetFontSize() * 1.5f;
    ui::Heading("Shopping list", 1.3f);
    ImGui::TextDisabled("%zu item%s  |  %zu merchant%s  |  %zu zone%s", plan_.shopping.size(),
                        plan_.shopping.size() == 1 ? "" : "s", merchantCount, merchantCount == 1 ? "" : "s",
                        zones.size(), zones.size() == 1 ? "" : "s");
    ImGui::TextDisabled("Total");
    ImGui::SameLine();
    ImGui::TextColored(kGold, "%s", FormatCopper(totalCp).c_str());
    ImGui::SameLine(0.0f, gap);
    ImGui::TextDisabled("Ticked");
    ImGui::SameLine();
    ImGui::TextColored(boughtLines > 0 ? kGreen : ImGui::GetStyleColorVec4(ImGuiCol_Text), "%d", boughtLines);
    ImGui::SameLine(0.0f, gap);
    ImGui::TextDisabled("Left to buy");
    ImGui::SameLine();
    if (leftCp > 0) {
        ImGui::TextColored(kGold, "%s", FormatCopper(leftCp).c_str());
    } else {
        ImGui::TextColored(kGreen, "nothing");
    }
    if (!sessionPurchases_.empty()) {
        std::int64_t spent = 0;
        int units = 0;
        for (const auto& p : sessionPurchases_) {
            spent += p.priceCp;
            units += p.count;
        }
        ImGui::TextDisabled("Bought this session");
        ImGui::SameLine();
        ImGui::TextColored(kGreen, "%d item%s for %s", units, units == 1 ? "" : "s", FormatCopper(spent).c_str());
        if (ImGui::BeginItemTooltip()) {
            ImGui::TextDisabled("Seen in the EverQuest log; already taken off this list.");
            for (const auto& p : sessionPurchases_) {
                ImGui::Text("%d x %s  from %s  (%s)", p.count, p.itemName.c_str(), p.merchant.c_str(),
                            FormatCopper(p.priceCp).c_str());
            }
            ImGui::EndTooltip();
        }
    }
    const bool justCopied = ImGui::GetTime() - shoppingCopiedAt_ < 5.0;
    if (justCopied) {
        ImGui::TextColored(kGreen, "Copied the /waypoint. Paste it into EverQuest chat.");
    } else {
        ImGui::TextDisabled("Click a merchant to copy its /waypoint. The arrow folds the merchant away.");
    }
    ImGui::Spacing();

    if (zones.empty()) {
        ImGui::SeparatorText("Nothing to buy");
        if (QueueSize() == 0) {
            ImGui::TextDisabled("Your queue is empty, so there is nothing to buy.");
        } else if (!sessionPurchases_.empty()) {
            ImGui::TextColored(kGreen, "All bought! You have everything the queue needs.");
        } else {
            ImGui::TextDisabled("You have everything the queue needs.");
        }
        ImGui::End();
        return;
    }

    if (ImGui::BeginChild("##shoppingItems", ImVec2(0.0f, 0.0f))) {
        int merchantIndex = 0;
        for (const Zone& zone : zones) {
            const std::string& zoneName = zone.first->zoneFull.empty() ? zone.first->zoneShort : zone.first->zoneFull;
            const std::string zoneHeading = zoneName + "  -  " + FormatCopper(zone.totalCp);
            ImGui::SeparatorText(zoneHeading.c_str());
            ZoneRouteTooltip(zone.first->zoneShort, zone.first->zoneFull);

            for (const Merchant& m : zone.merchants) {
                const ShoppingLine& v = *m.first;
                const bool done = m.bought == static_cast<int>(m.lines.size());
                ImGui::PushID(v.vendorId);
                if (shoppingSetOpen_ >= 0) {
                    // 1 = expand all, 0 = collapse all, 2 = only the very first merchant open.
                    ImGui::SetNextItemOpen(shoppingSetOpen_ == 1 || (shoppingSetOpen_ == 2 && merchantIndex == 0));
                }
                ++merchantIndex;
                // A step-style bar: the arrow folds it, a click on the name copies the waypoint.
                char bar[256];
                std::snprintf(bar, sizeof(bar), "%s  -  %zu item%s###merchant", v.vendorName.c_str(), m.lines.size(),
                              m.lines.size() == 1 ? "" : "s");
                if (done) {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                }
                const bool open = ImGui::CollapsingHeader(
                    bar, ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_AllowOverlap |
                             (merchantIndex == 1 ? ImGuiTreeNodeFlags_DefaultOpen : 0));
                if (done) {
                    ImGui::PopStyleColor();
                }
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen() && !v.loc.empty()) {
                    waypointVendorId_ = v.vendorId;
                    CopyWaypoint(v.loc, v.vendorName);
                    shoppingCopiedVendor_ = v.vendorId;
                    shoppingCopiedAt_ = ImGui::GetTime();
                }
                if (ImGui::BeginItemTooltip()) {
                    if (v.loc.empty()) {
                        ImGui::TextDisabled("No location known for this merchant.");
                    } else {
                        ImGui::Text("Click to copy: /waypoint %s", v.loc.c_str());
                    }
                    if (!v.faction.empty()) {
                        ImGui::TextColored(kRed, "Needs %s faction.", v.faction.c_str());
                    }
                    if (!v.vendorNotes.empty()) {
                        ImGui::TextDisabled("%s", v.vendorNotes.c_str());
                    }
                    ImGui::EndTooltip();
                }
                // Ticked count and subtotal on the right end of the bar.
                char right[96];
                std::snprintf(right, sizeof(right), "%d/%zu items   %s", m.bought, m.lines.size(),
                              FormatCopper(m.totalCp).c_str());
                const float rightWidth = ImGui::CalcTextSize(right).x + ImGui::GetStyle().FramePadding.x * 2.0f;
                ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - rightWidth);
                ImGui::TextDisabled("%s", right);

                if (!open) {
                    ImGui::PopID();
                    continue;
                }

                // Detail line, like a guide step's container line.
                if (v.loc.empty()) {
                    ImGui::TextDisabled("No location known");
                } else {
                    ImGui::TextColored(kGold, "/waypoint %s", v.loc.c_str());
                }
                ImGui::SameLine();
                ImGui::TextDisabled("|  %s", v.zoneShort.c_str());
                ZoneRouteTooltip(v.zoneShort, v.zoneFull);
                if (justCopied && shoppingCopiedVendor_ == v.vendorId) {
                    ImGui::SameLine();
                    ui::Pill("Copied", kGreen);
                }
                if (!v.faction.empty()) {
                    ImGui::SameLine();
                    ui::Pill("Faction", kRed);
                    ImGui::SetItemTooltip("Only sells to you at %s.", v.faction.c_str());
                }
                if (done) {
                    ImGui::SameLine();
                    ui::Pill("All ticked", kGreen);
                }

                const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter |
                                              ImGuiTableFlags_BordersV | ImGuiTableFlags_SizingStretchProp;
                if (ImGui::BeginTable("items", 5, flags)) {
                    ImGui::TableSetupColumn("##ticked", ImGuiTableColumnFlags_WidthFixed);
                    ImGui::TableSetupColumn("Item", ImGuiTableColumnFlags_WidthStretch, 4.0f);
                    ImGui::TableSetupColumn("Count", ImGuiTableColumnFlags_WidthFixed);
                    ImGui::TableSetupColumn("Each", ImGuiTableColumnFlags_WidthStretch, 1.6f);
                    ImGui::TableSetupColumn("Cost", ImGuiTableColumnFlags_WidthStretch, 1.8f);
                    ImGui::TableHeadersRow();
                    for (const ShoppingLine* line : m.lines) {
                        ImGui::PushID(line->itemId);
                        ImGui::TableNextRow();
                        const std::pair<int, int> key{line->vendorId, line->itemId};
                        bool bought = shoppingBought_.count(key) > 0;

                        ImGui::TableNextColumn();
                        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2.0f, 0.0f));
                        if (ImGui::Checkbox("##bought", &bought)) {
                            if (bought) {
                                shoppingBought_.insert(key);
                            } else {
                                shoppingBought_.erase(key);
                            }
                        }
                        ImGui::PopStyleVar();
                        ImGui::SetItemTooltip("Tick when bought.");

                        ImGui::TableNextColumn();
                        if (bought) {
                            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                        }
                        if (ImGui::Selectable(line->itemName.c_str(), false, ImGuiSelectableFlags_AllowOverlap)) {
                            ShowInLookup(line->itemId, line->itemName);
                        }
                        if (bought) {
                            ImGui::PopStyleColor();
                        }
                        ImGui::SetItemTooltip("Click to see other recipes that use %s", line->itemName.c_str());
                        if (line->isLimited) {
                            ImGui::SameLine();
                            ui::Pill("limited", kOrange);
                            ImGui::SetItemTooltip("Limited stock per server/zone reset; another player may have bought it.");
                        }

                        ImGui::TableNextColumn();
                        ImGui::Text("%d", line->count);

                        ImGui::TableNextColumn();
                        if (line->isFree) {
                            ImGui::TextColored(kGreen, "Free");
                        } else if (line->priceEachCp > 0) {
                            ImGui::TextUnformatted(FormatCopper(line->priceEachCp).c_str());
                        } else {
                            ImGui::TextDisabled("unknown");
                        }

                        ImGui::TableNextColumn();
                        if (line->isFree) {
                            ImGui::TextColored(kGreen, "Free");
                        } else if (line->priceEachCp > 0) {
                            ImGui::TextColored(bought ? ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled) : kGold, "%s",
                                               FormatCopper(line->totalCp).c_str());
                        } else {
                            ImGui::TextDisabled("unknown");
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }
                ImGui::Spacing();
                ImGui::PopID();
            }
        }
        shoppingSetOpen_ = -1;
    }
    ImGui::EndChild();
    ImGui::End();
}

void MainWindow::ZoneRouteTooltip(const std::string& shortName, const std::string& fullName) {
    const char* route = FindZoneRoute(shortName);
    if (!route) {
        route = FindZoneRoute(fullName);
    }
    if (route) {
        ImGui::SetItemTooltip("How to get there:\n%s", route);
    }
}

void MainWindow::CopyWaypoint(const std::string& loc, const std::string& vendorName) {
    const std::string command = "/waypoint " + loc;
    ImGui::SetClipboardText(command.c_str());
    SetStatus("Copied \"" + command + "\" for " + vendorName + ". Paste it into EverQuest chat.");
}

void MainWindow::DrawPullTab(const std::vector<PullLine>& lines, const char* kind) {
    if (ImGui::Button("Save CSV")) {
        SaveExport(kind, RecipeEngine::PullCsv(lines));
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Items the plan uses from storage - pull these out before crafting.");
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable(kind, 3, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Item", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Count");
    ImGui::TableSetupColumn("Location");
    ImGui::TableHeadersRow();
    for (const auto& p : lines) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(p.itemName.c_str());
        ImGui::TableNextColumn();
        ImGui::Text("%d", p.count);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(p.where.empty() ? BucketName(p.bucket) : p.where.c_str());
    }
    ImGui::EndTable();
}

void MainWindow::DrawMissingTab() {
    if (ImGui::Button("Save CSV")) {
        SaveExport("missing", RecipeEngine::MissingCsv(plan_));
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Items no vendor sells: farm, forage, fish, quest or craft them.");
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("missing", 7, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Item", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Need");
    ImGui::TableSetupColumn("Inv");
    ImGui::TableSetupColumn("Bank");
    ImGui::TableSetupColumn("Depot");
    ImGui::TableSetupColumn("Action");
    ImGui::TableSetupColumn("Zone", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableHeadersRow();
    for (const auto& m : plan_.missing) {
        ImGui::PushID(m.itemId);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(m.itemName.c_str());
        if (!m.mob.empty() && ImGui::BeginItemTooltip()) {
            ImGui::Text("%s: %s", MobTooltipLabel(m.action), m.mob.c_str());
            ImGui::EndTooltip();
        }
        ImGui::TableNextColumn();
        ImGui::Text("%d", m.need);
        ImGui::TableNextColumn();
        ImGui::Text("%d", m.inventory);
        ImGui::TableNextColumn();
        ImGui::Text("%d", m.bank);
        ImGui::TableNextColumn();
        ImGui::Text("%d", m.depot);
        ImGui::TableNextColumn();
        ImGui::TextColored(kOrange, "%s", m.action.c_str());
        ImGui::TableNextColumn();
        if (!m.zone.empty()) {
            ImGui::TextUnformatted(m.zone.c_str());
            ZoneRouteTooltip({}, m.zone);
            ImGui::SameLine();
        }
        DrawZamItemLink(m.itemName, m.itemId, m.zamItemId);
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void MainWindow::LoadQueueFile(const fs::path& file, bool replace) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        queueFileMessage_ = "Could not read " + file.string();
        return;
    }
    std::ostringstream text;
    text << in.rdbuf();
    const QueueImport loaded = engine_.ParseQueueCsv(text.str());
    if (replace) {
        QueueClear();
    }
    for (const auto& [id, runs] : loaded.rows) {
        if (Crafting()) {
            const Recipe* r = catalog_.FindRecipe(id);
            cfg_.craftQueue[id] = runs * std::max(1, r ? r->outputQuantity : 1);
        } else {
            cfg_.queuedRecipes.insert(id);
        }
    }
    const std::string name = file.stem().string();
    queueFileMessage_ = (replace ? "Loaded " : "Added ") + std::to_string(loaded.rows.size()) + " recipe" +
                        (loaded.rows.size() == 1 ? "" : "s") + " from " + name + ".";
    if (!loaded.unmatched.empty()) {
        queueFileMessage_ += " " + std::to_string(loaded.unmatched.size()) + " row" +
                             (loaded.unmatched.size() == 1 ? " was" : "s were") + " not found:";
        for (size_t i = 0; i < loaded.unmatched.size() && i < 10; ++i) {
            queueFileMessage_ += "\n  " + loaded.unmatched[i];
        }
        if (loaded.unmatched.size() > 10) {
            queueFileMessage_ += "\n  ...";
        }
    }
    SetStatus(queueFileMessage_.substr(0, queueFileMessage_.find('\n')));
}

void MainWindow::DrawQueueFileButtons() {
    ImGui::BeginDisabled(QueueSize() == 0);
    if (ImGui::Button("Save as...")) {
        ImGui::OpenPopup("saveQueue");
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Save this queue under a name (queues\\<name>.csv) to load again later or share.");
    ImGui::SameLine();
    if (ImGui::Button("Load...")) {
        queueFileMessage_.clear();
        ImGui::OpenPopup("loadQueue");
    }
    ImGui::SetItemTooltip("Load a saved queue. ShareCraft craft lists (Runs,RecipeID,Recipe) load too.");

    if (ImGui::BeginPopup("saveQueue")) {
        ImGui::TextUnformatted("Queue name");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        InputString("##queueName", "e.g. Tailoring PoK only", queueFileName_);
        const bool enter = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Enter);
        std::string clean;
        for (char c : queueFileName_) {
            if (std::string_view("<>:\"/\\|?*").find(c) == std::string_view::npos && static_cast<unsigned char>(c) >= 32) {
                clean += c;
            }
        }
        clean = Trim(clean);
        const fs::path file = QueuesDir() / (clean + ".csv");
        std::error_code ec;
        if (!clean.empty() && fs::exists(file, ec)) {
            ImGui::TextColored(kOrange, "Replaces the saved queue \"%s\".", clean.c_str());
        }
        ImGui::BeginDisabled(clean.empty());
        if (ui::PrimaryButton("Save") || (enter && !clean.empty())) {
            fs::create_directories(QueuesDir(), ec);
            std::vector<int> ids = QueueOrder();
            for (int id : QueuedIds()) {
                if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
                    ids.push_back(id);
                }
            }
            std::ofstream out(file, std::ios::binary);
            out << engine_.QueueCsv(ids, QueueQuantities());
            SetStatus(out ? "Saved queue " + file.string() : "Could not write " + file.string());
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (ImGui::BeginPopup("loadQueue")) {
        std::vector<fs::path> files;
        std::error_code ec;
        for (fs::directory_iterator it(QueuesDir(), ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_regular_file(ec) && ToLower(it->path().extension().string()) == ".csv") {
                files.push_back(it->path());
            }
        }
        std::sort(files.begin(), files.end());
        if (files.empty()) {
            ImGui::TextDisabled("No saved queues yet. Save one, or put a .csv file in:\n%s",
                                QueuesDir().string().c_str());
        }
        fs::path toDelete;
        if (!files.empty() && ImGui::BeginTable("queueFiles", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
            for (const auto& file : files) {
                ImGui::PushID(file.string().c_str());
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(file.stem().string().c_str());
                ImGui::TableNextColumn();
                if (ImGui::SmallButton("Replace queue")) {
                    LoadQueueFile(file, true);
                }
                ImGui::SetItemTooltip("Clear the current queue, then load this one.");
                ImGui::TableNextColumn();
                if (ImGui::SmallButton("Add to queue")) {
                    LoadQueueFile(file, false);
                }
                ImGui::SetItemTooltip("Add this queue's recipes to the current queue.");
                ImGui::TableNextColumn();
                if (ImGui::SmallButton("Delete")) {
                    toDelete = file;
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        if (!toDelete.empty()) {
            fs::remove(toDelete, ec);
            queueFileMessage_ = "Deleted " + toDelete.stem().string() + ".";
        }
        if (!queueFileMessage_.empty()) {
            ImGui::Separator();
            ImGui::TextUnformatted(queueFileMessage_.c_str());
        }
        if (ImGui::Button("Close")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void MainWindow::DrawQueueTab() {
    ImGui::BeginDisabled(QueueSize() == 0);
    if (ui::PrimaryButton("Crafting guide")) {
        OpenQueueGuide();
    }
    ImGui::SetItemTooltip("Step through every queued recipe, sub-combines included.");
    ImGui::SameLine();
    if (ui::DangerButton(ui::WithIcon(Icon::Delete, "Clear queue").c_str())) {
        QueueClear();
        SetStatus("Queue cleared");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    DrawQueueFileButtons();
    ImGui::SameLine();
    ImGui::Checkbox("Group by container", &cfg_.groupByContainer);
    ImGui::SetItemTooltip("Order the queue and crafting guide by station (Forge, Kiln, Loom...) so you finish\n"
                          "everything at one station before walking to the next. Off: by skill, then trivial.");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", Crafting() ? "Set how many of each item to make; the shopping list and guide follow."
                                         : "Learned recipes drop out of the plan automatically after a reload.");
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("queue", Crafting() ? 7 : 6, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Recipe", ImGuiTableColumnFlags_WidthStretch);
    if (Crafting()) {
        ImGui::TableSetupColumn("Make");
    }
    ImGui::TableSetupColumn("Skill");
    ImGui::TableSetupColumn("Container");
    ImGui::TableSetupColumn("Trivial");
    ImGui::TableSetupColumn("Status");
    ImGui::TableSetupColumn("##remove");
    ImGui::TableHeadersRow();
    // Guide order first; recipes already learned (left out of the guide) after them.
    std::vector<int> rows = QueueOrder();
    for (int id : QueuedIds()) {
        if (std::find(rows.begin(), rows.end(), id) == rows.end()) {
            rows.push_back(id);
        }
    }
    int removeId = 0;
    for (int id : rows) {
        const auto it = catalog_.recipes.find(id);
        if (it == catalog_.recipes.end()) {
            continue;
        }
        const Recipe& r = it->second;
        ImGui::PushID(id);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (ImGui::Selectable(r.name.c_str(), selectedRecipe_ == id)) {
            OpenGuide(id);
        }
        if (Crafting()) {
            ImGui::TableNextColumn();
            DrawQuantityInput(r);
        }
        ImGui::TableNextColumn();
        const Tradeskill* skill = catalog_.FindTradeskill(r.tradeskillId);
        ImGui::TextUnformatted(skill ? skill->name.c_str() : "");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(r.container.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(TrivialText(r.trivial).c_str());
        ImGui::TableNextColumn();
        if (!Crafting() && engine_.IsKnown(id)) {
            ui::Pill("Learned", kGreen);
        } else {
            const Craftability status = engine_.Evaluate(r, cfg_).status;
            ui::Pill(CraftabilityLabel(status), StatusColor(status));
        }
        ImGui::TableNextColumn();
        if (ImGui::SmallButton("Remove")) {
            removeId = id;
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
    if (removeId != 0) {
        QueueRemove(removeId);
    }
}

} // namespace eq
