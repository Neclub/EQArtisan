#pragma once

#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "models/CharacterState.hpp"

namespace eq {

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

    // "RecipeID<TAB>RecipeName" lines.
    static std::vector<LearnedRecipe> ParseRecipeDump(const std::filesystem::path& path);

    // "Location<TAB>Name<TAB>ID<TAB>Count<TAB>Slots" lines, followed by an
    // optional keyring section. "Held" (cursor) items and empty slots are skipped.
    static std::vector<InventoryEntry> ParseInventoryDump(const std::filesystem::path& path);

    // Classifies an inventory location such as "General 1-Slot7" or "SharedBank3".
    // Returns nothing for locations that should not count (Held).
    static std::optional<InventoryBucket> ClassifyLocation(const std::string& location);

    // Loads every recipe dump plus the inventory dump for one character.
    static CharacterState LoadCharacter(const std::filesystem::path& dir, const std::string& character);
};

// Polls the dump files every couple of seconds and reports when any of them
// changed on disk, so the app can reload automatically.
class DumpFileWatcher {
public:
    void Watch(const std::filesystem::path& dir, const std::string& character);
    void Clear();

    // Returns true when a file was added, removed or rewritten since the last
    // snapshot. Only checks the disk once per interval.
    bool Poll(double intervalSeconds);

private:
    std::map<std::filesystem::path, std::filesystem::file_time_type> Snapshot() const;

    std::filesystem::path dir_;
    std::string character_;
    std::map<std::filesystem::path, std::filesystem::file_time_type> times_;
    std::chrono::steady_clock::time_point lastCheck_{};
};

} // namespace eq
