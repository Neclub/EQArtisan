#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace eq {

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
    std::string freebieNpc; // e.g. "Crescent Reach_Baker Sanura"
    std::string reqClass;
    std::string reqRace;
    bool isCultural = false;
    bool isSkipped = false;
    bool isBugged = false;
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
};

struct VendorOffer {
    int vendorId = 0;
    int itemId = 0;
    std::int64_t priceCp = 0;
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
