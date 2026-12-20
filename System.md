# System Architecture & Implementation Spec: EQ Artisan's Prize Tracker (C++)

## 1. Project Overview
Build a native desktop C++20 application (Windows/Linux compatible) using **CMake**, **Dear ImGui** (docking branch with GLFW + OpenGL3 backend), **SQLite3**, and **nlohmann/json** (for data import/config).

The application parses a player's EverQuest `/outputfile recipes` and `/outputfile inventory` text dumps, compares them against a master SQLite database of qualifying Artisan's Prize recipes, calculates exact skill progression from 300 to 350 (or 200 to 250 for Fishing), checks current inventory across bags and banks, and generates vendor shopping lists with **Plane of Knowledge (PoK)** filtering and exact currency breakdowns.

---

## 2. EverQuest Tradeskill & Artisan's Prize Domain Rules

The engine must enforce these exact EverQuest rules:

### A. Tradeskill Progression Table (Post-Cap 300–350 / 200–250)
Once a character reaches the base skill cap (`200` for Fishing, `300` for all other skills) and purchases the **New Tanaan Crafting Mastery** AA ranks, skill points above the base cap are earned strictly by learning new qualifying recipes:

| Tradeskill | Base Cap | Max Cap | Recipes Per Skill Point | Total Recipes for +50 | Class/Race Restriction |
| :--- | :---: | :---: | :---: | :---: | :--- |
| **Fishing** | 200 | 250 | **2** | 100 | Universal |
| **Brewing** | 300 | 350 | **6** | 300 | Universal |
| **Alchemy** | 300 | 350 | **11** | 550 | Shaman only |
| **Poisonmaking** | 300 | 350 | **11** | 550 | Rogue only |
| **Baking** | 300 | 350 | **14** | 700 | Universal |
| **Tinkering** | 300 | 350 | **16** | 800 | Gnome only |
| **Fletching** | 300 | 350 | **18** | 900 | Universal |
| **Jewelcrafting** | 300 | 350 | **26** | 1,300 | Universal |
| **Blacksmithing** | 300 | 350 | **39** | 1,950 | Universal |
| **Pottery** | 300 | 350 | **40** | 2,000 | Universal |
| **Tailoring** | 300 | 350 | **42** | 2,100 | Universal |
| **Research** | 300 | 350 | **51** | 2,550 | Universal |

### B. Qualifying Recipe Rules (What Counts Toward 350/250)
Not every recipe in EverQuest counts toward post-300/250 progression or shows up in `/outputfile recipes`. The database and parser must enforce:
1. **Minimum Trivial:** Recipe trivial must be **16 or higher** (`trivial >= 16`).
2. **Auto-Learned Only:** Only recipes that can be auto-learned upon a successful combine count (excludes recipes restricted to No-Fail/Auto-Scribe-only quest flags if marked non-counting).
3. **No Quest Containers:** Recipes performed inside temporary/quest-specific containers do not count toward the 350 cap (`is_quest_container == 0`).
4. **Artisan's Prize Max Threshold:**
   - The Artisan's Prize reaches maximum stats at **~420 total post-cap skill points** across all eligible tradeskills combined (out of 450 universal points, or up to 600 if the character has Alchemy, Poisonmaking, or Tinkering).
   - Track both individual skill caps (`350`/`250`) and the global `420`-point Artisan's Prize cap so the user knows when they can stop grinding expensive skills like Research or Tailoring.

### C. Sub-Combines & Recursive Crafting
Many EQ recipes require sub-combined components (e.g., *Unfired Ceramic Lining*, *Bonfire*, *Tanaan Smithing Hammer*, or *Studs/Boning*).
- **Toggleable Resolution Mode:**
  - **Direct Mode (Default):** Evaluates only the immediate components listed in the recipe.
  - **Recursive Sub-Combine Mode:** If a component is missing from inventory AND not sold by a vendor, check if that component itself is a craftable recipe. If so, expand its raw vendor/farmable ingredients and include the sub-combine recipe in the user's crafting queue (granting a bonus learned recipe if unknown!).

---

## 3. Core Functional Requirements

### A. In-Game File Ingestion & Auto-Reload
1. **EQ Directory Scanner:**
   - Detect all `<Character>_<Server>` profiles in the configured EverQuest folder.
   - Monitor file modification timestamps (`std::filesystem::last_write_time`) on a background timer (every 2 seconds) to auto-reload when the user runs `/outputfile` in-game.
2. **Supported Input Files:**
   - `<Char>_<Server>-<Tradeskill>-Recipes.txt` (Generated via `/outputfile recipes all` or `/outputfile recipes <skill>`).
     - Note: EQ outputs separate files per tradeskill (e.g., `Bob_Bristlebane-Baking-Recipes.txt`, `Bob_Bristlebane-Fishing-Recipes.txt`). Aggregate all matching files for the selected character.
   - `<Char>_<Server>-Inventory.txt` (Generated via `/outputfile inventory`).
     - Columns: `Location | Name | ID | Count | Slots`.
     - Sum `Count` across `General`, `Bank`, `SharedBank`, and bag slots (`-Slot1` through `-Slot10+`).
     - Exclude items in `Held` or `Corp` if flagged, and provide a checkbox to `[x] Include Shared Bank`.

### B. SQLite3 Database Schema (`eq_tradeskills.db`)

```sql
PRAGMA foreign_keys = ON;

CREATE TABLE tradeskills (
    id INTEGER PRIMARY KEY,
    name TEXT UNIQUE NOT NULL,
    base_cap INTEGER NOT NULL,          -- 200 for Fishing, 300 for all others
    max_cap INTEGER NOT NULL,           -- 250 for Fishing, 350 for all others
    recipes_per_point INTEGER NOT NULL, -- Exact table values from Section 2A
    is_restricted BOOLEAN DEFAULT 0     -- 1 for Alchemy, Poisonmaking, Tinkering
);

CREATE TABLE items (
    item_id INTEGER PRIMARY KEY,
    name TEXT NOT NULL,
    is_vendor_sold BOOLEAN DEFAULT 0,
    base_cost_cp INTEGER DEFAULT 0,     -- Base price in copper (1 PP = 1000 CP, 1 GP = 100 CP, 1 SP = 10 CP)
    is_craftable BOOLEAN DEFAULT 0      -- True if produced by another recipe (sub-combine)
);

CREATE TABLE vendors (
    vendor_id INTEGER PRIMARY KEY,
    name TEXT NOT NULL,
    zone_short_name TEXT NOT NULL,      -- e.g., 'poknowledge'
    zone_full_name TEXT NOT NULL,       -- e.g., 'Plane of Knowledge'
    loc_y REAL,
    loc_x REAL,
    loc_z REAL,
    notes TEXT                          -- e.g., 'Eastern Trade Building, 2nd Floor'
);

CREATE TABLE vendor_items (
    vendor_id INTEGER,
    item_id INTEGER,
    PRIMARY KEY (vendor_id, item_id),
    FOREIGN KEY (vendor_id) REFERENCES vendors(vendor_id),
    FOREIGN KEY (item_id) REFERENCES items(item_id)
);

CREATE TABLE recipes (
    recipe_id INTEGER PRIMARY KEY,
    tradeskill_id INTEGER NOT NULL,
    name TEXT NOT NULL,
    trivial INTEGER NOT NULL,
    container_name TEXT NOT NULL,       -- e.g., 'Forge', 'Oven', 'Brew Barrel', 'Loom', 'Tacklebox'
    output_item_id INTEGER,             -- Item produced (for sub-combine resolution)
    output_quantity INTEGER DEFAULT 1,
    counts_toward_350 BOOLEAN DEFAULT 1,-- 1 if trivial >= 16 and non-quest container
    FOREIGN KEY (tradeskill_id) REFERENCES tradeskills(id)
);

CREATE TABLE recipe_components (
    recipe_id INTEGER NOT NULL,
    item_id INTEGER NOT NULL,
    quantity_required INTEGER NOT NULL,
    is_returned BOOLEAN DEFAULT 0,      -- 1 if tool/mold/file returned on success & failure
    PRIMARY KEY (recipe_id, item_id, is_returned),
    FOREIGN KEY (recipe_id) REFERENCES recipes(recipe_id),
    FOREIGN KEY (item_id) REFERENCES items(item_id)
);

CREATE INDEX idx_recipes_tradeskill ON recipes(tradeskill_id, counts_toward_350);
CREATE INDEX idx_vendors_zone ON vendors(zone_short_name);
```

### C. Seed Data for `tradeskills` Table
Include this exact SQL seed block in `scripts/seed_db.py` and `DatabaseManager::InitializeSchema()`:

```sql
INSERT OR IGNORE INTO tradeskills (id, name, base_cap, max_cap, recipes_per_point, is_restricted) VALUES
(1,  'Fishing',       200, 250, 2,  0),
(2,  'Brewing',       300, 350, 6,  0),
(3,  'Alchemy',       300, 350, 11, 1),
(4,  'Poisonmaking',  300, 350, 11, 1),
(5,  'Baking',        300, 350, 14, 0),
(6,  'Tinkering',     300, 350, 16, 1),
(7,  'Fletching',     300, 350, 18, 0),
(8,  'Jewelcrafting', 300, 350, 26, 0),
(9,  'Blacksmithing', 300, 350, 39, 0),
(10, 'Pottery',       300, 350, 40, 0),
(11, 'Tailoring',     300, 350, 42, 0),
(12, 'Research',      300, 350, 51, 0);
```

### D. Filtering & Calculation Engine (`RecipeEngine`)
1. **Skill & Recipe Deficit Calculation:**
   - `KnownCount` = Number of recipes in `<Char>_<Server>-<Skill>-Recipes.txt` that match `counts_toward_350 == 1`.
   - `CurrentPostCapPoints` = `min(50, KnownCount / recipes_per_point)`
   - `EffectiveSkill` = `base_cap + CurrentPostCapPoints` (e.g., `300 + 22 = 322`).
   - `RecipesToNextPoint` = `recipes_per_point - (KnownCount % recipes_per_point)` (0 if `CurrentPostCapPoints == 50`).
   - `RecipesToMaxCap` = `max(0, (50 * recipes_per_point) - KnownCount)`.
2. **"Have Materials" Filter (`filter_have_materials`):**
   - Evaluates every unknown qualifying recipe.
   - For each component in `recipe_components`:
     - If `is_returned == 1`: requires `InventoryCount(item_id) >= 1`.
     - If `is_returned == 0`: requires `InventoryCount(item_id) >= quantity_required`.
   - **Batch Reservation Mode (Optional Toggle):** When selecting multiple recipes in the queue, optionally deducts reserved inventory items sequentially so the user doesn't falsely think 1 piece of meat can craft 5 different recipes.
3. **"Plane of Knowledge Vendor Only" Filter (`filter_pok_only`):**
   - Checks every component of an unknown recipe:
     - Component is satisfied if `InventoryCount(item_id) >= required` **OR** `ExistsVendorInZone(item_id, "poknowledge")`.
   - **PoK Only** also restricts shopping lists to `poknowledge` vendors; there is no separate strict mode.
4. **Vendor Shopping List & Cost Aggregator:**
   - Given all checked/queued recipes:
     - Sum total needed quantity per `item_id` (for `is_returned == 1`, max required across all selected recipes is `1`).
     - Subtract current `InventoryCount(item_id)` to compute `BuyQty`.
     - Resolve best vendor per item:
