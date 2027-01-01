#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/TextUtil.hpp"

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

// What the app is being used for.
enum class AppMode {
    Prize = 0,    // Learning unmade recipes for Artisan's Prize.
    Crafting = 1, // Making any recipe, known or not, in chosen quantities.
};

// Optional filter on where a recipe is learned from.
enum class RecipeSourceFilter {
    All = 0,
    RecipeBook = 1, // Recipes in a scribable recipe book.
    FreebieNpc = 2, // Recipes handed out by an NPC.
};

// A recipe the user opened, for the Recent tab.
struct RecentView {
    std::int64_t lastViewed = 0; // Unix seconds.
    int count = 0;
};

inline constexpr size_t kMaxRecentRecipes = 50;

// "Frecency" from ShareCraft's Favorites.cs: recency halves after about 3 days and
// frequently opened recipes get a gentle log boost.
inline double RecentScore(const RecentView& view, std::int64_t now) {
    const double ageDays = static_cast<double>(now - view.lastViewed) / 86400.0;
    const double recency = 1.0 / (1.0 + std::max(0.0, ageDays / 3.0));
    const double freq = std::pow(1.0 + std::log(1.0 + view.count), 0.35);
    return recency * freq;
}

// Recipe IDs ordered best score first (ties: most recently opened first).
inline std::vector<int> RecentOrder(const std::map<int, RecentView>& recent, std::int64_t now) {
    std::vector<int> ids;
    for (const auto& [id, view] : recent) {
        ids.push_back(id);
    }
    std::sort(ids.begin(), ids.end(), [&](int a, int b) {
        const double sa = RecentScore(recent.at(a), now);
        const double sb = RecentScore(recent.at(b), now);
        if (sa != sb) {
            return sa > sb;
        }
        return recent.at(a).lastViewed > recent.at(b).lastViewed;
    });
    return ids;
}

// Counts one more view of recipeId and keeps only the best kMaxRecentRecipes entries.
inline void RecordRecentView(std::map<int, RecentView>& recent, int recipeId, std::int64_t now) {
    RecentView& view = recent[recipeId];
    view.lastViewed = now;
    ++view.count;
    if (recent.size() > kMaxRecentRecipes) {
        const auto order = RecentOrder(recent, now);
        for (size_t i = kMaxRecentRecipes; i < order.size(); ++i) {
            recent.erase(order[i]);
        }
    }
}

// A character's real in-game skill next to the learned recipe count at that moment,
// used to check the estimated recipe curves.
struct SkillReading {
    std::string character; // "Name_server"
    std::string skill;     // Database tradeskill name.
    int actual = 0;        // Skill shown in game.
    int known = 0;         // Learned counting recipes when it was read.
    std::int64_t when = 0; // Unix seconds.
    bool fromLog = false;  // Read from a skill-up line instead of typed in.
    // From the log, and `known` may be stale: recipe books teach recipes without a log line.
    // Confirmed (with a fresh count) by the first recipe dump for the skill written after `when`.
    bool pending = false;
};

inline constexpr size_t kMaxSkillReadings = 500;

// Settings that belong to one EverQuest character rather than the whole install.
struct CharacterProfile {
    bool isShaman = false;
    bool isRogue = false;
    bool isGnome = false;
    std::string race;
    bool canCastEnchant = false;
    std::set<int> queuedRecipes;
    std::map<int, int> craftQueue;
    std::set<std::string> extraInventoryCharacters;
    std::set<int> userSkippedRecipes;
};

// Adds a reading. A confirmed one replaces an older confirmed one for the same character, skill
// and recipe count; a pending one replaces older pending ones for the character and skill, since
// only the newest can be matched to the next dump. Keeps the newest kMaxSkillReadings.
inline void RecordSkillReading(std::vector<SkillReading>& readings, SkillReading reading) {
    std::erase_if(readings, [&](const SkillReading& r) {
        return r.character == reading.character && r.skill == reading.skill && r.pending == reading.pending &&
               (reading.pending || r.known == reading.known);
    });
    readings.push_back(std::move(reading));
    if (readings.size() > kMaxSkillReadings) {
        readings.erase(readings.begin(), readings.end() - static_cast<std::ptrdiff_t>(kMaxSkillReadings));
    }
}

// User settings saved between runs as JSON.
struct AppConfig {
    std::string eqDirectory;
    std::string character; // "Name_server", the prefix of the dump files.
    std::string databasePath;

    bool autoReload = true;
    bool watchLog = true; // Follow eqlog_<Name>_<server>.txt for learned recipes and combines.
    bool checkForUpdates = true; // Ask GitHub for a newer release on startup.
    AppMode appMode = AppMode::Crafting;

    // Restricted tradeskills only show when the character can use them.
    bool isShaman = false;      // Alchemy
    bool isRogue = false;       // Poisonmaking
    bool isGnome = false;       // Tinkering
    // Race code as in recipes.req_race ("IKS", "HUM", ...). Empty: not set, so recipes for every
    // race but Gnome show (Gnome-only recipes follow isGnome).
    std::string race;
    bool canCastEnchant = false; // Enchanter metal/clay enchantment spells & abilities.

    // Recipe filters.
    bool haveMaterialsOnly = false;
    bool usesMyDrops = false; // Recipes that consume at least one owned non-vendor item.
    bool pokOnly = false; // Also limits shopping lists to PoK vendors.
    bool hideMaxed = false;
    bool skipBugged = true;
    bool skipUserSkipped = true;
    bool includeBank = true;
    bool includeSharedBank = true;
    bool includeDepot = true;
    bool includeHoard = true; // Dragon's Hoard.
    bool includeKeyring = true;
    bool includeAlts = true; // Use the ticked alts' stock, but only after the character's own.
    bool includeRealEstate = true; // Items stored in housing plot crates.
    bool includeGuildBank = false; // Guild property, so off until the player opts in; used last.
    bool batchReservation = true;
    bool craftBookRecipes = false; // Off: recipes taught by a recipe book are scribed, not crafted.
    bool groupByContainer = false; // Queue and crafting guide ordered by station instead of by skill.
    bool showRecipeResults = false; // Recipe lists hover the finished Group/Raid container result.
    SubCombineMode subCombineMode = SubCombineMode::Recursive; // On by default; can be turned off in Planning options.
    bool guideTreeView = false; // Crafting guide shows a nested ingredient tree instead of numbered steps.
    bool guideOnTop = false;    // Crafting guide stays above other windows, such as the game.
    bool shoppingOnTop = false; // Shopping list stays above other windows, such as the game.
    int minTrivial = 0;
    int maxTrivial = 1000;
    std::string expansionFilter; // Empty means all expansions.
    RecipeSourceFilter sourceFilter = RecipeSourceFilter::All;
    std::string searchText;

    std::set<int> queuedRecipes;      // Artisan's Prize mode: recipes to learn, one combine each.
    std::map<int, int> craftQueue;    // Crafting mode: recipe id -> how many items to make.
    std::map<int, int> preferredSubRecipes; // Output item id -> pinned sub-recipe id.
    std::set<int> userSkippedRecipes;
    std::set<int> favoriteRecipes;
    std::set<std::string> extraInventoryCharacters; // Other characters ("Name_server") used as backup stock.
    std::map<int, RecentView> recentRecipes;        // Recipe id -> when/how often it was opened.
    std::vector<SkillReading> skillReadings;        // Oldest first.
    std::map<std::string, CharacterProfile> characterProfiles; // Per-character class, race, queues, alts, skips.

    int selectedTradeskill = 5; // Baking

    // Edge panels. Sizes are in pixels; 0 picks a size from the window on first use.
    bool showDashboard = true;
    bool showLookup = true;
    bool showResults = true;
    float dashboardWidth = 0.0f;
    float lookupWidth = 0.0f;
    float resultsHeight = 0.0f;
    int windowWidth = 1600;
    int windowHeight = 960;
    bool windowMaximized = false;

    CharacterProfile CaptureActiveProfile() const {
        CharacterProfile profile;
        profile.isShaman = isShaman;
        profile.isRogue = isRogue;
        profile.isGnome = isGnome;
        profile.race = race;
        profile.canCastEnchant = canCastEnchant;
        profile.queuedRecipes = queuedRecipes;
        profile.craftQueue = craftQueue;
        profile.extraInventoryCharacters = extraInventoryCharacters;
        profile.userSkippedRecipes = userSkippedRecipes;
        return profile;
    }

    void ApplyProfile(const CharacterProfile& profile) {
        isShaman = profile.isShaman;
        isRogue = profile.isRogue;
        isGnome = profile.isGnome;
        race = profile.race;
        canCastEnchant = profile.canCastEnchant;
        queuedRecipes = profile.queuedRecipes;
        craftQueue = profile.craftQueue;
        extraInventoryCharacters = profile.extraInventoryCharacters;
        userSkippedRecipes = profile.userSkippedRecipes;
    }

    void SaveActiveCharacterProfile() {
        if (character.empty() || !IsSafeCharacterName(character)) {
            return;
        }
        characterProfiles[character] = CaptureActiveProfile();
    }

    void SwitchCharacterProfile(const std::string& nextCharacter) {
        if (nextCharacter.empty() || !IsSafeCharacterName(nextCharacter) || nextCharacter == character) {
            return;
        }
        SaveActiveCharacterProfile();
        character = nextCharacter;
        const auto it = characterProfiles.find(nextCharacter);
        if (it != characterProfiles.end()) {
            ApplyProfile(it->second);
        } else {
            ApplyProfile(CharacterProfile{});
        }
    }

    static std::filesystem::path DefaultPath() {
        return std::filesystem::path("eq_artisan_tracker.json");
    }
    // The previous saved copy, kept by Save.
    static std::filesystem::path BackupPath(const std::filesystem::path& path) {
        std::filesystem::path backup = path;
        backup += ".bak";
        return backup;
    }
    // Where an unreadable settings file is moved, so it is never overwritten.
    static std::filesystem::path CorruptPath(const std::filesystem::path& path) {
        std::filesystem::path corrupt = path;
        corrupt.replace_extension(".corrupt.json");
        return corrupt;
    }

    enum class LoadResult { Ok, Missing, Unreadable };

    // Leaves the settings unchanged unless the whole file reads cleanly.
    LoadResult Load(const std::filesystem::path& path) {
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            return LoadResult::Missing;
        }
        std::ifstream in(path);
        if (!in) {
            return LoadResult::Unreadable;
        }
        try {
            const nlohmann::json j = nlohmann::json::parse(in, nullptr, false);
            if (j.is_discarded() || !j.is_object()) {
                return LoadResult::Unreadable;
            }
            AppConfig loaded;
            loaded.Read(j);
            *this = std::move(loaded);
        } catch (const nlohmann::json::exception&) {
            return LoadResult::Unreadable;
        }
        return LoadResult::Ok;
    }

    // Writes a temporary file and renames it over `path`, so a crash mid-save never leaves a
    // half-written file. The file being replaced is kept as BackupPath(path).
    bool Save(const std::filesystem::path& path) const {
        std::filesystem::path temp = path;
        temp += ".tmp";
        std::error_code ec;
        {
            std::ofstream out(temp, std::ios::trunc);
            if (!out) {
                return false;
            }
            out << Serialize();
            out.flush();
            if (!out) {
                out.close();
                std::filesystem::remove(temp, ec);
                return false;
            }
        }
        if (std::filesystem::exists(path, ec)) {
            std::filesystem::copy_file(path, BackupPath(path), std::filesystem::copy_options::overwrite_existing, ec);
        }
        ec.clear();
        std::filesystem::rename(temp, path, ec);
        if (ec) {
            std::error_code ignored;
            std::filesystem::remove(temp, ignored);
            return false;
        }
        return true;
    }

private:
    // Throws nlohmann::json::exception when a value has the wrong type.
    void Read(const nlohmann::json& j) {
        eqDirectory = j.value("eqDirectory", eqDirectory);
        character = j.value("character", character);
        if (!character.empty() && !IsSafeCharacterName(character)) {
            character.clear();
        }
        databasePath = j.value("databasePath", databasePath);
        autoReload = j.value("autoReload", autoReload);
        watchLog = j.value("watchLog", watchLog);
        checkForUpdates = j.value("checkForUpdates", checkForUpdates);
        appMode = j.value("appMode", 1) == 1 ? AppMode::Crafting : AppMode::Prize;
        isShaman = j.value("isShaman", isShaman);
        isRogue = j.value("isRogue", isRogue);
        isGnome = j.value("isGnome", isGnome);
        race = j.value("race", race);
        canCastEnchant = j.value("canCastEnchant", canCastEnchant);
        haveMaterialsOnly = j.value("haveMaterialsOnly", haveMaterialsOnly);
        usesMyDrops = j.value("usesMyDrops", usesMyDrops);
        pokOnly = j.value("pokOnly", pokOnly);
        hideMaxed = j.value("hideMaxed", hideMaxed);
        skipBugged = j.value("skipBugged", skipBugged);
        skipUserSkipped = j.value("skipUserSkipped", skipUserSkipped);
        includeBank = j.value("includeBank", includeBank);
        includeSharedBank = j.value("includeSharedBank", includeSharedBank);
        includeDepot = j.value("includeDepot", includeDepot);
        includeHoard = j.value("includeHoard", includeHoard);
        includeKeyring = j.value("includeKeyring", includeKeyring);
        includeAlts = j.value("includeAlts", includeAlts);
        includeRealEstate = j.value("includeRealEstate", includeRealEstate);
        includeGuildBank = j.value("includeGuildBank", includeGuildBank);
        batchReservation = j.value("batchReservation", batchReservation);
        craftBookRecipes = j.value("craftBookRecipes", craftBookRecipes);
        groupByContainer = j.value("groupByContainer", groupByContainer);
        showRecipeResults = j.value("showRecipeResults", showRecipeResults);
        subCombineMode = j.value("recursiveSubCombines", subCombineMode == SubCombineMode::Recursive)
                             ? SubCombineMode::Recursive
                             : SubCombineMode::Direct;
        guideTreeView = j.value("guideTreeView", guideTreeView);
        guideOnTop = j.value("guideOnTop", guideOnTop);
        shoppingOnTop = j.value("shoppingOnTop", shoppingOnTop);
        windowWidth = std::max(800, j.value("windowWidth", windowWidth));
        windowHeight = std::max(600, j.value("windowHeight", windowHeight));
        windowMaximized = j.value("windowMaximized", windowMaximized);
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
        if (j.contains("craftQueue")) {
            ReadCraftQueue(j["craftQueue"], craftQueue);
        }
        if (j.contains("preferredSubRecipes") && j["preferredSubRecipes"].is_array()) {
            for (const auto& entry : j["preferredSubRecipes"]) {
                if (entry.is_array() && entry.size() == 2 && entry[0].is_number_integer() &&
                    entry[1].is_number_integer()) {
                    preferredSubRecipes[entry[0].get<int>()] = entry[1].get<int>();
                }
            }
        }
        if (j.contains("userSkippedRecipes") && j["userSkippedRecipes"].is_array()) {
            userSkippedRecipes = j["userSkippedRecipes"].get<std::set<int>>();
        }
        if (j.contains("favoriteRecipes") && j["favoriteRecipes"].is_array()) {
            favoriteRecipes = j["favoriteRecipes"].get<std::set<int>>();
        }
        if (j.contains("extraInventoryCharacters") && j["extraInventoryCharacters"].is_array()) {
            for (const auto& entry : j["extraInventoryCharacters"]) {
                if (entry.is_string()) {
                    const std::string name = entry.get<std::string>();
                    if (IsSafeCharacterName(name)) {
                        extraInventoryCharacters.insert(name);
                    }
                }
            }
        }
        if (j.contains("recentRecipes") && j["recentRecipes"].is_array()) {
            for (const auto& entry : j["recentRecipes"]) {
                if (entry.is_array() && entry.size() == 3 && entry[0].is_number_integer() &&
                    entry[1].is_number_integer() && entry[2].is_number_integer()) {
                    recentRecipes[entry[0].get<int>()] = {entry[1].get<std::int64_t>(), std::max(1, entry[2].get<int>())};
                }
            }
        }
        if (j.contains("skillReadings") && j["skillReadings"].is_array()) {
            for (const auto& entry : j["skillReadings"]) {
                if (!entry.is_object()) {
                    continue;
                }
                SkillReading r;
                r.character = entry.value("character", std::string());
                r.skill = entry.value("skill", std::string());
                r.actual = entry.value("actual", 0);
                r.known = entry.value("known", 0);
                r.when = entry.value("when", std::int64_t{0});
                r.fromLog = entry.value("fromLog", false);
                r.pending = entry.value("pending", false);
                if (!r.skill.empty() && r.actual > 0) {
                    skillReadings.push_back(std::move(r));
                }
            }
        }
        if (j.contains("characterProfiles") && j["characterProfiles"].is_object()) {
            for (const auto& [name, value] : j["characterProfiles"].items()) {
                if (!value.is_object() || !IsSafeCharacterName(name)) {
                    continue;
                }
                characterProfiles[name] = ReadCharacterProfile(value);
            }
            const auto active = characterProfiles.find(character);
            if (!character.empty() && active != characterProfiles.end()) {
                ApplyProfile(active->second);
            }
        } else if (!character.empty()) {
            characterProfiles[character] = CaptureActiveProfile();
        }
    }

    static nlohmann::json WriteCraftQueue(const std::map<int, int>& queue) {
        nlohmann::json rows = nlohmann::json::array();
        for (const auto& [id, amount] : queue) {
            rows.push_back({id, amount});
        }
        return rows;
    }

    static void ReadCraftQueue(const nlohmann::json& value, std::map<int, int>& queue) {
        queue.clear();
        if (value.is_array()) {
            for (const auto& entry : value) {
                if (entry.is_array() && entry.size() == 2 && entry[0].is_number_integer() &&
                    entry[1].is_number_integer()) {
                    queue[entry[0].get<int>()] = std::max(1, entry[1].get<int>());
                }
            }
            return;
        }
        if (value.is_object()) {
            for (const auto& [key, amount] : value.items()) {
                const int id = ParseIntOr(key, 0);
                if (id != 0 && amount.is_number_integer()) {
                    queue[id] = std::max(1, amount.get<int>());
                }
            }
        }
    }

    static CharacterProfile ReadCharacterProfile(const nlohmann::json& j) {
        CharacterProfile profile;
        profile.isShaman = j.value("isShaman", false);
        profile.isRogue = j.value("isRogue", false);
        profile.isGnome = j.value("isGnome", false);
        profile.race = j.value("race", std::string());
        profile.canCastEnchant = j.value("canCastEnchant", false);
        if (j.contains("queuedRecipes") && j["queuedRecipes"].is_array()) {
            profile.queuedRecipes = j["queuedRecipes"].get<std::set<int>>();
        }
        if (j.contains("craftQueue")) {
            ReadCraftQueue(j["craftQueue"], profile.craftQueue);
        }
        if (j.contains("userSkippedRecipes") && j["userSkippedRecipes"].is_array()) {
            profile.userSkippedRecipes = j["userSkippedRecipes"].get<std::set<int>>();
        }
        if (j.contains("extraInventoryCharacters") && j["extraInventoryCharacters"].is_array()) {
            for (const auto& entry : j["extraInventoryCharacters"]) {
                if (entry.is_string()) {
                    const std::string name = entry.get<std::string>();
                    if (IsSafeCharacterName(name)) {
                        profile.extraInventoryCharacters.insert(name);
                    }
                }
            }
        }
        return profile;
    }

    static nlohmann::json WriteCharacterProfile(const CharacterProfile& profile) {
        nlohmann::json j;
        j["isShaman"] = profile.isShaman;
        j["isRogue"] = profile.isRogue;
        j["isGnome"] = profile.isGnome;
        j["race"] = profile.race;
        j["canCastEnchant"] = profile.canCastEnchant;
        j["queuedRecipes"] = profile.queuedRecipes;
        j["craftQueue"] = WriteCraftQueue(profile.craftQueue);
        j["userSkippedRecipes"] = profile.userSkippedRecipes;
        j["extraInventoryCharacters"] = profile.extraInventoryCharacters;
        return j;
    }

public:
    std::string Serialize() const {
        nlohmann::json j;
        j["eqDirectory"] = eqDirectory;
        j["character"] = character;
        j["databasePath"] = databasePath;
        j["autoReload"] = autoReload;
        j["watchLog"] = watchLog;
        j["checkForUpdates"] = checkForUpdates;
        j["appMode"] = static_cast<int>(appMode);
        j["isShaman"] = isShaman;
        j["isRogue"] = isRogue;
        j["isGnome"] = isGnome;
        j["race"] = race;
        j["canCastEnchant"] = canCastEnchant;
        j["haveMaterialsOnly"] = haveMaterialsOnly;
        j["usesMyDrops"] = usesMyDrops;
        j["pokOnly"] = pokOnly;
        j["hideMaxed"] = hideMaxed;
        j["skipBugged"] = skipBugged;
        j["skipUserSkipped"] = skipUserSkipped;
        j["includeBank"] = includeBank;
        j["includeSharedBank"] = includeSharedBank;
        j["includeDepot"] = includeDepot;
        j["includeHoard"] = includeHoard;
        j["includeKeyring"] = includeKeyring;
        j["includeAlts"] = includeAlts;
        j["includeRealEstate"] = includeRealEstate;
        j["includeGuildBank"] = includeGuildBank;
        j["batchReservation"] = batchReservation;
        j["craftBookRecipes"] = craftBookRecipes;
        j["groupByContainer"] = groupByContainer;
        j["showRecipeResults"] = showRecipeResults;
        j["recursiveSubCombines"] = subCombineMode == SubCombineMode::Recursive;
        j["guideTreeView"] = guideTreeView;
        j["guideOnTop"] = guideOnTop;
        j["shoppingOnTop"] = shoppingOnTop;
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
        j["windowWidth"] = windowWidth;
        j["windowHeight"] = windowHeight;
        j["windowMaximized"] = windowMaximized;
        j["queuedRecipes"] = queuedRecipes;
        j["craftQueue"] = WriteCraftQueue(craftQueue);
        j["preferredSubRecipes"] = preferredSubRecipes;
        j["userSkippedRecipes"] = userSkippedRecipes;
        j["favoriteRecipes"] = favoriteRecipes;
        j["extraInventoryCharacters"] = extraInventoryCharacters;
        nlohmann::json profiles = nlohmann::json::object();
        auto savedProfiles = characterProfiles;
        if (!character.empty() && IsSafeCharacterName(character)) {
            savedProfiles[character] = CaptureActiveProfile();
        }
        for (const auto& [name, profile] : savedProfiles) {
            if (IsSafeCharacterName(name)) {
                profiles[name] = WriteCharacterProfile(profile);
            }
        }
        j["characterProfiles"] = profiles;
        nlohmann::json recent = nlohmann::json::array();
        for (const auto& [id, view] : recentRecipes) {
            recent.push_back({id, view.lastViewed, view.count});
        }
        j["recentRecipes"] = recent;
        nlohmann::json readings = nlohmann::json::array();
        for (const auto& r : skillReadings) {
            readings.push_back({{"character", r.character}, {"skill", r.skill}, {"actual", r.actual},
                                {"known", r.known}, {"when", r.when}, {"fromLog", r.fromLog},
                                {"pending", r.pending}});
        }
        j["skillReadings"] = readings;
        return j.dump(2);
    }
};

// Loads `path` into `cfg`. An unreadable file is moved to AppConfig::CorruptPath and the backup
// copy is tried instead; if that fails too, defaults are used. Returns a message for the user when
// something had to be recovered, or an empty string.
inline std::string LoadConfigWithRecovery(AppConfig& cfg, const std::filesystem::path& path) {
    if (cfg.Load(path) != AppConfig::LoadResult::Unreadable) {
        return {};
    }
    const std::filesystem::path corrupt = AppConfig::CorruptPath(path);
    std::error_code ec;
    std::filesystem::remove(corrupt, ec);
    std::filesystem::rename(path, corrupt, ec);
    if (ec) {
        std::filesystem::copy_file(path, corrupt, std::filesystem::copy_options::overwrite_existing, ec);
    }
    const std::string kept = " The damaged file was kept as " + corrupt.filename().string() + ".";
    cfg = AppConfig{};
    if (cfg.Load(AppConfig::BackupPath(path)) == AppConfig::LoadResult::Ok) {
        return "Settings file was damaged, so the previous saved copy was restored." + kept;
    }
    return "Settings file was damaged and no backup could be read, so default settings are in use." + kept;
}

} // namespace eq
