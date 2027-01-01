# Changelog

All notable changes to EQ Artisan are recorded here.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and the project uses [Semantic Versioning](https://semver.org/). While the
version starts with `0.`, anything may change between releases.

## [Unreleased]

## [0.4.6] - 2027-01-01

### Added

- Each character now keeps its own class, race, enchant setting, queues, alt inventories, and skipped recipes. An older settings file is migrated automatically, and switching characters restores that character's profile.
- Shopping List has a **Keep on top** checkbox, matching the Crafting Guide.
- **Clear queue** can be undone with **Undo clear** until you add to or load a queue.
- Known, Tools, and Missing Recipe Books each have an inline filter box.
- The first-run setup banner can copy `/outputfile recipes all` and `/outputfile inventory`.
- The main window remembers its size and maximized state between runs.

### Changed

- Toolbar search waits briefly after typing before filtering, so recipe lists stay smoother while you type.
- Catalog load now pre-parses finished-item cards and builds name and container lookup indexes.
- Favorites, Recent, Queue, Known, and Tools reuse cached evaluations or sorts between frames.

### Fixed

- Hovering Make on an unqueued multi-yield recipe no longer crashes.
- Extra sub-combine containers in the Crafting Guide now list each station after `+`.
- In Crafting mode, a learned recipe still shows its craft status, including the clickable **Needs farming** pill.
- Skipping a recipe now rebuilds the list even when the skipped-recipe count stays the same.

## [0.4.5] - 2026-12-30

### Added

- New script `scripts/fetch_item_flags.py` records which materials are No Trade in `data/item_flags.json` (1,638 of 11,332), using the EQItems item dump and EQResource. `import_recipe_catalog.py` applies that file on a rebuild, and `verify_recipes.py` fails if the flags are missing.

### Changed

- AP mode now treats a recipe dump as learned by recipe ID. The name is used only for catalog recipes that still have a placeholder ID (`800,000,000` and up), such as the Unspoken Odds Jewelcrafting recipes whose game IDs are not known yet. The log still matches `You have learned the recipe ...` by name.

### Fixed

- Recipe names that did not match the in-game learned name, so AP mode could keep showing them as unlearned. Cookie-cutter recipes now use `Unfired Cutter (...)`, Eminent symbols use the dump suffixes `(Superb Animal Pelt)` and `(Superb Silk)`, recipe 35561 is `Battle Cam Parts (Sundered Blade)`, Veiled Legging Seal and Phlogiston Censer are spelled correctly, and Fletching recipes 27650/27651 have the Buckler and Spiked Shield ids the right way around. Kept in `scripts/eqtc_fixes.py` so a catalog rebuild keeps them.
- No Trade items held by an alt or in the guild bank no longer count as available, since they cannot be handed to your character. This covers plans, craft status, **Queue all I can make**, **Max**, and owned counts. Your own copies and items in housing crates still count. Item Lookup marks No Trade items, and it and the Tools and Crafting Guide tooltips say when an alt's copies cannot be used.

## [0.4.4] - 2026-12-29

### Fixed

- Unexpanded Tailored Transcendent bag recipes are taught by Guide to Transcendent Bags. Improved Ethernere Seals now lists only its Pottery seal recipes. Kept in `scripts/eqtc_fixes.py` (`BOOK_REASSIGNMENTS`) so a catalog rebuild keeps it that way.

## [0.4.3] - 2026-12-29

### Added

- First start: a setup banner explains how to choose the EverQuest folder, export `/outputfile` files, and pick a character. If the folder has exactly one character, that character is selected automatically.
- The project is released under the MIT License.
- Recipes: every column in the Unknown, Known, Favorites, Recent, and Tools lists can be sorted by clicking its header.
- Search: a red circle with a white X on the right of the search box clears the current search.

### Changed

- The bottom **Results** panel is now named **Materials Needed**.
- The **I can cast enchant spells** explanation is now a **(?)** tooltip in Settings and Planning options.

### Fixed

- If the recipe database is missing or empty, the app asks you to reinstall from the official installer instead of loading a sample catalog.
- If the window cannot start, a message box explains that OpenGL 3.0 is required.
- Update downloads require HTTPS, a GitHub host, and a SHA-256 fingerprint. The update window mentions the SmartScreen warning.
- Etching Tools from a melancholic merchandiser in Amaranth are marked Free (EQ Traders: no charge).
- EQ Traders recipe links use HTTPS.
- Character names from a hand-edited settings file are ignored when they contain a folder path or other unsafe file-name characters.

## [0.4.2] - 2026-12-26

### Added

- Search and Item Lookup: typing a finished Night of Shadows to Favors of Fortune weapon, bow, gem augment, earring, ring, necklace, charm, or range idol (for example **Longsword of Mirrored Coins** or **Acrobat's Earring of Mirrored Coins**) lists the recipe that makes the empty container. `#id` works the same way. Item Lookup shows a **Container to make** list for that finished item. Crafting Guide hover cards, and Recipes hover cards when **Show finished items in Recipes** is on, now also cover jewelry and range idols.

## [0.4.1] - 2026-12-26

### Added

- Crafting Guide: hover a weapon, shield, bow, or gem-augment container recipe name to see the finished Group and/or Raid item with EQResource stats. For example, **Forlorn Longsword** shows Longsword of Mirrored Coins and Longsword of Gilded Thorns; **Forlorn Gem of the Balanced** shows Balanced Gem of Mirrored Coins.
- Settings > Shopping and display: **Show finished items in Recipes** (off until you turn it on). When it is on, hovering that same recipe name in the Unknown, Known, Favorites, and Recent lists also shows the finished item cards.
- Settings > Updates: a **User guide** link opens the wiki.

### Changed

- The toolbar title now reads **EQ Artisan**, matching the window title. File Properties also shows that product name.
- The installer copies settings from an earlier **EQ Artisan's Prize Tracker** install, then replaces that install and its shortcuts. Later **EQ Artisan** builds keep upgrading each other.

## [0.4.0] - 2026-12-25

### Changed

- The app is now named **EQ Artisan**. The window title, installer, shortcuts and install folder use that name, and the program file is `EQArtisan.exe`. Settings from an earlier **EQ Artisan's Prize Tracker** install are copied in on first start when this copy has none yet.
- Update checks now look at the new GitHub repository `Neclub/EQArtisan`. Install this release from [the releases page](https://github.com/Neclub/EQArtisan/releases) so later updates can find it.

## [0.3.9] - 2026-12-24

### Added

- Recipes: the orange **Needs farming** Status chip in the Unknown (All recipes), Favorites and Recent lists is now clickable. It opens the same **Needs Farming** list as the Crafting Guide, showing the materials you still have to farm for that recipe. The list now also shows the recipe's name.

### Fixed

- If the app's folder can't be written to (for example, it was copied into `Program Files`), settings, window layout, saved queues and exports now go to `%AppData%\EQArtisan` instead of failing to save. The normal installer setup is unchanged and keeps them next to the app.

- Settings are saved safely: the app writes a temporary file and swaps it in, and keeps the previous copy as `eq_artisan_tracker.json.bak`. If the settings file is damaged (for example after a crash or power cut) or has a wrong value typed in by hand, the app no longer closes or quietly resets everything. It restores the backup, keeps the damaged file as `eq_artisan_tracker.corrupt.json`, and says so in the status bar.

### Changed

- The **Needs Farming** list now links each item to its EQ Traders Corner item page (**EQTC**) instead of ZAM. Items EQ Traders doesn't list open an EQTC name search instead. New script `scripts/fetch_eqtc_item_ids.py` finds the page numbers (`import_recipe_catalog.py --eqtc-items data/eqtc_item_ids.json` applies them on a rebuild).
- For developers: `src/ui/MainWindow.cpp` (about 5,200 lines) is split by feature into `MainWindow.cpp` plus `MainWindowGuide.cpp`, `MainWindowRecipes.cpp`, `MainWindowShopping.cpp`, `MainWindowQueue.cpp`, `MainWindowSettings.cpp`, `MainWindowBooks.cpp` and `MainWindowDashboard.cpp`, with shared helpers in `MainWindowUtil.hpp`. The app works exactly as before.
- For developers: `ctest` now runs against anonymized sample dumps in `tests/fixtures/`, so the tests work on a fresh clone, and a GitHub Actions workflow builds and tests every push and pull request.

### Security

- **Download and install** now checks the installer's SHA-256 fingerprint against the one GitHub publishes for the release file. If they differ, the file is deleted and not run. Releases without a published fingerprint install as before.

## [0.3.8] - 2026-12-23

### Added

- Crafting Guide: the orange **Needs farming** pill is now clickable. It opens a **Needs Farming** list that adds up every item you still have to farm across all of the guide's steps, with how many you need and own, where to get it (hover for the mob and the route from PoK), and a ZAM link. Click an item to look it up.

### Changed

- The app now sleeps while idle instead of redrawing constantly, so it uses almost no CPU in the background. It wakes at once on mouse or keyboard input, when a log or inventory change is picked up, while animations play and when an update check or download finishes. Recipe lists and guide previews are also cached instead of being rebuilt every frame.
- The **Missing books** button now glows for 5 seconds when a character loads (or until you open it), instead of glowing until opened.

### Fixed

- Jewelcrafting Duo recipes: **Enchanted Refined …** (Velium, Restless Velium, Voidstone, Fossilized Kismet) and **Enchanted Honed …** (Reflective Emberquartz, Spiritual Luclinite, Bloodied Luclinite, Riven Arcana) are no longer shown as an unexplained "Spell" item. The Crafting Guide now plans the **Refined/Honed bar** first (Jewelcrafting, anyone can make it), then an enchant step.
  - Without "I can cast enchant spells": the step reads **Have an Enchanter enchant** with a **Needs an Enchanter** pill. You make the bar and hand it to an Enchanter.
  - With the option on: the cast also uses the Research-made **Ability: Enchant …** item, as EQ Traders lists it.

## [0.3.7] - 2026-12-23

### Added

- Search and Item Lookup: searching for a group or raid drop from Night of Shadows to Favors of Fortune (armor linings, belt buckles, clasps, essences, weapon parts…) lists the tradeskill recipes for the containers it goes in. For example, **Gilded Belt Buckle** shows Forlorn Belt of the Acrobat, Forlorn Defender's Waistguard and Forlorn Mystic's Sash. Item Lookup shows these in a new **Containers to make** list. The mapping comes from EQ Traders' No Skill pages through the new `scripts/fetch_container_drops.py`, and is stored in `data/container_drops.json`.

### Changed

- The search box tooltip is shorter and simpler: type a recipe, component or drop name, use a comma to match both words, `!` to leave one out, or `OR` to match either.

## [0.3.6] - 2026-12-22

### Changed

- Crafting Guide: the quantity in a step's header ("Make **12** x Item", "Final: make **12** x Item", "Enchant **12** x Item") is now gold while you still need to make it, and turns green once the EverQuest log shows the step's combines are all made.

## [0.3.5] - 2026-12-22

### Added

- Crafting Guide: a **Max** button next to the **Make** amount sets it to the most finished items your farmed materials allow (sub-combines included). Vendor items count as bought, so the farmed item you run out of first sets the limit (if it only covers 5, Max is 5). The recipe is added to the queue, and the Shopping List opens when vendor items are needed. Stock already reserved by other queued crafts is held back. When everything can be bought, nothing limits the amount, so it is left as is.

## [0.3.4] - 2026-12-22

### Added

- Crafting Guide: a **Keep on top** checkbox in the top row keeps the guide above every other window, so it can sit over EverQuest (windowed mode). Dropdowns opened from the guide also stay on top. The choice is saved.

### Changed

- The main window's mode buttons are swapped: **Crafting mode** now comes first and is the default for new installs. Existing saved choices are kept.
- Crafting Guide: the window can now be made much narrower (less than half its old minimum width), and everything inside wraps to fit: the top row of buttons, the recipe header, step details, and the ingredient table's item names and "How to get it" text. Everything below the top row now scrolls as one area, so a small window still reaches the steps. The recipe header therefore scrolls away with the steps instead of staying pinned.
- Right-aligned buttons that no longer fit on their row (for example in the Crafting Guide's top row) now move to the next line instead of being clipped.

## [0.3.3] - 2026-12-22

### Added

- Recipes window: a **Tools** tab lists every tool the recipes need (items handed back after the combine, such as Smithy Hammer and Pliers), most used first. Each row shows how many you have (a red 0 when you have none; hover for where they are), the vendor to buy from with Plane of Knowledge vendors listed first (click to copy the `/waypoint`, hover for every vendor and price), and the recipe that makes it or where to farm it. It follows the tradeskill and Expansion filters, and **Missing only** hides tools you already own. Containers such as the Collapsible Sewing Kit are not listed. A tool the catalog only knows is "sold in N zones" shows that under **Buy at** (not "not sold").
- New vendor `a melancholic merchandiser` (Favors of Fortune tradeskill merchant, Amaranth, Plane of Love) with a `/waypoint` and a travel route from PoK. She is the only known seller of Etching Tools; her price is not known yet.
- Crafting Guide: a **Steps / Tree** view switch. **Tree** shows every ingredient nested under the item it goes into (like ShareCraft), with per-combine amounts and where each one comes from (owned, buy, craft, farm); hover an ingredient for totals, click it to look it up. The choice is saved.

### Changed

- `ROADMAP.md` now holds only open work, what is out of scope, and a one-line-per-item Completed list grouped by release. The full write-ups of finished items moved to the new `ROADMAP-ARCHIVE.md`.

## [0.3.2] - 2026-12-21

### Added

- Crafting Guide: click a "Buy ... - vendor (zone)" line to copy that vendor's `/waypoint` to the clipboard (the hover tooltip shows the command).
- Crafting Guide: an "EQResource" link next to EQTC/ZAM opens the finished item's EQResource page (in the guide header and in each step).
- Crafting Guide: when the EverQuest log shows all of a step's combines are made, that step collapses and the next unfinished step expands (once; you can reopen it).
- Missing Books list: a "Mark scribed" button on each row, for a book you already scribed before your recipe dump was refreshed. It counts the book's recipes as learned until you run `/outputfile recipes` (or restart the app).

### Removed

- Vanadium Studs no longer lists the Stalwart Weapon Smithing book as missing: the book does not teach it (EQ Traders' note is wrong), so the book is gone from the Missing Books list. Kept in `scripts/eqtc_fixes.py` (`BOOK_REMOVALS`) so a catalog rebuild keeps it that way.
- The cyan "owned" chip next to recipe names (it was misleading). The **Uses my drops** filter still finds those recipes.

### Fixed

- Craftable items deep in a recipe chain (e.g. Cream for Animal Shaped Chewie Chewie, 5 sub-combines down) showed "Find - unknown source" instead of a crafting step. The planner now follows sub-combines up to 10 deep (was 4), and `eq_verify` checks every counting recipe so no craftable item is cut off by the limit.

## [0.3.1] - 2026-12-21

### Added

- **Race** setting (Settings > General, next to the class toggles). Recipes only another race can make
  are hidden, such as the 30 race-only Tailoring robes that count toward 350 and the many cultural
  recipes in Crafting mode. "Not set" keeps the old behavior. Choosing Gnome also ticks
  **Gnome (Tinkering)**, and ticking that box sets the race to Gnome.
- **Group by container** on the Queue tab: the queue, shopping plan and Crafting Guide go station by
  station (all Forge recipes, then the Kiln, then the Loom...) so you don't walk back and forth. A recipe
  still comes after any queued recipe that makes one of its parts. "(Placeable)" stations count as the
  normal one. The Queue tab has a new **Container** column and lists recipes in guide order.
- **Saved queues**: **Save as...** on the Queue tab saves the queue under a name
  (`queues\<name>.csv`), and **Load...** lists saved queues to replace or add to the current one (or
  delete). Files use ShareCraft's `Runs,RecipeID,Recipe` columns, so ShareCraft craft lists load too.
  Rows match by recipe ID, or by name when the ID is missing, and rows that match nothing are listed.
  In Crafting mode, Runs becomes the Make amount (runs × yield).
- **Looted, foraged, fished and picked-up items** from the EverQuest log now count as in your bags
  right away (shown as "Looted (EverQuest log)" and so on), so they drop off the Missing list without a
  new `/outputfile inventory`. Only items the catalog knows are added; other players' loot is ignored.
  Like purchases, they are dropped once a newer inventory dump loads.

### Fixed

- **Wrong yields on 20 recipes**, found by comparing against EQ Traders' full recipe lists. The 16 Research
  Thickeners made 4 (or 3) instead of 40 (or 30), so shopping lists asked for about 10 times too many
  ingredients when a spell scroll used one. Silvered Shuriken (10), Silvered Throwing Axe (5), Ethernere
  Energy Chowder (10) and Fossilized Kismet Powder (2) also made too few. Rebuilds keep the fix
  (`scripts/eqtc_fixes.py`).
- **Tools and returned items** on about 100 recipes, also from EQ Traders. The Sharpening Stone is used up
  on the 48 "Sharpened" weapon recipes and the Gem Cutter on Faceted Hyacinth, so shopping lists now buy
  one per combine. The Absinthe Spoon, Cask, Casserole Dish, Mark of Karana and a dozen other items come
  back after the combine on 47 recipes, so you only need one.
- **Wrong ingredients:** Mana Battery - Class One single and 5-pack recipes had their battery casings
  swapped, and Bite of the Shissar IV and its Consigned version had each other's vial.
- **Recipe books** now show for the three Glorious Charm Foundation recipes, two Elegant Charms recipes
  and Vanadium Studs (Stalwart Weapon Smithing).
- Acolyte's Fortification and Acolyte's Enhancement of Unspoken Odds now use their real game recipe IDs
  (11054 and 11069), so learning them in game is matched correctly. Jewelcrafting now matches
  EQRecipes' total exactly.
- Recipe notes for Steel Arrowheads (Karana worshippers only), items that no longer drop (Flake of
  Lodestone, Dew Clover), the six Blacksmithing Fill recipes that break when experimenting, and a
  Fletching arrow EQ Traders says isn't learned after making it.
- `verify_recipes.py` compares the database with EQ Traders' saved full recipe lists when that folder
  exists, and warns about yield, ingredient and recipe ID differences.

### Changed

- Steel Fletch, Steel Arrowshafts and Steel Working Knife (Blacksmithing) now note in their recipe
  details that only Karana worshippers can make them (each needs a Mark of Karana).
- The yield and note fixes moved from `import_recipe_catalog.py` into `scripts/eqtc_fixes.py`.

## [0.3.0] - 2026-12-20

### Added

- **Crafting mode**: an **AP mode** / **Crafting mode** switch in the toolbar. Crafting mode lists every
  recipe, known or not and whether or not it counts toward 350, lets you set how many of each queued
  item to **Make**, and scales the shopping list and Crafting Guide to that amount. Book recipes are
  crafted instead of scribed, and the Artisan's Prize parts of the window are hidden. Each mode keeps
  its own queue.
- **Dragon's Hoard** storage toggle under **Count items stored in**. The inventory reader also skips the
  Collection Depot and augments socketed in worn gear, so they are no longer counted as materials.
- The Expansion filter has a "Not set" choice for recipes whose expansion no source
  records (about 2,300 counting recipes). Before, those recipes only appeared under "All".
- `scripts/fetch_eqtraders_expansions.py` fills blank recipe expansions from EQ Traders'
  per-expansion recipe pages (577 recipes filled). `import_recipe_catalog.py` applies the
  result with `--expansions data/eqtraders_expansions.json`.
- Missing ingredient sources filled for 572 counting-recipe items (650 -> 78 remaining) using
  Lucy's item list, cached Allakhazam/Lucy pages, and EQ Traders (`scripts/fetch_zam_sources.py`,
  saved in `data/item_sources.json`). Single-zone items show that zone; multi-zone items show
  `<N> zones` alongside a clickable `ZAM` link on every row of the **Missing** tab and **Crafting
  Guide** (and a `ZAM URL` column in `MissingCsv` exports) using verified Allakhazam/Lucy item IDs
  (`items.zam_item_id`) across 39,302 catalog items.
- Free vendor items (`vendor_items.is_free`): confirmed all 72 zero-price vendor offers (53 items:
  PoK library lore books, cultural sandpapers, `Planar Steins`, `Simple Sewing Needle`, `Recurve Bow
  Diagram`, and `Vaifan's Clockwork Gemcutter Tools`) cost `"0 Money"` in EverQuest and now display
  `"Free"` across the **Shopping** tab, **Missing Recipe Books** window, **Crafting Guide**, and CSV/text
  exports (`72 -> 0` unpriced vendor offers in `verify_recipes.py`).
- Limited-stock vendor flag (`vendor_items.is_limited`): `BestOffer` prefers unlimited vendors (such as
  `Smith Yahya` in Crescent Reach for High Quality Ore) over finite-stock vendors when **PoK only** is
  off, uses the limited PoK vendor when **PoK only** is on, and shows an orange `limited` warning pill
  in the **Shopping** tab and **Crafting Guide** plus `Limited` / `(limited stock)` in CSV and text
  exports.
- Recipe books are now linked directly by item ID (`recipes.scribe_item_id` across all 85 books and
  1,938 book recipes, with title matching kept only as a fallback), and `BOOK_ITEM_PRICES` is preserved
  automatically during catalog rebuilds.
- **Queue all I can make** and **Queue all I can make with vendor items** buttons (`SelectCraftableSet`):
  scans the selected skill (or all available non-maxed skills) using a trial undo journal so shared drops
  are never double-counted and leftover sub-combine yields are reused (~56 ms across all 44,890 recipes).
- **Uses my drops** filter (`AppConfig::usesMyDrops`): shows only recipes that consume at least one owned
  non-vendor item (directly, via interchangeable items, or via recursive sub-combines), ignoring common
  merchant supplies such as `Water Flask`.
- **"How many can I make?" readout** (`CountInventoryRuns`): the recipe details header now displays how many
  combines (and output items) you can make from owned stock alone, or the exact `dropped` / `vendor` count
  missing for one combine.
- **Caster enchantment sub-combines** (`enchantments` / `enchantment_components` tables, 26 Enchanter metal
  and clay spells/abilities): turning on **I can cast enchant spells** in **Settings** or **Planning
  options** plans plain bars/clay plus an `Enchant` step instead of marking enchanted bars missing, without
  affecting tradeskill 350 counts.
- **Smarter alternate sub-recipes & pinning** (`BestSubRecipe` + `AppConfig::preferredSubRecipes`): when
  multiple recipes make the same sub-component, the planner now picks the option with the fewest missing
  items and lowest vendor cost per output, and **Crafting Guide** steps with multiple valid sub-recipes show
  a **Sub-recipe** dropdown to pin a preferred choice.
- **Alt inventories as backup stock**: Settings lists the other characters on the same server that have an
  `-Inventory.txt` file. Tick one and its bags, bank and depot are used only after everything the selected
  character owns. A new **Alts** results tab says which alt and slot to pull each item from (shared bank,
  Dragon's Hoard and keyring are skipped, since they are not alt-specific). Auto-reload watches the alts' files
  too, and **Use alt stock as backup** switches the whole feature on or off.
- **Housing crates and guild bank**: `<Name_server>-RealEstate.txt` (`/outputfile realestate`) and
  `<Name_server>-GuildBank.txt` (`/outputfile guildbank`) are read when present. Only stored (not placed)
  housing items count, and housing dumps from any character on the same server are used (a plot listed
  by two characters is counted once). Guild bank items count only when the dump's Permission column says
  you can take them (Public, Public If Usable, or your own name), not View Only or another player's. Order of use: your own storage, then housing crates, then alts, then the guild bank.
  New **Housing crates** (on) and **Guild bank** (off by default) toggles, and a **Housing & guild** results
  tab naming the plot or guild bank area for each pull.
- **Search syntax**: `velium, !enchanted` (all parts must match, `!` excludes; `AND` works like a comma),
  `cultural OR template` (either side), and `#12345` (exact recipe ID, or recipes that make or use that
  item ID). Plain searches work exactly as before. Hover the search box for a reminder.
- **Travel routes**: hovering a non-PoK zone on the Shopping or Missing tab (or a vendor in the Crafting
  Guide) shows how to get there from the Plane of Knowledge, e.g. "PoK: Blightfire Moors book -> Blightfire
  Moors -> Crescent Reach". Routes are built from tested travel hops (Bazaar, Feerrott and Barren Coast are
  inferred) and cover every non-PoK zone that sells something, plus common farm zones.
- **Recent tab** next to Favorites: recipes you open, ordered by how recently and how often you opened them
  (ShareCraft's frecency score). Saved between runs; a **Clear** button empties it.
- **Export CSV** above the recipe list saves the visible recipes to `exports\<character>-unknown-<stamp>.csv`
  with skill, recipe ID, name, trivial, expansion, source (book/NPC), status, missing cost, and EQTC/ZAM links.
- **Faction warnings**: shopping lines from vendors that need faction (Ping Fuzzlecutter, three Thurgadin
  vendors) show a red **faction** pill and the required standing; the planner prefers other vendors when one
  exists.
- **Watch log** (next to Auto-reload, on by default): follows `Logs\eqlog_<Name>_<server>.txt` (turn on with
  `/log on` in game). A recipe you learn shows as learned within a few seconds, without a new recipe dump,
  and stays learned through reloads until a fresh dump includes it. Each successful combine is counted, and
  Crafting Guide steps show an "N / M made" pill.
- **Lighter auto-reload**: the 2-second file check now asks Windows for only this server's dump files in one
  listing (it used to list the whole EverQuest folder twice and open each dump), and waits until EverQuest
  has finished writing before reloading, so `/outputfile recipes all` reloads once instead of mid-write.
- **Shopping list window**: the Shopping tab's "Copy shopping list" button is now **Open shopping list**, a
  separate window to keep beside EverQuest. Items are grouped by zone, then merchant; the arrow folds a
  merchant away, clicking the merchant's name copies its `/waypoint`, and tick boxes mark items as bought
  (with "bought / left" totals). Expand all, Collapse all, Clear ticks and Copy as text buttons at the top.
  Only the first merchant starts unfolded each time the window opens, so a long list isn't overwhelming.
- **Crafting Guide Make box**: in Crafting mode the **Make** amount now sits just left of **Add to queue** /
  **Remove from queue**, and can be set before the recipe is queued.
- **Attention tabs**: in Results, the **Shopping** tab turns gold while there is something to buy and the
  **Missing** tab turns red while items have no vendor; hover either for a short summary.
- **Purchases from the log**: with **Watch log** on, `You purchased 2 Angelica from Alchemist Redsa for ...`
  lines add the items to your bags right away, so they drop off the shopping list (a partial buy lowers the
  count). They stay counted through reloads until a newer `/outputfile inventory` includes them. The Shopping
  List window shows "Bought this session: N items for X" with the details on hover.
- `verify_recipes.py` follows failing sub-combines up to every recipe that uses them and lists the
  affected parents, naming any ingredient with no source (310 sub-combines, 251 counting recipes
  affected today). It also prints counting recipes per skill next to EQRecipes' totals with the
  difference and how many recipes are EQ Traders-only.
- `scripts/manual_sources.py` exports `data/unsourced_items.csv` (123 items with no source that hold up
  counting recipes, most-used first) and imports the filled-in rows back into `data/item_sources.json`
  and the database, for ZAM pages that scripts cannot fetch. A row with only a ZAM or Lucy link counts
  as "Farm - see ZAM": the app shows the link and the player picks where to farm; `import --all` does
  that for every blank row. `Shadeling Silk` is sourced (Shadeweaver's Thicket) and the other 121
  items are "Farm - see ZAM", so no counting recipe has an ingredient with no source (78 -> 0 direct,
  251 -> 0 through sub-combines).
- **Skill checks**: a **Game** column in the Tradeskills table takes your real in-game skill and shows
  whether the app's estimate agrees (green) or is off (orange, by how much). Skill-ups past the cap in
  the EverQuest log (`You have become better at Baking! (327)`) are saved automatically and confirmed
  by the next recipe dump. **Skill checks...** lists all readings with the recipe counts the curve
  expects and copies them, to tune the estimated recipe curves.

### Changed

- Tailoring's estimated recipe curve now matches a new in-game reading: 1,514 known recipes is
  skill 313 (it showed 316). Pottery and Blacksmithing already matched their readings.
- Settings opens as a compact, centered window with categories on the left (General, Storage,
  Alt inventories, Shopping and display, Updates) and that category's options on the right,
  instead of one long popup.

### Fixed

- Recipes needed to reach 350 (250 for Fishing) now use the community-measured totals for
  every tradeskill instead of a flat recipes-per-point rate: Fishing 122, Brewing 302,
  Alchemy 562, Poisonmaking 543, Baking 698, Tinkering 791, Fletching 876,
  Jewelcrafting 1279 and Research 2570. Fishing was shown as maxed 22 recipes early.
- Added `/waypoint` coordinates for all 9 remaining vendors without locations (`Ping Fuzzlecutter`,
  `Brewmaster Ishaq`, `Merchant Rehema`, `Poisoner Salihah`, `Merchant Mandisa`, `Parija Kalamir`,
  `Merchant Woad`, `Galarono McHalorsos`, and `Smith Yahya`) and a `"Vendor has no location"` warning
  check in `verify_recipes.py` (`9 -> 0`).
- Resolved the 21 *Favors of Fortune* `Unspoken Odds` Jewelcrafting recipes missing an `output_item_id`
  (`173971..174000`, `21 -> 0` in `verify_recipes.py`).

## [0.2.1] - 2026-12-20

### Added

- Recipe book vendors can be clicked in the Missing Recipe Books window (and the
  "Buy these recipe books first" popup) to copy their `/waypoint` command. The window
  shows a confirmation line, and "Copy list" now includes each vendor's `/waypoint`.
- Locations for the four recipe book vendors the database lacked: Garik Nogflop,
  Useful Automated Vendor, a cultural tinkering historian and a tradeskill armor
  historian (from EQ Traders).

### Changed

- Blacksmithing, Pottery and Tailoring use an estimated front-loaded recipe curve for
  post-cap points instead of a flat recipes-per-point rate.

## [0.2.0] - 2026-12-19

First build that can update itself.

### Added

- Update check: on startup the app asks GitHub for the latest release. If it is newer,
  it offers to download the installer and install it (the app closes while the
  installer runs). Settings has a "Check for updates on startup" toggle and a
  "Check now" button.
- Update verification tool (`eq_verify_update`) covering version comparison, release
  JSON parsing, and live GitHub API checks.
- Project `README.md` and 15-page GitHub Wiki user guide.

## [0.1.0] - 2026-12-19

First packaged build.

### Added

- Windows installer (`package.bat` builds `dist\EQArtisansPrizeTracker-<version>.msi`).
  Installs per user to `%LocalAppData%\Programs\EQ Artisan's Prize Tracker` with
  Start Menu and Desktop shortcuts; no admin rights needed. Settings, layout and
  exports are kept across upgrades and uninstalls.
- Reads `/outputfile recipes all` and `/outputfile inventory` dumps for any character
  found in the EverQuest folder, and reloads them automatically when they change.
- Post-cap progress for every tradeskill (300-350, Fishing 200-250) and the
  420-point Artisan's Prize total. Alchemy, Poisonmaking and Tinkering only show
  for Shaman, Rogue and Gnome characters.
- Recipe filters: have materials, Plane of Knowledge vendors only, hide maxed
  skills, trivial range, expansion, recipe source, skipped and bugged recipes.
- Inventory options for bank, shared bank, depot and keyring, plus batch
  reservation so queued recipes don't double-count the same items.
- Direct and recursive sub-combine planning.
- Recipe queue with a vendor shopping list and cost totals, exportable to CSV.
- Bundled recipe database (`data\eq_tradeskills.db`) with a sample seed fallback.
