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
    farm_mob TEXT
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

CREATE TABLE IF NOT EXISTS catalog_info (
    key TEXT PRIMARY KEY,
    value TEXT
);

CREATE INDEX IF NOT EXISTS idx_recipes_tradeskill ON recipes(tradeskill_id);
CREATE INDEX IF NOT EXISTS idx_vendors_zone ON vendors(zone_short_name);
CREATE INDEX IF NOT EXISTS idx_components_item ON recipe_components(item_id);
CREATE INDEX IF NOT EXISTS idx_recipes_output ON recipes(output_item_id);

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
    return Exec(kSchemaSql);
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
                          "farm_action, farm_zone, farm_mob) VALUES (?, ?, ?, ?, ?, ?, ?, ?)");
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
        Statement st(db_, "INSERT OR REPLACE INTO vendor_items (vendor_id, item_id, price_cp) VALUES (?, ?, ?)");
        if (!st.Ok()) {
            return rollback("Prepare vendor_items failed");
        }
        for (const auto& o : data.value("vendor_items", nlohmann::json::array())) {
            st.Bind(1, JsonInt(o, "vendor_id", 0));
            st.Bind(2, JsonInt(o, "item_id", 0));
            st.Bind(3, JsonInt(o, "price_cp", 0));
            if (!st.Run()) {
                return rollback("Insert vendor item failed");
            }
        }
    }
    {
        Statement rec(db_, "INSERT OR REPLACE INTO recipes (recipe_id, tradeskill_id, name, trivial, container_name, "
                           "output_item_id, output_quantity, counts_toward_350, expansion, eqtc_item_id, "
                           "zam_recipe_id, recipe_book, freebie_npc, req_class, req_race, is_cultural, is_skipped, "
                           "is_bugged, notes) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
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
            rec.Bind(13, JsonString(r, "freebie_npc"));
            rec.Bind(14, JsonString(r, "req_class"));
            rec.Bind(15, JsonString(r, "req_race"));
            rec.Bind(16, JsonInt(r, "cultural", 0));
            rec.Bind(17, JsonInt(r, "skipped", 0));
            rec.Bind(18, JsonInt(r, "bugged", 0));
            rec.Bind(19, JsonString(r, "notes"));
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
                          "farm_zone, farm_mob FROM items");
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
        Statement st(db_, "SELECT vendor_id, item_id, price_cp FROM vendor_items");
        if (!st.Ok()) {
            return Fail("Load vendor items failed");
        }
        while (st.Step()) {
            VendorOffer o;
            o.vendorId = st.Int(0);
            o.itemId = st.Int(1);
            o.priceCp = st.Int64(2);
            out.offersByItem[o.itemId].push_back(o);
        }
    }
    {
        Statement st(db_, "SELECT recipe_id, tradeskill_id, name, trivial, container_name, output_item_id, "
                          "output_quantity, counts_toward_350, expansion, eqtc_item_id, zam_recipe_id, recipe_book, "
                          "freebie_npc, req_class, req_race, is_cultural, is_skipped, is_bugged, notes FROM recipes");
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
            r.eqtcItemId = st.Int(9);
            r.zamRecipeId = st.Int(10);
            r.recipeBook = st.Text(11);
            r.freebieNpc = st.Text(12);
            r.reqClass = st.Text(13);
            r.reqRace = st.Text(14);
            r.isCultural = st.Int(15) != 0;
            r.isSkipped = st.Int(16) != 0;
            r.isBugged = st.Int(17) != 0;
            r.notes = st.Text(18);
            if (r.outputItemId > 0) {
                out.recipesByOutput[r.outputItemId].push_back(r.id);
            }
            out.recipeIdBySkillAndName.emplace(Catalog::SkillNameKey(r.tradeskillId, r.name), r.id);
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
        Statement st(db_, "SELECT value FROM catalog_info WHERE key = 'source'");
        if (st.Ok() && st.Step()) {
            out.source = st.Text(0);
        }
    }
    return true;
}

} // namespace eq
