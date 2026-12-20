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

CLASS_CODES = {
    "WAR", "CLR", "PAL", "RNG", "SHD", "DRU", "MNK", "BRD",
    "ROG", "SHM", "NEC", "WIZ", "MAG", "ENC", "BST", "BER",
}
# Race-locked recipes that are not cultural (Tinkering is a gnome skill).
NON_CULTURAL_RACES = {"GNM"}

# Known errors in the catalog, checked against the in-game recipe lists and item ids.
# Recipe pairs whose trivial and components are stored under each other's id.
SWAPPED_RECIPE_DATA = [
    (8457, 8471),  # Shadowscream Steel Helm / Shadowscream Steel Helm (Recharge)
]
# Recipe id -> correct output item id.
OUTPUT_ITEM_FIXES = {
    1066: 21614,  # Unfired Idol (Tunare); the catalog gives the Tribunal idol's id
}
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

        self.out.executemany(
            "INSERT INTO vendor_items (vendor_id, item_id, price_cp) VALUES (?, ?, ?)",
            [(v, i, p) for (v, i), p in prices.items()],
        )
        self.stats["vendor_items"] = len(prices)

        self.cheapest: dict[int, int] = {}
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

    def write_items(self) -> None:
        farm = {}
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
        importer.fill_from_twins()
        print("Importing vendors...")
        importer.import_vendors()
        importer.import_conversions()
        importer.write_items()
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
    print(f"Wrote {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
