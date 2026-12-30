"""Check data/eq_tradeskills.db for recipe data problems.

Usage:
    py -3 scripts/verify_recipes.py [--db data/eq_tradeskills.db] [--show 10]

Each check prints how many rows have the problem and a few examples.
Recipes that fail a check are followed up the sub-combine links, so recipes
that use them are reported too. Counting-recipe totals are compared with
EQRecipes, and with EQ Traders' saved full recipe lists when that folder exists.
Exits with 1 if any error-level check finds a problem.
"""

from __future__ import annotations

import argparse
import re
import sqlite3
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import eqtraders_lists  # noqa: E402
from fetch_eqtraders import EQTC_RECIPE_ID_BASE  # noqa: E402
from seed_db import DEFAULT_DB  # noqa: E402

# Learned recipes needed for the max cap; keep in sync with kProgressionCurves in src/models/Tradeskill.hpp.
RECIPES_FOR_MAX = {
    "Fishing": 122, "Brewing": 302, "Alchemy": 562, "Poisonmaking": 543, "Baking": 698, "Tinkering": 791,
    "Fletching": 876, "Jewelcrafting": 1279, "Blacksmithing": 1939, "Pottery": 2014, "Tailoring": 2078,
    "Research": 2570,
}

# Counting recipes per skill on EQRecipes (https://eqrecipes.pages-perso.free.fr/), Dec 2026.
# EQRecipes matches recipes by game recipe ID, so it can't list recipes we only know from EQ Traders.
EQRECIPES_TOTALS = {
    "Alchemy": 649, "Baking": 861, "Blacksmithing": 2367, "Brewing": 415, "Fishing": 180, "Fletching": 1089,
    "Jewelcrafting": 1645, "Poisonmaking": 816, "Pottery": 2281, "Research": 4174, "Tailoring": 2388,
    "Tinkering": 878,
}

# Checks whose first column is a recipe ID; their problems are passed up to recipes that use the recipe.
RECIPE_ID_COLUMN = re.compile(r"SELECT (?:\w+\.)?recipe_id\b")

# Any recipe (counting or not) with an ingredient that can't be bought, crafted or farmed.
UNSOURCED_INGREDIENT_QUERY = (
    "SELECT rc.recipe_id, i.name FROM recipe_components rc JOIN items i ON i.item_id = rc.item_id "
    "WHERE rc.sub_recipe_id = 0 AND i.is_craftable = 0 AND i.is_vendor_sold = 0 "
    "AND COALESCE(i.farm_zone, '') = '' AND COALESCE(i.farm_action, '') = ''"
)

# (level, description, query returning example rows)
CHECKS = [
    ("error", "Component item is missing from the items table",
     "SELECT rc.recipe_id, rc.item_id FROM recipe_components rc "
     "LEFT JOIN items i ON i.item_id = rc.item_id WHERE i.item_id IS NULL"),
    ("error", "Component belongs to a recipe that does not exist",
     "SELECT rc.recipe_id, rc.item_id FROM recipe_components rc "
     "LEFT JOIN recipes r ON r.recipe_id = rc.recipe_id WHERE r.recipe_id IS NULL"),
    ("error", "Recipe output item is missing from the items table",
     "SELECT r.recipe_id, r.name, r.output_item_id FROM recipes r "
     "LEFT JOIN items i ON i.item_id = r.output_item_id WHERE r.output_item_id > 0 AND i.item_id IS NULL"),
    ("error", "Recipe scribe_item_id is missing from the items table",
     "SELECT r.recipe_id, r.name, r.scribe_item_id FROM recipes r "
     "LEFT JOIN items i ON i.item_id = r.scribe_item_id WHERE COALESCE(r.scribe_item_id, 0) > 0 AND i.item_id IS NULL"),
    ("warning", "Recipe with a book has no scribe_item_id",
     "SELECT recipe_id, name, recipe_book FROM recipes "
     "WHERE COALESCE(recipe_book, '') <> '' AND COALESCE(scribe_item_id, 0) = 0"),
    ("error", "Recipe has an unknown tradeskill",
     "SELECT r.recipe_id, r.name, r.tradeskill_id FROM recipes r "
     "LEFT JOIN tradeskills t ON t.id = r.tradeskill_id WHERE t.id IS NULL"),
    ("error", "Counting recipe has an empty name",
     "SELECT recipe_id FROM recipes WHERE counts_toward_350 = 1 AND TRIM(COALESCE(name, '')) = ''"),
    ("error", "Counting recipe has trivial below 16",
     "SELECT recipe_id, name, trivial FROM recipes WHERE counts_toward_350 = 1 AND trivial < 16"),
    ("error", "Counting recipe has no components",
     "SELECT recipe_id, name FROM recipes r WHERE counts_toward_350 = 1 "
     "AND NOT EXISTS (SELECT 1 FROM recipe_components c WHERE c.recipe_id = r.recipe_id)"),
    ("error", "Counting recipe only has returned tools (nothing is consumed)",
     "SELECT recipe_id, name FROM recipes r WHERE counts_toward_350 = 1 "
     "AND EXISTS (SELECT 1 FROM recipe_components c WHERE c.recipe_id = r.recipe_id) "
     "AND NOT EXISTS (SELECT 1 FROM recipe_components c WHERE c.recipe_id = r.recipe_id AND c.is_returned = 0)"),
    ("error", "Component quantity is zero or negative",
     "SELECT recipe_id, item_id, quantity_required FROM recipe_components WHERE quantity_required <= 0"),
    ("error", "Sub-combine link points to a recipe that does not exist",
     "SELECT rc.recipe_id, rc.item_id, rc.sub_recipe_id FROM recipe_components rc "
     "LEFT JOIN recipes r ON r.recipe_id = rc.sub_recipe_id WHERE rc.sub_recipe_id > 0 AND r.recipe_id IS NULL"),
    ("error", "Sub-combine link points to a recipe that makes a different item",
     "SELECT rc.recipe_id, rc.item_id, rc.sub_recipe_id, r.output_item_id FROM recipe_components rc "
     "JOIN recipes r ON r.recipe_id = rc.sub_recipe_id WHERE rc.sub_recipe_id > 0 AND r.output_item_id <> rc.item_id"),
    ("error", "Sub-combine link points to the recipe itself",
     "SELECT recipe_id, item_id FROM recipe_components WHERE sub_recipe_id = recipe_id"),
    ("error", "Vendor offer for an item missing from the items table",
     "SELECT v.vendor_id, v.item_id FROM vendor_items v LEFT JOIN items i ON i.item_id = v.item_id "
     "WHERE i.item_id IS NULL"),
    ("error", "Vendor offer from a vendor that does not exist",
     "SELECT v.vendor_id, v.item_id FROM vendor_items v LEFT JOIN vendors x ON x.vendor_id = v.vendor_id "
     "WHERE x.vendor_id IS NULL"),
    ("warning", "Counting recipe has no output item id",
     "SELECT recipe_id, name FROM recipes WHERE counts_toward_350 = 1 AND COALESCE(output_item_id, 0) = 0"),
    ("warning", "Counting recipe has no container",
     "SELECT recipe_id, name FROM recipes WHERE counts_toward_350 = 1 AND COALESCE(container_name, '') = ''"),
    ("warning", "Counting recipe has no trivial",
     "SELECT recipe_id, name FROM recipes WHERE counts_toward_350 = 1 AND trivial IS NULL"),
    ("info", "Counting recipe has no expansion (shown as 'Not set' in the app)",
     "SELECT recipe_id, name FROM recipes WHERE counts_toward_350 = 1 AND COALESCE(expansion, '') = ''"),
    ("warning", "Counting recipe is marked bugged",
     "SELECT recipe_id, name FROM recipes WHERE counts_toward_350 = 1 AND is_bugged = 1"),
    ("warning", "Counting recipe (not a recharge) consumes the item it makes",
     "SELECT r.recipe_id, r.name FROM recipe_components rc JOIN recipes r ON r.recipe_id = rc.recipe_id "
     "WHERE r.counts_toward_350 = 1 AND rc.item_id = r.output_item_id AND rc.is_returned = 0 "
     "AND r.name NOT LIKE '%Recharge%'"),
    ("info", "Counting recipes share skill, name and trivial (separate in-game recipes, each counts)",
     "SELECT t.name, r.name, r.trivial, GROUP_CONCAT(r.recipe_id) FROM recipes r "
     "JOIN tradeskills t ON t.id = r.tradeskill_id WHERE r.counts_toward_350 = 1 "
     "GROUP BY r.tradeskill_id, LOWER(r.name), r.trivial HAVING COUNT(*) > 1"),
    ("error", "Seal Pattern is not marked No Trade (run fetch_item_flags.py --apply)",
     "SELECT item_id, name FROM items WHERE item_id = 33439 AND COALESCE(no_trade, 0) <> 1"),
    ("warning", "Item has a placeholder name",
     "SELECT item_id, name FROM items WHERE name LIKE 'Item %' AND name GLOB 'Item [0-9]*'"),
    ("warning", "Item is marked vendor-sold but no vendor sells it",
     "SELECT item_id, name FROM items i WHERE is_vendor_sold = 1 "
     "AND NOT EXISTS (SELECT 1 FROM vendor_items v WHERE v.item_id = i.item_id)"),
    ("warning", "Non-vendor, non-craftable component in a counting recipe has no source",
     "SELECT i.item_id, i.name, COUNT(DISTINCT r.recipe_id) AS uses "
     "FROM recipe_components rc JOIN recipes r ON r.recipe_id = rc.recipe_id "
     "JOIN items i ON i.item_id = rc.item_id "
     "WHERE r.counts_toward_350 = 1 AND rc.sub_recipe_id = 0 AND i.is_craftable = 0 AND i.is_vendor_sold = 0 "
     "AND COALESCE(i.farm_zone, '') = '' AND COALESCE(i.farm_action, '') = '' "
     "GROUP BY i.item_id ORDER BY uses DESC, i.item_id"),
    ("info", "Component quantity is 50 or more",
     "SELECT recipe_id, item_id, quantity_required FROM recipe_components WHERE quantity_required >= 50"),
    ("warning", "Vendor has no location",
     "SELECT vendor_id, name, zone_short_name FROM vendors WHERE loc_y IS NULL OR loc_x IS NULL"),
    ("info", "Vendor offer has no price",
     "SELECT v.vendor_id, v.item_id FROM vendor_items v "
     "WHERE COALESCE(price_cp, 0) <= 0 AND COALESCE(is_free, 0) = 0"),
    ("error", "Enchantment output item is missing from the items table",
     "SELECT e.enchant_id, e.name, e.output_item_id FROM enchantments e "
     "LEFT JOIN items i ON i.item_id = e.output_item_id WHERE i.item_id IS NULL"),
    ("error", "Enchantment component item is missing from the items table",
     "SELECT ec.enchant_id, ec.item_id FROM enchantment_components ec "
     "LEFT JOIN items i ON i.item_id = ec.item_id WHERE i.item_id IS NULL"),
    ("error", "Enchantment has no components",
     "SELECT e.enchant_id, e.name FROM enchantments e "
     "WHERE NOT EXISTS (SELECT 1 FROM enchantment_components ec WHERE ec.enchant_id = e.enchant_id)"),
    ("error", "Group/raid drop mapped to a container is missing from the items table",
     "SELECT d.drop_item_id, d.container_item_id FROM container_drops d "
     "LEFT JOIN items i ON i.item_id = d.drop_item_id WHERE i.item_id IS NULL"),
    ("error", "Container a group/raid drop goes in has no recipe that makes it",
     "SELECT d.container_item_id, d.drop_item_id FROM container_drops d "
     "WHERE NOT EXISTS (SELECT 1 FROM recipes r WHERE r.output_item_id = d.container_item_id)"),
    ("error", "Group/raid drop is mapped for an expansion outside Night of Shadows to Favors of Fortune",
     "SELECT drop_item_id, expansion FROM container_drops WHERE expansion NOT IN "
     "('Night of Shadows', 'Laurion''s Song', 'The Outer Brood', 'Shattering of Ro', 'Favors of Fortune')"),
    ("error", "Finished container result is missing a real item id",
     "SELECT container_item_id, result_item_id, result_name FROM container_results "
     "WHERE result_item_id <= 0 OR result_item_id >= 400000"),
    ("error", "Finished container result is missing from the items table",
     "SELECT r.container_item_id, r.result_item_id FROM container_results r "
     "LEFT JOIN items i ON i.item_id = r.result_item_id WHERE i.item_id IS NULL"),
    ("error", "Container result has no EQResource stats",
     "SELECT container_item_id, result_name FROM container_results "
     "WHERE COALESCE(stats_json, '') IN ('', '{}')"),
    ("error", "Container result is mapped for an expansion outside Night of Shadows to Favors of Fortune",
     "SELECT container_item_id, expansion FROM container_results WHERE expansion NOT IN "
     "('Night of Shadows', 'Laurion''s Song', 'The Outer Brood', 'Shattering of Ro', 'Favors of Fortune')"),
]

# Favors of Fortune drops from the EQ Traders guide's Armor, Gear and Weapons tables.
FOF_GUIDE_DROPS = [
    f"{tier} {slot} Armor Lining" for tier in ("Mirrored", "Gilded")
    for slot in ("Arm", "Chest", "Feet", "Hand", "Head", "Leg", "Wrist")
] + [
    f"{tier} {part}" for tier in ("Mirrored", "Gilded")
    for part in ("Earring Clasp", "Ring Polishing Cloth", "Necklace Clasp", "Charm Polishing Cloth",
                 "Idol Polishing Cloth", "Mask Fastener", "Cloak Fastener", "Amice Fastener", "Belt Buckle",
                 "Essence of Finesse", "Essence of Power", "Shield Enarmes", "String Serving")
] + ["Mirrored Focus of Heroism", "Mirrored Focus of Fortitude"]


WEAPON_OR_AUG_DROP = re.compile(
    r"(Essence of (Finesse|Power)|Finesse Core|Power Core|Shield Enarmes|String Serving|"
    r"Focus of (Heroism|Fortitude)|Heroic Focus|Fortitude Focus)",
    re.I,
)
JEWELRY_OR_IDOL_DROP = re.compile(
    r"(Earring Clasp|Ring Polishing Cloth|Necklace Clasp|Charm Polishing Cloth|Idol Polishing Cloth)",
    re.I,
)
JEWELRY_OR_IDOL_CONTAINER = re.compile(
    r"(Earring|\bRing\b|Necklace|Charm|Idol|Chalice|\bTome\b|Totem|\bOrb\b|Sigil|Talisman)",
    re.I,
)


def missing_weapon_aug_results(con: sqlite3.Connection) -> list[str]:
    """Weapon, gem, jewelry, and idol containers from container_drops that have no finished-item row."""
    needed = {}
    for container_id, container_name, drop_name in con.execute(
        "SELECT d.container_item_id, i.name, drop_item.name FROM container_drops d "
        "JOIN items i ON i.item_id = d.container_item_id "
        "JOIN items drop_item ON drop_item.item_id = d.drop_item_id"
    ):
        drop = drop_name or ""
        container = container_name or ""
        if WEAPON_OR_AUG_DROP.search(drop) or (
            JEWELRY_OR_IDOL_DROP.search(drop) and JEWELRY_OR_IDOL_CONTAINER.search(container)
        ):
            needed[container_id] = container_name
    mapped = {row[0] for row in con.execute("SELECT DISTINCT container_item_id FROM container_results")}
    return [needed[cid] for cid in sorted(needed) if cid not in mapped]


def sample_result_tiers(con: sqlite3.Connection) -> list[str]:
    problems = []
    longsword = {
        tier
        for (tier,) in con.execute(
            "SELECT r.tier FROM container_results r JOIN items i ON i.item_id = r.container_item_id "
            "WHERE i.name = 'Forlorn Longsword'"
        )
    }
    if longsword != {"Group", "Raid"}:
        problems.append(f"Forlorn Longsword tiers {sorted(longsword) or ['none']}")
    gem = {
        tier
        for (tier,) in con.execute(
            "SELECT r.tier FROM container_results r JOIN items i ON i.item_id = r.container_item_id "
            "WHERE i.name = 'Forlorn Gem of the Balanced'"
        )
    }
    if gem != {"Group"}:
        problems.append(f"Forlorn Gem of the Balanced tiers {sorted(gem) or ['none']}")
    earring = {
        tier
        for (tier,) in con.execute(
            "SELECT r.tier FROM container_results r JOIN items i ON i.item_id = r.container_item_id "
            "WHERE i.name = 'Forlorn Earring of the Acrobat'"
        )
    }
    if earring != {"Group", "Raid"}:
        problems.append(f"Forlorn Earring of the Acrobat tiers {sorted(earring) or ['none']}")
    chalice = {
        tier
        for (tier,) in con.execute(
            "SELECT r.tier FROM container_results r JOIN items i ON i.item_id = r.container_item_id "
            "WHERE i.name = 'Forlorn Chalice'"
        )
    }
    if chalice != {"Group", "Raid"}:
        problems.append(f"Forlorn Chalice tiers {sorted(chalice) or ['none']}")
    return problems


def missing_guide_drops(con: sqlite3.Connection) -> list[str]:
    mapped = {name.lower() for (name,) in con.execute(
        "SELECT DISTINCT i.name FROM container_drops d JOIN items i ON i.item_id = d.drop_item_id")}
    return [name for name in FOF_GUIDE_DROPS if name.lower() not in mapped]


def find_sub_combine_cycles(con: sqlite3.Connection) -> list[list[int]]:
    """Return sub-combine chains that loop back on themselves."""
    edges: dict[int, set[int]] = {}
    for recipe_id, sub_id in con.execute(
        "SELECT recipe_id, sub_recipe_id FROM recipe_components WHERE sub_recipe_id > 0 AND sub_recipe_id <> recipe_id"
    ):
        edges.setdefault(recipe_id, set()).add(sub_id)

    cycles: list[list[int]] = []
    state: dict[int, int] = {}  # 1 = on the current path, 2 = done
    for start in edges:
        if start in state:
            continue
        stack = [(start, iter(sorted(edges.get(start, ()))))]
        path = [start]
        state[start] = 1
        while stack:
            node, children = stack[-1]
            child = next(children, None)
            if child is None:
                state[node] = 2
                stack.pop()
                path.pop()
            elif state.get(child) == 1:
                cycles.append(path[path.index(child):] + [child])
            elif child not in state:
                state[child] = 1
                path.append(child)
                stack.append((child, iter(sorted(edges.get(child, ())))))
    return cycles


def affected_parents(con: sqlite3.Connection, problems: dict[int, set[tuple[str, str]]]) -> dict[int, set[int]]:
    """For each failing recipe used as a sub-combine, every recipe that uses it directly or through other sub-combines."""
    parents: dict[int, set[int]] = {}
    for recipe_id, sub_id in con.execute(
        "SELECT recipe_id, sub_recipe_id FROM recipe_components WHERE sub_recipe_id > 0 AND sub_recipe_id <> recipe_id"
    ):
        parents.setdefault(sub_id, set()).add(recipe_id)

    result: dict[int, set[int]] = {}
    for sub_id in problems.keys() & parents.keys():
        affected: set[int] = set()
        todo = list(parents[sub_id])
        while todo:
            parent = todo.pop()
            if parent == sub_id or parent in affected:
                continue
            affected.add(parent)
            todo.extend(parents.get(parent, ()))
        result[sub_id] = affected
    return result


def report_failing_sub_combines(con: sqlite3.Connection, problems: dict[int, set[tuple[str, str]]], show: int) -> bool:
    """Print failing sub-combines with the recipes they affect. True if any of them fails an error-level check."""
    recipes = {rid: (name, bool(counts)) for rid, name, counts in
               con.execute("SELECT recipe_id, name, counts_toward_350 FROM recipes")}
    affected = affected_parents(con, problems)

    def counting(ids: set[int]) -> list[int]:
        return sorted((i for i in ids if recipes.get(i, ("", False))[1]), key=lambda i: recipes[i][0])

    order = sorted(affected, key=lambda sub: (-len(counting(affected[sub])), -len(affected[sub]), sub))
    has_error = any(level == "error" for sub in affected for level, _ in problems[sub])
    all_parents = set().union(*affected.values()) if affected else set()
    tag = "OK  " if not affected else "ERRO" if has_error else "WARN"
    print(f"[{tag}] {len(affected):>6}  Sub-combine fails a check, so recipes that use it are affected too "
          f"({len(all_parents)} parent recipes, {len(counting(all_parents))} counting)")
    for sub in order[:show]:
        name = recipes.get(sub, ("?", False))[0]
        reasons = "; ".join(sorted(description for _, description in problems[sub]))
        parents = counting(affected[sub]) or sorted(affected[sub])
        examples = ", ".join(f"#{p} {recipes.get(p, ('?', False))[0]}" for p in parents[:3])
        more = f", +{len(affected[sub]) - 3} more" if len(affected[sub]) > 3 else ""
        print(f"               #{sub} {name} [{reasons}]")
        print(f"                 -> {len(affected[sub])} parents, {len(counting(affected[sub]))} counting: "
              f"{examples}{more}")
    return has_error


def report_catalog_totals(con: sqlite3.Connection) -> None:
    """Print counting recipes per skill next to EQRecipes' totals."""
    print("\nCounting recipes per tradeskill vs. EQRecipes (Dec 2026):")
    print(f"  {'Skill':<14} {'Ours':>5} {'EQRecipes':>9} {'Diff':>5}   Without EQ Traders-only recipes")
    for name, total, eqtc_only in con.execute(
        "SELECT t.name, COUNT(r.recipe_id), COALESCE(SUM(r.recipe_id >= ?), 0) FROM tradeskills t "
        "LEFT JOIN recipes r ON r.tradeskill_id = t.id AND r.counts_toward_350 = 1 GROUP BY t.id ORDER BY t.id",
        (EQTC_RECIPE_ID_BASE,),
    ):
        reference = EQRECIPES_TOTALS.get(name)
        if reference is None:
            print(f"  {name:<14} {total:>5} {'-':>9}")
            continue
        note = ""
        if eqtc_only:
            note = f"   {eqtc_only} have no game recipe ID -> {total - eqtc_only} ({total - eqtc_only - reference:+d})"
        print(f"  {name:<14} {total:>5} {reference:>9} {total - reference:>+5}{note}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--db", type=Path, default=DEFAULT_DB, help="Database to check")
    parser.add_argument("--show", type=int, default=5, help="Examples to print per check")
    parser.add_argument("--eqtraders-lists", type=Path, default=eqtraders_lists.DEFAULT_DIR,
                        help="Folder of saved EQ Traders full recipe list pages (skipped if absent)")
    args = parser.parse_args()

    if not args.db.is_file():
        print(f"Database not found: {args.db}")
        return 1
    con = sqlite3.connect(args.db.resolve().as_uri() + "?mode=ro", uri=True)

    errors = 0
    problems: dict[int, set[tuple[str, str]]] = {}  # recipe_id -> {(level, description)}
    for level, description, query in CHECKS:
        rows = con.execute(query).fetchall()
        tag = "OK  " if not rows else level.upper()[:4]
        print(f"[{tag}] {len(rows):>6}  {description}")
        for row in rows[: args.show]:
            print(f"               {row}")
        if rows and level == "error":
            errors += 1
        if level != "info" and RECIPE_ID_COLUMN.match(query):
            for row in rows:
                problems.setdefault(row[0], set()).add((level, description))

    missing_drops = missing_guide_drops(con)
    print(f"[{'OK  ' if not missing_drops else 'ERRO'}] {len(missing_drops):>6}  "
          f"Favors of Fortune guide drop is not mapped to any container")
    for name in missing_drops[: args.show]:
        print(f"               {name}")
    errors += bool(missing_drops)

    missing_results = missing_weapon_aug_results(con)
    print(f"[{'OK  ' if not missing_results else 'ERRO'}] {len(missing_results):>6}  "
          f"Weapon, augment, jewelry, or idol container has no finished Group/Raid item")
    for name in missing_results[: args.show]:
        print(f"               {name}")
    errors += bool(missing_results)

    sample_tiers = sample_result_tiers(con)
    print(f"[{'OK  ' if not sample_tiers else 'ERRO'}] {len(sample_tiers):>6}  "
          f"Sample Forlorn weapon, aug, earring, and idol containers list the expected Group/Raid results")
    for name in sample_tiers[: args.show]:
        print(f"               {name}")
    errors += bool(sample_tiers)

    cycles = find_sub_combine_cycles(con)
    print(f"[{'OK  ' if not cycles else 'ERRO'}] {len(cycles):>6}  Sub-combine links form a loop")
    for cycle in cycles[: args.show]:
        print(f"               {' -> '.join(map(str, cycle))}")
    errors += bool(cycles)
    for cycle in cycles:
        for recipe_id in cycle:
            problems.setdefault(recipe_id, set()).add(("error", "Sub-combine links form a loop"))

    for recipe_id, item_name in con.execute(UNSOURCED_INGREDIENT_QUERY):
        problems.setdefault(recipe_id, set()).add(("warning", f"No source for {item_name}"))
    errors += report_failing_sub_combines(con, problems, args.show)

    print("\nQualifying recipes per tradeskill (catalog vs. needed for +50):")
    for name, flat_needed, total in con.execute(
        "SELECT t.name, t.recipes_per_point * 50, COUNT(r.recipe_id) FROM tradeskills t "
        "LEFT JOIN recipes r ON r.tradeskill_id = t.id AND r.counts_toward_350 = 1 GROUP BY t.id ORDER BY t.id"
    ):
        needed = RECIPES_FOR_MAX.get(name, flat_needed)
        flag = "" if total >= needed else "  <-- fewer than needed"
        print(f"  {name:<14} {total:>5} / {needed:<5}{flag}")
        errors += total < needed

    report_catalog_totals(con)
    if args.eqtraders_lists.is_dir():
        eqtraders_lists.report(con, args.eqtraders_lists, args.show)
    con.close()
    print(f"\n{'OK' if errors == 0 else 'FAILED'}: {errors} error check(s) found problems")
    return 0 if errors == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
