#include "db/DatabaseManager.hpp"

#include <algorithm>
#include <fstream>
#include <optional>

#include <nlohmann/json.hpp>
#include <sqlite3.h>

#include "core/TextUtil.hpp"

namespace eq {

namespace {

// Must match SCHEMA_SQL in scripts/seed_db.py.
constexpr const char* kSchemaSql = R"SQL(
CREATE TABLE IF NOT EXISTS tradeskills (
    id INTEGER PRIMARY KEY,
    name TEXT NOT NULL UNIQUE,
    base_cap INTEGER NOT NULL DEFAULT 300,
    max_cap INTEGER NOT NULL DEFAULT 350,
    recipes_per_point INTEGER NOT NULL,
    is_restricted BOOLEAN DEFAULT 0
);

CREATE TABLE IF NOT EXISTS items (
    item_id INTEGER PRIMARY KEY,
    name TEXT NOT NULL,
    is_vendor_sold BOOLEAN DEFAULT 0,
    base_cost_cp INTEGER DEFAULT 0,
    is_craftable BOOLEAN DEFAULT 0,
    farm_action TEXT,
    farm_zone TEXT,
    farm_mob TEXT,
    zam_item_id INTEGER DEFAULT 0,
    eqtc_item_id INTEGER DEFAULT 0,
    no_trade INTEGER DEFAULT 0
);

CREATE TABLE IF NOT EXISTS vendors (
    vendor_id INTEGER PRIMARY KEY AUTOINCREMENT,
    name TEXT NOT NULL,
    zone_short_name TEXT NOT NULL,
    zone_full_name TEXT,
    loc_y REAL,
    loc_x REAL,
    loc_z REAL,
    notes TEXT
);

CREATE TABLE IF NOT EXISTS vendor_items (
    vendor_id INTEGER NOT NULL,
    item_id INTEGER NOT NULL,
    price_cp INTEGER DEFAULT 0,
    is_free BOOLEAN DEFAULT 0,
    is_limited BOOLEAN DEFAULT 0,
    PRIMARY KEY (vendor_id, item_id),
    FOREIGN KEY (vendor_id) REFERENCES vendors(vendor_id),
    FOREIGN KEY (item_id) REFERENCES items(item_id)
);

CREATE TABLE IF NOT EXISTS recipes (
    recipe_id INTEGER PRIMARY KEY,
    tradeskill_id INTEGER NOT NULL,
    name TEXT NOT NULL,
    trivial INTEGER,
    container_name TEXT,
    output_item_id INTEGER,
    output_quantity INTEGER DEFAULT 1,
    counts_toward_350 BOOLEAN DEFAULT 1,
    expansion TEXT,
    eqtc_item_id INTEGER DEFAULT 0,
    zam_recipe_id INTEGER DEFAULT 0,
    recipe_book TEXT,
    scribe_item_id INTEGER DEFAULT 0,
    freebie_npc TEXT,
    req_class TEXT,
    req_race TEXT,
    is_cultural BOOLEAN DEFAULT 0,
    is_skipped BOOLEAN DEFAULT 0,
    is_bugged BOOLEAN DEFAULT 0,
    notes TEXT,
    FOREIGN KEY (tradeskill_id) REFERENCES tradeskills(id)
);

CREATE TABLE IF NOT EXISTS recipe_components (
    recipe_id INTEGER NOT NULL,
    item_id INTEGER NOT NULL,
    quantity_required INTEGER NOT NULL DEFAULT 1,
    is_returned BOOLEAN DEFAULT 0,
    sub_recipe_id INTEGER DEFAULT 0,
    PRIMARY KEY (recipe_id, item_id),
    FOREIGN KEY (recipe_id) REFERENCES recipes(recipe_id),
    FOREIGN KEY (item_id) REFERENCES items(item_id)
);

CREATE TABLE IF NOT EXISTS item_conversions (
    target_item_id INTEGER NOT NULL,
    source_item_id INTEGER NOT NULL,
    source_quantity INTEGER NOT NULL DEFAULT 1,
    target_quantity INTEGER NOT NULL DEFAULT 1,
    PRIMARY KEY (target_item_id, source_item_id)
);

CREATE TABLE IF NOT EXISTS enchantments (
    enchant_id INTEGER PRIMARY KEY,
    output_item_id INTEGER NOT NULL UNIQUE,
    name TEXT NOT NULL,
    spell_name TEXT NOT NULL,
    output_quantity INTEGER NOT NULL DEFAULT 1,
    FOREIGN KEY (output_item_id) REFERENCES items(item_id)
);

CREATE TABLE IF NOT EXISTS enchantment_components (
    enchant_id INTEGER NOT NULL,
    item_id INTEGER NOT NULL,
    quantity_required INTEGER NOT NULL DEFAULT 1,
    PRIMARY KEY (enchant_id, item_id),
    FOREIGN KEY (enchant_id) REFERENCES enchantments(enchant_id),
    FOREIGN KEY (item_id) REFERENCES items(item_id)
);

CREATE TABLE IF NOT EXISTS catalog_info (
    key TEXT PRIMARY KEY,
    value TEXT
);

CREATE TABLE IF NOT EXISTS container_drops (
    drop_item_id INTEGER NOT NULL,
    container_item_id INTEGER NOT NULL,
    expansion TEXT,
    tier TEXT,
    PRIMARY KEY (drop_item_id, container_item_id)
);

CREATE TABLE IF NOT EXISTS container_results (
    container_item_id INTEGER NOT NULL,
    result_item_id INTEGER NOT NULL,
    result_name TEXT NOT NULL,
    expansion TEXT,
    tier TEXT,
    kind TEXT,
    stats_json TEXT,
    PRIMARY KEY (container_item_id, result_item_id)
);

CREATE INDEX IF NOT EXISTS idx_recipes_tradeskill ON recipes(tradeskill_id);
CREATE INDEX IF NOT EXISTS idx_vendors_zone ON vendors(zone_short_name);
CREATE INDEX IF NOT EXISTS idx_components_item ON recipe_components(item_id);
CREATE INDEX IF NOT EXISTS idx_recipes_output ON recipes(output_item_id);
CREATE INDEX IF NOT EXISTS idx_container_drops_container ON container_drops(container_item_id);
CREATE INDEX IF NOT EXISTS idx_container_results_container ON container_results(container_item_id);

INSERT OR IGNORE INTO tradeskills (id, name, base_cap, max_cap, recipes_per_point, is_restricted) VALUES
(1, 'Fishing', 200, 250, 2, 0),
(2, 'Brewing', 300, 350, 6, 0),
(3, 'Alchemy', 300, 350, 11, 1),
(4, 'Poisonmaking', 300, 350, 11, 1),
(5, 'Baking', 300, 350, 14, 0),
(6, 'Tinkering', 300, 350, 16, 1),
(7, 'Fletching', 300, 350, 18, 0),
(8, 'Jewelcrafting', 300, 350, 26, 0),
(9, 'Blacksmithing', 300, 350, 39, 0),
(10, 'Pottery', 300, 350, 40, 0),
(11, 'Tailoring', 300, 350, 42, 0),
(12, 'Research', 300, 350, 51, 0);
)SQL";

// Small RAII wrapper around a prepared statement.
class Statement {
public:
    Statement(sqlite3* db, const char* sql) {
        if (sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr) != SQLITE_OK) {
            stmt_ = nullptr;
        }
    }
    ~Statement() { sqlite3_finalize(stmt_); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    bool Ok() const { return stmt_ != nullptr; }
    bool Step() { return sqlite3_step(stmt_) == SQLITE_ROW; }
    bool Run() {
        const int rc = sqlite3_step(stmt_);
        sqlite3_reset(stmt_);
        sqlite3_clear_bindings(stmt_);
        return rc == SQLITE_DONE;
    }

    void Bind(int index, long long value) { sqlite3_bind_int64(stmt_, index, value); }
    void Bind(int index, const std::string& value) {
        sqlite3_bind_text(stmt_, index, value.c_str(), static_cast<int>(value.size()), SQLITE_TRANSIENT);
    }
    void BindOptional(int index, const std::optional<long long>& value) {
        if (value) {
            Bind(index, *value);
        } else {
            sqlite3_bind_null(stmt_, index);
        }
    }
    void BindOptional(int index, const std::optional<double>& value) {
        if (value) {
            sqlite3_bind_double(stmt_, index, *value);
        } else {
            sqlite3_bind_null(stmt_, index);
        }
    }

    bool IsNull(int col) const { return sqlite3_column_type(stmt_, col) == SQLITE_NULL; }
    int Int(int col) const { return sqlite3_column_int(stmt_, col); }
    long long Int64(int col) const { return sqlite3_column_int64(stmt_, col); }
    double Double(int col) const { return sqlite3_column_double(stmt_, col); }
    std::string Text(int col) const {
        const unsigned char* text = sqlite3_column_text(stmt_, col);
        return text ? std::string(reinterpret_cast<const char*>(text)) : std::string();
    }

private:
    sqlite3_stmt* stmt_ = nullptr;
};

std::string JsonString(const nlohmann::json& j, const char* key) {
    if (!j.contains(key) || j[key].is_null()) {
        return {};
    }
    return j[key].is_string() ? j[key].get<std::string>() : j[key].dump();
}

long long JsonInt(const nlohmann::json& j, const char* key, long long fallback) {
    if (!j.contains(key) || j[key].is_null()) {
        return fallback;
    }
    if (j[key].is_boolean()) {
        return j[key].get<bool>() ? 1 : 0;
    }
    if (j[key].is_number()) {
        return j[key].get<long long>();
    }
    return fallback;
}

std::string StatsText(const nlohmann::json& stats, const char* key) {
    if (!stats.contains(key) || stats[key].is_null()) {
        return {};
    }
    if (stats[key].is_string()) {
        return stats[key].get<std::string>();
    }
    if (stats[key].is_number_integer()) {
        return std::to_string(stats[key].get<int>());
    }
    if (stats[key].is_number_float()) {
        return stats[key].dump();
    }
    return {};
}

int StatsInt(const nlohmann::json& stats, const char* key) {
    if (!stats.contains(key) || !stats[key].is_number()) {
        return 0;
    }
    return stats[key].is_number_integer() ? stats[key].get<int>() : static_cast<int>(stats[key].get<double>());
}

ContainerItemStats ParseContainerStats(const std::string& json) {
    ContainerItemStats stats;
    const nlohmann::json parsed = nlohmann::json::parse(json, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return stats;
    }
    stats.valid = true;
    stats.flags = StatsText(parsed, "flags");
    stats.tierLabel = StatsText(parsed, "tier_label");
    stats.classes = StatsText(parsed, "classes");
    stats.races = StatsText(parsed, "races");
    stats.slots = StatsText(parsed, "slots");
    stats.skill = StatsText(parsed, "skill");
    stats.damage = StatsInt(parsed, "damage");
    stats.delay = StatsInt(parsed, "delay");
    stats.dmgBonus = StatsInt(parsed, "dmg_bonus");
    stats.ratio = StatsText(parsed, "ratio");
    stats.ac = StatsInt(parsed, "ac");
    stats.hp = StatsInt(parsed, "hp");
    stats.mana = StatsInt(parsed, "mana");
    stats.endurance = StatsInt(parsed, "endurance");
    constexpr const char* kAttrs[] = {"STR", "STA", "INT", "WIS", "AGI", "DEX", "CHA"};
    if (parsed.contains("attributes") && parsed["attributes"].is_object()) {
        for (const char* attr : kAttrs) {
            if (!parsed["attributes"].contains(attr) || !parsed["attributes"][attr].is_object()) {
                continue;
            }
            const auto& pair = parsed["attributes"][attr];
            const auto pairInt = [&](const char* key) {
                if (!pair.contains(key) || !pair[key].is_number()) {
                    return 0;
                }
                return pair[key].is_number_integer() ? pair[key].get<int>()
                                                    : static_cast<int>(pair[key].get<double>());
            };
            stats.attributes.push_back({attr, pairInt("base"), pairInt("heroic")});
        }
    }
    constexpr const char* kResists[] = {"Magic", "Fire", "Cold", "Disease", "Poison", "Corruption"};
    if (parsed.contains("resists") && parsed["resists"].is_object()) {
        for (const char* name : kResists) {
            if (!parsed["resists"].contains(name) || !parsed["resists"][name].is_number()) {
                continue;
            }
            const int value = parsed["resists"][name].is_number_integer()
                                  ? parsed["resists"][name].get<int>()
                                  : static_cast<int>(parsed["resists"][name].get<double>());
            stats.resists.emplace_back(name, value);
        }
    }
    stats.attack = StatsInt(parsed, "attack");
    stats.hpRegen = StatsInt(parsed, "hp_regen");
    stats.manaRegen = StatsInt(parsed, "mana_regen");
    stats.healAmount = StatsInt(parsed, "heal_amount");
    stats.spellDamage = StatsInt(parsed, "spell_damage");
    stats.clairvoyance = StatsInt(parsed, "clairvoyance");
    stats.effect = StatsText(parsed, "effect");
    stats.focus = StatsText(parsed, "focus");
    stats.augType = StatsText(parsed, "aug_type");
    if (parsed.contains("aug_slots") && parsed["aug_slots"].is_array()) {
        for (const auto& slot : parsed["aug_slots"]) {
            if (slot.is_string()) {
                stats.augSlots.push_back(slot.get<std::string>());
            }
        }
    }
    stats.size = StatsText(parsed, "size");
    stats.weight = StatsText(parsed, "weight");
    stats.reqLevel = StatsInt(parsed, "req_level");
    stats.info = StatsText(parsed, "info");
    return stats;
}

} // namespace

const Tradeskill* Catalog::FindTradeskill(int id) const {
    for (const auto& t : tradeskills) {
        if (t.id == id) {
            return &t;
        }
    }
    return nullptr;
}

const Tradeskill* Catalog::FindTradeskillByName(const std::string& name) const {
    const std::string wanted = NormalizeName(CanonicalSkillName(name));
    for (const auto& t : tradeskills) {
        if (NormalizeName(t.name) == wanted) {
            return &t;
        }
    }
    return nullptr;
}

const Item* Catalog::FindItem(int id) const {
    const auto it = items.find(id);
    return it == items.end() ? nullptr : &it->second;
}

const Recipe* Catalog::FindRecipe(int id) const {
    if (const auto it = recipes.find(id); it != recipes.end()) {
        return &it->second;
    }
    if (const auto it = enchantments.find(id); it != enchantments.end()) {
        return &it->second;
    }
    return nullptr;
}

std::string Catalog::ItemName(int id) const {
    const Item* item = FindItem(id);
    return item ? item->name : "Item " + std::to_string(id);
}

std::string Catalog::SkillNameKey(int tradeskillId, const std::string& recipeName) {
    return std::to_string(tradeskillId) + "|" + NormalizeName(recipeName);
}

DatabaseManager::~DatabaseManager() {
    Close();
}

bool DatabaseManager::Open(const std::filesystem::path& path) {
    Close();
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    const std::u8string u8 = path.u8string();
    const std::string utf8(reinterpret_cast<const char*>(u8.c_str()), u8.size());
    if (sqlite3_open(utf8.c_str(), &db_) != SQLITE_OK) {
        Fail("Could not open database " + utf8);
        sqlite3_close(db_);
        db_ = nullptr;
        return false;
    }
    return InitializeSchema();
}

void DatabaseManager::Close() {
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

bool DatabaseManager::Fail(const std::string& what) {
    lastError_ = what;
    if (db_) {
        lastError_ += ": ";
        lastError_ += sqlite3_errmsg(db_);
    }
    return false;
}

bool DatabaseManager::Exec(const char* sql) {
    char* message = nullptr;
    if (sqlite3_exec(db_, sql, nullptr, nullptr, &message) != SQLITE_OK) {
        lastError_ = message ? message : "SQL error";
        sqlite3_free(message);
        return false;
    }
    return true;
}

bool DatabaseManager::InitializeSchema() {
    if (!db_) {
        return Fail("Database is not open");
    }
    if (!Exec(kSchemaSql)) {
        return false;
    }
    // Upgrade databases built before zam_item_id, eqtc_item_id or no_trade existed on items.
    bool hasZamItemId = false;
    bool hasEqtcItemId = false;
    bool hasNoTrade = false;
    {
        Statement st(db_, "PRAGMA table_info(items)");
        while (st.Ok() && st.Step()) {
            if (st.Text(1) == "zam_item_id") {
                hasZamItemId = true;
            } else if (st.Text(1) == "eqtc_item_id") {
                hasEqtcItemId = true;
            } else if (st.Text(1) == "no_trade") {
                hasNoTrade = true;
            }
        }
    }
    if (!hasZamItemId && !Exec("ALTER TABLE items ADD COLUMN zam_item_id INTEGER DEFAULT 0")) {
        return false;
    }
    if (!hasEqtcItemId && !Exec("ALTER TABLE items ADD COLUMN eqtc_item_id INTEGER DEFAULT 0")) {
        return false;
    }
    if (!hasNoTrade && !Exec("ALTER TABLE items ADD COLUMN no_trade INTEGER DEFAULT 0")) {
        return false;
    }
    bool hasIsFree = false;
    bool hasIsLimited = false;
    {
        Statement st(db_, "PRAGMA table_info(vendor_items)");
        while (st.Ok() && st.Step()) {
            const std::string col = st.Text(1);
            if (col == "is_free") {
                hasIsFree = true;
            } else if (col == "is_limited") {
                hasIsLimited = true;
            }
        }
    }
    if (!hasIsFree && !Exec("ALTER TABLE vendor_items ADD COLUMN is_free BOOLEAN DEFAULT 0")) {
        return false;
    }
    if (!hasIsLimited && !Exec("ALTER TABLE vendor_items ADD COLUMN is_limited BOOLEAN DEFAULT 0")) {
        return false;
    }
    bool hasScribeItemId = false;
    {
        Statement st(db_, "PRAGMA table_info(recipes)");
        while (st.Ok() && st.Step()) {
            if (st.Text(1) == "scribe_item_id") {
                hasScribeItemId = true;
            }
        }
    }
    if (!hasScribeItemId && !Exec("ALTER TABLE recipes ADD COLUMN scribe_item_id INTEGER DEFAULT 0")) {
        return false;
    }
    return true;
}

int DatabaseManager::CountRecipes() {
    if (!db_) {
        return 0;
    }
    Statement st(db_, "SELECT COUNT(*) FROM recipes");
    return st.Ok() && st.Step() ? st.Int(0) : 0;
}

bool DatabaseManager::ImportSeedJson(const std::filesystem::path& jsonPath) {
    if (!db_) {
        return Fail("Database is not open");
    }
    std::ifstream in(jsonPath, std::ios::binary);
    if (!in) {
        lastError_ = "Could not read " + jsonPath.string();
        return false;
    }
    const nlohmann::json data = nlohmann::json::parse(in, nullptr, false);
    if (data.is_discarded() || !data.is_object()) {
        lastError_ = "Seed file is not valid JSON: " + jsonPath.string();
        return false;
    }

    std::unordered_map<std::string, int> skillIds;
    for (const auto& t : LoadTradeskills()) {
        skillIds[NormalizeName(t.name)] = t.id;
    }

    if (!Exec("BEGIN TRANSACTION")) {
        return false;
    }
    auto rollback = [this](const std::string& what) {
        const std::string message = what + (lastError_.empty() ? "" : ": " + lastError_);
        Exec("ROLLBACK");
        lastError_ = message;
        return false;
    };

    {
        Statement st(db_, "INSERT OR REPLACE INTO items (item_id, name, is_vendor_sold, base_cost_cp, is_craftable, "
                          "farm_action, farm_zone, farm_mob, zam_item_id) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)");
        if (!st.Ok()) {
            return rollback("Prepare items failed");
        }
        for (const auto& item : data.value("items", nlohmann::json::array())) {
            st.Bind(1, JsonInt(item, "id", 0));
            st.Bind(2, JsonString(item, "name"));
            st.Bind(3, JsonInt(item, "vendor_sold", 0));
            st.Bind(4, JsonInt(item, "cost_cp", 0));
            st.Bind(5, JsonInt(item, "craftable", 0));
            st.Bind(6, JsonString(item, "farm_action"));
            st.Bind(7, JsonString(item, "farm_zone"));
            st.Bind(8, JsonString(item, "farm_mob"));
            st.Bind(9, JsonInt(item, "zam_item_id", 0));
            if (!st.Run()) {
                return rollback("Insert item failed");
            }
        }
    }
    {
        Statement st(db_, "INSERT OR REPLACE INTO vendors (vendor_id, name, zone_short_name, zone_full_name, "
                          "loc_y, loc_x, loc_z, notes) VALUES (?, ?, ?, ?, ?, ?, ?, ?)");
        if (!st.Ok()) {
            return rollback("Prepare vendors failed");
        }
        for (const auto& v : data.value("vendors", nlohmann::json::array())) {
            st.Bind(1, JsonInt(v, "id", 0));
            st.Bind(2, JsonString(v, "name"));
            st.Bind(3, JsonString(v, "zone_short"));
            st.Bind(4, JsonString(v, "zone_full"));
            const bool hasLoc = v.contains("loc") && v["loc"].is_array() && v["loc"].size() == 3;
            for (int i = 0; i < 3; ++i) {
                st.BindOptional(5 + i, hasLoc ? std::optional<double>(v["loc"][static_cast<size_t>(i)].get<double>())
                                              : std::nullopt);
            }
            st.Bind(8, JsonString(v, "notes"));
            if (!st.Run()) {
                return rollback("Insert vendor failed");
            }
        }
    }
    {
        Statement st(db_, "INSERT OR REPLACE INTO vendor_items (vendor_id, item_id, price_cp, is_free, is_limited) "
                          "VALUES (?, ?, ?, ?, ?)");
        if (!st.Ok()) {
            return rollback("Prepare vendor_items failed");
        }
        for (const auto& o : data.value("vendor_items", nlohmann::json::array())) {
            st.Bind(1, JsonInt(o, "vendor_id", 0));
            st.Bind(2, JsonInt(o, "item_id", 0));
            st.Bind(3, JsonInt(o, "price_cp", 0));
            st.Bind(4, JsonInt(o, "is_free", 0));
            st.Bind(5, JsonInt(o, "is_limited", 0));
            if (!st.Run()) {
                return rollback("Insert vendor item failed");
            }
        }
    }
    {
        Statement rec(db_, "INSERT OR REPLACE INTO recipes (recipe_id, tradeskill_id, name, trivial, container_name, "
                           "output_item_id, output_quantity, counts_toward_350, expansion, eqtc_item_id, "
                           "zam_recipe_id, recipe_book, scribe_item_id, freebie_npc, req_class, req_race, "
                           "is_cultural, is_skipped, is_bugged, notes) "
                           "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
        Statement comp(db_, "INSERT OR REPLACE INTO recipe_components (recipe_id, item_id, quantity_required, "
                            "is_returned, sub_recipe_id) VALUES (?, ?, ?, ?, ?)");
        if (!rec.Ok() || !comp.Ok()) {
            return rollback("Prepare recipes failed");
        }
        for (const auto& r : data.value("recipes", nlohmann::json::array())) {
            const std::string skill = NormalizeName(CanonicalSkillName(JsonString(r, "tradeskill")));
            const auto skillIt = skillIds.find(skill);
            if (skillIt == skillIds.end()) {
                lastError_.clear();
                return rollback("Unknown tradeskill '" + JsonString(r, "tradeskill") + "' in seed file");
            }
            const long long id = JsonInt(r, "id", 0);
            const bool hasTrivial = r.contains("trivial") && r["trivial"].is_number();
            const long long trivial = hasTrivial ? r["trivial"].get<long long>() : -1;
            const bool defaultCounts = !hasTrivial || trivial >= kMinQualifyingTrivial;
            rec.Bind(1, id);
            rec.Bind(2, skillIt->second);
            rec.Bind(3, JsonString(r, "name"));
            rec.BindOptional(4, hasTrivial ? std::optional<long long>(trivial) : std::nullopt);
            rec.Bind(5, JsonString(r, "container"));
            rec.Bind(6, JsonInt(r, "output_item_id", 0));
            rec.Bind(7, JsonInt(r, "yield", 1));
            rec.Bind(8, JsonInt(r, "counts", defaultCounts ? 1 : 0));
            rec.Bind(9, JsonString(r, "expansion"));
            rec.Bind(10, JsonInt(r, "eqtc_item_id", 0));
            rec.Bind(11, JsonInt(r, "zam_recipe_id", 0));
            rec.Bind(12, JsonString(r, "recipe_book"));
            rec.Bind(13, JsonInt(r, "scribe_item_id", 0));
            rec.Bind(14, JsonString(r, "freebie_npc"));
            rec.Bind(15, JsonString(r, "req_class"));
            rec.Bind(16, JsonString(r, "req_race"));
            rec.Bind(17, JsonInt(r, "cultural", 0));
            rec.Bind(18, JsonInt(r, "skipped", 0));
            rec.Bind(19, JsonInt(r, "bugged", 0));
            rec.Bind(20, JsonString(r, "notes"));
            if (!rec.Run()) {
                return rollback("Insert recipe failed");
            }
            for (const auto& c : r.value("components", nlohmann::json::array())) {
                comp.Bind(1, id);
                comp.Bind(2, JsonInt(c, "item_id", 0));
                comp.Bind(3, JsonInt(c, "qty", 1));
                comp.Bind(4, JsonInt(c, "returned", 0));
                comp.Bind(5, JsonInt(c, "sub_recipe_id", 0));
                if (!comp.Run()) {
                    return rollback("Insert component failed");
                }
            }
        }
    }
    {
        Statement st(db_, "INSERT OR REPLACE INTO item_conversions (target_item_id, source_item_id, "
                          "source_quantity, target_quantity) VALUES (?, ?, ?, ?)");
        if (!st.Ok()) {
            return rollback("Prepare conversions failed");
        }
        for (const auto& c : data.value("conversions", nlohmann::json::array())) {
            st.Bind(1, JsonInt(c, "target_item_id", 0));
            st.Bind(2, JsonInt(c, "source_item_id", 0));
            st.Bind(3, JsonInt(c, "source_qty", 1));
            st.Bind(4, JsonInt(c, "target_qty", 1));
            if (!st.Run()) {
                return rollback("Insert conversion failed");
            }
        }
    }
    {
        Statement enchSt(db_, "INSERT OR REPLACE INTO enchantments "
                              "(enchant_id, output_item_id, name, spell_name, output_quantity) VALUES (?, ?, ?, ?, ?)");
        Statement compSt(db_, "INSERT OR REPLACE INTO enchantment_components "
                              "(enchant_id, item_id, quantity_required) VALUES (?, ?, ?)");
        if (!enchSt.Ok() || !compSt.Ok()) {
            return rollback("Prepare enchantments failed");
        }
        for (const auto& e : data.value("enchantments", nlohmann::json::array())) {
            const long long outId = JsonInt(e, "output_item_id", 0);
            const long long enchId = JsonInt(e, "id", -outId);
            const std::string name = JsonString(e, "name");
            const std::string spell = JsonString(e, "spell_name");
            enchSt.Bind(1, enchId);
            enchSt.Bind(2, outId);
            enchSt.Bind(3, name);
            enchSt.Bind(4, spell.empty() ? name : spell);
            enchSt.Bind(5, JsonInt(e, "yield", 1));
            if (!enchSt.Run()) {
                return rollback("Insert enchantment failed");
            }
            for (const auto& comp : e.value("components", nlohmann::json::array())) {
                compSt.Bind(1, enchId);
                compSt.Bind(2, JsonInt(comp, "item_id", 0));
                compSt.Bind(3, JsonInt(comp, "qty", 1));
                if (!compSt.Run()) {
                    return rollback("Insert enchantment component failed");
                }
            }
        }
    }
    {
        Statement st(db_, "INSERT OR REPLACE INTO catalog_info (key, value) VALUES ('source', ?)");
        if (!st.Ok()) {
            return rollback("Prepare catalog_info failed");
        }
        st.Bind(1, "seed:" + jsonPath.filename().string());
        if (!st.Run()) {
            return rollback("Insert catalog_info failed");
        }
    }
    return Exec("COMMIT");
}

std::vector<Tradeskill> DatabaseManager::LoadTradeskills() {
    std::vector<Tradeskill> out;
    if (!db_) {
        return out;
    }
    Statement st(db_, "SELECT id, name, base_cap, max_cap, recipes_per_point, is_restricted "
                      "FROM tradeskills ORDER BY id");
    while (st.Ok() && st.Step()) {
        Tradeskill t;
        t.id = st.Int(0);
        t.name = st.Text(1);
        t.baseCap = st.Int(2);
        t.maxCap = st.Int(3);
        t.recipesPerPoint = st.Int(4);
        t.isRestricted = st.Int(5) != 0;
        out.push_back(std::move(t));
    }
    return out;
}

bool DatabaseManager::LoadCatalog(Catalog& out) {
    out = Catalog{};
    if (!db_) {
        return Fail("Database is not open");
    }
    out.tradeskills = LoadTradeskills();

    {
        Statement st(db_, "SELECT item_id, name, is_vendor_sold, base_cost_cp, is_craftable, farm_action, "
                          "farm_zone, farm_mob, COALESCE(zam_item_id, 0), COALESCE(eqtc_item_id, 0), "
                          "COALESCE(no_trade, 0) FROM items");
        if (!st.Ok()) {
            return Fail("Load items failed");
        }
        while (st.Step()) {
            Item item;
            item.id = st.Int(0);
            item.name = st.Text(1);
            item.isVendorSold = st.Int(2) != 0;
            item.baseCostCp = st.Int64(3);
            item.isCraftable = st.Int(4) != 0;
            item.farmAction = st.Text(5);
            item.farmZone = st.Text(6);
            item.farmMob = st.Text(7);
            item.zamItemId = st.Int(8);
            item.eqtcItemId = st.Int(9);
            item.noTrade = st.Int(10) != 0;
            out.items.emplace(item.id, std::move(item));
        }
    }
    {
        Statement st(db_, "SELECT vendor_id, name, zone_short_name, zone_full_name, loc_y, loc_x, loc_z, notes "
                          "FROM vendors");
        if (!st.Ok()) {
            return Fail("Load vendors failed");
        }
        while (st.Step()) {
            Vendor v;
            v.id = st.Int(0);
            v.name = st.Text(1);
            v.zoneShortName = st.Text(2);
            v.zoneFullName = st.Text(3);
            v.hasLoc = !st.IsNull(4);
            v.locY = st.Double(4);
            v.locX = st.Double(5);
            v.locZ = st.Double(6);
            v.notes = st.Text(7);
            out.vendors.emplace(v.id, std::move(v));
        }
    }
    {
        Statement st(db_, "SELECT vendor_id, item_id, price_cp, COALESCE(is_free, 0), COALESCE(is_limited, 0) "
                          "FROM vendor_items");
        if (!st.Ok()) {
            return Fail("Load vendor items failed");
        }
        while (st.Step()) {
            VendorOffer o;
            o.vendorId = st.Int(0);
            o.itemId = st.Int(1);
            o.priceCp = st.Int64(2);
            o.isFree = st.Int(3) != 0;
            o.isLimited = st.Int(4) != 0;
            out.offersByItem[o.itemId].push_back(o);
        }
    }
    {
        Statement st(db_, "SELECT recipe_id, tradeskill_id, name, trivial, container_name, output_item_id, "
                          "output_quantity, counts_toward_350, expansion, eqtc_item_id, zam_recipe_id, recipe_book, "
                          "COALESCE(scribe_item_id, 0), freebie_npc, req_class, req_race, is_cultural, is_skipped, "
                          "is_bugged, notes FROM recipes");
        if (!st.Ok()) {
            return Fail("Load recipes failed");
        }
        while (st.Step()) {
            Recipe r;
            r.id = st.Int(0);
            r.tradeskillId = st.Int(1);
            r.name = st.Text(2);
            r.trivial = st.IsNull(3) ? -1 : st.Int(3);
            r.container = st.Text(4);
            r.outputItemId = st.Int(5);
            r.outputQuantity = std::max(1, st.Int(6));
            r.countsToward350 = st.Int(7) != 0;
            r.expansion = st.Text(8);
            if (r.expansion.empty()) {
                r.expansion = kExpansionNotSet;
            }
            r.eqtcItemId = st.Int(9);
            r.zamRecipeId = st.Int(10);
            r.recipeBook = st.Text(11);
            r.scribeItemId = st.Int(12);
            r.freebieNpc = st.Text(13);
            r.reqClass = st.Text(14);
            r.reqRace = st.Text(15);
            r.isCultural = st.Int(16) != 0;
            r.isSkipped = st.Int(17) != 0;
            r.isBugged = st.Int(18) != 0;
            r.notes = st.Text(19);
            if (r.outputItemId > 0) {
                out.recipesByOutput[r.outputItemId].push_back(r.id);
            }
            if (IsPlaceholderRecipeId(r.id)) {
                out.placeholderRecipeIdBySkillAndName.emplace(Catalog::SkillNameKey(r.tradeskillId, r.name), r.id);
            }
            out.recipes.emplace(r.id, std::move(r));
        }
    }
    {
        Statement st(db_, "SELECT c.recipe_id, c.item_id, c.quantity_required, c.is_returned, c.sub_recipe_id, "
                          "COALESCE(i.name, '') FROM recipe_components c LEFT JOIN items i ON i.item_id = c.item_id "
                          "ORDER BY c.recipe_id, c.item_id");
        if (!st.Ok()) {
            return Fail("Load components failed");
        }
        while (st.Step()) {
            const int recipeId = st.Int(0);
            auto it = out.recipes.find(recipeId);
            if (it == out.recipes.end()) {
                continue;
            }
            RecipeComponent c;
            c.itemId = st.Int(1);
            c.quantity = std::max(1, st.Int(2));
            c.isReturned = st.Int(3) != 0;
            c.subRecipeId = st.Int(4);
            c.itemName = st.Text(5);
            if (c.itemName.empty()) {
                c.itemName = "Item " + std::to_string(c.itemId);
            }
            out.recipesUsingItem[c.itemId].push_back(recipeId);
            it->second.components.push_back(std::move(c));
        }
    }
    {
        Statement st(db_, "SELECT target_item_id, source_item_id, source_quantity, target_quantity "
                          "FROM item_conversions");
        if (!st.Ok()) {
            return Fail("Load conversions failed");
        }
        while (st.Step()) {
            ItemConversion c;
            c.targetItemId = st.Int(0);
            c.sourceItemId = st.Int(1);
            c.sourceQuantity = std::max(1, st.Int(2));
            c.targetQuantity = std::max(1, st.Int(3));
            out.conversionsByTarget[c.targetItemId].push_back(c);
        }
    }
    {
        Statement st(db_, "SELECT enchant_id, output_item_id, name, spell_name, output_quantity FROM enchantments");
        if (st.Ok()) {
            while (st.Step()) {
                Recipe r;
                r.id = st.Int(0);
                r.tradeskillId = 0; // Non-counting caster spell/ability pseudo-skill.
                r.outputItemId = st.Int(1);
                r.name = st.Text(2);
                r.container = st.Text(3);
                r.outputQuantity = std::max(1, st.Int(4));
                r.trivial = -1;
                r.countsToward350 = false;
                r.expansion = kExpansionNotSet;
                if (r.outputItemId > 0) {
                    out.enchantmentByOutput[r.outputItemId] = r.id;
                }
                out.enchantments.emplace(r.id, std::move(r));
            }
        }
    }
    {
        Statement st(db_, "SELECT c.enchant_id, c.item_id, c.quantity_required, COALESCE(i.name, '') "
                          "FROM enchantment_components c LEFT JOIN items i ON i.item_id = c.item_id "
                          "ORDER BY c.enchant_id, c.item_id");
        if (st.Ok()) {
            while (st.Step()) {
                const int enchantId = st.Int(0);
                auto it = out.enchantments.find(enchantId);
                if (it == out.enchantments.end()) {
                    continue;
                }
                RecipeComponent c;
                c.itemId = st.Int(1);
                c.quantity = std::max(1, st.Int(2));
                c.itemName = st.Text(3);
                if (c.itemName.empty()) {
                    c.itemName = "Item " + std::to_string(c.itemId);
                }
                it->second.components.push_back(std::move(c));
            }
        }
    }
    // Refined/Honed enchants also use an Enchanter-only "Ability: Enchant ..." item. A player who cannot cast
    // makes the bar and hands it to an Enchanter, so give those enchants a twin without the Ability item.
    {
        constexpr int kHandOffIdOffset = 1000000; // Twin id = caster id - offset, so it never clashes.
        constexpr const char* kAbilityPrefix = "Ability: Enchant ";
        std::vector<Recipe> twins;
        for (const auto& [id, caster] : out.enchantments) {
            const auto isAbility = [&](const RecipeComponent& c) { return c.itemName.rfind(kAbilityPrefix, 0) == 0; };
            if (!std::any_of(caster.components.begin(), caster.components.end(), isAbility)) {
                continue;
            }
            Recipe twin = caster;
            twin.id = caster.id - kHandOffIdOffset;
            twin.enchanterHandOff = true;
            twin.container = "Enchanter (" + caster.container + ")";
            twin.components.erase(std::remove_if(twin.components.begin(), twin.components.end(), isAbility),
                                  twin.components.end());
            if (!twin.components.empty()) {
                twins.push_back(std::move(twin));
            }
        }
        for (Recipe& twin : twins) {
            out.enchantmentHandOffByOutput[twin.outputItemId] = twin.id;
            out.enchantments.emplace(twin.id, std::move(twin));
        }
    }
    {
        Statement st(db_, "SELECT drop_item_id, container_item_id FROM container_drops");
        if (st.Ok()) {
            while (st.Step()) {
                const int dropId = st.Int(0);
                const int containerId = st.Int(1);
                out.containersForDrop[dropId].push_back(containerId);
                out.dropsForContainer[containerId].push_back(dropId);
            }
        }
    }
    {
        Statement st(db_, "SELECT container_item_id, result_item_id, result_name, expansion, tier, kind, "
                          "stats_json FROM container_results ORDER BY CASE tier WHEN 'Group' THEN 0 ELSE 1 END, "
                          "result_name");
        if (st.Ok()) {
            while (st.Step()) {
                ContainerResult result;
                result.containerItemId = st.Int(0);
                result.resultItemId = st.Int(1);
                result.resultName = st.Text(2);
                result.expansion = st.Text(3);
                result.tier = st.Text(4);
                result.kind = st.Text(5);
                result.statsJson = st.Text(6);
                result.stats = ParseContainerStats(result.statsJson);
                out.containersForResult[result.resultItemId].push_back(result.containerItemId);
                out.resultsForContainer[result.containerItemId].push_back(std::move(result));
            }
        }
    }
    for (const auto& [id, item] : out.items) {
        const std::string key = NormalizeName(item.name);
        const auto it = out.lowestItemIdByNormalizedName.find(key);
        if (it == out.lowestItemIdByNormalizedName.end() || id < it->second) {
            out.lowestItemIdByNormalizedName[key] = id;
        }
    }
    for (auto& entry : out.containersForResult) {
        std::vector<int>& containers = entry.second;
        std::sort(containers.begin(), containers.end());
        containers.erase(std::unique(containers.begin(), containers.end()), containers.end());
    }
    for (const auto& [id, recipe] : out.recipes) {
        if (id > 0) {
            out.recipeIdsByNormalizedName[NormalizeName(recipe.name)].push_back(id);
        }
    }
    {
        Statement st(db_, "SELECT value FROM catalog_info WHERE key = 'source'");
        if (st.Ok() && st.Step()) {
            out.source = st.Text(0);
        }
    }
    return true;
}

} // namespace eq
