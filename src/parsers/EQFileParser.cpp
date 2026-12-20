#include "parsers/EQFileParser.hpp"

#include <algorithm>
#include <fstream>
#include <set>
#include <system_error>

#include "core/TextUtil.hpp"
#include "models/Tradeskill.hpp"

namespace eq {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kRecipeSuffix = "-Recipes.txt";
constexpr std::string_view kInventorySuffix = "-Inventory.txt";

bool EndsWith(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

bool StartsWith(std::string_view text, std::string_view prefix) {
    return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

std::vector<fs::path> ListFiles(const fs::path& dir) {
    std::vector<fs::path> files;
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) {
        return files;
    }
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) {
            files.push_back(it->path());
        }
    }
    return files;
}

// Reads a text file line by line, removing a UTF-8 byte order mark if present.
std::vector<std::string> ReadLines(const fs::path& path) {
    std::vector<std::string> lines;
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return lines;
    }
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (first && line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB && static_cast<unsigned char>(line[2]) == 0xBF) {
            line.erase(0, 3);
        }
        first = false;
        lines.push_back(std::move(line));
    }
    return lines;
}

} // namespace

void CharacterState::RebuildHoldings() {
    holdingsById.clear();
    itemIdByNormalizedName.clear();
    for (const auto& entry : inventory) {
        holdingsById[entry.itemId].Add(entry.bucket, entry.count);
        itemIdByNormalizedName.emplace(NormalizeName(entry.name), entry.itemId);
    }
}

std::vector<std::string> EQFileParser::FindCharacters(const fs::path& dir) {
    std::set<std::string> names;
    for (const auto& file : ListFiles(dir)) {
        const std::string filename = file.filename().string();
        if (!EndsWith(filename, kRecipeSuffix) && !EndsWith(filename, kInventorySuffix)) {
            continue;
        }
        const size_t dash = filename.find('-');
        if (dash == std::string::npos || dash == 0) {
            continue;
        }
        names.insert(filename.substr(0, dash));
    }
    return {names.begin(), names.end()};
}

std::vector<EQFileParser::RecipeDumpFile> EQFileParser::FindRecipeDumps(const fs::path& dir,
                                                                       const std::string& character) {
    std::vector<RecipeDumpFile> dumps;
    const std::string prefix = character + "-";
    for (const auto& file : ListFiles(dir)) {
        const std::string filename = file.filename().string();
        if (!StartsWith(filename, prefix) || !EndsWith(filename, kRecipeSuffix)) {
            continue;
        }
        const std::string skill =
            filename.substr(prefix.size(), filename.size() - prefix.size() - kRecipeSuffix.size());
        if (skill.empty()) {
            continue;
        }
        dumps.push_back({file, skill, CanonicalSkillName(skill)});
    }
    std::sort(dumps.begin(), dumps.end(),
              [](const RecipeDumpFile& a, const RecipeDumpFile& b) { return a.path < b.path; });
    return dumps;
}

fs::path EQFileParser::InventoryPath(const fs::path& dir, const std::string& character) {
    return dir / (character + std::string(kInventorySuffix));
}

std::vector<LearnedRecipe> EQFileParser::ParseRecipeDump(const fs::path& path) {
    std::vector<LearnedRecipe> recipes;
    for (const auto& line : ReadLines(path)) {
        if (Trim(line).empty()) {
            continue;
        }
        const auto parts = SplitTabs(line);
        if (parts.size() < 2) {
            continue;
        }
        const int id = ParseIntOr(parts[0], -1);
        if (id <= 0) {
            continue; // Header or malformed line.
        }
        recipes.push_back({id, Trim(parts[1])});
    }
    return recipes;
}

std::optional<InventoryBucket> EQFileParser::ClassifyLocation(const std::string& location) {
    if (location == "Held") {
        return std::nullopt; // Item on the cursor.
    }
    if (StartsWith(location, "SharedBank")) {
        return InventoryBucket::SharedBank;
    }
    if (StartsWith(location, "Bank")) {
        return InventoryBucket::Bank;
    }
    if (StartsWith(location, "Personal-Depot") || StartsWith(location, "Personal Depot")) {
        return InventoryBucket::Depot;
    }
    // Worn slots ("Charm", "Ear-Slot1", ...) and "General N" bags are on the character.
    return InventoryBucket::Inventory;
}

std::vector<InventoryEntry> EQFileParser::ParseInventoryDump(const fs::path& path) {
    std::vector<InventoryEntry> entries;
    bool inKeyring = false;
    for (const auto& line : ReadLines(path)) {
        if (Trim(line).empty()) {
            continue;
        }
        const auto parts = SplitTabs(line);
        if (parts.empty()) {
            continue;
        }
        if (parts[0] == "Location") {
            inKeyring = false;
            continue;
        }
        if (parts[0] == "KeyRing") {
            inKeyring = true;
            continue;
        }
        if (parts.size() < 3) {
            continue;
        }
        InventoryEntry entry;
        entry.location = parts[0];
        entry.name = Trim(parts[1]);
        entry.itemId = ParseIntOr(parts[2], 0);
        if (entry.itemId <= 0 || entry.name.empty() || entry.name == "Empty") {
            continue;
        }

        if (inKeyring) {
            // Only the Equipment keyring holds tradeskill tools; mounts,
            // illusions and familiars are not crafting materials.
            if (entry.location != "Equipment") {
                continue;
            }
            entry.bucket = InventoryBucket::Keyring;
            entry.count = 1;
        } else {
            const auto bucket = ClassifyLocation(entry.location);
            if (!bucket) {
                continue;
            }
            entry.bucket = *bucket;
            entry.count = parts.size() >= 4 ? ParseIntOr(parts[3], 1) : 1;
            if (entry.count <= 0) {
                entry.count = 1;
            }
        }
        entries.push_back(std::move(entry));
    }
    return entries;
}

CharacterState EQFileParser::LoadCharacter(const fs::path& dir, const std::string& character) {
    CharacterState state;
    state.character = character;
    for (const auto& dump : FindRecipeDumps(dir, character)) {
        auto& list = state.learnedBySkill[dump.canonicalSkillName];
        auto parsed = ParseRecipeDump(dump.path);
        list.insert(list.end(), parsed.begin(), parsed.end());
    }
    const fs::path inventory = InventoryPath(dir, character);
    std::error_code ec;
    if (fs::is_regular_file(inventory, ec)) {
        state.inventory = ParseInventoryDump(inventory);
        state.hasInventory = true;
    }
    state.RebuildHoldings();
    return state;
}

void DumpFileWatcher::Watch(const fs::path& dir, const std::string& character) {
    dir_ = dir;
    character_ = character;
    times_ = Snapshot();
    lastCheck_ = std::chrono::steady_clock::now();
}

void DumpFileWatcher::Clear() {
    dir_.clear();
    character_.clear();
    times_.clear();
}

bool DumpFileWatcher::Poll(double intervalSeconds) {
    if (character_.empty()) {
        return false;
    }
    const auto now = std::chrono::steady_clock::now();
    const std::chrono::duration<double> elapsed = now - lastCheck_;
    if (elapsed.count() < intervalSeconds) {
        return false;
    }
    lastCheck_ = now;
    auto current = Snapshot();
    if (current == times_) {
        return false;
    }
    times_ = std::move(current);
    return true;
}

std::map<fs::path, fs::file_time_type> DumpFileWatcher::Snapshot() const {
    std::map<fs::path, fs::file_time_type> times;
    std::error_code ec;
    for (const auto& dump : EQFileParser::FindRecipeDumps(dir_, character_)) {
        const auto t = fs::last_write_time(dump.path, ec);
        if (!ec) {
            times[dump.path] = t;
        }
    }
    const fs::path inventory = EQFileParser::InventoryPath(dir_, character_);
    const auto t = fs::last_write_time(inventory, ec);
    if (!ec) {
        times[inventory] = t;
    }
    return times;
}

} // namespace eq
