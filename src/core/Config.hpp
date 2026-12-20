#pragma once

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include <nlohmann/json.hpp>

namespace eq {

// Artisan's Prize rules shared by the whole app.
inline constexpr int kMaxPostCapPoints = 50;
inline constexpr int kArtisanPrizeCap = 420;
inline constexpr int kMinQualifyingTrivial = 16;
inline constexpr double kReloadIntervalSeconds = 2.0;

// How missing sub-components are handled when building a plan.
enum class SubCombineMode {
    Direct = 0,    // Buy/farm each listed component as-is.
    Recursive = 1, // Craft missing components from their own recipes when possible.
};

// Optional filter on where a recipe is learned from.
enum class RecipeSourceFilter {
    All = 0,
    RecipeBook = 1, // Recipes in a scribable recipe book.
    FreebieNpc = 2, // Recipes handed out by an NPC.
};

// User settings saved between runs as JSON.
struct AppConfig {
    std::string eqDirectory;
    std::string character; // "Name_server", the prefix of the dump files.
    std::string databasePath;

    bool autoReload = true;
    bool checkForUpdates = true; // Ask GitHub for a newer release on startup.

    // Restricted tradeskills only show when the character can use them.
    bool isShaman = false;      // Alchemy
    bool isRogue = false;       // Poisonmaking
    bool isGnome = false;       // Tinkering

    // Recipe filters.
    bool haveMaterialsOnly = false;
    bool pokOnly = false; // Also limits shopping lists to PoK vendors.
    bool hideMaxed = false;
    bool skipBugged = true;
    bool skipUserSkipped = true;
    bool includeBank = true;
    bool includeSharedBank = true;
    bool includeDepot = true;
    bool includeKeyring = true;
    bool batchReservation = true;
    bool craftBookRecipes = false; // Off: recipes taught by a recipe book are scribed, not crafted.
    SubCombineMode subCombineMode = SubCombineMode::Direct;
    int minTrivial = 0;
    int maxTrivial = 1000;
    std::string expansionFilter; // Empty means all expansions.
    RecipeSourceFilter sourceFilter = RecipeSourceFilter::All;
    std::string searchText;

    std::set<int> queuedRecipes;
    std::set<int> userSkippedRecipes;
    std::set<int> favoriteRecipes;

    int selectedTradeskill = 5; // Baking

    // Edge panels. Sizes are in pixels; 0 picks a size from the window on first use.
    bool showDashboard = true;
    bool showLookup = true;
    bool showResults = true;
    float dashboardWidth = 0.0f;
    float lookupWidth = 0.0f;
    float resultsHeight = 0.0f;

    static std::filesystem::path DefaultPath() {
        return std::filesystem::path("eq_artisan_tracker.json");
    }

    bool Load(const std::filesystem::path& path) {
        std::ifstream in(path);
        if (!in) {
            return false;
        }
        nlohmann::json j = nlohmann::json::parse(in, nullptr, false);
        if (j.is_discarded() || !j.is_object()) {
            return false;
        }
        eqDirectory = j.value("eqDirectory", eqDirectory);
        character = j.value("character", character);
        databasePath = j.value("databasePath", databasePath);
        autoReload = j.value("autoReload", autoReload);
        checkForUpdates = j.value("checkForUpdates", checkForUpdates);
        isShaman = j.value("isShaman", isShaman);
        isRogue = j.value("isRogue", isRogue);
        isGnome = j.value("isGnome", isGnome);
        haveMaterialsOnly = j.value("haveMaterialsOnly", haveMaterialsOnly);
        pokOnly = j.value("pokOnly", pokOnly);
        hideMaxed = j.value("hideMaxed", hideMaxed);
        skipBugged = j.value("skipBugged", skipBugged);
        skipUserSkipped = j.value("skipUserSkipped", skipUserSkipped);
        includeBank = j.value("includeBank", includeBank);
        includeSharedBank = j.value("includeSharedBank", includeSharedBank);
        includeDepot = j.value("includeDepot", includeDepot);
        includeKeyring = j.value("includeKeyring", includeKeyring);
        batchReservation = j.value("batchReservation", batchReservation);
        craftBookRecipes = j.value("craftBookRecipes", craftBookRecipes);
        subCombineMode = j.value("recursiveSubCombines", false) ? SubCombineMode::Recursive : SubCombineMode::Direct;
        minTrivial = j.value("minTrivial", minTrivial);
        maxTrivial = j.value("maxTrivial", maxTrivial);
        expansionFilter = j.value("expansionFilter", expansionFilter);
        sourceFilter = static_cast<RecipeSourceFilter>(std::clamp(j.value("sourceFilter", 0), 0, 2));
        searchText = j.value("searchText", searchText);
        selectedTradeskill = j.value("selectedTradeskill", selectedTradeskill);
        showDashboard = j.value("showDashboard", showDashboard);
        showLookup = j.value("showLookup", showLookup);
        showResults = j.value("showResults", showResults);
        dashboardWidth = j.value("dashboardWidth", dashboardWidth);
        lookupWidth = j.value("lookupWidth", lookupWidth);
        resultsHeight = j.value("resultsHeight", resultsHeight);
        if (j.contains("queuedRecipes") && j["queuedRecipes"].is_array()) {
            queuedRecipes = j["queuedRecipes"].get<std::set<int>>();
        }
        if (j.contains("userSkippedRecipes") && j["userSkippedRecipes"].is_array()) {
            userSkippedRecipes = j["userSkippedRecipes"].get<std::set<int>>();
        }
        if (j.contains("favoriteRecipes") && j["favoriteRecipes"].is_array()) {
            favoriteRecipes = j["favoriteRecipes"].get<std::set<int>>();
        }
        return true;
    }

    bool Save(const std::filesystem::path& path) const {
        std::ofstream out(path);
        if (!out) {
            return false;
        }
        out << Serialize();
        return static_cast<bool>(out);
    }

    std::string Serialize() const {
        nlohmann::json j;
        j["eqDirectory"] = eqDirectory;
        j["character"] = character;
        j["databasePath"] = databasePath;
        j["autoReload"] = autoReload;
        j["checkForUpdates"] = checkForUpdates;
        j["isShaman"] = isShaman;
        j["isRogue"] = isRogue;
        j["isGnome"] = isGnome;
        j["haveMaterialsOnly"] = haveMaterialsOnly;
        j["pokOnly"] = pokOnly;
        j["hideMaxed"] = hideMaxed;
        j["skipBugged"] = skipBugged;
        j["skipUserSkipped"] = skipUserSkipped;
        j["includeBank"] = includeBank;
        j["includeSharedBank"] = includeSharedBank;
        j["includeDepot"] = includeDepot;
        j["includeKeyring"] = includeKeyring;
        j["batchReservation"] = batchReservation;
        j["craftBookRecipes"] = craftBookRecipes;
        j["recursiveSubCombines"] = subCombineMode == SubCombineMode::Recursive;
        j["minTrivial"] = minTrivial;
        j["maxTrivial"] = maxTrivial;
        j["expansionFilter"] = expansionFilter;
        j["sourceFilter"] = static_cast<int>(sourceFilter);
        j["searchText"] = searchText;
        j["selectedTradeskill"] = selectedTradeskill;
        j["showDashboard"] = showDashboard;
        j["showLookup"] = showLookup;
        j["showResults"] = showResults;
        j["dashboardWidth"] = dashboardWidth;
        j["lookupWidth"] = lookupWidth;
        j["resultsHeight"] = resultsHeight;
        j["queuedRecipes"] = queuedRecipes;
        j["userSkippedRecipes"] = userSkippedRecipes;
        j["favoriteRecipes"] = favoriteRecipes;
        return j.dump(2);
    }
};

} // namespace eq
