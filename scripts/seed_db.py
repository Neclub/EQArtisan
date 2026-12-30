"""Create data/eq_tradeskills.db with the tracker schema and a small sample catalog.

Usage:
    py -3 scripts/seed_db.py                 # create the DB if it does not exist
    py -3 scripts/seed_db.py --force         # rebuild it from data/seed_sample.json

The schema here must match DatabaseManager::InitializeSchema() in
src/db/DatabaseManager.cpp.
"""

from __future__ import annotations

import argparse
import json
import sqlite3
import sys
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_DB = PROJECT_ROOT / "data" / "eq_tradeskills.db"
DEFAULT_SEED = PROJECT_ROOT / "data" / "seed_sample.json"

SCHEMA_SQL = """
CREATE TABLE IF NOT EXISTS tradeskills (
    id INTEGER PRIMARY KEY,
    name TEXT NOT NULL UNIQUE,
    base_cap INTEGER NOT NULL DEFAULT 300,
    max_cap INTEGER NOT NULL DEFAULT 350,
    recipes_per_point INTEGER NOT NULL,
    is_restricted BOOLEAN DEFAULT 0
);

CREATE TABLE IF NOT EXISTS items (
    item_id INTEGER PRIMARY KEY,
    name TEXT NOT NULL,
    is_vendor_sold BOOLEAN DEFAULT 0,
    base_cost_cp INTEGER DEFAULT 0,
    is_craftable BOOLEAN DEFAULT 0,
    farm_action TEXT,
    farm_zone TEXT,
    farm_mob TEXT,
    zam_item_id INTEGER DEFAULT 0,
    eqtc_item_id INTEGER DEFAULT 0,
    no_trade INTEGER DEFAULT 0
);

CREATE TABLE IF NOT EXISTS vendors (
    vendor_id INTEGER PRIMARY KEY AUTOINCREMENT,
    name TEXT NOT NULL,
    zone_short_name TEXT NOT NULL,
    zone_full_name TEXT,
    loc_y REAL,
    loc_x REAL,
    loc_z REAL,
    notes TEXT
);

CREATE TABLE IF NOT EXISTS vendor_items (
    vendor_id INTEGER NOT NULL,
    item_id INTEGER NOT NULL,
    price_cp INTEGER DEFAULT 0,
    is_free BOOLEAN DEFAULT 0,
    is_limited BOOLEAN DEFAULT 0,
    PRIMARY KEY (vendor_id, item_id),
    FOREIGN KEY (vendor_id) REFERENCES vendors(vendor_id),
    FOREIGN KEY (item_id) REFERENCES items(item_id)
);

CREATE TABLE IF NOT EXISTS recipes (
    recipe_id INTEGER PRIMARY KEY,
    tradeskill_id INTEGER NOT NULL,
    name TEXT NOT NULL,
    trivial INTEGER,
    container_name TEXT,
    output_item_id INTEGER,
    output_quantity INTEGER DEFAULT 1,
    counts_toward_350 BOOLEAN DEFAULT 1,
    expansion TEXT,
    eqtc_item_id INTEGER DEFAULT 0,
    zam_recipe_id INTEGER DEFAULT 0,
    recipe_book TEXT,
    scribe_item_id INTEGER DEFAULT 0,
    freebie_npc TEXT,
    req_class TEXT,
    req_race TEXT,
    is_cultural BOOLEAN DEFAULT 0,
    is_skipped BOOLEAN DEFAULT 0,
    is_bugged BOOLEAN DEFAULT 0,
    notes TEXT,
    FOREIGN KEY (tradeskill_id) REFERENCES tradeskills(id)
);

CREATE TABLE IF NOT EXISTS recipe_components (
    recipe_id INTEGER NOT NULL,
    item_id INTEGER NOT NULL,
    quantity_required INTEGER NOT NULL DEFAULT 1,
    is_returned BOOLEAN DEFAULT 0,
    sub_recipe_id INTEGER DEFAULT 0,
    PRIMARY KEY (recipe_id, item_id),
    FOREIGN KEY (recipe_id) REFERENCES recipes(recipe_id),
    FOREIGN KEY (item_id) REFERENCES items(item_id)
);

CREATE TABLE IF NOT EXISTS item_conversions (
    target_item_id INTEGER NOT NULL,
    source_item_id INTEGER NOT NULL,
    source_quantity INTEGER NOT NULL DEFAULT 1,
    target_quantity INTEGER NOT NULL DEFAULT 1,
    PRIMARY KEY (target_item_id, source_item_id)
);

CREATE TABLE IF NOT EXISTS enchantments (
    enchant_id INTEGER PRIMARY KEY,
    output_item_id INTEGER NOT NULL UNIQUE,
    name TEXT NOT NULL,
    spell_name TEXT NOT NULL,
    output_quantity INTEGER NOT NULL DEFAULT 1,
    FOREIGN KEY (output_item_id) REFERENCES items(item_id)
);

CREATE TABLE IF NOT EXISTS enchantment_components (
    enchant_id INTEGER NOT NULL,
    item_id INTEGER NOT NULL,
    quantity_required INTEGER NOT NULL DEFAULT 1,
    PRIMARY KEY (enchant_id, item_id),
    FOREIGN KEY (enchant_id) REFERENCES enchantments(enchant_id),
    FOREIGN KEY (item_id) REFERENCES items(item_id)
);

CREATE TABLE IF NOT EXISTS catalog_info (
    key TEXT PRIMARY KEY,
    value TEXT
);

CREATE TABLE IF NOT EXISTS container_drops (
    drop_item_id INTEGER NOT NULL,
    container_item_id INTEGER NOT NULL,
    expansion TEXT,
    tier TEXT,
    PRIMARY KEY (drop_item_id, container_item_id)
);

-- Finished weapon, augment, jewelry, or range idol a Night of Shadows to Favors of Fortune container
-- becomes after the No Skill empowering combine. stats_json holds the EQResource item card.
CREATE TABLE IF NOT EXISTS container_results (
    container_item_id INTEGER NOT NULL,
    result_item_id INTEGER NOT NULL,
    result_name TEXT NOT NULL,
    expansion TEXT,
    tier TEXT,                          -- 'Group' or 'Raid'
    kind TEXT,                          -- Weapon, Augment, Ear, Ring, Necklace, Charm, or Range
    stats_json TEXT,
    PRIMARY KEY (container_item_id, result_item_id)
);

CREATE INDEX IF NOT EXISTS idx_recipes_tradeskill ON recipes(tradeskill_id);
CREATE INDEX IF NOT EXISTS idx_vendors_zone ON vendors(zone_short_name);
CREATE INDEX IF NOT EXISTS idx_components_item ON recipe_components(item_id);
CREATE INDEX IF NOT EXISTS idx_recipes_output ON recipes(output_item_id);
CREATE INDEX IF NOT EXISTS idx_container_drops_container ON container_drops(container_item_id);
CREATE INDEX IF NOT EXISTS idx_container_results_container ON container_results(container_item_id);
"""

# (id, name, base_cap, max_cap, recipes_per_point, is_restricted)
TRADESKILLS = [
    (1, "Fishing", 200, 250, 2, 0),
    (2, "Brewing", 300, 350, 6, 0),
    (3, "Alchemy", 300, 350, 11, 1),
    (4, "Poisonmaking", 300, 350, 11, 1),
    (5, "Baking", 300, 350, 14, 0),
    (6, "Tinkering", 300, 350, 16, 1),
    (7, "Fletching", 300, 350, 18, 0),
    (8, "Jewelcrafting", 300, 350, 26, 0),
    (9, "Blacksmithing", 300, 350, 39, 0),
    (10, "Pottery", 300, 350, 40, 0),
    (11, "Tailoring", 300, 350, 42, 0),
    (12, "Research", 300, 350, 51, 0),
]

SKILL_ALIASES = {
    "jewelry making": "Jewelcrafting",
    "make poison": "Poisonmaking",
}


def skill_id_for(name: str) -> int | None:
    """Return the tradeskill id for a skill name, accepting EverQuest spellings."""
    canonical = SKILL_ALIASES.get(name.strip().lower(), name.strip())
    for skill_id, skill_name, *_ in TRADESKILLS:
        if skill_name.lower() == canonical.lower():
            return skill_id
    return None


def apply_schema(con: sqlite3.Connection) -> None:
    con.executescript(SCHEMA_SQL)
    con.executemany(
        "INSERT OR IGNORE INTO tradeskills (id, name, base_cap, max_cap, recipes_per_point, is_restricted) "
        "VALUES (?, ?, ?, ?, ?, ?)",
        TRADESKILLS,
    )


def load_seed_json(con: sqlite3.Connection, seed_path: Path) -> dict[str, int]:
    """Insert items, vendors, recipes and conversions from a seed JSON file."""
    data = json.loads(seed_path.read_text(encoding="utf-8"))
    counts = {"items": 0, "vendors": 0, "vendor_items": 0, "recipes": 0, "components": 0, "conversions": 0}

    for item in data.get("items", []):
        con.execute(
            "INSERT OR REPLACE INTO items (item_id, name, is_vendor_sold, base_cost_cp, is_craftable, "
            "farm_action, farm_zone, farm_mob, zam_item_id) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)",
            (
                item["id"],
                item["name"],
                int(item.get("vendor_sold", False)),
                int(item.get("cost_cp", 0)),
                int(item.get("craftable", False)),
                item.get("farm_action", ""),
                item.get("farm_zone", ""),
                item.get("farm_mob", ""),
                int(item.get("zam_item_id", 0)),
            ),
        )
        counts["items"] += 1

    for vendor in data.get("vendors", []):
        loc = vendor.get("loc")
        con.execute(
            "INSERT OR REPLACE INTO vendors (vendor_id, name, zone_short_name, zone_full_name, loc_y, loc_x, "
            "loc_z, notes) VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
            (
                vendor["id"],
                vendor["name"],
                vendor["zone_short"],
                vendor.get("zone_full", ""),
                loc[0] if loc else None,
                loc[1] if loc else None,
                loc[2] if loc else None,
                vendor.get("notes", ""),
            ),
        )
        counts["vendors"] += 1

    for offer in data.get("vendor_items", []):
        con.execute(
            "INSERT OR REPLACE INTO vendor_items (vendor_id, item_id, price_cp, is_free, is_limited) "
            "VALUES (?, ?, ?, ?, ?)",
            (
                offer["vendor_id"],
                offer["item_id"],
                int(offer.get("price_cp", 0)),
                int(offer.get("is_free", False)),
                int(offer.get("is_limited", False)),
            ),
        )
        counts["vendor_items"] += 1

    for recipe in data.get("recipes", []):
        skill_id = skill_id_for(recipe["tradeskill"])
        if skill_id is None:
            raise ValueError(f"Unknown tradeskill '{recipe['tradeskill']}' in recipe {recipe['id']}")
        trivial = recipe.get("trivial")
        con.execute(
            "INSERT OR REPLACE INTO recipes (recipe_id, tradeskill_id, name, trivial, container_name, "
            "output_item_id, output_quantity, counts_toward_350, expansion, eqtc_item_id, zam_recipe_id, "
            "recipe_book, scribe_item_id, freebie_npc, req_class, req_race, is_cultural, is_skipped, is_bugged, notes) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
            (
                recipe["id"],
                skill_id,
                recipe["name"],
                trivial,
                recipe.get("container", ""),
                recipe.get("output_item_id", 0),
                recipe.get("yield", 1),
                int(recipe.get("counts", trivial is None or trivial >= 16)),
                recipe.get("expansion", ""),
                recipe.get("eqtc_item_id", 0),
                recipe.get("zam_recipe_id", 0),
                recipe.get("recipe_book", ""),
                int(recipe.get("scribe_item_id", 0)),
                recipe.get("freebie_npc", ""),
                recipe.get("req_class", ""),
                recipe.get("req_race", ""),
                int(recipe.get("cultural", False)),
                int(recipe.get("skipped", False)),
                int(recipe.get("bugged", False)),
                recipe.get("notes", ""),
            ),
        )
        counts["recipes"] += 1
        for comp in recipe.get("components", []):
            con.execute(
                "INSERT OR REPLACE INTO recipe_components (recipe_id, item_id, quantity_required, is_returned, "
                "sub_recipe_id) VALUES (?, ?, ?, ?, ?)",
                (
                    recipe["id"],
                    comp["item_id"],
                    int(comp.get("qty", 1)),
                    int(comp.get("returned", False)),
                    int(comp.get("sub_recipe_id", 0)),
                ),
            )
            counts["components"] += 1

    for conv in data.get("conversions", []):
        con.execute(
            "INSERT OR REPLACE INTO item_conversions (target_item_id, source_item_id, source_quantity, "
            "target_quantity) VALUES (?, ?, ?, ?)",
            (conv["target_item_id"], conv["source_item_id"], conv.get("source_qty", 1), conv.get("target_qty", 1)),
        )
        counts["conversions"] += 1

    for ench in data.get("enchantments", []):
        output_item_id = int(ench["output_item_id"])
        enchant_id = int(ench.get("id", -output_item_id))
        con.execute(
            "INSERT OR REPLACE INTO enchantments (enchant_id, output_item_id, name, spell_name, output_quantity) "
            "VALUES (?, ?, ?, ?, ?)",
            (
                enchant_id,
                output_item_id,
                ench["name"],
                ench.get("spell_name", ench["name"]),
                int(ench.get("yield", 1)),
            ),
        )
        counts["enchantments"] = counts.get("enchantments", 0) + 1
        for comp in ench.get("components", []):
            con.execute(
                "INSERT OR REPLACE INTO enchantment_components (enchant_id, item_id, quantity_required) "
                "VALUES (?, ?, ?)",
                (enchant_id, int(comp["item_id"]), int(comp.get("qty", 1))),
            )

    con.execute("INSERT OR REPLACE INTO catalog_info (key, value) VALUES ('source', ?)", (f"seed:{seed_path.name}",))
    return counts


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, default=DEFAULT_DB, help="SQLite file to create")
    parser.add_argument("--seed", type=Path, default=DEFAULT_SEED, help="Seed JSON file")
    parser.add_argument("--force", action="store_true", help="Delete and rebuild an existing database")
    args = parser.parse_args()

    if args.out.exists():
        if not args.force:
            print(f"{args.out} already exists. Use --force to rebuild it from the sample seed.")
            return 0
        args.out.unlink()

    args.out.parent.mkdir(parents=True, exist_ok=True)
    con = sqlite3.connect(args.out)
    try:
        apply_schema(con)
        counts = load_seed_json(con, args.seed)
        con.commit()
    finally:
        con.close()

    summary = ", ".join(f"{value} {key}" for key, value in counts.items())
    print(f"Created {args.out} with {summary}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
