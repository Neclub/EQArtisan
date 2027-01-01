#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/Config.hpp"
#include "core/UpdateChecker.hpp"
#include "db/DatabaseManager.hpp"
#include "logic/RecipeEngine.hpp"
#include "models/CharacterState.hpp"
#include "parsers/EQFileParser.hpp"

struct ImGuiWindow;

namespace eq {

// A vendor purchase seen in the EverQuest log ("You purchased 2 Angelica from ...").
struct SessionPurchase {
    int itemId = 0;
    std::string itemName;
    int count = 0;
    std::string merchant;
    std::int64_t priceCp = 0;
    std::chrono::system_clock::time_point when;
};

// An item looted, foraged, fished or picked up, per the EverQuest log.
struct SessionGain {
    int itemId = 0;
    std::string itemName;
    int count = 0;
    std::string how; // "Looted", "Foraged", "Fished", "Picked up"
    std::chrono::system_clock::time_point when;
};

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
    const std::filesystem::path& ConfigPath() const { return configPath_; }
    const AppConfig& Config() const { return cfg_; }
    // Saves the main window size and maximized state before Shutdown writes the settings file.
    void RememberWindowPlacement(int width, int height, bool maximized);
    // Set once the update installer has started; the app should close so it can replace the exe.
    bool WantsQuit() const { return wantsQuit_; }
    // How long the main loop may sleep waiting for OS events (0 when animating).
    double IdleWaitSeconds() const;
    int DataGeneration() const { return dataGeneration_; }

private:
    enum class PlanSource { Queue = 0, VisibleList = 1 };

    void LoadDatabase();
    void RefreshCharacterList();
    void LoadCharacter();
    // Live log: start following the character's eqlog file, and handle what it reports.
    void RestartLogWatcher();
    void PollLog();
    // Adds a learned recipe to character_ unless the dump already lists it. False if it did.
    bool ApplyLearned(int recipeId);
    // Adds a logged purchase to character_'s bags (call RebuildHoldings afterwards).
    void ApplyPurchase(const SessionPurchase& purchase);
    void ApplyGain(const SessionGain& gain);
    // Combines of this recipe's item the log reported this session.
    int MadeThisSession(const Recipe& recipe) const;
    void SetStatus(const std::string& text);
    void AutoSaveConfig();
    bool MissingBooksPulsing() const;
    std::filesystem::path DatabasePath() const;
    std::string SaveExport(const std::string& kind, const std::string& content);
    // Shopping list in its own OS window: zone > merchant (collapsible) > items, with tick boxes.
    // Clicking a merchant's name copies its /waypoint.
    void DrawShoppingWindow();

    void RefreshRowsIfNeeded();
    void SortRows();
    void RefreshPlanIfNeeded();
    std::vector<int> PlanRecipeIds() const;
    // Queued recipes not yet learned, by tradeskill, trivial and name.
    std::vector<int> QueueOrder() const;
    void RefreshGuidesIfNeeded();

    void BuildDefaultLayout(unsigned int dockspaceId);
    void DrawToolbar();
    // Shown until a character is loaded: folder, /outputfile, then pick a character.
    void DrawSetupBanner();
    // Settings: categories on the left, the selected category's options on the right.
    void DrawSettingsPopup();
    void DrawGeneralSettings();
    void DrawStorageSettings();
    void DrawAltSettings();
    void DrawDisplaySettings();
    void DrawUpdateSettings();
    void DrawUpdatePopup();
    void DrawStatusBar();
    // A panel on one edge of the window that slides toward that edge to hide. A thin
    // tab stays on the edge to toggle it; dragging the inner edge resizes it.
    void DrawEdgePanel(const char* id, const char* title, int dir, bool& open, float& shown, float& size,
                       void (MainWindow::*body)());
    void DrawDashboard();
    void DrawPrizeSummary();
    void DrawSkillTable();
    // In-game skill checks: saves the real skill next to the current known count (#25 in ROADMAP).
    void SaveSkillReading(const Tradeskill& skill, int actual, bool fromLog);
    // Gives pending log readings the fresh recipe count once a newer recipe dump for their skill loads.
    void ConfirmPendingSkillReadings();
    void DrawSkillCheckPopup();
    void DrawSkillReadingsWindow();
    void DrawRecipes();
    void DrawUnknownTable();
    void DrawKnownTable();
    void DrawFavoritesTable();
    void DrawRecentTable();
    void DrawToolsTable();
    void DrawRecipeListTable(const char* tableId, const std::vector<const Recipe*>& recipes,
                             bool keepIncomingOrder = false);
    // The Status chip in a recipe table. "Needs farming" is clickable and opens the farm list.
    void DrawRecipeStatus(const Recipe& recipe, Craftability status);
    void DrawRecipeFarmPopup();
    void FavoriteToggle(int recipeId);
    void OpenGuide(int recipeId);
    void OpenQueueGuide();
    void DrawCraftGuide();
    // Keeps an OS window (and dropdowns opened from it) above other windows when onTop is set.
    void ApplyWindowOnTop(ImGuiWindow* window, bool onTop);
    void DrawGuideBody(const CraftGuide* guide);
    void DrawGuidePager(int page);
    void DrawGuideHeader(const CraftGuide& guide, bool inQueue);
    // Hover card for the finished Group/Raid weapon or augment a container recipe becomes.
    void DrawContainerResultTooltip(int containerItemId);
    // Draws the finished-item cards inside a tooltip that is already open.
    void DrawContainerResultCards(int containerItemId);
    void DrawContainerResultCard(const ContainerResult& result);
    // Popup listing the guide's components that no vendor or owned stock covers.
    void DrawFarmingPopup(const char* popupId, const CraftGuide& guide);
    void DrawGuideStep(const CraftStep& step, int number, int count, const std::vector<CraftStep>& steps);
    void DrawGuideTree(const CraftGuide& guide);
    void DrawGuideTreeNode(const CraftStep& step, int amount, const std::map<int, const CraftStep*>& stepsById,
                           int depth);
    void ShowInLookup(int itemId, const std::string& name);
    void DrawResults();
    void DrawShoppingTab();
    void CopyWaypoint(const std::string& loc, const std::string& vendorName);
    // Hover tooltip on the last item with the PoK route to a zone, if one is known.
    void ZoneRouteTooltip(const std::string& shortName, const std::string& fullName);
    void DrawPullTab(const std::vector<PullLine>& lines, const char* kind);
    void DrawMissingTab();
    void DrawQueueTab();
    // Save as... / Load... popups for named queue files in queues/.
    void DrawQueueFileButtons();
    std::filesystem::path QueuesDir() const { return dataDir_ / "queues"; }
    void LoadQueueFile(const std::filesystem::path& file, bool replace);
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
    void DrawRecipeLinks(const Recipe& recipe, bool withItemLink = false);
    bool IsSkillShown(const Tradeskill& skill) const;
    std::string SkillName(int tradeskillId) const;
    std::vector<KnownRow> KnownRows() const;

    // The queue for the current mode: recipes to learn (Artisan's Prize) or items to make (Crafting).
    bool Crafting() const { return cfg_.appMode == AppMode::Crafting; }
    bool InQueue(int recipeId) const;
    void QueueAdd(int recipeId);
    void QueueRemove(int recipeId);
    void QueueClear();
    void QueueUndoClear();
    bool CanUndoQueueClear() const;
    size_t QueueSize() const;
    std::vector<int> QueuedIds() const;
    // Items wanted per queued recipe; empty in Artisan's Prize mode (one combine each).
    RecipeEngine::Quantities QueueQuantities() const;
    // Crafting mode: edit how many of a queued recipe's item to make.
    void DrawQuantityInput(const Recipe& recipe);
    // Crafting Guide "Max": queue as many of the item as owned farmed materials allow (vendor
    // items bought), and open the shopping list when something must be bought.
    void MakeMax(const Recipe& recipe);

    std::filesystem::path appDir_;  // The exe's folder: bundled data (database, seed).
    std::filesystem::path dataDir_; // Settings, layout, queues and exports (see UserDataDir).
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
    EqLogWatcher logWatcher_;
    std::string logCharacter_;           // Character the session log data below belongs to.
    std::set<int> sessionLearned_;       // Recipes learned in game (per the log) since the last dump.
    std::map<std::string, int> sessionMade_; // NormalizeName(item) -> combines seen in the log.
    // Guide steps ("guide recipe:step recipe") already collapsed once because the log showed them done.
    std::set<std::string> guideStepsDone_;
    std::string guideStepToOpen_; // Step key to expand on the next draw.
    // Count as bag stock until an inventory dump written after the purchase is loaded.
    std::vector<SessionPurchase> sessionPurchases_;
    std::vector<SessionGain> sessionGains_; // Same rule as purchases.
    std::vector<std::string> characters_;
    std::vector<std::string> altCandidates_; // Same-server characters with an inventory file.
    std::vector<std::string> expansions_;
    std::string status_;
    std::string lastReload_;

    int dataGeneration_ = 0;
    std::vector<RecipeRow> unknownRows_;
    std::vector<KnownRow> knownRows_; // Rebuilt with unknownRows_.
    std::vector<KnownRow> knownSorted_; // Known table rows after the current column sort.
    std::string knownSortStamp_;
    std::vector<ToolRow> toolRows_;   // Rebuilt with unknownRows_.
    std::vector<const ToolRow*> toolVisible_; // Filtered and sorted Tools table rows.
    std::string toolSortStamp_;
    bool toolsMissingOnly_ = false;
    std::string rowsKey_;
    int skippedRevision_ = 0; // Bumped when the skipped-recipe set changes, so the recipe lists rebuild.
    int sortColumn_ = 1; // Trivial
    bool sortAscending_ = true;
    std::string searchDraft_;           // Toolbar search text before the debounce commits it.
    double searchDraftChangedAt_ = 0.0; // ImGui time of the last searchDraft_ edit.
    std::string favoritesEvalKey_;
    std::vector<RecipeRow> favoriteRows_;
    std::string recentEvalKey_;
    std::vector<RecipeRow> recentRows_;
    std::string queueEvalKey_;
    std::map<int, Craftability> queueStatus_;

    PlanSource planSource_ = PlanSource::Queue;
    int planLimitIndex_ = 1;
    Plan plan_;
    std::string planKey_;
    bool groupShopping_ = true;
    int waypointVendorId_ = 0;
    int pendingMakeRecipe_ = 0; // Crafting Guide "Make" amount for a recipe not queued yet.
    int pendingMake_ = 1;
    std::string queueFileName_;    // Name typed in the Save queue popup.
    std::string queueFileMessage_; // Result of the last queue load, shown in the Load popup.
    bool undoQueueAvailable_ = false;
    AppMode undoQueueMode_ = AppMode::Crafting;
    std::set<int> undoApQueue_;
    std::map<int, int> undoCraftQueue_;
    std::string knownFilter_;
    std::string toolsFilter_;
    std::string booksFilter_;
    bool shoppingOpen_ = false;
    bool shoppingFocus_ = false;
    int shoppingSetOpen_ = -1; // Expand all (1) / collapse all (0) on the next frame.
    std::set<std::pair<int, int>> shoppingBought_; // (vendorId, itemId) ticked off this session.
    int shoppingCopiedVendor_ = 0;
    double shoppingCopiedAt_ = -100.0;

    std::set<std::string> booksAnswered_; // Books the user chose to skip this session.
    std::string booksCharacter_;
    bool openBookPopup_ = false;

    bool missingBooksOpen_ = false;
    bool missingBooksSeen_ = false; // The button glows briefly on load until opened.
    double missingBooksPulseUntil_ = 5.0;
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
    std::vector<CraftGuide> previewGuide_;
    std::string previewGuideKey_;
    int farmPopupRecipe_ = 0;        // Recipe whose farm list was opened from a recipe table.
    bool farmPopupRequested_ = false; // Open the farm popup on this frame.
    std::vector<CraftGuide> farmPopupGuide_;
    std::string farmPopupKey_;
    MakeCountReadout makeReadout_;
    std::string makeReadoutKey_;
    std::string lookupText_;
    bool focusSearch_ = false; // Put the cursor back in the toolbar search after Clear.
    int lookupItem_ = 0;
    std::vector<const Item*> lookupResults_;

    int settingsPage_ = 0;

    int skillCheckId_ = 0;      // Tradeskill whose in-game value is being typed in.
    int skillCheckValue_ = 0;
    bool skillReadingsOpen_ = false;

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
