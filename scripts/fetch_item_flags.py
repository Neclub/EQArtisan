"""Find which recipe materials are No Trade.

The planner uses alts' and the guild bank's stock as backup, but a No Trade item
cannot be handed to another character. EverQuest's /outputfile dumps do not say
which items are No Trade, so this script looks the flag up for every item the
planner can pull: recipe components (tools included), conversion items,
enchantment components and recipe books.

Flags come from the daily EQItems dump (https://items.sodeq.org/download.php),
one download that covers nearly every item. Items missing from that dump are
looked up one by one on https://items.eqresource.com/items.php?id=<item id>.
--eqresource-only skips the dump and looks every item up on EQResource, which
takes several hours. --spot-check N compares N random dump flags with EQResource.

Downloads are cached in data/eqresource_cache/ and the result is saved as it goes,
so the script can be stopped and started again. Failed lookups are retried on the
next run; items neither site lists are retried with --retry-missing or --refresh.
Both keep no_trade 0, so the app treats them as tradeable.

The result is written to data/item_flags.json, which import_recipe_catalog.py
applies on a rebuild (--item-flags), or use --apply here to update an existing database.

Usage:
    py -3 scripts/fetch_item_flags.py [--refresh] [--apply] [--limit N] [--retry-missing]
        [--eqresource-only] [--spot-check N] [--db data/eq_tradeskills.db]
        [--out data/item_flags.json]
"""

from __future__ import annotations

import argparse
import gzip
import html
import http.client
import json
import random
import re
import sqlite3
import sys
import time
import urllib.error
import urllib.request
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from seed_db import DEFAULT_DB  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_OUT = ROOT / "data" / "item_flags.json"
CACHE_DIR = ROOT / "data" / "eqresource_cache"
DUMP_URL = "https://items.sodeq.org/downloads/items.txt.gz"
DUMP_FILE = CACHE_DIR / "eqitems_items.txt.gz"
ITEM_URL = "https://items.eqresource.com/items.php?id={}"
HEADERS = {"User-Agent": "EQ Artisan recipe importer"}
REQUEST_DELAY_S = 1.0
RETRIES = 4
MAX_FAILURES_IN_A_ROW = 5
# Real EverQuest item ids are below this; catalog placeholders above it have no page.
MAX_GAME_ITEM_ID = 400000

ADV_LOOT_RE = re.compile(r"Advanced Loot:\s*(\d+)\^")
# The cell beside the item icon holds the flag line, then Class, Race and Slot.
FLAG_CELL_RE = re.compile(r'<td colspan="2" width="380" valign="top">(.*?)</td>', re.S)
BR_RE = re.compile(r"<br\s*/?>", re.I)
TAG_RE = re.compile(r"<[^>]+>")
WS_RE = re.compile(r"\s+")

MATERIALS_SQL = """
SELECT i.item_id, i.name FROM items i WHERE i.item_id IN (
    SELECT item_id FROM recipe_components
    UNION SELECT source_item_id FROM item_conversions
    UNION SELECT target_item_id FROM item_conversions
    UNION SELECT item_id FROM enchantment_components
    UNION SELECT scribe_item_id FROM recipes WHERE COALESCE(scribe_item_id, 0) > 0
) ORDER BY i.item_id
"""


def materials(db_path: Path) -> list[tuple[int, str]]:
    con = sqlite3.connect(db_path.resolve().as_uri() + "?mode=ro", uri=True)
    try:
        return list(con.execute(MATERIALS_SQL))
    finally:
        con.close()


def load_dump(refresh: bool, wanted: set[int]) -> dict[int, int]:
    """item id -> 1 when No Trade, 0 when tradeable, from the EQItems dump."""
    CACHE_DIR.mkdir(parents=True, exist_ok=True)
    if refresh or not DUMP_FILE.is_file():
        print(f"Downloading {DUMP_URL} ...")
        request = urllib.request.Request(DUMP_URL, headers=HEADERS)
        with urllib.request.urlopen(request, timeout=120) as response:
            body = response.read()
        temp = DUMP_FILE.with_suffix(".tmp")
        temp.write_bytes(body)
        temp.replace(DUMP_FILE)

    flags: dict[int, int] = {}
    with gzip.open(DUMP_FILE, "rt", encoding="utf-8", errors="replace", newline="\n") as handle:
        header = handle.readline().rstrip("\r\n").split("|")
        id_col, nodrop_col = header.index("id"), header.index("nodrop")
        for line in handle:
            # id and nodrop are near the start, so a stray "|" further along does not matter.
            cells = line.split("|", max(id_col, nodrop_col) + 1)
            if len(cells) <= max(id_col, nodrop_col) or not cells[id_col].isdigit():
                continue
            item_id = int(cells[id_col])
            # The dump's "nodrop" column is inverted: 0 means the item is No Trade.
            if item_id in wanted and cells[nodrop_col] in ("0", "1"):
                flags[item_id] = 1 if cells[nodrop_col] == "0" else 0
    if flags.get(33439, 1) != 1 or flags.get(13006, 0) != 0:
        raise ValueError("the EQItems dump no longer reads as expected (Seal Pattern / Water Flask)")
    return flags


class Fetcher:
    def __init__(self, refresh: bool) -> None:
        self.refresh = refresh
        self.last_request = 0.0
        self.downloads = 0
        CACHE_DIR.mkdir(parents=True, exist_ok=True)

    def get(self, item_id: int, force: bool = False) -> str:
        path = CACHE_DIR / f"item_{item_id}.html"
        if path.is_file() and not (self.refresh or force):
            return path.read_text(encoding="utf-8")
        request = urllib.request.Request(ITEM_URL.format(item_id), headers=HEADERS)
        backoff = 15.0
        for attempt in range(1, RETRIES + 1):
            wait = REQUEST_DELAY_S - (time.monotonic() - self.last_request)
            if wait > 0:
                time.sleep(wait)
            try:
                with urllib.request.urlopen(request, timeout=30) as response:
                    body = response.read().decode("utf-8", errors="replace")
                self.last_request = time.monotonic()
                break
            except (OSError, http.client.HTTPException) as error:
                self.last_request = time.monotonic()
                code = error.code if isinstance(error, urllib.error.HTTPError) else 0
                if attempt == RETRIES or code == 404:
                    raise OSError(str(error)) from error
                print(f"  retrying item {item_id} in {backoff:.0f}s ({error})")
                time.sleep(backoff)
                backoff *= 2
        self.downloads += 1
        # Only keep pages that are recognizably an item page or EQResource's "unknown item" page.
        if parse_page(body, item_id) is not None:
            path.write_text(body, encoding="utf-8")
        return body


def parse_page(page: str, item_id: int) -> tuple[str, int] | None:
    """("eqresource", no_trade), ("missing", 0), or None when the page cannot be read."""
    loot = ADV_LOOT_RE.search(page)
    if not loot:
        return ("missing", 0) if "Invalid Item ID" in page else None
    if int(loot.group(1)) != item_id:
        return None
    cell = FLAG_CELL_RE.search(page)
    if not cell:
        return None
    for part in BR_RE.split(cell.group(1)):
        line = WS_RE.sub(" ", html.unescape(TAG_RE.sub("", part))).strip()
        if ":" in line:
            break  # Class:, Race: and Slot: follow the flag line.
        if any(flag.strip().lower() == "no trade" for flag in line.split(",")):
            return "eqresource", 1
    return "eqresource", 0


def look_up(fetcher: Fetcher, item_id: int, force: bool = False) -> tuple[str, int]:
    if item_id <= 0 or item_id >= MAX_GAME_ITEM_ID:
        return "missing", 0
    try:
        return parse_page(fetcher.get(item_id, force), item_id) or ("failed", 0)
    except OSError as error:
        cause = error.__cause__
        if isinstance(cause, urllib.error.HTTPError) and cause.code == 404:
            return "missing", 0
        print(f"  item {item_id} failed: {error}")
        return "failed", 0


def ensure_column(con: sqlite3.Connection) -> None:
    columns = [row[1] for row in con.execute("PRAGMA table_info(items)")]
    if "no_trade" not in columns:
        con.execute("ALTER TABLE items ADD COLUMN no_trade INTEGER DEFAULT 0")


def apply_item_flags(con: sqlite3.Connection, entries: list[dict]) -> Counter:
    """Set items.no_trade from the saved lookups."""
    ensure_column(con)
    stats: Counter = Counter()
    for entry in entries:
        no_trade = 1 if entry.get("no_trade") else 0
        cursor = con.execute("UPDATE items SET no_trade = ? WHERE item_id = ?", (no_trade, entry["item_id"]))
        stats["no_trade" if no_trade else "tradeable"] += cursor.rowcount
    return stats


def save(path: Path, entries: dict[int, dict]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    rows = ",\n".join("  " + json.dumps(entries[key]) for key in sorted(entries))
    temp = path.with_suffix(".tmp")
    temp.write_text('{\n "source": "items.sodeq.org+eqresource.com",\n "items": [\n' + rows + "\n ]\n}\n",
                    encoding="utf-8")
    temp.replace(path)


def entry_for(item_id: int, name: str, source: str, no_trade: int) -> dict:
    return {"item_id": item_id, "name": name, "no_trade": no_trade, "source": source}


def spot_check(fetcher: Fetcher, entries: dict[int, dict], count: int) -> None:
    """Compare an even mix of No Trade and tradeable dump flags with EQResource."""
    rng = random.Random(1)
    sample = []
    for value in (1, 0):
        pool = [e for e in entries.values() if e["source"] == "eqitems" and e["no_trade"] == value]
        sample += rng.sample(pool, min(len(pool), (count + value) // 2))
    stats: Counter = Counter()
    for entry in sample:
        source, no_trade = look_up(fetcher, entry["item_id"])
        if source != "eqresource":
            stats[source] += 1
        elif no_trade == entry["no_trade"]:
            stats["agree"] += 1
        else:
            stats["disagree"] += 1
            print(f"  {entry['item_id']} {entry['name']}: dump {entry['no_trade']}, EQResource {no_trade}")
    print("Spot check: " + ", ".join(f"{v} {k}" for k, v in sorted(stats.items())))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--refresh", action="store_true", help="Download again and look every item up again")
    parser.add_argument("--apply", action="store_true", help="Also write the flags into --db")
    parser.add_argument("--limit", type=int, default=0, help="Look up at most N items on EQResource (0 = all)")
    parser.add_argument("--retry-missing", action="store_true", help="Ask again for items neither site listed")
    parser.add_argument("--eqresource-only", action="store_true",
                        help="Skip the EQItems dump and look every item up on EQResource (several hours)")
    parser.add_argument("--spot-check", type=int, default=0, metavar="N",
                        help="Compare N random flags from the dump with EQResource")
    parser.add_argument("--db", type=Path, default=DEFAULT_DB, help="Database to read materials from")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT, help="JSON file to write")
    args = parser.parse_args()

    if not args.db.is_file():
        print(f"Database not found: {args.db}")
        return 1

    entries: dict[int, dict] = {}
    if args.out.is_file():
        for entry in json.loads(args.out.read_text(encoding="utf-8"))["items"]:
            entries[entry["item_id"]] = entry

    def needs_lookup(item_id: int) -> bool:
        source = entries.get(item_id, {}).get("source", "")
        if args.refresh or source in ("", "failed"):
            return True
        if source == "missing":
            return args.retry_missing
        return args.eqresource_only and source == "eqitems"

    items = materials(args.db)
    todo = [(item_id, name) for item_id, name in items if needs_lookup(item_id)]
    print(f"{len(items)} materials, {len(todo)} to look up now.")

    if todo and not args.eqresource_only:
        try:
            dump = load_dump(args.refresh, {item_id for item_id, _ in items})
        except (OSError, EOFError, ValueError, http.client.HTTPException) as error:
            print(f"Could not read the EQItems dump: {error}")
            print("Try again later, or use --eqresource-only to look every item up on EQResource.")
            return 1
        for item_id, name in todo:
            if item_id in dump:
                entries[item_id] = entry_for(item_id, name, "eqitems", dump[item_id])
        remaining = [(item_id, name) for item_id, name in todo if item_id not in dump]
        print(f"{len(todo) - len(remaining)} found in the EQItems dump, {len(remaining)} left for EQResource.")
        todo = remaining
        save(args.out, entries)

    if args.limit > 0:
        todo = todo[: args.limit]

    fetcher = Fetcher(args.refresh)
    failures = 0
    try:
        for number, (item_id, name) in enumerate(todo, 1):
            previous = entries.get(item_id, {}).get("source", "")
            source, no_trade = look_up(fetcher, item_id, force=previous == "missing")
            # A failed refresh keeps the flag found earlier.
            if source == "eqresource" or previous in ("", "failed", "missing"):
                entries[item_id] = entry_for(item_id, name, source, no_trade)
            failures = failures + 1 if source == "failed" else 0
            if failures >= MAX_FAILURES_IN_A_ROW:
                print(f"Stopped after {failures} failed lookups in a row; run again later to continue.")
                break
            if number % 50 == 0:
                save(args.out, entries)
                print(f"  {number}/{len(todo)} looked up on EQResource")
        if args.spot_check > 0:
            spot_check(fetcher, entries, args.spot_check)
    except KeyboardInterrupt:
        print("Stopped; progress is saved.")
    save(args.out, entries)

    sources = Counter(e["source"] for e in entries.values())
    no_trade_total = sum(1 for e in entries.values() if e["no_trade"])
    print(f"{no_trade_total} of {len(entries)} materials are No Trade ("
          + ", ".join(f"{v} {k}" for k, v in sorted(sources.items())) + f"). Wrote {args.out}")

    if args.apply:
        con = sqlite3.connect(args.db)
        try:
            stats = apply_item_flags(con, list(entries.values()))
            con.commit()
        finally:
            con.close()
        print("Applied: " + ", ".join(f"{v} {k}" for k, v in sorted(stats.items())))
    return 0


if __name__ == "__main__":
    sys.exit(main())
