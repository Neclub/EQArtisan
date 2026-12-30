#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/Config.hpp"
#include "core/TextUtil.hpp"
#include "db/DatabaseManager.hpp"
#include "models/CharacterState.hpp"
#include "models/Recipe.hpp"
#include "models/Tradeskill.hpp"

namespace eq {

enum class Craftability {
    CanCraft,   // Everything needed is already owned.
    BuyMissing, // Only vendor-bought items are missing.
    NeedsFarm,  // Something must be farmed, foraged, quested or crafted elsewhere.
    NoData,     // The catalog has no component list for this recipe.
    ScribeBook, // Learned by scribing a recipe book instead of crafting.
};

const char* CraftabilityLabel(Craftability c);

struct RecipeRow {
    const Recipe* recipe = nullptr;
    Craftability status = Craftability::NoData;
    std::int64_t missingCostCp = 0;
    int itemsToBuy = 0;
    int itemsToFarm = 0;
    bool usesOwnedNonVendorItem = false; // Hint: an owned rare/dropped item is used here.
    bool allPurchasesInPok = true;
};

// A learned recipe from the character's dump, matched against the catalog.
struct KnownRow {
    int recipeId = 0;
    int tradeskillId = 0;
    std::string name;
    const Recipe* recipe = nullptr; // nullptr when the catalog does not know it.
    bool counts = true;
};

struct ShoppingLine {
    int itemId = 0;
    std::string itemName;
    int count = 0;
    std::int64_t priceEachCp = 0;
    std::int64_t totalCp = 0;
    bool isFree = false;
    bool isLimited = false; // Vendor starts with finite stock per server/zone reset.
    int vendorId = 0;
    std::string vendorName;
    std::string zoneShort;
    std::string zoneFull;
    std::string loc; // "Y, X, Z" or empty.
    std::string vendorNotes;
    std::string faction; // Vendor only sells at this faction, e.g. "Coldain (Apprehensive or better)".
};

struct PullLine {
    int itemId = 0;
    std::string itemName;
    int count = 0;
    InventoryBucket bucket = InventoryBucket::Bank;
    std::string where; // Alt pulls: "Name_server - Bank5-Slot2". Empty means the bucket name says it all.
};

struct MissingLine {
    int itemId = 0;
    int zamItemId = 0;
    std::string itemName;
    int need = 0;
    int inventory = 0;
    int bank = 0;
    int depot = 0;
    std::string action;
    std::string zone;
    std::string mob;
};

struct SubCombineLine {
    int recipeId = 0;
    std::string recipeName;
    std::string tradeskill;
    int combines = 0;
};

// A recipe book that teaches recipes in the plan, so they need no crafting.
struct BookNeed {
    std::string key;    // Raw catalog value, e.g. "PoK_Scribe Zikett_Magical Treats".
    std::string zone;   // "PoK"
    std::string vendor; // "Scribe Zikett"
    std::string title;  // "Magical Treats"
    std::string loc;    // Vendor "Y, X, Z" from the vendor table, or empty.
    std::vector<int> recipeIds;
};

// Splits "Zone_Vendor_Title" at the first two underscores.
BookNeed ParseBookSource(const std::string& source);

struct Plan {
    std::vector<int> recipeIds;
    std::vector<int> recipesWithoutData;
    std::vector<BookNeed> books; // Recipes to scribe from books, kept out of the shopping list.
    std::vector<ShoppingLine> shopping; // Sorted by zone (PoK first), vendor, item.
    std::vector<PullLine> bank;         // Bank and shared bank pulls.
    std::vector<PullLine> depot;
    std::vector<PullLine> alts;         // Backup stock taken from other characters.
    std::vector<PullLine> storage;      // Housing plot crates, then the guild bank.
    std::vector<MissingLine> missing;
    std::vector<SubCombineLine> subCombines;
    std::int64_t totalCostCp = 0;

    bool Empty() const { return shopping.empty() && bank.empty() && depot.empty() && alts.empty() && storage.empty() &&
                                missing.empty(); }
};

// How one component of a crafting step gets covered.
struct StepPart {
    const RecipeComponent* component = nullptr;
    long long need = 0;       // For all combines of the step. Returned tools need one.
    long long fromStock = 0;  // Owned, including interchangeable items.
    long long toBuy = 0;
    long long toCraft = 0;    // Made by an earlier step.
    long long fromLeftover = 0; // Extra output of a sub-combine already planned (it made more than needed).
    long long missing = 0;    // Farm, forage, quest...
    int craftRecipeId = 0;
    bool toolCovered = false; // A returned tool already planned by an earlier step or recipe.
    bool depthLimited = false; // Missing only because the sub-combine chain hit the depth limit.
};

struct CraftStep {
    const Recipe* recipe = nullptr;
    int combines = 0;
    int depth = 0; // 0 for the queued recipe itself.
    std::vector<StepPart> parts;
};

// Everything needed to craft one recipe, sub-combines included.
struct CraftGuide {
    const Recipe* recipe = nullptr;
    Craftability status = Craftability::NoData;
    std::vector<CraftStep> steps; // Deepest sub-combines first; the recipe itself is last.
    std::int64_t buyCostCp = 0;
    int itemsToFarm = 0;
};

// Crafting guides for a whole queue.
struct QueueGuides {
    std::vector<CraftGuide> pages;      // Recipes that need their own combine, in queue order.
    std::vector<int> bookRecipes;       // Learned by scribing a book instead.
    std::map<int, int> learnedInSteps;  // Queued recipe -> page whose sub-combine step teaches it.
};

struct SourceReminder {
    std::string label; // Book name or "Zone_NPC".
    bool isBook = true;
    int unknownRecipes = 0;
};

// A recipe book that still teaches recipes the character has not learned.
struct MissingBook {
    BookNeed book;               // recipeIds: the unlearned recipes it teaches.
    int prizeRecipes = 0;        // Of those, how many count toward Artisan's Prize.
    std::vector<int> tradeskillIds;
    int itemId = 0;              // 0 when the book is not in the item catalog.
    std::int64_t priceCp = 0;    // 0 when no vendor price is known (unless isFree).
    bool isFree = false;
    int owned = 0;               // Copies held anywhere (bags, bank, depot...).
};

// A tool: a component handed back after the combine (Smithy Hammer, Pliers...). Never a container.
struct ToolRow {
    int itemId = 0;
    std::string itemName;
    int recipeCount = 0;  // Recipes in the chosen skill(s) and expansion that use it.
    ItemHoldings holdings;
    int owned = 0;        // Copies in the storage the settings count.
    std::vector<ShoppingLine> vendors; // PoK first, then unlimited stock, no faction, cheapest. count is 1.
    std::vector<const Recipe*> makers; // Recipes that make it, by skill, trivial and name.
    std::string farmAction;
    std::string farmZone;
    std::string farmMob;
    int zamItemId = 0;
};

// A saved queue read back from `Runs,RecipeID,Recipe` CSV (ShareCraft's craft list format).
struct QueueImport {
    std::vector<std::pair<int, int>> rows; // Recipe id, runs (combines). In file order, no repeats.
    std::vector<std::string> unmatched;    // Rows whose recipe was not found, as written.
};

// How many combines of one recipe can be made from owned stock alone, or what
// one combine is short when owned stock cannot cover even a single combine.
struct MakeCountReadout {
    int runsFromStock = 0;
    bool capped = false;
    int missingDropped = 0;
    int missingVendor = 0;
    bool hasData = false;
    bool needsVendor = false; // Some vendor items must be bought (only when buys are allowed).
};

class RecipeEngine {
public:
    void SetCatalog(const Catalog* catalog);
    void SetCharacter(const CharacterState* character);

    const Catalog* GetCatalog() const { return catalog_; }
    const CharacterState* GetCharacter() const { return character_; }

    // Progress and visibility.
    static bool IsSkillAvailable(const Tradeskill& skill, const AppConfig& cfg);
    // Whether the character's race may make a recipe with this req_race.
    static bool RaceAllows(const std::string& reqRace, const AppConfig& cfg);
    SkillProgress Progress(int tradeskillId) const;
    int ArtisanPrizePoints(const AppConfig& cfg) const;
    bool IsKnown(int recipeId) const { return known_.count(recipeId) > 0; }

    // The catalog recipe a "You have learned the recipe <name>" log line refers to: an unknown
    // tradeskill recipe with that name, preferring one in `preferred` (queue, open guide), then one
    // that counts toward 350, then the lowest id. 0 when none matches or all are already known.
    int ResolveLearnedRecipe(const std::string& name, const std::set<int>& preferred) const;

    // The item id for a name from the log ("You purchased 2 Angelica ...", "You have looted ..."): an
    // item on the plan's shopping or missing list first, then any catalog item with that name
    // (lowest id). 0 if none.
    int ResolveItemByName(const std::string& name, const Plan* plan = nullptr) const;
    // Counts toward Artisan's Prize.
    static bool Qualifies(const Recipe& recipe);

    // Recipe lists for one tradeskill.
    std::vector<KnownRow> KnownRecipes(int tradeskillId) const;
    std::vector<RecipeRow> UnknownRecipes(int tradeskillId, const AppConfig& cfg) const;
    // Crafting mode: every recipe that passes the filters, learned or not.
    std::vector<RecipeRow> AllRecipes(int tradeskillId, const AppConfig& cfg) const;
    RecipeRow Evaluate(const Recipe& recipe, const AppConfig& cfg) const;
    // Catalog expansions, newest release first.
    std::vector<std::string> Expansions() const;
    // Position in release order (0 = Original). Unlisted names rank after all known ones.
    static int ExpansionRank(const std::string& name);
    std::vector<SourceReminder> Reminders(int tradeskillId, const AppConfig& cfg) const;
    // Every recipe book that teaches at least one recipe the character can learn
    // but has not. Sorted by zone, vendor, then title.
    std::vector<MissingBook> MissingBooks(const AppConfig& cfg) const;
    // Tools used by recipes of one tradeskill (0 = every available skill) that pass the class, race
    // and expansion filters, most used first. Items that are also a recipe container are left out.
    std::vector<ToolRow> Tools(int tradeskillId, const AppConfig& cfg) const;

    // Planning. `itemsWanted` maps a recipe id to how many items to make (Crafting
    // mode); recipes not in it get one combine, which is all learning needs.
    using Quantities = std::map<int, int>;
    Plan BuildPlan(const std::vector<int>& recipeIds, const AppConfig& cfg, const Quantities& itemsWanted = {}) const;
    std::vector<int> SelectNextSkillPoint(int tradeskillId, const AppConfig& cfg) const;
    // Largest conflict-free set of unknown qualifying recipes craftable right now
    // from owned stock (`allowVendorBuys == false`) or owned stock plus vendor items
    // (`allowVendorBuys == true`, respecting `cfg.pokOnly`). Pass `tradeskillId == 0`
    // to scan all available non-maxed tradeskills.
    std::vector<int> SelectCraftableSet(int tradeskillId, const AppConfig& cfg, bool allowVendorBuys) const;
    // Simulate repeated combines from owned stock alone (up to `maxRuns`). With `allowVendorBuys`,
    // vendor items are bought as needed, so only farmed/dropped items limit the count; sub-combines
    // are always expanded and stock reserved by other queued crafts (`cfg.craftQueue`) is held back.
    MakeCountReadout CountInventoryRuns(int recipeId, const AppConfig& cfg, int maxRuns = 1000,
                                        bool allowVendorBuys = false) const;
    // Step-by-step crafting guides, one per recipe, in the given order. Sub-combines
    // are always expanded. With batch reservation on, owned items are shared out
    // across the recipes the same way BuildPlan does.
    std::vector<CraftGuide> BuildCraftGuides(const std::vector<int>& recipeIds, const AppConfig& cfg,
                                             const Quantities& itemsWanted = {}) const;
    // Guides for a queue. In Artisan's Prize mode, a queued recipe that another
    // queued recipe makes as a sub-combine is learned there, so it gets no page of its own.
    QueueGuides BuildQueueGuides(const std::vector<int>& recipeIds, const AppConfig& cfg,
                                 const Quantities& itemsWanted = {}) const;
    // `ids` regrouped by container (stable within a container; no container last), so a queue is
    // worked one station at a time. A recipe still comes after any queued recipe that makes one of
    // its components.
    std::vector<int> OrderByContainer(const std::vector<int>& ids) const;
    // Station a recipe is made in, for grouping: "Jewelry Making Table (Placeable)" -> "Jewelry Making Table".
    static std::string StationName(const Recipe& recipe);
    // Combines needed for one queued recipe.
    static int CombinesFor(const Recipe& recipe, const Quantities& itemsWanted);

    // Inventory helpers.
    ItemHoldings Holdings(int itemId) const;
    // No Trade items cannot be handed over, so alt and guild bank copies do not count.
    bool IsNoTrade(int itemId) const;
    int Available(int itemId, const AppConfig& cfg) const;
    const VendorOffer* BestOffer(int itemId, const AppConfig& cfg) const;

    // Item lookup and sub-recipe selection.
    std::vector<const Item*> SearchItems(const std::string& text, size_t limit) const;
    std::vector<const Recipe*> RecipesUsing(int itemId) const;
    std::vector<const Recipe*> RecipesMaking(int itemId) const;
    // Tradeskill recipes for the containers a group/raid drop goes in (Gilded Belt Buckle ->
    // Forlorn Belt of the Acrobat, ...), by name.
    std::vector<const Recipe*> ContainerRecipesForDrop(int dropItemId) const;
    // Tradeskill recipes for the container a finished Group/Raid item comes from
    // (Longsword of Mirrored Coins -> Forlorn Longsword).
    std::vector<const Recipe*> ContainerRecipesForResult(int resultItemId) const;
    std::vector<const Recipe*> AlternateSubRecipes(int itemId, const AppConfig& cfg) const;
    // Enchantment step for itemId: the cast (canCastEnchant) or the hand-off to an Enchanter, else nullptr.
    const Recipe* EnchantmentFor(int itemId, const AppConfig& cfg) const;
    const Recipe* ChooseSubRecipe(int itemId, const AppConfig& cfg, int preferredRecipeId = 0) const;

    // Exports.
    static std::string ShoppingCsv(const Plan& plan);
    static std::string PullCsv(const std::vector<PullLine>& lines);
    static std::string MissingCsv(const Plan& plan);
    // The recipe list as shown (skill, name, trivial, expansion, source, cost, EQTC/ZAM links).
    std::string UnknownCsv(const std::vector<RecipeRow>& rows) const;
    // "Book: Magical Treats (Scribe Zikett, PoK)", "NPC: ...", "Cultural combine" or "Combine".
    static std::string RecipeSourceText(const Recipe& recipe);
    std::string ShoppingText(const Plan& plan) const;
    // Saved queues: `Runs,RecipeID,Recipe`, one row per recipe, runs from CombinesFor.
    std::string QueueCsv(const std::vector<int>& recipeIds, const Quantities& itemsWanted) const;
    // Rows match by RecipeID, or by recipe name when the ID is missing or unknown. A header row
    // (any order of Runs / RecipeID / Recipe) is optional; without one the columns are in that order.
    QueueImport ParseQueueCsv(const std::string& text) const;
private:
    struct Ledger;
    struct SubRecipeScore;
    mutable std::string searchCacheText_; // cfg.searchText that searchCache_ was parsed from.
    mutable SearchQuery searchCache_;
    void RebuildKnown();
    bool IsRecipeAllowed(const Recipe& recipe, const AppConfig& cfg) const;
    bool PassesFilters(const Recipe& recipe, const AppConfig& cfg) const;
    bool UsesOwnedDrop(const Recipe& recipe, const AppConfig& cfg, int depth = 0) const;
    static bool LearnFromBook(const Recipe& recipe, const AppConfig& cfg);
    StepPart Require(int itemId, long long quantity, int subRecipeHint, int depth, const AppConfig& cfg,
                     Ledger& ledger) const;
    StepPart RequireComponent(const RecipeComponent& comp, long long combines, int depth, const AppConfig& cfg,
                              Ledger& ledger) const;
    static void AddPart(StepPart& total, const StepPart& part);
    ItemHoldings UsableHoldings(int itemId) const;
    long long TakeFromPools(int itemId, long long quantity, const AppConfig& cfg, Ledger& ledger) const;
    long long PoolAvailable(int itemId, const AppConfig& cfg, const Ledger& ledger) const;
    SubRecipeScore EstimateSubRecipeCost(const Recipe& recipe, const AppConfig& cfg,
                                         std::unordered_set<int>& activeOutputs, int depth) const;
    const Recipe* BestSubRecipe(int itemId, int preferredRecipeId, const AppConfig& cfg,
                                const std::unordered_set<int>* activeOutputs = nullptr, int scoreDepth = 0) const;
    void PlanRecipe(const Recipe& recipe, int combines, const AppConfig& cfg, Ledger& ledger) const;
    Plan FinishPlan(const Ledger& ledger, const AppConfig& cfg) const;

    const Catalog* catalog_ = nullptr;
    const CharacterState* character_ = nullptr;
    std::unordered_map<int, std::vector<const Recipe*>> recipesBySkill_;
    std::unordered_set<int> known_;                    // Catalog recipe ids the character knows.
    std::unordered_map<int, int> knownCountBySkill_;   // Learned recipes that count, per skill.
    std::unordered_map<int, int> qualifyingBySkill_;   // Qualifying catalog recipes, per skill.
    std::unordered_map<int, int> unknownBySkill_;      // Qualifying catalog recipes not yet learned.
    std::unordered_map<int, std::vector<KnownRow>> knownRowsBySkill_;
};

} // namespace eq
