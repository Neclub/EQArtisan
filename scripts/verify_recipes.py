"""Check data/eq_tradeskills.db for recipe data problems.

Usage:
    py -3 scripts/verify_recipes.py [--db data/eq_tradeskills.db] [--show 10]

Each check prints how many rows have the problem and a few examples.
Exits with 1 if any error-level check finds a problem.
"""

from __future__ import annotations

import argparse
import sqlite3
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from seed_db import DEFAULT_DB  # noqa: E402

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
    ("warning", "Item has a placeholder name",
     "SELECT item_id, name FROM items WHERE name LIKE 'Item %' AND name GLOB 'Item [0-9]*'"),
    ("warning", "Item is marked vendor-sold but no vendor sells it",
     "SELECT item_id, name FROM items i WHERE is_vendor_sold = 1 "
     "AND NOT EXISTS (SELECT 1 FROM vendor_items v WHERE v.item_id = i.item_id)"),
    ("info", "Component quantity is 50 or more",
     "SELECT recipe_id, item_id, quantity_required FROM recipe_components WHERE quantity_required >= 50"),
    ("info", "Vendor offer has no price",
     "SELECT v.vendor_id, v.item_id FROM vendor_items v WHERE COALESCE(price_cp, 0) = 0"),
]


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


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--db", type=Path, default=DEFAULT_DB, help="Database to check")
    parser.add_argument("--show", type=int, default=5, help="Examples to print per check")
    args = parser.parse_args()

    if not args.db.is_file():
        print(f"Database not found: {args.db}")
        return 1
    con = sqlite3.connect(args.db.resolve().as_uri() + "?mode=ro", uri=True)

    errors = 0
    for level, description, query in CHECKS:
        rows = con.execute(query).fetchall()
        tag = "OK  " if not rows else level.upper()[:4]
        print(f"[{tag}] {len(rows):>6}  {description}")
        for row in rows[: args.show]:
            print(f"               {row}")
        if rows and level == "error":
            errors += 1

    cycles = find_sub_combine_cycles(con)
    print(f"[{'OK  ' if not cycles else 'ERRO'}] {len(cycles):>6}  Sub-combine links form a loop")
    for cycle in cycles[: args.show]:
        print(f"               {' -> '.join(map(str, cycle))}")
    errors += bool(cycles)

    print("\nQualifying recipes per tradeskill (catalog vs. needed for +50):")
    for name, needed, total in con.execute(
        "SELECT t.name, t.recipes_per_point * 50, COUNT(r.recipe_id) FROM tradeskills t "
        "LEFT JOIN recipes r ON r.tradeskill_id = t.id AND r.counts_toward_350 = 1 GROUP BY t.id ORDER BY t.id"
    ):
        flag = "" if total >= needed else "  <-- fewer than needed"
        print(f"  {name:<14} {total:>5} / {needed:<5}{flag}")
        errors += total < needed

    con.close()
    print(f"\n{'OK' if errors == 0 else 'FAILED'}: {errors} error check(s) found problems")
    return 0 if errors == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
