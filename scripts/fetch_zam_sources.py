"""Fill missing ingredient sources using Lucy's itemlist, cached ZAM/Lucy pages and EQ Traders.

1. Reads Project Design INFO/Lucy Items/itemlist.txt (when present) to record which
   EverQuest in-game item ids exist on Lucy (https://lucy.allakhazam.com/item.html?id=<id>),
   storing zam_item_id = -item_id as a verified Lucy link when the direct ZAM id is unknown,
   so items not on Lucy yet never lead to a 404.
2. Uses any cached Lucy / Allakhazam pages in data/zam_cache/ (which store the exact
   positive ZAM item id + merchant/drop/forage/fish/ground/quest sources). Pass --online-zam
   to also query Lucy/ZAM live when not rate-limited by Cloudflare.
3. For remaining unsourced items, reads or fetches their EQ Traders item page
   (https://www.eqtraders.com/items/show_item.php?item=<eqtc_id>), resolving eqtc_id first
   from cached recipe pages in data/eqtraders_cache/ and otherwise via EQ Traders item
   search (verifying "EQ item ID: <id>" on the page when present).

Single-zone items record that zone name; multi-zone items record "<N> zones" alongside
the ZAM/Lucy link so the player can open ZAM and choose where to farm.

Results are written to data/item_sources.json (applied on rebuild via
import_recipe_catalog.py --item-sources and --lucy-items).

Usage:
    py -3 scripts/fetch_zam_sources.py [--apply] [--refresh] [--online-zam] [--limit N]
        [--lucy-items "Project Design INFO/Lucy Items/itemlist.txt"]
        [--db data/eq_tradeskills.db] [--out data/item_sources.json]
"""

from __future__ import annotations

import argparse
import csv
import html
import json
import re
import sqlite3
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from collections import Counter, defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from seed_db import DEFAULT_DB  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
ZAM_CACHE_DIR = ROOT / "data" / "zam_cache"
EQTC_CACHE_DIR = ROOT / "data" / "eqtraders_cache"
DEFAULT_LUCY_LIST = ROOT / "Project Design INFO" / "Lucy Items" / "itemlist.txt"
DEFAULT_OUT = ROOT / "data" / "item_sources.json"

LUCY_URL = "https://lucy.allakhazam.com/item.html?id={}"
ZAM_URL = "https://everquest.allakhazam.com/db/item.html?item={}"
EQTC_ITEM_URL = "https://www.eqtraders.com/items/show_item.php?item={}"
EQTC_SEARCH_URL = "https://www.eqtraders.com/search/search.php"

HEADERS = {
    "User-Agent": (
        "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        "(KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36"
    ),
    "Referer": "https://www.eqtraders.com/search/search.php",
}
EQTC_DELAY_S = 0.75
ZAM_DELAY_S = 1.8
RETRIES = 4

TAG_RE = re.compile(r"<[^>]+>")
SCRIPT_RE = re.compile(r"<(script|style)\b[^>]*>.*?</\1>", re.S | re.I)
ZAM_LINK_RE = re.compile(r"everquest\.allakhazam\.com/db/item\.html\?item=(\d+)")
LUCY_SECTION_RE = re.compile(
    r"<h2[^>]*>\s*(Sold by|Drops from)\s*</h2>\s*</header>\s*<div[^>]*>.*?<tbody[^>]*>(.*?)</tbody>",
    re.S | re.I,
)
ROW_CELLS_RE = re.compile(r"<tr[^>]*>\s*<td[^>]*>(.*?)</td>\s*<td[^>]*>(.*?)</td>\s*</tr>", re.S | re.I)
MERCHANT_TAG_RE = re.compile(r"\s*\[[^\]]+\]\s*$")
EQTC_LINK_RE = re.compile(r'show_item\.php\?item=(\d+)[^>]*>([^<]+)<')
EQ_ITEM_ID_RE = re.compile(r"EQ item ID:\s*(\d+)", re.I)


def clean_text(fragment: str) -> str:
    text = html.unescape(TAG_RE.sub(" ", fragment)).replace("\xa0", " ")
    return re.sub(r"\s+", " ", text).strip()


def format_zones(zones: list[str]) -> str:
    unique = list(dict.fromkeys(z for z in zones if z))
    if not unique:
        return ""
    return unique[0] if len(unique) == 1 else f"{len(unique)} zones"


def format_names(names: list[str], limit: int = 3) -> str:
    unique = list(dict.fromkeys(n for n in names if n))
    if not unique:
        return ""
    shown = ", ".join(unique[:limit])
    extra = len(unique) - limit
    return f"{shown} (+{extra} more)" if extra > 0 else shown


def load_lucy_itemlist(path: Path) -> set[int]:
    """Read EverQuest item ids known to exist on Lucy from itemlist.txt."""
    ids: set[int] = set()
    if not path.is_file():
        return ids
    with path.open(encoding="utf-8", errors="replace", newline="") as handle:
        reader = csv.reader(handle)
        next(reader, None)
        for row in reader:
            if row and row[0].isdigit():
                ids.add(int(row[0]))
    return ids


class Fetcher:
    def __init__(self, refresh: bool) -> None:
        self.refresh = refresh
        self.last_eqtc = 0.0
        self.last_zam = 0.0
        self.downloads = 0
        self.zam_blocked = False
        ZAM_CACHE_DIR.mkdir(parents=True, exist_ok=True)
        EQTC_CACHE_DIR.mkdir(parents=True, exist_ok=True)

    def get_cached(self, directory: Path, name: str) -> str | None:
        path = directory / name
        if not path.is_file():
            return None
        body = path.read_text(encoding="utf-8", errors="replace")
        return None if body == "__NOT_FOUND__" else body

    def fetch_zam(self, url: str, cache_name: str, online: bool) -> str | None:
        path = ZAM_CACHE_DIR / cache_name
        if path.is_file() and not self.refresh:
            body = path.read_text(encoding="utf-8", errors="replace")
            return None if body == "__NOT_FOUND__" else body
        if not online or self.zam_blocked:
            return None
        wait = ZAM_DELAY_S - (time.monotonic() - self.last_zam)
        if wait > 0:
            time.sleep(wait)
        try:
            with urllib.request.urlopen(urllib.request.Request(url, headers=HEADERS), timeout=25) as resp:
                body = resp.read().decode("utf-8", errors="replace")
            self.last_zam = time.monotonic()
            self.downloads += 1
            path.write_text(body, encoding="utf-8")
            return body
        except urllib.error.HTTPError as error:
            self.last_zam = time.monotonic()
            if error.code == 404:
                path.write_text("__NOT_FOUND__", encoding="utf-8")
            elif error.code in (403, 429, 503):
                print(f"    ZAM returned HTTP {error.code}; switching remaining items to EQ Traders")
                self.zam_blocked = True
            return None
        except OSError:
            self.last_zam = time.monotonic()
            return None

    def fetch_eqtc(self, url: str, cache_name: str, post_data: dict[str, str] | None = None) -> str | None:
        path = EQTC_CACHE_DIR / cache_name
        if path.is_file() and not self.refresh:
            body = path.read_text(encoding="utf-8", errors="replace")
            return None if body == "__NOT_FOUND__" else body
        encoded = urllib.parse.urlencode(post_data).encode() if post_data else None
        for attempt in range(1, RETRIES + 1):
            wait = EQTC_DELAY_S * attempt - (time.monotonic() - self.last_eqtc)
            if wait > 0:
                time.sleep(wait)
            try:
                req = urllib.request.Request(url, data=encoded, headers=HEADERS)
                with urllib.request.urlopen(req, timeout=30) as resp:
                    body = resp.read().decode("utf-8", errors="replace")
                self.last_eqtc = time.monotonic()
                self.downloads += 1
                path.write_text(body, encoding="utf-8")
                return body
            except urllib.error.HTTPError as error:
                self.last_eqtc = time.monotonic()
                if error.code == 404:
                    path.write_text("__NOT_FOUND__", encoding="utf-8")
                    return None
                if attempt == RETRIES:
                    return None
                time.sleep(5 * attempt)
            except OSError:
                self.last_eqtc = time.monotonic()
                if attempt == RETRIES:
                    return None
                time.sleep(3 * attempt)
        return None


def parse_lucy(body: str) -> tuple[int, dict[str, str] | None]:
    zam_match = ZAM_LINK_RE.search(body)
    zam_id = int(zam_match.group(1)) if zam_match else 0

    sections: dict[str, list[tuple[str, str]]] = {}
    for match in LUCY_SECTION_RE.finditer(body):
        kind = match.group(1).strip().lower()
        pairs = []
        for npc_html, zone_html in ROW_CELLS_RE.findall(match.group(2)):
            npc = MERCHANT_TAG_RE.sub("", clean_text(npc_html)).strip()
            zone = clean_text(zone_html)
            if npc or zone:
                pairs.append((npc, zone))
        if pairs:
            sections[kind] = pairs

    if "sold by" in sections:
        pairs = sections["sold by"]
        zones = [zone for _, zone in pairs if zone]
        npcs = [npc for npc, _ in pairs if npc]
        return zam_id, {"action": "Vendor", "zone": format_zones(zones), "mob": format_names(npcs)}

    if "drops from" in sections:
        pairs = sections["drops from"]
        by_zone: dict[str, list[str]] = defaultdict(list)
        for npc, zone in pairs:
            by_zone[zone or "Unknown zone"].append(npc)
        ordered = [z for z, _ in sorted(by_zone.items(), key=lambda kv: (-len(set(kv[1])), kv[0])) if z != "Unknown zone"]
        all_npcs = [npc for npc, _ in pairs if npc]
        return zam_id, {"action": "Farm", "zone": format_zones(ordered), "mob": format_names(all_npcs)}

    return zam_id, None


def extract_zam_section(clean_body: str, heading: str) -> str:
    pattern = re.compile(
        r"<section\b[^>]*>\s*<details\b[^>]*>\s*<summary\b[^>]*>\s*<h2[^>]*>\s*"
        + re.escape(heading)
        + r"\s*</h2>.*?</details>\s*</section>",
        re.S | re.I,
    )
    match = pattern.search(clean_body)
    return match.group(0) if match else ""


def parse_zam(body: str) -> dict[str, str] | None:
    stripped = SCRIPT_RE.sub("", body)
    end = stripped.find("Send a correction")
    main = stripped[:end] if end > 0 else stripped

    zones_sec = extract_zam_section(main, "Zone(s) Found In:")
    zones = [clean_text(z) for z in re.findall(r'<a [^>]*href="/db/zone/\d+"[^>]*>(.*?)</a>', zones_sec, re.S)]
    prose_notes = [clean_text(p) for p in re.findall(r'<div class="prose-legacy">(.*?)</div>', main, re.S)]
    note = next((n for n in prose_notes if n), "")

    for phrase, action in (
        ("This item is found by foraging.", "Forage"),
        ("This item is found by fishing.", "Fish"),
        ("This item is a ground spawn.", "Ground"),
    ):
        if phrase in main:
            return {"action": action, "zone": format_zones(zones), "mob": note[:120]}

    drops_sec = extract_zam_section(main, "Drops")
    if drops_sec:
        drop_zones = [clean_text(z) for z in re.findall(r"<strong>(.*?)</strong>\s*<div[^>]*>\s*<table.*?</table>", drops_sec, re.S)]
        npcs = [clean_text(n) for n in re.findall(r'<a [^>]*href="/db/npc/\d+"[^>]*>(.*?)</a>', drops_sec, re.S)]
        if drop_zones or npcs:
            return {"action": "Farm", "zone": format_zones(drop_zones or zones), "mob": format_names(npcs)}

    summoned_sec = extract_zam_section(main, "Summoned")
    if summoned_sec or "This item is summoned." in main:
        spells = [clean_text(s) for s in re.findall(r'<a [^>]*href="/db/spell\.html\?spell=\d+"[^>]*>(.*?)</a>', summoned_sec or main, re.S)]
        if not spells:
            spells = [clean_text(s) for s in re.findall(r"<td[^>]*>(.*?)</td>", summoned_sec, re.S)]
        return {"action": "Spell", "zone": "", "mob": format_names(spells)}

    given_sec = extract_zam_section(main, "Obtained From")
    if given_sec:
        given_zones = [clean_text(z) for z in re.findall(r"<strong>(.*?)</strong>", given_sec, re.S)]
        npcs = [clean_text(n) for n in re.findall(r'<a [^>]*href="/db/npc/\d+"[^>]*>(.*?)</a>', given_sec, re.S)]
        return {"action": "Quest", "zone": format_zones(given_zones or zones), "mob": format_names(npcs) or note[:120]}

    reward_sec = extract_zam_section(main, "Quest Reward")
    if reward_sec:
        quests = [clean_text(q) for q in re.findall(r'<a [^>]*href="/db/quest/\d+"[^>]*>(.*?)</a>', reward_sec, re.S)]
        return {"action": "Quest", "zone": format_zones(zones), "mob": format_names(quests) or note[:120]}

    if note.lower().startswith(("obtained from", "sold by")):
        action = "Vendor" if note.lower().startswith("sold by") else "Quest"
        return {"action": action, "zone": format_zones(zones), "mob": note[:120]}

    if '<section id="regMerchants"' in main:
        return {"action": "Vendor", "zone": format_zones(zones), "mob": note[:120]}

    return None


def parse_eqtc_item_page(body: str) -> tuple[int, dict[str, str] | None]:
    """Return (eq_item_id_or_0, source_or_None) from an EQ Traders item page."""
    id_match = EQ_ITEM_ID_RE.search(body)
    eq_id = int(id_match.group(1)) if id_match else 0
    pos = body.find('<span class="headers">Sources:</span>')
    if pos < 0:
        return eq_id, None
    end = body.find("<hr", pos)
    block = body[pos : end if end > 0 else pos + 12000]
    if "No Sources found" in block:
        return eq_id, None

    sections = re.split(r"<li>\s*This item (?:is|can be)\s+", block, flags=re.I)[1:]
    chosen: dict[str, str] | None = None
    priority = {"Vendor": 1, "Forage": 2, "Fish": 2, "Ground": 2, "Spell": 3, "Farm": 3, "Quest": 4}
    for sec in sections:
        head = sec.split("<ul", 1)[0].lower()
        rest = "<ul" + sec.split("<ul", 1)[1] if "<ul" in sec else ""
        if "vendor" in head or "sold by" in head or "purchased" in head or "bought" in head:
            action = "Vendor"
        elif "foraged" in head:
            action = "Forage"
        elif "fished" in head:
            action = "Fish"
        elif "ground spawn" in head:
            action = "Ground"
        elif "summoned" in head or "imbued" in head or "enchanted" in head:
            action = "Spell"
        elif "dropped from mobs" in head:
            action = "Farm"
        elif "quest" in head:
            action = "Quest"
        else:
            action = "Farm"

        nested_zones = re.findall(r"<li>\s*([^<]+?)\s*<ul>(.*?)</ul>", rest, flags=re.S | re.I)
        if nested_zones:
            zones = [clean_text(z) for z, _ in nested_zones]
            mobs = [
                clean_text(m)
                for _, inner in nested_zones
                for m in re.findall(r"<li>(.*?)</li>", inner, flags=re.S | re.I)
            ]
        else:
            zones = [clean_text(z) for z in re.findall(r"<li>(.*?)</li>", rest, flags=re.S | re.I)]
            mobs = []

        note_match = re.search(r"Note:\s*([^<]+)", sec, re.I)
        note = clean_text(note_match.group(1)) if note_match else ""
        overseer = any("Overseer" in z for z in zones)
        clean_zones = [z for z in zones if "Overseer" not in z]
        candidate = {
            "action": action,
            "zone": format_zones(clean_zones),
            "mob": ("Overseer" if overseer else format_names(mobs)) or note[:120],
        }
        if chosen is None or priority[action] < priority[chosen["action"]]:
            chosen = candidate
    return eq_id, chosen


def index_cached_eqtc() -> tuple[dict[int, int], dict[str, list[int]]]:
    """Scan data/eqtraders_cache/ for eq_item_id -> eqtc_id and item_name -> [eqtc_ids]."""
    by_eq_id: dict[int, int] = {}
    by_name: dict[str, list[int]] = defaultdict(list)
    if not EQTC_CACHE_DIR.is_dir():
        return by_eq_id, by_name
    for path in EQTC_CACHE_DIR.glob("*.html"):
        body = path.read_text(encoding="utf-8", errors="replace")
        if path.name.startswith("item_"):
            try:
                eqtc_id = int(path.stem.split("_", 1)[1])
            except ValueError:
                continue
            id_match = EQ_ITEM_ID_RE.search(body)
            if id_match:
                by_eq_id[int(id_match.group(1))] = eqtc_id
            continue
        for eqtc_str, raw_name in EQTC_LINK_RE.findall(body):
            key = clean_text(raw_name).lower()
            eid = int(eqtc_str)
            if eid not in by_name[key]:
                by_name[key].append(eid)
    return by_eq_id, by_name


def find_source_on_eqtc(
    fetcher: Fetcher,
    item_id: int,
    name: str,
    by_eq_id: dict[int, int],
    by_name: dict[str, list[int]],
) -> dict[str, str] | None:
    candidates: list[int] = []
    if item_id in by_eq_id:
        candidates.append(by_eq_id[item_id])
    for eid in by_name.get(name.strip().lower(), []):
        if eid not in candidates:
            candidates.append(eid)

    if not candidates:
        slug = re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_")[:60]
        search_html = fetcher.fetch_eqtc(
            EQTC_SEARCH_URL,
            f"search_{item_id}_{slug}.html",
            {"data[item]": name, "menustr": "035000000000", "min": "0", "hits": "0"},
        )
        if search_html:
            for eqtc_str, link_name in EQTC_LINK_RE.findall(search_html):
                if clean_text(link_name).lower() == name.strip().lower():
                    eid = int(eqtc_str)
                    if eid not in candidates:
                        candidates.append(eid)

    fallback_source: dict[str, str] | None = None
    for eid in candidates[:4]:
        page = fetcher.fetch_eqtc(EQTC_ITEM_URL.format(eid), f"item_{eid}.html")
        if not page:
            continue
        page_eq_id, source = parse_eqtc_item_page(page)
        if page_eq_id == item_id:
            return source
        if page_eq_id == 0 and source and fallback_source is None:
            fallback_source = source
    return fallback_source


def missing_source_items(con: sqlite3.Connection) -> list[tuple[int, str, int]]:
    return con.execute(
        """
        SELECT i.item_id, i.name, COUNT(DISTINCT r.recipe_id) AS uses
        FROM recipe_components rc
        JOIN recipes r ON r.recipe_id = rc.recipe_id
        JOIN items i ON i.item_id = rc.item_id
        WHERE r.counts_toward_350 = 1
          AND rc.sub_recipe_id = 0
          AND i.is_craftable = 0
          AND i.is_vendor_sold = 0
          AND COALESCE(i.farm_zone, '') = ''
          AND COALESCE(i.farm_action, '') = ''
        GROUP BY i.item_id
        ORDER BY uses DESC, i.item_id
        """
    ).fetchall()


def ensure_zam_column(con: sqlite3.Connection) -> None:
    cols = {row[1] for row in con.execute("PRAGMA table_info(items)")}
    if "zam_item_id" not in cols:
        con.execute("ALTER TABLE items ADD COLUMN zam_item_id INTEGER DEFAULT 0")


def apply_lucy_itemlist(con: sqlite3.Connection, lucy_ids: set[int]) -> int:
    """Mark items known to exist on Lucy with zam_item_id = -item_id when no direct ZAM id is set."""
    if not lucy_ids:
        return 0
    ensure_zam_column(con)
    existing = [row[0] for row in con.execute("SELECT item_id FROM items WHERE COALESCE(zam_item_id, 0) = 0")]
    updates = [(-iid, iid) for iid in existing if iid in lucy_ids]
    con.executemany("UPDATE items SET zam_item_id = ? WHERE item_id = ? AND COALESCE(zam_item_id, 0) = 0", updates)
    return len(updates)


def apply_item_sources(con: sqlite3.Connection, entries: list[dict], lucy_ids: set[int] | None = None) -> Counter:
    """Fill blank farm_action/farm_zone/farm_mob and zam_item_id on items."""
    ensure_zam_column(con)
    stats: Counter = Counter()
    for entry in entries:
        item_id = int(entry["item_id"])
        zam_id = int(entry.get("zam_item_id") or 0)
        action = (entry.get("action") or "").strip()
        zone = (entry.get("zone") or "").strip()
        mob = (entry.get("mob") or "").strip()
        if zam_id != 0:
            cur = con.execute(
                "UPDATE items SET zam_item_id = ? WHERE item_id = ? AND COALESCE(zam_item_id, 0) <= 0",
                (zam_id, item_id),
            )
            stats["zam_ids_set"] += cur.rowcount
        if action:
            cur = con.execute(
                """
                UPDATE items
                SET farm_action = ?, farm_zone = ?, farm_mob = ?
                WHERE item_id = ? AND COALESCE(farm_action, '') = '' AND COALESCE(farm_zone, '') = ''
                """,
                (action, zone, mob, item_id),
            )
            if cur.rowcount:
                stats["sources_filled"] += 1
                stats[f"action_{action}"] += 1
    if lucy_ids:
        stats["lucy_links_set"] = apply_lucy_itemlist(con, lucy_ids)
    return stats


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--refresh", action="store_true", help="Re-download pages instead of using local caches")
    parser.add_argument("--online-zam", action="store_true", help="Also query Lucy/ZAM live when not in data/zam_cache")
    parser.add_argument("--apply", action="store_true", help="Write discovered sources and Lucy/ZAM ids into --db")
    parser.add_argument("--limit", type=int, default=0, help="Only process the first N missing items (0 = all)")
    parser.add_argument("--lucy-items", type=Path, default=DEFAULT_LUCY_LIST, help="Path to Lucy itemlist.txt")
    parser.add_argument("--db", type=Path, default=DEFAULT_DB, help="Database to read and optionally update")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT, help="JSON file to write")
    args = parser.parse_args()

    if not args.db.is_file():
        print(f"Database not found: {args.db}")
        return 1

    lucy_ids = load_lucy_itemlist(args.lucy_items)
    print(f"Loaded {len(lucy_ids)} verified Lucy item ids from {args.lucy_items.name}" if lucy_ids else "No Lucy itemlist found")

    con = sqlite3.connect(args.db)
    targets = missing_source_items(con)
    con.close()
    if args.limit > 0:
        targets = targets[: args.limit]
    print(f"Checking {len(targets)} unsourced items (most-used in counting recipes first)...", flush=True)

    by_eq_id, by_name = index_cached_eqtc()
    fetcher = Fetcher(args.refresh)

    records_by_id: dict[int, dict] = {}
    if args.out.is_file() and not args.refresh:
        for row in json.loads(args.out.read_text(encoding="utf-8")).get("items", []):
            records_by_id[int(row["item_id"])] = row

    summary: Counter = Counter()
    for index, (item_id, name, _uses) in enumerate(targets, start=1):
        if index % 50 == 0:
            print(f"  {index}/{len(targets)} ({fetcher.downloads} pages downloaded)", flush=True)

        zam_id = -item_id if item_id in lucy_ids else 0
        source: dict[str, str] | None = None
        via = "none"

        lucy_body = fetcher.fetch_zam(LUCY_URL.format(item_id), f"lucy_{item_id}.html",
                                      online=args.online_zam and (not lucy_ids or item_id in lucy_ids))
        if lucy_body:
            parsed_zam, source = parse_lucy(lucy_body)
            if parsed_zam > 0:
                zam_id = parsed_zam
            if source:
                via = "lucy"

        if source is None and zam_id > 0:
            zam_body = fetcher.fetch_zam(ZAM_URL.format(zam_id), f"zam_{zam_id}.html", online=args.online_zam)
            if zam_body:
                source = parse_zam(zam_body)
                if source:
                    via = "zam"

        if source is None:
            source = find_source_on_eqtc(fetcher, item_id, name, by_eq_id, by_name)
            if source:
                via = "eqtraders"

        if source is None and name.startswith(("Enchanted ", "Imbued ")):
            source = {"action": "Spell", "zone": "", "mob": "Caster enchantment / imbue spell"}
            via = "enchant_name"

        record = {
            "item_id": item_id,
            "name": name,
            "zam_item_id": zam_id,
            "action": source["action"] if source else "",
            "zone": source["zone"] if source else "",
            "mob": source["mob"] if source else "",
            "via": via,
        }
        records_by_id[item_id] = record
        summary[via] += 1
        if args.limit and args.limit <= 25:
            print(f"  [{via:<10}] {item_id:>6} {name:<38} zam={zam_id:<7} -> {record['action']} | {record['zone']} | {record['mob']}")
        if index % 50 == 0:
            checkpoint = [records_by_id[k] for k in sorted(records_by_id)]
            args.out.parent.mkdir(parents=True, exist_ok=True)
            args.out.write_text(json.dumps({"source": "lucy+zam+eqtraders", "items": checkpoint}, indent=1), encoding="utf-8")

    ordered = [records_by_id[k] for k in sorted(records_by_id)]
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps({"source": "lucy+zam+eqtraders", "items": ordered}, indent=1), encoding="utf-8")
    print(f"\nWrote {len(ordered)} item records to {args.out} ({fetcher.downloads} pages downloaded)")
    print("By source:", dict(summary))

    if args.apply:
        con = sqlite3.connect(args.db)
        try:
            before = len(missing_source_items(con))
            stats = apply_item_sources(con, ordered, lucy_ids)
            con.commit()
            after = len(missing_source_items(con))
        finally:
            con.close()
        print(f"Applied: {dict(stats)}")
        print(f"Counting-recipe items with no source: {before} -> {after}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
