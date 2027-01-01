# EQ Artisan — Work Tracker

What is left to do, based on a review of everything in `Project Design INFO/` (ShareCraft analysis, EQRecipes
website, the source recipe catalog `Artisan.db`, Soulbanshee's Parsers, the old `TS-Template.xlsm`, Adetia's
Path to 350 spreadsheets, and the EQTraders notes).

**How to use this file:** the file has three parts: **Open work** (full details), **Intentionally out of
scope**, and **Completed** (one entry per item, grouped by release). When an item ships, tick it, add a
one-line entry under the right release in **Completed**, and move its full write-up to
[ROADMAP-ARCHIVE.md](ROADMAP-ARCHIVE.md). Each write-up lists why it matters, where the idea came from, what
exists today, which files to touch, a suggested approach, and how to know it is done.

Last reviewed: 2027-01-01 (app version 0.4.6). A second scan of `Project Design INFO/` added items 26–31.

**Status:** 29 of 31 items are done. Open: #25 and #27, both need in-game checks.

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

## Open work

Both items need a character in game, so they cannot be settled from the files alone.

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

One line per item. Full write-ups are in [ROADMAP-ARCHIVE.md](ROADMAP-ARCHIVE.md).

### 0.4.6 (2027-01-01)

- [x] Each character keeps its own class, race, enchant setting, queues, alt inventories, and skipped recipes; older settings files are migrated. (2027-01-01, 0.4.6)
- [x] Shopping List **Keep on top**, **Undo clear** for the queue, and inline filters on Known, Tools, and Missing Recipe Books. (2027-01-01, 0.4.6)
- [x] Crafting Guide quantity crash, extra container stations, known-recipe status in Crafting mode, and skip-list rebuild. Recipe lists stay responsive from catalog, search, and table caches. (2027-01-01, 0.4.6)

### 0.4.5 (2026-12-30)

- [x] No Trade items on alts or in the guild bank no longer count as backup stock; 1,638 of 11,332 materials are marked No Trade from the EQItems dump and EQResource. (2026-12-30, 0.4.5)
- [x] Recipe names that did not match the in-game learned name were corrected, including cookie-cutter recipes, Eminent symbols, and the swapped Buckler/Spiked Shield IDs. (2026-12-30, 0.4.5)
- [x] AP mode matches learned recipes from the dump by recipe ID, with a name fallback only for placeholder catalog IDs. (2026-12-30, 0.4.5)

### 0.4.4 (2026-12-29)

- [x] Unexpanded Tailored Transcendent bag recipes are taught by Guide to Transcendent Bags, so Improved Ethernere Seals lists only its Pottery seal recipes. (2026-12-29, 0.4.4)

### 0.4.3 (2026-12-29)

- [x] Every Recipes column is sortable; the bottom panel is named **Materials Needed**; the search box has a clear X; the enchant-spells explanation is a `(?)` tooltip; first start shows a setup banner. (2026-12-29, 0.4.3)

### 0.4.2 (2026-12-26)

- [x] Search and Item Lookup find the container recipe from a finished Night of Shadows to Favors of Fortune weapon, augment, jewelry, or range idol; hover cards cover those slots too. (2026-12-26, 0.4.2)

### 0.4.1 (2026-12-26)

- [x] Crafting Guide hover cards show the finished Group and/or Raid weapon or augment; Settings can turn the same cards on for the Recipes lists; Settings > Updates links to the wiki. (2026-12-26, 0.4.1)

### 0.4.0 (2026-12-25)

- [x] Rebranded to **EQ Artisan**; update checks and releases now use `Neclub/EQArtisan`. (2026-12-25, 0.4.0)

### 0.3.9 (2026-12-24)

- [x] **Needs farming** chip in the recipe lists opens the farming list; Needs Farming items link to their
  EQ Traders item page; settings save safely with a backup and fall back to `%AppData%` when the app folder is
  read-only; installer downloads are checked against GitHub's SHA-256; `MainWindow.cpp` split by feature;
  tests use sample fixtures and run in GitHub Actions. (2026-12-24, 0.3.9)

### 0.3.8 (2026-12-23)

- [x] Jewelcrafting Duo recipes: Enchanted Refined/Honed bars plan the bar plus an Enchanter hand-off (or the
  cast when you can enchant); Crafting Guide **Needs farming** pill opens a farming list; the idle app uses
  almost no CPU; the Missing books glow lasts 5 seconds. (2026-12-23, 0.3.8)

### 0.3.7 (2026-12-23)

- [x] Searching a Night of Shadows to Favors of Fortune group/raid drop (e.g. Gilded Belt Buckle) lists the
  recipes for the containers it goes in; Item Lookup gets a **Containers to make** list; simpler search
  tooltip. (2026-12-23, 0.3.7)

### 0.3.6 (2026-12-22)

- [x] Crafting Guide step headers show the "make N" quantity in gold, turning green once the step is made.
  (2026-12-22, 0.3.6)

### 0.3.5 (2026-12-22)

- [x] Crafting Guide **Max** button: sets the Make amount to what owned farmed materials allow, vendor items
  bought, and opens the Shopping List when needed. (2026-12-22, 0.3.5)

### 0.3.4 (2026-12-22)

- [x] Crafting mode is now the first mode button and the default; Crafting Guide **Keep on top** option and a
  much narrower, fully wrapping guide window. (2026-12-22, 0.3.4)

### 0.3.3 (2026-12-22)

- [x] **Tools** tab (most used first, owned count, PoK-first vendors, make/farm source); Favors of Fortune
  merchant in Amaranth added (Etching Tools); Crafting Guide **Steps / Tree** view. (2026-12-22, 0.3.3)

### 0.3.2 (2026-12-21)

- [x] Sub-combines followed 10 deep (was 4) plus an `eq_verify` check that no craftable item is cut off;
  Crafting Guide vendor `/waypoint` copy, EQResource item link and auto-advancing steps; **Mark scribed**
  on the Missing Books list; Vanadium Studs book link removed. (2026-12-21, 0.3.2)

### 0.3.1 (2026-12-20 to 2026-12-21)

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

### 0.3.0 (2026-12-20)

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

### Before 0.3.0

- [x] Dragon's Hoard, Collection Depot and socketed augments classified correctly in the inventory parser
- [x] Leftover sub-combine output reused by later recipes
- [x] Recipes learned as sub-combines of other queued recipes pruned from the queue
- [x] Catalog checks: cycles, broken sub-combine links, zero quantities, empty recipes
- [x] Recipe book vendor `/waypoint` copy and four missing book vendor locations (0.2.1)
