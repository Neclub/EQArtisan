"""Recipe data fixes found by comparing the database with EQ Traders' full recipe lists.

import_recipe_catalog.py calls apply() at the end of every rebuild. Running this file applies the
same fixes to an existing database. Every fix is safe to apply more than once.

Usage:
    py -3 scripts/eqtc_fixes.py [--db data/eq_tradeskills.db]
"""

from __future__ import annotations

import argparse
import sqlite3
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from seed_db import DEFAULT_DB  # noqa: E402

# Recipe id -> correct yield. The source catalog cut off a trailing zero on the Research Thickeners
# (4 instead of 40, 3 instead of 30) and lists 1 for a few multi-yield recipes.
YIELD_FIXES = {
    12140: 40, 12141: 40, 33173: 40, 33174: 40, 33175: 40, 33176: 40, 33177: 40, 33178: 40, 33179: 40,
    33180: 40, 33181: 30, 33182: 40, 33183: 40, 33184: 40, 33185: 40, 33220: 30,  # Research Thickeners
    13452: 10,  # Silvered Shuriken
    13453: 5,   # Silvered Throwing Axe
    49514: 10,  # Ethernere Energy Chowder
    74357: 2,   # Fossilized Kismet Powder
}

# Made-up ids (fetch_eqtraders.py gives 800000000 + EQ Traders' number to recipes without a game id)
# -> the game recipe id EQ Traders now lists.
RECIPE_ID_FIXES = {
    800081885: 11054,  # Acolyte's Fortification of Unspoken Odds
    800081882: 11069,  # Acolyte's Enhancement of Unspoken Odds
}

# The source catalog marks every listed tool as returned. These are used up:
CONSUMED_FIXES = [(724, 16883)]  # Faceted Hyacinth: "The gem cutter is not returned."
CONSUMED_FIXES += [(recipe_id, 12056) for recipe_id in (  # Sharpening Stone on "Sharpened"/"Polished" weapons
    1964, 1965, 1966, 1995, 1996, 1997, 1998, 2577, 2578, 2579, 2580, 2581, 2582, 2583, 2584, 2585,
    16071, 16072, 16073, 16074, 23301, 26635, 26636, 26639, 26640, 26641, 26642, 26643, 26645, 26648,
    26649, 26650, 26652, 26653, 27652, 27653, 27656, 27657, 27658, 27659, 27660, 27662, 27665, 27667,
    27668, 27669, 27671, 27672,
)]

# (recipe id, item id) the combine fully gives back ("Also Returns" on EQ Traders).
RETURNED_FIXES = [(recipe_id, 37978) for recipe_id in range(10089, 10100)]  # Absinthe Spoon
RETURNED_FIXES += [(recipe_id, 16580) for recipe_id in (  # Cask
    10367, 11289, 11290, 11291, 11292, 11293, 36581, 36585, 36586, 36587, 36588, 36589, 36590,
)]
RETURNED_FIXES += [(recipe_id, 8237) for recipe_id in (20535, 40053, 40054, 40055, 40056, 40057, 40058)]  # Casserole Dish
RETURNED_FIXES += [(recipe_id, 66172) for recipe_id in (63661, 63662, 63664, 63665)]  # Mark of Karana
RETURNED_FIXES += [
    (23770, 164496),  # Blood of the Commons
    (23770, 164497),  # Blood of the Maiden
    (23782, 54000),   # Chisel Set
    (11297, 72087),   # Dihedral Burin
    (11297, 11780),   # Rune of Frost
    (33157, 10062),   # Empty Vial
    (15386, 62823),   # Gutting Knife
    (33291, 33313),   # Scrindite's Senescent Scribbles
    (11733, 37833),   # Seals of the Elements
    (36619, 98297),   # Simple Quill Cutting Tool
    (63664, 66162),   # Steel Working Knife
    (23764, 30488),   # Superb Leather Padding
]

# Recipe id -> full component list [(item id, quantity)], replacing what the catalog has.
COMPONENT_LIST_FIXES = {
    # Mana Battery - Class One: the single-casing and 5-pack lists are swapped.
    65787: [(58242, 1), (62493, 5)],   # (Dark Matter): Dark Matter, Battery Casing 1 x5
    65788: [(58242, 1), (62499, 1)],   # (Dark Matter - 5 Pack): Dark Matter, Small Battery Casing 1 Pack of 5
    65799: [(62500, 1), (62493, 5)],   # (Infused Dark Matter): Portion of Infused Dark Matter, Battery Casing 1 x5
    65800: [(62500, 1), (62499, 1)],   # (Infused Dark Matter - 5 Pack): ..., Small Battery Casing 1 Pack of 5
    # Bite of the Shissar IV and its Consigned version are mixed up in the catalog (like III and V, the
    # plain poison uses the plain vial and the Consigned one uses the Consigned vial).
    16234: [(44704, 1), (44906, 1), (44779, 1), (44902, 1)],  # Coarse Sealed Poison Vial, Emulsifier, venom, fluid
    16249: [(44719, 1), (44906, 1), (44779, 1), (44902, 1)],  # Consigned Coarse Sealed Poison Vial, ...
}

# Recipe id -> the name EverQuest uses in /outputfile recipes and "You have learned the recipe".
# Dump matching uses recipe ID, except for placeholder IDs. The log line still matches by name,
# so catalog names need to stay equal to the in-game learned name.
# Cookie-cutter recipes are learned under "Unfired Cutter (...)", not the item name. Battle Bolts from a
# Sundered Blade is learned as Battle Cam Parts. Veiled Legging Sea and Phlogiston Censor are typos.
RECIPE_NAME_FIXES = {
    1011: "Unfired Cutter (Barbarian)",
    1012: "Unfired Cutter (Gnome)",
    1013: "Unfired Cutter (Troll)",
    1014: "Unfired Cutter (Animal)",
    9146: "Unfired Cutter (Vah Shir)",
    9147: "Unfired Cutter (Shissar)",
    9148: "Unfired Cutter (Grimling)",
    9149: "Unfired Cutter (Sonic Wolf)",
    35561: "Battle Cam Parts (Sundered Blade)",
    79262: "Veiled Legging Seal",
    116707: "Phlogiston Censer",
}

# Eminent Tailoring symbols: the catalog used a component name the game dump does not use.
RECIPE_NAME_SUFFIX_FIXES = [
    ("Eminent %", " (Excellent Marrow)", " (Superb Animal Pelt)"),
    ("Eminent %", " (Superb Spinneret Fluid)", " (Superb Silk)"),
]

# These two Fletching recipes have each other's id: names, output items, components and website ids.
RECIPE_SWAP_FIXES = [
    (27650, 27651),  # Spiked Shield / Buckler
]

# Recipe id -> (recipe_book as 'Zone_Vendor_Title', book item id). Only filled when the recipe has none.
BOOK_FIXES = {
    78707: ("PoK_a cultural tinkering historian_Glorious Charms", 113366),  # Glorious Charm of Derived Foundation
    78631: ("PoK_a cultural tinkering historian_Glorious Charms", 113366),  # ... of Physical Foundation
    78676: ("PoK_a cultural tinkering historian_Glorious Charms", 113366),  # ... of Spiritual Foundation
    37298: ("PoK_a tradeskill armor historian_Elegant Charms", 37533),  # Elegant Charm of Physical Adaptation (Metal)
    37318: ("PoK_a tradeskill armor historian_Elegant Charms", 37533),  # Elegant Charm of Mental Invention (Metal)
}

# Recipe id -> recipe_book to take off again. EQ Traders says Vanadium Studs "can scribe to learn:
# Stalwart Weapon Smithing", but a character with that book scribed still did not have the recipe, so
# the website note is wrong and the book must not be listed as missing for it.
BOOK_REMOVALS = {
    13800: "PoK_Blacksmith Gerta_Stalwart Weapon Smithing",  # Vanadium Studs
}

# Recipe id -> (recipe_book as 'Zone_Vendor_Title', book item id). Overwrites a wrong book assignment.
# The catalog listed these Tailoring bag recipes under Improved Ethernere Seals.
BOOK_REASSIGNMENTS = {
    7816: ("PoK_Scribe Zikett_Guide to Transcendent Bags", 135885),  # Unexpanded Tailored Transcendent Backpack
    7813: ("PoK_Scribe Zikett_Guide to Transcendent Bags", 135885),  # Unexpanded Tailored Transcendent Bag
    7801: ("PoK_Scribe Zikett_Guide to Transcendent Bags", 135885),  # Unexpanded Tailored Transcendent Belt Pouch
    7810: ("PoK_Scribe Zikett_Guide to Transcendent Bags", 135885),  # Unexpanded Tailored Transcendent Haversack
    7837: ("PoK_Scribe Zikett_Guide to Transcendent Bags", 135885),  # Unexpanded Tailored Transcendent Pack
    7804: ("PoK_Scribe Zikett_Guide to Transcendent Bags", 135885),  # Unexpanded Tailored Transcendent Rucksack
    7795: ("PoK_Scribe Zikett_Guide to Transcendent Bags", 135885),  # Unexpanded Tailored Transcendent Sack
    7807: ("PoK_Scribe Zikett_Guide to Transcendent Bags", 135885),  # Unexpanded Tailored Transcendent Satchel
    7798: ("PoK_Scribe Zikett_Guide to Transcendent Bags", 135885),  # Unexpanded Tailored Transcendent Tool Belt
}

KARANA = "Karana worshippers only (needs a Mark of Karana)"
BROKEN_FILL = ("Experimenting is broken (it uses up the Smithy Hammer); scribe the book and pick the recipe "
               "from the recipe list")
# Recipe id -> note added to recipes.notes.
RECIPE_NOTE_FIXES = {
    63661: KARANA,  # Steel Arrowheads
    63662: KARANA,  # Steel Arrowshafts
    63664: KARANA,  # Steel Fletch
    63665: KARANA,  # Steel Working Knife
    36837: "Learned from the book Simple Charms",  # Simple Charm of Physical Foundation
    36873: "Learned from the book Simple Charms",  # Simple Charm of Derived Foundation
    78126: "Learned from the book Cured Bacon Recipe",  # Cured Bacon
    73228: "EQ Traders: not learned after making it, so it may not count",  # CLASS 6 Dragorn Hooked Arrow (Large Groove)
    12483: "Flake of Lodestone no longer drops",  # Lodestone Scribed Swatch
    40324: "Flake of Lodestone no longer drops",  # Robe of Lodestone
    40261: "Dew Clover no longer drops",  # Robe of Dew
    6648: BROKEN_FILL, 13789: BROKEN_FILL, 13795: BROKEN_FILL,  # Osmium, Rhenium, Titanium Fill
    13798: BROKEN_FILL, 13801: BROKEN_FILL, 49360: BROKEN_FILL,  # Tantalum, Vanadium, Scorched Fill
}


def apply(con: sqlite3.Connection) -> dict[str, int]:
    """Apply every fix to an open database. Returns how many rows each kind of fix changed."""
    stats: dict[str, int] = {}

    def count(key: str, n: int) -> None:
        stats[key] = stats.get(key, 0) + n

    def recipe_exists(recipe_id: int) -> bool:
        return con.execute("SELECT 1 FROM recipes WHERE recipe_id = ?", (recipe_id,)).fetchone() is not None

    def item_exists(item_id: int) -> bool:
        return con.execute("SELECT 1 FROM items WHERE item_id = ?", (item_id,)).fetchone() is not None

    for old, new in RECIPE_ID_FIXES.items():
        if recipe_exists(old) and not recipe_exists(new):
            con.execute("UPDATE recipes SET recipe_id = ? WHERE recipe_id = ?", (new, old))
            con.execute("UPDATE recipe_components SET recipe_id = ? WHERE recipe_id = ?", (new, old))
            con.execute("UPDATE recipe_components SET sub_recipe_id = ? WHERE sub_recipe_id = ?", (new, old))
            count("recipe_ids", 1)

    for recipe_id, name in RECIPE_NAME_FIXES.items():
        count("names", con.execute(
            "UPDATE recipes SET name = ? WHERE recipe_id = ? AND name <> ?",
            (name, recipe_id, name),
        ).rowcount)

    for prefix, old_suffix, new_suffix in RECIPE_NAME_SUFFIX_FIXES:
        count("names", con.execute(
            "UPDATE recipes SET name = REPLACE(name, ?, ?) WHERE name LIKE ? AND name LIKE ?",
            (old_suffix, new_suffix, prefix, f"%{old_suffix}"),
        ).rowcount)

    for left, right in RECIPE_SWAP_FIXES:
        if not recipe_exists(left) or not recipe_exists(right):
            continue
        left_name = con.execute("SELECT name FROM recipes WHERE recipe_id = ?", (left,)).fetchone()[0]
        right_name = con.execute("SELECT name FROM recipes WHERE recipe_id = ?", (right,)).fetchone()[0]
        if left_name == "Faded Bloodied Luclinite Spiked Shield" and right_name == "Faded Bloodied Luclinite Buckler":
            continue
        if left_name != "Faded Bloodied Luclinite Buckler" or right_name != "Faded Bloodied Luclinite Spiked Shield":
            continue
        con.execute("UPDATE recipes SET recipe_id = -1 WHERE recipe_id = ?", (left,))
        con.execute("UPDATE recipes SET recipe_id = ? WHERE recipe_id = ?", (left, right))
        con.execute("UPDATE recipes SET recipe_id = ? WHERE recipe_id = -1", (right,))
        for old, new in ((left, -1), (right, left), (-1, right)):
            con.execute("UPDATE recipe_components SET recipe_id = ? WHERE recipe_id = ?", (new, old))
        con.execute(
            "UPDATE recipe_components SET sub_recipe_id = CASE sub_recipe_id WHEN ? THEN ? WHEN ? THEN ? "
            "ELSE sub_recipe_id END WHERE sub_recipe_id IN (?, ?)",
            (left, right, right, left, left, right),
        )
        count("recipe_swaps", 1)

    for recipe_id, quantity in YIELD_FIXES.items():
        count("yields", con.execute(
            "UPDATE recipes SET output_quantity = ? WHERE recipe_id = ? AND output_quantity <> ?",
            (quantity, recipe_id, quantity),
        ).rowcount)

    for recipe_id, parts in COMPONENT_LIST_FIXES.items():
        if not recipe_exists(recipe_id) or not all(item_exists(item_id) for item_id, _ in parts):
            continue
        current = sorted(con.execute(
            "SELECT item_id, quantity_required FROM recipe_components WHERE recipe_id = ?", (recipe_id,)
        ).fetchall())
        if current == sorted(parts):
            continue
        con.execute("DELETE FROM recipe_components WHERE recipe_id = ?", (recipe_id,))
        for item_id, quantity in parts:
            # Keep the sub-combine link other recipes already use for this item.
            link = con.execute(
                "SELECT sub_recipe_id FROM recipe_components WHERE item_id = ? AND sub_recipe_id > 0 LIMIT 1",
                (item_id,),
            ).fetchone()
            con.execute(
                "INSERT INTO recipe_components (recipe_id, item_id, quantity_required, is_returned, sub_recipe_id) "
                "VALUES (?, ?, ?, 0, ?)",
                (recipe_id, item_id, quantity, link[0] if link else 0),
            )
        count("component_lists", 1)

    for fixes, flag, key in ((CONSUMED_FIXES, 0, "consumed"), (RETURNED_FIXES, 1, "returned")):
        for recipe_id, item_id in fixes:
            count(key, con.execute(
                "UPDATE recipe_components SET is_returned = ? WHERE recipe_id = ? AND item_id = ? AND is_returned <> ?",
                (flag, recipe_id, item_id, flag),
            ).rowcount)

    for recipe_id, (book, item_id) in BOOK_FIXES.items():
        if item_exists(item_id):
            count("books", con.execute(
                "UPDATE recipes SET recipe_book = ?, scribe_item_id = ? WHERE recipe_id = ? "
                "AND COALESCE(recipe_book, '') = ''",
                (book, item_id, recipe_id),
            ).rowcount)

    for recipe_id, book in BOOK_REMOVALS.items():
        count("books_removed", con.execute(
            "UPDATE recipes SET recipe_book = '', scribe_item_id = 0, "
            "notes = CASE WHEN notes = 'Book' THEN '' ELSE notes END "
            "WHERE recipe_id = ? AND recipe_book = ?",
            (recipe_id, book),
        ).rowcount)

    for recipe_id, (book, item_id) in BOOK_REASSIGNMENTS.items():
        if item_exists(item_id):
            count("books_reassigned", con.execute(
                "UPDATE recipes SET recipe_book = ?, scribe_item_id = ? WHERE recipe_id = ? "
                "AND (COALESCE(recipe_book, '') <> ? OR COALESCE(scribe_item_id, 0) <> ?)",
                (book, item_id, recipe_id, book, item_id),
            ).rowcount)

    for recipe_id, note in RECIPE_NOTE_FIXES.items():
        row = con.execute("SELECT COALESCE(notes, '') FROM recipes WHERE recipe_id = ?", (recipe_id,)).fetchone()
        if row is None or note in row[0]:
            continue
        con.execute("UPDATE recipes SET notes = ? WHERE recipe_id = ?",
                    ("; ".join(n for n in (row[0], note) if n), recipe_id))
        count("notes", 1)

    # EQ Traders: Etching Tools from a melancholic merchandiser have no charge.
    count("free_offers", con.execute(
        "UPDATE vendor_items SET is_free = 1 WHERE item_id = 8893 AND COALESCE(price_cp, 0) = 0 "
        "AND COALESCE(is_free, 0) = 0"
    ).rowcount)
    return stats


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--db", type=Path, default=DEFAULT_DB, help="Database to fix")
    args = parser.parse_args()
    if not args.db.is_file():
        print(f"Database not found: {args.db}")
        return 1
    con = sqlite3.connect(args.db)
    stats = apply(con)
    con.commit()
    con.close()
    print(", ".join(f"{v} {k}" for k, v in sorted(stats.items())) or "Nothing to fix")
    return 0


if __name__ == "__main__":
    sys.exit(main())
