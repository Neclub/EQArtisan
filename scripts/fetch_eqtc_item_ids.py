"""Find each farmable item's EQ Traders Corner item page.

The Needs Farming list links items to https://eqtraders.com/items/show_item.php?item=<id>.
EQ Traders uses its own item numbers (not the in-game item ids), so this script looks every
item up by exact name in EQ Traders' item search and records the number it finds.

Items looked up: components of any recipe that no vendor sells and no recipe makes (the
items that can show up in a Needs Farming list). Items EQ Traders does not list are
recorded with eqtc_item_id 0 so later runs do not ask again; the app falls back to an
EQ Traders name search for those.

Search pages are cached in data/eqtraders_cache/ and the result is saved as it goes, so
the script can be stopped and started again. The result is written to
data/eqtc_item_ids.json, which import_recipe_catalog.py applies with --eqtc-items
(or use --apply here to update an existing database).

Usage:
    py -3 scripts/fetch_eqtc_item_ids.py [--refresh] [--apply] [--limit N] [--db data/eq_tradeskills.db]
        [--out data/eqtc_item_ids.json]
"""

from __future__ import annotations

import argparse
import html
import json
import re
import sqlite3
import sys
import urllib.parse
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fetch_eqtraders import Fetcher  # noqa: E402
from seed_db import DEFAULT_DB  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_OUT = ROOT / "data" / "eqtc_item_ids.json"
SEARCH_URL = "https://eqtraders.com/search/search.php"
MAX_PAGES = 6

LINK_RE = re.compile(r'show_item\.php\?item=(\d+)[^"]*"[^>]*>([^<]*)</a>')
RANGE_RE = re.compile(r"(\d+) to (\d+) of (\d+)")


def norm(name: str) -> str:
    return html.unescape(name).replace("`", "'").replace("\xa0", " ").strip().lower()


def candidates(db_path: Path) -> list[tuple[int, str]]:
    con = sqlite3.connect(db_path.resolve().as_uri() + "?mode=ro", uri=True)
    try:
        return list(
            con.execute(
                "SELECT i.item_id, i.name FROM items i "
                "WHERE COALESCE(i.is_vendor_sold, 0) = 0 AND COALESCE(i.is_craftable, 0) = 0 "
                "AND EXISTS (SELECT 1 FROM recipe_components c WHERE c.item_id = i.item_id) "
                "ORDER BY i.item_id"
            )
        )
    finally:
        con.close()


def find_eqtc_id(fetcher: Fetcher, name: str) -> int:
    """EQ Traders' item number for the exact item name, or 0 when it is not listed."""
    wanted = norm(name)
    slug = re.sub(r"[^a-z0-9]+", "_", wanted).strip("_")[:80]
    start = 0
    for _page in range(MAX_PAGES):
        query = urllib.parse.urlencode(
            {"menustr": "035000000000", "min": start, "hits": 0, "data[item]": name.replace("`", "'")}
        )
        page = fetcher.get(f"{SEARCH_URL}?{query}", f"eqtc_search_{slug}_{start}.html")
        for eqtc_id, link_name in LINK_RE.findall(page):
            if norm(link_name) == wanted:
                return int(eqtc_id)
        shown = RANGE_RE.search(page)
        if not shown or int(shown.group(2)) >= int(shown.group(3)):
            return 0
        start = int(shown.group(2))
    return 0


def ensure_column(con: sqlite3.Connection) -> None:
    columns = [row[1] for row in con.execute("PRAGMA table_info(items)")]
    if "eqtc_item_id" not in columns:
        con.execute("ALTER TABLE items ADD COLUMN eqtc_item_id INTEGER DEFAULT 0")


def apply_eqtc_item_ids(con: sqlite3.Connection, entries: list[dict]) -> Counter:
    """Set items.eqtc_item_id from the saved lookups."""
    ensure_column(con)
    stats: Counter = Counter()
    for entry in entries:
        eqtc_id = int(entry.get("eqtc_item_id") or 0)
        if eqtc_id <= 0:
            stats["not_listed"] += 1
            continue
        cursor = con.execute("UPDATE items SET eqtc_item_id = ? WHERE item_id = ?", (eqtc_id, entry["item_id"]))
        stats["ids_set"] += cursor.rowcount
    return stats


def save(path: Path, entries: dict[int, dict]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    rows = [entries[key] for key in sorted(entries)]
    path.write_text(json.dumps({"source": "eqtraders.com", "items": rows}, indent=1), encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--refresh", action="store_true", help="Download pages again instead of using the cache")
    parser.add_argument("--apply", action="store_true", help="Also write the ids into --db")
    parser.add_argument("--limit", type=int, default=0, help="Look up at most N new items (0 = all)")
    parser.add_argument("--db", type=Path, default=DEFAULT_DB, help="Database to read item names from")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT, help="JSON file to write")
    args = parser.parse_args()

    if not args.db.is_file():
        print(f"Database not found: {args.db}")
        return 1

    entries: dict[int, dict] = {}
    if args.out.is_file():
        for entry in json.loads(args.out.read_text(encoding="utf-8"))["items"]:
            entries[entry["item_id"]] = entry

    todo = [(item_id, name) for item_id, name in candidates(args.db) if item_id not in entries]
    if args.limit > 0:
        todo = todo[: args.limit]
    print(f"{len(entries)} items already looked up, {len(todo)} to look up now.")

    fetcher = Fetcher(args.refresh)
    try:
        for number, (item_id, name) in enumerate(todo, 1):
            entries[item_id] = {"item_id": item_id, "name": name, "eqtc_item_id": find_eqtc_id(fetcher, name)}
            if number % 50 == 0:
                save(args.out, entries)
                found = sum(1 for e in entries.values() if e["eqtc_item_id"] > 0)
                print(f"  {number}/{len(todo)} looked up, {found} found so far")
    except KeyboardInterrupt:
        print("Stopped; progress is saved.")
    save(args.out, entries)

    found = sum(1 for e in entries.values() if e["eqtc_item_id"] > 0)
    print(f"{found} of {len(entries)} items have an EQ Traders page. Wrote {args.out}")

    if args.apply:
        con = sqlite3.connect(args.db)
        try:
            stats = apply_eqtc_item_ids(con, list(entries.values()))
            con.commit()
        finally:
            con.close()
        print("Applied: " + ", ".join(f"{v} {k}" for k, v in sorted(stats.items())))
    return 0


if __name__ == "__main__":
    sys.exit(main())
