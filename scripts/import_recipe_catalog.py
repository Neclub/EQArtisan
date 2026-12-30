"""Build data/eq_tradeskills.db from a local tradeskill recipe catalog.

The catalog is an SQLite database with these tables:
    MasterRecipeTable, MasterCompTable, MasterMultiTable, Max_Trophy_Table,
    VendorTable, VendorLocations, FarmTable, ItemTable, All_Tools

Optionally, a folder of per-skill recipe list text files ("Baking.txt", ...)
adds newer recipes, recipe books, freebie NPCs and EQ Traders / ZAM ids.
Each line holds eight quoted, tab-separated fields:
    Name, Trivial, EQTraders item id, ZAM recipe id, Daybreak recipe id,
    Expansion, Recipe book, Freebie NPC

Optionally, a JSON file written by fetch_eqtraders.py adds expansions that
neither source covers yet (Shattering of Ro, Favors of Fortune) and fills in
components for catalog recipes that have none.

Usage:
    py -3 scripts/import_recipe_catalog.py --catalog "path/to/catalog.db"
        [--recipe-lists "path/to/RecipeFiles"] [--eqtraders data/eqtraders_recipes.json]
        [--expansions data/eqtraders_expansions.json] [--item-sources data/item_sources.json]
        [--container-drops data/container_drops.json]
        [--container-results data/container_results.json]
        [--eqtc-items data/eqtc_item_ids.json] [--item-flags data/item_flags.json]
        [--out data/eq_tradeskills.db]
"""

from __future__ import annotations

import argparse
import csv
import datetime as dt
import json
import math
import re
import sqlite3
import sys
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import eqtc_fixes  # noqa: E402
from fetch_container_drops import apply_container_drops  # noqa: E402
from fetch_container_results import apply_container_results  # noqa: E402
from fetch_eqtc_item_ids import apply_eqtc_item_ids  # noqa: E402
from fetch_eqtraders_expansions import apply_expansions  # noqa: E402
from fetch_item_flags import DEFAULT_OUT as DEFAULT_ITEM_FLAGS, apply_item_flags  # noqa: E402
from fetch_zam_sources import DEFAULT_LUCY_LIST, apply_item_sources, load_lucy_itemlist  # noqa: E402
from seed_db import DEFAULT_DB, apply_schema, skill_id_for  # noqa: E402

PRIZE_MIN_TRIVIAL = 16

EXPANSION_NAMES = {
    "EQU": "Original",
    "ROK": "Ruins of Kunark",
    "SOV": "Scars of Velious",
    "SOL": "Shadows of Luclin",
    "POP": "Planes of Power",
    "LOY": "Legacy of Ykesha",
    "LDON": "Lost Dungeons of Norrath",
    "GOD": "Gates of Discord",
    "OOW": "Omens of War",
    "DON": "Dragons of Norrath",
    "DODH": "Depths of Darkhollow",
    "POR": "Prophecy of Ro",
    "TSS": "Serpents Spine",
    "TBS": "The Buried Sea",
    "SOF": "Secrets of Faydwer",
    "SOD": "Seeds of Destruction",
    "UF": "Underfoot",
    "HOT": "House of Thule",
    "VOA": "Veil of Alaris",
    "ROF": "Rain of Fear",
    "COTF": "Call of the Forsaken",
    "TDS": "The Darkened Sea",
    "TBM": "The Broken Mirror",
    "TBL": "The Burning Lands",
    "EOK": "Empires of Kunark",
    "ROS": "Ring of Scale",
    "TOV": "Torment of Velious",
    "COV": "Claws of Veeshan",
    "TOL": "Terror of Luclin",
    "NOS": "Night of Shadows",
    "LS": "Laurion's Song",
    "TOB": "The Outer Brood",
    "SOR": "Shattering of Ro",
    "FOF": "Favors of Fortune",
}

# EverQuest zone ids used by the catalog's vendor rows.
ZONES = {
    115: ("thurgadin", "The City of Thurgadin"),
    151: ("bazaar", "The Bazaar"),
    202: ("poknowledge", "The Plane of Knowledge"),
    203: ("potranquility", "The Plane of Tranquility"),
    383: ("freportw", "West Freeport"),
    394: ("crescent", "Crescent Reach"),
    422: ("barren", "Barren Coast"),
    818: ("stratos", "Stratos: Zephyr's Flight"),
}

# Recipe-book vendors not in the component vendor table (locations from EQTraders).
BOOK_VENDORS = [
    ("Useful Automated Vendor", "brellsrest", "Brell's Rest", 465.0, 9.0, 154.0,
     "Near the entrance to Brell's Temple"),
    ("a cultural tinkering historian", "poknowledge", "The Plane of Knowledge", -145.0, 735.0, 3.0,
     "Outside the library"),
    ("a tradeskill armor historian", "poknowledge", "The Plane of Knowledge", -80.0, 737.0, 4.0,
     "Outside the library"),
    ("Garik Nogflop", "neighborhood", "Sunrise Hills", -2792.0, 2043.0, 7.0, ""),
]

# Newest-expansion vendors missing from the source catalog. Location is Y, X, Z as /loc prints it.
EXTRA_VENDORS = [
    ("a melancholic merchandiser", "amaranth", "Amaranth, Plane of Love", 232.1947, -1914.0165, 22.5438,
     "Favors of Fortune tradeskill merchant"),
]

# Offers for EXTRA_VENDORS: (vendor name lowercase, zone_short_name, item_id, item_name, price_cp).
# Etching Tools cost 0 Money (EQ Traders: "There is no charge for this item").
EXTRA_VENDOR_OFFERS = [
    ("a melancholic merchandiser", "amaranth", 8893, "Etching Tools", 0),
]

# Component vendors missing VendorLocations in the source catalog (from EQTraders / Allakhazam).
# (vendor name lowercase, zone_short_name) -> (loc_y, loc_x, loc_z, note)
VENDOR_LOCATION_FIXES = {
    ("ping fuzzlecutter", "freportw"): (-159.0, 175.0, -41.0, "Outside the city gate at a small camp"),
    ("brewmaster ishaq", "crescent"): (-1149.0, -1623.0, -88.0, ""),
    ("merchant rehema", "crescent"): (-1358.0, -1454.0, -88.0, ""),
    ("poisoner salihah", "crescent"): (-1225.0, -1361.0, 13.0, ""),
    ("merchant mandisa", "crescent"): (-1136.0, -1413.0, 12.0, ""),
    ("parija kalamir", "potranquility"): (672.0, -1896.0, -907.0, "Eastern building with PoK book"),
    ("merchant woad", "barren"): (670.0, 1210.0, 0.0, "Roams between Toxxulia entrance and merchant camp"),
    ("galarono mchalorsos", "bazaar"): (-26.0, 80.0, 2.0, "Main merchant hall"),
    ("smith yahya", "crescent"): (-1109.0, -1490.0, 13.0, "Upstairs in front of the forge"),
}

CLASS_CODES = {
    "WAR", "CLR", "PAL", "RNG", "SHD", "DRU", "MNK", "BRD",
    "ROG", "SHM", "NEC", "WIZ", "MAG", "ENC", "BST", "BER",
}
# Race-locked recipes that are not cultural (Tinkering is a gnome skill).
NON_CULTURAL_RACES = {"GNM"}

# Vendor items confirmed to cost "0 Money" on Allakhazam Bestiary and EQResource (Price = 0 in items.txt).
FREE_VENDOR_ITEMS = {
    18444, 18445, 18446, 18447, 18448, 18471, 18479, 18480, 18481, 18482,
    18485, 18486, 18488, 18489, 18516, 18555, 18556, 18557, 18563, 18564,
    18565, 18566, 18567, 18568, 18581, 18582, 18583, 18584, 18585, 18586,
    18587, 18588, 18589, 18593, 18594, 18595, 18596, 18597, 18598,
    34914,  # Simple Sewing Needle
    45168, 45169, 45170, 45171, 45172, 45173, 45174, 45175,  # Cultural sandpapers & Recurve Bow Diagram
    60757, 129602, 135406, 139647,  # Fantastic / Exotic / Befouled / August Sandpaper
    67704,  # Vaifan's Clockwork Gemcutter Tools
    8893,   # Etching Tools (EQ Traders: no charge, vendor will not buy back)
}

# Vendor offers with finite stock per server/zone reset (verified on EQTraders show_item.php).
# Keyed by (vendor name lowercase, zone_short_name, item_id); None as vendor name matches all vendors in that zone.
LIMITED_VENDOR_ITEMS = {
    33260,  # Large Brick of Refined High Quality Ore (100 per reset)
    33261,  # Small Brick of Refined High Quality Ore (200 per reset)
    33262,  # Block of Refined High Quality Ore (50 per reset)
}

# Additional limited-stock Plane of Knowledge offers omitted from the catalog's VendorTable because an unlimited
# vendor exists outside PoK (Smith Yahya in Crescent Reach). Including them with is_limited = 1 lets
# PoK-only mode buy in PoK with a "limited" warning while non-PoK mode prefers Smith Yahya's unlimited stock.
EXTRA_LIMITED_VENDOR_OFFERS = [
    # (vendor name lowercase, zone_short_name, item_id, item_name, price_cp)
    ("boiron ston", "poknowledge", 10468, "Small Brick of High Quality Ore", 18163),
    ("yeril imsin", "poknowledge", 10468, "Small Brick of High Quality Ore", 18163),
    ("boiron ston", "poknowledge", 10469, "Large Brick of High Quality Ore", 52048),
    ("yeril imsin", "poknowledge", 10469, "Large Brick of High Quality Ore", 52048),
    ("boiron ston", "poknowledge", 10480, "Block of High Quality Ore", 83490),
    ("yeril imsin", "poknowledge", 10480, "Block of High Quality Ore", 83490),
]

# Vendor sell prices (in copper) from EQResource for recipe books whose vendors are not in the catalog's VendorTable.
BOOK_ITEM_PRICES = {
    35711: 105,     # The Basics of Smithed Armor
    35712: 210,     # Smithed Armor the Next Step
    35713: 420,     # Smithed Armor Step III
    35714: 840,     # Smithed Armor Step IV
    35715: 1680,    # Smithed Armor Step V
    35716: 3360,    # Smithed Armor Step VI
    35717: 6720,    # Smithed Armor Step VII
    35718: 13440,   # Smithed Armor Step VIII
    35719: 26880,   # Smithed Armor Step IX
    35720: 53760,   # Smithed Armor Step X
    35721: 107520,  # Smithed Armor Step XI
    35722: 215039,  # Smithed Armor Step XII
    35723: 430078,  # Smithed Armor Step XIII
    35724: 105,     # The Basics of Tailored Armor
    35725: 210,     # Tailored Armor the Next Step
    35726: 420,     # Tailored Armor Step III
    35727: 840,     # Tailored Armor Step IV
    35728: 1680,    # Tailored Armor Step V
    35729: 3360,    # Tailored Armor Step VI
    35730: 6720,    # Tailored Armor Step VII
    35731: 13440,   # Tailored Armor Step VIII
    35732: 26880,   # Tailored Armor Step IX
    35733: 53760,   # Tailored Armor Step X
    35734: 107520,  # Tailored Armor Step XI
    35735: 215039,  # Tailored Armor Step XII
    35736: 430078,  # Tailored Armor Step XIII
    37533: 10500,   # Elegant Charms
    45882: 8400,    # Ceramic Weapon Ornament Sketchbook
    45883: 8400,    # Black Acrylia Weapon Ornament Sketchbook
    124631: 10500,  # The Articles on Holding
}

# Known errors in the catalog, checked against the in-game recipe lists and item ids.
# Recipe pairs whose trivial and components are stored under each other's id.
SWAPPED_RECIPE_DATA = [
    (8457, 8471),  # Shadowscream Steel Helm / Shadowscream Steel Helm (Recharge)
]
# Recipe id -> correct output item id.
OUTPUT_ITEM_FIXES = {
    1066: 21614,  # Unfired Idol (Tunare); the catalog gives the Tribunal idol's id
}
# Yield, returned-tool, component, book and note fixes found on EQ Traders live in eqtc_fixes.py.
# (recipe id, catalog component item id) -> correct component item id.
COMPONENT_ITEM_FIXES = {
    # Reworked Muramite Helm and Greaves ids are swapped for these classes.
    (95829, 54126): 54131, (95830, 54131): 54126,  # Harlad's
    (96730, 54140): 54145, (96731, 54145): 54140,  # Kanleku's
    (96970, 54161): 54166, (96969, 54166): 54161,  # Luvwen's
    (97053, 54168): 54173, (97054, 54173): 54168,  # Nadien's
    # Clay Statue figurines list spell scroll ids instead of Unfired Clay Statue ids.
    (108048, 15206): 47921, (108052, 15207): 47922, (108051, 15208): 47923,
    (108050, 15209): 47924, (108049, 15210): 47925,
}

# Drop sources for enchantment inputs absent from the catalog's FarmTable.
EXTRA_FARM_SOURCES = {
    152449: ("Farm", "The Overthere [RoS]", ""),  # Conflagrant Platinum
}

# Caster enchantments (verified against EverQuest spell data on EQResource).
# Stored in `enchantments` / `enchantment_components` so they never count as tradeskill recipes.
# Tuple: (output_item_id, output_name, spell_name, yield, [(input_item_id, input_name, qty), ...])
CASTER_ENCHANTMENTS = [
    (16504, "Enchanted Silver Bar", "Spell: Enchant Silver", 1, [(16500, "Silver Bar", 1)]),
    (16505, "Enchanted Electrum Bar", "Spell: Enchant Electrum", 1, [(16501, "Electrum Bar", 1)]),
    (16506, "Enchanted Gold Bar", "Spell: Enchant Gold", 1, [(16502, "Gold Bar", 1)]),
    (16507, "Enchanted Platinum Bar", "Spell: Enchant Platinum", 1, [(16503, "Platinum Bar", 1)]),
    (16896, "Large Block of Magic Clay", "Spell: Enchant Clay", 1, [(16902, "Large Block of Clay", 1)]),
    (22099, "Enchanted Velium Bar", "Spell: Enchant Velium", 1, [(22098, "Velium Bar", 1)]),
    (10449, "Enchanted Lrg. Brick of Adamantite", "Spell: Enchant Adamantite", 1,
     [(10475, "Large Brick of Adamantite", 1)]),
    (10434, "Enchanted Lrg. Brick of Brellium", "Spell: Enchant Brellium", 1,
     [(10474, "Large Brick of Brellium", 1)]),
    (10455, "Enchanted Lrg. Brick of Mithril", "Spell: Enchant Mithril", 1,
     [(10476, "Large Brick of Mithril", 1)]),
    (37602, "Enchanted Palladium Bar", "Ability: Enchant Palladium (x1)", 1,
     [(45892, "Prismatic Palladium Bar", 1)]),
    (37821, "Enchanted Dwerium Bar", "Ability: Enchant Dwerium (x1)", 1, [(37601, "Dwerium Bar", 1)]),
    (39723, "Enchanted Temporite Bar", "Ability: Enchant Temporite (x1)", 1, [(39722, "Temporite Bar", 1)]),
    (45953, "Enchanted Cosgrite Bar", "Ability: Enchant Cosgrite (x1)", 1, [(45952, "Cosgrite Bar", 1)]),
    (64545, "Enchanted Alaran Metal Bar", "Ability: Enchant Alaran Metal (x1)", 1,
     [(64524, "Alaran Metal Bar", 1)]),
    (76300, "Enchanted Planar Alloy", "Ability: Enchant Planar Alloy (x1)", 1, [(76299, "Planar Alloy", 1)]),
    (81139, "Enchanted Feymetal Bar", "Ability: Enchant Feymetal (x1)", 1, [(81138, "Feymetal Bar", 1)]),
    (152491, "Enchanted Conflagrant Platinum", "Ability: Enchant Conflagrant Platinum (x1)", 1,
     [(152449, "Conflagrant Platinum", 1)]),
    (154779, "Enchanted Honed Reflective Emberquartz", "Ability: Enchant Honed Reflective Emberquartz (x1)", 1,
     [(154778, "Honed Reflective Emberquartz", 1),
      (154794, "Ability: Enchant Honed Reflective Emberquartz (1)", 1)]),
    (159723, "Enchanted Honed Spiritual Luclinite", "Ability: Enchant Honed Spiritual Luclinite (x1)", 1,
     [(159722, "Honed Spiritual Luclinite", 1), (159738, "Ability: Enchant Honed Spiritual Luclinite (x1)", 1)]),
    (160746, "Enchanted Celestial Platinum", "Ability: Enchant Celestial Platinum (x1)", 1,
     [(16503, "Platinum Bar", 1), (160763, "Primordial Dynastic Radiance", 1)]),
    # The Refined and Honed enchants use up the Research-made "Ability: Enchant ..." item along with the
    # Refined/Honed bar. Anyone can make the bar; only an Enchanter casts the enchant. The app (DatabaseManager)
    # treats an "Ability: Enchant ..." component as the Enchanter's own input and, for players who cannot cast,
    # plans just the bar and a hand-off to an Enchanter.
    (163701, "Enchanted Refined Velium", "Ability: Enchant Refined Velium (x1)", 1,
     [(163700, "Refined Velium", 1), (163702, "Ability: Enchant Refined Velium (x1)", 1)]),
    (166023, "Enchanted Refined Restless Velium", "Ability: Enchant Refined Restless Velium (x1)", 1,
     [(166022, "Refined Restless Velium", 1), (166038, "Ability: Enchant Refined Restless Velium (x1)", 1)]),
    (166210, "Enchanted Honed Bloodied Luclinite", "Ability: Enchant Honed Bloodied Luclinite (x1)", 1,
     [(166209, "Honed Bloodied Luclinite", 1), (166225, "Ability: Enchant Honed Bloodied Luclinite (x1)", 1)]),
    (170314, "Enchanted Refined Voidstone", "Ability: Enchant Refined Voidstone (x1)", 1,
     [(170313, "Refined Voidstone", 1), (170329, "Ability: Enchant Refined Voidstone (1)", 1)]),
    (170844, "Enchanted Honed Riven Arcana", "Ability: Enchant Honed Riven Arcana (x1)", 1,
     [(170843, "Honed Riven Arcana", 1), (170859, "Ability: Enchant Honed Riven Arcana (1)", 1)]),
    (172773, "Enchanted Refined Fossilized Kismet", "Ability: Enchant Refined Fossilized Kismet (x1)", 1,
     [(172772, "Refined Fossilized Kismet", 1), (172788, "Ability: Enchant Refined Fossilized Kismet (1)", 1)]),
]


def clean(value) -> str:
    if value is None:
        return ""
    text = str(value).strip()
    return "" if text.upper() in ("NA", "NONE", "NULL") else text


def to_int(value) -> int | None:
    if value is None:
        return None
    if isinstance(value, int):
        return value
    match = re.match(r"\s*(-?\d+)", str(value))
    return int(match.group(1)) if match else None


def same_name(a: str | None, b: str | None) -> bool:
    def norm(text: str | None) -> str:
        return re.sub(r"[^a-z0-9]+", " ", (text or "").lower().replace("`", "'")).strip()

    return bool(a) and bool(b) and norm(a) == norm(b)


def expansion_name(code: str) -> str:
    code = clean(code)
    return EXPANSION_NAMES.get(code.upper(), code)


def parse_nav(text: str) -> tuple[float, float, float] | None:
    """Vendor locations are stored as "Y X Z" strings."""
    parts = clean(text).split()
    if len(parts) != 3:
        return None
    try:
        y, x, z = (float(p) for p in parts)
    except ValueError:
        return None
    if y == 0 and x == 0 and z == 0:
        return None
    return y, x, z


class Importer:
    def __init__(self, catalog: Path, out: sqlite3.Connection) -> None:
        self.src = sqlite3.connect(catalog.resolve().as_uri() + "?mode=ro", uri=True)
        self.src.row_factory = sqlite3.Row
        self.out = out
        self.item_names: dict[int, str] = {}
        self.item_id_by_name: dict[str, int] = {}
        self.needed_items: dict[int, str] = {}
        self.craftable_items: set[int] = set()
        self.recipe_ids: set[int] = set()
        self.output_by_recipe: dict[int, int] = {}
        self.added_to_older: list[str] = []
        self.unmatched_books: list[str] = []
        self.stats: dict[str, int] = defaultdict(int)

    def need_item(self, item_id: int, fallback_name: str) -> None:
        if item_id <= 0:
            return
        if item_id not in self.needed_items:
            self.needed_items[item_id] = self.item_names.get(item_id) or clean(fallback_name) or f"Item {item_id}"

    def load_item_names(self) -> None:
        for row in self.src.execute("SELECT ItemID, ItemName FROM ItemTable"):
            item_id = to_int(row["ItemID"])
            name = clean(row["ItemName"])
            if item_id and name:
                self.item_names.setdefault(item_id, name)
                self.item_id_by_name.setdefault(name.lower(), item_id)

    def import_recipes(self) -> None:
        artisan = {}
        for row in self.src.execute("SELECT RecipeID, RecipeSkip FROM Max_Trophy_Table"):
            artisan[to_int(row["RecipeID"])] = bool(to_int(row["RecipeSkip"]) or 0)

        for row in self.src.execute("SELECT * FROM MasterRecipeTable"):
            recipe_id = to_int(row["RecipeID"])
            skill_id = skill_id_for(clean(row["Skill"]))
            if not recipe_id or skill_id is None:
                self.stats["recipes_skipped"] += 1
                continue
            if recipe_id in self.recipe_ids:
                self.stats["recipes_duplicate"] += 1
                continue
            trivial = to_int(row["Trivial"])
            in_artisan_list = recipe_id in artisan
            counts = in_artisan_list and (trivial is None or trivial >= PRIZE_MIN_TRIVIAL)
            output_id = OUTPUT_ITEM_FIXES.get(recipe_id, to_int(row["ItemID"]) or 0)
            req_race = clean(row["ReqRace"])
            notes = "; ".join(n for n in (clean(row["Requirement"]), clean(row["Notes"])) if n)
            self.out.execute(
                "INSERT INTO recipes (recipe_id, tradeskill_id, name, trivial, container_name, output_item_id, "
                "output_quantity, counts_toward_350, expansion, req_class, req_race, is_cultural, is_skipped, "
                "is_bugged, notes) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                (
                    recipe_id,
                    skill_id,
                    clean(row["RecipeName"]),
                    trivial,
                    clean(row["Container"]),
                    output_id,
                    max(1, to_int(row["Yield"]) or 1),
                    int(counts),
                    expansion_name(row["Expansion"]),
                    clean(row["ReqClass"]),
                    req_race,
                    int(bool(req_race) and req_race not in NON_CULTURAL_RACES),
                    int(artisan.get(recipe_id, False)),
                    int((to_int(row["Bugged"]) or 0) == 1),
                    notes,
                ),
            )
            self.recipe_ids.add(recipe_id)
            self.output_by_recipe[recipe_id] = output_id
            self.stats["recipes"] += 1
            if output_id > 0:
                self.need_item(output_id, row["RecipeName"])
                self.craftable_items.add(output_id)

    def import_components(self) -> None:
        tools = {to_int(r["ToolID"]) for r in self.src.execute("SELECT ToolID FROM All_Tools")}
        for row in self.src.execute("SELECT * FROM MasterCompTable"):
            recipe_id = to_int(row["RecipeID"])
            if recipe_id not in self.recipe_ids:
                continue
            name = clean(row["ItemName"])
            item_id = to_int(row["ItemID"]) or self.item_id_by_name.get(name.lower(), 0)
            if item_id <= 0:
                self.stats["components_without_item"] += 1
                continue
            if (recipe_id, item_id) in COMPONENT_ITEM_FIXES:
                item_id = COMPONENT_ITEM_FIXES[(recipe_id, item_id)]
                self.stats["component_items_fixed"] += 1
            sub_recipe = to_int(row["SubRecipeID"]) or 0
            if sub_recipe not in self.recipe_ids:
                sub_recipe = 0
            if sub_recipe and self.output_by_recipe.get(sub_recipe) != item_id:
                made = self.output_by_recipe.get(sub_recipe, 0)
                if same_name(self.item_names.get(made), name) and not same_name(self.item_names.get(item_id), name):
                    # The sub-combine makes the named component, so the catalog's item id is the wrong one.
                    item_id = made
                    self.stats["component_items_fixed"] += 1
                else:
                    sub_recipe = 0
                    self.stats["sub_recipes_unlinked"] += 1
            self.need_item(item_id, name)
            self.out.execute(
                "INSERT INTO recipe_components (recipe_id, item_id, quantity_required, is_returned, sub_recipe_id) "
                "VALUES (?, ?, ?, ?, ?) ON CONFLICT(recipe_id, item_id) DO UPDATE SET "
                "quantity_required = MAX(quantity_required, excluded.quantity_required)",
                (recipe_id, item_id, max(1, to_int(row["ItemCount"]) or 1), int(item_id in tools), sub_recipe),
            )
            self.stats["components"] += 1

    def swap_recipe_data(self) -> None:
        for a, b in SWAPPED_RECIPE_DATA:
            if a not in self.recipe_ids or b not in self.recipe_ids:
                continue
            get = "SELECT trivial FROM recipes WHERE recipe_id = ?"
            trivial_a, trivial_b = (self.out.execute(get, (r,)).fetchone()[0] for r in (a, b))
            self.out.execute("UPDATE recipes SET trivial = ? WHERE recipe_id = ?", (trivial_b, a))
            self.out.execute("UPDATE recipes SET trivial = ? WHERE recipe_id = ?", (trivial_a, b))
            # Move through a temporary id: (recipe_id, item_id) is unique and both recipes share items.
            for old, new in ((a, -1), (b, a), (-1, b)):
                self.out.execute("UPDATE recipe_components SET recipe_id = ? WHERE recipe_id = ?", (new, old))
            self.out.execute(
                "UPDATE recipe_components SET sub_recipe_id = CASE sub_recipe_id WHEN ? THEN ? ELSE ? END "
                "WHERE sub_recipe_id IN (?, ?)",
                (a, b, a, a, b),
            )
            self.stats["recipes_swapped"] += 2

    def import_conversions(self) -> None:
        rows = [dict(r) for r in self.src.execute("SELECT * FROM MasterMultiTable")]
        members: dict[int, list[dict]] = defaultdict(list)
        for row in rows:
            members[to_int(row["MultiRecID"]) or 0].append(row)

        components: dict[int, set[int]] = defaultdict(set)
        for row in self.out.execute("SELECT recipe_id, item_id FROM recipe_components"):
            components[row[0]].add(row[1])

        for row in rows:
            recipe_id = to_int(row["MultiRecID"]) or 0
            group_id = to_int(row["RecipeID"]) or 0
            group = members.get(group_id, [])
            if recipe_id not in self.recipe_ids or not group:
                continue
            group_items = {to_int(m["MItemID"]): m for m in group}
            for target_id in components[recipe_id] & set(group_items):
                target = group_items[target_id]
                t_yield = max(1, to_int(target["MYield"]) or 1)
                t_count = max(1, to_int(target["MCount"]) or 1)
                for source_id, source in group_items.items():
                    if not source_id or source_id == target_id:
                        continue
                    s_yield = max(1, to_int(source["MYield"]) or 1)
                    s_count = max(1, to_int(source["MCount"]) or 1)
                    # s_count sources make s_yield units; t_count targets make t_yield units.
                    target_qty = s_yield * t_count
                    source_qty = s_count * t_yield
                    divisor = math.gcd(target_qty, source_qty)
                    self.need_item(source_id, source["MName"])
                    self.out.execute(
                        "INSERT OR REPLACE INTO item_conversions (target_item_id, source_item_id, "
                        "source_quantity, target_quantity) VALUES (?, ?, ?, ?)",
                        (target_id, source_id, source_qty // divisor, target_qty // divisor),
                    )
                    self.stats["conversions"] += 1

    def import_vendors(self) -> None:
        locations = {}
        for row in self.src.execute("SELECT * FROM VendorLocations"):
            key = (clean(row["VendorName"]).lower(), to_int(row["VendorZoneID"]))
            locations[key] = row

        vendor_ids: dict[tuple[str, int], int] = {}
        prices: dict[tuple[int, int], int] = {}
        for row in self.src.execute("SELECT * FROM VendorTable"):
            name = clean(row["VendorName"])
            zone_id = to_int(row["VendorZoneID"]) or 0
            item_id = to_int(row["ItemID"]) or 0
            if not name or item_id <= 0:
                continue
            key = (name.lower(), zone_id)
            if key not in vendor_ids:
                short, full = ZONES.get(zone_id, (f"zone{zone_id}", clean(row["VendorZone"])))
                loc_row = locations.get(key)
                loc = parse_nav(loc_row["VendorNAV"]) if loc_row else None
                notes = []
                floor = to_int(row["VendorFloor"]) or 0
                if floor > 1:
                    notes.append(f"Floor {floor}")
                if loc_row is not None and clean(loc_row["VendorFaction"]):
                    faction = clean(loc_row["VendorFaction"])
                    needed = clean(loc_row["VendorFactionRequired"])
                    notes.append(f"Faction: {faction}" + (f" ({needed} or better)" if needed else ""))
                if loc is None and (name.lower(), short) in VENDOR_LOCATION_FIXES:
                    fy, fx, fz, fnote = VENDOR_LOCATION_FIXES[(name.lower(), short)]
                    loc = (fy, fx, fz)
                    if fnote:
                        notes.append(fnote)
                cur = self.out.execute(
                    "INSERT INTO vendors (name, zone_short_name, zone_full_name, loc_y, loc_x, loc_z, notes) "
                    "VALUES (?, ?, ?, ?, ?, ?, ?)",
                    (name, short, full, *(loc if loc else (None, None, None)), "; ".join(notes)),
                )
                vendor_ids[key] = cur.lastrowid
                self.stats["vendors"] += 1
            vendor_id = vendor_ids[key]
            price = max(0, to_int(row["VendorPrice"]) or 0)
            offer_key = (vendor_id, item_id)
            if offer_key not in prices or (price > 0 and (prices[offer_key] == 0 or price < prices[offer_key])):
                prices[offer_key] = price
            self.need_item(item_id, row["VendorItemName"])

        extra_vendor_ids: dict[tuple[str, str], int] = {}
        for name, short, full, loc_y, loc_x, loc_z, notes in EXTRA_VENDORS:
            cur = self.out.execute(
                "INSERT INTO vendors (name, zone_short_name, zone_full_name, loc_y, loc_x, loc_z, notes) "
                "VALUES (?, ?, ?, ?, ?, ?, ?)",
                (name, short, full, loc_y, loc_x, loc_z, notes),
            )
            extra_vendor_ids[(name.lower(), short)] = cur.lastrowid
            vendor_ids[(name.lower(), -cur.lastrowid)] = cur.lastrowid  # Keeps the name out of the BOOK_VENDORS check.
            self.stats["vendors"] += 1
        for vname, zshort, item_id, item_name, price in EXTRA_VENDOR_OFFERS:
            prices.setdefault((extra_vendor_ids[(vname, zshort)], item_id), price)
            self.need_item(item_id, item_name)

        limited_keys: set[tuple[int, int]] = {
            (v, i) for (v, i) in prices if i in LIMITED_VENDOR_ITEMS
        }
        for vname, zshort, item_id, item_name, price in EXTRA_LIMITED_VENDOR_OFFERS:
            for (cand_name, z_id), vid in vendor_ids.items():
                short, _ = ZONES.get(z_id, (f"zone{z_id}", ""))
                if cand_name == vname and short == zshort:
                    offer_key = (vid, item_id)
                    if offer_key not in prices:
                        prices[offer_key] = price
                        limited_keys.add(offer_key)
                        self.need_item(item_id, item_name)

        self.out.executemany(
            "INSERT INTO vendor_items (vendor_id, item_id, price_cp, is_free, is_limited) VALUES (?, ?, ?, ?, ?)",
            [
                (v, i, p, int(p == 0 and i in FREE_VENDOR_ITEMS), int((v, i) in limited_keys))
                for (v, i), p in prices.items()
            ],
        )
        self.stats["vendor_items"] = len(prices)

        self.cheapest: dict[int, int] = dict(BOOK_ITEM_PRICES)
        self.sold: set[int] = set()
        for (_, item_id), price in prices.items():
            self.sold.add(item_id)
            if price > 0 and (item_id not in self.cheapest or price < self.cheapest[item_id]):
                self.cheapest[item_id] = price

        existing_names = {name for (name, _) in vendor_ids}
        for name, short, full, loc_y, loc_x, loc_z, notes in BOOK_VENDORS:
            if name.lower() not in existing_names:
                self.out.execute(
                    "INSERT INTO vendors (name, zone_short_name, zone_full_name, loc_y, loc_x, loc_z, notes) "
                    "VALUES (?, ?, ?, ?, ?, ?, ?)",
                    (name, short, full, loc_y, loc_x, loc_z, notes),
                )
                existing_names.add(name.lower())
                self.stats["vendors"] += 1

    def link_recipe_books(self) -> None:
        """Resolve recipes.recipe_book ('Zone_Vendor_Title') to items.item_id and store scribe_item_id."""
        def norm_title(text: str) -> str:
            return re.sub(r"\s+", " ", (text or "").lower().replace("`", "'")).strip()

        by_norm: dict[str, int] = {}
        for item_id, name in sorted(self.needed_items.items()):
            by_norm.setdefault(norm_title(name), item_id)
        for item_id, name in sorted(self.item_names.items()):
            by_norm.setdefault(norm_title(name), item_id)

        books = self.out.execute(
            "SELECT DISTINCT recipe_book FROM recipes WHERE COALESCE(recipe_book, '') <> '' ORDER BY recipe_book"
        ).fetchall()
        for (raw_book,) in books:
            parts = raw_book.split("_", 2)
            title = parts[2] if len(parts) == 3 else raw_book
            item_id = by_norm.get(norm_title(title), 0)
            if item_id > 0:
                self.need_item(item_id, title)
                cur = self.out.execute(
                    "UPDATE recipes SET scribe_item_id = ? WHERE recipe_book = ?",
                    (item_id, raw_book),
                )
                self.stats["recipe_books_linked"] += 1
                self.stats["book_recipes_linked"] += cur.rowcount
            else:
                self.unmatched_books.append(f"{raw_book} (title: {title})")

    def prepare_enchantments(self) -> None:
        """Register items needed by caster enchantments before write_items()."""
        for out_id, out_name, _spell_name, _yield_qty, comps in CASTER_ENCHANTMENTS:
            self.need_item(out_id, out_name)
            for in_id, in_name, _qty in comps:
                self.need_item(in_id, in_name)

    def write_enchantments(self) -> None:
        """Write caster enchantments into their dedicated tables (never counted toward 350)."""
        for out_id, out_name, spell_name, yield_qty, comps in CASTER_ENCHANTMENTS:
            enchant_id = -int(out_id)
            self.out.execute(
                "INSERT INTO enchantments (enchant_id, output_item_id, name, spell_name, output_quantity) "
                "VALUES (?, ?, ?, ?, ?)",
                (enchant_id, out_id, out_name, spell_name, yield_qty),
            )
            self.stats["enchantments"] += 1
            for in_id, _in_name, qty in comps:
                self.out.execute(
                    "INSERT INTO enchantment_components (enchant_id, item_id, quantity_required) "
                    "VALUES (?, ?, ?)",
                    (enchant_id, in_id, qty),
                )

    def write_items(self) -> None:
        farm = dict(EXTRA_FARM_SOURCES)
        for row in self.src.execute("SELECT * FROM FarmTable"):
            item_id = to_int(row["ItemID"])
            if item_id and item_id not in farm:
                farm[item_id] = (clean(row["ItemAction"]), clean(row["ItemZone"]), clean(row["ItemMOB"]))
        for item_id, name in self.needed_items.items():
            action, zone, mob = farm.get(item_id, ("", "", ""))
            self.out.execute(
                "INSERT INTO items (item_id, name, is_vendor_sold, base_cost_cp, is_craftable, farm_action, "
                "farm_zone, farm_mob) VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
                (
                    item_id,
                    name,
                    int(item_id in self.sold),
                    self.cheapest.get(item_id, 0),
                    int(item_id in self.craftable_items),
                    action,
                    zone,
                    mob,
                ),
            )
            self.stats["items"] += 1

    def merge_recipe_lists(self, folder: Path) -> None:
        for path in sorted(folder.glob("*.txt")):
            skill_id = skill_id_for(path.stem)
            if skill_id is None:
                print(f"  skipping {path.name}: unknown tradeskill")
                continue
            with path.open(encoding="utf-8-sig", newline="") as handle:
                for fields in csv.reader(handle, delimiter="\t"):
                    if len(fields) < 5:
                        continue
                    fields = [f.strip() for f in fields] + [""] * (8 - len(fields))
                    name, trivial_text, eqtc, zam, daybreak, expansion, book, freebie = fields[:8]
                    recipe_id = to_int(daybreak)
                    if not recipe_id:
                        self.stats["list_rows_without_id"] += 1
                        continue
                    trivial = to_int(trivial_text)
                    suffix = trivial_text.split(" ", 1)[1].strip() if " " in trivial_text else ""
                    req_class = suffix if suffix in CLASS_CODES else ""
                    req_race = suffix if suffix and suffix not in CLASS_CODES and suffix != "Special" else ""
                    cultural = bool(req_race) and req_race not in NON_CULTURAL_RACES
                    if recipe_id in self.recipe_ids:
                        self.out.execute(
                            "UPDATE recipes SET eqtc_item_id = ?, zam_recipe_id = ?, recipe_book = ?, freebie_npc = ?, "
                            "expansion = CASE WHEN COALESCE(expansion, '') = '' THEN ? ELSE expansion END, "
                            "req_class = CASE WHEN COALESCE(req_class, '') = '' THEN ? ELSE req_class END, "
                            "req_race = CASE WHEN COALESCE(req_race, '') = '' THEN ? ELSE req_race END, "
                            "counts_toward_350 = CASE WHEN COALESCE(trivial, ?) >= ? THEN 1 ELSE counts_toward_350 END "
                            "WHERE recipe_id = ?",
                            (to_int(eqtc) or 0, to_int(zam) or 0, book, freebie, expansion, req_class, req_race,
                             trivial if trivial is not None else PRIZE_MIN_TRIVIAL, PRIZE_MIN_TRIVIAL, recipe_id),
                        )
                        self.stats["list_rows_merged"] += 1
                    else:
                        self.out.execute(
                            "INSERT INTO recipes (recipe_id, tradeskill_id, name, trivial, output_quantity, "
                            "counts_toward_350, expansion, eqtc_item_id, zam_recipe_id, recipe_book, freebie_npc, "
                            "req_class, req_race, is_cultural, notes) VALUES (?, ?, ?, ?, 1, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                            (recipe_id, skill_id, name, trivial,
                             int(trivial is None or trivial >= PRIZE_MIN_TRIVIAL), expansion,
                             to_int(eqtc) or 0, to_int(zam) or 0, book, freebie, req_class, req_race, int(cultural),
                             "Special requirement" if suffix == "Special" else ""),
                        )
                        self.recipe_ids.add(recipe_id)
                        self.stats["list_rows_added"] += 1

    def fill_from_twins(self) -> None:
        """Copy components into counting recipes that have none from a same-named catalog row that does."""
        empty = self.out.execute(
            "SELECT recipe_id, tradeskill_id, name, trivial FROM recipes r WHERE counts_toward_350 = 1 "
            "AND NOT EXISTS (SELECT 1 FROM recipe_components rc WHERE rc.recipe_id = r.recipe_id)"
        ).fetchall()
        for recipe_id, skill_id, name, trivial in empty:
            twin = self.out.execute(
                "SELECT recipe_id, output_item_id, container_name FROM recipes r WHERE tradeskill_id = ? "
                "AND recipe_id <> ? AND COALESCE(trivial, -1) = COALESCE(?, -1) "
                "AND LOWER(REPLACE(name, ' (remove)', '')) = LOWER(?) "
                "AND EXISTS (SELECT 1 FROM recipe_components rc WHERE rc.recipe_id = r.recipe_id)",
                (skill_id, recipe_id, trivial, name),
            ).fetchone()
            if twin is None:
                continue
            twin_id, output_id, container = twin
            self.out.execute(
                "INSERT INTO recipe_components (recipe_id, item_id, quantity_required, is_returned, sub_recipe_id) "
                "SELECT ?, item_id, quantity_required, is_returned, sub_recipe_id FROM recipe_components WHERE recipe_id = ?",
                (recipe_id, twin_id),
            )
            self.out.execute(
                "UPDATE recipes SET "
                "output_item_id = CASE WHEN COALESCE(output_item_id, 0) = 0 THEN ? ELSE output_item_id END, "
                "container_name = CASE WHEN COALESCE(container_name, '') = '' THEN ? ELSE container_name END "
                "WHERE recipe_id = ?",
                (output_id, container, recipe_id),
            )
            self.stats["twin_filled"] += 1
        # A bugged recipe with no known components cannot be combined, so it cannot be learned.
        cursor = self.out.execute(
            "UPDATE recipes SET counts_toward_350 = 0 WHERE counts_toward_350 = 1 AND is_bugged = 1 "
            "AND NOT EXISTS (SELECT 1 FROM recipe_components rc WHERE rc.recipe_id = recipes.recipe_id)"
        )
        self.stats["bugged_uncraftable"] += cursor.rowcount

    def merge_eqtraders(self, path: Path) -> None:
        """Add new recipes, and fill components for catalog recipes that have none."""
        recipes = json.loads(path.read_text(encoding="utf-8"))["recipes"]
        has_components = {row[0] for row in self.out.execute("SELECT DISTINCT recipe_id FROM recipe_components")}
        by_name: dict[tuple[int, str], int] = {}
        for recipe_id, skill_id, name in self.out.execute("SELECT recipe_id, tradeskill_id, name FROM recipes"):
            by_name.setdefault((skill_id, (name or "").lower()), recipe_id)

        targets: list[tuple[int, dict]] = []
        for recipe in recipes:
            skill_id = skill_id_for(recipe["tradeskill"])
            if skill_id is None:
                self.stats["eqtraders_skipped"] += 1
                continue
            recipe_id = recipe["recipe_id"]
            if recipe_id is None:
                recipe_id = by_name.get((skill_id, recipe["name"].lower())) or by_name.get(
                    (skill_id, recipe["output_name"].lower())
                )
                if recipe_id is None:
                    self.stats["eqtraders_unmatched"] += 1
                    continue
            if recipe_id in self.recipe_ids:
                if recipe_id in has_components:
                    self.stats["eqtraders_duplicate"] += 1
                    continue
                output_id = recipe["output_item_id"]
                self.out.execute(
                    "UPDATE recipes SET "
                    "output_item_id = CASE WHEN COALESCE(output_item_id, 0) = 0 THEN ? ELSE output_item_id END, "
                    "container_name = CASE WHEN COALESCE(container_name, '') = '' THEN ? ELSE container_name END, "
                    "output_quantity = ?, "
                    "eqtc_item_id = CASE WHEN COALESCE(eqtc_item_id, 0) = 0 THEN ? ELSE eqtc_item_id END "
                    "WHERE recipe_id = ?",
                    (output_id, recipe["container"], max(1, recipe["yield"]), recipe["output_eqtc_id"], recipe_id),
                )
                has_components.add(recipe_id)
                targets.append((recipe_id, recipe))
                self.stats["eqtraders_filled"] += 1
                if output_id > 0:
                    self.need_item(output_id, recipe["output_name"])
                    self.craftable_items.add(output_id)
                continue
            if recipe.get("fill_only"):
                self.added_to_older.append(f"{recipe['expansion']} {recipe['tradeskill']}: {recipe['name']} ({recipe_id})")
            trivial = recipe["trivial"]
            output_id = recipe["output_item_id"]
            counts = bool(recipe.get("counts_toward_350", True)) and (
                trivial is None or trivial >= PRIZE_MIN_TRIVIAL
            )
            self.out.execute(
                "INSERT INTO recipes (recipe_id, tradeskill_id, name, trivial, container_name, output_item_id, "
                "output_quantity, counts_toward_350, expansion, eqtc_item_id) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                (
                    recipe_id,
                    skill_id,
                    recipe["name"],
                    trivial,
                    recipe["container"],
                    output_id,
                    max(1, recipe["yield"]),
                    int(counts),
                    recipe["expansion"],
                    recipe["output_eqtc_id"],
                ),
            )
            self.recipe_ids.add(recipe_id)
            has_components.add(recipe_id)
            targets.append((recipe_id, recipe))
            if recipe.get("counts_toward_350", True):
                self.stats["eqtraders_recipes"] += 1
            else:
                self.stats["eqtraders_helpers"] += 1
            if output_id > 0:
                self.need_item(output_id, recipe["output_name"])
                self.craftable_items.add(output_id)

        producer: dict[int, int] = {}
        for recipe_id, recipe in targets:
            if recipe["output_item_id"] > 0:
                producer.setdefault(recipe["output_item_id"], recipe_id)

        for recipe_id, recipe in targets:
            for component in recipe["components"]:
                item_id = component["item_id"]
                if item_id <= 0:
                    self.stats["components_without_item"] += 1
                    continue
                sub_recipe = producer.get(item_id, 0)
                if sub_recipe == recipe_id:
                    sub_recipe = 0
                self.need_item(item_id, component["name"])
                self.out.execute(
                    "INSERT INTO recipe_components (recipe_id, item_id, quantity_required, is_returned, sub_recipe_id) "
                    "VALUES (?, ?, ?, ?, ?) ON CONFLICT(recipe_id, item_id) DO UPDATE SET "
                    "quantity_required = MAX(quantity_required, excluded.quantity_required)",
                    (recipe_id, item_id, max(1, component["count"]), int(component["returned"]), sub_recipe),
                )
                self.stats["eqtraders_components"] += 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--catalog", type=Path, required=True, help="Path to the recipe catalog SQLite file")
    parser.add_argument("--recipe-lists", type=Path, help="Folder of per-skill recipe list .txt files")
    parser.add_argument("--eqtraders", type=Path, help="JSON recipe file written by fetch_eqtraders.py")
    parser.add_argument("--expansions", type=Path,
                        help="JSON file written by fetch_eqtraders_expansions.py; fills blank expansions")
    parser.add_argument("--item-sources", type=Path,
                        help="JSON file written by fetch_zam_sources.py; fills blank item sources and ZAM ids")
    parser.add_argument("--container-drops", type=Path,
                        help="JSON file written by fetch_container_drops.py; maps group/raid drops to containers")
    parser.add_argument("--container-results", type=Path,
                        help="JSON file written by fetch_container_results.py; maps weapon/aug containers to finished items")
    parser.add_argument("--eqtc-items", type=Path,
                        help="JSON file written by fetch_eqtc_item_ids.py; sets each item's EQ Traders page number")
    parser.add_argument("--item-flags", type=Path,
                        help="JSON file written by fetch_item_flags.py; marks No Trade items "
                             "(default: data/item_flags.json when present)")
    parser.add_argument("--lucy-items", type=Path, default=DEFAULT_LUCY_LIST,
                        help="Lucy itemlist.txt used to mark verified Lucy item links (skipped if absent)")
    parser.add_argument("--out", type=Path, default=DEFAULT_DB, help="Database to (re)create")
    args = parser.parse_args()

    if not args.catalog.is_file():
        print(f"Catalog not found: {args.catalog}")
        return 1
    if args.recipe_lists and not args.recipe_lists.is_dir():
        print(f"Recipe list folder not found: {args.recipe_lists}")
        return 1
    if args.eqtraders and not args.eqtraders.is_file():
        print(f"EQ Traders recipe file not found: {args.eqtraders}")
        return 1
    if args.expansions and not args.expansions.is_file():
        print(f"EQ Traders expansion file not found: {args.expansions}")
        return 1
    if args.item_sources and not args.item_sources.is_file():
        print(f"Item sources file not found: {args.item_sources}")
        return 1
    if args.container_drops and not args.container_drops.is_file():
        print(f"Container drops file not found: {args.container_drops}")
        return 1
    if args.container_results and not args.container_results.is_file():
        print(f"Container results file not found: {args.container_results}")
        return 1
    if args.eqtc_items and not args.eqtc_items.is_file():
        print(f"EQ Traders item ids file not found: {args.eqtc_items}")
        return 1
    if args.item_flags and not args.item_flags.is_file():
        print(f"Item flags file not found: {args.item_flags}")
        return 1
    if not args.item_flags and DEFAULT_ITEM_FLAGS.is_file():
        args.item_flags = DEFAULT_ITEM_FLAGS

    args.out.parent.mkdir(parents=True, exist_ok=True)
    temp_path = args.out.with_suffix(".tmp")
    if temp_path.exists():
        temp_path.unlink()
    out = sqlite3.connect(temp_path)
    try:
        apply_schema(out)
        importer = Importer(args.catalog, out)
        print("Reading item names...")
        importer.load_item_names()
        print("Importing recipes...")
        importer.import_recipes()
        importer.import_components()
        importer.swap_recipe_data()
        if args.recipe_lists:
            print("Merging recipe lists...")
            importer.merge_recipe_lists(args.recipe_lists)
        if args.eqtraders:
            print("Merging EQ Traders recipes...")
            importer.merge_eqtraders(args.eqtraders)
        if args.expansions:
            print("Filling blank expansions from EQ Traders expansion pages...")
            rows = json.loads(args.expansions.read_text(encoding="utf-8"))["rows"]
            filled = apply_expansions(out, rows)["stats"]
            print(f"  {sum(v for k, v in filled.items() if k.startswith('filled_'))} filled, "
                  f"{filled['conflicts']} left blank (pages disagree)")
        importer.fill_from_twins()
        print("Importing vendors...")
        importer.import_vendors()
        importer.import_conversions()
        importer.link_recipe_books()
        importer.prepare_enchantments()
        importer.write_items()
        importer.write_enchantments()
        lucy_ids = load_lucy_itemlist(args.lucy_items) if args.lucy_items else set()
        if args.item_sources or lucy_ids:
            print("Filling blank item sources and Lucy/ZAM item links...")
            source_entries = (
                json.loads(args.item_sources.read_text(encoding="utf-8"))["items"] if args.item_sources else []
            )
            source_stats = apply_item_sources(out, source_entries, lucy_ids)
            print(f"  {source_stats['sources_filled']} sources filled, {source_stats['zam_ids_set']} ZAM ids set, "
                  f"{source_stats['lucy_links_set']} verified Lucy links set")
        if args.container_drops:
            print("Mapping group/raid drops to their containers...")
            drop_entries = json.loads(args.container_drops.read_text(encoding="utf-8"))["drops"]
            drop_stats = apply_container_drops(out, drop_entries)
            print(f"  {drop_stats['mappings']} mappings, {drop_stats['drop_items_added']} drop items added")
        if args.container_results:
            print("Mapping weapon and augment containers to their finished items...")
            result_entries = json.loads(args.container_results.read_text(encoding="utf-8"))["results"]
            result_stats = apply_container_results(out, result_entries)
            print(f"  {result_stats['mappings']} mappings, {result_stats['result_items_added']} result items added")
        if args.eqtc_items:
            print("Setting EQ Traders item page numbers...")
            eqtc_entries = json.loads(args.eqtc_items.read_text(encoding="utf-8"))["items"]
            eqtc_stats = apply_eqtc_item_ids(out, eqtc_entries)
            print(f"  {eqtc_stats['ids_set']} set, {eqtc_stats['not_listed']} not listed on EQ Traders")
        print("Applying EQ Traders data fixes...")
        fixed = eqtc_fixes.apply(out)
        print("  " + (", ".join(f"{v} {k}" for k, v in sorted(fixed.items())) or "nothing to fix"))
        if args.item_flags:
            print("Marking No Trade items...")
            flag_entries = json.loads(args.item_flags.read_text(encoding="utf-8"))["items"]
            flag_stats = apply_item_flags(out, flag_entries)
            print(f"  {flag_stats['no_trade']} No Trade, {flag_stats['tradeable']} tradeable")
        out.execute("INSERT OR REPLACE INTO catalog_info (key, value) VALUES ('source', ?)",
                    (f"catalog:{args.catalog.name}",))
        out.execute("INSERT OR REPLACE INTO catalog_info (key, value) VALUES ('imported_at', ?)",
                    (dt.datetime.now().isoformat(timespec="seconds"),))
        out.commit()
        importer.src.close()

        print("\nQualifying recipes per tradeskill:")
        for name, total, with_components in out.execute(
            "SELECT t.name, COUNT(r.recipe_id), "
            "SUM(EXISTS (SELECT 1 FROM recipe_components c WHERE c.recipe_id = r.recipe_id)) "
            "FROM tradeskills t LEFT JOIN recipes r ON r.tradeskill_id = t.id AND r.counts_toward_350 = 1 "
            "GROUP BY t.id ORDER BY t.id"
        ):
            print(f"  {name:<14} {total:>5}  ({with_components or 0} with component data)")
    finally:
        out.close()

    if args.out.exists():
        args.out.unlink()
    temp_path.rename(args.out)
    print("\n" + ", ".join(f"{v} {k}" for k, v in sorted(importer.stats.items())))
    if importer.added_to_older:
        print(f"\n{len(importer.added_to_older)} EQ Traders recipes were missing from the catalog and were added:")
        for line in importer.added_to_older:
            print(f"  {line}")
    if importer.unmatched_books:
        print(f"\n{len(importer.unmatched_books)} recipe books did not match any item:")
        for line in importer.unmatched_books:
            print(f"  {line}")
    print(f"Wrote {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
