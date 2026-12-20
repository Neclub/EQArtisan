#include "ui/MainWindow.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

#include <imgui.h>
#include <imgui_internal.h>

#include "core/Currency.hpp"
#include "core/TextUtil.hpp"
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
void SameLineRightAligned(float itemWidth) {
    const float lineEnd = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + ImGui::GetStyle().ItemSpacing.x;
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - itemWidth;
    ImGui::SameLine(std::max(lineEnd, right));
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

void DrawZamItemLink(const std::string& itemName) {
    const std::string url = ZamItemSearchUrl(itemName);
    ImGui::TextLinkOpenURL("ZAM", url.c_str());
    ImGui::SetItemTooltip("Look up %s on ZAM to see where it drops or is sold", itemName.c_str());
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
}

void MainWindow::LoadCharacter() {
    if (cfg_.character.empty() || cfg_.eqDirectory.empty()) {
        return;
    }
    if (booksCharacter_ != cfg_.character) {
        booksCharacter_ = cfg_.character;
        booksAnswered_.clear();
    }
    character_ = EQFileParser::LoadCharacter(cfg_.eqDirectory, cfg_.character);
    characterLoaded_ = true;
    engine_.SetCharacter(&character_);
    watcher_.Watch(cfg_.eqDirectory, cfg_.character);
    lastReload_ = NowClock();
    ++dataGeneration_;

    size_t learned = 0;
    for (const auto& [skill, list] : character_.learnedBySkill) {
        learned += list.size();
    }
    std::string text = "Loaded " + cfg_.character + ": " + std::to_string(learned) + " learned recipes";
    text += character_.hasInventory ? ", " + std::to_string(character_.inventory.size()) + " inventory stacks"
                                    : ", no inventory file (run /outputfile inventory)";
    SetStatus(text);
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

void MainWindow::RefreshRowsIfNeeded() {
    std::ostringstream key;
    key << dataGeneration_ << '|' << cfg_.selectedTradeskill << '|' << cfg_.haveMaterialsOnly << cfg_.pokOnly
        << cfg_.skipBugged << cfg_.skipUserSkipped << cfg_.includeBank << cfg_.includeSharedBank
        << cfg_.includeDepot << cfg_.includeKeyring << cfg_.isShaman << cfg_.isRogue << cfg_.isGnome
        << static_cast<int>(cfg_.subCombineMode) << static_cast<int>(cfg_.sourceFilter) << '|' << cfg_.minTrivial
        << '|' << cfg_.maxTrivial << '|' << cfg_.expansionFilter << '|' << cfg_.searchText << '|'
        << cfg_.userSkippedRecipes.size() << '|' << cfg_.craftBookRecipes << cfg_.hideMaxed;
    if (key.str() == rowsKey_) {
        return;
    }
    rowsKey_ = key.str();
    if (cfg_.selectedTradeskill == kAllTradeskills) {
        unknownRows_.clear();
        for (const auto& skill : catalog_.tradeskills) {
            if (IsSkillShown(skill)) {
                auto rows = engine_.UnknownRecipes(skill.id, cfg_);
                unknownRows_.insert(unknownRows_.end(), rows.begin(), rows.end());
            }
        }
    } else {
        unknownRows_ = engine_.UnknownRecipes(cfg_.selectedTradeskill, cfg_);
    }
    SortRows();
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
    for (int id : cfg_.queuedRecipes) {
        const auto it = catalog_.recipes.find(id);
        if (it != catalog_.recipes.end() && !engine_.IsKnown(id)) {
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
    return ids;
}

std::vector<int> MainWindow::PlanRecipeIds() const {
    if (planSource_ == PlanSource::Queue) {
        // Same order as the crafting guide, so both share owned items out the same way.
        std::vector<int> ids = QueueOrder();
        if (cfg_.subCombineMode == SubCombineMode::Recursive) {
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
    key << rowsKey_ << '|' << static_cast<int>(planSource_) << '|' << cfg_.batchReservation << '|';
    for (int id : ids) {
        key << id << ',';
    }
    if (key.str() == planKey_) {
        return;
    }
    planKey_ = key.str();
    plan_ = engine_.BuildPlan(ids, cfg_);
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
        } else {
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
                 << (b->priceCp > 0 ? FormatCopper(b->priceCp) : std::string("price unknown")) << '\n';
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
    if (ImGui::BeginTable("missingBooks", 7, flags)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Book", ImGuiTableColumnFlags_WidthStretch, 2.2f);
        ImGui::TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("New recipes", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Price", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Vendor", ImGuiTableColumnFlags_WidthStretch, 1.3f);
        ImGui::TableSetupColumn("Location", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        for (const MissingBook* b : shown) {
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
            if (b->priceCp > 0) {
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
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

void MainWindow::Draw() {
    if (characterLoaded_ && cfg_.autoReload && watcher_.Poll(kReloadIntervalSeconds)) {
        LoadCharacter();
    }

    RefreshRowsIfNeeded();
    RefreshGuidesIfNeeded();
    RefreshPlanIfNeeded();
    std::ostringstream booksKey;
    booksKey << dataGeneration_ << '|' << cfg_.isShaman << cfg_.isRogue << cfg_.isGnome << cfg_.pokOnly;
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
    DrawMissingBooks();
    DrawBookPopup();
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

    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 1.5f);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
    InputString("##search", ui::WithIcon(Icon::Search, "Search recipes or components").c_str(), cfg_.searchText);
    ImGui::SameLine();
    int bookCount = 0;
    for (const MissingBook& b : missingBooks_) {
        bookCount += !missingBooksPrizeOnly_ || b.prizeRecipes > 0 ? 1 : 0;
    }
    if (ui::BadgeButton(ui::WithIcon(Icon::Library, "Missing books").c_str(), bookCount, !missingBooksSeen_)) {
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
    ImGui::SetNextWindowSizeConstraints(ImVec2(ImGui::GetFontSize() * 30.0f, 0.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (!ImGui::BeginPopup("settings")) {
        return;
    }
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
    ImGui::Checkbox("Gnome (Tinkering)", &cfg_.isGnome);

    ImGui::Spacing();
    ui::Heading("Count items stored in");
    ImGui::TextDisabled("Storage that counts as owned. Items found there show on the Bank and Depot tabs.");
    ImGui::Checkbox("Bank", &cfg_.includeBank);
    ImGui::SameLine();
    ImGui::Checkbox("Shared bank", &cfg_.includeSharedBank);
    ImGui::SameLine();
    ImGui::Checkbox("Depot", &cfg_.includeDepot);
    ImGui::SameLine();
    ImGui::Checkbox("Keyring tools", &cfg_.includeKeyring);

    ImGui::Spacing();
    ui::Heading("Shopping and display");
    OptionCheckbox("Have materials only", &cfg_.haveMaterialsOnly,
                   "Only show recipes you can combine right now. Returned tools need one copy.");
    OptionCheckbox("PoK only", &cfg_.pokOnly,
                   "Only show recipes whose missing components are all sold in Plane of Knowledge, and "
                   "only shop at PoK vendors. Anything else moves to the Missing tab.");
    OptionCheckbox("Hide maxed skills", &cfg_.hideMaxed, "Hide tradeskills already at 350 (250 for Fishing).");

    DrawUpdateSettings();
    ImGui::EndPopup();
}

void MainWindow::DrawUpdateSettings() {
    using State = UpdateChecker::State;
    ImGui::Spacing();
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
    shown += (target - shown) * std::min(1.0f, ImGui::GetIO().DeltaTime * 12.0f);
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
    ImGui::SeparatorText("Tradeskills");
    if (ImGui::BeginTable("skills", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthStretch, 1.1f);
        ImGui::TableSetupColumn("Level", ImGuiTableColumnFlags_WidthStretch, 1.1f);
        ImGui::TableSetupColumn("Known", ImGuiTableColumnFlags_WidthStretch, 0.5f);
        ImGui::TableSetupColumn("Next", ImGuiTableColumnFlags_WidthStretch, 0.4f);
        ImGui::TableHeadersRow();
        for (const auto& skill : catalog_.tradeskills) {
            if (!IsSkillShown(skill)) {
                continue;
            }
            const SkillProgress p = engine_.Progress(skill.id);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(skill.id);
            if (ImGui::Selectable(skill.name.c_str(), cfg_.selectedTradeskill == skill.id,
                                  ImGuiSelectableFlags_SpanAllColumns)) {
                cfg_.selectedTradeskill = skill.id;
            }
            if (ImGui::BeginItemTooltip()) {
                if (const ProgressionCurve* curve = FindProgressionCurve(skill.name)) {
                    ImGui::Text("%s: %d known recipes (front loaded, ~%.1f per point after %d)",
                                skill.name.c_str(), p.knownCount, curve->lateRecipesPerPoint,
                                skill.baseCap + curve->frontPoints);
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
            ImGui::TableNextColumn();
            if (p.isMaxed) {
                ImGui::TextColored(kGreen, "max");
            } else {
                ImGui::Text("%d", p.recipesToNextPoint);
            }
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    ImGui::TextDisabled("Catalog: %s", catalog_.source.empty() ? "(none)" : catalog_.source.c_str());
}

void MainWindow::DrawRecipeLinks(const Recipe& recipe) {
    char url[160];
    bool any = false;
    if (recipe.eqtcItemId > 0) {
        std::snprintf(url, sizeof(url), "http://eqtraders.com/items/show_item.php?item=%d", recipe.eqtcItemId);
        ImGui::TextLinkOpenURL("EQTC", url);
        any = true;
    }
    if (recipe.zamRecipeId > 0) {
        if (any) {
            ImGui::SameLine();
        }
        std::snprintf(url, sizeof(url), "https://everquest.allakhazam.com/db/recipe.html?recipe=%d",
                      recipe.zamRecipeId);
        ImGui::TextLinkOpenURL("ZAM", url);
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
        OptionCheckbox("Batch reservation", &cfg_.batchReservation,
                       "An item you own is only used once across the whole plan. Turn off to check each "
                       "recipe against your full inventory.");
        OptionCheckbox("Craft book recipes", &cfg_.craftBookRecipes,
                       "Off: recipes taught by a recipe book show as 'Scribe book' and stay off the shopping "
                       "list. Turn on to craft them anyway.");
        OptionCheckbox("Skip bugged", &cfg_.skipBugged, "Hide recipes the catalog flags as bugged.");
        OptionCheckbox("Skip skipped", &cfg_.skipUserSkipped, "Hide recipes you marked with Skip.");
        ImGui::EndPopup();
    }

    if (skill && ImGui::CollapsingHeader("Recipe books and freebie NPCs")) {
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
        std::snprintf(unknownLabel, sizeof(unknownLabel), "Unknown (%zu)###unknown", unknownRows_.size());
        if (ImGui::BeginTabItem(unknownLabel)) {
            DrawUnknownTable();
            ImGui::EndTabItem();
        }
        const auto knownCount = KnownRows().size();
        char knownLabel[64];
        std::snprintf(knownLabel, sizeof(knownLabel), "Known (%zu)###known", knownCount);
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
            if (row.status != Craftability::NoData && cfg_.queuedRecipes.insert(row.recipe->id).second) {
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
    const bool allSkills = cfg_.selectedTradeskill == kAllTradeskills;
    ImGui::BeginDisabled(allSkills);
    if (ui::PrimaryButton(ui::WithIcon(Icon::Add, "+1 Skill Point").c_str())) {
        const auto picked = engine_.SelectNextSkillPoint(cfg_.selectedTradeskill, cfg_);
        for (int id : picked) {
            cfg_.queuedRecipes.insert(id);
        }
        planSource_ = PlanSource::Queue;
        const Tradeskill* skill = catalog_.FindTradeskill(cfg_.selectedTradeskill);
        SetStatus(picked.empty() ? std::string("Nothing to add: skill is maxed or no recipes with data match the filters")
                                 : "Queued " + std::to_string(picked.size()) + " cheapest recipes for the next " +
                                       (skill ? skill->name : std::string("skill")) + " point");
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip(allSkills ? "Pick a single tradeskill to use +1 Skill Point."
                                    : "Queue the cheapest unknown recipes (craftable now first, then cheapest to buy)\n"
                                      "needed for the next post-cap point in the selected tradeskill.");
    ImGui::SameLine();
    ImGui::BeginDisabled(cfg_.queuedRecipes.empty());
    if (ui::DangerButton(ui::WithIcon(Icon::Delete, "Clear queue").c_str())) {
        cfg_.queuedRecipes.clear();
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
    ImGui::TextDisabled("%zu queued", cfg_.queuedRecipes.size());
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
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(unknownRows_.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const RecipeRow& row = unknownRows_[static_cast<size_t>(i)];
            const Recipe& r = *row.recipe;
            ImGui::PushID(r.id);
            ImGui::TableNextRow();

            ImGui::TableNextColumn();
            bool queued = cfg_.queuedRecipes.count(r.id) > 0;
            if (ImGui::Checkbox("##q", &queued)) {
                if (queued) {
                    cfg_.queuedRecipes.insert(r.id);
                } else {
                    cfg_.queuedRecipes.erase(r.id);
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
            if (row.usesOwnedNonVendorItem) {
                ImGui::SameLine();
                ui::Pill("owned", kCyan);
                ImGui::SetItemTooltip("Uses a non-merchant item you already own - a good way to use up "
                                      "drops or farmed items.");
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
            if (ImGui::SmallButton("Skip")) {
                skipRequest = r.id;
            }
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
    if (skipRequest != 0) {
        cfg_.userSkippedRecipes.insert(skipRequest);
        cfg_.queuedRecipes.erase(skipRequest);
        SetStatus("Skipped recipe " + std::to_string(skipRequest) + ". Untick 'Skip skipped' to see it again.");
    }
}

void MainWindow::DrawKnownTable() {
    const auto rows = KnownRows();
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
    if (ImGui::SmallButton(label.c_str())) {
        if (favorite) {
            cfg_.favoriteRecipes.erase(recipeId);
        } else {
            cfg_.favoriteRecipes.insert(recipeId);
        }
    }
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

    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("favorites", 9, flags)) {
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
    for (const Recipe* r : favorites) {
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
    std::ostringstream key;
    key << rowsKey_ << '|' << cfg_.batchReservation << '|';
    for (int id : ids) {
        key << id << ',';
    }
    if (key.str() == guidesKey_) {
        return;
    }
    guidesKey_ = key.str();
    guides_ = engine_.BuildQueueGuides(ids, cfg_);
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
    std::vector<CraftGuide> preview;
    if (!guide && catalog_.recipes.count(selectedRecipe_)) {
        preview = engine_.BuildCraftGuides({selectedRecipe_}, cfg_);
        guide = preview.empty() ? nullptr : &preview.front();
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
    ImGui::SetNextWindowSizeConstraints(ImVec2(font * 36.0f, font * 20.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (guideFocus_) {
        ImGui::SetNextWindowFocus();
        guideFocus_ = false;
    }
    // Always its own OS window with a native title bar, so it can sit beside the game.
    ImGuiWindowClass windowClass;
    windowClass.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge;
    windowClass.ViewportFlagsOverrideClear = ImGuiViewportFlags_NoDecoration | ImGuiViewportFlags_NoTaskBarIcon;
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

    DrawGuidePager(page);
    ImGui::Separator();
    ImGui::Spacing();

    if (!guide) {
        ImGui::TextDisabled("%s", cfg_.queuedRecipes.empty()
                                      ? "Your queue is empty. Tick recipes in the Unknown list or use +1 Skill Point."
                                      : "Every queued recipe is learned or comes from a recipe book. Nothing to craft.");
        ImGui::End();
        return;
    }
    const Recipe& r = *guide->recipe;
    DrawGuideHeader(*guide, cfg_.queuedRecipes.count(r.id) > 0);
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
        ImGui::End();
        return;
    }
    if (engine_.IsKnown(r.id)) {
        ImGui::TextColored(kGreen, "You already know this recipe, so there is nothing to craft.");
        ImGui::End();
        return;
    }
    if (guide->status == Craftability::ScribeBook) {
        std::string book = r.recipeBook;
        std::replace(book.begin(), book.end(), '_', ' ');
        ImGui::TextColored(kCyan, "Learned by scribing %s - no crafting needed.", book.c_str());
        ImGui::TextDisabled("Turn on 'Craft book recipes' in Planning options to craft it anyway.");
        ImGui::End();
        return;
    }
    if (guide->status == Craftability::NoData) {
        ImGui::TextColored(kGrey, "The catalog has no component list for this recipe yet.");
        ImGui::End();
        return;
    }
    if (guide->steps.size() > 1 && cfg_.subCombineMode == SubCombineMode::Direct) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(kYellow, "The shopping list leaves sub-combine ingredients out.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Include them")) {
            cfg_.subCombineMode = SubCombineMode::Recursive;
        }
        ImGui::SetItemTooltip("Turns on Recursive sub-combines in Planning options.");
    }

    char heading[64];
    std::snprintf(heading, sizeof(heading), "%zu step%s, in order", guide->steps.size(),
                  guide->steps.size() == 1 ? "" : "s");
    ImGui::SeparatorText(heading);
    ImGui::PushID(r.id);
    if (ImGui::BeginChild("steps", ImVec2(0.0f, 0.0f))) {
        for (size_t i = 0; i < guide->steps.size(); ++i) {
            DrawGuideStep(guide->steps[i], static_cast<int>(i) + 1, static_cast<int>(guide->steps.size()),
                          guide->steps);
        }
    }
    ImGui::EndChild();
    ImGui::PopID();
    ImGui::End();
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
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    if (page >= 0) {
        ImGui::Text("Recipe %d of %d", page + 1, count);
    } else {
        ImGui::TextDisabled("%s", count > 0 ? "Not in the queue" : "Queue is empty");
    }
    ImGui::SameLine();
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

    ImGui::SameLine(0.0f, ImGui::GetFontSize());
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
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
        ImGui::SameLine();
        ui::Pill((std::to_string(guides_.bookRecipes.size()) + " from books").c_str(), kCyan);
        ImGui::SetItemTooltip("Queued recipes taught by a recipe book are scribed, not crafted, so they get no "
                              "page here. See the Books tab in Results.");
    }
    if (!guides_.learnedInSteps.empty()) {
        ImGui::SameLine();
        ui::Pill((std::to_string(guides_.learnedInSteps.size()) + " inside other recipes").c_str(), kCyan);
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

    // Queue action, right-aligned.
    const auto it = catalog_.recipes.find(selectedRecipe_);
    if (it == catalog_.recipes.end()) {
        return;
    }
    const int id = selectedRecipe_;
    const bool inQueue = cfg_.queuedRecipes.count(id) > 0;
    if (!inQueue && engine_.IsKnown(id)) {
        return;
    }
    const char* label = inQueue ? "Remove from queue" : "Add to queue";
    SameLineRightAligned(ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f);
    if (inQueue) {
        if (ImGui::Button(label)) {
            cfg_.queuedRecipes.erase(id);
            SetStatus("Removed " + it->second.name + " from the queue");
        }
        ImGui::SetItemTooltip("Use this once the combine succeeds. Reloading after /outputfile recipes also\n"
                              "drops learned recipes from the guide automatically.");
    } else if (ui::PrimaryButton(label)) {
        cfg_.queuedRecipes.insert(id);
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
    if (known) {
        ui::Pill("Learned", kGreen);
    } else {
        ui::Pill(CraftabilityLabel(guide.status), StatusColor(guide.status));
    }
    if (!inQueue && !known) {
        ImGui::SameLine();
        ui::Pill("Not queued", kGrey);
    }
    if (r.isBugged) {
        ImGui::SameLine();
        ui::Pill("Bugged", kOrange);
    }
    ImGui::SameLine(0.0f, ImGui::GetFontSize());
    DrawRecipeLinks(r);
    ImGui::Spacing();

    // The containers are what you need to have on hand, so make them stand out.
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Container");
    ImGui::SameLine();
    ui::PushBold(1.15f);
    ImGui::TextColored(kGold, "%s", r.container.empty() ? "-" : r.container.c_str());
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
        for (const auto& c : others) {
            list += (list.empty() ? "" : ", ") + c;
        }
        ImGui::SameLine();
        ImGui::TextColored(kGold, "+ %s", list.c_str());
        ImGui::SetItemTooltip("Sub-combines in this guide use these containers too.");
    }
    ImGui::SameLine(0.0f, gap);
    ImGui::TextDisabled("Yield");
    ImGui::SameLine();
    ImGui::Text("%d", r.outputQuantity);

    if (!guide.steps.empty()) {
        int combines = 0;
        for (const CraftStep& step : guide.steps) {
            combines += step.combines;
        }
        ImGui::TextDisabled("Combines");
        ImGui::SameLine();
        ImGui::Text("%d", combines);
        ImGui::SameLine(0.0f, gap);
        ImGui::TextDisabled("To buy");
        ImGui::SameLine();
        if (guide.buyCostCp > 0) {
            ImGui::TextColored(kGold, "%s", FormatCopper(guide.buyCostCp).c_str());
        } else {
            ImGui::TextColored(kGreen, "nothing");
        }
        ImGui::SameLine(0.0f, gap);
        ImGui::TextDisabled("To farm");
        ImGui::SameLine();
        if (guide.itemsToFarm > 0) {
            ImGui::TextColored(kOrange, "%d item%s", guide.itemsToFarm, guide.itemsToFarm == 1 ? "" : "s");
        } else {
            ImGui::TextColored(kGreen, "nothing");
        }
    }

    auto detail = [](const char* label, const std::string& value, const ImVec4* color) {
        ImGui::TextDisabled("%s", label);
        ImGui::SameLine();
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

    if (!known) {
        bool skipped = cfg_.userSkippedRecipes.count(r.id) > 0;
        if (ImGui::Checkbox("Skip this recipe", &skipped)) {
            if (skipped) {
                cfg_.userSkippedRecipes.insert(r.id);
                cfg_.queuedRecipes.erase(r.id);
            } else {
                cfg_.userSkippedRecipes.erase(r.id);
            }
        }
        ImGui::SetItemTooltip("Hides it from the Unknown list and takes it out of the queue.");
    }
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

    char label[320];
    if (count == 1) {
        std::snprintf(label, sizeof(label), "Combine %s###step", r.name.c_str());
    } else if (isFinal) {
        std::snprintf(label, sizeof(label), "Step %d  -  Final combine: %s###step", number, r.name.c_str());
    } else {
        std::snprintf(label, sizeof(label), "Step %d  -  Make %d x %s###step", number, step.combines * r.outputQuantity,
                      r.name.c_str());
    }
    ImGui::PushID(r.id);
    if (isFinal) {
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.35f));
    }
    // Only the first step starts expanded; the rest start collapsed.
    const bool open = ImGui::CollapsingHeader(label, number == 1 ? ImGuiTreeNodeFlags_DefaultOpen : 0);
    if (isFinal) {
        ImGui::PopStyleColor();
    }
    if (!open) {
        ImGui::PopID();
        return;
    }

    const Tradeskill* skill = catalog_.FindTradeskill(r.tradeskillId);
    ImGui::TextColored(kGold, "%s", r.container.empty() ? "No container listed" : r.container.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("|  %s  |  Trivial %s  |  %d combine%s, yields %d each", skill ? skill->name.c_str() : "",
                        TrivialText(r.trivial).c_str(), step.combines, step.combines == 1 ? "" : "s",
                        r.outputQuantity);
    if (!isFinal) {
        ImGui::SameLine();
        const bool known = engine_.IsKnown(r.id);
        if (cfg_.queuedRecipes.count(r.id) && !known) {
            ui::Pill("In your queue", kGreen);
            ImGui::SetItemTooltip("Making it here learns it, so it has no page of its own.");
        } else {
            ui::Pill(known ? "Learned" : "Not learned", known ? kGreen : kCyan);
            if (!known) {
                ImGui::SetItemTooltip("A successful combine also teaches you this sub-combine.");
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
            ImGui::SameLine();
            ImGui::TextDisabled("-> used in step %s", feeds.c_str());
        }
    }
    ImGui::SameLine(0.0f, ImGui::GetFontSize());
    DrawRecipeLinks(r);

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
            if (ImGui::Selectable(comp.itemName.c_str(), false, ImGuiSelectableFlags_AllowOverlap)) {
                ShowInLookup(comp.itemId, comp.itemName);
            }
            ImGui::SetItemTooltip("Click to see other recipes that use %s", comp.itemName.c_str());
            if (comp.isReturned) {
                ImGui::SameLine();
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
                ImGui::Text("Depot %d", h.depot);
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
                    ImGui::TextColored(kYellow, "Buy %lld - %s - %s (%s)", part.toBuy,
                                       FormatCopper(offer->priceCp * part.toBuy).c_str(), v->second.name.c_str(),
                                       v->second.zoneShortName.c_str());
                    if (ImGui::BeginItemTooltip()) {
                        ImGui::Text("%s each", FormatCopper(offer->priceCp).c_str());
                        if (v->second.hasLoc) {
                            ImGui::Text("Loc %.0f, %.0f, %.0f", v->second.locY, v->second.locX, v->second.locZ);
                        }
                        if (!v->second.notes.empty()) {
                            ImGui::TextUnformatted(v->second.notes.c_str());
                        }
                        ImGui::EndTooltip();
                    }
                } else {
                    ImGui::TextColored(kYellow, "Buy %lld", part.toBuy);
                }
            }
            if (part.toCraft > 0) {
                ImGui::TextColored(kCyan, "Craft %lld in step %d", part.toCraft, stepOf(part.craftRecipeId));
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
                    ImGui::SameLine();
                    DrawZamItemLink(comp.itemName);
                }
                if (item && !item->farmMob.empty()) {
                    ImGui::SetItemTooltip("Drops from: %s", item->farmMob.c_str());
                }
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    ImGui::PopID();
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
    const std::string itemName = catalog_.ItemName(lookupItem_);
    const auto making = engine_.RecipesMaking(lookupItem_);
    const auto using_ = engine_.RecipesUsing(lookupItem_);
    if (making.empty() && using_.empty()) {
        ImGui::TextWrapped("No recipe makes or uses %s.", itemName.c_str());
        ImGui::SameLine();
        DrawZamItemLink(itemName);
        return;
    }
    // Split the remaining height between the two lists when both have rows.
    const float textRow = ImGui::GetTextLineHeightWithSpacing();
    const float listHeight = making.empty() || using_.empty()
                                 ? 0.0f
                                 : std::max(textRow * 4.0f, (ImGui::GetContentRegionAvail().y - textRow * 2.0f) * 0.5f);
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
    if (ui::ToggleButton("Visible unknown list", planSource_ == PlanSource::VisibleList)) {
        planSource_ = PlanSource::VisibleList;
    }
    ImGui::PopStyleVar();
    ImGui::SetItemTooltip("Queue: the recipes you ticked. Visible unknown list: the first N recipes shown in the "
                          "Unknown tab (N is the number next to 'Queue visible').");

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

    if (ImGui::BeginTabBar("resultTabs")) {
        char label[64];
        std::snprintf(label, sizeof(label), "Shopping (%zu)###shopping", plan_.shopping.size());
        if (ImGui::BeginTabItem(label)) {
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
        std::snprintf(label, sizeof(label), "Missing (%zu)###missing", plan_.missing.size());
        if (ImGui::BeginTabItem(label)) {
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
        std::snprintf(label, sizeof(label), "Queue (%zu)###queue", cfg_.queuedRecipes.size());
        if (ImGui::BeginTabItem(label)) {
            DrawQueueTab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void MainWindow::DrawShoppingTab() {
    if (ui::PrimaryButton(ui::WithIcon(Icon::Copy, "Copy shopping list").c_str())) {
        ImGui::SetClipboardText(engine_.ShoppingText(plan_).c_str());
        SetStatus("Shopping list copied to the clipboard");
    }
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

    const ImU32 zoneBg = ImGui::GetColorU32(ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.20f));
    const ImU32 vendorBg = ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 0.045f));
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
        if (groupShopping_) {
            ImGui::Unindent();
        }
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.priceEachCp > 0 ? FormatCopper(s.priceEachCp).c_str() : "unknown");
        ImGui::TableNextColumn();
        ImGui::Text("%d", s.count);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(FormatCopper(s.totalCp).c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.vendorName.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.zoneShort.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.loc.c_str());
    }
    ImGui::EndTable();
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
        ImGui::TextUnformatted(BucketName(p.bucket));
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
            ImGui::Text("Drops from: %s", m.mob.c_str());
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
        if (m.action == "Unknown source") {
            ImGui::SameLine();
            DrawZamItemLink(m.itemName);
        }
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(m.zone.c_str());
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void MainWindow::DrawQueueTab() {
    ImGui::BeginDisabled(cfg_.queuedRecipes.empty());
    if (ui::PrimaryButton("Crafting guide")) {
        OpenQueueGuide();
    }
    ImGui::SetItemTooltip("Step through every queued recipe, sub-combines included.");
    ImGui::SameLine();
    if (ui::DangerButton(ui::WithIcon(Icon::Delete, "Clear queue").c_str())) {
        cfg_.queuedRecipes.clear();
        SetStatus("Queue cleared");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("Learned recipes drop out of the plan automatically after a reload.");
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("queue", 5, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Recipe", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Skill");
    ImGui::TableSetupColumn("Trivial");
    ImGui::TableSetupColumn("Status");
    ImGui::TableSetupColumn("##remove");
    ImGui::TableHeadersRow();
    int removeId = 0;
    for (int id : cfg_.queuedRecipes) {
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
        ImGui::TableNextColumn();
        const Tradeskill* skill = catalog_.FindTradeskill(r.tradeskillId);
        ImGui::TextUnformatted(skill ? skill->name.c_str() : "");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(TrivialText(r.trivial).c_str());
        ImGui::TableNextColumn();
        if (engine_.IsKnown(id)) {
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
        cfg_.queuedRecipes.erase(removeId);
    }
}

} // namespace eq
