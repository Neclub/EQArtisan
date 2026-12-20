"""Fill in vendor prices for recipe books using EQResource's "Merchant Sells For".

Usage:
    py -3 scripts/fetch_book_prices.py [--db data/eq_tradeskills.db] [--all] [--dry-run]

For every recipe book named in the recipes table, this looks up the book on
items.eqresource.com. Books the catalog has no price for are added to (or
updated in) the items table, so the Missing books window can show a price.
Use --all to refresh every book, not only the ones without a price.

EQResource lists the real EverQuest item id and the price in platinum, for
example "53.760p" is 53pp 7gp 6sp 0cp = 53760 copper.
"""

import argparse
import html
import json
import re
import sqlite3
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_DB = PROJECT_ROOT / "data" / "eq_tradeskills.db"
SEARCH_URL = "https://items.eqresource.com/dosearch.php"
ITEM_URL = "https://items.eqresource.com/items.php?id={}"
HEADERS = {"User-Agent": "Mozilla/5.0 (Windows NT 10.0; Win64; x64)"}
PAUSE_SECONDS = 1.5


def fetch(url, data=None, tries=5):
    """GET or POST a page, waiting and retrying when the site rate limits."""
    delay = 15
    for _ in range(tries):
        body = urllib.parse.urlencode(data).encode() if data else None
        request = urllib.request.Request(url, data=body, headers=HEADERS)
        try:
            return urllib.request.urlopen(request, timeout=25).read().decode("utf-8", "replace")
        except urllib.error.HTTPError as error:
            if error.code not in (403, 429, 503):
                raise
            time.sleep(delay)
            delay = min(delay * 2, 120)
    raise RuntimeError(f"gave up on {url}")


def sells_for_cp(page):
    match = re.search(r"Merchant Sells For:\s*([\d.]+)p", page)
    return round(float(match.group(1)) * 1000) if match else None


def page_title(page):
    match = re.search(r"<title>(.*?) - EQ Resource", page, re.S)
    return html.unescape(match.group(1)).strip() if match else ""


def find_book(title):
    """Returns (item_id, price_cp) for an exact title match, or None."""
    page = fetch(SEARCH_URL, {"name": title, "searched": "true", "Submit": "Submit"})
    time.sleep(PAUSE_SECONDS)
    if "Merchant Sells For" in page and page_title(page).lower() == title.lower():
        # A single match shows the item page instead of a list.
        item_id = int(re.findall(r"items\.php\?id=(\d+)", page)[-1])
        return item_id, sells_for_cp(page)
    links = re.findall(r"items\.php\?id=(\d+)[^>]*>([^<]+)<", page)
    for item_id, name in links:
        if html.unescape(name).strip().lower() == title.lower():
            price = sells_for_cp(fetch(ITEM_URL.format(item_id)))
            time.sleep(PAUSE_SECONDS)
            return int(item_id), price
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--db", type=Path, default=DEFAULT_DB)
    parser.add_argument("--all", action="store_true", help="refresh books that already have a price")
    parser.add_argument("--dry-run", action="store_true", help="look prices up but do not change the database")
    args = parser.parse_args()

    db = sqlite3.connect(args.db)
    sources = [r[0] for r in db.execute("SELECT DISTINCT recipe_book FROM recipes WHERE recipe_book <> ''")]
    titles = sorted({source.split("_", 2)[-1] for source in sources})

    added = updated = failed = 0
    for title in titles:
        row = db.execute("SELECT item_id, base_cost_cp FROM items WHERE name = ?", (title,)).fetchone()
        if row and row[1] and not args.all:
            continue
        try:
            found = find_book(title)
        except Exception as error:  # Network problems should not stop the other books.
            print(f"  ERROR  {title}: {error}")
            failed += 1
            continue
        if not found or not found[1]:
            print(f"  none   {title}: not found on EQResource")
            failed += 1
            continue
        item_id, price = found
        print(f"  {price:>8} cp  {title}  (item {item_id})")
        if args.dry_run:
            continue
        if row:
            db.execute("UPDATE items SET base_cost_cp = ? WHERE item_id = ?", (price, row[0]))
            updated += 1
        else:
            clash = db.execute("SELECT name FROM items WHERE item_id = ?", (item_id,)).fetchone()
            if clash:
                print(f"  skip   {title}: item id {item_id} already belongs to {clash[0]!r}")
                failed += 1
                continue
            db.execute(
                "INSERT INTO items (item_id, name, is_vendor_sold, base_cost_cp, is_craftable, "
                "farm_action, farm_zone, farm_mob) VALUES (?, ?, 0, ?, 0, '', '', '')",
                (item_id, title, price),
            )
            added += 1
    db.commit()
    db.close()
    print(f"Done: {added} added, {updated} updated, {failed} not priced.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
