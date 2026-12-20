#pragma once

#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "core/Config.hpp"
#include "core/UpdateChecker.hpp"
#include "db/DatabaseManager.hpp"
#include "logic/RecipeEngine.hpp"
#include "models/CharacterState.hpp"
#include "parsers/EQFileParser.hpp"

namespace eq {

// The whole desktop UI. Owns the settings, database, catalog and engine.
class MainWindow {
public:
    explicit MainWindow(std::filesystem::path appDir);

    // Loads settings, opens (or creates) the database and loads the last character.
    void Initialize();
    // Draws one frame. Call between ImGui::NewFrame() and ImGui::Render().
    void Draw();
    // Saves settings.
    void Shutdown();

    const std::string& IniPath() const { return iniPath_; }
    // Set once the update installer has started; the app should close so it can replace the exe.
    bool WantsQuit() const { return wantsQuit_; }

private:
    enum class PlanSource { Queue = 0, VisibleList = 1 };

    void LoadDatabase();
    void RefreshCharacterList();
    void LoadCharacter();
    void SetStatus(const std::string& text);
    void AutoSaveConfig();
    std::filesystem::path DatabasePath() const;
    std::string SaveExport(const std::string& kind, const std::string& content);

    void RefreshRowsIfNeeded();
    void SortRows();
    void RefreshPlanIfNeeded();
    std::vector<int> PlanRecipeIds() const;
    // Queued recipes not yet learned, by tradeskill, trivial and name.
    std::vector<int> QueueOrder() const;
    void RefreshGuidesIfNeeded();

    void BuildDefaultLayout(unsigned int dockspaceId);
    void DrawToolbar();
    void DrawSettingsPopup();
    void DrawUpdateSettings();
    void DrawUpdatePopup();
    void DrawStatusBar();
    // A panel on one edge of the window that slides toward that edge to hide. A thin
    // tab stays on the edge to toggle it; dragging the inner edge resizes it.
    void DrawEdgePanel(const char* id, const char* title, int dir, bool& open, float& shown, float& size,
                       void (MainWindow::*body)());
    void DrawDashboard();
    void DrawRecipes();
    void DrawUnknownTable();
    void DrawKnownTable();
    void DrawFavoritesTable();
    void FavoriteToggle(int recipeId);
    void OpenGuide(int recipeId);
    void OpenQueueGuide();
    void DrawCraftGuide();
    void DrawGuidePager(int page);
    void DrawGuideHeader(const CraftGuide& guide, bool inQueue);
    void DrawGuideStep(const CraftStep& step, int number, int count, const std::vector<CraftStep>& steps);
    void ShowInLookup(int itemId, const std::string& name);
    void DrawResults();
    void DrawShoppingTab();
    void CopyWaypoint(const std::string& loc, const std::string& vendorName);
    void DrawPullTab(const std::vector<PullLine>& lines, const char* kind);
    void DrawMissingTab();
    void DrawQueueTab();
    // The book's vendor name; clicking it copies a /waypoint when the location is known.
    void DrawBookVendor(const BookNeed& book, bool fitText);
    // Hint line that confirms the last copied book vendor /waypoint for a few seconds.
    void DrawBookWaypointNote();
    void DrawBookList();
    void DrawBookPopup();
    void DrawMissingBooks();
    void DrawItemLookup();
    void DrawLookupRecipeTable(const char* id, const std::vector<const Recipe*>& recipes, float height);
    void DrawComponentTooltip(const Recipe& recipe);
    void DrawRecipeLinks(const Recipe& recipe);
    bool IsSkillShown(const Tradeskill& skill) const;
    std::string SkillName(int tradeskillId) const;
    std::vector<KnownRow> KnownRows() const;

    std::filesystem::path appDir_;
    std::filesystem::path configPath_;
    std::string iniPath_;
    std::string lastSavedConfig_;
    double lastConfigCheck_ = 0.0;

    AppConfig cfg_;
    DatabaseManager db_;
    Catalog catalog_;
    RecipeEngine engine_;
    CharacterState character_;
    bool characterLoaded_ = false;
    DumpFileWatcher watcher_;
    std::vector<std::string> characters_;
    std::vector<std::string> expansions_;
    std::string status_;
    std::string lastReload_;

    int dataGeneration_ = 0;
    std::vector<RecipeRow> unknownRows_;
    std::string rowsKey_;
    int sortColumn_ = 1; // Trivial
    bool sortAscending_ = true;

    PlanSource planSource_ = PlanSource::Queue;
    int planLimitIndex_ = 1;
    Plan plan_;
    std::string planKey_;
    bool groupShopping_ = true;
    int waypointVendorId_ = 0;

    std::set<std::string> booksAnswered_; // Books the user chose to skip this session.
    std::string booksCharacter_;
    bool openBookPopup_ = false;

    bool missingBooksOpen_ = false;
    bool missingBooksSeen_ = false; // The button glows until the list is opened once per session.
    bool missingBooksPrizeOnly_ = true; // Hide books whose recipes don't count toward Artisan's Prize.
    bool missingBooksHideOwned_ = false;
    std::vector<MissingBook> missingBooks_;
    std::string missingBooksKey_;
    std::string bookWaypointCopied_;
    double bookWaypointCopiedAt_ = -100.0;

    int selectedRecipe_ = 0;
    bool guideOpen_ = false;
    bool guideFocus_ = false;
    bool guideOnQueue_ = false; // Showing a queue page, so step to a neighbour when it leaves the queue.
    int guidePage_ = 0;
    QueueGuides guides_;
    std::string guidesKey_;
    std::string lookupText_;
    int lookupItem_ = 0;
    std::vector<const Item*> lookupResults_;

    UpdateChecker updater_;
    bool updatePromptPending_ = false; // Open the update popup when the running check finds a release.
    bool installAttempted_ = false;
    bool wantsQuit_ = false;

    bool layoutChecked_ = false;
    // How far each edge panel is slid in: 0 hidden, 1 fully shown.
    float dashboardShown_ = 1.0f;
    float lookupShown_ = 1.0f;
    float resultsShown_ = 1.0f;
};

} // namespace eq
