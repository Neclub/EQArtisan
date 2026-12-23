"""Map group and raid drops to the tradeskill containers they go in.

From Night of Shadows on, tradeskilled armor, gear and weapons are made by putting a
slot-specific drop (for example a Gilded Belt Buckle) into a crafted container (for
example a Forlorn Belt of the Acrobat). The empowering combine is a No Skill combine,
so it is not a recipe in the database; this script records which containers each
drop goes in, so searching the drop finds the tradeskill recipes for its containers.

Older expansions (Torment of Velious to Terror of Luclin) used one generic group ore
and one raid ore for every container, so they are left out on purpose.

Pages are cached in data/eqtraders_cache/ so later runs work offline. The result is
written to data/container_drops.json, which import_recipe_catalog.py applies with
--container-drops (or use --apply here to update an existing database).

Usage:
    py -3 scripts/fetch_container_drops.py [--refresh] [--apply] [--db data/eq_tradeskills.db]
        [--out data/container_drops.json]
"""

from __future__ import annotations

import argparse
import json
import re
import sqlite3
import sys
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fetch_eqtraders import (  # noqa: E402
    BASE_URL,
    BREAK_RE,
    EQ_ITEM_ID_RE,
    ROW_RE,
    Fetcher,
    find_on_eqresource,
    parse_links,
    text_of,
)
from seed_db import DEFAULT_DB, apply_schema  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_OUT = ROOT / "data" / "container_drops.json"

# Expansion -> (group drop word, raid drop word). Every slot drop name contains one of them.
TIER_WORDS = {
    "Night of Shadows": ("Otherworldly", "Apparitional"),
    "Laurion's Song": ("Gallant", "Valiant"),
    "The Outer Brood": ("Uprising", "Rebellion"),
    "Shattering of Ro": ("Unraveling", "Fractured"),
    "Favors of Fortune": ("Mirrored", "Gilded"),
}

# (expansion, eqtraders article, eqtraders sub) for the No Skill Armor, Gear and Weapons pages.
PAGES = [
    ("Night of Shadows", 1505, "NoSArmor"),
    ("Night of Shadows", 1507, "NoSGear"),
    ("Night of Shadows", 1510, "NoSWeapon"),
    ("Laurion's Song", 1705, "LSArmor"),
    ("Laurion's Song", 1729, "LSGear"),
    ("Laurion's Song", 1736, "LSWeapon"),  # The guide links "LSSWeapon", which shows no recipes.
    ("The Outer Brood", 1798, "TOBArmor"),
    ("The Outer Brood", 1799, "TobGear"),
    ("The Outer Brood", 1801, "TobWeapon"),
    ("Shattering of Ro", 1862, "SORArmor"),
    ("Shattering of Ro", 1882, "SoRGear"),
    ("Shattering of Ro", 1914, "SoRWeapon"),
    ("Favors of Fortune", 1925, "FOFArmor"),
    ("Favors of Fortune", 1936, "FOFGear"),
    ("Favors of Fortune", 1957, "FOFWeapon"),
]

def tier_of(name: str, expansion: str) -> str | None:
    group_word, raid_word = TIER_WORDS[expansion]
    words = set(re.findall(r"[a-z']+", name.lower()))
    if group_word.lower() in words:
        return "Group"
    if raid_word.lower() in words:
        return "Raid"
    return None


def read_page(fetcher: Fetcher, expansion: str, article: int, sub: str) -> list[dict]:
    """(drop, container) pairs from one No Skill page, one per distinct pair."""
    url = f"{BASE_URL}/recipes/recipe_page.php?article={article}&rsa=No%20Skill&sb=item&sub={sub}"
    body = fetcher.get(url, f"noskill_{article}_{sub.lower()}.html")
    pairs = []
    for _output_cell, recipe_cell, _trivial_cell in ROW_RE.findall(body):
        components, containers = [], []
        for part in BREAK_RE.split(recipe_cell):
            plain = text_of(part)
            if plain.startswith("Components:"):
                components = parse_links(part)
            elif plain.startswith("In:"):
                containers = parse_links(part)
        for component in components:
            tier = tier_of(component["name"], expansion)
            if tier is None:
                continue
            for container in containers:
                pairs.append(
                    {
                        "drop_name": component["name"],
                        "drop_eqtc_id": component["eqtc_id"],
                        "container_name": container["name"],
                        "container_eqtc_id": container["eqtc_id"],
                        "expansion": expansion,
                        "tier": tier,
                    }
                )
    return pairs


def load_item_ids(db_path: Path) -> dict[str, int]:
    """Lower-case item name -> item id, preferring items some recipe makes."""
    if not db_path.is_file():
        return {}
    con = sqlite3.connect(db_path.resolve().as_uri() + "?mode=ro", uri=True)
    try:
        ids: dict[str, int] = {}
        for item_id, name in con.execute(
            "SELECT i.item_id, i.name FROM items i ORDER BY "
            "EXISTS (SELECT 1 FROM recipes r WHERE r.output_item_id = i.item_id) DESC, i.item_id"
        ):
            ids.setdefault(name.lower(), item_id)
        return ids
    finally:
        con.close()


def resolve_item_id(fetcher: Fetcher, db_ids: dict[str, int], name: str, eqtc_id: int) -> int:
    if name.lower() in db_ids:
        return db_ids[name.lower()]
    body = fetcher.get(f"{BASE_URL}/items/show_item.php?item={eqtc_id}", f"item_{eqtc_id}.html")
    match = EQ_ITEM_ID_RE.search(body)
    if match and int(match.group(1)) > 0:
        return int(match.group(1))
    return find_on_eqresource(fetcher, name) or 0


def apply_container_drops(con: sqlite3.Connection, entries: list[dict]) -> Counter:
    """Write the drop -> container mapping, adding drop items the database lacks."""
    apply_schema(con)
    con.execute("DELETE FROM container_drops")
    stats: Counter = Counter()
    for entry in entries:
        drop_id, container_id = entry["drop_item_id"], entry["container_item_id"]
        if drop_id <= 0 or container_id <= 0:
            stats["skipped_without_id"] += 1
            continue
        cursor = con.execute(
            "INSERT OR IGNORE INTO items (item_id, name, farm_action) VALUES (?, ?, 'Farm')",
            (drop_id, entry["drop_name"]),
        )
        stats["drop_items_added"] += cursor.rowcount
        cursor = con.execute(
            "INSERT OR IGNORE INTO container_drops (drop_item_id, container_item_id, expansion, tier) "
            "VALUES (?, ?, ?, ?)",
            (drop_id, container_id, entry["expansion"], entry["tier"]),
        )
        stats["mappings"] += cursor.rowcount
    return stats


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--refresh", action="store_true", help="Download pages again instead of using the cache")
    parser.add_argument("--apply", action="store_true", help="Also write the mapping into --db")
    parser.add_argument("--db", type=Path, default=DEFAULT_DB, help="Database used to match names (and --apply)")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT, help="JSON file to write")
    args = parser.parse_args()

    fetcher = Fetcher(args.refresh)
    print("Reading No Skill armor, gear and weapon pages...")
    pairs: dict[tuple[str, str], dict] = {}
    per_page: Counter = Counter()
    for expansion, article, sub in PAGES:
        for pair in read_page(fetcher, expansion, article, sub):
            key = (pair["drop_name"].lower(), pair["container_name"].lower())
            if key not in pairs:
                pairs[key] = pair
                per_page[(expansion, sub)] += 1

    print("Resolving item ids...")
    db_ids = load_item_ids(args.db)
    resolved: dict[tuple[str, int], int] = {}
    unresolved: set[str] = set()
    entries = []
    for pair in pairs.values():
        ids = {}
        for role in ("drop", "container"):
            key = (pair[f"{role}_name"], pair[f"{role}_eqtc_id"])
            if key not in resolved:
                resolved[key] = resolve_item_id(fetcher, db_ids, *key)
            ids[role] = resolved[key]
            if ids[role] == 0:
                unresolved.add(pair[f"{role}_name"])
        entries.append(
            {
                "drop_item_id": ids["drop"],
                "drop_name": pair["drop_name"],
                "container_item_id": ids["container"],
                "container_name": pair["container_name"],
                "expansion": pair["expansion"],
                "tier": pair["tier"],
            }
        )
    entries.sort(key=lambda e: (e["expansion"], e["drop_name"], e["container_name"]))

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps({"source": "eqtraders.com", "drops": entries}, indent=1), encoding="utf-8")

    print("\nDrop -> container pairs per page:")
    for (expansion, sub), count in per_page.items():
        print(f"  {expansion:<18} {sub:<10} {count:>4}")
    drops = {e["drop_name"] for e in entries}
    containers = {e["container_name"] for e in entries}
    print(f"  {len(entries)} pairs, {len(drops)} drops, {len(containers)} containers, "
          f"{fetcher.downloads} pages downloaded")
    if unresolved:
        print(f"\n{len(unresolved)} names without an item id (their pairs are skipped):")
        for name in sorted(unresolved):
            print(f"  {name}")
    print(f"Wrote {args.out}")

    if args.apply:
        if not args.db.is_file():
            print(f"Database not found: {args.db}")
            return 1
        con = sqlite3.connect(args.db)
        try:
            stats = apply_container_drops(con, entries)
            con.commit()
        finally:
            con.close()
        print("Applied: " + ", ".join(f"{v} {k}" for k, v in sorted(stats.items())))
    return 0


if __name__ == "__main__":
    sys.exit(main())
