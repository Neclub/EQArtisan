# System Architecture & Implementation Spec: EQ Artisan (C++)

## 1. Project Overview
Native desktop C++20 application (Windows primary, cross-platform core) built with **CMake**, **Dear ImGui** (docking + multi-viewport branch with GLFW + OpenGL3 backend), **SQLite3**, **nlohmann/json**, and **WinHTTP** (Windows update checks).

- **GitHub Repository:** [https://github.com/Neclub/EQArtisan](https://github.com/Neclub/EQArtisan)
- **User Guide Wiki:** [https://github.com/Neclub/EQArtisan/wiki](https://github.com/Neclub/EQArtisan/wiki)

The application parses a player's EverQuest `/outputfile recipes all` and `/outputfile inventory` text dumps, compares learned recipes against a bundled SQLite database of qualifying Artisan's Prize recipes by recipe ID, calculates exact skill progression from 300 to 350 (or 200 to 250 for Fishing), checks current inventory across bags, banks, tradeskill depot, keyring, housing crates, the guild bank, and alts' inventories, follows the EverQuest chat log for learned recipes, combines, purchases, looted/foraged/fished items and skill-ups, generates vendor shopping lists with **Plane of Knowledge (PoK)** filtering and `/waypoint` helpers, guides crafting step-by-step (optionally grouped station by station, with saved named queues), and checks GitHub Releases for new installer builds.

---

## 2. EverQuest Tradeskill & Artisan's Prize Domain Rules

### A. Tradeskill Progression Table (Post-Cap 300–350 / 200–250)
Once a character reaches the base skill cap (`200` for Fishing, `300` for all other skills) and purchases the **New Tanaan Crafting Mastery** AA ranks, skill points above the base cap are earned strictly by learning new qualifying recipes:

| Tradeskill | Base Cap | Max Cap | Recipes Per Skill Point | Total Recipes for +50 | Class/Race Restriction |
| :--- | :---: | :---: | :---: | :---: | :--- |
| **Fishing** | 200 | 250 | **2** | 122 | Universal |
| **Brewing** | 300 | 350 | **6** | 302 | Universal |
| **Alchemy** | 300 | 350 | **11** | 562 | Shaman only |
| **Poisonmaking** | 300 | 350 | **11** | 543 | Rogue only |
| **Baking** | 300 | 350 | **14** | 698 | Universal |
| **Tinkering** | 300 | 350 | **16** | 791 | Gnome only |
| **Fletching** | 300 | 350 | **18** | 876 | Universal |
| **Jewelcrafting** | 300 | 350 | **26** | 1,279 | Universal |
| **Blacksmithing** | 300 | 350 | **39** | 1,939 | Universal |
| **Pottery** | 300 | 350 | **40** | 2,014 | Universal |
| **Tailoring** | 300 | 350 | **42** | 2,078 | Universal |
| **Research** | 300 | 350 | **51** | 2,570 | Universal |

`Recipes Per Skill Point` is the nominal rate stored in the database. `Total Recipes for +50` is the community-measured total (ShareCraft, EQRecipes and the Path to 350 spreadsheets agree) that the app actually uses.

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
  - **Recursive Sub-Combine Mode (on by default; can be turned off in Planning options):** If a component is missing from inventory AND not sold by a vendor, checks whether that component is produced by another recipe. If so, expands its raw vendor/farmable ingredients and adds the sub-combine step to the plan and crafting guide (earning a bonus learned recipe if unknown). Chains are followed up to `kMaxSubCombineDepth` = 10 levels (the deepest counting chain today is 7). A craftable item cut off by that limit sets `StepPart::depthLimited`, and `eq_verify` builds a guide for every counting recipe and fails if any part has it.
- **Recipe Books & Freebie NPCs:**
  - Recipes taught by scribable recipe books default to `Scribe book` status and stay off the crafting shopping list unless **Craft book recipes** is enabled.
  - Missing recipe books are aggregated across all eligible skills with vendor, zone, price, and owned-but-unscribed detection. **Mark scribed** on a row adds the book's recipes to `sessionLearned_` (same as recipes learned from the log), for books scribed after the last recipe dump; a fresh dump that lists those recipe IDs drops the manual copy.

---

## 3. Core Data & Engine (`eq_core`)

### A. In-Game File Ingestion & Auto-Reload (`EQFileParser`, `DumpFileWatcher`)
1. **EQ Directory Scanner:**
   - Detects all `<Character>_<Server>` prefixes in the configured EverQuest folder.
   - Polls every 2 seconds when **Auto-reload** is enabled, reloading automatically when `/outputfile` rewrites files in-game. Each check is one folder listing filtered by the OS to `*_<server>-*.txt` (`FindFirstFileExW`), taking write times and sizes from the listing without opening files. A change triggers a reload only once the files are unchanged on the next check, so a multi-file `/outputfile recipes all` (or a file still being written) causes one reload.
   - Live log (`EqLogWatcher`, **Watch log** toggle / `watchLog`): follows `Logs\eqlog_<Char>_<Server>.txt` from its size at start, reading only appended lines every 2 seconds. `EQFileParser::ParseLogLine` picks out `You have learned the recipe <Name>!`, `You have fashioned the items together to create something new: <Item>`, and `You have become better at <Skill>! (<N>)` (post-cap values become skill checks; see Section 4). A learned name is resolved by `RecipeEngine::ResolveLearnedRecipe` (unknown recipes only; queued/open recipe first) and appended to `CharacterState::learnedBySkill`; `MainWindow::sessionLearned_` re-applies these after each reload and drops any a fresh recipe dump already lists. `MainWindow::ApplyLearned` treats a recipe as already listed when the dump has the same recipe ID, or, for a placeholder catalog ID, when the dump already has that recipe name. Combines are counted in `MainWindow::sessionMade_` and shown on Crafting Guide steps. Purchases (`You purchased <N> <Item> from <Merchant> for  <price>.`) resolve to an item id (`RecipeEngine::ResolveItemByName`, shopping-list items first), go into `MainWindow::sessionPurchases_`, and are added to `CharacterState::inventory` as "Bought (EverQuest log)" stacks so the plan shrinks; after a reload they are re-added unless the inventory dump's write time is later than the purchase. Gained items work the same way through `MainWindow::sessionGains_` (`SessionGain`, stacks labelled "Looted / Foraged / Fished / Picked up (EverQuest log)"): `--You have looted <a|an|N> <Item> from <X>.--` (only `--You have looted`; `--<Name> has looted` is another player), `You have [luckily] scrounged up <Item>.`, `You [luckily] caught <Item>!`, and `You picked up <Item>.`. A leading `a` / `an` / `some` / count is stripped; `ResolveItemByName` prefers shopping and Missing-list items, and names the catalog doesn't know are skipped.
2. **Supported Input Files:**
   - `<Char>_<Server>-<Tradeskill>-Recipes.txt` (generated via `/outputfile recipes all`, which writes one file per tradeskill in a single command). All matching skill dumps for the selected character are aggregated. Each dump row is `recipe id`, tab, `recipe name`. AP mode marks a catalog recipe learned when that dump ID is in the catalog. If the dump ID is missing, the name is used only for catalog recipes whose game ID is still unknown (`recipe_id >= 800,000,000`, `IsPlaceholderRecipeId`). Recipes with a real catalog ID stay unknown unless that ID appears in the dump. The log line `You have learned the recipe <Name>!` still resolves by name (`ResolveLearnedRecipe`), because the log has no recipe ID.
   - `<Char>_<Server>-Inventory.txt` (generated via `/outputfile inventory`).
     - Classifies holdings into `Inventory` (`General` + worn/bag slots), `Bank`, `SharedBank`, `Hoard` (Dragon's Hoard), `Depot` (tradeskill depot), and `Keyring` (`Equipment` keyring section for tools).
     - Excludes `Held` (cursor), empty slots, `Collection-Depot` items, and augments socketed in worn gear (`Charm-Slot2`), with independent Settings toggles for `Bank`, `Shared bank`, `Dragon's Hoard`, `Depot`, and `Keyring tools`.
     - Alt inventories: Settings lists other same-server characters with an `-Inventory.txt`; ticked alts (`extraInventoryCharacters`) are loaded by `EQFileParser::AddAltInventory` (Inventory/Bank/Depot only) into `CharacterState::altStacksById`/`ItemHoldings::alt`. `TakeFromPools` uses this stock last, the plan gets an `Alts` pull list (`PullLine::where`), and `DumpFileWatcher` also watches the alts' files.
     - Housing and guild bank: `ParseRealEstateDump` (`-RealEstate.txt` from every same-server character via `AddRealEstate`, placed items skipped, a plot seen in two files counted once) and `ParseGuildBankDump` (`-GuildBank.txt`, columns found by header name; only `Public`, `Public If Usable` or the character's own `Permission` counts) fill `CharacterState::storage` with `RealEstate` / `GuildBank` buckets. Pool order is own storage, then real estate (`includeRealEstate`), then alts, then guild bank (`includeGuildBank`, off by default); pulls go to `Plan::storage` (**Housing & guild** tab).
     - No Trade items (`items.no_trade`, `Item::noTrade`): `RecipeEngine::UsableHoldings` drops their alt and guild bank copies, so `Available`, `PoolAvailable` and `TakeFromPools` never count them. The character's own storage and housing crates still count. `Holdings` keeps the raw counts, and Item Lookup, the Tools tooltip and the Crafting Guide tooltip say those copies cannot be moved. Items with no known flag are treated as tradeable. The rule applies to everything built on those functions: plans, craft status, `SelectCraftableSet`, `CountInventoryRuns` (**Max**), `UsesOwnedDrop`, sub-recipe choice and `Tools` owned counts. Flags follow normal live-server rules: Heirloom items that are also No Trade are skipped, Attunable items count as tradeable, and Firiona Vie's looser rules are not modeled.

### B. SQLite3 Database Schema (`data/eq_tradeskills.db`)
Managed by `DatabaseManager` and `scripts/seed_db.py`. `DatabaseManager::InitializeSchema` adds newer columns, such as `items.no_trade`, to older databases:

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
    farm_mob TEXT,
    zam_item_id INTEGER DEFAULT 0,      -- >0 direct ZAM id, <0 (-item_id) verified Lucy id, 0 name search
    eqtc_item_id INTEGER DEFAULT 0,     -- EQ Traders item number (not the in-game id); 0 = use EQTC name search
    no_trade INTEGER DEFAULT 0          -- 1 = No Trade: alt and guild bank copies are not usable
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
    is_free BOOLEAN DEFAULT 0,          -- 1 when vendor sells the item for 0 Money ("Free")
    is_limited BOOLEAN DEFAULT 0,       -- 1 when vendor starts with finite stock per server/zone reset
    PRIMARY KEY (vendor_id, item_id),
    FOREIGN KEY (vendor_id) REFERENCES vendors(vendor_id),
    FOREIGN KEY (item_id) REFERENCES items(item_id)
);

CREATE TABLE IF NOT EXISTS recipes (
    recipe_id INTEGER PRIMARY KEY,           -- Game recipe ID. Unknown game IDs use 800,000,000 + EQ Traders number.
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
    scribe_item_id INTEGER DEFAULT 0,   -- Item id of the recipe book that teaches this recipe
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

CREATE TABLE IF NOT EXISTS enchantments (
    enchant_id INTEGER PRIMARY KEY,     -- negative (-output_item_id); never counted toward 350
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

-- Night of Shadows to Favors of Fortune: slot-specific group/raid drops (e.g. Gilded Belt Buckle) and the
-- crafted containers they go in for the No Skill empowering combine (e.g. Forlorn Belt of the Acrobat).
-- Written by scripts/fetch_container_drops.py from EQ Traders' No Skill Armor/Gear/Weapons pages.
CREATE TABLE IF NOT EXISTS container_drops (
    drop_item_id INTEGER NOT NULL,
    container_item_id INTEGER NOT NULL,
    expansion TEXT,
    tier TEXT,                          -- 'Group' or 'Raid'
    PRIMARY KEY (drop_item_id, container_item_id)
);

-- Finished weapon, augment, jewelry, or range idol a Night of Shadows to Favors of Fortune container becomes.
-- Written by scripts/fetch_container_results.py from the No Skill Weapon/Gear pages, with
-- item IDs and stats from EQResource.
CREATE TABLE IF NOT EXISTS container_results (
    container_item_id INTEGER NOT NULL,
    result_item_id INTEGER NOT NULL,
    result_name TEXT NOT NULL,
    expansion TEXT,
    tier TEXT,                          -- 'Group' or 'Raid'
    kind TEXT,                          -- Weapon, Augment, Ear, Ring, Necklace, Charm, or Range
    stats_json TEXT,                    -- EQResource item card fields
    PRIMARY KEY (container_item_id, result_item_id)
);
```

If `data/eq_tradeskills.db` is missing or empty on launch, the app tells the player to reinstall from the official installer. `data/seed_sample.json` is only used by `scripts/seed_db.py` when building a sample catalog.

### C. Filtering & Calculation Engine (`RecipeEngine`)
1. **Skill & Recipe Deficit Calculation:**
   - `RebuildKnown` marks catalog recipes learned from the character dump. A dump row matches by recipe ID. If that ID is not in the catalog, the name matches only a placeholder catalog recipe (`recipe_id >= 800,000,000`). Two catalog recipes that share a name stay distinct when both have real IDs.
   - `KnownCount` = Learned recipes for the skill where `Qualifies(recipe)` is true. Dump rows are identified by recipe ID; a name match is used only for placeholder catalog IDs. Recipes the catalog does not list still count, because EverQuest only dumps recipes that were learned.
   - `RecipesForPoints(k)` = recipes needed to own `k` post-cap points:
     - Every skill has a `recipesForMax` total in `kProgressionCurves` (`Tradeskill.hpp`), matching Section 2A. Skills missing from that table fall back to `k * recipes_per_point`.
     - **Evenly spread skills** (all but the three below): `ceil(k * recipesForMax / 50)`.
     - **Front-loaded skills** (Blacksmithing, Pottery, Tailoring): the first 12 points (13 for Tailoring) share one block evenly, and each later point costs a fixed late rate (28.5 / 21 / 15.5), reaching 350 at 1,939 / 2,014 / 2,078 recipes. These are estimates tuned to observed in-game skill (Blacksmithing 833 known = 311; Pottery 1,229 = 312 and 1,255 = 313; Tailoring 1,451 = 312 and 1,514 = 313); Daybreak only confirmed that Smithing is front loaded.
   - `PostCapPoints` = largest `k <= 50` with `RecipesForPoints(k) <= KnownCount`.
   - `EffectiveSkill` = `base_cap + PostCapPoints`.
   - `RecipesToNextPoint` = `RecipesForPoints(PostCapPoints + 1) - KnownCount` (`0` when maxed).
   - `RecipesToMaxCap` = `max(0, RecipesForPoints(50) - KnownCount)`.
2. **Filters & Selection:**
   - **Have Materials Only:** Requires owned stock (`>= 1` for returned tools, `>= quantity_required` for consumables).
   - **Uses My Drops:** Requires at least one non-vendor component (directly, via `item_conversions`, or via recursive sub-combines) to be owned by the character.
   - **Class and race:** Shaman-only and Rogue-only recipes follow `isShaman` / `isRogue`. `RecipeEngine::RaceAllows` checks `req_race`: Gnome-only recipes follow `isGnome`, and other race codes show only when `AppConfig::race` is empty ("Not set") or matches. Choosing Gnome as the race sets `isGnome`.
   - **PoK Only:** Requires every missing component to be sold by a vendor in `poknowledge`, and restricts shopping list vendor selection to `poknowledge`.
   - **Caster Enchantments (`canCastEnchant`):** Optionally includes Enchanter metal and clay spells (`enchantments` table) as non-counting `Enchant` sub-steps without changing tradeskill 350 progress. Refined/Honed enchants (their components include an `Ability: Enchant ...` item) also get an in-memory "Enchanter hand-off" twin (`Recipe::enchanterHandOff`, id = caster id - 1,000,000, built in `DatabaseManager`) used when `canCastEnchant` is off: it plans the Refined/Honed bar (Jewelcrafting, anyone) and a "Needs an Enchanter" step, without the Ability item. `RecipeEngine::EnchantmentFor` picks the cast or the hand-off.
   - **Alternate Sub-Recipes (`BestSubRecipe` & `preferredSubRecipes`):** Ranks competing sub-recipes per unit of output by fewest missing items, then lowest vendor cost, then catalog hint and trivial, while honoring per-item user pins saved in config.
   - **Batch Reservation:** Reserves owned stock across queued recipes so a single stack is never double-counted. Extra output from multi-yield sub-combines (`combines × yield − needed`) is kept and used by later components and queued recipes before planning another combine.
   - **`+1 Skill Point` & Craftable-Set Selectors:** `+1 Skill Point` queues the cheapest unknown recipes needed for the next post-cap point; `SelectCraftableSet` uses a trial undo journal to queue every conflict-free unknown recipe craftable right now from owned stock alone or owned stock plus vendor items.
3. **Plan & Shopping Aggregator:**
   - Resolves owned pulls (`Bank`, `Depot`), vendor purchases (`Shopping` grouped by zone and vendor with base copper totals and `/waypoint` coordinates), non-vendor items (`Missing` with farm action/zone/mob), and unscribed `Books`.
   - Generates ordered multi-step `CraftGuide` pages for queued recipes, deduplicating returned tools and sub-combines learned along the way. In the guide window, buy lines copy the vendor's `/waypoint` on click; when a guide has `Needs farming` status, clicking the orange `Needs farming` pill (`ui::PillButton`) opens a `Needs Farming` popup (`DrawFarmingPopup`) summing `StepPart::missing` per item across every step in the guide with owned counts, farm action/zone (mob and PoK route tooltip), EQTC item page link (`items.eqtc_item_id`, name search when unknown), and click-to-open in Item Lookup; each step and the header link the recipe to EQTC and ZAM and the finished item to EQResource (`items.eqresource.com/items.php?id=<item id>`); when `sessionMade_` reaches a step's combines, that step collapses once and the next unfinished step opens (`guideStepsDone_`, `guideStepToOpen_`). Hovering a Night of Shadows to Favors of Fortune weapon, shield, bow, gem-augment, jewelry, or range-idol container recipe name (guide header, step header, or tree node) shows the finished item card from `container_results`: Group and Raid versions when both exist, labeled as such, with EQResource stats (`stats_json`). The same cards appear on recipe-name hover in the Recipes lists when Settings > Shopping and display has **Show finished items in Recipes** on (`AppConfig::showRecipeResults`, off by default, saved). A **Steps / Tree** switch in the guide header (`AppConfig::guideTreeView`, saved) swaps the numbered steps for a nested ingredient tree (`DrawGuideTree` / `DrawGuideTreeNode`): each sub-combine opens under the component it makes, amounts are per combine, and each leaf is tagged and coloured by its source (owned, leftover, buy, craft, farm). The guide window can be made narrow: its top row, header, step details and ingredient table wrap, and everything below the top row scrolls as one area. A **Keep on top** checkbox (`AppConfig::guideOnTop`, saved; `ApplyGuideOnTop`) keeps the guide and its dropdowns above other windows, such as a windowed game.
   - Queue order (`MainWindow::QueueOrder`, shared by the plan and the guide): by tradeskill, trivial, then name. With **Group by container** (`groupByContainer`), `RecipeEngine::OrderByContainer` regroups it by station (`StationName` drops " (Placeable)"; no container last), keeping any recipe after a queued recipe that makes one of its components.

---

## 4. UI Architecture (`MainWindow` & `Theme`)

- **Source files:** `MainWindow` is one class (`src/ui/MainWindow.hpp`) whose member functions are split by feature. `MainWindow.cpp` holds setup, data/character loading, the log watcher, plan and row caches, `Draw`, the toolbar, edge panels and status bar. The rest: `MainWindowGuide.cpp` (Crafting Guide, Make/Max), `MainWindowRecipes.cpp` (recipe tables, Tools tab, Item Lookup), `MainWindowShopping.cpp` (Materials Needed panel, Shopping window, pull and Missing tabs), `MainWindowQueue.cpp` (queue for both modes, Queue tab, saved queues), `MainWindowSettings.cpp` (Settings, update prompt), `MainWindowBooks.cpp` (Missing Recipe Books) and `MainWindowDashboard.cpp` (Prize summary, skill table, skill checks). Helpers they share (`HelpMarker`, `SameLineIfFits`, `DateText`, `kRaces`, ...) are `inline` functions in `src/ui/MainWindowUtil.hpp` (namespace `eq::mwutil`).

- **Top Toolbar:** gold `EQ Artisan` title, `Crafting mode` / `AP mode` switch (Crafting first; `AppConfig::appMode` defaults to `Crafting`, and a saved choice is kept), character selector, `Reload` button, `Auto-reload` and `Watch log` toggles, recipe/component search bar, `Missing books` badge button (AP mode only; pulses for 5 seconds on character load via `MissingBooksPulsing` or until opened), and `Settings` popup button. Switching characters calls `AppConfig::SwitchCharacterProfile`, which saves the current character's class, race, enchant setting, queues, alt inventories, and skipped recipes, then restores the next character's profile. The search bar accepts `a, !b` / `a AND b`, `a OR b`, and `#id` (`ParseSearchQuery` in `TextUtil.hpp`). Typing updates a draft and commits to `cfg_.searchText` after 0.15 seconds idle, or immediately on Enter or the clear button. When the box has text, a red circle with a white X on the right (`DrawSearchClearButton`) clears the search and returns focus to the box. A term (or `#id`) also matches a container recipe when it matches a group/raid drop that goes in the container (`container_drops`, Night of Shadows to Favors of Fortune), so `Gilded Belt Buckle` lists the three Forlorn belt container recipes, or when it matches the finished Group/Raid item that a mapped weapon, augment, jewelry, or range-idol container becomes (`container_results`), so `Longsword of Mirrored Coins` lists **Forlorn Longsword**. Older expansions' generic ores are not mapped.
- **App Modes (`AppConfig::appMode`):**
  - **AP mode:** Finds unmade Artisan's Prize recipes. Lists only qualifying unknown recipes, plans one combine per queued recipe, scribes book recipes, and prunes queued recipes learned as sub-combines of other queued recipes. Learned status comes from the dump recipe ID, with a name fallback only for placeholder catalog IDs.
  - **Crafting mode (default):** General crafting. The `All recipes` tab lists every catalog recipe that passes the filters, known or not and whether or not it counts toward 350 (known ones carry a `learned` pill). Each queued recipe has a `Make` quantity (items wanted, default one combine's yield); plans and guides use `ceil(quantity / yield)` combines and scale ingredients to match. Book recipes are crafted, not scribed, and no queued recipe is pruned. The post-cap progress bar, `+1 Skill Point`, `Missing books`, book/freebie reminders and the Artisan's Prize total are hidden.
  - Each mode keeps its own queue (`queuedRecipes` for AP, `craftQueue` recipe id → quantity for Crafting); switching modes keeps both. **Clear queue** stores an undo snapshot for the active mode; **Undo clear** restores it until a later add or load.
- **Sliding Edge Panels:** Resizable panels anchored to viewport edges with thin toggle tabs:
  - **Dashboard (Left):** Global `420`-point Artisan's Prize counter, estimated augment strength, and per-skill progress bars. In AP mode the Tradeskills table has a `Game` column for skill checks (below).
  - **Materials Needed (Bottom):** Plan toggle (`Queue` vs `Visible unknown list`, `Visible list` in Crafting mode), total cost, and tabs for `Shopping` (gold while something must be bought; **Open shopping list** window, CSV export, `/waypoint` copy), `Bank`, `Depot`, `Alts` and `Housing & guild` (only when they have pulls), `Missing` (red while items have no vendor), `Books`, and `Queue`.
  - **Item Lookup (Right):** Instant item search showing `Made by` and `Used in` recipe tables. For a Night of Shadows to Favors of Fortune group/raid drop it also shows `Containers to make` (`RecipeEngine::ContainerRecipesForDrop`): the tradeskill recipes for every container the drop goes in, from `Catalog::containersForDrop`. For a finished Group/Raid weapon, augment, jewelry, or range idol it shows `Container to make` (`RecipeEngine::ContainerRecipesForResult`): the recipe for the empty container that becomes that item. A No Trade item shows a `No Trade` pill and how many alt or guild bank copies cannot be moved to this character.
- **Center Recipes Area:** Skill selector (`All tradeskills` or individual skill), Expansion (recipes with no recorded expansion load as `Not set`, listed last) / Trivial / Source filters, `Planning options` popup, and `Unknown` / `Known` / `Favorites` / `Recent` / `Tools` tables with EQTC and ZAM links. `Known` and `Tools` have inline name filters. Every column in those tables is sortable. Recipe-name hover shows components; with `showRecipeResults` on it also shows the finished Group/Raid weapon, augment, jewelry, or range-idol card for a mapped container. `Recent` is ordered by ShareCraft's frecency score (`RecentOrder` in `Config.hpp`); `Export CSV` saves the visible list (`RecipeEngine::UnknownCsv`). `Tools` (`RecipeEngine::Tools`) lists every returned component (`is_returned`) used by recipes of the selected skill and expansion that pass the class/race checks, most used first; items whose name matches a recipe container are left out. Each row shows owned copies, vendors ranked PoK first (then unlimited stock, no faction, cheapest), and the recipes that make it or its farm source. The owned-count tooltip notes when No Trade copies on alts or in the guild bank are left out.
- **Shopping list window (`DrawShoppingWindow`):** its own OS window (like the Crafting Guide) listing zone > merchant > items. Merchant rows are tree nodes that open only on the arrow, so clicking the name copies the merchant's `/waypoint`; tick boxes (`shoppingBought_`, per session, keyed by vendor and item) mark items bought and update the "bought / left" totals. **Keep on top** (`shoppingOnTop`) keeps the Shopping List above other windows, using the same `ApplyWindowOnTop` helper as the Crafting Guide.
- **Travel and vendor hints:** non-PoK zones on the Shopping/Missing tabs and Crafting Guide buy lines show a PoK route tooltip (`src/core/ZoneRoutes.hpp`, built from tested travel hops). Vendors whose notes say `Faction: ...` get a red `faction` pill (`Vendor::FactionRequirement`), and `BestOffer` ranks them after vendors without a faction requirement.
- **Skill checks (ROADMAP #25):** the Dashboard's `Game` cell opens a popup to type the real in-game skill; `MainWindow::SaveSkillReading` stores a `SkillReading` (character, skill, actual, known count, time, `fromLog`, `pending`) in `AppConfig::skillReadings` (newest 500, `RecordSkillReading` in `Config.hpp`). The cell is green when `ComputeProgress` gives the same skill at the reading's known count, orange with the difference otherwise. Log skill-ups past the base cap are saved as `pending`, because recipe books teach recipes without a log line; `ConfirmPendingSkillReadings` gives them the fresh known count once a recipe dump for that skill written after the skill-up loads (an older pending reading for the same skill is replaced). The **Skill checks** window lists every reading with the curve's estimate and `KnownRangeForSkill` (the known counts the curve links to that skill), and copies them as a tab-separated table for tuning `kProgressionCurves`.
- **Settings window:** a fixed-size popup centred on the main window, with categories on the left (`General`, `Storage`, `Alt inventories`, `Shopping and display`, `Updates`) and the selected category's options on the right (`settingsPage_`). **Shopping and display** includes **Show finished items in Recipes** (`showRecipeResults`, off by default). **I can cast enchant spells** (`canCastEnchant`) is on **General** and in **Planning options**; its explanation is a `(?)` tooltip (`HelpMarker`). **Alt inventories** and the **Guild bank** tooltip say No Trade items there are not used.
- **Floating Windows & Modals:** Undockable multi-viewport `Crafting Guide` window (keyboard prev/next navigation), `Shopping List` window, `Missing Recipe Books` window (with an inline book/vendor filter), `Skill checks` window, `Buy these recipe books first` modal, and `Update available` modal. Before a character is loaded, the setup banner can copy `/outputfile recipes all` and `/outputfile inventory`.
- **Crafting Guide Max (`MainWindow::MakeMax`):** the **Max** button beside the Make amount calls `CountInventoryRuns(recipeId, cfg, maxRuns, allowVendorBuys = true)`, which forces recursive sub-combines, holds back stock reserved by the other `craftQueue` recipes (when batch reservation is on) and keeps simulating combines until something farmed/dropped runs out (`TrialJournal::hadMissing`); vendor buys do not stop it. The amount is `runs × yield`, written to the queue (or queued if not yet). `MakeCountReadout::needsVendor` opens the Shopping List window. The scan is capped at `min(1000, 100000 / yield)` combines; hitting the cap (nothing farmed limits it) leaves the amount unchanged.
- **Saved queues:** Queue tab **Save as...** / **Load...** (`DrawQueueFileButtons`) write and read `queues/<name>.csv` next to the exe with `Runs,RecipeID,Recipe` (`RecipeEngine::QueueCsv` / `ParseQueueCsv`; header columns in any order or none, match by ID then lowest-ID name, unmatched rows reported). Loading replaces or adds to the current mode's queue; in Crafting mode the Make amount is `runs × yield`.
- **Frame Pacing & Caching (`src/main.cpp`, `MainWindow::IdleWaitSeconds`):** The main loop sleeps via `glfwWaitEventsTimeout(app.IdleWaitSeconds())` when idle (`1.0s` while Auto-reload or Watch log is active, `3.0s` otherwise, `0.45s` while a text input has focus for cursor blink, remaining time on 5-second `"Copied"` notices, remaining search-debounce time, and `0.0` at full refresh rate during sliding edge panels, the 5-second Missing books glow, or update downloads) and `glfwWaitEvents()` while minimized with no secondary OS windows open. Input across all multi-viewport windows (`ImGuiContext::InputEventsQueue` / `InputEventsNextEventId`, checked before `ImGui_ImplGlfw_NewFrame` so cursor movement outside tracker windows is ignored) triggers a `0.35s` full-FPS window covering stationary hover-tooltip delays. Derived views (`unknownRows_`, `knownRows_`, `toolRows_`, `plan_`, `guides_`, unqueued `previewGuide_`, `missingBooks_`, and `makeReadout_`) are cached behind change keys. Favorites, Recent, and Queue evaluations, plus Known and Tools sorts, are reused until the recipe set, filters, or sort specs change. `Catalog` stores parsed `ContainerResult::stats`, `containersForResult`, `lowestItemIdByNormalizedName`, and `recipeIdsByNormalizedName` at load. `src/main.cpp` enables `io.ConfigDpiScaleFonts` and `io.ConfigDpiScaleViewports`, and re-applies the theme plus `ScaleAllSizes` when the window content scale changes.
- **Persistence:** User preferences, queue, favorites, recent recipes, skipped recipes, skill readings, per-character profiles (`characterProfiles`), Shopping List keep-on-top, and main-window size/maximized state auto-save to `eq_artisan_tracker.json` (`AppConfig::Save` writes `.tmp` and renames it over the file, keeping the previous copy as `.json.bak`; on startup `LoadConfigWithRecovery` moves an unreadable or wrong-typed file to `eq_artisan_tracker.corrupt.json`, loads the `.bak` or defaults, and reports it in the status bar). A settings file with no `characterProfiles` object seeds the current character from the top-level class, race, queue, alt, and skip fields; those top-level fields are still written so older builds can read the file. Window size is clamped to at least 800x600 and restored at startup. ImGui dock/window geometry saves to `imgui_layout_v3.ini`; CSV exports write to `exports/`. These files and `queues/` live in `MainWindow::dataDir_`: the exe's folder when it can be written to (the per-user install), otherwise `%AppData%\EQArtisan` (`UserDataDir`, e.g. a copy in `Program Files`). The database is always read from the exe's `data/` folder (`appDir_`). On startup the app also deletes leftover `*.msi` and `*.msi.part` files in the update download folder.

---

## 5. GitHub Update Checker (`src/core/UpdateChecker.hpp/.cpp`)

- **Endpoint:** Queries `https://api.github.com/repos/Neclub/EQArtisan/releases/latest` over HTTPS using **WinHTTP** on a background worker thread so rendering never blocks; `SetWakeCallback` posts `glfwPostEmptyEvent()` when a check or download finishes so a sleeping UI loop wakes immediately.
- **Version Comparison:** Compares the release `tag_name` (leading `v` stripped, numeric dot segments compared) against `EQ_APP_VERSION`, which CMake injects from `project(EQArtisan VERSION ...)`. HTTP `404` (no releases published yet) is treated cleanly as `UpToDate`.
- **Startup & Manual Trigger:**
  - Runs automatically on startup when `checkForUpdates` (`true` by default in `eq_artisan_tracker.json`) is enabled.
  - **Settings -> Updates** displays the installed version, a **User guide** link to the GitHub wiki, the **Check for updates on startup** checkbox, and a **Check now** button with inline status feedback.
- **Download & Install Flow:**
  - When a newer release is found, opens the **Update available** modal displaying the new version, current version, release notes (`body`), and link to the GitHub release page.
  - **Download and install** streams the attached `.msi` asset to `%TEMP%\EQArtisan\<name>.msi` (via a `.part` file) with a live progress bar and `Cancel` button. The URL must be HTTPS on GitHub or GitHubusercontent, redirects are followed only to those hosts, and the file's SHA-256 (`Sha256FileHex`, Windows BCrypt) must match the asset's `digest` (`"sha256:<hex>"`, `ReleaseInfo::installerSha256`). A missing digest or a mismatch deletes the file and does not install (`InstallerDigestMatches`). On success it launches `msiexec.exe /i "<path>"`, saves `eq_artisan_tracker.json`, and closes the app so the per-user MSI upgrade can replace the executable cleanly. The update window mentions the SmartScreen warning for the unsigned installer.
  - **Not now** dismisses the prompt for the current session.

---

## 6. Repository Layout, Build, Packaging & Releases

### A. Source Control & Exclusions
- Hosted at `https://github.com/Neclub/EQArtisan` (`main` branch).
- **Documentation Split:** `README.md` provides a concise overview of what the app does and links to the GitHub Wiki, which holds the full 15-page user guide.
- **Ignored Paths (`.gitignore`):** `build/`, `dist/`, `exports/`, `data/*.tmp`, `data/*.before_fixes.db`, `data/eqtraders_cache/`, `data/zam_cache/`, `data/eqresource_cache/`, `queues/`, `eq_artisan_tracker.json`, `imgui_layout.ini`, `imgui_layout_v3.ini`, `__pycache__/`, and `Project Design INFO/`.

### B. Build & Verification Commands
- **Build executable (`build\EQArtisan.exe`):**
  ```bat
  build.bat
  ```
  Uses Visual Studio 2022 (`vcvars64.bat`), Ninja, CMake preset `release`, and static vcpkg (`x64-windows-static`).
- **Verification & Tests:**
  - `ctest --test-dir build` runs both tools below; `verify_sample` uses the anonymized dumps in `tests/fixtures/` (character `Sample_test`, housing alt `Samplealt_test`; guild members and the plot address renamed), so it works on a fresh clone.
  - **GitHub Actions** (`.github/workflows/build.yml`, every push to `main` and every pull request): Windows runner, MSVC, vcpkg (packages cached by `vcpkg.json` hash), `cmake --preset release`, build, `ctest`, and `scripts/verify_recipes.py`.
  - `build\eq_verify.exe`: Validates dump parsing and recipe planning against sample character dumps, including AP matching by recipe ID, the placeholder-ID name fallback, and same-name recipes with different IDs.
  - `build\eq_verify_update.exe` (pass `--live` to also query GitHub): Validates semantic version comparison, release JSON parsing, and live GitHub API connectivity.
- **Data Maintenance Scripts (`scripts/`):** `import_recipe_catalog.py`, `fetch_eqtraders.py`, `fetch_eqtraders_expansions.py` (fills blank expansions; applied on rebuild with `--expansions data/eqtraders_expansions.json`), `fetch_container_drops.py` (reads EQ Traders' Night of Shadows to Favors of Fortune No Skill Armor/Gear/Weapons pages into `data/container_drops.json`, the group/raid drop to container map; `--apply` writes the `container_drops` table to an existing database, and a rebuild applies it with `--container-drops data/container_drops.json`), `fetch_container_results.py` (reads the No Skill Weapon pages and augment, jewelry, and idol rows from the Gear pages into `data/container_results.json`, the container to finished Group/Raid item map with EQResource ids and stats; `--apply` writes the `container_results` table to an existing database, and a rebuild applies it with `--container-results data/container_results.json`), `fetch_eqtc_item_ids.py` (looks up each farmable item's EQ Traders item number by exact name into `data/eqtc_item_ids.json`; `--apply` writes `items.eqtc_item_id` to an existing database, and a rebuild applies it with `--eqtc-items data/eqtc_item_ids.json`), `fetch_item_flags.py` (records which recipe materials, conversion items, enchantment components and recipe books are No Trade in `data/item_flags.json`, from the daily EQItems dump at items.sodeq.org, with EQResource item pages for items the dump lacks; the dump's `nodrop` column is inverted, so `0` means No Trade; downloads are cached in `data/eqresource_cache/`; reruns only look up new or failed items, `--refresh` rechecks all, `--retry-missing` retries unlisted items, `--eqresource-only` skips the dump, `--spot-check N` compares dump flags with EQResource, `--apply` writes `items.no_trade` to an existing database, and a rebuild applies the file by default or with `--item-flags`), `fetch_zam_sources.py` (fills blank item sources and verified Lucy/ZAM item IDs; applied on rebuild with `--item-sources data/item_sources.json`), `manual_sources.py` (exports `data/unsourced_items.csv`, the items with no source that hold up counting recipes, and imports filled-in rows into `data/item_sources.json`; `import --all --apply` marks blank rows "Farm - see ZAM" with the item's ZAM/Lucy link), `fetch_book_prices.py`, `seed_db.py`, `verify_recipes.py`, `eqtc_fixes.py` (yield, returned-tool, component list, book, note, recipe-ID and recipe-name fixes found on EQ Traders or in a `/outputfile recipes` dump, plus `BOOK_REMOVALS` for book notes on EQ Traders that turned out wrong in game and `BOOK_REASSIGNMENTS` for recipes listed under the wrong book; `import_recipe_catalog.py` applies them at the end of every rebuild, and running the file applies them to an existing database), `eqtraders_lists.py`, and `make_icon.py`.
- **Catalog checker (`verify_recipes.py`):** error/warning checks per table (including that Seal Pattern is marked `no_trade`, which catches a rebuild without item flags), sub-combine loop detection, failing sub-combines followed up to every parent recipe (any recipe-level check, loops, or "No source for <item>"), qualifying recipes per skill against the totals needed for +50, and counting recipes per skill against EQRecipes' totals (`EQRECIPES_TOTALS`; EQ Traders-only recipes with placeholder IDs `>= 800,000,000` are counted separately). When EQ Traders' saved full recipe lists exist (`Project Design INFO/EQtraders/Full Recipe list/`, or `--eqtraders-lists`), `eqtraders_lists.py` compares counting recipes by game recipe ID and warns on different yields or components (item names compared without a trailing "(...)"), placeholder IDs EQ Traders now gives a game ID, and lists EQ Traders IDs missing from the database.

### C. Installer & Release Workflow
- **Package MSI (`dist\EQArtisan-<version>.msi`):**
  ```bat
  package.bat
  ```
  Builds a per-user WiX v7 installer targeting `%LocalAppData%\Programs\EQ Artisan` (no admin rights required; preserves user config, layout, and exports across upgrades). `UpgradeCode` is pinned to `D3B746A0-A2B7-57CD-8B48-830991457FAB` so later builds upgrade 0.4.0; an extra Upgrade row also removes an earlier EQ Artisan's Prize Tracker install (`C17FE0B4-4F89-5AE3-A5F9-0F0A6E4E0B59`). Before that removal, the installer copies `eq_artisan_tracker.json`, layout, `queues/` and `exports/` from the old folder when the new folder has no settings yet. First start still copies from the old Programs or `%AppData%` folder if needed. `src/app.rc.in` embeds the icon and File Properties (`ProductName` **EQ Artisan**, version from CMake).
- **Publishing a New Release (triggers in-app update prompt for older builds):**
  1. Bump `VERSION` in `CMakeLists.txt` (and update `CHANGELOG.md`).
  2. Run `package.bat` to produce `dist\EQArtisan-<version>.msi`.
  3. Publish on GitHub with the `.msi` attached:
     ```powershell
     gh release create v<version> dist\EQArtisan-<version>.msi --title "v<version>" --notes "Release notes..."
     ```
