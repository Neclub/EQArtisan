#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace eq {

// Shown for recipes whose expansion no source records, so they can still be filtered.
inline constexpr const char* kExpansionNotSet = "Not set";

// Catalog recipes whose game ID is still unknown use this plus an EQ Traders number.
// Learned dumps match those recipes by name until the real ID is filled in.
inline constexpr int kPlaceholderRecipeIdBase = 800000000;

inline bool IsPlaceholderRecipeId(int recipeId) {
    return recipeId >= kPlaceholderRecipeIdBase;
}

struct RecipeComponent {
    int itemId = 0;
    std::string itemName;
    int quantity = 1;
    bool isReturned = false; // Tools such as a Smithy Hammer come back after the combine.
    int subRecipeId = 0;     // Recipe that makes this component, if known.
};

struct Recipe {
    int id = 0;
    int tradeskillId = 0;
    std::string name;
    int trivial = -1; // -1 when the trivial is not known.
    std::string container;
    int outputItemId = 0;
    int outputQuantity = 1; // Yield per combine.
    bool countsToward350 = false;

    std::string expansion;
    int eqtcItemId = 0;
    int zamRecipeId = 0;
    std::string recipeBook; // e.g. "PoK_Scribe Zikett_Magical Treats"
    int scribeItemId = 0;   // Item id of the recipe book that teaches this recipe, when known.
    std::string freebieNpc; // e.g. "Crescent Reach_Baker Sanura"
    std::string reqClass;
    std::string reqRace;
    bool isCultural = false;
    bool isSkipped = false;
    bool isBugged = false;
    // Enchantment pseudo-recipe for players who cannot cast it: they make the Refined/Honed bar themselves and
    // hand it to an Enchanter, so the Enchanter's own "Ability: Enchant ..." item is not in the components.
    bool enchanterHandOff = false;
    std::string notes;

    std::vector<RecipeComponent> components;

    bool HasComponentData() const { return !components.empty(); }
};

struct Item {
    int id = 0;
    std::string name;
    bool isVendorSold = false;
    std::int64_t baseCostCp = 0; // Cheapest known vendor price in copper.
    bool isCraftable = false;
    std::string farmAction; // Forage, Fish, Farm, Quest, ...
    std::string farmZone;
    std::string farmMob;
    int zamItemId = 0; // Allakhazam item id, when known.
    int eqtcItemId = 0; // EQ Traders Corner item number (not the in-game id), when known.
    bool noTrade = false; // No Trade in game: copies on alts or in the guild bank cannot be used.
};

// EQResource item-card fields parsed once from container_results.stats_json.
struct ContainerItemStats {
    bool valid = false;
    std::string flags;
    std::string tierLabel;
    std::string classes;
    std::string races;
    std::string slots;
    std::string skill;
    int damage = 0;
    int delay = 0;
    int dmgBonus = 0;
    std::string ratio;
    int ac = 0;
    int hp = 0;
    int mana = 0;
    int endurance = 0;
    struct Attr {
        const char* name = "";
        int base = 0;
        int heroic = 0;
    };
    std::vector<Attr> attributes;
    std::vector<std::pair<std::string, int>> resists;
    int attack = 0;
    int hpRegen = 0;
    int manaRegen = 0;
    int healAmount = 0;
    int spellDamage = 0;
    int clairvoyance = 0;
    std::string effect;
    std::string focus;
    std::string augType;
    std::vector<std::string> augSlots;
    std::string size;
    std::string weight;
    int reqLevel = 0;
    std::string info;
};

// Finished item a crafted container becomes after the No Skill combine.
struct ContainerResult {
    int containerItemId = 0;
    int resultItemId = 0;
    std::string resultName;
    std::string expansion;
    std::string tier; // "Group" or "Raid"
    std::string kind; // Weapon, Augment, Ear, Ring, Necklace, Charm, or Range
    std::string statsJson; // EQResource item card fields
    ContainerItemStats stats;
};

struct Vendor {
    int id = 0;
    std::string name;
    std::string zoneShortName;
    std::string zoneFullName;
    double locY = 0.0;
    double locX = 0.0;
    double locZ = 0.0;
    bool hasLoc = false;
    std::string notes; // Floor / faction notes.

    // "Coldain (Apprehensive or better)" when the notes hold "Faction: ...;", else empty.
    std::string FactionRequirement() const {
        constexpr std::string_view kTag = "Faction: ";
        const size_t start = notes.find(kTag);
        if (start == std::string::npos) {
            return {};
        }
        const size_t from = start + kTag.size();
        const size_t end = notes.find(';', from);
        return notes.substr(from, end == std::string::npos ? std::string::npos : end - from);
    }
};

struct VendorOffer {
    int vendorId = 0;
    int itemId = 0;
    std::int64_t priceCp = 0;
    bool isFree = false;
    bool isLimited = false; // Vendor starts with finite stock per server/zone reset.
};

// sourceQuantity of the source item can stand in for targetQuantity of the
// target item, e.g. one 2 lb. crab counts as two 1 lb. crabs.
struct ItemConversion {
    int targetItemId = 0;
    int sourceItemId = 0;
    int sourceQuantity = 1;
    int targetQuantity = 1;
};

} // namespace eq
