"""Compare the database with EQ Traders' saved "Recipes - <Skill> - Complete List" pages.

The pages are saved by hand from eqtraders.com (printer view of each skill's "All" list) into
one folder. verify_recipes.py calls report() when that folder exists. Differences are warnings:
EQ Traders has its own typos, so check a recipe before adding a fix to eqtc_fixes.py.
"""

from __future__ import annotations

import html
import re
import sqlite3
from collections import Counter
from pathlib import Path

from fetch_eqtraders import EQ_RECIPE_ID_RE, EQTC_RECIPE_ID_BASE

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_DIR = ROOT / "Project Design INFO" / "EQtraders" / "Full Recipe list"

# Word in the saved file name -> our tradeskill name.
SKILL_WORDS = {
    "alchemy": "Alchemy", "baking": "Baking", "brewing": "Brewing", "fishing": "Fishing",
    "fletching": "Fletching", "jewelcraft": "Jewelcrafting", "poison": "Poisonmaking", "pottery": "Pottery",
    "research": "Research", "smithing": "Blacksmithing", "tailoring": "Tailoring", "tinkering": "Tinkering",
}

ROW_RE = re.compile(r"<tr>\s*<td[^>]*>(.*?)</td>\s*<td[^>]*>(.*?)</td>\s*<td[^>]*>(.*?)</td>\s*</tr>", re.S | re.I)
LINK_RE = re.compile(r'<a [^>]*show_item\.php\?item=\d+[^>]*>(.*?)</a>\s*(?:\((\d+)\))?', re.S | re.I)
YIELD_RE = re.compile(r"Yield:\s*(?:</b>)?\s*(\d+)", re.I)
LEARNED_AS_RE = re.compile(r"Learned as:\s*([^<]+)", re.I)
TAG_RE = re.compile(r"<[^>]+>")


def norm(name: str) -> str:
    return re.sub(r"\s+", " ", (name or "").replace("`", "'").replace('"', "")).strip().lower()


def base_name(name: str) -> str:
    """Item name without a trailing "(...)": EQ Traders labels look-alike items, e.g. "Aviak Eggs (Foraged)"."""
    return re.sub(r"\s*\([^()]*\)$", "", norm(name))


def text_of(fragment: str) -> str:
    return html.unescape(TAG_RE.sub("", fragment)).replace("\xa0", " ").strip()


def load_rows(folder: Path) -> list[dict]:
    """Every recipe row in the saved pages: skill, names, game id, yield and components."""
    rows: list[dict] = []
    for path in sorted(folder.glob("*.htm*")):
        skill = next((s for word, s in SKILL_WORDS.items() if word in path.name.lower()), None)
        if skill is None:
            continue
        for item_cell, recipe_cell, _ in ROW_RE.findall(path.read_text(encoding="utf-8", errors="replace")):
            if "Components:" not in recipe_cell:
                continue
            parts = recipe_cell.split("Components:", 1)[1]
            parts = re.split(r",?\s*In:", parts, maxsplit=1)[0]
            components = Counter()
            for name, count in LINK_RE.findall(parts):
                components[base_name(text_of(name))] += int(count or 1)
            plain = text_of(recipe_cell)
            recipe_id = EQ_RECIPE_ID_RE.search(plain)
            produced = YIELD_RE.search(recipe_cell)
            learned_as = LEARNED_AS_RE.search(recipe_cell)
            rows.append({
                "skill": skill,
                "item": norm(text_of(item_cell)),
                "learned_as": norm(learned_as.group(1)) if learned_as else "",
                "recipe_id": int(recipe_id.group(1)) if recipe_id else None,
                "yield": int(produced.group(1)) if produced else 1,
                "components": components,
            })
    return rows


def report(con: sqlite3.Connection, folder: Path, show: int) -> None:
    """Print differences between the database and the saved EQ Traders pages."""
    rows = load_rows(folder)
    skills = sorted({r["skill"] for r in rows})
    print(f"\nEQ Traders full recipe lists ({len(rows)} rows, {len(skills)} skills: {', '.join(skills)}):")
    names = {item_id: name for item_id, name in con.execute("SELECT item_id, name FROM items")}
    recipes = {
        rid: (skill, name, qty, bool(counts))
        for rid, skill, name, qty, counts in con.execute(
            "SELECT r.recipe_id, t.name, r.name, r.output_quantity, r.counts_toward_350 FROM recipes r "
            "JOIN tradeskills t ON t.id = r.tradeskill_id"
        )
    }
    parts: dict[int, Counter] = {}
    for rid, item_id, quantity in con.execute("SELECT recipe_id, item_id, quantity_required FROM recipe_components"):
        parts.setdefault(rid, Counter())[base_name(names.get(item_id, ""))] += quantity

    by_id = {r["recipe_id"]: r for r in rows if r["recipe_id"] is not None}
    wrong_yield, wrong_parts, missing, real_id = [], [], [], []
    for rid, row in sorted(by_id.items()):
        if rid not in recipes:
            missing.append(f"#{rid} {row['skill']}: {row['learned_as'] or row['item']}")
            continue
        _, name, quantity, counts = recipes[rid]
        if not counts or norm(name) not in (row["item"], row["learned_as"]):
            continue  # EQ Traders sometimes reuses an id for another recipe
        if quantity != row["yield"]:
            wrong_yield.append(f"#{rid} {name}: ours {quantity}, EQ Traders {row['yield']}")
        if row["components"] and parts.get(rid, Counter()) != row["components"]:
            ours = dict(parts.get(rid, Counter()))
            wrong_parts.append(f"#{rid} {name}: ours {ours}, EQ Traders {dict(row['components'])}")
    for rid, (skill, name, _, _) in sorted(recipes.items()):
        if rid < EQTC_RECIPE_ID_BASE:
            continue
        match = next((r for r in by_id.values()
                      if r["skill"] == skill and norm(name) in (r["item"], r["learned_as"])
                      and r["recipe_id"] not in recipes), None)
        if match:
            real_id.append(f"#{rid} {name}: EQ Traders lists game recipe id {match['recipe_id']}")

    for level, description, lines in (
        ("WARN", "Counting recipe yield differs from EQ Traders", wrong_yield),
        ("WARN", "Counting recipe components differ from EQ Traders", wrong_parts),
        ("WARN", "Recipe uses a made-up id but EQ Traders lists a game recipe id", real_id),
        ("INFO", "EQ Traders recipe id not in the database", missing),
    ):
        print(f"[{'OK  ' if not lines else level}] {len(lines):>6}  {description}")
        for line in lines[:show]:
            print(f"               {line}")
