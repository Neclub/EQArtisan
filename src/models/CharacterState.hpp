#pragma once

#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace eq {

enum class InventoryBucket {
    Inventory = 0, // Worn gear (not its augments), general slots and bags on the character.
    Bank,
    SharedBank,
    Depot,   // Personal Depot.
    Keyring, // Equipment keyring (tradeskill tools such as hammers).
    Hoard,   // Dragon's Hoard.
    Alt,     // Bags, bank and depot of another character (backup stock).
    RealEstate, // Items stored (not placed) on a housing plot.
    GuildBank,  // Shared with the guild, so it is used last of all.
};

inline const char* BucketName(InventoryBucket bucket) {
    switch (bucket) {
    case InventoryBucket::Inventory: return "Inventory";
    case InventoryBucket::Bank: return "Bank";
    case InventoryBucket::SharedBank: return "Shared Bank";
    case InventoryBucket::Depot: return "Depot";
    case InventoryBucket::Keyring: return "Keyring";
    case InventoryBucket::Hoard: return "Dragon's Hoard";
    case InventoryBucket::Alt: return "Alt";
    case InventoryBucket::RealEstate: return "Real estate";
    case InventoryBucket::GuildBank: return "Guild bank";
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
    int hoard = 0;
    int alt = 0; // Held by other characters; only used after the character's own stock.
    int realEstate = 0;
    int guildBank = 0;

    void Add(InventoryBucket bucket, int count) {
        switch (bucket) {
        case InventoryBucket::Inventory: inventory += count; break;
        case InventoryBucket::Bank: bank += count; break;
        case InventoryBucket::SharedBank: sharedBank += count; break;
        case InventoryBucket::Depot: depot += count; break;
        case InventoryBucket::Keyring: keyring += count; break;
        case InventoryBucket::Hoard: hoard += count; break;
        case InventoryBucket::Alt: alt += count; break;
        case InventoryBucket::RealEstate: realEstate += count; break;
        case InventoryBucket::GuildBank: guildBank += count; break;
        }
    }
};

// One stack of an item held by another character.
struct AltStack {
    std::string character; // "Name_server"
    std::string location;  // As written in that character's inventory file, e.g. "Bank5-Slot2".
    InventoryBucket bucket = InventoryBucket::Inventory; // Where it sits on that character.
    int count = 1;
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

    // Other characters whose inventory files were loaded as backup stock.
    std::vector<std::string> altCharacters;
    std::unordered_map<int, std::vector<AltStack>> altStacksById;

    // Housing plot crates and the guild bank. `location` is the label shown in pull lists.
    bool hasRealEstate = false;
    bool hasGuildBank = false;
    std::vector<std::string> realEstateCharacters; // Whose real estate dumps were read.
    std::vector<InventoryEntry> storage;

    void RebuildHoldings();
};

} // namespace eq
