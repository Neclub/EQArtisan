"""Fill missing recipe expansions from eqtraders.com's expansion recipe pages.

The EQ Traders recipe index (article g28) links one recipe page per expansion and
tradeskill. Each recipe on those pages is matched to a database recipe whose
expansion is blank, strongest match first:
    1. the game recipe id ("EQ Recipe ID" on the page),
    2. tradeskill + the EQ Traders id of the item the recipe makes,
    3. tradeskill + recipe name + trivial.
Only blank expansions are filled. A recipe that matches pages from different
expansions at its strongest match level is left blank and reported.

Pages are cached in data/eqtraders_cache/ so later runs work offline. The page
rows are written to data/eqtraders_expansions.json, which
import_recipe_catalog.py applies with --expansions.

Usage:
    py -3 scripts/fetch_eqtraders_expansions.py [--refresh] [--apply] [--db data/eq_tradeskills.db]
        [--out data/eqtraders_expansions.json]
"""

from __future__ import annotations

import argparse
import html
import json
import re
import sqlite3
import sys
import urllib.parse
from collections import Counter, defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fetch_eqtraders import BASE_URL, CACHE_DIR, ROW_RE, Fetcher, parse_recipe  # noqa: E402
from seed_db import DEFAULT_DB, skill_id_for  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_OUT = ROOT / "data" / "eqtraders_expansions.json"
INDEX_URL = f"{BASE_URL}/articles/article_page.php?article=g28&menustr=080000000000"

# EQ Traders "sub" codes (lower case, page-type suffix removed) -> expansion names used in the database.
# Codes shared by more than one expansion (velluc, dye, ribbon, deity) are left out on purpose.
SUB_EXPANSIONS = {
    "fof": "Favors of Fortune",
    "sor": "Shattering of Ro",
    "tob": "The Outer Brood",
    "ls": "Laurion's Song",
    "nos": "Night of Shadows",
    "tol": "Terror of Luclin",
    "cov": "Claws of Veeshan",
    "tov": "Torment of Velious",
    "tbl": "The Burning Lands",
    "ros": "Ring of Scale",
    "eok": "Empires of Kunark",
    "tbm": "The Broken Mirror",
    "tds": "The Darkened Sea",
    "cof": "Call of the Forsaken",
    "rof": "Rain of Fear",
    "voa": "Veil of Alaris",
    "hot": "House of Thule",
    "uf": "Underfoot",
    "sod": "Seeds of Destruction",
    "sof": "Secrets of Faydwer",
    "tbs": "The Buried Sea",
    "tss": "Serpents Spine",
    "por": "Prophecy of Ro",
    "dodh": "Depths of Darkhollow",
    "dron": "Dragons of Norrath",
    "oow": "Omens of War",
    "god": "Gates of Discord",
    "ldon": "Lost Dungeons of Norrath",
    "loyek": "Legacy of Ykesha",
    "pop": "Planes of Power",
    "pchain": "Planes of Power",
    "pplate": "Planes of Power",
    "pqchain": "Planes of Power",
    "pqplate": "Planes of Power",
    "plthr": "Planes of Power",
    "pslk": "Planes of Power",
    "pqlthr": "Planes of Power",
    "pqslk": "Planes of Power",
    "lchain": "Shadows of Luclin",
    "lplate": "Shadows of Luclin",
    "llthr": "Shadows of Luclin",
    "lslk": "Shadows of Luclin",
    "sov": "Scars of Velious",
}
SUB_SUFFIXES = ("raidseals", "seals", "weapons", "weapon", "armor", "gear", "quest")

# EQ Traders skill names that differ from ours.
SITE_SKILLS = {"smithing": "Blacksmithing", "jewelcraft": "Jewelcrafting", "spell research": "Research"}

LINK_RE = re.compile(r'<a [^>]*href="([^"]*recipe_page\.php\?[^"]*)"', re.S | re.I)


def expansion_for_sub(sub: str) -> str | None:
    code = sub.strip().lower()
    for suffix in SUB_SUFFIXES:
        if code.endswith(suffix) and code[: -len(suffix)] in SUB_EXPANSIONS:
            code = code[: -len(suffix)]
            break
    return SUB_EXPANSIONS.get(code)


def skill_for_site(site_skill: str) -> str | None:
    name = SITE_SKILLS.get(site_skill.strip().lower(), site_skill.strip())
    return name if skill_id_for(name) is not None else None


def read_index_pages(fetcher: Fetcher) -> list[dict]:
    """Expansion recipe pages linked from the index: url, expansion and tradeskill."""
    body = fetcher.get(INDEX_URL, "index_g28.html")
    start = body.find("Expansion Specific")
    pages, seen = [], set()
    for match in LINK_RE.finditer(body[start:] if start >= 0 else body):
        href = re.sub(r"\s+", "", html.unescape(match.group(1)))
        params = urllib.parse.parse_qs(urllib.parse.urlsplit(href).query)
        article = params.get("article", [""])[0]
        site_skill = params.get("rsa", [""])[0]
        # A few links repeat "sub" (sub=item&sub=TDS); the last one is the expansion code.
        expansion = expansion_for_sub(params.get("sub", [""])[-1])
        skill = skill_for_site(site_skill)
        if not article or expansion is None or skill is None:
            continue
        key = (article, site_skill.lower(), params.get("sub", [""])[-1].lower(), params.get("ins", [""])[0])
        if key in seen:
            continue
        seen.add(key)
        url = href if href.startswith("http") else BASE_URL + href
        slug = re.sub(r"[^a-z0-9]+", "_", "_".join(key).lower()).strip("_")
        pages.append({"url": url, "cache": f"expansion_{slug}.html", "expansion": expansion, "tradeskill": skill})
    return pages


def read_page_rows(fetcher: Fetcher, page: dict) -> list[dict]:
    body = fetcher.get(page["url"], page["cache"])
    rows = []
    for output_cell, recipe_cell, trivial_cell in ROW_RE.findall(body):
        recipe = parse_recipe(output_cell, recipe_cell, trivial_cell)
        if recipe is None:
            continue
        rows.append(
            {
                "recipe_id": recipe["recipe_id"],
                "tradeskill": page["tradeskill"],
                "name": recipe["name"],
                "output_eqtc_id": recipe["output_eqtc_id"],
                "trivial": recipe["trivial"],
                "expansion": page["expansion"],
            }
        )
    return rows


def apply_expansions(con: sqlite3.Connection, rows: list[dict]) -> dict[str, object]:
    """Fill blank recipe expansions from page rows. Returns counts and the conflicting recipe ids."""
    by_id: dict[int, set[str]] = defaultdict(set)
    by_eqtc: dict[tuple[int, int], set[str]] = defaultdict(set)
    by_name: dict[tuple[int, str, int | None], set[str]] = defaultdict(set)
    for row in rows:
        skill_id = skill_id_for(row["tradeskill"])
        if row["recipe_id"]:
            by_id[row["recipe_id"]].add(row["expansion"])
        if row["output_eqtc_id"]:
            by_eqtc[(skill_id, row["output_eqtc_id"])].add(row["expansion"])
        by_name[(skill_id, row["name"].strip().lower(), row["trivial"])].add(row["expansion"])

    stats: Counter = Counter()
    conflicts: list[int] = []
    updates: list[tuple[str, int]] = []
    for recipe_id, skill_id, name, trivial, eqtc in con.execute(
        "SELECT recipe_id, tradeskill_id, name, trivial, eqtc_item_id FROM recipes WHERE COALESCE(expansion, '') = ''"
    ):
        for level, found in (
            ("id", by_id.get(recipe_id)),
            ("item", by_eqtc.get((skill_id, eqtc)) if eqtc else None),
            ("name", by_name.get((skill_id, (name or "").strip().lower(), trivial))),
        ):
            if not found:
                continue
            if len(found) == 1:
                updates.append((next(iter(found)), recipe_id))
                stats[f"filled_by_{level}"] += 1
            else:
                conflicts.append(recipe_id)
                stats["conflicts"] += 1
            break
    con.executemany("UPDATE recipes SET expansion = ? WHERE recipe_id = ? AND COALESCE(expansion, '') = ''", updates)
    return {"stats": stats, "conflicts": conflicts}


def blank_counting(con: sqlite3.Connection) -> int:
    return con.execute(
        "SELECT COUNT(*) FROM recipes WHERE counts_toward_350 = 1 AND COALESCE(expansion, '') = ''"
    ).fetchone()[0]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--refresh", action="store_true", help="Download pages again instead of using the cache")
    parser.add_argument("--apply", action="store_true", help="Also fill blank expansions in --db")
    parser.add_argument("--db", type=Path, default=DEFAULT_DB, help="Database to update with --apply")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT, help="JSON file to write")
    args = parser.parse_args()

    fetcher = Fetcher(args.refresh)
    print("Reading the EQ Traders recipe index...")
    pages = read_index_pages(fetcher)
    print(f"  {len(pages)} expansion recipe pages (pages already in {CACHE_DIR.name}/ are not downloaded again)")

    rows: list[dict] = []
    per_page: Counter = Counter()
    for number, page in enumerate(pages, start=1):
        if number % 25 == 0:
            print(f"  page {number}/{len(pages)}")
        page_rows = read_page_rows(fetcher, page)
        per_page[(page["expansion"], page["tradeskill"])] += len(page_rows)
        rows.extend(page_rows)

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps({"source": "eqtraders.com", "rows": rows}, indent=1), encoding="utf-8")
    print(f"Wrote {len(rows)} recipe rows to {args.out} ({fetcher.downloads} pages downloaded)")

    if args.apply:
        if not args.db.is_file():
            print(f"Database not found: {args.db}")
            return 1
        con = sqlite3.connect(args.db)
        try:
            before = blank_counting(con)
            result = apply_expansions(con, rows)
            con.commit()
            after = blank_counting(con)
        finally:
            con.close()
        stats = result["stats"]
        print(f"\nFilled: {stats['filled_by_id']} by recipe id, {stats['filled_by_item']} by made item, "
              f"{stats['filled_by_name']} by name and trivial; {stats['conflicts']} left blank (pages disagree)")
        print(f"Counting recipes with no expansion: {before} -> {after}")
        if result["conflicts"]:
            print("  Conflicting recipe ids: " + ", ".join(map(str, result["conflicts"][:20])))
    return 0


if __name__ == "__main__":
    sys.exit(main())
