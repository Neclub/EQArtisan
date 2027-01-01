#pragma once

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#include "models/Recipe.hpp"
#include "models/Tradeskill.hpp"

struct sqlite3;

namespace eq {

// Everything the planner needs from the database, loaded into memory once.
struct Catalog {
    std::vector<Tradeskill> tradeskills;
    std::unordered_map<int, Recipe> recipes;
    std::unordered_map<int, Recipe> enchantments;                 // Negative id -> caster enchantment pseudo-recipe
    std::unordered_map<int, Item> items;
    std::unordered_map<int, Vendor> vendors;
    std::unordered_map<int, std::vector<VendorOffer>> offersByItem;
    std::unordered_map<int, std::vector<ItemConversion>> conversionsByTarget;
    std::unordered_map<int, std::vector<int>> recipesByOutput;    // item id -> recipes that make it
    std::unordered_map<int, int> enchantmentByOutput;             // item id -> enchantments key (negative id)
    std::unordered_map<int, int> enchantmentHandOffByOutput;      // item id -> hand-off-to-an-Enchanter key
    std::unordered_map<int, std::vector<int>> recipesUsingItem;   // item id -> recipes that use it
    // Placeholder catalog recipes only: dump IDs for these are still unknown, so AP mode
    // matches them by skill and name. Real game IDs match by recipe ID.
    std::unordered_map<std::string, int> placeholderRecipeIdBySkillAndName;
    // Group/raid drops (e.g. Gilded Belt Buckle) and the tradeskill containers they empower.
    std::unordered_map<int, std::vector<int>> containersForDrop;  // drop item id -> container item ids
    std::unordered_map<int, std::vector<int>> dropsForContainer;  // container item id -> drop item ids
    // Weapon, augment, jewelry, and range-idol containers -> finished Group and/or Raid items.
    std::unordered_map<int, std::vector<ContainerResult>> resultsForContainer;
    std::unordered_map<int, std::vector<int>> containersForResult; // finished item id -> container item ids
    std::unordered_map<std::string, int> lowestItemIdByNormalizedName;
    std::unordered_map<std::string, std::vector<int>> recipeIdsByNormalizedName;
    std::string source;

    const Tradeskill* FindTradeskill(int id) const;
    const Tradeskill* FindTradeskillByName(const std::string& name) const;
    const Recipe* FindRecipe(int id) const;
    const Item* FindItem(int id) const;
    std::string ItemName(int id) const;

    static std::string SkillNameKey(int tradeskillId, const std::string& recipeName);
};

class DatabaseManager {
public:
    DatabaseManager() = default;
    ~DatabaseManager();
    DatabaseManager(const DatabaseManager&) = delete;
    DatabaseManager& operator=(const DatabaseManager&) = delete;

    // Opens (or creates) the database and makes sure the schema and the
    // tradeskill table exist.
    bool Open(const std::filesystem::path& path);
    void Close();
    bool IsOpen() const { return db_ != nullptr; }
    const std::string& LastError() const { return lastError_; }

    bool InitializeSchema();
    int CountRecipes();

    // Loads items, vendors, recipes and conversions from a seed JSON file
    // (same format as scripts/seed_db.py).
    bool ImportSeedJson(const std::filesystem::path& jsonPath);

    std::vector<Tradeskill> LoadTradeskills();
    bool LoadCatalog(Catalog& out);

private:
    bool Exec(const char* sql);
    bool Fail(const std::string& what);

    sqlite3* db_ = nullptr;
    std::string lastError_;
};

} // namespace eq
