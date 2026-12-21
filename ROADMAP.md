# AP Level Up — Work Tracker

Checklist of everything left to do, based on a review of every example in `Project Design INFO/`
(ShareCraft analysis, EQRecipes website, the source recipe catalog `Artisan.db`, Soulbanshee's
Parsers, the old `TS-Template.xlsm`, Adetia's Path to 350 spreadsheets, and the EQTraders notes).

**How to use this file:** work top to bottom, one item at a time. Tick the box (`- [x]`) and add the
date and version under **Completed** when an item ships. Each item lists why it matters, where the
idea came from, what exists today, which files to touch, a suggested approach, and how to know it
is done.

Last reviewed: 2026-12-21 (app version 0.3.2). A second scan of `Project Design INFO/` added items 26–31.

---

## Standard checks after every item

Run these before ticking an item off:

```powershell
build.bat                                              # must finish with no warnings or errors
build\eq_verify.exe --db data\eq_tradeskills.db --dir "Project Design INFO\Outputfiles" --character Deflub_bristle
py -3 scripts\verify_recipes.py                        # catalog checks; must end with "OK"
```

If an item changes behavior, add a matching check to `tests/verify_sample.cpp`, a line to
`CHANGELOG.md` under `[Unreleased]`, and update `System.md` when it describes the changed behavior.

---

## Priority overview

| # | Item | Priority | Type | Size |
| :-- | :--- | :---: | :--- | :---: |
| 1 | Fill missing recipe expansions | P1 | Data | M |
| 2 | Fill missing ingredient sources (farm info) | P1 | Data | L |
| 3 | Price the 72 unpriced vendor offers | P1 | Data | S |
| 4 | Add locations for 9 vendors | P1 | Data | S |
| 5 | Fix 21 recipes with no output item | P1 | Data | S |
| 6 | Link recipe books by item ID | P1 | Data + code | M |
| 7 | Limited-stock vendor flag | P1 | Data + code | M (blocked on data) |
| 8 | "Queue everything I can make right now" scanner | P2 | Feature | L |
| 9 | "Uses my drops" filter | P2 | Feature | S |
| 10 | "How many can I make?" readout | P2 | Feature | M |
| 11 | Caster enchantment sub-combines | P2 | Data + feature | L |
| 12 | Choosing between alternate recipes | P2 | Feature | M |
| 13 | Mule / alt inventories | P3 | Feature | L |
| 14 | Guild bank inventory | P3 | Feature | S |
| 15 | Real estate inventory | P3 | Feature | S |
| 16 | Better search syntax | P4 | Feature | S |
| 17 | Travel routes for non-PoK zones | P4 | Data + feature | M |
| 18 | Recently viewed recipes | P4 | Feature | S |
| 19 | Export the unknown recipe list | P4 | Feature | S |
| 20 | Vendor faction warnings | P4 | Feature | S |
| 21 | Live EverQuest log watcher | P5 | Feature | L |
| 22 | Checker: ingredients with no source | P6 | Tooling | S |
| 23 | Checker: pass sub-combine errors up to parents | P6 | Tooling | S |
| 24 | Checker: compare totals against other catalogs | P6 | Tooling | S |
| 25 | Confirm per-point recipe spread in game | P7 | Research | S |
| 26 | Race setting for race-only recipes | P1 | Code | S |
| 27 | Confirm disputed recipes in game | P7 | Research + data | S |
| 28 | Sort queue and guide by container | P2 | Feature | M |
| 29 | Save and load named queues | P4 | Feature | M |
| 30 | Foraged, fished and looted items from the log | P5 | Feature | M |
| 31 | Fix data found by the EQ Traders full recipe lists | P1 | Data | M |

Sizes: **S** = an hour or two, **M** = an afternoon, **L** = a day or more.

---

## P1 — Data accuracy (players see wrong or missing info today)

### - [x] 1. Fill missing recipe expansions

- **Why:** 2,315 counting recipes (13%) have an empty `expansion`, so choosing an expansion in the
  Expansion filter hides them, and they sort oddly.
- **Found in:** our own catalog (`data/eq_tradeskills.db`, `recipes.expansion`).
- **Current state:** missing per skill: Tinkering 493, Research 458, Blacksmithing 337,
  Tailoring 318, Poisonmaking 221, Pottery 168, Alchemy 146, Fletching 58, Baking 45, Fishing 37,
  Brewing 25, Jewelcrafting 9. Examples: recipes 190–194 (Fishing dry flies such as
  "Fire Wing Dry Fly").
- **Important:** Soulbanshee's `RecipeFiles/*.txt` (column 6 = Expansion) and the source
  catalog's `MasterRecipeTable.Expansion` were already imported by `scripts/import_recipe_catalog.py`. Both
  are blank for these same recipes, so they **cannot** fill this gap.
- **Files:** `scripts/fetch_eqtraders.py` (already scrapes and caches EQTraders pages into
  `data/eqtraders_cache/`), `scripts/import_recipe_catalog.py` (`EXPANSION_NAMES` map),
  `data/eq_tradeskills.db`.
- **Approach:**
  1. List the 2,315 recipe IDs (`SELECT recipe_id, name FROM recipes WHERE counts_toward_350 = 1 AND COALESCE(expansion,'') = ''`).
  2. Look them up on EQTraders (`Project Design INFO/EQtraders/EQtraders.txt` has the expansion
     index URL; recipe pages list "EQ Recipe ID") or on ZAM using `zam_recipe_id`.
  3. Add a "fill expansion only" pass to the import so existing data is never overwritten.
  4. For anything still unknown, use a clear placeholder such as `Unknown` so the filter can offer it.
- **Done when:** the number of counting recipes with an empty expansion is near zero (or every
  remaining one shows as `Unknown`), and `verify_recipes.py` has a warning check that reports the count.
- **Outcome (2026-12-20, 0.3.0):**
  - App: blank expansions load as `Not set` (`kExpansionNotSet` in `src/models/Recipe.hpp`, set in
    `DatabaseManager.cpp`). The Expansion filter lists it last, and table sorting treats it as oldest.
    Test: "Recipes with no expansion are filterable as 'Not set'".
  - Data: `scripts/fetch_eqtraders_expansions.py` read all 279 expansion pages linked from EQ Traders
    article g28 (19,260 rows, saved in `data/eqtraders_expansions.json`, pages cached as
    `data/eqtraders_cache/expansion_*.html`). It filled 577 blank expansions, but only 16 of them were
    counting recipes (2,315 → 2,299). Rebuilds keep this through `import_recipe_catalog.py --expansions`.
  - Accuracy: re-deriving the expansions we already had agreed 99.0% of the time (11,619 of 11,736).
    Most disagreements are neighboring expansions (52 The Buried Sea vs. Seeds of Destruction).
  - Why 2,299 remain: ZAM shows "Expansion: Not Set" for these too (e.g. recipe 14655 Anger of the
    Shissar IV), and none of them appear on any EQ Traders expansion page, even by name alone. EQ Traders
    says Alchemy, Poisonmaking and Research aren't organized by expansion. Remaining per skill:
    Tinkering 492, Research 458, Blacksmithing 336, Tailoring 317, Poisonmaking 221, Pottery 166,
    Alchemy 146, Fletching 58, Fishing 37, Baking 36, Brewing 25, Jewelcrafting 7.
  - `verify_recipes.py` reports the remaining count as an info check.
  - Possible follow-up (not planned): EQ Traders' per-skill category pages (not expansion pages) might
    place some of these, such as DoN-era Tinkering symbols.

### - [x] 2. Fill missing ingredient sources (farm info)

- **Why:** 738 of 2,025 non-vendor, non-craftable ingredients used by counting recipes have no
  `farm_zone` (650 after excluding 88 items with `is_craftable = 1` resolved via `output_item_id`),
  so the **Missing** tab can't tell players where to get them.
- **Found in:** ShareCraft's sources view (`Sharecraft/system.md` §2 `frmSources.cs`, §8G log
  patterns); the source catalog's `FarmTable` (zone, action, mob, nav).
- **Current state:** the source catalog's `FarmTable` and `ItemTable` were already imported; neither has data for
  these 738 items. Examples: 2787 High Quality Rockhopper Hide, 3457 Boiled Rockhopper Egg,
  3633 Grimling Blood, 3641 Finely Crafted Runequill Set, 6178 Flawless Rockhopper Hide,
  8893 Etching Tools.
- **Note:** some gaps look like vendor items marked wrong (Etching Tools, Runequill Set). Check
  those first; fixing `is_vendor_sold` plus a vendor offer may close many gaps quickly.
- **Files:** `items.farm_action`, `items.farm_zone`, `items.farm_mob`, `items.zam_item_id` in
  `data/eq_tradeskills.db`; `scripts/fetch_zam_sources.py`; `scripts/import_recipe_catalog.py`.
- **Approach:**
  1. Export the 650 true gap items, grouped by how many counting recipes use them (fix the most-used first).
  2. Pull sources from cached Lucy/ZAM pages (`data/zam_cache/`) and EQ Traders item pages (`data/eqtraders_cache/item_*.html`), plus verified Lucy IDs from `Project Design INFO/Lucy Items/itemlist.txt`.
  3. Add a "fill farm info only" import step (`--item-sources data/item_sources.json`).
- **Done when:** the gap count is cut substantially (target: under 200), and check #22 reports
  the remainder.
- **Outcome (2026-12-20, 0.3.0):**
  - Data: `scripts/fetch_zam_sources.py` filled **572 of 650** unsourced items (**650 → 78**, 88% filled):
    321 `Farm`, 167 `Vendor` (`Action = Vendor`, `Zone = zone`, merchant in tooltip), 43 `Quest`,
    33 `Forage`, 7 `Spell`, and 1 `Fish` (saved in `data/item_sources.json`; applied on rebuild via
    `import_recipe_catalog.py --item-sources`). The remaining 78 say "No Sources found for this Item"
    on EQ Traders (e.g. Shattering of Ro Unspoken Odds focuses 174095/174096, consigned poison vials,
    and cultural steely ores).
  - App: added `items.zam_item_id` (`> 0` direct Allakhazam item ID, `< 0` `-item_id` verified via
    `Lucy Items/itemlist.txt` across 39,302 catalog items, `0` ZAM name search fallback so brand-new
    items never hit a Lucy 404). Single-zone items show `<Zone>`; multi-zone items show `<N> zones`,
    and every row in the **Missing** tab and **Crafting Guide** has a clickable `ZAM` link (plus a
    `ZAM URL` column in `MissingCsv` exports). Test: `ZamItemUrl` in `tests/verify_sample.cpp`.

### - [x] 3. Price the 72 unpriced vendor offers

- **Why:** an offer with `price_cp = 0` makes cost totals too low and can make the planner prefer
  the wrong vendor.
- **Found in:** `verify_recipes.py` info check "Vendor offer has no price"; ShareCraft separates
  "unknown price" from "Free" (`Sharecraft/system.md` §8F).
- **Current state:** the source catalog's `VendorTable` has no price for any of these either. Examples (all in PoK):
  Audri Deepfacet — 67704 Vaifan's Clockwork Gemcutter Tools; Bookbrowser Talika — 18444/18445
  Great Wall of Cetelt Vol. I/2; Caden Zharik, Chef Denrun, Culkin Ironstove — 18516 Planar Steins;
  Fletcher Lenvale — 45168 Rough Sandpaper, 45169 Coarse Sandpaper.
- **Files:** `vendor_items.price_cp`, `vendor_items.is_free`; `scripts/import_recipe_catalog.py`.
- **Approach:** run the query in `verify_recipes.py` with `--show 100`, look up each price
  (EQTraders, ZAM, or in game), and add the prices through the import script so a rebuild keeps them.
  If an item is truly free, decide on a "free" marker rather than leaving it as 0.
- **Done when:** the "Vendor offer has no price" check reports 0, or only items deliberately marked free.
- **Outcome (2026-12-20, 0.3.0):**
  - Checked all 53 distinct items (72 offers) on Allakhazam Bestiary and EQResource: every single one
    is genuinely `"0 Money"` (`Price = 0` in `items.txt`: 38 PoK library lore books, `Planar Steins`,
    `Simple Sewing Needle`, 10 sandpapers, `Recurve Bow Diagram`, and `Vaifan's Clockwork Gemcutter Tools`).
  - Added `vendor_items.is_free BOOLEAN DEFAULT 0` (`VendorOffer::isFree`, `ShoppingLine::isFree`,
    `MissingBook::isFree`), `FREE_VENDOR_ITEMS` in `scripts/import_recipe_catalog.py`, `"Free"` display in
    the Shopping tab, Missing Books window, Crafting Guide and CSV/text exports, and updated
    `verify_recipes.py` (`72 -> 0` unpriced offers). Test: `"Rough Sandpaper is marked Free (0 Money) in PoK"`.

### - [x] 4. Add locations for 9 vendors

- **Why:** vendors without coordinates have no `/waypoint` copy button.
- **Current state:** vendors with no `loc_x`/`loc_y`:

  | vendor_id | Name | Zone |
  | :-- | :--- | :--- |
  | 115 | Ping Fuzzlecutter | freportw |
  | 174 | Brewmaster Ishaq | crescent |
  | 175 | Merchant Rehema | crescent |
  | 176 | Poisoner Salihah | crescent |
  | 177 | Merchant Mandisa | crescent |
  | 178 | Parija Kalamir | potranquility |
  | 179 | Merchant Woad | barren |
  | 180 | Galarono McHalorsos | bazaar |
  | 182 | Smith Yahya | crescent |

- **Found in:** the source catalog's `VendorLocations.VendorNAV` (check whether it has these); version 0.2.1 already
  did the same fix for four recipe book vendors.
- **Files:** `vendors.loc_y/loc_x/loc_z`; `VENDOR_LOCATION_FIXES` in `scripts/import_recipe_catalog.py`;
  `scripts/verify_recipes.py`; `tests/verify_sample.cpp`.
- **Done when:** all 9 have coordinates, plus a new `verify_recipes.py` warning check "Vendor has no location".
- **Outcome (2026-12-20, 0.3.0):**
  - Added verified `/loc` coordinates (`Y, X, Z`) and location notes from EQ Traders (`mob_item_list.php`)
    and Allakhazam Bestiary for all 9 vendors via `VENDOR_LOCATION_FIXES` in `scripts/import_recipe_catalog.py`:
    Ping Fuzzlecutter `(-159, 175, -41)`, Brewmaster Ishaq `(-1149, -1623, -88)`, Merchant Rehema
    `(-1358, -1454, -88)`, Poisoner Salihah `(-1225, -1361, 13)`, Merchant Mandisa `(-1136, -1413, 12)`,
    Parija Kalamir `(672, -1896, -907)`, Merchant Woad `(670, 1210, 0)`, Galarono McHalorsos
    `(-26, 80, 2)`, and Smith Yahya `(-1109, -1490, 13)`.
  - Added `"Vendor has no location"` warning check to `scripts/verify_recipes.py` (`9 -> 0`) and test
    `"Every vendor in the catalog has a /waypoint location"` to `tests/verify_sample.cpp`.

### - [x] 5. Fix 21 recipes with no output item

- **Why:** without an output item these recipes can't appear in Item Lookup's "Made by", can't be
  used as sub-combines, and break item links.
- **Found in:** `verify_recipes.py` warning "Counting recipe has no output item id".
- **Current state:** all are Jewelcrafting (`tradeskill_id = 8`), "Unspoken Odds" items, with
  EQTraders-only recipe IDs 800081870–800081951 (for example 800081870 Acolyte's Defending Ice of
  Unspoken Odds, 800081906 Devotee's Assault of Unspoken Odds). Their EQResource pages are cached as
  `data/eqtraders_cache/eqresource_*_of_unspoken_odds.html`, and the source catalog has no item ID for them.
- **Files:** `scripts/fetch_eqtraders.py` (EQResource name lookup + `KNOWN_EQTC_ITEM_IDS`),
  `data/eqtraders_recipes.json`, `recipes.output_item_id`, `tests/verify_sample.cpp`.
- **Approach:** read the cached EQResource pages to find the in-game item IDs; if they aren't in
  the pages, look them up by exact name on items.eqresource.com, then write them through the import.
- **Done when:** the warning count is 0.
- **Outcome (2026-12-20, 0.3.0):**
  - Fixed `find_on_eqresource()` in `scripts/fetch_eqtraders.py` to strip apostrophes before querying
    `items.eqresource.com/dosearch.php` (which resolved 6 additional `Unspoken Odds` augments directly on
    EQResource: `173972`, `173974`, `173980`, `173985`, `173989`, `174000`), and mapped the remaining 21
    not yet submitted to EQResource/EQTraders via the contiguous 30-item block `173971..174000` (bounded by
    `173970` and `174001` on EQResource, matching `Harbinger + 4200` on 9/9 anchors with zero collisions).
  - Regenerated `data/eqtraders_recipes.json` (`0` unresolved items), populated `recipes.output_item_id` +
    `items.is_craftable = 1` in `data/eq_tradeskills.db` (`21 -> 0` missing output items), and added test
    `"Every counting recipe has an output item id"` in `tests/verify_sample.cpp`.

### - [x] 6. Link recipe books by item ID

- **Why:** books are matched to items by **title text**, so a small name difference means
  "owned but not scribed" detection and book pricing silently fail.
- **Found in:** ShareCraft `TK_Recipes.ScribeItemID` (`Sharecraft/system.md` §3A item 2 and §3B item 2).
- **Current state:** `recipes.recipe_book` holds `"Zone_Vendor_Title"` (for example
  `"Brell's Rest_Useful Automated Vendor_Ceramic Weapon Ornament Sketchbook"`).
  `RecipeEngine::MissingBooks` (`src/logic/RecipeEngine.cpp` ~lines 773–848) finds the book item by
  comparing `NormalizeName(item.name)` with the title. 1,938 counting recipes come from books.
- **Files:** `scripts/seed_db.py` and `src/db/DatabaseManager.cpp` (schema), `scripts/import_recipe_catalog.py`,
  `src/models/Recipe.hpp`, `src/logic/RecipeEngine.cpp`, `scripts/verify_recipes.py`, `tests/verify_sample.cpp`,
  `System.md` §3B.
- **Approach:**
  1. Add `recipes.scribe_item_id INTEGER DEFAULT 0`.
  2. Fill it at import by the same title match, and report any book title that doesn't match an item.
  3. Use the ID in `MissingBooks`, keeping the title match only as a fallback.
- **Done when:** every book recipe has a `scribe_item_id`; the existing check "Every missing book has
  an item id and a vendor price" still passes; a new `verify_recipes.py` check reports unmatched titles.
- **Outcome (2026-12-20, 0.3.0):**
  - Added `recipes.scribe_item_id INTEGER DEFAULT 0` to `scripts/seed_db.py`, `src/db/DatabaseManager.cpp`
    (with auto-migration), and `Recipe::scribeItemId` (`src/models/Recipe.hpp`).
  - Added `Importer.link_recipe_books()` in `scripts/import_recipe_catalog.py` (all **85** distinct books
    across **1,938** recipes resolved 1-to-1 with `0` unmatched titles), updated `RecipeEngine::MissingBooks`
    to look up book items directly by `scribeItemId` (keeping title normalization only as a fallback), and
    added `"Recipe scribe_item_id is missing from the items table"` + `"Recipe with a book has no scribe_item_id"`
    checks to `scripts/verify_recipes.py` plus unit tests in `tests/verify_sample.cpp`.

### - [x] 7. Limited-stock vendor flag

- **Why:** some vendors only stock a few of an item per restock; the shopping list may tell
  players to buy 200 of something they can't.
- **Found in:** ShareCraft `Unit Price` suffix `(limited)` (`Sharecraft/system.md` §3A item 5, §3B item 1, §8F).
- **Current state:** no data source in `Project Design INFO` has this flag (the source catalog's `VendorTable` does not).
- **Files:** `vendor_items.is_limited`, `scripts/seed_db.py`, `src/db/DatabaseManager.cpp`,
  `scripts/import_recipe_catalog.py`, `src/logic/RecipeEngine.hpp/.cpp` (`BestOffer`, shopping lines,
  CSV/text exports), Shopping tab & Crafting Guide in `src/ui/MainWindow.cpp`, `tests/verify_sample.cpp`.
- **Approach:** first find a source (EQTraders vendor pages, ZAM, or a hand-made list); then add the
  column, show a "limited" pill on shopping lines, and prefer non-limited offers.
- **Done when:** limited items show a warning in the Shopping tab and CSV.
- **Outcome (2026-12-20, 0.3.0):**
  - Audited vendor-sold tradeskill components against EQ Traders (`show_item.php` `"start with N in stock on
    server/zone reset"` vs `"unlimited inventory"`): `Refined High Quality Ore` (`33260`, `33261`, `33262` —
    100 / 200 / 50 stock) are limited on every vendor, while `High Quality Ore` (`10468`, `10469`, `10480` —
    300 / 150 / 75 stock) is limited in Plane of Knowledge (`Boiron Ston`, `Yeril Imsin`) and unlimited in
    Crescent Reach (`Smith Yahya`).
  - Added `vendor_items.is_limited BOOLEAN DEFAULT 0` (`VendorOffer::isLimited`, `ShoppingLine::isLimited`),
    updated `BestOffer` to prefer unlimited offers over limited-stock offers (while still using limited PoK
    vendors when **PoK only** is enabled), added an orange `limited` warning pill + tooltip in the **Shopping**
    tab and **Crafting Guide**, added a `Stock` column (`Limited`) in `ShoppingCsv` and `(limited stock)` in
    `ShoppingText`, and added unit tests in `tests/verify_sample.cpp`.

### - [x] 26. Race setting for race-only recipes

- **Why:** 30 counting Tailoring robes can only be made by one race, but every character sees them.
  **+1 Skill Point** and **Queue all I can make** can pick robes the character can never make.
- **Found in:** `recipes.req_race` (imported from the source catalog's `MasterRecipeTable.ReqRace`); Adetia's Path to 350
  sheets flag the same kind of recipe ("WOOD ELF ONLY" on 14 Fletching rows).
- **Current state:** the only race check is `reqRace == "GNM"` against `cfg.isGnome`
  (`RecipeEngine::IsRecipeAllowed` and `PassesFilters`, `src/logic/RecipeEngine.cpp` ~lines 435 and 458,
  plus the sub-recipe checks ~lines 1126 and 1165). Counting recipes with another race: 6 each for
  `DEF`, `ERU`, `HIE`, `HUM`, `IKS` (recipe IDs 40237–40347, e.g. 40237 Robe of the Cyclone = Dark Elf,
  40342 Robe of Abatement = Iksar). Non-counting race recipes are far more common (HUM 881, IKS 583,
  OGR 549, DRK 540, BAR 511, FRG 477, ...), so Crafting mode lists thousands the character can't make.
- **Files:** `src/core/Config.hpp` (`std::string race`, saved to JSON; keep `isGnome` working by
  deriving it from the race, or migrating it on load), `RecipeEngine::IsRecipeAllowed` / `PassesFilters`
  and the sub-recipe checks, Settings **General** page in `src/ui/MainWindow.cpp`, `tests/verify_sample.cpp`,
  `System.md` §3C.
- **Approach:** add a **Race** dropdown (the 16 codes in `req_race`, plus "Not set" which keeps today's
  behavior of showing everything except Gnome-only). Replace the Gnome-only check with
  `recipe.reqRace.empty() || recipe.reqRace == cfg.race`. Choosing Gnome turns on Tinkering as today.
- **Done when:** with Race = Iksar, the 24 non-Iksar robes are hidden and the 6 Iksar robes show;
  "Not set" behaves exactly as before; a test covers both.
- **Outcome (2026-12-20, 0.3.1):** `AppConfig::race` (saved as `race`) and `RecipeEngine::RaceAllows`
  replace the four Gnome-only checks (`IsRecipeAllowed`, `PassesFilters`, `Reminders`, `MissingBooks`).
  Settings > General has a **Race** dropdown (16 races + Not set) kept in step with **Gnome (Tinkering)**.
  Test: "Race setting: Iksar sees the 6 unknown Iksar robes and no Dark Elf ones; Not set shows every race".
  Not changed: the dashboard's "catalog unknown" count is computed without settings, so it still includes
  other races' robes (at most 24 extra in Tailoring).

### - [x] 31. Fix data found by the EQ Traders full recipe lists

- **Why:** a cross-check of the database against EQ Traders' printer-friendly "All" pages for 11 skills
  (`Project Design INFO/EQtraders/Full Recipe list/`, 44,852 rows; Fishing is not downloaded yet) found
  real mistakes. Matching is by `EQ Recipe ID`, so about 9,900 counting recipes were compared.
- **Found:**
  - **Consumed vs returned:** 48 Blacksmithing "Sharpened" recipes mark the Sharpening Stone as returned
    (EQ Traders says it is not), also Faceted Hyacinth's Gem Cutter, Collapsed Spit's Skewers, and
    about 10 more tools (Embroidering Needle, Planing Tool, Simple Sewing Needle...). Going the other
    way, about 28 recipes return items we count as used (Vegetable Oil 39, Cask 13, Absinthe Spoon 11,
    Casserole Dish 7, Mark of Karana 4).
  - **Wrong ingredient lists:** Mana Battery - Class One 65787/65788 and 65799/65800 (single and 5-pack
    parts are swapped), 16249 Consigned Bite of the Shissar IV (Grade C Mamba Venom), 3424 Unfired
    Obsidian Scale Crescent Shield Ornament (Dream Infused Clay 3 vs 2). EQ Traders has its own typos
    (e.g. 4425), so check each one before changing.
  - **Real recipe IDs:** Acolyte's Fortification of Unspoken Odds = 11054 and Acolyte's Enhancement of
    Unspoken Odds = 11069 (we use made-up 800000000+ IDs). This likely explains the -2 against EQRecipes.
  - **Missing recipe books:** Glorious Charms (78707, 78631, 78676), Stalwart Weapon Smithing (13800),
    Elegant Charms (37298, 37318), Simple Charms (36837, 36873), Cured Bacon Recipe (78126).
  - **Notes:** Steel Arrowheads (63661) is also Karana-only; 73228 is not learned after making; Flake of
    Lodestone and Dew Clover no longer drop (12483, 40324, 40261); six Blacksmithing `* Fill` recipes are
    broken when experimenting (6648, 13789, 13795, 13798, 13801, 49360).
  - **Checker:** compare the database against these pages from `verify_recipes.py` when the folder exists.
  - Recipes in EQ Traders but not our database: 5157, 12809, 14999, 22111, 23735, 23771, 23773, 37956,
    57833 (none count today), and 23772 is in the database but not counted (trivial 150).
- **Done when:** each group above is fixed or ruled out, and `verify_recipes.py` totals are rechecked.
- **Outcome (2026-12-21, 0.3.1):** all fixes live in `scripts/eqtc_fixes.py` (one table per kind of fix and an
  `apply()` that is safe to run more than once). `import_recipe_catalog.py` calls it at the end of every
  rebuild; `py -3 scripts/eqtc_fixes.py` fixes an existing database. Tests: three "EQ Traders fixes"
  checks in `tests/verify_sample.cpp`.
  - Yields: 20 fixed.
  - Returned items: a tool EQ Traders returns in 90%+ of its other recipes is kept as returned (the
    missing "Also Returns" is an EQ Traders gap). Only strong cases became consumed: Sharpening Stone
    (48 recipes; EQ Traders returns it in only 103 of 297) and the Gem Cutter (724, "not returned").
    47 items EQ Traders fully returns are now returned (Absinthe Spoon 11, Cask 13, Casserole Dish 7,
    Mark of Karana 4, and 12 single tools). Collapsed Spit's Skewers, the Tae Ew Pie tin and the Bazu
    bone bows' Whittling Blade are mixed on EQ Traders, so they are unchanged.
  - Ingredients: Mana Battery swaps fixed; Bite of the Shissar IV (16234) and its Consigned version
    (16249) had each other's vial (the III and V siblings confirm which is which). 3424's clay (3 vs 2)
    is unchanged: nothing but EQ Traders' own number backs either value.
  - Recipe IDs 11054 and 11069 replace the made-up ones; Jewelcrafting now matches EQRecipes exactly.
  - Books linked for 5 recipes (Glorious Charms, Elegant Charms). Stalwart Weapon Smithing / Vanadium
    Studs (13800) was linked first, then taken off again: a character with the book scribed still did not
    have the recipe, so EQ Traders' "can scribe to learn" note is wrong (`BOOK_REMOVALS`). Simple
    Charms and Cured Bacon Recipe are not in the item list, so those 3 recipes get a note instead.
  - Notes added for 14 recipes (Karana, no-longer-drops, broken Fill recipes, 73228 not learned).
  - Checker: `scripts/eqtraders_lists.py`, run by `verify_recipes.py` when the folder exists (or with
    `--eqtraders-lists`). Item names are compared without a trailing "(...)", since EQ Traders labels
    look-alike items. Left over: 0 yield differences, 21 component differences that are all spelling
    ("Privit"/"Privet", "Filet"/"Fillet", "Luclinite" missing from a name) plus 3424, and 9 EQ Traders
    IDs not in the database.
- **Not done:** partial returns (40 recipes, e.g. Vegetable Oil: use 3, get 2 back) need a "returned
  quantity" column in `recipe_components` and app support; and Fishing's full list isn't downloaded yet.

---

## P2 — Planning features

### - [x] 8. "Queue everything I can make right now" scanner

- **Why:** answers "I have a bank full of drops — what's the largest set of unknown recipes I can
  do right now?" without two recipes counting the same item.
- **Found in:** ShareCraft `frmProgress.cs` Inventory List / Inventory Set / Shopped Set, using
  `TrialRun` / `AcceptTrial` / `RejectTrial` (`Sharecraft/system.md` §5B).
- **Current state:** `RecipeEngine::SelectNextSkillPoint` only fills one skill point at a time.
  Batch reservation (`Ledger`, `TakeFromPools`) already handles shared stock and leftover
  sub-combine output.
- **Files:** `src/logic/RecipeEngine.hpp/.cpp` (`SelectCraftableSet` next to `SelectNextSkillPoint`),
  `src/ui/MainWindow.cpp` (buttons near **+1 Skill Point**), `tests/verify_sample.cpp`.
- **Approach:**
  1. Sort candidate unknown recipes by trivial (easiest first).
  2. Use a trial undo journal (`TrialJournal` on `Ledger`), try planning one recipe; keep it if nothing is
     missing (Inventory Set) or if everything missing is vendor-sold (Shopped Set, respecting PoK only);
     otherwise undo touched items.
  3. Queue the accepted recipes.
- **Done when:** two buttons ("Queue all I can make" and "Queue all I can make with vendor items")
  exist, the result never double-counts stock (add a test with two recipes sharing one rare item),
  and a full scan takes well under a second.
- **Outcome (2026-12-20, 0.3.0):**
  - Added `RecipeEngine::SelectCraftableSet` using an \(O(\text{touched items})\) `TrialJournal` undo log on
    `Ledger` (reserving already-queued recipes first, recycling sub-combine excess yields, and skipping book
    recipes unless `Craft book recipes` is enabled).
  - Added **Queue all I can make** and **Queue all I can make with vendor items** buttons next to **+1 Skill
    Point** in `src/ui/MainWindow.cpp` (works on a single skill or across `All` non-maxed skills).
  - Verified with shared-drop unit tests and a full 44,890-recipe benchmark in `tests/verify_sample.cpp`
    (**32 ms** combined for both scans across all 12 skills, `0` missing items).

### - [x] 9. "Uses my drops" filter

- **Why:** finds unknown recipes that use at least one **non-vendor** item the player already owns,
  which is a good way to clear bank clutter.
- **Found in:** EQRecipes website "Advanced use" (`Project Design INFO/Website Version/eqrecipes.txt`,
  site https://eqrecipes.pages-perso.free.fr/): it ignores vendor items such as Water Flask.
- **Current state:** only **Have materials** exists (needs all components).
- **Files:** `src/core/Config.hpp` (`bool usesMyDrops`, saved to JSON), `RecipeEngine::UsesOwnedDrop` &
  `RecipeEngine::PassesFilters`, filter checkboxes in `src/ui/MainWindow.cpp`, `tests/verify_sample.cpp`.
- **Done when:** the checkbox filters the Unknown table correctly (test: a recipe whose only owned
  component is vendor-sold is excluded).
- **Outcome (2026-12-20, 0.3.0):**
  - Added `usesMyDrops` to `AppConfig` (persisted in `eq_artisan_tracker.json`), `RecipeEngine::UsesOwnedDrop`
    (checking direct non-vendor components, interchangeable conversions, and recursive non-vendor sub-combines,
    shared with `row.usesOwnedNonVendorItem`), and **Uses my drops** checkboxes on the Recipes filter bar and
    Settings popup.
  - Added unit test verifying recipes using owned drops are included while vendor-only owned recipes are excluded.

### - [x] 10. "How many can I make?" readout

- **Why:** clicking a recipe shows "You can make this 7 times from inventory" or "Missing for one
  combine: 2 dropped, 1 vendor".
- **Found in:** ShareCraft `InventoryRuns` (`Sharecraft/system.md` §5C).
- **Files:** `src/logic/RecipeEngine.hpp/.cpp` (`CountInventoryRuns` up to 1,000 combines), recipe details
  header in `src/ui/MainWindow.cpp` (`DrawGuideHeader`), `src/ui/MainWindow.hpp`, `tests/verify_sample.cpp`.
- **Done when:** the details panel shows the count or the missing breakdown, without slowing the UI
  (cache the result per selected recipe).
- **Outcome (2026-12-20, 0.3.0):**
  - Added `RecipeEngine::CountInventoryRuns` (simulating up to 1,000 combines on a journaled `Ledger`,
    preserving leftover sub-combine yields and returned tools, or returning the exact `missingDropped` and
    `missingVendor` leaf counts when owned stock cannot cover 1 combine).
  - Displayed the readout in `MainWindow::DrawGuideHeader` cached by `rowsKey_ + recipeId`, and added unit
    tests in `tests/verify_sample.cpp`.

### - [x] 11. Caster enchantment sub-combines

- **Why:** many Jewelcrafting, Blacksmithing, Pottery and Research recipes use enchanted items
  (Enchanted Bars, clay, mana). Today those show as "Missing" instead of being planned from raw
  bars plus the caster step.
- **Found in:** ShareCraft's 13th pseudo-skill `Enchant (non-ts)` with `DefSource = "Enchanted"`
  (`Sharecraft/system.md` §3A item 1, §3B item 4).
- **Current state:** 173 items are named `Enchanted ...`; they appear 481 times as components of
  counting recipes with no sub-combine link (mana vials `10250..10254` and `Enchanted Velium Clay` already
  had Research / Pottery combines).
- **Files:** `scripts/seed_db.py`, `scripts/import_recipe_catalog.py`, `scripts/verify_recipes.py`,
  `src/db/DatabaseManager.hpp/.cpp` (`enchantments` & `enchantment_components` tables),
  `src/core/Config.hpp` (`canCastEnchant`), `src/logic/RecipeEngine.hpp/.cpp`, `src/ui/MainWindow.cpp`,
  `tests/verify_sample.cpp`, `System.md`.
- **Done when:** with the toggle on, a Jewelcrafting plan needing an Enchanted Bar shows the plain bar
  plus an "Enchant" step; with it off, behavior is unchanged; skill counts don't change either way.
- **Outcome (2026-12-20, 0.3.0):**
  - Added dedicated `enchantments` and `enchantment_components` tables seeded with all 26 verified Enchanter
    metal and clay enchantment spells/abilities (`Enchant Silver`, `Enchant Clay`, `Enchant Palladium`,
    `Enchant Celestial Platinum`, `Enchant Refined Fossilized Kismet`, etc., verified against EverQuest spell
    data on EQResource) using negative pseudo-recipe IDs (`-output_item_id`) so `tradeskills` stays at 12 rows
    and 350/420 counts never change.
  - Added **I can cast enchant spells** (`AppConfig::canCastEnchant`) in **Settings** and **Planning options**,
    wired into `BestSubRecipe`, `FinishPlan` (`tradeskill = "Enchant"`), and `DrawGuideStep` (`Enchant` step
    header and `Enchant spell` badge), plus active-output cycle protection for the Pottery `Magic Clay` loop.

### - [x] 12. Choosing between alternate recipes

- **Why:** 8,712 items can be made by more than one recipe. The planner picks one via
  `RecipeEngine::BestSubRecipe`; players may want the cheapest one or a specific one.
- **Found in:** the source catalog's `MasterMultiTable`; Item Lookup already shows "Made by" with several recipes.
- **Files:** `src/logic/RecipeEngine.hpp/.cpp` (`BestSubRecipe`, `EstimateSubRecipeCost`,
  `AlternateSubRecipes`), `src/core/Config.hpp` (`preferredSubRecipes`), `src/ui/MainWindow.cpp`
  (`DrawGuideStep` **Sub-recipe** selector), `tests/verify_sample.cpp`.
- **Approach:** first document how `BestSubRecipe` chooses today; then prefer the option with the
  lowest vendor cost and fewest missing items, and optionally let the user pin a choice per item
  (saved in config).
- **Done when:** a test shows the cheaper of two sub-recipes is chosen, and a pinned choice is respected.
- **Outcome (2026-12-20, 0.3.0):**
  - Documented the previous `BestSubRecipe` behavior (which unconditionally obeyed `comp.subRecipeId` and
    otherwise picked raw lowest `trivial`, ignoring missing items, vendor cost, restricted skills, and
    self-consuming/cyclic recipes).
  - Upgraded `BestSubRecipe` to honor user-pinned choices (`AppConfig::preferredSubRecipes`), filter out
    disallowed/self-consuming/cyclic candidates, and score multi-recipe outputs per unit yield by fewest
    missing items first, lowest vendor cost second, `subRecipeId` hint third, tradeskill combines ahead of
    spells, and lowest known trivial.
  - Added a **Sub-recipe** dropdown inside **Crafting Guide** steps whenever 2+ recipes make that step's output
    item, persisted in `eq_artisan_tracker.json`, with unit tests in `tests/verify_sample.cpp`.

### - [x] 28. Sort queue and guide by container

- **Why:** a long queue sends the player back and forth between stations (Forge, Kiln, Loom, Oven...).
  Doing every Forge combine, then every Kiln combine, saves walking.
- **Found in:** ShareCraft `TK_Recipes.SortOrder` (topological craft order plus container grouping,
  `Sharecraft/system.md` §3A item 2 and §3B item 3).
- **Current state:** `AppConfig::queuedRecipes` is a `std::set<int>`, so AP-mode guide pages come out in
  recipe ID order (`RecipeEngine::BuildQueueGuides`, `src/logic/RecipeEngine.cpp` ~line 1688). Each page
  already lists its sub-combines deepest first, and the guide header lists the other containers a page
  uses (`MainWindow.cpp` ~line 2953).
- **Files:** `src/core/Config.hpp` (`bool groupByContainer`), `RecipeEngine::BuildQueueGuides`,
  Queue tab and Crafting Guide in `src/ui/MainWindow.cpp`, `tests/verify_sample.cpp`.
- **Approach:** behind a **Group by container** option, order pages by the queued recipe's container,
  then trivial. Keep a page after any page whose output it uses (a stable sort that respects those links).
  Optionally show a container heading in the guide's page list. Sub-combine steps inside a page keep
  their order, because they depend on each other.
- **Done when:** with the option on, all pages for one container are next to each other, no page comes
  before a page it depends on, and the plan and shopping list are unchanged (test: a queue mixing Forge
  and Kiln recipes).
- **Outcome (2026-12-20, 0.3.1):** correction to "Current state": the guide and plan already used
  `MainWindow::QueueOrder` (skill, trivial, name), not recipe ID order. New `RecipeEngine::OrderByContainer`
  + `StationName` regroup that order by station (" (Placeable)" merged with the normal station, no container
  last) and keep a recipe after any queued recipe that makes one of its components (on a loop, the first
  waiting recipe goes next). **Group by container** checkbox (`groupByContainer`, off by default) on the
  Queue tab, which also gained a **Container** column and lists rows in guide order. Tests: interleaved
  Forge/Kiln recipes come out grouped with the same plan cost; a parent after its sub-combine maker.

---

## P3 — More inventory sources

### - [x] 13. Mule / alt inventories

- **Why:** most crafters keep materials on mules. Today only the selected character's inventory counts.
- **Found in:** ShareCraft Crafter + Box roles, `frmCharSelect.cs`, `frmSupplies.cs` "Supplies to
  Retrieve" (`Sharecraft/system.md` §6B).
- **Current state:** `EQFileParser::FindCharacters` already lists every `Name_server` in the EQ folder;
  `EQFileParser::LoadCharacter` loads one. `DumpFileWatcher` watches one character.
- **Files:** `src/core/Config.hpp` (`std::set<std::string> extraInventoryCharacters`),
  `src/parsers/EQFileParser.hpp/.cpp`, `src/models/CharacterState.hpp` (keep which character holds
  what), `RecipeEngine::Holdings`, Bank/Depot pull tabs in `MainWindow.cpp`, `DumpFileWatcher::Watch`.
- **Approach:** in Settings, list the other characters on the **same server** with checkboxes; merge
  their inventories into a separate "Alts" bucket with its own toggle; show `Character — Location` in
  the pull lists.
- **Done when:** a checked alt's items are used by the plan, the pull list says which alt and slot,
  and auto-reload notices changes to the alt's file.
- **Outcome (2026-12-20, 0.3.0):**
  - Own stock is always taken first; alt stock (`ItemHoldings::alt`, `CharacterState::altStacksById`) is the
    last pool in `RecipeEngine::TakeFromPools`.
  - `AppConfig::extraInventoryCharacters` + `includeAlts`; Settings lists same-server alts with checkboxes.
  - Only alt Inventory, Bank and Depot count; shared bank, Hoard and keyring are skipped (account-wide or
    not transferable), so nothing is double-counted.
  - New **Alts** results tab with `Name_server - Slot` per pull line; `DumpFileWatcher` watches alt files.
  - Tests in `tests/verify_sample.cpp`.

### - [x] 14. Guild bank inventory

- **Why:** EQRecipes counts guild bank items too.
- **Found in:** EQRecipes "also works with GuildBank.txt" (`Website Version/eqrecipes.txt`).
- **Files:** `src/parsers/EQFileParser.cpp` (new parse function), `Config.hpp` toggle, new bucket.
- **Approach:** get a sample `/outputfile guildbank` file first (none in `Project Design INFO`), then
  parse it like the inventory dump.
- **Done when:** with the toggle on, guild bank items count and show in pull lists as "Guild bank".
- **Outcome (2026-12-20, 0.3.0):** `EQFileParser::ParseGuildBankDump` reads `<Name_server>-GuildBank.txt`
  by header name. Verified against a real dump (`Deflub_bristle-GuildBank.txt`: columns `Location, Name,
  ID, Count, Permission`). The `Permission` column decides what can be withdrawn: only `Public`,
  `Public If Usable` or the character's own name count; `View Only` and other players' names are skipped
  (43 of 8,501 units in the sample). New `GuildBank` bucket, **Guild bank** toggle (off by default, guild
  property), taken last after alts, listed on the **Housing & guild** tab as `Guild bank - Bank-015`.
  Auto-reload watches the file.

### - [x] 15. Real estate inventory

- **Why:** players store materials in housing crates.
- **Found in:** ShareCraft `-RealEstate.txt` merge (`Sharecraft/system.md` §6B item 3); EQRecipes.
  Format: tab-separated `RealEstateName, RealEstateLocation, ItemName, ID, Count, Status, ItemOwner`
  (from `/outputfile realestate`).
- **Files:** same as #14.
- **Done when:** with the toggle on, stored (not placed) crate items count, labeled with the plot name.
- **Outcome (2026-12-20, 0.3.0):** `EQFileParser::ParseRealEstateDump` reads
  `<Name_server>-RealEstate.txt` by header name, skipping `Status = Placed`. Verified against a real dump
  (`Bigstomp_bristle-RealEstate.txt`: columns `RealEstateLocation, RealEstateName, ItemName, ItemOwner,
  Status, ID, Count`; 1,011 `Stored` rows = 10,269 units, 227 `Placed` rows skipped). Housing dumps from
  **every character on the same server** count (a plot listed by two characters is not doubled). New
  `RealEstate` bucket, **Housing crates** toggle (on by default), taken after the depot and before alts,
  listed on the **Housing & guild** tab by the `RealEstateName` path (e.g. `Willow Bridge Woods, 102
  Brimming Heights, Hermit's Hideaway, Estate Storage Crate (Bigstomp)`). Auto-reload watches the files.

---

## P4 — Search and usability

### - [x] 16. Better search syntax

- **Why:** power users want `#12345` (exact recipe or item ID), `!word` (exclude), and `OR` / `,`.
- **Found in:** ShareCraft `General.FilterBySearchFragment` (`Sharecraft/system.md` §8A).
- **Current state:** plain contains-match in `RecipeEngine::PassesFilters`
  (`src/logic/RecipeEngine.cpp` ~line 347, `ContainsCaseInsensitive` on recipe name and component names).
- **Files:** `src/core/TextUtil.hpp` (small query parser), `RecipeEngine::PassesFilters`, toolbar search
  hint text in `MainWindow.cpp` (~line 943), `tests/verify_sample.cpp`.
- **Done when:** tests cover `#id`, `velium, !enchanted`, and `cultural OR template`, and plain searches
  behave exactly as before.
- **Outcome (2026-12-20, 0.3.0):** `ParseSearchQuery` / `SearchQuery` in `TextUtil.hpp` (OR of
  comma/`AND` groups, `!` exclusions, `#id` matching recipe ID, output item ID or component item ID),
  cached per search text in `RecipeEngine::PassesFilters`. Search box tooltip explains the syntax. Tests on
  the real catalog: plain `Velium` unchanged (960), `velium, !enchanted` (842), `cultural OR template` is
  the exact union, `#id` finds the recipe. `#id` still respects the selected tradeskill and filters.

### - [x] 17. Travel routes for non-PoK zones

- **Why:** when a vendor or farm zone isn't in PoK, players need the fastest way there.
- **Found in:** ShareCraft `TK_Travel` / `frmTravelRoutes.cs` (`Start From`, `Stop 1..7`)
  (`Sharecraft/system.md` §3A item 8, §8E).
- **Files:** new `zone_routes` table or JSON in `data/`, tooltips in the Shopping and Missing tabs.
- **Approach:** start with a hand-made list for the zones that appear in `vendors.zone_short_name` and
  `items.farm_zone`, most-used first.
- **Done when:** hovering a non-PoK zone shows a route such as "Guild Hall portal → Stonebrunt Mountains".
- **Outcome (2026-12-20, 0.3.0):** `src/core/ZoneRoutes.hpp` (`kZoneRoutes`, `FindZoneRoute`) with 18
  routes built from tested travel hops (PoK book doors, Guild Lobby Magus NPCs, zone-to-zone walks). The Bazaar (via Guild Lobby), Feerrott and Barren Coast routes are inferred,
  because the scripts use `/travelto` for them, and should be checked in game. Covers every non-PoK zone that sells something (Barren
  Coast, Crescent Reach, Stratos, Bazaar, Thurgadin, Plane of Tranquility, West Freeport) plus farm zones
  such as the Abysmal Sea, Halas, Everfrost and Oggok. Hover tooltips on the Shopping zone header and
  zone column, the Missing tab zone, and the Crafting Guide buy line. Names match with or without "The"
  or a `[ToV]` tag. **Remaining:** most of the ~370 farm zones still have no route; add them to
  `kZoneRoutes` as they are confirmed.

### - [x] 18. Recently viewed recipes

- **Why:** quick access to recipes you keep coming back to.
- **Found in:** ShareCraft `Favorites.cs` frecency score:
  `recency = 1 / (1 + max(0, ageDays / 3))`, `freq = (1 + ln(1 + count))^0.35`, `score = recency × freq`
  (`Sharecraft/system.md` §8D).
- **Files:** `Config.hpp` (recent list with timestamp and count), a **Recent** tab next to
  Favorites in `MainWindow.cpp`.
- **Done when:** the Recent tab is ordered by that score and survives restarts.
- **Outcome (2026-12-20, 0.3.0):** `AppConfig::recentRecipes` (`RecentView{lastViewed, count}`,
  saved as `[id, unixSeconds, count]`), `RecentScore` / `RecentOrder` / `RecordRecentView` in `Config.hpp`
  (keeps the best 50). Opening a recipe records a view; a **Recent** tab next to Favorites (same columns,
  shared `DrawRecipeListTable`) with a **Clear** button.

### - [x] 19. Export the unknown recipe list

- **Why:** players share or print their "still need" list.
- **Found in:** Soulbanshee's `Parse-Recipes.ps1` (exports per-skill HTML/Excel with EQTC and ZAM
  links and a Learned column; options "Select save file format", "HTML paging").
- **Current state:** CSV export exists only for shopping, pull and missing lists
  (`MainWindow::SaveExport`, `src/ui/MainWindow.cpp` ~line 340).
- **Files:** `RecipeEngine` (new `UnknownCsv`), Export button above the Unknown table.
- **Done when:** the export writes `exports/<character>-unknown-<stamp>.csv` with skill, name, trivial,
  expansion, source, cost, and EQTC/ZAM links.
- **Outcome (2026-12-20, 0.3.0):** `RecipeEngine::UnknownCsv` + `RecipeSourceText` ("Book: title
  (vendor, zone)", "NPC: ...", "Cultural combine", "Combine"). **Export CSV** button above the recipe list
  saves the visible rows (current filters and sort) as `<character>-unknown-<stamp>.csv`
  (`-recipes-` in Crafting mode). Columns: Skill, Recipe ID, Name, Trivial, Expansion, Source, Counts
  toward 350, Status, Missing Cost (cp), Missing Cost, EQTC URL, ZAM URL.

### - [x] 20. Vendor faction warnings

- **Why:** a few vendors won't sell unless your faction is high enough.
- **Found in:** the source catalog's `VendorLocations.VendorFaction` / `VendorFactionRequired`.
- **Current state (mostly done):** `import_recipe_catalog.py` (~line 363) already writes
  "Faction: X (Y or better)" into `vendors.notes`, and the Shopping tab shows vendor notes. The source
  only has 5 such vendors (Ping Fuzzlecutter — Coalition of Tradefolk, Indifferent; four Thurgadin
  vendors — Coldain, Apprehensive).
- **Remaining:** show a visible warning pill (not just a note) and optionally prefer other vendors.
- **Done when:** shopping lines from these vendors show a faction warning.
- **Outcome (2026-12-20, 0.3.0):** `Vendor::FactionRequirement()` reads the "Faction: ..." note;
  `ShoppingLine::faction` is filled in `FinishPlan`. The Shopping tab shows a red **faction** pill on each
  item and "needs Coldain (Apprehensive or better)" next to the vendor; the Crafting Guide buy tooltip says
  it too. `BestOffer` now ranks faction-locked vendors after other vendors (none of the 4 current faction
  vendors' items has another seller yet, so today's plans are unchanged).

### - [x] 29. Save and load named queues

- **Why:** players work on several goals at once (e.g. "Tailoring PoK only", "bank clean-out") and want
  to switch between them, or share a list with guildmates.
- **Found in:** ShareCraft `frmCraftListImport.cs` CSV lists with columns `Runs, RecipeID, Recipe`
  (`Sharecraft/system.md` §2).
- **Current state:** one queue per mode, saved in `eq_artisan_tracker.json` (`queuedRecipes` for AP mode,
  `craftQueue` recipe ID → quantity for Crafting mode). No import or export.
- **Files:** new `queues/` folder next to `exports/`, `RecipeEngine` or a small helper for the CSV
  (read and write), Queue tab buttons in `src/ui/MainWindow.cpp` (`DrawQueueTab` ~line 4203),
  `tests/verify_sample.cpp`, `.gitignore`, `System.md` §4.
- **Approach:** **Save as...** writes `queues/<name>.csv` with `Runs,RecipeID,Recipe` (ShareCraft's format,
  so their lists load too). **Load** lists the saved files and either replaces or adds to the current queue.
  Match rows by `RecipeID`, falling back to the recipe name, and report rows that don't match. In AP mode,
  `Runs` is ignored. In Crafting mode it becomes the Make amount (`Runs × yield`).
- **Done when:** a saved queue loads back identically in both modes, a ShareCraft-style CSV loads, and
  unknown rows are reported instead of silently dropped.
- **Outcome (2026-12-20, 0.3.1):** `RecipeEngine::QueueCsv` / `ParseQueueCsv` (`QueueImport`: matched rows plus
  unmatched lines; quoted fields, optional BOM, header columns in any order). Queue tab **Save as...**
  (name box, warns before replacing) and **Load...** (saved files with **Replace queue** / **Add to queue**
  / **Delete**, and the result with up to 10 unmatched rows). Files go in `queues/` next to the exe
  (added to `.gitignore`). Tests: a round trip with a 3-run multi-yield recipe, and a ShareCraft-style file
  (header reordered, name-only row, bad Runs, unknown row).

---

## P5 — Live tracking

### - [x] 21. Live EverQuest log watcher

- **Why:** check off crafting guide steps and update progress the moment a recipe is learned,
  without re-running `/outputfile recipes all`.
- **Found in:** ShareCraft `LogMiner.cs` (reads `Logs\eqlog_<Char>_<Server>.txt` incrementally by byte
  offset) (`Sharecraft/system.md` §8G and the "Bonus Opportunity" note there).
- **Lines to watch:** `You have learned the recipe <Name>!` and
  `You have fashioned the items together to create something new: <Item>`.
- **Files:** new watcher next to `DumpFileWatcher` (`src/parsers/EQFileParser.hpp/.cpp`), a temporary
  "learned this session" set in `CharacterState`, Crafting Guide in `MainWindow.cpp`, a Settings toggle.
- **Approach:** remember the file size at start, read only new lines every 2 seconds, match recipe names
  with `NormalizeName`, and clear the session set when a fresh `/outputfile` dump loads.
- **Done when:** learning a recipe in game updates the guide and progress within a few seconds.
- **Outcome (2026-12-20, 0.3.0):** `EQFileParser::ParseLogLine` / `LogPath` and a new `EqLogWatcher`
  (starts at the end of the file, reads only appended bytes every 2 s, keeps a half-written last line,
  starts over if the log is replaced, reads at most the last 4 MB). `RecipeEngine::ResolveLearnedRecipe`
  maps the name to an unknown catalog recipe (queued or open recipe first, then counting, then lowest id).
  `MainWindow` adds it to the character's learned list, so progress, guide pills and lists update at once;
  the session set (kept in `MainWindow`, not `CharacterState`) is re-applied after every reload and drops a
  recipe once a fresh recipe dump lists it. "Fashioned" lines are counted per item and shown as an
  "N / M made" pill on Crafting Guide steps. **Watch log** checkbox next to Auto-reload (`watchLog`, on by
  default; needs `/log on` in game).

### - [x] 30. Foraged, fished and looted items from the log

- **Why:** items picked up while playing should drop off the Missing list right away, the same way
  purchases already drop off the shopping list, without a new `/outputfile inventory`.
- **Found in:** ShareCraft `LogMiner.cs` patterns (`Sharecraft/system.md` §8G).
- **Lines to watch:**
  - Loot (confirmed in `Possible Skillup in log/eqlog_Deflub_bristle.txt`, 72 lines):
    `--You have looted a Glowgem from a hungry predator's corpse.--`, also `an <Item>` and
    `<N> <Item>` (e.g. `--You have looted 3 Gigyn Eye from a fledgling gigyn's corpse.--`). Only lines that
    start with `--You have looted`; `--<Name> has looted ...` is another player.
  - Forage: `You have scrounged up <Item>.` / `You have luckily scrounged up <Item>.`
  - Fishing: `You caught <Item>!` / `You luckily caught <Item>!`
  - Ground spawn: `You picked up <Item>.`
  - The forage, fishing and ground-spawn lines are not in the sample log, so check their exact wording
    in game before relying on them.
- **Current state:** `EQFileParser::ParseLogLine` (`src/parsers/EQFileParser.cpp` ~line 487) handles
  learned recipes, combines, skill-ups and purchases. Purchases go into `MainWindow::sessionPurchases_`,
  are added as "Bought (EverQuest log)" stacks, and are dropped once a newer inventory dump loads
  (`MainWindow.cpp` ~lines 358–370).
- **Files:** `src/parsers/EQFileParser.hpp/.cpp` (new `LogEvent` kinds), `MainWindow` (generalize
  `sessionPurchases_` to session gains with a source label: Bought, Looted, Foraged, Fished, Picked up),
  `RecipeEngine::ResolveItemByName` (prefer items on the Missing list, as it already prefers shopping-list
  items for purchases), `tests/verify_sample.cpp`, `System.md` §3A.
- **Done when:** looting an item on the Missing list lowers its count within a few seconds, it stays
  counted through reloads until a newer inventory dump, and tests cover each line format (including
  `a` / `an` / a number, and ignoring other players' loot).
- **Outcome (2026-12-20, 0.3.1):** four new `LogEvent` kinds (`Looted`, `Foraged`, `Fished`, `PickedUp`). Gains are kept in
  a separate `MainWindow::sessionGains_` (not merged into purchases, so the Shopping List's "Bought this
  session" total stays purchases only) and added as "<How> (EverQuest log)" stacks with the same
  newer-dump rule. Names the catalog doesn't know (most loot) are skipped. `ResolveItemByName` now also
  prefers Missing-list items. Tests cover `a` / `an` / `3` loot, other players' loot, and the forage,
  fishing and ground-spawn wording from ShareCraft. The forage / fishing / ground-spawn wording still
  needs an in-game check.

---

## P6 — Catalog checks (`scripts/verify_recipes.py`)

Ideas from ShareCraft's `frmRecipeTest.cs` (`Sharecraft/system.md` §7). Already done: cycle detection,
broken sub-combine links, zero quantities, empty recipes.

### - [x] 22. Checker: ingredients with no source

- **Rule:** a component of a counting recipe that is not vendor-sold, has no `sub_recipe_id`, is not
  craftable, and has no `farm_zone`/`farm_action` → **warning**.
- **Done when:** the check exists and prints the most-used items first.
- **Outcome (2026-12-20, 0.3.0):** Added to `scripts/verify_recipes.py` (`Non-vendor, non-craftable component in a counting recipe has no source`, ordered by `uses DESC, item_id`; currently 78 items after #2).

### - [x] 23. Checker: pass sub-combine errors up to parents

- **Rule:** if any sub-combine (followed recursively) fails a check, flag the parent recipe as well.
- **Done when:** the report lists affected parent recipes per failing sub-combine.
- **Outcome (2026-12-20, 0.3.0):** every error/warning check whose first column is a recipe ID, plus
  sub-combine loops and a new any-recipe "No source for <item>" rule, marks the recipe as failing; the
  failures are followed up the sub-combine links to every parent. The report lists each failing sub-combine
  (most counting parents first) with its reasons and example parents. Today: 310 failing sub-combines
  affect 2,501 parent recipes, 251 of them counting. Biggest: Prismatic Palladium Bar (no source for
  Scale Ore, 110 counting Jewelcrafting recipes), Mounted Jacinth (Jacinth, 25), Shade Silk Thread
  (Shadeling Silk, 16). These items are new data-gap targets: #22 only looked at counting recipes' own
  ingredients, not at sub-combines'. Worksheet for filling them by hand: `data/unsourced_items.csv`
  (`scripts/manual_sources.py export` / `import --apply`; ZAM returns 403 to scripts). Shadeling Silk has
  its zone; the other 121 are "Farm - see ZAM" with their ZAM/Lucy link (3 not on ZAM yet use a ZAM
  search). Counting recipes affected: 251 -> 0. The 245 failing sub-combines left only feed non-counting
  recipes. Replace "see ZAM" with real zones over time by editing `data/item_sources.json`.

### - [x] 24. Checker: compare totals against other catalogs

- **Why:** catches missing or extra recipes after a data refresh.
- **Reference totals (EQRecipes website, Dec 2026):** Alchemy 649, Baking 861, Blacksmithing 2367,
  Brewing 415, Fishing 180, Fletching 1089, Jewelcrafting 1645, Poisonmaking 816, Pottery 2281,
  Research 4174, Tailoring 2388, Tinkering 878.
- **Ours today:** Jewelcrafting 1673 (+28), Blacksmithing 2369 (+2), Poisonmaking 817 (+1),
  Fletching 1088 (−1), Research 4173 (−1); the others match.
- **Done when:** the script prints the difference per skill, and the Jewelcrafting +28 is explained
  (possibly the 21 "Unspoken Odds" recipes from #5).
- **Outcome (2026-12-20, 0.3.0):** `verify_recipes.py` prints ours vs. EQRecipes with the difference
  per skill (`EQRECIPES_TOTALS`; the site's totals were re-checked and are unchanged). Jewelcrafting +28:
  all 30 Favors of Fortune "Unspoken Odds" augments come from EQ Traders' reverse search with no game
  recipe ID (placeholder IDs 800,000,000+), so EQRecipes, which matches by game recipe ID, can't count
  them. Without them we have 1,643, which is **2 fewer** than EQRecipes. EQRecipes has no browsable list
  (only Recipes.txt upload), so those 2 recipes are not identified yet. Likely 2 of the Unspoken Odds
  recipes with real IDs on EQRecipes, or 2 recipes we lack. The small ±1/±2 gaps in Poisonmaking,
  Fletching, Blacksmithing and Research are also still open.

---

## P7 — Research (needs in-game checks)

### - [ ] 25. Confirm per-point recipe spread in game

- **Why:** sources only give each skill's total to reach 350. For the nine non-front-loaded skills the
  app spreads that total evenly (`ceil(points × total / 50)`, `src/models/Tradeskill.hpp`), which is
  an assumption.
- **Also check:** Fishing total. ShareCraft and EQRecipes say 122; Adetia's Fishing sheet
  (`Reciepes Up to CoV/Path to 250 Fishing ...xlsx`) says 123. Alchemy (562 vs 563) and
  Tinkering (791 vs 786) also differ in the old `TS-Template.xlsm`.
- **How:** for any character, note the real in-game skill and the known-recipe count from the app;
  if the app's skill is off, adjust that skill's entry in `kProgressionCurves`.
- **Done when:** at least one reading per skill matches, or the curve is adjusted.
- **Progress (2026-12-20, 0.3.0):** readings are now collected in the app. The dashboard's **Game**
  column takes a typed-in skill; `You have become better at <Skill>! (<N>)` log lines past the cap are saved
  too, but wait for the next `/outputfile recipes` (recipe books teach recipes without a log line, so the
  count at the skill-up can be stale). **Skill checks...** lists every reading with the app's estimate
  and the known-count range the curve links to that skill, and copies them as a table. Saved in config
  (`skillReadings`). First reading: Deflub Blacksmithing 311 with 833 known — matches.
  **Remaining:** readings for the nine evenly spread skills, then adjust `kProgressionCurves` where off.
- **Log evidence (Deflub, 2026-12-20, `Project Design INFO/Possible Skillup in log`):** a book scribe prints
  its skill-up about 5 s after the purchase and nothing else (no "learned" line). Diffing the 12-19 and
  18:10 dumps shows every new recipe comes from a book bought in the log, so counts can be rebuilt:
  Tailoring 1451 -> 1514 (+63 from *The Articles on Holding*) gave ONE message, `(313)` at 13:07, but the
  curve expects 313..316 over that range; Pottery 1228 -> 1255 (+1, +12, +14 from three books) gave one
  message, `(313)`, after the last book, and the curve expects 313 at 1255. Blacksmithing 761 -> 833 (three
  books) gave one `(311)`, as the curve expects. Deflub did no tradeskills after scribing, so the 18:10
  dumps in `D:\Everquest` are the counts for those messages: Tailoring 1514 = 313, Pottery 1255 = 313,
  Blacksmithing 833 = 311.
- **Curve change (2026-12-20):** Pottery and Blacksmithing already matched. Tailoring did not (the old curve
  gave 316 at 1514), and no late rate fits with 12 front points, so it is now 13 front points with 15.5
  per point after (fits 1451 = 312 and 1514 = 313 for rates 15.25..15.65). This rests on one reading
  (assumes the single `(313)` message is the real skill, not the first of several points). Pottery and
  Blacksmithing each fit many curves, so more readings are still wanted for all skills, especially
  mid-range ones.

### - [ ] 27. Confirm disputed recipes in game

- **Why:** a few counting recipes may not count, may not teach a recipe, or may be impossible to make
  now. The planner could send players after them.
- **Found in:** Adetia's Path to 350 Master List sheets (`Reciepes Up to CoV/*.xlsx`; legend: "DNC = Does
  Not Count, DNL = Does Not Learn", plus `EXTINCT`, `KARANA ONLY`), cross-checked by name against our
  `counts_toward_350` and Soulbanshee's newer `RecipeFiles/*.txt`.
- **Already settled:** Adetia marks about 96 of our counting recipes DNC (72 Tailoring "Unexpanded
  Tailored ... Belt Pouch / Tool Belt", 14 Blacksmithing, 6 Pottery, 3 Fletching, 1 Baking). Soulbanshee's
  2024 list counts 93 of them, so our data is probably right and Adetia's sheets (up to CoV) are out of
  date. The source catalog's `DNC` note on 44 Research `Rk. II` scrolls is also not "Does Not Count": Soulbanshee counts all 44.
- **Still disputed:**

  | recipe_id | Recipe | Skill | Source says |
  | :-- | :--- | :--- | :--- |
  | 78707 | Glorious Charm of Derived Foundation | Pottery | DNC (Adetia); not in Soulbanshee |
  | 78631 | Glorious Charm of Physical Foundation | Pottery | DNC (Adetia); not in Soulbanshee |
  | 78676 | Glorious Charm of Spiritual Foundation | Pottery | DNC (Adetia); not in Soulbanshee |
  | 64495 | Shrunken Skull Necklace | Jewelcrafting | EXTINCT (Adetia) |
  | 724 | Faceted Hyacinth | Jewelcrafting | DNL (Adetia) |
  | 63664 | Steel Fletch | Blacksmithing | KARANA ONLY (Adetia) |
  | 63662 | Steel Arrowshafts | Blacksmithing | KARANA ONLY (Adetia) |
  | 63665 | Steel Working Knife | Blacksmithing | KARANA ONLY (Adetia) |

- **How:** check each on EQ Traders / ZAM and, where possible, in game. For confirmed cases, set
  `counts_toward_350 = 0` or `is_skipped = 1` through a fix list in `scripts/import_recipe_catalog.py` so a
  rebuild keeps it, and note the reason in `recipes.notes`. "KARANA ONLY" probably means one server and
  may just need a note.
- **Done when:** every row above is confirmed or fixed, and `verify_recipes.py` totals are rechecked.
- **Progress (2026-12-20, online check):**
  - **Steel Fletch / Arrowshafts / Working Knife — settled.** "KARANA ONLY" means the deity, not the
    server: EQ Traders says "This combine can only be made by Karana worshipers", and each needs a
    No Trade *Mark of Karana* from Qaelin Hailstorm in Surefall Glade. They still count; the note
    "Karana worshippers only (needs a Mark of Karana)" is now in `recipes.notes` (shown in recipe
    details) through `RECIPE_NOTE_FIXES` in `scripts/eqtc_fixes.py`. The app has no deity setting.
    Steel Arrowheads (63661) is Karana-only too (found in #31).
  - **Glorious Charm of Derived / Physical / Spiritual Foundation — still open.** EQ Traders lists them
    as normal Pottery 503 combines ("You must purchase and scribe Glorious Charms"); the results are
    race-locked charms (Derived = DWF), but nothing says the combine doesn't count. Needs an in-game try.
    Since #31 they are linked to the Glorious Charms book, like their siblings.
  - **Shrunken Skull Necklace — still open.** EQ Traders and EQ Nexus still list the Shrunken Skull as
    a drop (an aneuk ebonspirit in Vxed, An Aneuk Glyphcaller in Riwwi), so "EXTINCT" is not confirmed.
  - **Faceted Hyacinth — still open.** Listed as a normal Jewelcraft combine (trivial 235, or 255 on
    some sites); nothing online says whether it teaches a recipe. Needs an in-game try.

---

## Intentionally out of scope

- In-game automation (auto-buy, auto-craft, navigation): not part of a planning tool.
- Soulbanshee's other parsers: achievements, collectibles, missing spells, special AAs.
- ShareCraft's online shared database, crowdsourced drop mining, and Lucy item stat scraping.
- Tradeskill trophies and quest-container recipes (`TrophyTable`, `Master_Quest_Table`): they don't
  count toward post-cap points.
- Vendor sell-back prices (`SellTable`): only 129 counting-recipe outputs have one, too few for a
  net-cost feature. `RVendorTable` (104 extra Tabben Bromal / Saria Bromal offers): every item is
  already sold by another vendor.

---

## Completed

- [x] **Exact 350/250 recipe totals for all 12 skills** — Fishing 122, Brewing 302, Alchemy 562,
  Poisonmaking 543, Baking 698, Tinkering 791, Fletching 876, Jewelcrafting 1279, Blacksmithing 1939,
  Pottery 2014, Tailoring 2078, Research 2570. (2026-12-20, 0.3.0)
- [x] **#1 Fill missing recipe expansions** — "Not set" filter choice plus 577 expansions filled from
  EQ Traders; 2,299 counting recipes have no expansion in any source. (2026-12-20, 0.3.0)
- [x] **#2 Fill missing ingredient sources (farm info)** & **#22 Checker: ingredients with no source** —
  572 of 650 unsourced items filled (650 → 78), clickable verified ZAM/Lucy links across 39,302 items,
  and warning check in `verify_recipes.py`. (2026-12-20, 0.3.0)
- [x] **#3 Price the 72 unpriced vendor offers** — confirmed all 72 offers (53 items) cost `"0 Money"` in
  EverQuest, added `vendor_items.is_free`, and displayed `"Free"` across the UI and exports (`72 → 0`
  unpriced offers). (2026-12-20, 0.3.0)
- [x] **#4 Add locations for 9 vendors** — added EQ Traders / Allakhazam `/waypoint` coordinates for all 9
  remaining vendors (`9 → 0`) plus a warning check in `verify_recipes.py`. (2026-12-20, 0.3.0)
- [x] **#5 Fix 21 recipes with no output item** — resolved all 21 `Unspoken Odds` Jewelcrafting output item
  IDs (`173971..174000`, `21 → 0` missing). (2026-12-20, 0.3.0)
- [x] **#6 Link recipe books by item ID** — added `recipes.scribe_item_id`, linked all 85 books across
  1,938 recipes at import (`BOOK_ITEM_PRICES` preserved on full rebuild), and updated `MissingBooks` +
  `verify_recipes.py`. (2026-12-20, 0.3.0)
- [x] **#7 Limited-stock vendor flag** — added `vendor_items.is_limited`, preferred unlimited vendors in
  `BestOffer`, and added `limited` warnings in the Shopping tab, Crafting Guide, CSV, and text exports.
  (2026-12-20, 0.3.0)
- [x] **#8 "Queue everything I can make right now" scanner** — added `SelectCraftableSet` with a trial undo
  journal (`TrialJournal`) plus **Queue all I can make** and **Queue all I can make with vendor items**
  buttons (~56 ms across all 44,890 recipes). (2026-12-20, 0.3.0)
- [x] **#9 "Uses my drops" filter** — added `AppConfig::usesMyDrops` and `RecipeEngine::UsesOwnedDrop`
  (including interchangeable items and recursive sub-combines, ignoring merchant items). (2026-12-20,
  0.3.0)
- [x] **#10 "How many can I make?" readout** — added cached `CountInventoryRuns` readout and missing
  `dropped / vendor` breakdown in the recipe details header. (2026-12-20, 0.3.0)
- [x] **#11 Caster enchantment sub-combines** — added `enchantments` / `enchantment_components` tables (26
  Enchanter spells/abilities), **I can cast enchant spells** toggle, and `Enchant` steps without affecting
  350 skill counts. (2026-12-20, 0.3.0)
- [x] **#12 Choosing between alternate recipes** — upgraded `BestSubRecipe` to prefer fewest missing items
  and lowest vendor cost per yield, and added user-pinned **Sub-recipe** choices saved in config.
  (2026-12-20, 0.3.0)
- [x] **#13 Mule / alt inventories** — other characters' bags, bank and depot are used as backup stock after
  the selected character's own, with an **Alts** pull tab and auto-reload. (2026-12-20, 0.3.0)
- [x] **#14 Guild bank / #15 Real estate inventory** — `-GuildBank.txt` and `-RealEstate.txt` dumps count
  (stored crate items only), with toggles and a **Housing & guild** pull tab. (2026-12-20, 0.3.0)
- [x] **#16 Better search syntax** — `,` / `AND`, `!` exclude, `OR`, and `#id` in the search box.
  (2026-12-20, 0.3.0)
- [x] **#17 Travel routes** — PoK routes for every selling non-PoK vendor zone and common farm zones, from
  tested travel hops, shown as hover tooltips. (2026-12-20, 0.3.0)
- [x] **#18 Recently viewed recipes** — **Recent** tab ordered by ShareCraft's frecency score, saved in config.
  (2026-12-20, 0.3.0)
- [x] **#19 Export the unknown recipe list** — **Export CSV** button with skill, source, cost and EQTC/ZAM
  links. (2026-12-20, 0.3.0)
- [x] **#20 Vendor faction warnings** — red faction pill and vendor note on shopping lines; faction-locked
  vendors ranked last. (2026-12-20, 0.3.0)
- [x] **#21 Live EverQuest log watcher** — recipes learned in game show as learned within seconds, and
  combines are counted on Crafting Guide steps. (2026-12-20, 0.3.0)
- [x] **#23 Checker: pass sub-combine errors up to parents** — failing sub-combines are followed up to
  every parent recipe (310 sub-combines, 251 counting parents today). (2026-12-20, 0.3.0)
- [x] **#24 Checker: compare totals against other catalogs** — per-skill diff against EQRecipes; the
  Jewelcrafting +28 is the 30 EQ Traders-only Unspoken Odds recipes (−2 left unexplained).
  (2026-12-20, 0.3.0)
- [x] **#26 Race setting for race-only recipes** — **Race** dropdown in Settings hides recipes only
  another race can make (30 counting Tailoring robes). (2026-12-20, 0.3.1)
- [x] **#28 Sort queue and guide by container** — **Group by container** on the Queue tab orders the
  queue, plan and guide station by station. (2026-12-20, 0.3.1)
- [x] **#29 Save and load named queues** — **Save as...** / **Load...** on the Queue tab, ShareCraft
  `Runs,RecipeID,Recipe` CSV format. (2026-12-20, 0.3.1)
- [x] **#30 Foraged, fished and looted items from the log** — gained items count as in your bags right
  away and drop off the Missing list. (2026-12-20, 0.3.1)
- [x] **#31 Fix data found by the EQ Traders full recipe lists** — 20 yields, about 100 returned/used-up
  tools, 3 ingredient lists, 2 real recipe IDs, 6 books and 14 notes, plus a checker. (2026-12-21, 0.3.1)
- [x] Sub-combines followed 10 deep (was 4) plus an `eq_verify` check that no craftable item is cut off;
  Crafting Guide vendor `/waypoint` copy, EQResource item link and auto-advancing steps; **Mark scribed**
  on the Missing Books list; Vanadium Studs book link removed. (2026-12-21, 0.3.2)
- [x] Dragon's Hoard, Collection Depot and socketed augments classified correctly in the inventory parser
- [x] Leftover sub-combine output reused by later recipes
- [x] Recipes learned as sub-combines of other queued recipes pruned from the queue
- [x] Catalog checks: cycles, broken sub-combine links, zero quantities, empty recipes
- [x] Recipe book vendor `/waypoint` copy and four missing book vendor locations (0.2.1)
