# System Architecture & Implementation Spec: EQ Artisan's Prize Tracker (C++)

## 1. Project Overview
Native desktop C++20 application (Windows primary, cross-platform core) built with **CMake**, **Dear ImGui** (docking + multi-viewport branch with GLFW + OpenGL3 backend), **SQLite3**, **nlohmann/json**, and **WinHTTP** (Windows update checks).

- **GitHub Repository:** [https://github.com/Neclub/EQArtisansPrizeTracker](https://github.com/Neclub/EQArtisansPrizeTracker)
- **User Guide Wiki:** [https://github.com/Neclub/EQArtisansPrizeTracker/wiki](https://github.com/Neclub/EQArtisansPrizeTracker/wiki)

The application parses a player's EverQuest `/outputfile recipes all` and `/outputfile inventory` text dumps, compares them against a bundled SQLite database of qualifying Artisan's Prize recipes, calculates exact skill progression from 300 to 350 (or 200 to 250 for Fishing), checks current inventory across bags, banks, tradeskill depot, and keyring, generates vendor shopping lists with **Plane of Knowledge (PoK)** filtering and `/waypoint` helpers, guides crafting step-by-step, and checks GitHub Releases for new installer builds.

---

## 2. EverQuest Tradeskill & Artisan's Prize Domain Rules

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
Not every recipe in EverQuest counts toward post-300/250 progression or shows up in `/outputfile recipes all`. The database and engine enforce:
1. **Minimum Trivial:** Recipe trivial must be **16 or higher** (`trivial >= 16`).
2. **Auto-Learned / Counting Only:** Only recipes flagged `counts_toward_350 == 1` count (excludes quest-specific containers and non-counting combines).
3. **Artisan's Prize Max Threshold:**
   - The Artisan's Prize reaches maximum stats at **420 total post-cap skill points** across all eligible tradeskills combined (out of 450 universal points, or up to 600 if the character has Alchemy, Poisonmaking, or Tinkering).
   - Both individual skill caps (`350`/`250`) and the global `420`-point Artisan's Prize cap are tracked so players know when they can stop grinding expensive skills like Research or Tailoring.

### C. Sub-Combines, Recipe Books & Freebie NPCs
- **Sub-Combine Modes:**
  - **Direct Mode (Default):** Evaluates only the immediate components listed in the recipe.
  - **Recursive Sub-Combine Mode:** If a component is missing from inventory AND not sold by a vendor, checks whether that component is produced by another recipe. If so, expands its raw vendor/farmable ingredients and adds the sub-combine step to the plan and crafting guide (earning a bonus learned recipe if unknown).
- **Recipe Books & Freebie NPCs:**
  - Recipes taught by scribable recipe books default to `Scribe book` status and stay off the crafting shopping list unless **Craft book recipes** is enabled.
  - Missing recipe books are aggregated across all eligible skills with vendor, zone, price, and owned-but-unscribed detection.

---

## 3. Core Data & Engine (`eq_core`)

### A. In-Game File Ingestion & Auto-Reload (`EQFileParser`, `DumpFileWatcher`)
1. **EQ Directory Scanner:**
   - Detects all `<Character>_<Server>` prefixes in the configured EverQuest folder.
   - Polls file modification timestamps (`std::filesystem::last_write_time`) every 2 seconds when **Auto-reload** is enabled, reloading automatically when `/outputfile` rewrites files in-game.
2. **Supported Input Files:**
   - `<Char>_<Server>-<Tradeskill>-Recipes.txt` (generated via `/outputfile recipes all`, which writes one file per tradeskill in a single command). All matching skill dumps for the selected character are aggregated.
   - `<Char>_<Server>-Inventory.txt` (generated via `/outputfile inventory`).
     - Classifies holdings into `Inventory` (`General` + worn/bag slots), `Bank`, `SharedBank`, `Depot` (tradeskill depot), and `Keyring` (`Equipment` keyring section for tools).
     - Excludes `Held` (cursor) and empty slots, with independent Settings toggles for `Bank`, `Shared bank`, `Depot`, and `Keyring tools`.

### B. SQLite3 Database Schema (`data/eq_tradeskills.db`)
Managed by `DatabaseManager` and `scripts/seed_db.py`:

```sql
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
    base_cost_cp INTEGER DEFAULT 0,     -- Base price in copper (1 PP = 1000 CP)
    is_craftable BOOLEAN DEFAULT 0,
    farm_action TEXT,
    farm_zone TEXT,
    farm_mob TEXT
);

CREATE TABLE IF NOT EXISTS vendors (
    vendor_id INTEGER PRIMARY KEY AUTOINCREMENT,
    name TEXT NOT NULL,
    zone_short_name TEXT NOT NULL,      -- e.g., 'poknowledge'
    zone_full_name TEXT,                -- e.g., 'Plane of Knowledge'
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
    is_returned BOOLEAN DEFAULT 0,      -- 1 if tool/mold returned after combine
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
```

If `data/eq_tradeskills.db` is missing or empty on launch, the app falls back to importing `data/seed_sample.json`.

### C. Filtering & Calculation Engine (`RecipeEngine`)
1. **Skill & Recipe Deficit Calculation:**
   - `KnownCount` = Learned recipes for the skill where `Qualifies(recipe)` is true.
   - `RecipesForPoints(k)` = recipes needed to own `k` post-cap points:
     - **Linear skills:** `k * recipes_per_point`.
     - **Front-loaded skills** (Blacksmithing, Pottery, Tailoring; `kProgressionCurves` in `Tradeskill.hpp`): the first 12 points share one block evenly, and each later point costs a fixed late rate (28.5 / 21 / 16.6), reaching 350 at 1,939 / 2,014 / 2,078 recipes. These are estimates tuned to observed in-game skill; Daybreak only confirmed that Smithing is front loaded.
   - `PostCapPoints` = largest `k <= 50` with `RecipesForPoints(k) <= KnownCount`.
   - `EffectiveSkill` = `base_cap + PostCapPoints`.
   - `RecipesToNextPoint` = `RecipesForPoints(PostCapPoints + 1) - KnownCount` (`0` when maxed).
   - `RecipesToMaxCap` = `max(0, RecipesForPoints(50) - KnownCount)`.
2. **Filters & Selection:**
   - **Have Materials Only:** Requires owned stock (`>= 1` for returned tools, `>= quantity_required` for consumables).
   - **PoK Only:** Requires every missing component to be sold by a vendor in `poknowledge`, and restricts shopping list vendor selection to `poknowledge`.
   - **Batch Reservation:** Reserves owned stock across queued recipes so a single stack is never double-counted.
   - **`+1 Skill Point` Selector:** Automatically queues the cheapest unknown recipes (craftable-now first, then lowest vendor cost) needed to earn the next post-cap point in the selected skill.
3. **Plan & Shopping Aggregator:**
   - Resolves owned pulls (`Bank`, `Depot`), vendor purchases (`Shopping` grouped by zone and vendor with base copper totals and `/waypoint` coordinates), non-vendor items (`Missing` with farm action/zone/mob), and unscribed `Books`.
   - Generates ordered multi-step `CraftGuide` pages for queued recipes, deduplicating returned tools and sub-combines learned along the way.

---

## 4. UI Architecture (`MainWindow` & `Theme`)

- **Top Toolbar:** Character selector, `Reload` button, `Auto-reload` toggle, recipe/component search bar, `Missing books` badge button, and `Settings` popup button.
- **Sliding Edge Panels:** Resizable panels anchored to viewport edges with thin toggle tabs:
  - **Dashboard (Left):** Global `420`-point Artisan's Prize counter, estimated augment strength, and per-skill progress bars.
  - **Results (Bottom):** Plan toggle (`Queue` vs `Visible unknown list`), total cost, and tabs for `Shopping` (clipboard copy, CSV export, `/waypoint` copy), `Bank`, `Depot`, `Missing`, `Books`, and `Queue`.
  - **Item Lookup (Right):** Instant item search showing `Made by` and `Used in` recipe tables.
- **Center Recipes Area:** Skill selector (`All tradeskills` or individual skill), Expansion / Trivial / Source filters, `Planning options` popup, and `Unknown` / `Known` / `Favorites` tables with EQTC and ZAM links.
- **Floating Windows & Modals:** Undockable multi-viewport `Crafting Guide` window (keyboard prev/next navigation), `Missing Recipe Books` window, `Buy these recipe books first` modal, and `Update available` modal.
- **Persistence:** User preferences, queue, favorites, and skipped recipes auto-save to `eq_artisan_tracker.json`; ImGui dock/window geometry saves to `imgui_layout_v3.ini`; CSV exports write to `exports/`.

---

## 5. GitHub Update Checker (`src/core/UpdateChecker.hpp/.cpp`)

- **Endpoint:** Queries `https://api.github.com/repos/Neclub/EQArtisansPrizeTracker/releases/latest` over HTTPS using **WinHTTP** on a background worker thread so rendering never blocks.
- **Version Comparison:** Compares the release `tag_name` (leading `v` stripped, numeric dot segments compared) against `EQ_APP_VERSION`, which CMake injects from `project(EQArtisansPrizeTracker VERSION ...)`. HTTP `404` (no releases published yet) is treated cleanly as `UpToDate`.
- **Startup & Manual Trigger:**
  - Runs automatically on startup when `checkForUpdates` (`true` by default in `eq_artisan_tracker.json`) is enabled.
  - **Settings -> Updates** displays the installed version, the **Check for updates on startup** checkbox, and a **Check now** button with inline status feedback.
- **Download & Install Flow:**
  - When a newer release is found, opens the **Update available** modal displaying the new version, current version, release notes (`body`), and link to the GitHub release page.
  - **Download and install** streams the attached `.msi` asset to `%TEMP%\EQArtisansPrizeTracker\<name>.msi` (via a `.part` file) with a live progress bar and `Cancel` button, launches `msiexec.exe /i "<path>"`, saves `eq_artisan_tracker.json`, and closes the app so the per-user MSI upgrade can replace the executable cleanly.
  - **Not now** dismisses the prompt for the current session.

---

## 6. Repository Layout, Build, Packaging & Releases

### A. Source Control & Exclusions
- Hosted at `https://github.com/Neclub/EQArtisansPrizeTracker` (`main` branch).
- **Documentation Split:** `README.md` provides a concise overview of what the app does and links to the GitHub Wiki, which holds the full 15-page user guide.
- **Ignored Paths (`.gitignore`):** `build/`, `dist/`, `exports/`, `data/*.tmp`, `data/*.before_fixes.db`, `data/eqtraders_cache/`, `eq_artisan_tracker.json`, `imgui_layout.ini`, `__pycache__/`, and `Project Design INFO/`.

### B. Build & Verification Commands
- **Build executable (`build\EQArtisansPrizeTracker.exe`):**
  ```bat
  build.bat
  ```
  Uses Visual Studio 2022 (`vcvars64.bat`), Ninja, CMake preset `release`, and static vcpkg (`x64-windows-static`).
- **Verification & Tests:**
  - `build\eq_verify.exe`: Validates dump parsing and recipe planning against sample character dumps.
  - `build\eq_verify_update.exe` (pass `--live` to also query GitHub): Validates semantic version comparison, release JSON parsing, and live GitHub API connectivity.
- **Data Maintenance Scripts (`scripts/`):** `import_recipe_catalog.py`, `fetch_eqtraders.py`, `fetch_book_prices.py`, `seed_db.py`, `verify_recipes.py`, and `make_icon.py`.

### C. Installer & Release Workflow
- **Package MSI (`dist\EQArtisansPrizeTracker-<version>.msi`):**
  ```bat
  package.bat
  ```
  Builds a per-user WiX v7 installer targeting `%LocalAppData%\Programs\EQ Artisan's Prize Tracker` (no admin rights required; preserves user config, layout, and exports across upgrades).
- **Publishing a New Release (triggers in-app update prompt for older builds):**
  1. Bump `VERSION` in `CMakeLists.txt` (and update `CHANGELOG.md`).
  2. Run `package.bat` to produce `dist\EQArtisansPrizeTracker-<version>.msi`.
  3. Publish on GitHub with the `.msi` attached:
     ```powershell
     gh release create v<version> dist\EQArtisansPrizeTracker-<version>.msi --title "v<version>" --notes "Release notes..."
     ```
