#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "models/CharacterState.hpp"

namespace eq {

// One interesting line from the EverQuest chat log (eqlog_<Name>_<server>.txt).
struct LogEvent {
    // Looted, Foraged, Fished and PickedUp: the character got `count` of item `name`.
    enum class Kind { LearnedRecipe, Fashioned, Purchased, SkillUp, Looted, Foraged, Fished, PickedUp };
    Kind kind = Kind::LearnedRecipe;
    std::string name;      // Recipe name (LearnedRecipe), item made / bought / gained, or skill name as the game writes it.
    int count = 1;         // Purchased and gained items: how many. SkillUp: the new skill value.
    std::string merchant;  // Purchased: who sold it.
    std::int64_t priceCp = 0; // Purchased: total paid, in copper.
};

// Reads the text files written by the EverQuest commands
// "/outputfile recipes <skill>" and "/outputfile inventory".
class EQFileParser {
public:
    // One "<Character>-<Skill>-Recipes.txt" file.
    struct RecipeDumpFile {
        std::filesystem::path path;
        std::string dumpSkillName;      // As written in the file name, e.g. "Jewelry Making".
        std::string canonicalSkillName; // e.g. "Jewelcrafting".
    };

    // Character prefixes ("Name_server") that have at least one dump file in dir.
    static std::vector<std::string> FindCharacters(const std::filesystem::path& dir);

    static std::vector<RecipeDumpFile> FindRecipeDumps(const std::filesystem::path& dir,
                                                       const std::string& character);
    static std::filesystem::path InventoryPath(const std::filesystem::path& dir,
                                               const std::string& character);

    static std::filesystem::path RealEstatePath(const std::filesystem::path& dir,
                                                const std::string& character);
    static std::filesystem::path GuildBankPath(const std::filesystem::path& dir,
                                               const std::string& character);

    // "/outputfile realestate": tab-separated with a header row (RealEstateName,
    // RealEstateLocation, ItemName, ID, Count, Status, ItemOwner; any order). Placed items are
    // skipped; the location is the RealEstateName path ("Zone, 102 Street, House, Crate").
    static std::vector<InventoryEntry> ParseRealEstateDump(const std::filesystem::path& path);

    // Characters on the same server as `character` (itself included) with a real estate dump.
    static std::vector<std::string> FindRealEstateCharacters(const std::filesystem::path& dir,
                                                             const std::string& character);

    // Adds stored housing items from every same-server real estate dump, without counting a
    // plot twice when more than one character lists it.
    static void AddRealEstate(CharacterState& state, const std::filesystem::path& dir);

    // "/outputfile guildbank": tab-separated with a header row (Location, Name, ID, Count,
    // Permission). Only items the character can withdraw are returned: Permission "Public",
    // "Public If Usable", or the character's own name; "View Only" and other people's names are
    // skipped. Without a Permission column everything counts. Location becomes "Guild bank - Bank-015".
    static std::vector<InventoryEntry> ParseGuildBankDump(const std::filesystem::path& path,
                                                          const std::string& character = {});

    // "RecipeID<TAB>RecipeName" lines.
    static std::vector<LearnedRecipe> ParseRecipeDump(const std::filesystem::path& path);

    // "Location<TAB>Name<TAB>ID<TAB>Count<TAB>Slots" lines, followed by an
    // optional keyring section. "Held" (cursor) items and empty slots are skipped.
    static std::vector<InventoryEntry> ParseInventoryDump(const std::filesystem::path& path);

    // Classifies an inventory location such as "General 1-Slot7" or "SharedBank3".
    // Returns nothing for locations that should not count: Held, Collection Depot,
    // and augments socketed in worn gear ("Charm-Slot2").
    static std::optional<InventoryBucket> ClassifyLocation(const std::string& location);

    // The server part of "Name_server" (empty when there is no underscore).
    static std::string ServerOf(const std::string& character);

    // Other characters on the same server that have an inventory dump in dir.
    static std::vector<std::string> FindAltCandidates(const std::filesystem::path& dir,
                                                      const std::string& character);

    // Adds another character's bags, bank and depot to state as backup stock.
    static void AddAltInventory(CharacterState& state, const std::filesystem::path& dir,
                                const std::string& alt);

    // Loads every recipe dump plus the inventory dump for one character. The
    // inventories of altCharacters are loaded too, as backup stock.
    static CharacterState LoadCharacter(const std::filesystem::path& dir, const std::string& character,
                                        const std::vector<std::string>& altCharacters = {});

    // "[Sun Dec 20 17:31:00 2026] You have learned the recipe Foo!" -> LearnedRecipe "Foo";
    // "... You have fashioned the items together to create something new: Bar." -> Fashioned "Bar".
    // "... You purchased 2 Angelica from Alchemist Redsa for  20 platinum 9 gold 9 silver 8 copper."
    //   -> Purchased "Angelica", count 2, merchant "Alchemist Redsa", 20998 cp.
    // "... You have become better at Baking! (327)" -> SkillUp "Baking", count 327.
    static std::optional<LogEvent> ParseLogLine(std::string_view line);

    // <EverQuest folder>\Logs\eqlog_<Name_server>.txt (written when /log is on).
    static std::filesystem::path LogPath(const std::filesystem::path& eqDir, const std::string& character);
};

// Reads only the lines EverQuest appends to a log file after Start().
class EqLogWatcher {
public:
    // Starts at the current end of the file, so old history is ignored. A file that does
    // not exist yet is read from its start once it appears.
    void Start(const std::filesystem::path& path);
    void Stop();
    const std::filesystem::path& Path() const { return path_; }

    // New events since the last call. Only checks the disk once per interval.
    std::vector<LogEvent> Poll(double intervalSeconds);

private:
    std::filesystem::path path_;
    std::uintmax_t offset_ = 0;
    std::string partial_; // Text after the last newline, finished by a later write.
    std::chrono::steady_clock::time_point lastCheck_{};
};

// Polls the dump files every couple of seconds and reports when any of them
// changed on disk, so the app can reload automatically.
class DumpFileWatcher {
public:
    void Watch(const std::filesystem::path& dir, const std::string& character,
               const std::vector<std::string>& altCharacters = {});
    void Clear();

    // Returns true when a file was added, removed or rewritten and has then stayed the same
    // for one more interval (EverQuest writes several dumps in a row, and a file being
    // written should not be read). Checks the disk at most once per interval, with a single
    // folder listing filtered to this server's .txt files.
    bool Poll(double intervalSeconds);

private:
    // File name -> (last write time, size) of every watched file that exists.
    using Stamps = std::map<std::string, std::pair<std::int64_t, std::uintmax_t>>;
    Stamps Snapshot() const;

    std::filesystem::path dir_;
    std::string character_;
    std::vector<std::string> alts_;
    Stamps times_;
    Stamps pending_; // A changed snapshot waiting to be seen unchanged once more.
    bool hasPending_ = false;
    std::chrono::steady_clock::time_point lastCheck_{};
};

} // namespace eq
