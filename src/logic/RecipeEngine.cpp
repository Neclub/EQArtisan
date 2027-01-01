#include "logic/RecipeEngine.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <set>
#include <sstream>

#include "core/Currency.hpp"
#include "core/TextUtil.hpp"

namespace eq {

namespace {

// Deepest counting recipe chain in the catalog is 7 (Purified Velium-Platinum Bar).
constexpr int kMaxSubCombineDepth = 10;
constexpr const char* kPokZone = "poknowledge";

long long CeilDiv(long long a, long long b) {
    return b <= 0 ? a : (a + b - 1) / b;
}

// Release order, oldest first. Names must match the catalog spelling.
constexpr const char* kExpansionOrder[] = {
    "Original",
    "Ruins of Kunark",
    "Scars of Velious",
    "Shadows of Luclin",
    "Planes of Power",
    "Legacy of Ykesha",
    "Lost Dungeons of Norrath",
    "Gates of Discord",
    "Omens of War",
    "Dragons of Norrath",
    "Depths of Darkhollow",
    "Prophecy of Ro",
    "Serpents Spine",
    "The Buried Sea",
    "Secrets of Faydwer",
    "Seeds of Destruction",
    "Underfoot",
    "House of Thule",
    "Veil of Alaris",
    "Rain of Fear",
    "Call of the Forsaken",
    "The Darkened Sea",
    "The Broken Mirror",
    "Empires of Kunark",
    "Ring of Scale",
    "The Burning Lands",
    "Torment of Velious",
    "Claws of Veeshan",
    "Terror of Luclin",
    "Night of Shadows",
    "Laurion's Song",
    "The Outer Brood",
    "Shattering of Ro",
    "Favors of Fortune",
};

int StatusRank(Craftability c) {
    switch (c) {
    case Craftability::ScribeBook: return -1;
    case Craftability::CanCraft: return 0;
    case Craftability::BuyMissing: return 1;
    case Craftability::NeedsFarm: return 2;
    case Craftability::NoData: return 3;
    }
    return 4;
}

std::string CsvField(const std::string& value) {
    if (value.find_first_of(",\"\n") == std::string::npos) {
        return value;
    }
    std::string out = "\"";
    for (char c : value) {
        if (c == '"') {
            out += '"';
        }
        out += c;
    }
    out += '"';
    return out;
}

// One CSV line split into fields; "a ""b""" style quoting.
std::vector<std::string> SplitCsvLine(std::string_view line) {
    std::vector<std::string> fields(1);
    bool quoted = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quoted) {
            if (c == '"' && i + 1 < line.size() && line[i + 1] == '"') {
                fields.back() += '"';
                ++i;
            } else if (c == '"') {
                quoted = false;
            } else {
                fields.back() += c;
            }
        } else if (c == '"') {
            quoted = true;
        } else if (c == ',') {
            fields.emplace_back();
        } else if (c != '\r') {
            fields.back() += c;
        }
    }
    for (auto& f : fields) {
        f = Trim(f);
    }
    return fields;
}

std::string FormatLoc(const Vendor& v) {
    if (!v.hasLoc) {
        return {};
    }
    char buffer[96];
    std::snprintf(buffer, sizeof(buffer), "%.0f, %.0f, %.0f", v.locY, v.locX, v.locZ);
    return buffer;
}

// Book sources only name the vendor, so match it against the vendor table by name.
std::string BookVendorLoc(const Catalog& catalog, const std::string& vendorName) {
    for (const auto& [id, v] : catalog.vendors) {
        if (v.hasLoc && v.name == vendorName) {
            return FormatLoc(v);
        }
    }
    return {};
}

int Clamp(long long value) {
    return static_cast<int>(std::clamp<long long>(value, 0, 2147483647LL));
}

} // namespace

const char* CraftabilityLabel(Craftability c) {
    switch (c) {
    case Craftability::CanCraft: return "Can craft";
    case Craftability::BuyMissing: return "Buy missing";
    case Craftability::NeedsFarm: return "Needs farming";
    case Craftability::NoData: return "No component data";
    case Craftability::ScribeBook: return "Scribe book";
    }
    return "";
}

BookNeed ParseBookSource(const std::string& source) {
    BookNeed book;
    book.key = source;
    const size_t first = source.find('_');
    const size_t second = first == std::string::npos ? std::string::npos : source.find('_', first + 1);
    if (second == std::string::npos) {
        book.title = source;
        return book;
    }
    book.zone = source.substr(0, first);
    book.vendor = source.substr(first + 1, second - first - 1);
    book.title = source.substr(second + 1);
    return book;
}

// Undo journal for trial-planning one candidate recipe on a shared Ledger.
struct TrialJournal {
    std::vector<std::pair<int, std::optional<ItemHoldings>>> usedUndo;
    std::vector<std::pair<int, long long>> spareUndo;
    std::vector<int> toolsAdded;
    bool hadBuy = false;
    bool hadMissing = false;

    void Reset() {
        usedUndo.clear();
        spareUndo.clear();
        toolsAdded.clear();
        hadBuy = false;
        hadMissing = false;
    }
};

// Running totals while planning one or more recipes.
struct RecipeEngine::Ledger {
    std::unordered_map<int, ItemHoldings> used;    // Taken from each bucket in the current reservation.
    std::unordered_map<int, ItemHoldings> pulled;  // Taken across the whole plan (for Bank/Depot lists).
    std::unordered_set<int> toolsCovered;          // Returned tools only need one copy.
    std::unordered_set<int> activeOutputs;         // Output items currently on the recursive combine stack.
    std::unordered_map<int, long long> spare;      // Extra output from sub-combines that make more than needed.
    std::map<int, long long> buy;
    std::map<int, long long> missing;
    std::map<int, long long> subCombines;
    std::vector<int> recipeIds;
    std::vector<int> noData;
    std::map<std::string, std::vector<int>> books; // Book source -> recipe ids.
    std::map<int, CraftStep>* trace = nullptr;     // Steps by recipe id, only when building guides.
    TrialJournal* journal = nullptr;               // Non-null during trial scans (SelectCraftableSet / InventoryRuns).
};

void RecipeEngine::SetCatalog(const Catalog* catalog) {
    catalog_ = catalog;
    recipesBySkill_.clear();
    if (catalog_) {
        for (const auto& [id, recipe] : catalog_->recipes) {
            recipesBySkill_[recipe.tradeskillId].push_back(&recipe);
        }
        for (auto& [skill, list] : recipesBySkill_) {
            std::sort(list.begin(), list.end(), [](const Recipe* a, const Recipe* b) {
                if (a->trivial != b->trivial) {
                    return a->trivial < b->trivial;
                }
                return a->name < b->name;
            });
        }
    }
    RebuildKnown();
}

void RecipeEngine::SetCharacter(const CharacterState* character) {
    character_ = character;
    RebuildKnown();
}

bool RecipeEngine::LearnFromBook(const Recipe& recipe, const AppConfig& cfg) {
    // Crafting mode makes items, so book recipes are crafted like any other.
    return cfg.appMode == AppMode::Prize && !recipe.recipeBook.empty() && !cfg.craftBookRecipes;
}

int RecipeEngine::CombinesFor(const Recipe& recipe, const Quantities& itemsWanted) {
    const auto it = itemsWanted.find(recipe.id);
    if (it == itemsWanted.end()) {
        return 1;
    }
    return static_cast<int>(std::max<long long>(1, CeilDiv(it->second, recipe.outputQuantity)));
}

bool RecipeEngine::Qualifies(const Recipe& recipe) {
    return recipe.countsToward350 && (recipe.trivial < 0 || recipe.trivial >= kMinQualifyingTrivial);
}

void RecipeEngine::RebuildKnown() {
    known_.clear();
    knownCountBySkill_.clear();
    qualifyingBySkill_.clear();
    unknownBySkill_.clear();
    knownRowsBySkill_.clear();
    if (!catalog_) {
        return;
    }
    for (const auto& skill : catalog_->tradeskills) {
        auto& rows = knownRowsBySkill_[skill.id];
        int counting = 0;
        if (character_) {
            const auto it = character_->learnedBySkill.find(skill.name);
            if (it != character_->learnedBySkill.end()) {
                std::unordered_set<int> seen;
                for (const auto& learned : it->second) {
                    if (!seen.insert(learned.id).second) {
                        continue;
                    }
                    KnownRow row;
                    row.recipeId = learned.id;
                    row.tradeskillId = skill.id;
                    row.name = learned.name;
                    // Match by recipe ID. Name is used only when the catalog still has a
                    // placeholder ID for that recipe, because the dump then has the real game ID.
                    const auto byId = catalog_->recipes.find(learned.id);
                    if (byId != catalog_->recipes.end()) {
                        row.recipe = &byId->second;
                    } else {
                        const auto byName = catalog_->placeholderRecipeIdBySkillAndName.find(
                            Catalog::SkillNameKey(skill.id, learned.name));
                        if (byName != catalog_->placeholderRecipeIdBySkillAndName.end()) {
                            row.recipe = &catalog_->recipes.at(byName->second);
                        }
                    }
                    // Recipes the catalog does not list (mostly cultural recipes)
                    // still count: EverQuest only lists recipes that were learned.
                    row.counts = row.recipe == nullptr || Qualifies(*row.recipe);
                    if (row.recipe) {
                        known_.insert(row.recipe->id);
                    }
                    if (row.counts) {
                        ++counting;
                    }
                    rows.push_back(std::move(row));
                }
            }
        }
        std::sort(rows.begin(), rows.end(), [](const KnownRow& a, const KnownRow& b) { return a.name < b.name; });
        knownCountBySkill_[skill.id] = counting;

        int qualifying = 0;
        int unknown = 0;
        const auto list = recipesBySkill_.find(skill.id);
        if (list != recipesBySkill_.end()) {
            for (const Recipe* r : list->second) {
                if (Qualifies(*r)) {
                    ++qualifying;
                    if (!known_.count(r->id)) {
                        ++unknown;
                    }
                }
            }
        }
        qualifyingBySkill_[skill.id] = qualifying;
        unknownBySkill_[skill.id] = unknown;
    }
}

int RecipeEngine::ResolveLearnedRecipe(const std::string& name, const std::set<int>& preferred) const {
    if (!catalog_) {
        return 0;
    }
    const std::string key = NormalizeName(name);
    std::vector<const Recipe*> candidates;
    if (const auto indexed = catalog_->recipeIdsByNormalizedName.find(key);
        indexed != catalog_->recipeIdsByNormalizedName.end()) {
        for (int id : indexed->second) {
            if (id > 0 && !known_.count(id)) {
                if (const Recipe* recipe = catalog_->FindRecipe(id)) {
                    candidates.push_back(recipe);
                }
            }
        }
    } else if (catalog_->recipeIdsByNormalizedName.empty()) {
        for (const auto& [id, recipe] : catalog_->recipes) {
            if (id > 0 && !known_.count(id) && NormalizeName(recipe.name) == key) {
                candidates.push_back(&recipe);
            }
        }
    }
    if (candidates.empty()) {
        return 0;
    }
    std::sort(candidates.begin(), candidates.end(), [&](const Recipe* a, const Recipe* b) {
        const bool pa = preferred.count(a->id) > 0;
        const bool pb = preferred.count(b->id) > 0;
        if (pa != pb) {
            return pa;
        }
        if (a->countsToward350 != b->countsToward350) {
            return a->countsToward350;
        }
        return a->id < b->id;
    });
    return candidates.front()->id;
}

int RecipeEngine::ResolveItemByName(const std::string& name, const Plan* plan) const {
    const std::string key = NormalizeName(name);
    if (plan) {
        for (const auto& line : plan->shopping) {
            if (NormalizeName(line.itemName) == key) {
                return line.itemId;
            }
        }
        for (const auto& line : plan->missing) {
            if (NormalizeName(line.itemName) == key) {
                return line.itemId;
            }
        }
    }
    if (!catalog_) {
        return 0;
    }
    if (const auto it = catalog_->lowestItemIdByNormalizedName.find(key);
        it != catalog_->lowestItemIdByNormalizedName.end()) {
        return it->second;
    }
    if (!catalog_->lowestItemIdByNormalizedName.empty()) {
        return 0;
    }
    int best = 0;
    for (const auto& [id, item] : catalog_->items) {
        if ((best == 0 || id < best) && NormalizeName(item.name) == key) {
            best = id;
        }
    }
    return best;
}

bool RecipeEngine::IsSkillAvailable(const Tradeskill& skill, const AppConfig& cfg) {
    if (!skill.isRestricted) {
        return true;
    }
    if (skill.name == "Alchemy") {
        return cfg.isShaman;
    }
    if (skill.name == "Poisonmaking") {
        return cfg.isRogue;
    }
    if (skill.name == "Tinkering") {
        return cfg.isGnome;
    }
    return true;
}

bool RecipeEngine::RaceAllows(const std::string& reqRace, const AppConfig& cfg) {
    if (reqRace.empty()) {
        return true;
    }
    if (reqRace == "GNM") {
        return cfg.isGnome;
    }
    return cfg.race.empty() || cfg.race == reqRace;
}

SkillProgress RecipeEngine::Progress(int tradeskillId) const {
    SkillProgress p;
    if (!catalog_) {
        return p;
    }
    const Tradeskill* skill = catalog_->FindTradeskill(tradeskillId);
    if (!skill) {
        return p;
    }
    const auto known = knownCountBySkill_.find(tradeskillId);
    p = ComputeProgress(*skill, known == knownCountBySkill_.end() ? 0 : known->second);
    const auto q = qualifyingBySkill_.find(tradeskillId);
    const auto u = unknownBySkill_.find(tradeskillId);
    p.catalogQualifying = q == qualifyingBySkill_.end() ? 0 : q->second;
    p.catalogUnknown = u == unknownBySkill_.end() ? 0 : u->second;
    return p;
}

int RecipeEngine::ArtisanPrizePoints(const AppConfig& cfg) const {
    if (!catalog_) {
        return 0;
    }
    int total = 0;
    for (const auto& skill : catalog_->tradeskills) {
        const SkillProgress p = Progress(skill.id);
        if (IsSkillAvailable(skill, cfg) || p.knownCount > 0) {
            total += p.postCapPoints;
        }
    }
    return total;
}

std::vector<KnownRow> RecipeEngine::KnownRecipes(int tradeskillId) const {
    const auto it = knownRowsBySkill_.find(tradeskillId);
    return it == knownRowsBySkill_.end() ? std::vector<KnownRow>{} : it->second;
}

bool RecipeEngine::UsesOwnedDrop(const Recipe& recipe, const AppConfig& cfg, int depth) const {
    if (!catalog_ || depth > kMaxSubCombineDepth) {
        return false;
    }
    auto hasOwnedOrConverted = [&](int itemId) {
        if (Available(itemId, cfg) > 0) {
            return true;
        }
        const auto conv = catalog_->conversionsByTarget.find(itemId);
        if (conv == catalog_->conversionsByTarget.end()) {
            return false;
        }
        return std::any_of(conv->second.begin(), conv->second.end(), [&](const ItemConversion& c) {
            return Available(c.sourceItemId, cfg) >= c.sourceQuantity;
        });
    };
    for (const auto& comp : recipe.components) {
        if (comp.isReturned) {
            continue;
        }
        const Item* item = catalog_->FindItem(comp.itemId);
        const bool merchantItem =
            (item && item->isVendorSold) || catalog_->offersByItem.find(comp.itemId) != catalog_->offersByItem.end();
        if (merchantItem) {
            continue;
        }
        if (hasOwnedOrConverted(comp.itemId)) {
            return true;
        }
        if (cfg.subCombineMode == SubCombineMode::Recursive) {
            if (const Recipe* sub = BestSubRecipe(comp.itemId, comp.subRecipeId, cfg)) {
                if (UsesOwnedDrop(*sub, cfg, depth + 1)) {
                    return true;
                }
            }
        }
    }
    return false;
}

bool RecipeEngine::IsRecipeAllowed(const Recipe& recipe, const AppConfig& cfg) const {
    if (recipe.id < 0) {
        // Casters cast the enchant themselves; everyone else makes the bar and hands it to an Enchanter.
        return recipe.enchanterHandOff ? !cfg.canCastEnchant : cfg.canCastEnchant;
    }
    if (recipe.reqClass == "SHM" && !cfg.isShaman) {
        return false;
    }
    if (recipe.reqClass == "ROG" && !cfg.isRogue) {
        return false;
    }
    if (!RaceAllows(recipe.reqRace, cfg)) {
        return false;
    }
    if (catalog_) {
        if (const Tradeskill* skill = catalog_->FindTradeskill(recipe.tradeskillId)) {
            if (!IsSkillAvailable(*skill, cfg)) {
                return false;
            }
        }
    }
    return true;
}

bool RecipeEngine::PassesFilters(const Recipe& recipe, const AppConfig& cfg) const {
    if (cfg.appMode == AppMode::Prize && !Qualifies(recipe)) {
        return false;
    }
    if (recipe.reqClass == "SHM" && !cfg.isShaman) {
        return false;
    }
    if (recipe.reqClass == "ROG" && !cfg.isRogue) {
        return false;
    }
    if (!RaceAllows(recipe.reqRace, cfg)) {
        return false;
    }
    if (cfg.skipBugged && recipe.isBugged) {
        return false;
    }
    if (cfg.skipUserSkipped && (recipe.isSkipped || cfg.userSkippedRecipes.count(recipe.id))) {
        return false;
    }
    if (recipe.trivial >= 0 && (recipe.trivial < cfg.minTrivial || recipe.trivial > cfg.maxTrivial)) {
        return false;
    }
    if (!cfg.expansionFilter.empty() && recipe.expansion != cfg.expansionFilter) {
        return false;
    }
    if (cfg.sourceFilter == RecipeSourceFilter::RecipeBook && recipe.recipeBook.empty()) {
        return false;
    }
    if (cfg.sourceFilter == RecipeSourceFilter::FreebieNpc && recipe.freebieNpc.empty()) {
        return false;
    }
    if (cfg.usesMyDrops && !UsesOwnedDrop(recipe, cfg)) {
        return false;
    }
    if (!cfg.searchText.empty()) {
        if (cfg.searchText != searchCacheText_) {
            searchCacheText_ = cfg.searchText;
            searchCache_ = ParseSearchQuery(cfg.searchText);
        }
        // A container recipe also matches the group/raid drops that go in what it makes,
        // and the finished Group/Raid item that container becomes.
        const std::vector<int>* drops = nullptr;
        const std::vector<ContainerResult>* results = nullptr;
        if (catalog_ && recipe.outputItemId > 0) {
            if (const auto it = catalog_->dropsForContainer.find(recipe.outputItemId);
                it != catalog_->dropsForContainer.end()) {
                drops = &it->second;
            }
            if (const auto it = catalog_->resultsForContainer.find(recipe.outputItemId);
                it != catalog_->resultsForContainer.end()) {
                results = &it->second;
            }
        }
        const bool match = searchCache_.Matches([&](const SearchQuery::Term& term) {
            if (term.id != 0) {
                return recipe.id == term.id || recipe.outputItemId == term.id ||
                       std::any_of(recipe.components.begin(), recipe.components.end(),
                                   [&](const RecipeComponent& c) { return c.itemId == term.id; }) ||
                       (drops && std::find(drops->begin(), drops->end(), term.id) != drops->end()) ||
                       (results && std::any_of(results->begin(), results->end(),
                                               [&](const ContainerResult& r) { return r.resultItemId == term.id; }));
            }
            return ContainsCaseInsensitive(recipe.name, term.text) ||
                   std::any_of(recipe.components.begin(), recipe.components.end(),
                               [&](const RecipeComponent& c) { return ContainsCaseInsensitive(c.itemName, term.text); }) ||
                   (drops && std::any_of(drops->begin(), drops->end(), [&](int dropId) {
                        return ContainsCaseInsensitive(catalog_->ItemName(dropId), term.text);
                    })) ||
                   (results && std::any_of(results->begin(), results->end(), [&](const ContainerResult& r) {
                        return ContainsCaseInsensitive(r.resultName, term.text);
                    }));
        });
        if (!match) {
            return false;
        }
    }
    return true;
}

ItemHoldings RecipeEngine::Holdings(int itemId) const {
    if (!character_) {
        return {};
    }
    const auto it = character_->holdingsById.find(itemId);
    return it == character_->holdingsById.end() ? ItemHoldings{} : it->second;
}

bool RecipeEngine::IsNoTrade(int itemId) const {
    const Item* item = catalog_ ? catalog_->FindItem(itemId) : nullptr;
    return item && item->noTrade;
}

// Holdings without the copies another character would have to hand over when the item is No Trade.
ItemHoldings RecipeEngine::UsableHoldings(int itemId) const {
    ItemHoldings h = Holdings(itemId);
    if ((h.alt > 0 || h.guildBank > 0) && IsNoTrade(itemId)) {
        h.alt = 0;
        h.guildBank = 0;
    }
    return h;
}

int RecipeEngine::Available(int itemId, const AppConfig& cfg) const {
    const ItemHoldings h = UsableHoldings(itemId);
    int total = h.inventory;
    total += cfg.includeKeyring ? h.keyring : 0;
    total += cfg.includeBank ? h.bank : 0;
    total += cfg.includeSharedBank ? h.sharedBank : 0;
    total += cfg.includeHoard ? h.hoard : 0;
    total += cfg.includeDepot ? h.depot : 0;
    total += cfg.includeRealEstate ? h.realEstate : 0;
    total += cfg.includeAlts ? h.alt : 0;
    total += cfg.includeGuildBank ? h.guildBank : 0;
    return total;
}

const VendorOffer* RecipeEngine::BestOffer(int itemId, const AppConfig& cfg) const {
    if (!catalog_) {
        return nullptr;
    }
    const auto it = catalog_->offersByItem.find(itemId);
    if (it == catalog_->offersByItem.end()) {
        return nullptr;
    }
    const VendorOffer* best = nullptr;
    auto rank = [&](const VendorOffer& o) {
        const auto v = catalog_->vendors.find(o.vendorId);
        const bool pok = v != catalog_->vendors.end() && v->second.zoneShortName == kPokZone;
        const bool faction = v != catalog_->vendors.end() && !v->second.FactionRequirement().empty();
        // Prefer unlimited stock first, then vendors with no faction requirement, then PoK,
        // then known prices (including Free, cheapest first).
        return std::make_tuple(o.isLimited ? 1 : 0, faction ? 1 : 0, pok ? 0 : 1, (o.isFree || o.priceCp > 0) ? 0 : 1,
                               o.priceCp);
    };
    for (const auto& offer : it->second) {
        if (cfg.pokOnly) {
            const auto v = catalog_->vendors.find(offer.vendorId);
            if (v == catalog_->vendors.end() || v->second.zoneShortName != kPokZone) {
                continue;
            }
        }
        if (!best || rank(offer) < rank(*best)) {
            best = &offer;
        }
    }
    return best;
}

long long RecipeEngine::PoolAvailable(int itemId, const AppConfig& cfg, const Ledger& ledger) const {
    const ItemHoldings h = UsableHoldings(itemId);
    ItemHoldings u;
    const auto it = ledger.used.find(itemId);
    if (it != ledger.used.end()) {
        u = it->second;
    }
    long long total = h.inventory - u.inventory;
    total += cfg.includeKeyring ? h.keyring - u.keyring : 0;
    total += cfg.includeBank ? h.bank - u.bank : 0;
    total += cfg.includeSharedBank ? h.sharedBank - u.sharedBank : 0;
    total += cfg.includeHoard ? h.hoard - u.hoard : 0;
    total += cfg.includeDepot ? h.depot - u.depot : 0;
    total += cfg.includeRealEstate ? h.realEstate - u.realEstate : 0;
    total += cfg.includeAlts ? h.alt - u.alt : 0;
    total += cfg.includeGuildBank ? h.guildBank - u.guildBank : 0;
    return std::max<long long>(0, total);
}

long long RecipeEngine::TakeFromPools(int itemId, long long quantity, const AppConfig& cfg, Ledger& ledger) const {
    if (quantity <= 0 || PoolAvailable(itemId, cfg, ledger) <= 0) {
        return 0;
    }
    const ItemHoldings h = UsableHoldings(itemId);
    if (ledger.journal) {
        const auto existing = ledger.used.find(itemId);
        ledger.journal->usedUndo.emplace_back(
            itemId, existing == ledger.used.end() ? std::nullopt : std::optional<ItemHoldings>(existing->second));
    }
    ItemHoldings& u = ledger.used[itemId];
    ItemHoldings dummyPulled;
    ItemHoldings& p = ledger.journal ? dummyPulled : ledger.pulled[itemId];
    long long taken = 0;
    // Use what is on the character first, then the bank, then the depot.
    auto take = [&](int have, int& used, int& pulled) {
        const long long room = std::max(0, have - used);
        const long long amount = std::min(room, quantity - taken);
        used += static_cast<int>(amount);
        pulled += static_cast<int>(amount);
        taken += amount;
    };
    take(h.inventory, u.inventory, p.inventory);
    if (cfg.includeKeyring) {
        take(h.keyring, u.keyring, p.keyring);
    }
    if (cfg.includeBank) {
        take(h.bank, u.bank, p.bank);
    }
    if (cfg.includeSharedBank) {
        take(h.sharedBank, u.sharedBank, p.sharedBank);
    }
    if (cfg.includeHoard) {
        take(h.hoard, u.hoard, p.hoard);
    }
    if (cfg.includeDepot) {
        take(h.depot, u.depot, p.depot);
    }
    if (cfg.includeRealEstate) {
        take(h.realEstate, u.realEstate, p.realEstate);
    }
    // Other characters' stock is only a backup, and the guild bank belongs to the guild.
    if (cfg.includeAlts) {
        take(h.alt, u.alt, p.alt);
    }
    if (cfg.includeGuildBank) {
        take(h.guildBank, u.guildBank, p.guildBank);
    }
    return taken;
}

struct RecipeEngine::SubRecipeScore {
    long long missingUnits = 0;
    std::int64_t buyCostCp = 0;
};

RecipeEngine::SubRecipeScore RecipeEngine::EstimateSubRecipeCost(const Recipe& recipe, const AppConfig& cfg,
                                                                 std::unordered_set<int>& activeOutputs,
                                                                 int depth) const {
    SubRecipeScore score;
    if (!catalog_) {
        return score;
    }
    const bool inserted = recipe.outputItemId > 0 && activeOutputs.insert(recipe.outputItemId).second;
    for (const auto& comp : recipe.components) {
        const long long need = comp.isReturned ? 1 : comp.quantity;
        long long remaining = std::max<long long>(0, need - Available(comp.itemId, cfg));
        if (remaining > 0) {
            const auto conv = catalog_->conversionsByTarget.find(comp.itemId);
            if (conv != catalog_->conversionsByTarget.end()) {
                for (const auto& c : conv->second) {
                    if (remaining <= 0) {
                        break;
                    }
                    const long long batches =
                        std::min<long long>(Available(c.sourceItemId, cfg) / c.sourceQuantity,
                                            CeilDiv(remaining, c.targetQuantity));
                    remaining -= batches * c.targetQuantity;
                }
            }
        }
        if (remaining <= 0) {
            continue;
        }
        if (const VendorOffer* offer = BestOffer(comp.itemId, cfg)) {
            score.buyCostCp += offer->priceCp * remaining;
            continue;
        }
        if (cfg.subCombineMode == SubCombineMode::Recursive && depth < kMaxSubCombineDepth &&
            !activeOutputs.count(comp.itemId)) {
            if (const Recipe* sub = BestSubRecipe(comp.itemId, comp.subRecipeId, cfg, &activeOutputs, depth + 1)) {
                const long long subCombines = CeilDiv(remaining, std::max(1, sub->outputQuantity));
                const SubRecipeScore subScore = EstimateSubRecipeCost(*sub, cfg, activeOutputs, depth + 1);
                score.missingUnits += subScore.missingUnits * subCombines;
                score.buyCostCp += subScore.buyCostCp * subCombines;
                continue;
            }
        }
        score.missingUnits += remaining;
    }
    if (inserted) {
        activeOutputs.erase(recipe.outputItemId);
    }
    return score;
}

// The enchantment step that makes `itemId` for this player: the cast itself for an Enchanter, otherwise (for the
// Refined/Honed bars) a hand-off where the player makes the bar and gives it to an Enchanter.
const Recipe* RecipeEngine::EnchantmentFor(int itemId, const AppConfig& cfg) const {
    if (!catalog_) {
        return nullptr;
    }
    const auto& byOutput = cfg.canCastEnchant ? catalog_->enchantmentByOutput : catalog_->enchantmentHandOffByOutput;
    const auto ench = byOutput.find(itemId);
    if (ench == byOutput.end()) {
        return nullptr;
    }
    const auto it = catalog_->enchantments.find(ench->second);
    return it == catalog_->enchantments.end() ? nullptr : &it->second;
}

std::vector<const Recipe*> RecipeEngine::AlternateSubRecipes(int itemId, const AppConfig& cfg) const {
    std::vector<const Recipe*> out;
    if (!catalog_ || itemId <= 0) {
        return out;
    }
    auto isSelfConsuming = [&](const Recipe& r) {
        return std::any_of(r.components.begin(), r.components.end(),
                           [&](const RecipeComponent& c) { return !c.isReturned && c.itemId == itemId; });
    };
    const auto list = catalog_->recipesByOutput.find(itemId);
    if (list != catalog_->recipesByOutput.end()) {
        std::unordered_set<int> seen;
        for (int id : list->second) {
            if (!seen.insert(id).second) {
                continue;
            }
            const Recipe& r = catalog_->recipes.at(id);
            if (!r.HasComponentData() || r.isBugged || !IsRecipeAllowed(r, cfg) || isSelfConsuming(r)) {
                continue;
            }
            out.push_back(&r);
        }
    }
    if (const Recipe* ench = EnchantmentFor(itemId, cfg);
        ench && ench->HasComponentData() && !ench->isBugged && !isSelfConsuming(*ench)) {
        out.push_back(ench);
    }
    std::sort(out.begin(), out.end(), [](const Recipe* a, const Recipe* b) {
        const bool aSpell = a->id < 0;
        const bool bSpell = b->id < 0;
        const int ta = a->trivial < 0 ? 100000 : a->trivial;
        const int tb = b->trivial < 0 ? 100000 : b->trivial;
        return std::tie(aSpell, a->tradeskillId, ta, a->name, a->id) <
               std::tie(bSpell, b->tradeskillId, tb, b->name, b->id);
    });
    return out;
}

const Recipe* RecipeEngine::ChooseSubRecipe(int itemId, const AppConfig& cfg, int preferredRecipeId) const {
    return BestSubRecipe(itemId, preferredRecipeId, cfg, nullptr, 0);
}

// Historical behavior: BestSubRecipe previously returned `preferredRecipeId`
// (`comp.subRecipeId` from the catalog) whenever present, and otherwise scanned
// `recipesByOutput[itemId]` picking the lowest raw `trivial` (ignoring missing
// farmed items, vendor cost, restricted skills, and recharge/cycle loops).
//
// Current behavior:
//   1. Honor a user-pinned recipe in `cfg.preferredSubRecipes[itemId]` when valid.
//   2. Gather all valid non-bugged, non-cyclic candidates (including caster
//      enchantments when `cfg.canCastEnchant` is enabled).
//   3. Score multiple candidates per unit of output, preferring fewest missing
//      items, then lowest vendor cost, then `preferredRecipeId`, then tradeskill
//      combines over spells, then lowest known trivial.
const Recipe* RecipeEngine::BestSubRecipe(int itemId, int preferredRecipeId, const AppConfig& cfg,
                                          const std::unordered_set<int>* activeOutputs, int scoreDepth) const {
    if (!catalog_ || itemId <= 0) {
        return nullptr;
    }
    auto consumesActiveOrSelf = [&](const Recipe& r) {
        return std::any_of(r.components.begin(), r.components.end(), [&](const RecipeComponent& c) {
            if (c.isReturned) {
                return false;
            }
            return c.itemId == itemId || (activeOutputs && activeOutputs->count(c.itemId) > 0);
        });
    };

    if (const auto pinned = cfg.preferredSubRecipes.find(itemId); pinned != cfg.preferredSubRecipes.end()) {
        if (const Recipe* r = catalog_->FindRecipe(pinned->second)) {
            if (r->HasComponentData() && !r->isBugged && r->outputItemId == itemId && IsRecipeAllowed(*r, cfg) &&
                !consumesActiveOrSelf(*r)) {
                return r;
            }
        }
    }

    std::vector<const Recipe*> candidates;
    if (const auto list = catalog_->recipesByOutput.find(itemId); list != catalog_->recipesByOutput.end()) {
        for (int id : list->second) {
            const Recipe& r = catalog_->recipes.at(id);
            if (!r.HasComponentData() || r.isBugged || !IsRecipeAllowed(r, cfg) || consumesActiveOrSelf(r)) {
                continue;
            }
            candidates.push_back(&r);
        }
    }
    if (const Recipe* ench = EnchantmentFor(itemId, cfg);
        ench && ench->HasComponentData() && !ench->isBugged && !consumesActiveOrSelf(*ench)) {
        candidates.push_back(ench);
    }
    if (candidates.empty()) {
        return nullptr;
    }
    if (candidates.size() == 1) {
        return candidates.front();
    }

    std::unordered_set<int> seen = activeOutputs ? *activeOutputs : std::unordered_set<int>{};
    const Recipe* best = nullptr;
    SubRecipeScore bestScore;
    for (const Recipe* cand : candidates) {
        const SubRecipeScore candScore = EstimateSubRecipeCost(*cand, cfg, seen, scoreDepth);
        if (!best) {
            best = cand;
            bestScore = candScore;
            continue;
        }
        const long long candOut = std::max(1, cand->outputQuantity);
        const long long bestOut = std::max(1, best->outputQuantity);
        const auto better = [&]() {
            if (candScore.missingUnits * bestOut != bestScore.missingUnits * candOut) {
                return candScore.missingUnits * bestOut < bestScore.missingUnits * candOut;
            }
            if (candScore.buyCostCp * bestOut != bestScore.buyCostCp * candOut) {
                return candScore.buyCostCp * bestOut < bestScore.buyCostCp * candOut;
            }
            const bool candPreferred = preferredRecipeId != 0 && cand->id == preferredRecipeId;
            const bool bestPreferred = preferredRecipeId != 0 && best->id == preferredRecipeId;
            if (candPreferred != bestPreferred) {
                return candPreferred;
            }
            const bool candSpell = cand->id < 0;
            const bool bestSpell = best->id < 0;
            if (candSpell != bestSpell) {
                return !candSpell;
            }
            const int candTriv = cand->trivial < 0 ? 100000 : cand->trivial;
            const int bestTriv = best->trivial < 0 ? 100000 : best->trivial;
            if (candTriv != bestTriv) {
                return candTriv < bestTriv;
            }
            return std::abs(cand->id) < std::abs(best->id);
        };
        if (better()) {
            best = cand;
            bestScore = candScore;
        }
    }
    return best;
}

void RecipeEngine::AddPart(StepPart& total, const StepPart& part) {
    total.fromStock += part.fromStock;
    total.toBuy += part.toBuy;
    total.toCraft += part.toCraft;
    total.fromLeftover += part.fromLeftover;
    total.missing += part.missing;
    total.craftRecipeId = part.craftRecipeId > 0 ? part.craftRecipeId : total.craftRecipeId;
    total.toolCovered = total.toolCovered || part.toolCovered;
    total.depthLimited = total.depthLimited || part.depthLimited;
}

StepPart RecipeEngine::Require(int itemId, long long quantity, int subRecipeHint, int depth, const AppConfig& cfg,
                               Ledger& ledger) const {
    StepPart result;
    long long remaining = quantity;
    if (const auto spare = ledger.spare.find(itemId); spare != ledger.spare.end() && spare->second > 0) {
        if (ledger.journal) {
            ledger.journal->spareUndo.emplace_back(itemId, spare->second);
        }
        result.fromLeftover = std::min(spare->second, remaining);
        spare->second -= result.fromLeftover;
        remaining -= result.fromLeftover;
    }
    result.fromStock = TakeFromPools(itemId, remaining, cfg, ledger);
    remaining -= result.fromStock;
    if (remaining <= 0) {
        return result;
    }

    // Interchangeable items, e.g. a 3 lb. crab instead of three 1 lb. crabs.
    const auto conv = catalog_->conversionsByTarget.find(itemId);
    if (conv != catalog_->conversionsByTarget.end()) {
        for (const auto& c : conv->second) {
            if (remaining <= 0) {
                break;
            }
            const long long batchesAvailable = PoolAvailable(c.sourceItemId, cfg, ledger) / c.sourceQuantity;
            const long long batches = std::min(batchesAvailable, CeilDiv(remaining, c.targetQuantity));
            if (batches > 0) {
                TakeFromPools(c.sourceItemId, batches * c.sourceQuantity, cfg, ledger);
                result.fromStock += std::min(remaining, batches * c.targetQuantity);
                remaining -= batches * c.targetQuantity;
            }
        }
        if (remaining <= 0) {
            return result;
        }
    }

    if (BestOffer(itemId, cfg)) {
        if (ledger.journal) {
            ledger.journal->hadBuy = true;
        } else {
            ledger.buy[itemId] += remaining;
        }
        result.toBuy = remaining;
        return result;
    }

    if (cfg.subCombineMode == SubCombineMode::Recursive && depth < kMaxSubCombineDepth &&
        !ledger.activeOutputs.count(itemId)) {
        if (const Recipe* sub = BestSubRecipe(itemId, subRecipeHint, cfg, &ledger.activeOutputs, depth)) {
            const bool inserted = ledger.activeOutputs.insert(itemId).second;
            const long long combines = CeilDiv(remaining, sub->outputQuantity);
            if (!ledger.journal) {
                ledger.subCombines[sub->id] += combines;
            }
            result.toCraft = remaining;
            result.craftRecipeId = sub->id;
            const long long extra = combines * std::max(1, sub->outputQuantity) - remaining;
            if (extra > 0) {
                if (ledger.journal) {
                    const auto prev = ledger.spare.find(itemId);
                    ledger.journal->spareUndo.emplace_back(itemId, prev == ledger.spare.end() ? 0 : prev->second);
                }
                ledger.spare[itemId] += extra;
            }
            if (ledger.trace) {
                CraftStep& step = (*ledger.trace)[sub->id];
                step.recipe = sub;
                step.combines = Clamp(step.combines + combines);
                step.depth = std::max(step.depth, depth + 1);
                if (step.parts.empty()) {
                    for (const auto& comp : sub->components) {
                        step.parts.push_back({&comp});
                    }
                }
            }
            for (size_t i = 0; i < sub->components.size(); ++i) {
                const StepPart part = RequireComponent(sub->components[i], combines, depth + 1, cfg, ledger);
                if (ledger.trace) {
                    // std::map nodes stay put while deeper steps are added.
                    AddPart((*ledger.trace)[sub->id].parts[i], part);
                }
            }
            if (inserted) {
                ledger.activeOutputs.erase(itemId);
            }
            return result;
        }
    }
    if (cfg.subCombineMode == SubCombineMode::Recursive && depth >= kMaxSubCombineDepth &&
        !ledger.activeOutputs.count(itemId)) {
        result.depthLimited = BestSubRecipe(itemId, subRecipeHint, cfg, &ledger.activeOutputs, depth) != nullptr;
    }
    if (ledger.journal) {
        ledger.journal->hadMissing = true;
    } else {
        ledger.missing[itemId] += remaining;
    }
    result.missing = remaining;
    return result;
}

StepPart RecipeEngine::RequireComponent(const RecipeComponent& comp, long long combines, int depth,
                                        const AppConfig& cfg, Ledger& ledger) const {
    if (comp.isReturned) {
        if (ledger.toolsCovered.insert(comp.itemId).second) {
            if (ledger.journal) {
                ledger.journal->toolsAdded.push_back(comp.itemId);
            }
            return Require(comp.itemId, 1, comp.subRecipeId, depth, cfg, ledger);
        }
        StepPart covered;
        covered.toolCovered = true;
        return covered;
    }
    return Require(comp.itemId, static_cast<long long>(comp.quantity) * combines, comp.subRecipeId, depth, cfg,
                   ledger);
}

void RecipeEngine::PlanRecipe(const Recipe& recipe, int combines, const AppConfig& cfg, Ledger& ledger) const {
    if (!ledger.journal) {
        ledger.recipeIds.push_back(recipe.id);
    }
    if (LearnFromBook(recipe, cfg)) {
        ledger.books[recipe.recipeBook].push_back(recipe.id);
        return;
    }
    if (!recipe.HasComponentData()) {
        ledger.noData.push_back(recipe.id);
        return;
    }
    // Learning a recipe takes one successful combine; Crafting mode asks for more.
    CraftStep* step = nullptr;
    if (ledger.trace) {
        step = &(*ledger.trace)[recipe.id];
        step->recipe = &recipe;
        step->combines = combines;
        step->depth = 0;
        for (const auto& comp : recipe.components) {
            step->parts.push_back({&comp});
        }
    }
    const bool insertedTop = recipe.outputItemId > 0 && ledger.activeOutputs.insert(recipe.outputItemId).second;
    for (size_t i = 0; i < recipe.components.size(); ++i) {
        const StepPart part = RequireComponent(recipe.components[i], combines, 0, cfg, ledger);
        if (step) {
            AddPart(step->parts[i], part);
        }
    }
    if (insertedTop) {
        ledger.activeOutputs.erase(recipe.outputItemId);
    }
}

RecipeRow RecipeEngine::Evaluate(const Recipe& recipe, const AppConfig& cfg) const {
    RecipeRow row;
    row.recipe = &recipe;
    if (LearnFromBook(recipe, cfg)) {
        row.status = Craftability::ScribeBook;
        return row;
    }
    if (!catalog_ || !recipe.HasComponentData()) {
        row.status = Craftability::NoData;
        row.allPurchasesInPok = false;
        return row;
    }
    Ledger ledger;
    PlanRecipe(recipe, 1, cfg, ledger);
    for (const auto& [itemId, count] : ledger.buy) {
        const VendorOffer* offer = BestOffer(itemId, cfg);
        if (!offer) {
            continue;
        }
        row.missingCostCp += offer->priceCp * count;
        ++row.itemsToBuy;
        const auto v = catalog_->vendors.find(offer->vendorId);
        if (v == catalog_->vendors.end() || v->second.zoneShortName != kPokZone) {
            row.allPurchasesInPok = false;
        }
    }
    row.itemsToFarm = static_cast<int>(ledger.missing.size());
    if (!ledger.missing.empty()) {
        row.status = Craftability::NeedsFarm;
        row.allPurchasesInPok = false;
    } else if (!ledger.buy.empty()) {
        row.status = Craftability::BuyMissing;
    } else {
        row.status = Craftability::CanCraft;
    }
    row.usesOwnedNonVendorItem = UsesOwnedDrop(recipe, cfg);
    return row;
}

std::vector<RecipeRow> RecipeEngine::UnknownRecipes(int tradeskillId, const AppConfig& cfg) const {
    std::vector<RecipeRow> rows;
    const auto list = recipesBySkill_.find(tradeskillId);
    if (list == recipesBySkill_.end()) {
        return rows;
    }
    for (const Recipe* recipe : list->second) {
        if (known_.count(recipe->id) || !PassesFilters(*recipe, cfg)) {
            continue;
        }
        RecipeRow row = Evaluate(*recipe, cfg);
        if (cfg.haveMaterialsOnly && row.status != Craftability::CanCraft) {
            continue;
        }
        if (cfg.pokOnly && (row.status == Craftability::NeedsFarm || row.status == Craftability::NoData ||
                            !row.allPurchasesInPok)) {
            continue;
        }
        rows.push_back(row);
    }
    return rows;
}

std::vector<RecipeRow> RecipeEngine::AllRecipes(int tradeskillId, const AppConfig& cfg) const {
    std::vector<RecipeRow> rows;
    const auto list = recipesBySkill_.find(tradeskillId);
    if (list == recipesBySkill_.end()) {
        return rows;
    }
    for (const Recipe* recipe : list->second) {
        if (!PassesFilters(*recipe, cfg)) {
            continue;
        }
        RecipeRow row = Evaluate(*recipe, cfg);
        if (cfg.haveMaterialsOnly && row.status != Craftability::CanCraft) {
            continue;
        }
        if (cfg.pokOnly && (row.status == Craftability::NeedsFarm || row.status == Craftability::NoData ||
                            !row.allPurchasesInPok)) {
            continue;
        }
        rows.push_back(row);
    }
    return rows;
}

int RecipeEngine::ExpansionRank(const std::string& name) {
    constexpr int count = static_cast<int>(std::size(kExpansionOrder));
    for (int i = 0; i < count; ++i) {
        if (name == kExpansionOrder[i]) {
            return i;
        }
    }
    return name.empty() || name == kExpansionNotSet ? -1 : count;
}

std::vector<std::string> RecipeEngine::Expansions() const {
    std::set<std::string> names;
    if (catalog_) {
        for (const auto& [id, recipe] : catalog_->recipes) {
            if (!recipe.expansion.empty()) {
                names.insert(recipe.expansion);
            }
        }
    }
    std::vector<std::string> ordered(names.begin(), names.end());
    // Newest first; names missing from the release list go next, alphabetically; "Not set" is last.
    std::stable_sort(ordered.begin(), ordered.end(), [](const std::string& a, const std::string& b) {
        if ((a == kExpansionNotSet) != (b == kExpansionNotSet)) {
            return b == kExpansionNotSet;
        }
        const int ra = ExpansionRank(a);
        const int rb = ExpansionRank(b);
        const int count = static_cast<int>(std::size(kExpansionOrder));
        if ((ra == count) != (rb == count)) {
            return rb == count;
        }
        return ra > rb;
    });
    return ordered;
}

std::vector<SourceReminder> RecipeEngine::Reminders(int tradeskillId, const AppConfig& cfg) const {
    std::map<std::pair<bool, std::string>, int> counts;
    const auto list = recipesBySkill_.find(tradeskillId);
    if (list != recipesBySkill_.end()) {
        for (const Recipe* r : list->second) {
            if (known_.count(r->id) || !Qualifies(*r)) {
                continue;
            }
            if ((r->reqClass == "SHM" && !cfg.isShaman) || (r->reqClass == "ROG" && !cfg.isRogue) ||
                !RaceAllows(r->reqRace, cfg)) {
                continue;
            }
            if (!r->recipeBook.empty()) {
                ++counts[{true, r->recipeBook}];
            }
            if (!r->freebieNpc.empty()) {
                ++counts[{false, r->freebieNpc}];
            }
        }
    }
    std::vector<SourceReminder> out;
    for (const auto& [key, count] : counts) {
        out.push_back({key.second, key.first, count});
    }
    std::sort(out.begin(), out.end(), [](const SourceReminder& a, const SourceReminder& b) {
        if (a.isBook != b.isBook) {
            return a.isBook;
        }
        return a.unknownRecipes > b.unknownRecipes;
    });
    return out;
}

std::vector<MissingBook> RecipeEngine::MissingBooks(const AppConfig& cfg) const {
    std::vector<MissingBook> out;
    if (!catalog_) {
        return out;
    }
    std::map<std::string, MissingBook> byKey;
    for (const auto& [id, r] : catalog_->recipes) {
        if (r.recipeBook.empty() || known_.count(id)) {
            continue;
        }
        const Tradeskill* skill = catalog_->FindTradeskill(r.tradeskillId);
        if (!skill || !IsSkillAvailable(*skill, cfg)) {
            continue;
        }
        if ((r.reqClass == "SHM" && !cfg.isShaman) || (r.reqClass == "ROG" && !cfg.isRogue) ||
            !RaceAllows(r.reqRace, cfg)) {
            continue;
        }
        MissingBook& entry = byKey[r.recipeBook];
        if (entry.book.key.empty()) {
            entry.book = ParseBookSource(r.recipeBook);
            entry.book.loc = BookVendorLoc(*catalog_, entry.book.vendor);
        }
        if (entry.itemId == 0 && r.scribeItemId > 0) {
            entry.itemId = r.scribeItemId;
        }
        entry.book.recipeIds.push_back(id);
        entry.prizeRecipes += Qualifies(r) ? 1 : 0;
        if (std::find(entry.tradeskillIds.begin(), entry.tradeskillIds.end(), r.tradeskillId) ==
            entry.tradeskillIds.end()) {
            entry.tradeskillIds.push_back(r.tradeskillId);
        }
    }

    auto fillBookItemDetails = [&](MissingBook& entry, const Item& item) {
        entry.itemId = item.id;
        const ItemHoldings h = Holdings(item.id);
        entry.owned = h.inventory + h.bank + h.sharedBank + h.hoard + h.depot + h.keyring;
        // Prefer the price at the vendor the catalog names for this book.
        const auto offers = catalog_->offersByItem.find(item.id);
        if (offers != catalog_->offersByItem.end()) {
            for (const VendorOffer& offer : offers->second) {
                const auto v = catalog_->vendors.find(offer.vendorId);
                if (v != catalog_->vendors.end() && v->second.name == entry.book.vendor) {
                    entry.priceCp = offer.priceCp;
                    entry.isFree = offer.isFree;
                }
            }
        }
        if (entry.priceCp == 0 && !entry.isFree) {
            if (const VendorOffer* best = BestOffer(item.id, cfg)) {
                entry.priceCp = best->priceCp;
                entry.isFree = best->isFree;
            }
        }
        if (entry.priceCp == 0 && !entry.isFree) {
            entry.priceCp = item.baseCostCp;
        }
    };

    // Prefer the explicit scribe_item_id stored on the recipe; fall back to matching by title only
    // when a catalog row has no scribe_item_id yet.
    std::unordered_map<std::string, MissingBook*> byTitle;
    for (auto& [key, entry] : byKey) {
        if (entry.itemId > 0) {
            if (const Item* item = catalog_->FindItem(entry.itemId)) {
                fillBookItemDetails(entry, *item);
                continue;
            }
            entry.itemId = 0;
        }
        byTitle[NormalizeName(entry.book.title)] = &entry;
    }
    if (!byTitle.empty()) {
        for (const auto& [id, item] : catalog_->items) {
            const auto it = byTitle.find(NormalizeName(item.name));
            if (it == byTitle.end() || it->second->itemId != 0) {
                continue;
            }
            fillBookItemDetails(*it->second, item);
        }
    }

    for (auto& [key, entry] : byKey) {
        std::sort(entry.book.recipeIds.begin(), entry.book.recipeIds.end(), [&](int a, int b) {
            return catalog_->recipes.at(a).name < catalog_->recipes.at(b).name;
        });
        out.push_back(std::move(entry));
    }
    std::sort(out.begin(), out.end(), [](const MissingBook& a, const MissingBook& b) {
        return std::tie(a.book.zone, a.book.vendor, a.book.title) < std::tie(b.book.zone, b.book.vendor, b.book.title);
    });
    return out;
}

Plan RecipeEngine::BuildPlan(const std::vector<int>& recipeIds, const AppConfig& cfg,
                             const Quantities& itemsWanted) const {
    Ledger ledger;
    if (!catalog_) {
        return FinishPlan(ledger, cfg);
    }
    for (int id : recipeIds) {
        const auto it = catalog_->recipes.find(id);
        if (it == catalog_->recipes.end()) {
            continue;
        }
        if (!cfg.batchReservation) {
            // Without reservation every recipe sees the full inventory.
            ledger.used.clear();
            ledger.spare.clear();
        }
        PlanRecipe(it->second, CombinesFor(it->second, itemsWanted), cfg, ledger);
    }
    return FinishPlan(ledger, cfg);
}

Plan RecipeEngine::FinishPlan(const Ledger& ledger, const AppConfig& cfg) const {
    Plan plan;
    plan.recipeIds = ledger.recipeIds;
    plan.recipesWithoutData = ledger.noData;
    for (const auto& [source, ids] : ledger.books) {
        BookNeed book = ParseBookSource(source);
        book.loc = BookVendorLoc(*catalog_, book.vendor);
        book.recipeIds = ids;
        plan.books.push_back(std::move(book));
    }
    std::stable_sort(plan.books.begin(), plan.books.end(), [](const BookNeed& a, const BookNeed& b) {
        return a.recipeIds.size() > b.recipeIds.size();
    });
    if (!catalog_) {
        return plan;
    }

    for (const auto& [itemId, count] : ledger.buy) {
        const VendorOffer* offer = BestOffer(itemId, cfg);
        if (!offer) {
            continue;
        }
        ShoppingLine line;
        line.itemId = itemId;
        line.itemName = catalog_->ItemName(itemId);
        line.count = Clamp(count);
        line.priceEachCp = offer->priceCp;
        line.totalCp = offer->priceCp * count;
        line.isFree = offer->isFree;
        line.isLimited = offer->isLimited;
        line.vendorId = offer->vendorId;
        const auto v = catalog_->vendors.find(offer->vendorId);
        if (v != catalog_->vendors.end()) {
            line.vendorName = v->second.name;
            line.zoneShort = v->second.zoneShortName;
            line.zoneFull = v->second.zoneFullName.empty() ? v->second.zoneShortName : v->second.zoneFullName;
            line.loc = FormatLoc(v->second);
            line.vendorNotes = v->second.notes;
            line.faction = v->second.FactionRequirement();
        }
        plan.totalCostCp += line.totalCp;
        plan.shopping.push_back(std::move(line));
    }
    std::sort(plan.shopping.begin(), plan.shopping.end(), [](const ShoppingLine& a, const ShoppingLine& b) {
        const bool aPok = a.zoneShort == kPokZone;
        const bool bPok = b.zoneShort == kPokZone;
        return std::tie(bPok, a.zoneFull, a.vendorName, a.itemName) < std::tie(aPok, b.zoneFull, b.vendorName, b.itemName);
    });

    for (const auto& [itemId, p] : ledger.pulled) {
        const ItemHoldings h = Holdings(itemId);
        const std::string name = catalog_->ItemName(itemId);
        if (p.bank > 0) {
            plan.bank.push_back({itemId, name, std::min(p.bank, h.bank), InventoryBucket::Bank});
        }
        if (p.sharedBank > 0) {
            plan.bank.push_back({itemId, name, std::min(p.sharedBank, h.sharedBank), InventoryBucket::SharedBank});
        }
        if (p.hoard > 0) {
            plan.bank.push_back({itemId, name, std::min(p.hoard, h.hoard), InventoryBucket::Hoard});
        }
        if (p.depot > 0) {
            plan.depot.push_back({itemId, name, std::min(p.depot, h.depot), InventoryBucket::Depot});
        }
    }
    // Alt pulls: hand out the needed count stack by stack, in a fixed order.
    for (const auto& [itemId, p] : ledger.pulled) {
        if (p.alt <= 0 || !character_) {
            continue;
        }
        const auto stacks = character_->altStacksById.find(itemId);
        if (stacks == character_->altStacksById.end()) {
            continue;
        }
        const std::string name = catalog_->ItemName(itemId);
        int remaining = p.alt;
        for (const auto& stack : stacks->second) {
            if (remaining <= 0) {
                break;
            }
            const int amount = std::min(remaining, stack.count);
            plan.alts.push_back({itemId, name, amount, InventoryBucket::Alt, stack.character + " - " + stack.location});
            remaining -= amount;
        }
    }
    // Housing crates and guild bank: same stack-by-stack split, labeled with the plot or bank area.
    if (character_) {
        for (const InventoryBucket bucket : {InventoryBucket::RealEstate, InventoryBucket::GuildBank}) {
            std::map<int, int> remaining;
            for (const auto& [itemId, p] : ledger.pulled) {
                const int count = bucket == InventoryBucket::RealEstate ? p.realEstate : p.guildBank;
                if (count > 0) {
                    remaining[itemId] = count;
                }
            }
            for (const auto& entry : character_->storage) {
                const auto it = remaining.find(entry.itemId);
                if (entry.bucket != bucket || it == remaining.end() || it->second <= 0) {
                    continue;
                }
                const int amount = std::min(it->second, entry.count);
                plan.storage.push_back({entry.itemId, catalog_->ItemName(entry.itemId), amount, bucket, entry.location});
                it->second -= amount;
            }
        }
    }
    auto byName = [](const PullLine& a, const PullLine& b) { return a.itemName < b.itemName; };
    std::sort(plan.bank.begin(), plan.bank.end(), byName);
    std::stable_sort(plan.storage.begin(), plan.storage.end(), [](const PullLine& a, const PullLine& b) {
        return std::tie(a.bucket, a.where, a.itemName) < std::tie(b.bucket, b.where, b.itemName);
    });
    std::sort(plan.depot.begin(), plan.depot.end(), byName);
    std::stable_sort(plan.alts.begin(), plan.alts.end(), [](const PullLine& a, const PullLine& b) {
        return std::tie(a.where, a.itemName) < std::tie(b.where, b.itemName);
    });

    for (const auto& [itemId, count] : ledger.missing) {
        const ItemHoldings h = Holdings(itemId);
        MissingLine line;
        line.itemId = itemId;
        line.itemName = catalog_->ItemName(itemId);
        line.need = Clamp(count);
        line.inventory = h.inventory + h.keyring;
        line.bank = h.bank + h.sharedBank + h.hoard;
        line.depot = h.depot;
        if (const Item* item = catalog_->FindItem(itemId)) {
            line.zamItemId = item->zamItemId;
            line.action = item->farmAction;
            line.zone = item->farmZone;
            line.mob = item->farmMob;
            if (line.action.empty()) {
                if (item->isVendorSold) {
                    line.action = "Vendor (outside PoK)";
                } else if (item->isCraftable) {
                    line.action = "Craft";
                }
            }
        }
        if (line.action.empty()) {
            line.action = "Unknown source";
        }
        plan.missing.push_back(std::move(line));
    }
    std::sort(plan.missing.begin(), plan.missing.end(),
              [](const MissingLine& a, const MissingLine& b) { return a.itemName < b.itemName; });

    for (const auto& [recipeId, combines] : ledger.subCombines) {
        const Recipe* r = catalog_->FindRecipe(recipeId);
        if (!r) {
            continue;
        }
        const Tradeskill* skill = catalog_->FindTradeskill(r->tradeskillId);
        const std::string skillName = skill ? skill->name : (r->id < 0 ? "Enchant" : "");
        plan.subCombines.push_back({recipeId, r->name, skillName, Clamp(combines)});
    }
    return plan;
}

std::vector<int> RecipeEngine::SelectNextSkillPoint(int tradeskillId, const AppConfig& cfg) const {
    const SkillProgress progress = Progress(tradeskillId);
    if (progress.isMaxed || progress.recipesToNextPoint <= 0) {
        return {};
    }
    AppConfig relaxed = cfg;
    relaxed.haveMaterialsOnly = false;
    std::vector<RecipeRow> rows = UnknownRecipes(tradeskillId, relaxed);
    rows.erase(std::remove_if(rows.begin(), rows.end(),
                              [&](const RecipeRow& r) {
                                  return r.status == Craftability::NoData || cfg.queuedRecipes.count(r.recipe->id);
                              }),
               rows.end());
    std::stable_sort(rows.begin(), rows.end(), [](const RecipeRow& a, const RecipeRow& b) {
        const int ra = StatusRank(a.status);
        const int rb = StatusRank(b.status);
        if (ra != rb) {
            return ra < rb;
        }
        if (a.missingCostCp != b.missingCostCp) {
            return a.missingCostCp < b.missingCostCp;
        }
        return a.recipe->trivial < b.recipe->trivial;
    });
    std::vector<int> picked;
    for (const auto& row : rows) {
        if (static_cast<int>(picked.size()) >= progress.recipesToNextPoint) {
            break;
        }
        picked.push_back(row.recipe->id);
    }
    return picked;
}

std::vector<int> RecipeEngine::SelectCraftableSet(int tradeskillId, const AppConfig& cfg, bool allowVendorBuys) const {
    std::vector<int> picked;
    if (!catalog_) {
        return picked;
    }
    AppConfig scanCfg = cfg;
    scanCfg.appMode = AppMode::Prize;
    scanCfg.haveMaterialsOnly = false;

    std::vector<const Recipe*> candidates;
    auto collectSkill = [&](int skillId) {
        const Tradeskill* skill = catalog_->FindTradeskill(skillId);
        if (!skill || !IsSkillAvailable(*skill, scanCfg)) {
            return;
        }
        if (tradeskillId == 0 && Progress(skillId).isMaxed) {
            return;
        }
        const auto list = recipesBySkill_.find(skillId);
        if (list == recipesBySkill_.end()) {
            return;
        }
        for (const Recipe* r : list->second) {
            if (known_.count(r->id) || scanCfg.queuedRecipes.count(r->id) || !r->HasComponentData()) {
                continue;
            }
            if (LearnFromBook(*r, scanCfg) || !PassesFilters(*r, scanCfg)) {
                continue;
            }
            candidates.push_back(r);
        }
    };
    if (tradeskillId == 0) {
        for (const auto& skill : catalog_->tradeskills) {
            collectSkill(skill.id);
        }
    } else {
        collectSkill(tradeskillId);
    }

    // Easiest combines first; unknown trivials (-1) sort after known trivials.
    auto effectiveTrivial = [](const Recipe* r) { return r->trivial < 0 ? 100000 : r->trivial; };
    std::stable_sort(candidates.begin(), candidates.end(), [&](const Recipe* a, const Recipe* b) {
        const int ta = effectiveTrivial(a);
        const int tb = effectiveTrivial(b);
        if (ta != tb) {
            return ta < tb;
        }
        return a->name < b->name;
    });

    Ledger ledger;
    // Reserve stock already spoken for by the current queue so nothing is double-counted.
    for (int qid : scanCfg.queuedRecipes) {
        if (known_.count(qid)) {
            continue;
        }
        const auto it = catalog_->recipes.find(qid);
        if (it != catalog_->recipes.end() && it->second.HasComponentData() && !LearnFromBook(it->second, scanCfg)) {
            PlanRecipe(it->second, 1, scanCfg, ledger);
        }
    }

    TrialJournal journal;
    ledger.journal = &journal;
    auto undoTrial = [&]() {
        for (auto it = journal.spareUndo.rbegin(); it != journal.spareUndo.rend(); ++it) {
            if (it->second <= 0) {
                ledger.spare.erase(it->first);
            } else {
                ledger.spare[it->first] = it->second;
            }
        }
        for (auto it = journal.usedUndo.rbegin(); it != journal.usedUndo.rend(); ++it) {
            if (!it->second) {
                ledger.used.erase(it->first);
            } else {
                ledger.used[it->first] = *it->second;
            }
        }
        for (int toolId : journal.toolsAdded) {
            ledger.toolsCovered.erase(toolId);
        }
    };

    for (const Recipe* r : candidates) {
        journal.Reset();
        PlanRecipe(*r, 1, scanCfg, ledger);
        if (!journal.hadMissing && (allowVendorBuys || !journal.hadBuy)) {
            picked.push_back(r->id);
        } else {
            undoTrial();
        }
    }
    return picked;
}

MakeCountReadout RecipeEngine::CountInventoryRuns(int recipeId, const AppConfig& cfg, int maxRuns,
                                                  bool allowVendorBuys) const {
    MakeCountReadout out;
    if (!catalog_ || maxRuns <= 0) {
        return out;
    }
    const auto it = catalog_->recipes.find(recipeId);
    if (it == catalog_->recipes.end() || !it->second.HasComponentData()) {
        return out;
    }
    const Recipe& recipe = it->second;
    out.hasData = true;

    AppConfig runCfg = cfg;
    runCfg.craftBookRecipes = true;

    Ledger ledger;
    if (allowVendorBuys) {
        runCfg.subCombineMode = SubCombineMode::Recursive;
        if (cfg.batchReservation) {
            for (const auto& [qid, items] : cfg.craftQueue) {
                const auto q = catalog_->recipes.find(qid);
                if (qid != recipeId && q != catalog_->recipes.end() && q->second.HasComponentData()) {
                    PlanRecipe(q->second, CombinesFor(q->second, {{qid, items}}), runCfg, ledger);
                }
            }
            ledger.missing.clear();
            ledger.buy.clear();
        }
    }

    PlanRecipe(recipe, 1, runCfg, ledger);
    if (!ledger.missing.empty() || (!allowVendorBuys && !ledger.buy.empty())) {
        out.missingDropped = static_cast<int>(ledger.missing.size());
        out.missingVendor = static_cast<int>(ledger.buy.size());
        return out;
    }
    out.needsVendor = !ledger.buy.empty();

    int runs = 1;
    TrialJournal journal;
    ledger.journal = &journal;
    while (runs < maxRuns) {
        journal.Reset();
        PlanRecipe(recipe, 1, runCfg, ledger);
        if (journal.hadMissing || (!allowVendorBuys && journal.hadBuy)) {
            break;
        }
        out.needsVendor = out.needsVendor || journal.hadBuy;
        ++runs;
    }
    out.runsFromStock = runs;
    out.capped = runs >= maxRuns;
    return out;
}

std::vector<CraftGuide> RecipeEngine::BuildCraftGuides(const std::vector<int>& recipeIds, const AppConfig& cfg,
                                                       const Quantities& itemsWanted) const {
    std::vector<CraftGuide> guides;
    if (!catalog_) {
        return guides;
    }
    AppConfig guideCfg = cfg;
    guideCfg.subCombineMode = SubCombineMode::Recursive;
    Ledger ledger;
    std::map<int, CraftStep> trace;
    ledger.trace = &trace;
    for (int id : recipeIds) {
        const auto it = catalog_->recipes.find(id);
        if (it == catalog_->recipes.end()) {
            continue;
        }
        const Recipe& recipe = it->second;
        if (!cfg.batchReservation) {
            ledger.used.clear();
            ledger.spare.clear();
        }
        trace.clear();
        PlanRecipe(recipe, CombinesFor(recipe, itemsWanted), guideCfg, ledger);

        CraftGuide guide;
        guide.recipe = &recipe;
        if (LearnFromBook(recipe, guideCfg)) {
            guide.status = Craftability::ScribeBook;
            guides.push_back(std::move(guide));
            continue;
        }
        if (!recipe.HasComponentData()) {
            guide.status = Craftability::NoData;
            guides.push_back(std::move(guide));
            continue;
        }
        std::set<int> farmItems;
        bool buys = false;
        for (auto& [stepId, step] : trace) {
            for (auto& part : step.parts) {
                const RecipeComponent& comp = *part.component;
                part.need = comp.isReturned ? 1 : static_cast<long long>(comp.quantity) * step.combines;
                if (part.toBuy > 0) {
                    buys = true;
                    if (const VendorOffer* offer = BestOffer(comp.itemId, guideCfg)) {
                        guide.buyCostCp += offer->priceCp * part.toBuy;
                    }
                }
                if (part.missing > 0) {
                    farmItems.insert(comp.itemId);
                }
            }
            guide.steps.push_back(std::move(step));
        }
        // Deeper sub-combines feed shallower ones, so they are made first.
        std::stable_sort(guide.steps.begin(), guide.steps.end(), [](const CraftStep& a, const CraftStep& b) {
            if (a.depth != b.depth) {
                return a.depth > b.depth;
            }
            return a.recipe->name < b.recipe->name;
        });
        // Tools were planned in walk order (final recipe first); credit each to the first step shown.
        std::map<int, StepPart*> firstTool;
        for (auto& step : guide.steps) {
            for (auto& part : step.parts) {
                if (!part.component->isReturned) {
                    continue;
                }
                const auto [first, inserted] = firstTool.emplace(part.component->itemId, &part);
                if (!inserted && first->second->toolCovered && !part.toolCovered) {
                    std::swap(first->second->fromStock, part.fromStock);
                    std::swap(first->second->toBuy, part.toBuy);
                    std::swap(first->second->toCraft, part.toCraft);
                    std::swap(first->second->fromLeftover, part.fromLeftover);
                    std::swap(first->second->missing, part.missing);
                    std::swap(first->second->craftRecipeId, part.craftRecipeId);
                    std::swap(first->second->toolCovered, part.toolCovered);
                }
            }
        }
        guide.itemsToFarm = static_cast<int>(farmItems.size());
        if (guide.itemsToFarm > 0) {
            guide.status = Craftability::NeedsFarm;
        } else if (buys) {
            guide.status = Craftability::BuyMissing;
        } else {
            guide.status = Craftability::CanCraft;
        }
        guides.push_back(std::move(guide));
    }
    return guides;
}

QueueGuides RecipeEngine::BuildQueueGuides(const std::vector<int>& recipeIds, const AppConfig& cfg,
                                           const Quantities& itemsWanted) const {
    if (cfg.appMode == AppMode::Crafting) {
        // Every queued item is wanted in its own right, even if another recipe also uses it.
        QueueGuides out;
        for (CraftGuide& guide : BuildCraftGuides(recipeIds, cfg, itemsWanted)) {
            out.pages.push_back(std::move(guide));
        }
        return out;
    }
    const std::set<int> queued(recipeIds.begin(), recipeIds.end());
    auto stepsInQueue = [&](const std::vector<CraftGuide>& guides) {
        std::map<int, int> found;
        for (const auto& guide : guides) {
            for (size_t i = 0; i + 1 < guide.steps.size(); ++i) {
                const int stepId = guide.steps[i].recipe->id;
                if (queued.count(stepId) && stepId != guide.recipe->id) {
                    found.emplace(stepId, guide.recipe->id);
                }
            }
        }
        return found;
    };

    // Dropping a page frees owned items, which can change which sub-combines the
    // other pages need, so repeat until the page list settles.
    std::vector<int> pages = recipeIds;
    std::vector<CraftGuide> guides;
    std::map<int, int> learned;
    bool settled = false;
    for (int pass = 0; pass < 4 && !settled; ++pass) {
        guides = BuildCraftGuides(pages, cfg);
        learned = stepsInQueue(guides);
        std::vector<int> next;
        for (int id : recipeIds) {
            if (!learned.count(id)) {
                next.push_back(id);
            }
        }
        settled = next == pages;
        pages = std::move(next);
    }
    if (!settled) {
        guides = BuildCraftGuides(recipeIds, cfg);
        learned.clear();
    }

    QueueGuides out;
    out.learnedInSteps = std::move(learned);
    for (CraftGuide& guide : guides) {
        if (guide.status == Craftability::ScribeBook) {
            out.bookRecipes.push_back(guide.recipe->id);
        } else {
            out.pages.push_back(std::move(guide));
        }
    }
    return out;
}

std::string RecipeEngine::StationName(const Recipe& recipe) {
    constexpr std::string_view kPlaceable = " (Placeable)";
    std::string name = recipe.container;
    if (name.size() > kPlaceable.size() && name.ends_with(kPlaceable)) {
        name.resize(name.size() - kPlaceable.size());
    }
    return name;
}

std::vector<int> RecipeEngine::OrderByContainer(const std::vector<int>& ids) const {
    if (!catalog_) {
        return ids;
    }
    std::vector<const Recipe*> recipes;
    for (int id : ids) {
        const auto it = catalog_->recipes.find(id);
        if (it != catalog_->recipes.end()) {
            recipes.push_back(&it->second);
        }
    }
    std::vector<std::string> stations;
    for (const Recipe* r : recipes) {
        stations.push_back(StationName(*r));
    }
    std::vector<size_t> order(recipes.size());
    for (size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        if (stations[a].empty() != stations[b].empty()) {
            return stations[b].empty();
        }
        return stations[a] < stations[b];
    });

    // Queued recipe -> queued recipes that make one of its components.
    std::unordered_map<int, std::vector<size_t>> makers;
    for (size_t i = 0; i < recipes.size(); ++i) {
        if (recipes[i]->outputItemId > 0) {
            makers[recipes[i]->outputItemId].push_back(i);
        }
    }
    std::vector<std::vector<size_t>> needs(recipes.size());
    for (size_t i = 0; i < recipes.size(); ++i) {
        for (const RecipeComponent& comp : recipes[i]->components) {
            const auto m = makers.find(comp.itemId);
            if (m == makers.end()) {
                continue;
            }
            for (size_t maker : m->second) {
                if (maker != i) {
                    needs[i].push_back(maker);
                }
            }
        }
    }

    // Take the first recipe in station order whose makers are all placed; on a loop, take it anyway.
    std::vector<bool> placed(recipes.size(), false);
    std::vector<int> out;
    while (out.size() < recipes.size()) {
        size_t pick = recipes.size();
        size_t firstLeft = recipes.size();
        for (size_t i : order) {
            if (placed[i]) {
                continue;
            }
            if (firstLeft == recipes.size()) {
                firstLeft = i;
            }
            if (std::all_of(needs[i].begin(), needs[i].end(), [&](size_t n) { return placed[n]; })) {
                pick = i;
                break;
            }
        }
        if (pick == recipes.size()) {
            pick = firstLeft;
        }
        placed[pick] = true;
        out.push_back(recipes[pick]->id);
    }
    return out;
}

std::string RecipeEngine::QueueCsv(const std::vector<int>& recipeIds, const Quantities& itemsWanted) const {
    std::ostringstream out;
    out << "Runs,RecipeID,Recipe\n";
    for (int id : recipeIds) {
        const Recipe* r = catalog_ ? catalog_->FindRecipe(id) : nullptr;
        if (r) {
            out << CombinesFor(*r, itemsWanted) << ',' << id << ',' << CsvField(r->name) << '\n';
        }
    }
    return out.str();
}

QueueImport RecipeEngine::ParseQueueCsv(const std::string& text) const {
    QueueImport out;
    if (!catalog_) {
        return out;
    }
    int runsCol = 0;
    int idCol = 1;
    int nameCol = 2;
    std::set<int> seen;
    std::istringstream in(text);
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        if (first && line.starts_with("\xEF\xBB\xBF")) {
            line.erase(0, 3);
        }
        const std::vector<std::string> fields = SplitCsvLine(line);
        if (first) {
            first = false;
            const auto col = [&](const char* name) {
                for (size_t i = 0; i < fields.size(); ++i) {
                    if (ToLower(fields[i]) == name) {
                        return static_cast<int>(i);
                    }
                }
                return -1;
            };
            if (col("recipeid") >= 0 || col("recipe") >= 0) {
                runsCol = col("runs");
                idCol = col("recipeid");
                nameCol = col("recipe");
                continue;
            }
        }
        const auto field = [&](int i) { return i >= 0 && i < static_cast<int>(fields.size()) ? fields[i] : std::string(); };
        const std::string idText = field(idCol);
        const std::string name = field(nameCol);
        if (idText.empty() && name.empty()) {
            continue;
        }
        int id = 0;
        try {
            id = idText.empty() ? 0 : std::stoi(idText);
        } catch (...) {
            id = 0;
        }
        if (!catalog_->FindRecipe(id) && !name.empty()) {
            const std::string key = NormalizeName(name);
            id = 0;
            for (const auto& [rid, r] : catalog_->recipes) {
                if (rid > 0 && (id == 0 || rid < id) && NormalizeName(r.name) == key) {
                    id = rid;
                }
            }
        }
        if (!catalog_->FindRecipe(id)) {
            out.unmatched.push_back(Trim(line));
            continue;
        }
        int runs = 1;
        try {
            runs = std::max(1, std::stoi(field(runsCol)));
        } catch (...) {
            runs = 1;
        }
        if (seen.insert(id).second) {
            out.rows.emplace_back(id, runs);
        }
    }
    return out;
}

std::vector<const Item*> RecipeEngine::SearchItems(const std::string& text, size_t limit) const {
    std::vector<const Item*> out;
    const std::string query = NormalizeName(text);
    if (!catalog_ || query.empty()) {
        return out;
    }
    std::vector<std::string> words;
    for (size_t start = 0; start < query.size();) {
        const size_t space = query.find(' ', start);
        const size_t end = space == std::string::npos ? query.size() : space;
        words.push_back(query.substr(start, end - start));
        start = end + 1;
    }

    // Every typed word must start a word in the name, in any order. When nothing
    // matches that way, words may match anywhere inside the name instead.
    // Rank: exact name, then names starting with the query, then the rest.
    const auto startsWord = [](const std::string& name, const std::string& word) {
        for (size_t at = name.find(word); at != std::string::npos; at = name.find(word, at + 1)) {
            if (at == 0 || !std::isalnum(static_cast<unsigned char>(name[at - 1]))) {
                return true;
            }
        }
        return false;
    };
    const auto anywhere = [](const std::string& name, const std::string& word) {
        return name.find(word) != std::string::npos;
    };
    std::vector<std::pair<int, const Item*>> ranked;
    for (const bool loose : {false, true}) {
        for (const auto& [id, item] : catalog_->items) {
            const std::string name = NormalizeName(item.name);
            const bool all = std::all_of(words.begin(), words.end(), [&](const std::string& w) {
                return loose ? anywhere(name, w) : startsWord(name, w);
            });
            if (!all) {
                continue;
            }
            const int rank = name == query ? 0 : name.rfind(query, 0) == 0 ? 1 : anywhere(name, query) ? 2 : 3;
            ranked.emplace_back(rank, &item);
        }
        if (!ranked.empty()) {
            break;
        }
    }
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
        return std::tie(a.first, a.second->name) < std::tie(b.first, b.second->name);
    });
    for (const auto& [rank, item] : ranked) {
        if (out.size() >= limit) {
            break;
        }
        out.push_back(item);
    }
    return out;
}

std::vector<const Recipe*> RecipeEngine::RecipesMaking(int itemId) const {
    std::vector<const Recipe*> out;
    if (!catalog_) {
        return out;
    }
    const auto it = catalog_->recipesByOutput.find(itemId);
    if (it == catalog_->recipesByOutput.end()) {
        return out;
    }
    std::unordered_set<int> seen;
    for (int id : it->second) {
        if (seen.insert(id).second) {
            out.push_back(&catalog_->recipes.at(id));
        }
    }
    std::sort(out.begin(), out.end(), [](const Recipe* a, const Recipe* b) {
        return std::tie(a->tradeskillId, a->trivial, a->name) < std::tie(b->tradeskillId, b->trivial, b->name);
    });
    return out;
}

std::vector<const Recipe*> RecipeEngine::ContainerRecipesForDrop(int dropItemId) const {
    std::vector<const Recipe*> out;
    if (!catalog_) {
        return out;
    }
    const auto it = catalog_->containersForDrop.find(dropItemId);
    if (it == catalog_->containersForDrop.end()) {
        return out;
    }
    std::unordered_set<int> seen;
    for (int containerId : it->second) {
        for (const Recipe* r : RecipesMaking(containerId)) {
            if (seen.insert(r->id).second) {
                out.push_back(r);
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const Recipe* a, const Recipe* b) {
        return std::tie(a->name, a->tradeskillId) < std::tie(b->name, b->tradeskillId);
    });
    return out;
}

std::vector<const Recipe*> RecipeEngine::ContainerRecipesForResult(int resultItemId) const {
    std::vector<const Recipe*> out;
    if (!catalog_ || resultItemId <= 0) {
        return out;
    }
    std::unordered_set<int> seen;
    std::vector<int> containers;
    if (const auto indexed = catalog_->containersForResult.find(resultItemId);
        indexed != catalog_->containersForResult.end()) {
        containers = indexed->second;
    } else if (catalog_->containersForResult.empty()) {
        for (const auto& [containerId, results] : catalog_->resultsForContainer) {
            const bool match = std::any_of(results.begin(), results.end(), [&](const ContainerResult& result) {
                return result.resultItemId == resultItemId;
            });
            if (match) {
                containers.push_back(containerId);
            }
        }
    }
    for (int containerId : containers) {
        for (const Recipe* r : RecipesMaking(containerId)) {
            if (seen.insert(r->id).second) {
                out.push_back(r);
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const Recipe* a, const Recipe* b) {
        return std::tie(a->name, a->tradeskillId) < std::tie(b->name, b->tradeskillId);
    });
    return out;
}

std::vector<const Recipe*> RecipeEngine::RecipesUsing(int itemId) const {
    std::vector<const Recipe*> out;
    if (!catalog_) {
        return out;
    }
    const auto it = catalog_->recipesUsingItem.find(itemId);
    if (it == catalog_->recipesUsingItem.end()) {
        return out;
    }
    std::unordered_set<int> seen;
    for (int id : it->second) {
        if (seen.insert(id).second) {
            out.push_back(&catalog_->recipes.at(id));
        }
    }
    std::sort(out.begin(), out.end(), [](const Recipe* a, const Recipe* b) {
        return std::tie(a->tradeskillId, a->trivial, a->name) < std::tie(b->tradeskillId, b->trivial, b->name);
    });
    return out;
}

std::vector<ToolRow> RecipeEngine::Tools(int tradeskillId, const AppConfig& cfg) const {
    std::vector<ToolRow> rows;
    if (!catalog_) {
        return rows;
    }
    std::unordered_set<std::string> containers;
    for (const auto& [id, recipe] : catalog_->recipes) {
        if (!recipe.container.empty()) {
            containers.insert(NormalizeName(recipe.container));
            containers.insert(NormalizeName(StationName(recipe)));
        }
    }
    std::unordered_map<int, int> uses;
    for (const auto& [id, recipe] : catalog_->recipes) {
        if (tradeskillId != 0 && recipe.tradeskillId != tradeskillId) {
            continue;
        }
        if (!cfg.expansionFilter.empty() && recipe.expansion != cfg.expansionFilter) {
            continue;
        }
        if (!IsRecipeAllowed(recipe, cfg)) {
            continue;
        }
        for (const auto& comp : recipe.components) {
            if (comp.isReturned) {
                ++uses[comp.itemId];
            }
        }
    }
    for (const auto& [itemId, count] : uses) {
        const std::string name = catalog_->ItemName(itemId);
        if (containers.count(NormalizeName(name))) {
            continue;
        }
        ToolRow row;
        row.itemId = itemId;
        row.itemName = name;
        row.recipeCount = count;
        row.holdings = Holdings(itemId);
        row.owned = Available(itemId, cfg);
        if (const Item* item = catalog_->FindItem(itemId)) {
            row.farmAction = item->farmAction;
            row.farmZone = item->farmZone;
            row.farmMob = item->farmMob;
            row.zamItemId = item->zamItemId;
        }
        const auto offers = catalog_->offersByItem.find(itemId);
        if (offers != catalog_->offersByItem.end()) {
            for (const VendorOffer& offer : offers->second) {
                ShoppingLine line;
                line.itemId = itemId;
                line.itemName = name;
                line.count = 1;
                line.priceEachCp = offer.priceCp;
                line.totalCp = offer.priceCp;
                line.isFree = offer.isFree;
                line.isLimited = offer.isLimited;
                line.vendorId = offer.vendorId;
                const auto v = catalog_->vendors.find(offer.vendorId);
                if (v != catalog_->vendors.end()) {
                    line.vendorName = v->second.name;
                    line.zoneShort = v->second.zoneShortName;
                    line.zoneFull = v->second.zoneFullName.empty() ? v->second.zoneShortName : v->second.zoneFullName;
                    line.loc = FormatLoc(v->second);
                    line.vendorNotes = v->second.notes;
                    line.faction = v->second.FactionRequirement();
                }
                row.vendors.push_back(std::move(line));
            }
            auto rank = [](const ShoppingLine& s) {
                return std::make_tuple(s.zoneShort == kPokZone ? 0 : 1, s.isLimited ? 1 : 0, s.faction.empty() ? 0 : 1,
                                       (s.isFree || s.priceEachCp > 0) ? 0 : 1, s.priceEachCp, s.zoneFull,
                                       s.vendorName);
            };
            std::sort(row.vendors.begin(), row.vendors.end(),
                      [&](const ShoppingLine& a, const ShoppingLine& b) { return rank(a) < rank(b); });
        }
        row.makers = RecipesMaking(itemId);
        rows.push_back(std::move(row));
    }
    std::sort(rows.begin(), rows.end(), [](const ToolRow& a, const ToolRow& b) {
        return std::tie(b.recipeCount, a.itemName) < std::tie(a.recipeCount, b.itemName);
    });
    return rows;
}

std::string RecipeEngine::ShoppingCsv(const Plan& plan) {
    std::ostringstream out;
    out << "Item,Count,Price Each (cp),Total (cp),Total,Stock,Vendor,Zone,Loc,Notes\n";
    for (const auto& s : plan.shopping) {
        const std::string totalText = s.isFree ? "Free" : FormatCopper(s.totalCp);
        out << CsvField(s.itemName) << ',' << s.count << ',' << s.priceEachCp << ',' << s.totalCp << ','
            << CsvField(totalText) << ',' << CsvField(s.isLimited ? "Limited" : "") << ','
            << CsvField(s.vendorName) << ',' << CsvField(s.zoneFull) << ',' << CsvField(s.loc) << ','
            << CsvField(s.vendorNotes) << '\n';
    }
    return out.str();
}

std::string RecipeEngine::PullCsv(const std::vector<PullLine>& lines) {
    std::ostringstream out;
    out << "Item,Count,Location\n";
    for (const auto& p : lines) {
        out << CsvField(p.itemName) << ',' << p.count << ',' << CsvField(p.where.empty() ? BucketName(p.bucket) : p.where) << '\n';
    }
    return out.str();
}

std::string RecipeEngine::RecipeSourceText(const Recipe& recipe) {
    if (!recipe.recipeBook.empty()) {
        const BookNeed book = ParseBookSource(recipe.recipeBook);
        std::string text = "Book: " + (book.title.empty() ? recipe.recipeBook : book.title);
        if (!book.vendor.empty()) {
            text += " (" + book.vendor + (book.zone.empty() ? "" : ", " + book.zone) + ")";
        }
        return text;
    }
    if (!recipe.freebieNpc.empty()) {
        return "NPC: " + recipe.freebieNpc;
    }
    return recipe.isCultural ? "Cultural combine" : "Combine";
}

std::string RecipeEngine::UnknownCsv(const std::vector<RecipeRow>& rows) const {
    std::ostringstream out;
    out << "Skill,Recipe ID,Name,Trivial,Expansion,Source,Counts toward 350,Status,Missing Cost (cp),Missing Cost,"
           "EQTC URL,ZAM URL\n";
    for (const auto& row : rows) {
        if (!row.recipe) {
            continue;
        }
        const Recipe& r = *row.recipe;
        const Tradeskill* skill = catalog_ ? catalog_->FindTradeskill(r.tradeskillId) : nullptr;
        const std::string eqtc =
            r.eqtcItemId > 0 ? "https://eqtraders.com/items/show_item.php?item=" + std::to_string(r.eqtcItemId) : "";
        const std::string zam =
            r.zamRecipeId > 0 ? "https://everquest.allakhazam.com/db/recipe.html?recipe=" + std::to_string(r.zamRecipeId)
                              : "";
        out << CsvField(skill ? skill->name : std::string()) << ',' << r.id << ',' << CsvField(r.name) << ','
            << (r.trivial >= 0 ? std::to_string(r.trivial) : std::string()) << ','
            << CsvField(r.expansion.empty() ? kExpansionNotSet : r.expansion) << ',' << CsvField(RecipeSourceText(r))
            << ',' << (r.countsToward350 ? "yes" : "no") << ',' << CsvField(CraftabilityLabel(row.status)) << ','
            << row.missingCostCp << ',' << CsvField(FormatCopper(row.missingCostCp)) << ',' << CsvField(eqtc) << ','
            << CsvField(zam) << '\n';
    }
    return out.str();
}

std::string RecipeEngine::MissingCsv(const Plan& plan) {
    std::ostringstream out;
    out << "Item,Need,Inventory,Bank,Depot,Action,Zone,Mob,ZAM URL\n";
    for (const auto& m : plan.missing) {
        out << CsvField(m.itemName) << ',' << m.need << ',' << m.inventory << ',' << m.bank << ',' << m.depot << ','
            << CsvField(m.action) << ',' << CsvField(m.zone) << ',' << CsvField(m.mob) << ','
            << CsvField(ZamItemUrl(m.itemName, m.itemId, m.zamItemId)) << '\n';
    }
    return out.str();
}

std::string RecipeEngine::ShoppingText(const Plan& plan) const {
    std::ostringstream out;
    out << "Shopping list - " << plan.shopping.size() << " items, total " << FormatCopper(plan.totalCostCp) << "\n";
    std::string zone;
    std::string vendor;
    for (size_t i = 0; i < plan.shopping.size(); ++i) {
        const auto& s = plan.shopping[i];
        if (s.zoneFull != zone) {
            zone = s.zoneFull;
            vendor.clear();
            std::int64_t zoneTotal = 0;
            for (const auto& other : plan.shopping) {
                if (other.zoneFull == zone) {
                    zoneTotal += other.totalCp;
                }
            }
            out << "\n== " << zone << " (" << FormatCopper(zoneTotal) << ") ==\n";
        }
        if (s.vendorName != vendor) {
            vendor = s.vendorName;
            std::int64_t vendorTotal = 0;
            for (const auto& other : plan.shopping) {
                if (other.zoneFull == zone && other.vendorName == vendor) {
                    vendorTotal += other.totalCp;
                }
            }
            out << "  " << vendor;
            if (!s.loc.empty()) {
                out << " (Loc " << s.loc << ")";
            }
            out << " - " << FormatCopper(vendorTotal);
            if (!s.vendorNotes.empty()) {
                out << " [" << s.vendorNotes << "]";
            }
            out << "\n";
        }
        const std::string eachText = s.isFree ? "Free" : FormatCopper(s.priceEachCp);
        const std::string totalText = s.isFree ? "Free" : FormatCopper(s.totalCp);
        out << "    " << s.count << " x " << s.itemName << " @ " << eachText << " = " << totalText
            << (s.isLimited ? " (limited stock)" : "") << "\n";
    }
    out << "\nPrices are base vendor prices. Charisma and faction change what you actually pay.\n";
    return out.str();
}

} // namespace eq
