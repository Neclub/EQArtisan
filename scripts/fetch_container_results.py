"""Map crafted containers to the finished items they become.

Night of Shadows through Favors of Fortune weapon, gem-augment, jewelry, and
range-idol containers are empty until a group or raid drop is combined in them.
The empowering combine is No Skill, so it is not a recipe in the database. This
script records the finished item for each container, with EQResource item IDs
and stats, so Search and the Crafting Guide can show the end result.

Armor, belts, cloaks, masks, and shoulders are left out: this pass keeps the
slots that become one Group and/or Raid item per container.

Pages are cached in data/eqtraders_cache/ so later runs work offline. The result
is written to data/container_results.json, which import_recipe_catalog.py applies
with --container-results (or use --apply here to update an existing database).

Usage:
    py -3 scripts/fetch_container_results.py [--refresh] [--apply] [--db data/eq_tradeskills.db]
        [--out data/container_results.json]
"""

from __future__ import annotations

import argparse
import html
import json
import re
import sqlite3
import sys
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fetch_container_drops import (  # noqa: E402
    PAGES,
    load_item_ids,
    resolve_item_id,
    tier_of,
)
from fetch_eqtraders import (  # noqa: E402
    BASE_URL,
    BREAK_RE,
    EQ_ITEM_ID_RE,
    EQRESOURCE_TITLE_RE,
    ROW_RE,
    TAG_RE,
    Fetcher,
    find_on_eqresource,
    parse_links,
    text_of,
)
from seed_db import DEFAULT_DB, apply_schema  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_OUT = ROOT / "data" / "container_results.json"
EQRESOURCE_ITEM_URL = "https://items.eqresource.com/items.php?id={item_id}"
ADV_LOOT_RE = re.compile(r"Advanced Loot:\s*(\d+)\^")
H1_RE = re.compile(r"<h1>(.*?)</h1>", re.S)
TIER_LABEL_RE = re.compile(r"\b((?:Group|Raid)\s*-\s*Tier\s*\d+)\b", re.I)
BR_RE = re.compile(r"<br\s*/?>", re.I)
WS_RE = re.compile(r"\s+")

RESIST_KEYS = ("Magic", "Fire", "Cold", "Disease", "Poison", "Corruption")
LABEL_TO_KEY = {
    "size": "size",
    "weight": "weight",
    "tribute": "tribute",
    "req lvl": "req_level",
    "skill": "skill",
    "ac": "ac",
    "hp": "hp",
    "mana": "mana",
    "end": "endurance",
    "base dmg": "damage",
    "delay": "delay",
    "dmg bon": "dmg_bonus",
    "ratio": "ratio",
    "range": "range",
    "strength": "STR",
    "stamina": "STA",
    "intelligence": "INT",
    "wisdom": "WIS",
    "agility": "AGI",
    "dexterity": "DEX",
    "charisma": "CHA",
    "magic": "Magic",
    "fire": "Fire",
    "cold": "Cold",
    "disease": "Disease",
    "poison": "Poison",
    "corruption": "Corruption",
    "attack": "attack",
    "hp regen": "hp_regen",
    "mana regen": "mana_regen",
    "heal amount": "heal_amount",
    "spell damage": "spell_damage",
    "clairvoyance": "clairvoyance",
    "end regen": "end_regen",
    "luck": "luck",
    "kick": "kick",
}
INT_KEYS = {
    "req_level", "ac", "hp", "mana", "endurance", "damage", "delay", "dmg_bonus", "range",
    "attack", "hp_regen", "mana_regen", "heal_amount", "spell_damage", "clairvoyance", "end_regen",
}
ATTR_KEYS = {"STR", "STA", "INT", "WIS", "AGI", "DEX", "CHA"}
RESIST_SET = set(RESIST_KEYS)

# EQResource and EQ Traders swap a few Outer Brood jewelry names and IDs.
# These are the in-game names from Lucy, keyed by the real item id.
LUCY_NAMES = {
    173520: "Defender's Necklace of Uprising",
    173521: "Sage's Necklace of Uprising",
    173538: "Defender's Charm of Uprising",
    173540: "Duelist's Charm of Uprising",
    173920: "Defender's Necklace of Rebellion",
    173921: "Sage's Necklace of Rebellion",
    173938: "Duelist's Charm of Rebellion",
    173940: "Defender's Charm of Rebellion",
}
KIND_CONTAINER_TOKEN = {
    "Ear": "earring",
    "Ring": "ring",
    "Necklace": "necklace",
    "Charm": "charm",
}


def names_match(left: str, right: str) -> bool:
    return WS_RE.sub(" ", left).strip().lower() == WS_RE.sub(" ", right).strip().lower()


def names_close(left: str, right: str) -> bool:
    """True when names match, ignoring a missing 'of' (EQ Traders mistypes)."""
    if names_match(left, right):
        return True

    def norm(text: str) -> str:
        text = text.lower().replace("'", "")
        text = re.sub(r"\bof\b", " ", text)
        return WS_RE.sub(" ", text).strip()

    return norm(left) == norm(right)


def html_to_text(fragment: str) -> str:
    text = BR_RE.sub("\n", fragment)
    text = TAG_RE.sub("", text)
    return html.unescape(text).replace("\xa0", " ")


def first_int(text: str) -> int | None:
    match = re.search(r"-?\d+", text.replace(",", ""))
    return int(match.group(0)) if match else None


def parse_stat_pair(text: str) -> dict[str, int] | None:
    match = re.search(r"(-?\d+)\s*\+\s*(-?\d+)", text)
    if match:
        return {"base": int(match.group(1)), "heroic": int(match.group(2))}
    value = first_int(text)
    if value is None:
        return None
    return {"base": value, "heroic": 0}


def label_key(line: str) -> str | None:
    text = line[:-1].strip() if line.endswith(":") else line.strip()
    return LABEL_TO_KEY.get(text.lower())


def apply_paired_stats(stats: dict, lines: list[str]) -> None:
    """EQResource prints a run of labels, then the matching values."""
    attributes: dict[str, dict[str, int]] = {}
    resists: dict[str, int] = {}
    i = 0
    while i < len(lines):
        labels = []
        while i < len(lines) and label_key(lines[i]):
            labels.append(label_key(lines[i]))
            i += 1
        if not labels:
            i += 1
            continue
        values = []
        while i < len(lines) and len(values) < len(labels) and not label_key(lines[i]):
            if lines[i].lower().startswith(("effect:", "focus", "item ", "this augmentation", "type ")):
                break
            values.append(lines[i])
            i += 1
        for key, value in zip(labels, values):
            if key in ATTR_KEYS:
                pair = parse_stat_pair(value)
                if pair and (pair["base"] or pair["heroic"]):
                    attributes[key] = pair
            elif key in RESIST_SET:
                number = first_int(value)
                if number:
                    resists[key] = number
            elif key in INT_KEYS:
                number = first_int(value)
                if number is not None:
                    stats[key] = number
            elif value:
                stats[key] = value
    if attributes:
        stats["attributes"] = attributes
    if resists:
        stats["resists"] = resists


def page_kind(sub: str) -> str | None:
    lower = sub.lower()
    if "weapon" in lower:
        return "Weapon"
    if "gear" in lower:
        return "Gear"
    return None


def gear_kind(drop_name: str, output_cell: str) -> str | None:
    """Kind for a Gear-page row, or None for belts, cloaks, masks, and shoulders."""
    if "AUGMENTATION" in output_cell.upper():
        return "Augment"
    lower = drop_name.lower()
    if "earring clasp" in lower:
        return "Ear"
    if "ring polishing cloth" in lower:
        return "Ring"
    if "necklace clasp" in lower:
        return "Necklace"
    if "charm polishing cloth" in lower:
        return "Charm"
    if "idol polishing cloth" in lower:
        return "Range"
    return None


def read_page(fetcher: Fetcher, expansion: str, article: int, sub: str) -> list[dict]:
    """Finished items from one No Skill Weapon or Gear page."""
    page = page_kind(sub)
    if page is None:
        return []
    url = f"{BASE_URL}/recipes/recipe_page.php?article={article}&rsa=No%20Skill&sb=item&sub={sub}"
    body = fetcher.get(url, f"noskill_{article}_{sub.lower()}.html")
    rows = []
    for output_cell, recipe_cell, _trivial_cell in ROW_RE.findall(body):
        outputs = parse_links(output_cell)
        if not outputs:
            continue
        components, containers = [], []
        for part in BREAK_RE.split(recipe_cell):
            plain = text_of(part)
            if plain.startswith("Components:"):
                components = parse_links(part)
            elif plain.startswith("In:"):
                containers = parse_links(part)
        if not containers:
            continue
        drop = None
        for component in components:
            if tier_of(component["name"], expansion) is not None:
                drop = component
                break
        if drop is None:
            continue
        kind = page if page == "Weapon" else gear_kind(drop["name"], output_cell)
        if kind is None:
            continue
        rows.append(
            {
                "result_name": outputs[0]["name"],
                "result_eqtc_id": outputs[0]["eqtc_id"],
                "container_name": containers[0]["name"],
                "container_eqtc_id": containers[0]["eqtc_id"],
                "drop_name": drop["name"],
                "expansion": expansion,
                "tier": tier_of(drop["name"], expansion),
                "kind": kind,
            }
        )
    return rows


def result_family(name: str) -> str:
    return name.lower().split(" of ")[0].strip()


def repair_containers(rows: list[dict]) -> None:
    """EQ Traders sometimes lists the wrong container, such as a cloak for an earring."""
    for row in rows:
        token = KIND_CONTAINER_TOKEN.get(row["kind"])
        if not token or token in row["container_name"].lower():
            continue
        family = result_family(row["result_name"])
        for other in rows:
            if (
                other is not row
                and other["expansion"] == row["expansion"]
                and other["kind"] == row["kind"]
                and result_family(other["result_name"]) == family
                and token in other["container_name"].lower()
            ):
                row["container_name"] = other["container_name"]
                row["container_eqtc_id"] = other["container_eqtc_id"]
                break


def eqtraders_item_id(fetcher: Fetcher, eqtc_id: int) -> int:
    if eqtc_id <= 0:
        return 0
    body = fetcher.get(f"{BASE_URL}/items/show_item.php?item={eqtc_id}", f"item_{eqtc_id}.html")
    match = EQ_ITEM_ID_RE.search(body)
    return int(match.group(1)) if match and int(match.group(1)) > 0 else 0


def parse_eqresource_item(page: str, expected_id: int) -> dict | None:
    """Stats from an EQResource item page, or None if the id/name cannot be confirmed."""
    title_match = EQRESOURCE_TITLE_RE.search(page)
    h1_match = H1_RE.search(page)
    loot_match = ADV_LOOT_RE.search(page)
    name = ""
    if h1_match:
        name = text_of(h1_match.group(1))
    elif title_match:
        name = html.unescape(title_match.group(1)).strip()
    if not name or not loot_match:
        return None
    loot_id = int(loot_match.group(1))
    if loot_id != expected_id:
        return None

    start = page.find('class="postcontent"')
    end = page.find("Misc Item Values")
    card_html = page[start:end] if start >= 0 and end > start else page
    text = html_to_text(card_html)
    lines = [WS_RE.sub(" ", line).strip() for line in text.splitlines()]
    lines = [line for line in lines if line]

    stats: dict = {"name": name, "item_id": loot_id}
    tier_match = TIER_LABEL_RE.search(text)
    if tier_match:
        stats["tier_label"] = WS_RE.sub(" ", tier_match.group(1)).strip()

    for line in lines:
        if line.lower().startswith("class:"):
            stats["classes"] = line.split(":", 1)[1].strip()
        elif line.lower().startswith("race:"):
            stats["races"] = line.split(":", 1)[1].strip()
        elif line.lower().startswith("slot:"):
            stats["slots"] = line.split(":", 1)[1].strip()
        elif "classes" not in stats and "," in line and ":" not in line and name.lower() not in line.lower():
            if any(flag in line for flag in ("Magic", "Lore", "No Trade", "Augmentation", "Prestige", "Placeable")):
                stats["flags"] = line

    apply_paired_stats(stats, lines)

    block = "\n".join(lines)
    effects = []
    for match in re.finditer(r"Effect:\s*(.+)", block):
        effects.append(match.group(1).strip())
    if effects:
        stats["effect"] = effects[0]
    focus = re.search(r"Focus(?: Effect)?:\s*(.+)", block)
    if focus:
        stats["focus"] = focus.group(1).strip()

    aug_slots = re.findall(r"Type\s+\d+\s*\([^)]+\)", text)
    if aug_slots:
        stats["aug_slots"] = list(dict.fromkeys(aug_slots))
    fits = re.search(r"fits in slot types:\s*(.+)", text, re.I)
    if fits:
        stats["aug_type"] = WS_RE.sub(" ", fits.group(1)).strip()

    info = re.search(r"Item Information\s*:\s*(.+?)(?:Item Lore|$)", text, re.S | re.I)
    if info:
        stats["info"] = WS_RE.sub(" ", info.group(1)).strip()
    lore = re.search(r"Item Lore\s*:\s*(.+)", text, re.I)
    if lore:
        stats["lore"] = lore.group(1).strip()
    return stats


def fetch_eqresource_item(fetcher: Fetcher, item_id: int) -> dict | None:
    page = fetcher.get(EQRESOURCE_ITEM_URL.format(item_id=item_id), f"eqresource_item_{item_id}.html")
    return parse_eqresource_item(page, item_id)


def page_name_matches(fetcher: Fetcher, item_id: int, listed: str) -> bool:
    """True when the EQResource page, or the Lucy name for a swapped id, matches."""
    lucy = LUCY_NAMES.get(item_id, "")
    if lucy and names_close(lucy, listed):
        return True
    parsed = fetch_eqresource_item(fetcher, item_id)
    return bool(parsed and names_close(parsed["name"], listed))


def resolve_result_id(fetcher: Fetcher, name: str, eqtc_id: int, mismatches: list[str]) -> int:
    """EQResource name search, unless the EQ Traders game id is the matching item.

    A few Outer Brood pages swap names, so the game id wins when Lucy's name for
    that id matches the combine. A truncated EQ Traders id loses to name search.
    """
    eqtc_game_id = eqtraders_item_id(fetcher, eqtc_id)
    eqresource_id = find_on_eqresource(fetcher, name) or 0
    game_ok = eqtc_game_id > 0 and fetch_eqresource_item(fetcher, eqtc_game_id) is not None
    search_ok = eqresource_id > 0 and page_name_matches(fetcher, eqresource_id, name)
    if game_ok and page_name_matches(fetcher, eqtc_game_id, name):
        chosen = eqtc_game_id
    elif search_ok:
        chosen = eqresource_id
    elif game_ok and not search_ok:
        # EQ Traders mistyped the name, but the game id page is the item.
        chosen = eqtc_game_id
    else:
        return 0
    if eqtc_game_id > 0 and eqresource_id > 0 and eqtc_game_id != eqresource_id:
        mismatches.append(f"{name}: EQ Traders {eqtc_game_id}, EQResource {eqresource_id}, kept {chosen}")
    return chosen


def apply_container_results(con: sqlite3.Connection, entries: list[dict]) -> Counter:
    """Write container -> finished item rows, adding result items the database lacks."""
    apply_schema(con)
    con.execute("DELETE FROM container_results")
    stats: Counter = Counter()
    for entry in entries:
        container_id, result_id = entry["container_item_id"], entry["result_item_id"]
        if container_id <= 0 or result_id <= 0:
            stats["skipped_without_id"] += 1
            continue
        cursor = con.execute(
            "INSERT OR IGNORE INTO items (item_id, name) VALUES (?, ?)",
            (result_id, entry["result_name"]),
        )
        stats["result_items_added"] += cursor.rowcount
        # Finished container results are not recipe outputs. Refresh a stale name
        # left by an earlier EQResource page that swapped two jewelry names.
        if not con.execute("SELECT 1 FROM recipes WHERE output_item_id = ?", (result_id,)).fetchone():
            renamed = con.execute(
                "UPDATE items SET name = ? WHERE item_id = ? AND name != ?",
                (entry["result_name"], result_id, entry["result_name"]),
            )
            stats["result_items_renamed"] += renamed.rowcount
        cursor = con.execute(
            "INSERT OR REPLACE INTO container_results "
            "(container_item_id, result_item_id, result_name, expansion, tier, kind, stats_json) "
            "VALUES (?, ?, ?, ?, ?, ?, ?)",
            (
                container_id,
                result_id,
                entry["result_name"],
                entry["expansion"],
                entry["tier"],
                entry["kind"],
                json.dumps(entry.get("stats") or {}, ensure_ascii=False),
            ),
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
    print("Reading No Skill weapon and gear pages...")
    collected: list[dict] = []
    for expansion, article, sub in PAGES:
        if page_kind(sub) is None:
            continue
        collected.extend(read_page(fetcher, expansion, article, sub))
    repair_containers(collected)
    rows: dict[tuple[str, str, str], dict] = {}
    per_page: Counter = Counter()
    for row in collected:
        key = (row["container_name"].lower(), row["result_name"].lower(), row["tier"] or "")
        if key not in rows:
            rows[key] = row
            page = "Weapon" if row["kind"] == "Weapon" else "Gear"
            per_page[(row["expansion"], page, row["kind"])] += 1

    print("Resolving container and result item ids...")
    db_ids = load_item_ids(args.db)
    mismatches: list[str] = []
    unresolved: set[str] = set()
    entries = []
    for row in rows.values():
        container_id = resolve_item_id(fetcher, db_ids, row["container_name"], row["container_eqtc_id"])
        result_id = resolve_result_id(fetcher, row["result_name"], row["result_eqtc_id"], mismatches)
        if container_id == 0:
            unresolved.add(row["container_name"])
        if result_id == 0:
            unresolved.add(row["result_name"])
        stats = fetch_eqresource_item(fetcher, result_id) if result_id else None
        result_name = LUCY_NAMES.get(result_id) or (stats["name"] if stats else row["result_name"])
        if stats and result_name:
            stats = dict(stats)
            stats["name"] = result_name
            stats["lore"] = result_name
        entries.append(
            {
                "container_item_id": container_id,
                "container_name": row["container_name"],
                "result_item_id": result_id,
                "result_name": result_name,
                "expansion": row["expansion"],
                "tier": row["tier"],
                "kind": row["kind"],
                "stats": stats or {},
            }
        )
    entries.sort(key=lambda e: (e["expansion"], e["kind"], e["container_name"], e["tier"] or "", e["result_name"]))

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps({"source": "eqtraders.com+eqresource.com", "results": entries}, indent=1), encoding="utf-8")

    print("\nFinished items per page:")
    for (expansion, sub, kind), count in per_page.items():
        print(f"  {expansion:<18} {sub:<10} {kind:<8} {count:>4}")
    print(f"  {len(entries)} results, {fetcher.downloads} pages downloaded")
    if mismatches:
        print(f"\n{len(mismatches)} EQ Traders / EQResource id mismatches:")
        for line in mismatches:
            print(f"  {line}")
    if unresolved:
        print(f"\n{len(unresolved)} names without an item id (their rows are skipped):")
        for name in sorted(unresolved):
            print(f"  {name}")
    missing_stats = [e["result_name"] for e in entries if not e["stats"]]
    if missing_stats:
        print(f"\n{len(missing_stats)} results without EQResource stats:")
        for name in missing_stats:
            print(f"  {name}")
    print(f"Wrote {args.out}")

    if args.apply:
        if not args.db.is_file():
            print(f"Database not found: {args.db}")
            return 1
        con = sqlite3.connect(args.db)
        try:
            stats = apply_container_results(con, entries)
            con.commit()
        finally:
            con.close()
        print("Applied: " + ", ".join(f"{v} {k}" for k, v in sorted(stats.items())))
    return 0


if __name__ == "__main__":
    sys.exit(main())
