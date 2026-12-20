#pragma once

#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace eq {

enum class InventoryBucket {
    Inventory = 0, // Worn gear, general slots and bags on the character.
    Bank,
    SharedBank,
    Depot,   // Personal Depot.
    Keyring, // Equipment keyring (tradeskill tools such as hammers).
};

inline const char* BucketName(InventoryBucket bucket) {
    switch (bucket) {
    case InventoryBucket::Inventory: return "Inventory";
    case InventoryBucket::Bank: return "Bank";
    case InventoryBucket::SharedBank: return "Shared Bank";
    case InventoryBucket::Depot: return "Depot";
    case InventoryBucket::Keyring: return "Keyring";
    }
    return "Unknown";
}

struct InventoryEntry {
    std::string location;
    std::string name;
    int itemId = 0;
    int count = 1;
    InventoryBucket bucket = InventoryBucket::Inventory;
};

// Where the character's copies of one item are.
struct ItemHoldings {
    int inventory = 0;
    int bank = 0;
    int sharedBank = 0;
    int depot = 0;
    int keyring = 0;

    void Add(InventoryBucket bucket, int count) {
        switch (bucket) {
        case InventoryBucket::Inventory: inventory += count; break;
        case InventoryBucket::Bank: bank += count; break;
        case InventoryBucket::SharedBank: sharedBank += count; break;
        case InventoryBucket::Depot: depot += count; break;
        case InventoryBucket::Keyring: keyring += count; break;
        }
    }
};

struct LearnedRecipe {
    int id = 0;
    std::string name;
};

struct CharacterState {
    std::string character; // "Name_server"
    bool hasInventory = false;

    // Keyed by canonical tradeskill name (e.g. "Jewelcrafting").
    std::map<std::string, std::vector<LearnedRecipe>> learnedBySkill;

    std::vector<InventoryEntry> inventory;
    std::unordered_map<int, ItemHoldings> holdingsById;
    std::unordered_map<std::string, int> itemIdByNormalizedName;

    void RebuildHoldings();
};

} // namespace eq
