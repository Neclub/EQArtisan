#include "parsers/EQFileParser.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <sstream>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#endif

#include "core/TextUtil.hpp"
#include "models/Tradeskill.hpp"

namespace eq {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kRecipeSuffix = "-Recipes.txt";
constexpr std::string_view kInventorySuffix = "-Inventory.txt";
constexpr std::string_view kRealEstateSuffix = "-RealEstate.txt";
constexpr std::string_view kGuildBankSuffix = "-GuildBank.txt";

std::string Lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// Column positions found from a dump's header row ("Name", "ID", "Count", ...).
struct ColumnMap {
    std::map<std::string, size_t> byName; // Lowercase header -> column.

    int Find(std::initializer_list<const char*> names) const {
        for (const char* name : names) {
            const auto it = byName.find(name);
            if (it != byName.end()) {
                return static_cast<int>(it->second);
            }
        }
        return -1;
    }
};

std::string Cell(const std::vector<std::string>& parts, int column) {
    return column >= 0 && static_cast<size_t>(column) < parts.size() ? Trim(parts[column]) : std::string();
}

std::vector<std::string> ReadLines(const fs::path& path);

// Reads a tab-separated dump whose first non-empty line is a header row.
std::vector<std::vector<std::string>> ReadTable(const fs::path& path, ColumnMap& columns) {
    std::vector<std::vector<std::string>> rows;
    bool haveHeader = false;
    for (const auto& line : ReadLines(path)) {
        if (Trim(line).empty()) {
            continue;
        }
        auto parts = SplitTabs(line);
        if (!haveHeader) {
            for (size_t i = 0; i < parts.size(); ++i) {
                columns.byName.emplace(Lower(Trim(parts[i])), i);
            }
            haveHeader = true;
            continue;
        }
        rows.push_back(std::move(parts));
    }
    return rows;
}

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
    for (const auto& [itemId, stacks] : altStacksById) {
        for (const auto& stack : stacks) {
            holdingsById[itemId].Add(InventoryBucket::Alt, stack.count);
        }
    }
    for (const auto& entry : storage) {
        holdingsById[entry.itemId].Add(entry.bucket, entry.count);
    }
}

std::string EQFileParser::ServerOf(const std::string& character) {
    const size_t underscore = character.rfind('_');
    return underscore == std::string::npos ? std::string() : character.substr(underscore + 1);
}

std::vector<std::string> EQFileParser::FindAltCandidates(const fs::path& dir, const std::string& character) {
    std::vector<std::string> alts;
    const std::string server = ServerOf(character);
    std::error_code ec;
    for (const auto& name : FindCharacters(dir)) {
        if (name == character || ServerOf(name) != server) {
            continue;
        }
        if (fs::is_regular_file(InventoryPath(dir, name), ec)) {
            alts.push_back(name);
        }
    }
    return alts;
}

void EQFileParser::AddAltInventory(CharacterState& state, const fs::path& dir, const std::string& alt) {
    const fs::path path = InventoryPath(dir, alt);
    std::error_code ec;
    if (alt == state.character || !fs::is_regular_file(path, ec)) {
        return;
    }
    for (const auto& entry : ParseInventoryDump(path)) {
        // The shared bank and Dragon's Hoard belong to the whole account, so the main
        // character already counts them; keyring tools cannot be handed over.
        if (entry.bucket != InventoryBucket::Inventory && entry.bucket != InventoryBucket::Bank &&
            entry.bucket != InventoryBucket::Depot) {
            continue;
        }
        state.altStacksById[entry.itemId].push_back({alt, entry.location, entry.bucket, entry.count});
    }
    state.altCharacters.push_back(alt);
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
        const std::string name = filename.substr(0, dash);
        if (IsSafeCharacterName(name)) {
            names.insert(name);
        }
    }
    return {names.begin(), names.end()};
}

std::vector<EQFileParser::RecipeDumpFile> EQFileParser::FindRecipeDumps(const fs::path& dir,
                                                                       const std::string& character) {
    std::vector<RecipeDumpFile> dumps;
    if (!IsSafeCharacterName(character)) {
        return dumps;
    }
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
    if (!IsSafeCharacterName(character)) {
        return {};
    }
    return dir / (character + std::string(kInventorySuffix));
}

fs::path EQFileParser::RealEstatePath(const fs::path& dir, const std::string& character) {
    if (!IsSafeCharacterName(character)) {
        return {};
    }
    return dir / (character + std::string(kRealEstateSuffix));
}

fs::path EQFileParser::GuildBankPath(const fs::path& dir, const std::string& character) {
    if (!IsSafeCharacterName(character)) {
        return {};
    }
    return dir / (character + std::string(kGuildBankSuffix));
}

std::vector<InventoryEntry> EQFileParser::ParseRealEstateDump(const fs::path& path) {
    std::vector<InventoryEntry> entries;
    ColumnMap columns;
    const auto rows = ReadTable(path, columns);
    const int plotCol = columns.Find({"realestatename", "address"});
    const int whereCol = columns.Find({"realestatelocation", "location"});
    const int nameCol = columns.Find({"itemname", "item", "name"});
    const int idCol = columns.Find({"id", "itemid"});
    const int countCol = columns.Find({"count", "quantity", "qty"});
    const int statusCol = columns.Find({"status"});
    if (nameCol < 0 || idCol < 0) {
        return entries;
    }
    for (const auto& parts : rows) {
        // Placed items are decorations in the house; only crate/stored items can be used.
        if (Lower(Cell(parts, statusCol)) == "placed") {
            continue;
        }
        InventoryEntry entry;
        entry.name = Cell(parts, nameCol);
        entry.itemId = ParseIntOr(Cell(parts, idCol), 0);
        if (entry.itemId <= 0 || entry.name.empty()) {
            continue;
        }
        entry.count = std::max(1, ParseIntOr(Cell(parts, countCol), 1));
        entry.bucket = InventoryBucket::RealEstate;
        // RealEstateName is the full path ("Zone, 102 Street, House, Storage Crate");
        // RealEstateLocation is only the kind of place ("Plot", "Player House", "Neighborhood").
        entry.location = Cell(parts, plotCol);
        if (entry.location.empty()) {
            entry.location = Cell(parts, whereCol);
        }
        if (entry.location.empty()) {
            entry.location = "Real estate";
        }
        // Identical rows (two of the same item in one crate) become one stack.
        const auto same = std::find_if(entries.begin(), entries.end(), [&](const InventoryEntry& e) {
            return e.itemId == entry.itemId && e.location == entry.location;
        });
        if (same != entries.end()) {
            same->count += entry.count;
        } else {
            entries.push_back(std::move(entry));
        }
    }
    return entries;
}

std::vector<std::string> EQFileParser::FindRealEstateCharacters(const fs::path& dir, const std::string& character) {
    std::vector<std::string> names;
    const std::string server = ServerOf(character);
    for (const auto& file : ListFiles(dir)) {
        const std::string filename = file.filename().string();
        if (!EndsWith(filename, kRealEstateSuffix)) {
            continue;
        }
        const std::string name = filename.substr(0, filename.size() - kRealEstateSuffix.size());
        if (ServerOf(name) == server) {
            names.push_back(name);
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

void EQFileParser::AddRealEstate(CharacterState& state, const fs::path& dir) {
    // Several characters can list the same plot, so each (place, item) keeps the largest
    // count seen in any one file instead of adding them up.
    std::map<std::pair<std::string, int>, InventoryEntry> merged;
    for (const auto& name : FindRealEstateCharacters(dir, state.character)) {
        for (auto& entry : ParseRealEstateDump(RealEstatePath(dir, name))) {
            auto [it, inserted] = merged.try_emplace({entry.location, entry.itemId}, entry);
            if (!inserted) {
                it->second.count = std::max(it->second.count, entry.count);
            }
            if (inserted && name != state.character) {
                it->second.location += " (" + name.substr(0, name.rfind('_')) + ")";
            }
        }
        state.realEstateCharacters.push_back(name);
    }
    for (auto& [key, entry] : merged) {
        state.storage.push_back(std::move(entry));
    }
    state.hasRealEstate = !state.realEstateCharacters.empty();
}

std::vector<InventoryEntry> EQFileParser::ParseGuildBankDump(const fs::path& path, const std::string& character) {
    std::vector<InventoryEntry> entries;
    ColumnMap columns;
    const auto rows = ReadTable(path, columns);
    const int areaCol = columns.Find({"location", "area", "slot"});
    const int nameCol = columns.Find({"name", "itemname", "item"});
    const int idCol = columns.Find({"id", "itemid"});
    const int countCol = columns.Find({"count", "quantity", "qty"});
    const int permissionCol = columns.Find({"permission"});
    if (nameCol < 0 || idCol < 0) {
        return entries;
    }
    const std::string self = Lower(character.substr(0, character.find('_')));
    for (const auto& parts : rows) {
        // Permission says who may withdraw: "View Only" cannot be taken, and a character name
        // reserves the item for that person. Public items (and ones reserved for us) can be used.
        if (permissionCol >= 0) {
            const std::string permission = Lower(Cell(parts, permissionCol));
            const bool usable = permission == "public" || permission == "public if usable" ||
                                (!self.empty() && permission == self);
            if (!usable) {
                continue;
            }
        }
        InventoryEntry entry;
        entry.name = Cell(parts, nameCol);
        entry.itemId = ParseIntOr(Cell(parts, idCol), 0);
        if (entry.itemId <= 0 || entry.name.empty() || entry.name == "Empty") {
            continue;
        }
        entry.count = std::max(1, ParseIntOr(Cell(parts, countCol), 1));
        entry.bucket = InventoryBucket::GuildBank;
        const std::string area = Cell(parts, areaCol);
        entry.location = area.empty() ? "Guild bank" : "Guild bank - " + area;
        entries.push_back(std::move(entry));
    }
    return entries;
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
    if (StartsWith(location, "Hoard")) {
        return InventoryBucket::Hoard;
    }
    if (StartsWith(location, "Collection")) {
        return std::nullopt; // Collectibles, not tradeskill materials.
    }
    if (StartsWith(location, "General")) {
        return InventoryBucket::Inventory;
    }
    // Worn slots: "Charm" is the worn item, "Charm-Slot2" is an augment socketed in it.
    if (location.find("-Slot") != std::string::npos) {
        return std::nullopt;
    }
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

CharacterState EQFileParser::LoadCharacter(const fs::path& dir, const std::string& character,
                                           const std::vector<std::string>& altCharacters) {
    CharacterState state;
    if (!IsSafeCharacterName(character)) {
        return state;
    }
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
    AddRealEstate(state, dir);
    if (const fs::path guildBank = GuildBankPath(dir, character); fs::is_regular_file(guildBank, ec)) {
        auto banked = ParseGuildBankDump(guildBank, character);
        state.storage.insert(state.storage.end(), banked.begin(), banked.end());
        state.hasGuildBank = true;
    }
    std::vector<std::string> sortedAlts = altCharacters;
    std::sort(sortedAlts.begin(), sortedAlts.end());
    sortedAlts.erase(std::unique(sortedAlts.begin(), sortedAlts.end()), sortedAlts.end());
    for (const auto& alt : sortedAlts) {
        AddAltInventory(state, dir, alt);
    }
    state.RebuildHoldings();
    return state;
}

std::optional<LogEvent> EQFileParser::ParseLogLine(std::string_view line) {
    // Strip the "[Sun Dec 20 17:31:00 2026] " timestamp.
    if (!line.empty() && line.front() == '[') {
        const size_t close = line.find("] ");
        if (close == std::string_view::npos) {
            return std::nullopt;
        }
        line.remove_prefix(close + 2);
    }
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) {
        line.remove_suffix(1);
    }
    auto tail = [&](std::string_view prefix) -> std::optional<std::string> {
        if (!StartsWith(line, prefix)) {
            return std::nullopt;
        }
        std::string_view rest = line.substr(prefix.size());
        while (!rest.empty() && (rest.back() == '!' || rest.back() == '.' || rest.back() == ' ')) {
            rest.remove_suffix(1);
        }
        std::string name = Trim(rest);
        if (name.empty()) {
            return std::nullopt;
        }
        return name;
    };
    if (auto name = tail("You have learned the recipe ")) {
        return LogEvent{LogEvent::Kind::LearnedRecipe, std::move(*name)};
    }
    if (auto name = tail("You have fashioned the items together to create something new: ")) {
        return LogEvent{LogEvent::Kind::Fashioned, std::move(*name)};
    }
    if (StartsWith(line, "You have become better at ")) {
        // "<Skill>! (<value>)"
        const std::string_view rest = line.substr(26);
        const size_t bang = rest.rfind("! (");
        if (bang == std::string_view::npos || rest.back() != ')') {
            return std::nullopt;
        }
        const std::string_view digits = rest.substr(bang + 3, rest.size() - bang - 4);
        if (digits.empty() || !std::all_of(digits.begin(), digits.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
            return std::nullopt;
        }
        LogEvent event{LogEvent::Kind::SkillUp, Trim(rest.substr(0, bang))};
        event.count = ParseIntOr(digits, 0);
        if (event.name.empty() || event.count <= 0) {
            return std::nullopt;
        }
        return event;
    }
    if (auto rest = tail("You purchased ")) {
        // "<count> <item> from <merchant> for  <price>"; search from the end so item names
        // containing "from" or "for" still split correctly.
        const size_t forPos = rest->rfind(" for ");
        if (forPos == std::string::npos) {
            return std::nullopt;
        }
        const std::string head = rest->substr(0, forPos);
        const size_t fromPos = head.rfind(" from ");
        if (fromPos == std::string::npos) {
            return std::nullopt;
        }
        LogEvent event{LogEvent::Kind::Purchased, Trim(head.substr(0, fromPos))};
        event.merchant = Trim(head.substr(fromPos + 6));
        const size_t space = event.name.find(' ');
        if (space != std::string::npos && space > 0 &&
            std::all_of(event.name.begin(), event.name.begin() + static_cast<std::ptrdiff_t>(space),
                        [](unsigned char c) { return std::isdigit(c) != 0; })) {
            event.count = std::max(1, ParseIntOr(event.name.substr(0, space), 1));
            event.name = Trim(event.name.substr(space + 1));
        }
        // "20 platinum 9 gold 9 silver 8 copper"
        std::istringstream price(rest->substr(forPos + 5));
        std::int64_t amount = 0;
        std::string unit;
        while (price >> amount >> unit) {
            const std::string u = Lower(unit);
            const std::int64_t scale = StartsWith(u, "plat") ? 1000 : StartsWith(u, "gold") ? 100
                                     : StartsWith(u, "silver") ? 10 : StartsWith(u, "copper") ? 1 : 0;
            event.priceCp += amount * scale;
        }
        if (event.name.empty() || event.merchant.empty()) {
            return std::nullopt;
        }
        return event;
    }

    // "a Glowgem", "an Urticaceae", "3 Gigyn Eye", "some Roots" -> name and count.
    auto gained = [](LogEvent::Kind kind, std::string text) -> std::optional<LogEvent> {
        LogEvent event{kind, {}};
        for (const char* article : {"a ", "an ", "some "}) {
            if (StartsWith(text, article)) {
                text = text.substr(std::string_view(article).size());
                break;
            }
        }
        const size_t space = text.find(' ');
        if (space != std::string::npos && space > 0 &&
            std::all_of(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(space),
                        [](unsigned char c) { return std::isdigit(c) != 0; })) {
            event.count = std::max(1, ParseIntOr(text.substr(0, space), 1));
            text = text.substr(space + 1);
        }
        event.name = Trim(text);
        if (event.name.empty()) {
            return std::nullopt;
        }
        return event;
    };
    // "--You have looted 3 Gigyn Eye from a fledgling gigyn's corpse.--" (other players: "--Name has looted").
    if (StartsWith(line, "--You have looted ")) {
        std::string_view rest = line.substr(18);
        while (!rest.empty() && (rest.back() == '-' || rest.back() == '.' || rest.back() == ' ')) {
            rest.remove_suffix(1);
        }
        const size_t from = rest.rfind(" from ");
        if (from == std::string_view::npos) {
            return std::nullopt;
        }
        return gained(LogEvent::Kind::Looted, std::string(rest.substr(0, from)));
    }
    for (const char* prefix : {"You have scrounged up ", "You have luckily scrounged up "}) {
        if (auto rest = tail(prefix)) {
            return gained(LogEvent::Kind::Foraged, std::move(*rest));
        }
    }
    for (const char* prefix : {"You caught ", "You luckily caught "}) {
        if (auto rest = tail(prefix)) {
            return gained(LogEvent::Kind::Fished, std::move(*rest));
        }
    }
    if (auto rest = tail("You picked up ")) {
        return gained(LogEvent::Kind::PickedUp, std::move(*rest));
    }
    return std::nullopt;
}

fs::path EQFileParser::LogPath(const fs::path& eqDir, const std::string& character) {
    if (!IsSafeCharacterName(character)) {
        return {};
    }
    return eqDir / "Logs" / ("eqlog_" + character + ".txt");
}

void EqLogWatcher::Start(const fs::path& path) {
    path_ = path;
    partial_.clear();
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    offset_ = ec ? 0 : size;
    lastCheck_ = std::chrono::steady_clock::now();
}

void EqLogWatcher::Stop() {
    path_.clear();
    partial_.clear();
    offset_ = 0;
}

std::vector<LogEvent> EqLogWatcher::Poll(double intervalSeconds) {
    std::vector<LogEvent> events;
    if (path_.empty()) {
        return events;
    }
    const auto now = std::chrono::steady_clock::now();
    const std::chrono::duration<double> elapsed = now - lastCheck_;
    if (elapsed.count() < intervalSeconds) {
        return events;
    }
    lastCheck_ = now;
    std::error_code ec;
    const auto size = fs::file_size(path_, ec);
    if (ec) {
        return events;
    }
    if (size < offset_) {
        // The log was deleted or archived and started over.
        offset_ = 0;
        partial_.clear();
    }
    if (size == offset_) {
        return events;
    }
    // Two seconds of play is a few lines; a bigger jump (a new log file, or the PC waking from
    // sleep) only needs its recent end.
    constexpr std::uintmax_t kMaxRead = 256u * 1024u;
    if (size - offset_ > kMaxRead) {
        offset_ = size - kMaxRead;
        partial_.clear();
    }
    std::ifstream in(path_, std::ios::binary);
    if (!in) {
        return events;
    }
    in.seekg(static_cast<std::streamoff>(offset_));
    std::string chunk(static_cast<size_t>(size - offset_), '\0');
    in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
    chunk.resize(static_cast<size_t>(in.gcount()));
    offset_ += chunk.size();

    partial_ += chunk;
    size_t start = 0;
    while (true) {
        const size_t newline = partial_.find('\n', start);
        if (newline == std::string::npos) {
            break;
        }
        if (auto event = EQFileParser::ParseLogLine(std::string_view(partial_).substr(start, newline - start))) {
            events.push_back(std::move(*event));
        }
        start = newline + 1;
    }
    partial_.erase(0, start);
    if (partial_.size() > 64u * 1024u) {
        partial_.clear(); // Not a chat log line; don't keep growing.
    }
    return events;
}

void DumpFileWatcher::Watch(const fs::path& dir, const std::string& character,
                            const std::vector<std::string>& altCharacters) {
    dir_ = dir;
    character_ = character;
    alts_ = altCharacters;
    times_ = Snapshot();
    pending_.clear();
    hasPending_ = false;
    lastCheck_ = std::chrono::steady_clock::now();
}

void DumpFileWatcher::Clear() {
    dir_.clear();
    character_.clear();
    alts_.clear();
    times_.clear();
    pending_.clear();
    hasPending_ = false;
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
        hasPending_ = false;
        return false;
    }
    if (!hasPending_ || current != pending_) {
        // Still being written (or just changed): look again next interval.
        pending_ = std::move(current);
        hasPending_ = true;
        return false;
    }
    times_ = std::move(current);
    pending_.clear();
    hasPending_ = false;
    return true;
}

DumpFileWatcher::Stamps DumpFileWatcher::Snapshot() const {
    // Every watched file is "<Name>_<server>-<something>.txt" for this server, so one listing
    // with that pattern finds them all; the OS does the filtering and returns the times and
    // sizes without opening any file.
    const std::string server = EQFileParser::ServerOf(character_);
    const std::string pattern = server.empty() ? character_ + "-*.txt" : "*_" + server + "-*.txt";
    const std::string ownPrefix = character_ + "-";
    std::set<std::string> altInventories;
    for (const auto& alt : alts_) {
        altInventories.insert(alt + std::string(kInventorySuffix));
    }
    auto watched = [&](const std::string& filename) {
        if (StartsWith(filename, ownPrefix)) {
            return EndsWith(filename, kRecipeSuffix) || EndsWith(filename, kInventorySuffix) ||
                   EndsWith(filename, kGuildBankSuffix) || EndsWith(filename, kRealEstateSuffix);
        }
        return EndsWith(filename, kRealEstateSuffix) || altInventories.count(filename) > 0;
    };

    Stamps stamps;
    if (dir_.empty()) {
        return stamps;
    }
#ifdef _WIN32
    WIN32_FIND_DATAW data{};
    const std::wstring query = (dir_ / pattern).wstring();
    HANDLE find = FindFirstFileExW(query.c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr,
                                   FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE) {
        return stamps;
    }
    do {
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            continue;
        }
        const std::string filename = fs::path(data.cFileName).string();
        if (!watched(filename)) {
            continue;
        }
        const auto time = (static_cast<std::int64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) |
                          data.ftLastWriteTime.dwLowDateTime;
        const auto size = (static_cast<std::uintmax_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
        stamps[filename] = {time, size};
    } while (FindNextFileW(find, &data));
    FindClose(find);
#else
    (void)pattern;
    std::error_code ec;
    for (fs::directory_iterator it(dir_, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string filename = it->path().filename().string();
        if (!watched(filename) || !it->is_regular_file(ec)) {
            continue;
        }
        const auto time = it->last_write_time(ec);
        const auto size = it->file_size(ec);
        if (!ec) {
            stamps[filename] = {static_cast<std::int64_t>(time.time_since_epoch().count()), size};
        }
    }
#endif
    return stamps;
}

} // namespace eq
