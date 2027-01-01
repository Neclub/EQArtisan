# EQ Artisan

A Windows desktop app that helps EverQuest players plan tradeskills. **Crafting mode** plans any recipe. **AP mode** tracks the post-cap Artisan's Prize grind (skills 300-350, Fishing 200-250).

Once a character has reached the tradeskill cap and bought the New Tanaan Crafting Mastery AAs, every further skill point comes from learning new recipes. The app reads the files EverQuest writes with `/outputfile recipes all` and `/outputfile inventory`, compares learned recipes against a bundled recipe database by recipe ID, and shows what to do next.

This is an unofficial fan tool. It is not affiliated with or endorsed by Daybreak Game Company LLC.

## Download and install

1. Open the [latest release](https://github.com/Neclub/EQArtisan/releases/latest) and download `EQArtisan-<version>.msi`.
2. Run the installer. It installs for your user account only, so it does not need administrator rights.
3. The install folder is `%LocalAppData%\Programs\EQ Artisan`. Start Menu and Desktop shortcuts are added.

Windows may show a blue **Windows protected your PC** box because the installer is not code-signed. Click **More info**, then **Run anyway**.

Requires Windows 10 or later, with working OpenGL 3.0 graphics drivers.

On first start, a setup banner can copy `/outputfile recipes all` and `/outputfile inventory`. Open **Settings**, choose your EverQuest folder, run those commands in game, then pick your character. If the app finds exactly one character, it selects that character for you. The [wiki](https://github.com/Neclub/EQArtisan/wiki) has the full guide.

## What it does

- **Tracks progress** for every tradeskill and for the 420-point Artisan's Prize total, including how many more recipes each skill needs for its next point.
- **Finds the recipes you still need** (filtering out class- or race-locked recipes your character cannot make) and shows which ones you can craft right now, which only need purchases, and which need farming. Click **Needs farming** to see what to farm, with where to get each item and a link to its EQ Traders page. Each character keeps its own class, race, queues and skipped recipes.
- **Checks your inventory** across bags, bank, shared bank, tradeskill depot, keyring, Dragon's Hoard, housing crates, the guild bank and your alts' inventories (skipping No Trade items on alts or in the guild bank), and reserves items so one stack is never counted for several recipes.
- **Builds a shopping list** with vendors, zones, locations, base prices and totals, in its own window with tick boxes and a **Keep on top** option. It can limit shopping to Plane of Knowledge vendors, copy `/waypoint` commands, show the route from PoK, and export CSV files. Items no vendor sells link to their ZAM page.
- **Plans sub-combines** however deep the chain goes, walks you through each queued recipe in a crafting guide shown as numbered steps or a ShareCraft-style ingredient tree (optionally grouped station by station; a step folds away and the next one opens once the log shows it made; click a vendor to copy its `/waypoint`; EQTC, ZAM and EQResource links; hover a weapon, gem-augment, jewelry, or range-idol container recipe name to see the finished Group and/or Raid item with stats; Settings can turn the same hover cards on for the Recipes lists; Search finds those container recipes from the finished item name), and has a **Max** button that sets how many to make from the farmed materials you own (vendor items are bought, and the shopping list opens), and lets you save and load named queues or ShareCraft CSV craft lists. **Clear queue** can be undone.
- **Crafting mode** (the default) plans any recipe, known or not, for as many items as you want to make. **AP mode** is one click away for hunting down the recipes you have not made yet.
- **Lists the tools you need** (hammers, pliers, needles and more), most used first, showing which you own and where to buy each one (Plane of Knowledge first) or how to make it.
- **Points out recipe books** you are missing, with where to buy them and what they cost, plus **Mark scribed** for a book you scribed before your last recipe dump.
- **Reloads automatically** when you run `/outputfile` in game, and can follow your EverQuest log for recipes learned, combines made, items bought or looted/foraged/fished, and skill-ups.
- **Checks its skill estimate** against the skill the game shows, so the recipe curves can be tuned.
- **Checks for updates** on GitHub and offers to download and install new builds.

## Privacy

EQ Artisan stays on your PC. It only reads the `/outputfile` dumps you export and, if **Watch log** is on, your EverQuest chat log. It never changes the game client. When **Check for updates on startup** is on, it asks GitHub whether a newer version exists and does not send character or inventory data.

## Credits

Recipe facts, vendor data, and item notes in the bundled catalog come from community work, including EQ Traders Corner, Allakhazam / Lucy, EQResource, EQItems, EQRecipes, ShareCraft, and other player catalogs. Game names, items, and rules belong to Daybreak Game Company LLC.

## License

EQ Artisan is released under the [MIT License](LICENSE).
