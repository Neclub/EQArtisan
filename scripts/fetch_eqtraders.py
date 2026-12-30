"""Download expansion recipes from eqtraders.com.

Shattering of Ro and Favors of Fortune are imported as new recipes. Night of
Shadows, Laurion's Song and The Outer Brood are "fill only": they supply
components for recipes the other sources list without any, and only add a
recipe when eqtraders gives it a game recipe ID the other sources lack.

Pages are cached in data/eqtraders_cache/ so later runs work offline. The
result is a JSON file that import_recipe_catalog.py merges with --eqtraders.

EQ Traders uses its own item ids. Components are matched by name against the
current database first; anything else is looked up on its EQ Traders item
page, which lists the in-game "EQ item ID". When that page has no id, the
item is searched for by exact name on items.eqresource.com.

Usage:
    py -3 scripts/fetch_eqtraders.py [--refresh] [--db data/eq_tradeskills.db]
        [--out data/eqtraders_recipes.json]
"""

from __future__ import annotations

import argparse
import html
import json
import re
import sqlite3
import sys
import time
import urllib.parse
import urllib.request
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from seed_db import DEFAULT_DB, skill_id_for  # noqa: E402

BASE_URL = "https://www.eqtraders.com"
ROOT = Path(__file__).resolve().parent.parent
CACHE_DIR = ROOT / "data" / "eqtraders_cache"
DEFAULT_OUT = ROOT / "data" / "eqtraders_recipes.json"
REQUEST_DELAY_S = 1.0
RETRIES = 4

EXPANSIONS = {
    "NOS": "Night of Shadows",
    "LS": "Laurion's Song",
    "TOB": "The Outer Brood",
    "SOR": "Shattering of Ro",
    "FOF": "Favors of Fortune",
}
FILL_ONLY = {"NOS", "LS", "TOB"}

# (expansion code, eqtraders article, eqtraders skill name, our tradeskill name[, eqtraders sub])
PAGES = [
    ("NOS", 1398, "Alchemy", "Alchemy"),
    ("NOS", 1480, "Baking", "Baking"),
    ("NOS", 1482, "Brewing", "Brewing"),
    ("NOS", 1483, "Fishing", "Fishing"),
    ("NOS", 1485, "Fletching", "Fletching"),
    ("NOS", 1474, "Jewelcraft", "Jewelcrafting"),
    ("NOS", 1616, "Jewelcraft", "Jewelcrafting", "NoSQuest"),
    ("NOS", 1489, "Pottery", "Pottery"),
    ("NOS", 1496, "Smithing", "Blacksmithing"),
    ("NOS", 1492, "Spell Research", "Research"),
    ("NOS", 1499, "Tailoring", "Tailoring"),
    ("NOS", 1501, "Tinkering", "Tinkering"),
    ("LS", 1698, "Alchemy", "Alchemy"),
    ("LS", 1712, "Baking", "Baking"),
    ("LS", 1713, "Brewing", "Brewing"),
    ("LS", 1716, "Fishing", "Fishing"),
    ("LS", 1718, "Fletching", "Fletching"),
    ("LS", 1722, "Jewelcraft", "Jewelcrafting"),
    ("LS", 1723, "Jewelcraft", "Jewelcrafting", "LSQuest"),
    ("LS", 1739, "Make Poison", "Poisonmaking"),
    ("LS", 1724, "Pottery", "Pottery"),
    ("LS", 1725, "Smithing", "Blacksmithing"),
    ("LS", 1731, "Spell Research", "Research"),
    ("LS", 1732, "Tailoring", "Tailoring"),
    ("LS", 1735, "Tinkering", "Tinkering"),
    ("TOB", 1814, "Alchemy", "Alchemy"),
    ("TOB", 1761, "Baking", "Baking"),
    ("TOB", 1768, "Brewing", "Brewing"),
    ("TOB", 1772, "Fishing", "Fishing"),
    ("TOB", 1774, "Fletching", "Fletching"),
    ("TOB", 1779, "Jewelcraft", "Jewelcrafting"),
    ("TOB", 1819, "Jewelcraft", "Jewelcrafting", "ToBQuest"),
    ("TOB", 1808, "make Poison", "Poisonmaking"),
    ("TOB", 1783, "Pottery", "Pottery"),
    ("TOB", 1786, "Smithing", "Blacksmithing"),
    ("TOB", 1789, "Spell Research", "Research"),
    ("TOB", 1793, "Tailoring", "Tailoring"),
    ("TOB", 1795, "Tinkering", "Tinkering"),
    ("SOR", 1858, "Alchemy", "Alchemy"),
    ("SOR", 1866, "Baking", "Baking"),
    ("SOR", 1870, "Brewing", "Brewing"),
    ("SOR", 1874, "Fishing", "Fishing"),
    ("SOR", 1878, "Fletching", "Fletching"),
    ("SOR", 1886, "Jewelcraft", "Jewelcrafting"),
    ("SOR", 1890, "make Poison", "Poisonmaking"),
    ("SOR", 1894, "Pottery", "Pottery"),
    ("SOR", 1898, "Smithing", "Blacksmithing"),
    ("SOR", 1902, "Spell Research", "Research"),
    ("SOR", 1906, "Tailoring", "Tailoring"),
    ("SOR", 1910, "Tinkering", "Tinkering"),
    ("FOF", 1924, "Alchemy", "Alchemy"),
    ("FOF", 1927, "Baking", "Baking"),
    ("FOF", 1928, "Brewing", "Brewing"),
    ("FOF", 1930, "Fishing", "Fishing"),
    ("FOF", 1933, "Fletching", "Fletching"),
    ("FOF", 1939, "Jewelcraft", "Jewelcrafting"),
    ("FOF", 1943, "make Poison", "Poisonmaking"),
    ("FOF", 1947, "Pottery", "Pottery"),
    ("FOF", 1949, "Smithing", "Blacksmithing"),
    ("FOF", 1951, "Spell Research", "Research"),
    ("FOF", 1952, "Tailoring", "Tailoring"),
    ("FOF", 1955, "Tinkering", "Tinkering"),
]

# Recipes missing from the expansion pages, read from eqtraders' reverse search
# (every recipe that uses the given eqtraders item).
# (expansion code, eqtraders item id, our tradeskill name)
REVERSE_SEARCHES = [
    ("FOF", 79011, "Jewelcrafting"),  # Acolyte's Focus of Unspoken Odds
    ("FOF", 79014, "Jewelcrafting"),  # Devotee's Focus of Unspoken Odds
]
# Reverse-search rows without an EQ Recipe ID get this plus the eqtraders recipe number.
# The game id is unknown, so AP mode still matches these learned recipes by name.
# Recipes with a real game ID are matched from the /outputfile recipes dump by ID.
EQTC_RECIPE_ID_BASE = 800_000_000

# Favors of Fortune Type 18/19 "Unspoken Odds" augments not yet submitted to EQTraders / EQResource.
# All 30 Unspoken Odds augments occupy the contiguous block 173971..174000 (bounded by 173970 and 174001
# on EQResource, matching the exact 30-slot Harbinger + 4200 template order; 9 of the 30 are already live
# on EQTraders/EQResource and pin both ends and the interior of the block).
KNOWN_EQTC_ITEM_IDS = {
    79029: 173982,  # Acolyte's Defending Ice of Unspoken Odds
    79032: 173979,  # Acolyte's Defense of Unspoken Odds
    79035: 173984,  # Acolyte's Dorsal Defense of Unspoken Odds
    79041: 173986,  # Acolyte's Protecting Ice of Unspoken Odds
    79044: 173987,  # Acolyte's Soothing of Unspoken Odds
    79050: 173983,  # Acolyte's Ventral Defense of Unspoken Odds
    79056: 173988,  # Acolyte's Warding Ice of Unspoken Odds
    79059: 173975,  # Devotee's Assault of Unspoken Odds
    79062: 173992,  # Devotee's Assaulting Ice of Unspoken Odds
    79065: 173991,  # Devotee's Attacker of Unspoken Odds
    79068: 173996,  # Devotee's Casting Ice of Unspoken Odds
    79071: 173993,  # Devotee's Defending Ice of Unspoken Odds
    79074: 173990,  # Devotee's Defense of Unspoken Odds
    79080: 173995,  # Devotee's Dorsal Defense of Unspoken Odds
    79083: 173978,  # Devotee's Fortification of Unspoken Odds
    79086: 173997,  # Devotee's Protecting Ice of Unspoken Odds
    79089: 173998,  # Devotee's Soothing of Unspoken Odds
    79095: 173976,  # Devotee's Stealth of Unspoken Odds
    79098: 173977,  # Devotee's Strategy of Unspoken Odds
    79101: 173994,  # Devotee's Ventral Defense of Unspoken Odds
    79104: 173999,  # Devotee's Warding Ice of Unspoken Odds
}

ROW_RE = re.compile(
    r'<td[^>]*class="intable2"[^>]*>(.*?)</td>\s*'
    r'<td[^>]*class="intable"[^>]*>(.*?)</td>\s*'
    r'<td[^>]*class="intable"[^>]*>(.*?)</td>',
    re.S,
)
REVERSE_ROW_RE = re.compile(
    r'<td[^>]*class="intable2"[^>]*>(.*?)</td>\s*'
    r'<td[^>]*class="intable2"[^>]*>(.*?)</td>\s*'
    r'<td[^>]*class="intable"[^>]*>(.*?)</td>\s*'
    r'<td[^>]*class="intable"[^>]*>\s*(\d+)\s*</td>',
    re.S,
)
LINK_RE = re.compile(r'<a [^>]*href="[^"]*show_item\.php\?item=(\d+)[^"]*"[^>]*>(.*?)</a>\s*(?:\((\d+)\))?', re.S)
TAG_RE = re.compile(r"<[^>]+>")
BREAK_RE = re.compile(r"<br\s*/?>", re.I)
EQ_ITEM_ID_RE = re.compile(r"EQ item ID:\s*(\d+)", re.I)
EQRESOURCE_SEARCH_URL = "https://items.eqresource.com/dosearch.php"
EQRESOURCE_LINK_RE = re.compile(r"items\.php\?id=(\d+)[^>]*>([^<]+)<")
EQRESOURCE_TITLE_RE = re.compile(r"<title>(.*?) - EQ Resource", re.S)
# Newer pages say "EQ Recipe ID: N"; older ones put "EQRecipeID: N" or "EQRecipes: N" in the notes.
EQ_RECIPE_ID_RE = re.compile(r"EQ\s*Recipe(?:\s*ID|s)\s*:\s*(\d+)", re.I)


def text_of(fragment: str) -> str:
    return html.unescape(TAG_RE.sub("", fragment)).replace("\xa0", " ").strip()


def page_url(article: int, skill: str, code: str) -> str:
    skill_param = urllib.request.quote(skill)
    return f"{BASE_URL}/recipes/recipe_page.php?article={article}&rsa={skill_param}&sb=item&sub={code}"


class Fetcher:
    def __init__(self, refresh: bool) -> None:
        self.refresh = refresh
        self.last_request = 0.0
        self.downloads = 0
        CACHE_DIR.mkdir(parents=True, exist_ok=True)

    def get(self, url: str, cache_name: str) -> str:
        path = CACHE_DIR / cache_name
        if path.is_file() and not self.refresh:
            return path.read_text(encoding="utf-8")
        request = urllib.request.Request(url, headers={"User-Agent": "EQ Artisan recipe importer"})
        for attempt in range(1, RETRIES + 1):
            wait = REQUEST_DELAY_S * attempt - (time.monotonic() - self.last_request)
            if wait > 0:
                time.sleep(wait)
            try:
                with urllib.request.urlopen(request, timeout=30) as response:
                    body = response.read().decode("utf-8", errors="replace")
                break
            except OSError as error:
                self.last_request = time.monotonic()
                if attempt == RETRIES:
                    raise
                print(f"  retrying {url} ({error})")
        self.last_request = time.monotonic()
        self.downloads += 1
        path.write_text(body, encoding="utf-8")
        return body


def parse_links(fragment: str) -> list[dict]:
    return [
        {"eqtc_id": int(m.group(1)), "name": text_of(m.group(2)), "count": int(m.group(3) or 1)}
        for m in LINK_RE.finditer(fragment)
    ]


def parse_returned_names(fragment: str) -> set[str]:
    """'Also Returns' lists links or plain text, each followed by '(n)'."""
    links = parse_links(fragment)
    if links:
        return {link["name"].lower() for link in links}
    names = set()
    for part in text_of(fragment).split(","):
        name = re.sub(r"\(\d+\)\s*$", "", part).strip()
        if name:
            names.add(name.lower())
    return names


def parse_recipe(output_cell: str, recipe_cell: str, trivial_cell: str) -> dict | None:
    sections: dict[str, str] = {}
    for part in BREAK_RE.split(recipe_cell):
        plain = text_of(part)
        for key in (
            "Components",
            "In",
            "Yield",
            "Also Returns",
            "On Failure Returns",
            "Notes",
            "Learned as",
            "EQ Recipe ID",
        ):
            if plain.startswith(key + ":"):
                sections[key] = part.split(":", 1)[1] if key != "Yield" else plain.split(":", 1)[1]
                break
    if "Components" not in sections:
        return None

    output_links = parse_links(output_cell)
    if output_links:
        output_name, output_eqtc = output_links[0]["name"], output_links[0]["eqtc_id"]
    else:
        output_name, output_eqtc = text_of(output_cell).split("\n", 1)[0].strip(), 0

    also_returns_links = parse_links(sections.get("Also Returns", ""))
    returned = parse_returned_names(sections.get("Also Returns", ""))
    components = parse_links(sections["Components"])
    component_names = {component["name"].lower() for component in components}
    for component in components:
        component["returned"] = component["name"].lower() in returned
    byproducts = [link for link in also_returns_links if link["name"].lower() not in component_names]

    containers = [link["name"] for link in parse_links(sections.get("In", ""))]
    trivial_match = re.search(r"\d+", text_of(trivial_cell))
    recipe_id_match = EQ_RECIPE_ID_RE.search(text_of(recipe_cell))
    yield_match = re.search(r"\d+", sections.get("Yield", ""))
    learned_as = text_of(sections.get("Learned as", ""))
    notes = text_of(sections.get("Notes", ""))
    is_quest_item = "QUEST ITEM" in text_of(output_cell) and notes.lower().startswith("quest:")
    return {
        "recipe_id": int(recipe_id_match.group(1)) if recipe_id_match else None,
        "name": learned_as or output_name,
        "learned_as": learned_as,
        "output_name": output_name,
        "output_eqtc_id": output_eqtc,
        "trivial": int(trivial_match.group()) if trivial_match else None,
        "container": containers[0] if containers else "",
        "yield": int(yield_match.group()) if yield_match else 1,
        "components": components,
        "byproducts": byproducts,
        "notes": notes,
        "is_quest_combine": is_quest_item,
        "counts_toward_350": True,
    }


def read_reverse_search(fetcher: "Fetcher", eqtc_item: int) -> list[dict]:
    url = f"{BASE_URL}/search/reverse_recipe_search.php?item={eqtc_item}&menustr=035000000000"
    body = fetcher.get(url, f"reverse_{eqtc_item}.html")
    rows = []
    for output_cell, recipe_cell, trivial_cell, eqtc_recipe in REVERSE_ROW_RE.findall(body):
        recipe = parse_recipe(output_cell, recipe_cell, trivial_cell)
        if recipe is None:
            continue
        if recipe["recipe_id"] is None:
            recipe["recipe_id"] = EQTC_RECIPE_ID_BASE + int(eqtc_recipe)
        rows.append(recipe)
    return rows


def make_byproduct_helpers(recipe: dict) -> list[dict]:
    """Build non-counting sub-combine rows for secondary 'Also Returns' outputs."""
    variant_match = re.search(r"\([^()]+\)\s*$", recipe["name"])
    suffix = f" {variant_match.group(0)}" if variant_match else ""
    helpers: list[dict] = []
    for index, byproduct in enumerate(recipe.get("byproducts", ()), start=1):
        helpers.append(
            {
                "recipe_id": 900_000_000 + recipe["recipe_id"] * 10 + index,
                "name": f"{byproduct['name']}{suffix}",
                "learned_as": "",
                "output_name": byproduct["name"],
                "output_eqtc_id": byproduct["eqtc_id"],
                "trivial": recipe["trivial"],
                "container": recipe["container"],
                "yield": byproduct["count"],
                "components": [dict(c) for c in recipe["components"]],
                "byproducts": [],
                "tradeskill": recipe["tradeskill"],
                "expansion": recipe["expansion"],
                "fill_only": False,
                "counts_toward_350": False,
            }
        )
    return helpers


def find_on_eqresource(fetcher: "Fetcher", name: str) -> int | None:
    """Look an item up by exact name on EQResource, for items eqtraders has no game id for."""
    # EQResource's search form fails when the query string contains an apostrophe, so search the
    # longest apostrophe-free segment when needed and still verify the full exact item name below.
    search_term = max(name.replace("`", "'").split("'"), key=len).strip() if "'" in name or "`" in name else name
    query = urllib.parse.urlencode({"name": search_term, "searched": "true"})
    slug = re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_")
    page = fetcher.get(f"{EQRESOURCE_SEARCH_URL}?{query}", f"eqresource_{slug}.html")
    title = EQRESOURCE_TITLE_RE.search(page)
    links = EQRESOURCE_LINK_RE.findall(page)
    if title and html.unescape(title.group(1)).strip().lower() == name.lower() and links:
        # A single match shows the item page itself; its last link is the item's own address.
        return int(links[-1][0])
    for item_id, link_name in links:
        if html.unescape(link_name).strip().lower() == name.lower():
            return int(item_id)
    return None


def load_db_item_ids(db_path: Path) -> dict[str, int]:
    if not db_path.is_file():
        print(f"  {db_path} not found; every item will be looked up on eqtraders.com")
        return {}
    con = sqlite3.connect(db_path.resolve().as_uri() + "?mode=ro", uri=True)
    try:
        ids: dict[str, int] = {}
        for item_id, name in con.execute("SELECT item_id, name FROM items ORDER BY item_id"):
            ids.setdefault(name.lower(), item_id)
        return ids
    finally:
        con.close()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--refresh", action="store_true", help="Download pages again instead of using the cache")
    parser.add_argument("--db", type=Path, default=DEFAULT_DB, help="Database used to match item names to ids")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT, help="JSON file to write")
    args = parser.parse_args()

    fetcher = Fetcher(args.refresh)
    recipes: list[dict] = []
    helper_count = 0
    quest_skipped = 0
    missing_ids: list[str] = []
    seen_ids: set[int] = set()
    seen_unnumbered: set[tuple[str, str]] = set()
    counts: Counter = Counter()

    print("Reading recipe pages...")
    for code, article, site_skill, skill, *sub in PAGES:
        if skill_id_for(skill) is None:
            print(f"  unknown tradeskill {skill}")
            return 1
        fill_only = code in FILL_ONLY
        url = page_url(article, site_skill, sub[0] if sub else code)
        body = fetcher.get(url, f"recipes_{code}_{article}.html")
        page_rows = [
            parsed
            for output_cell, recipe_cell, trivial_cell in ROW_RE.findall(body)
            if (parsed := parse_recipe(output_cell, recipe_cell, trivial_cell)) is not None
        ]
        known_learned_names = {
            row["name"].lower() for row in page_rows if row["recipe_id"] is not None
        }
        for recipe in page_rows:
            recipe["tradeskill"] = skill
            recipe["expansion"] = EXPANSIONS[code]
            recipe["fill_only"] = fill_only
            if recipe["recipe_id"] is None:
                if recipe["learned_as"] and recipe["learned_as"].lower() in known_learned_names:
                    continue
                if recipe["is_quest_combine"]:
                    quest_skipped += 1
                    continue
                if not fill_only:
                    missing_ids.append(f"{EXPANSIONS[code]} {skill}: {recipe['name']}")
                    continue
                # Fill-only rows without an id can still be matched by name during the import.
                key = (skill, recipe["name"].lower())
                if key not in seen_unnumbered:
                    seen_unnumbered.add(key)
                    recipes.append(recipe)
                    counts[(EXPANSIONS[code], skill)] += 1
                continue
            if recipe["recipe_id"] in seen_ids:
                continue
            seen_ids.add(recipe["recipe_id"])
            recipes.append(recipe)
            counts[(EXPANSIONS[code], skill)] += 1
            for helper in make_byproduct_helpers(recipe):
                if helper["recipe_id"] not in seen_ids:
                    seen_ids.add(helper["recipe_id"])
                    recipes.append(helper)
                    helper_count += 1

    print("Reading reverse searches...")
    known_names = {(recipe["tradeskill"], recipe["name"].lower()) for recipe in recipes}
    for code, eqtc_item, skill in REVERSE_SEARCHES:
        for recipe in read_reverse_search(fetcher, eqtc_item):
            key = (skill, recipe["name"].lower())
            if key in known_names or recipe["recipe_id"] in seen_ids:
                continue
            known_names.add(key)
            seen_ids.add(recipe["recipe_id"])
            recipe["tradeskill"] = skill
            recipe["expansion"] = EXPANSIONS[code]
            recipe["fill_only"] = code in FILL_ONLY
            recipes.append(recipe)
            counts[(EXPANSIONS[code], skill)] += 1

    print("Resolving item ids...")
    db_ids = load_db_item_ids(args.db)
    eqtc_names: dict[int, str] = {}
    for recipe in recipes:
        if recipe["output_eqtc_id"]:
            eqtc_names[recipe["output_eqtc_id"]] = recipe["output_name"]
        for component in recipe["components"]:
            eqtc_names[component["eqtc_id"]] = component["name"]

    game_ids: dict[int, int] = {}
    unresolved: list[str] = []
    from_eqresource: list[str] = []
    for eqtc_id, name in sorted(eqtc_names.items()):
        if name.lower() in db_ids:
            game_ids[eqtc_id] = db_ids[name.lower()]
            continue
        body = fetcher.get(f"{BASE_URL}/items/show_item.php?item={eqtc_id}", f"item_{eqtc_id}.html")
        match = EQ_ITEM_ID_RE.search(body)
        if match and int(match.group(1)) > 0:
            game_ids[eqtc_id] = int(match.group(1))
        elif (eqresource_id := find_on_eqresource(fetcher, name)) is not None:
            game_ids[eqtc_id] = eqresource_id
            from_eqresource.append(f"{name} -> {eqresource_id}")
        elif eqtc_id in KNOWN_EQTC_ITEM_IDS:
            game_ids[eqtc_id] = KNOWN_EQTC_ITEM_IDS[eqtc_id]
        else:
            unresolved.append(f"{name} (eqtraders item {eqtc_id})")

    for recipe in recipes:
        recipe["output_item_id"] = game_ids.get(recipe["output_eqtc_id"], 0)
        for component in recipe["components"]:
            component["item_id"] = game_ids.get(component["eqtc_id"], 0)

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(
        json.dumps({"source": "eqtraders.com", "expansions": list(EXPANSIONS.values()), "recipes": recipes}, indent=1),
        encoding="utf-8",
    )

    print("\nRecipes per expansion and tradeskill:")
    for (expansion, skill), count in sorted(counts.items()):
        print(f"  {expansion:<18} {skill:<14} {count:>4}")
    real_count = len(recipes) - helper_count
    print(
        f"  total {real_count} recipes (+{helper_count} byproduct helpers, "
        f"{quest_skipped} quest-only combines skipped), "
        f"{len(game_ids)} items resolved, {fetcher.downloads} pages downloaded"
    )
    if missing_ids:
        print(f"\nSkipped {len(missing_ids)} recipes without an EQ Recipe ID:")
        for line in missing_ids:
            print(f"  {line}")
    if from_eqresource:
        print(f"\n{len(from_eqresource)} item ids found by name on EQResource:")
        for line in from_eqresource:
            print(f"  {line}")
    if unresolved:
        print(f"\n{len(unresolved)} items without an EQ item id (their components are left out):")
        for line in unresolved:
            print(f"  {line}")
    print(f"\nWrote {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
