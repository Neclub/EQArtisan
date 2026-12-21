"""Fill ingredient sources by hand: export a worksheet, fill it in, import it.

ZAM blocks scripts (HTTP 403), so items the automatic fetch could not source are
listed in a spreadsheet. For each row, open the ZAM page and fill in:

    zam_link  e.g. https://everquest.allakhazam.com/db/item/14334   (ZAM or Lucy item link; replaces current_link)
    action    Farm, Quest, Forage, Fish, Ground, Spell or Drop        (blank = Farm when zam_link is set)
    zone      the zone, or "<N> zones" when it drops in several
    mob       creatures or other detail, shown to the player

Items that drop in too many places to list: paste only the zam_link and leave the rest blank.
The app then shows "Farm - see ZAM" with the link, and the player picks where to farm.
A row with neither zam_link nor action is skipped, unless --all is given: then every blank
row becomes "Farm - see ZAM" with its current link.

The worksheet lists every item that has no source and is used by a counting recipe,
directly or through sub-combines, most-used first. Rows you leave blank stay in the
worksheet the next time you export.

Usage:
    py -3 scripts/manual_sources.py export [--db data/eq_tradeskills.db] [--worksheet data/unsourced_items.csv]
    py -3 scripts/manual_sources.py import [--apply] [--all] [--db ...] [--worksheet ...] [--out data/item_sources.json]

`import` merges the filled rows into data/item_sources.json (applied on rebuild by
import_recipe_catalog.py --item-sources). Add --apply to also write them into the database now.
"""

from __future__ import annotations

import argparse
import csv
import json
import re
import sqlite3
import sys
import urllib.parse
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fetch_zam_sources import apply_item_sources, missing_source_items  # noqa: E402
from seed_db import DEFAULT_DB  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_WORKSHEET = ROOT / "data" / "unsourced_items.csv"
DEFAULT_OUT = ROOT / "data" / "item_sources.json"
ZAM_URL = "https://everquest.allakhazam.com/db/item.html?item={}"
LUCY_URL = "https://lucy.allakhazam.com/item.html?id={}"
ZAM_SEARCH_URL = "https://everquest.allakhazam.com/search.html?q={}"
COLUMNS = ["item_id", "name", "counting_recipes", "current_link", "zam_link", "action", "zone", "mob"]
ACTIONS = {"farm": "Farm", "quest": "Quest", "forage": "Forage", "fish": "Fish", "ground": "Ground",
           "spell": "Spell", "drop": "Drop"}
SEE_ZAM = "see ZAM"
SEE_ZAM_NOTE = "Open the ZAM link to see where it drops and pick where to farm it."
ZAM_ID_RE = re.compile(r"everquest\.allakhazam\.com/db/item(?:/|\.html\?item=)(\d+)")
LUCY_ID_RE = re.compile(r"lucy\.allakhazam\.com/item\.html\?id=(\d+)")

# Unsourced items used by any recipe, with the counting recipes they hold up (following sub-combines upward).
UNSOURCED_QUERY = """
WITH RECURSIVE up(root, recipe_id) AS (
    SELECT recipe_id, recipe_id FROM recipes
    UNION
    SELECT up.root, c.recipe_id FROM up JOIN recipe_components c ON c.sub_recipe_id = up.recipe_id
    WHERE c.sub_recipe_id <> c.recipe_id
),
bad AS (
    SELECT DISTINCT rc.recipe_id, i.item_id, i.name
    FROM recipe_components rc JOIN items i ON i.item_id = rc.item_id
    WHERE rc.sub_recipe_id = 0 AND i.is_craftable = 0 AND i.is_vendor_sold = 0
      AND COALESCE(i.farm_zone, '') = '' AND COALESCE(i.farm_action, '') = ''
)
SELECT b.item_id, b.name, COUNT(DISTINCT CASE WHEN r.counts_toward_350 = 1 THEN up.recipe_id END) AS counting
FROM bad b JOIN up ON up.root = b.recipe_id JOIN recipes r ON r.recipe_id = up.recipe_id
GROUP BY b.item_id HAVING counting > 0 ORDER BY counting DESC, b.item_id
"""


def read_worksheet(path: Path) -> list[dict[str, str]]:
    with path.open(newline="", encoding="utf-8-sig") as handle:
        return [{key: (value or "").strip() for key, value in row.items() if key} for row in csv.DictReader(handle)]


def link_zam_id(link: str) -> int | None:
    """zam_item_id for a ZAM (positive) or Lucy (negative, game item id) link; None if neither."""
    if match := ZAM_ID_RE.search(link):
        return int(match.group(1))
    if match := LUCY_ID_RE.search(link):
        return -int(match.group(1))
    return None


def item_link(name: str, zam_id: int) -> str:
    """The link the app opens for an item; keep in sync with ZamItemUrl in src/core/TextUtil.hpp."""
    if zam_id > 0:
        return ZAM_URL.format(zam_id)
    if zam_id < 0:
        return LUCY_URL.format(-zam_id)
    return ZAM_SEARCH_URL.format(urllib.parse.quote_plus(name.strip().replace("`", "'")))


def zam_ids(db: Path) -> dict[int, int]:
    con = sqlite3.connect(db.resolve().as_uri() + "?mode=ro", uri=True)
    ids = dict(con.execute("SELECT item_id, COALESCE(zam_item_id, 0) FROM items"))
    con.close()
    return ids


def export_worksheet(db: Path, path: Path) -> int:
    con = sqlite3.connect(db.resolve().as_uri() + "?mode=ro", uri=True)
    todo = con.execute(UNSOURCED_QUERY).fetchall()
    con.close()
    ids = zam_ids(db)

    filled: dict[str, dict[str, str]] = {}
    if path.is_file():  # Keep anything typed into the worksheet that has not been imported yet.
        filled = {row["item_id"]: row for row in read_worksheet(path) if row.get("action") or row.get("zam_link")}
    with path.open("w", newline="", encoding="utf-8-sig") as handle:
        writer = csv.DictWriter(handle, fieldnames=COLUMNS)
        writer.writeheader()
        for item_id, name, counting in todo:
            row = {"item_id": item_id, "name": name, "counting_recipes": counting,
                   "current_link": item_link(name, ids.get(item_id, 0))}
            row.update({k: v for k, v in filled.get(str(item_id), {}).items() if k in ("zam_link", "action", "zone", "mob")})
            writer.writerow(row)
    print(f"Wrote {len(todo)} items to {path}")
    return 0


def import_worksheet(db: Path, worksheet: Path, out: Path, apply: bool, fill_all: bool) -> int:
    if not worksheet.is_file():
        print(f"Worksheet not found: {worksheet}. Run the export command first.")
        return 1
    data = json.loads(out.read_text(encoding="utf-8")) if out.is_file() else {"source": "lucy+zam+eqtraders", "items": []}
    records = {int(entry["item_id"]): entry for entry in data["items"]}
    ids = zam_ids(db)

    entries: list[dict] = []
    problems = 0
    for row in read_worksheet(worksheet):
        action_text, zone, link = row.get("action", ""), row.get("zone", ""), row.get("zam_link", "")
        if not action_text and not link and not fill_all:
            continue
        label = f"{row.get('item_id')} {row.get('name')}"
        item_id = int(row["item_id"])
        zam_id = link_zam_id(link) if link else ids.get(item_id, 0)
        if zam_id is None:
            print(f"  skipped {label}: zam_link is not a ZAM or Lucy item link: {link}")
            problems += 1
            continue
        action = ACTIONS.get(action_text.lower(), "") if action_text else ""
        if action_text and not action:
            print(f"  skipped {label}: action '{action_text}' is not one of {', '.join(ACTIONS.values())}")
            problems += 1
            continue
        mob = row.get("mob", "")
        if not zone and (link or fill_all):
            # Source not listed: the player opens the ZAM page and picks where to farm.
            action = action or "Farm"
            zone = SEE_ZAM
            mob = mob or SEE_ZAM_NOTE
        if action and not zone:
            print(f"  skipped {label}: zone is empty")
            problems += 1
            continue
        old = records.get(item_id, {})
        record = {
            "item_id": item_id,
            "name": row["name"],
            "zam_item_id": zam_id or old.get("zam_item_id", 0),
            "action": action or old.get("action", ""),
            "zone": zone or old.get("zone", ""),
            "mob": mob or old.get("mob", ""),
            "via": "manual",
        }
        records[item_id] = record
        entries.append(record)

    out.write_text(json.dumps({"source": data.get("source", "lucy+zam+eqtraders"),
                               "items": [records[k] for k in sorted(records)]}, indent=1), encoding="utf-8")
    print(f"Merged {len(entries)} worksheet rows into {out}" + (f" ({problems} skipped)" if problems else ""))

    if apply:
        con = sqlite3.connect(db)
        try:
            before = len(missing_source_items(con))
            stats = apply_item_sources(con, entries)
            con.commit()
            after = len(missing_source_items(con))
        finally:
            con.close()
        print(f"Applied: {dict(stats)}")
        print(f"Counting-recipe items with no source: {before} -> {after}")
        print("Run export again to refresh the worksheet.")
    return 1 if problems else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=["export", "import"])
    parser.add_argument("--apply", action="store_true", help="import: also write the sources into --db")
    parser.add_argument("--all", action="store_true",
                        help="import: rows left blank become 'Farm - see ZAM' with the item's current link")
    parser.add_argument("--db", type=Path, default=DEFAULT_DB)
    parser.add_argument("--worksheet", type=Path, default=DEFAULT_WORKSHEET)
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT, help="import: item sources JSON to merge into")
    args = parser.parse_args()
    if not args.db.is_file():
        print(f"Database not found: {args.db}")
        return 1
    if args.command == "export":
        return export_worksheet(args.db, args.worksheet)
    return import_worksheet(args.db, args.worksheet, args.out, args.apply, args.all)


if __name__ == "__main__":
    sys.exit(main())
