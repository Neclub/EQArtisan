// Command-line check of the parser, database and planner against real
// EverQuest output files.
//
//   eq_verify --db data/eq_tradeskills.db --dir <folder with dumps> --character Name_server

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "core/Currency.hpp"
#include "core/TextUtil.hpp"
#include "core/ZoneRoutes.hpp"
#include "db/DatabaseManager.hpp"
#include "logic/RecipeEngine.hpp"
#include "parsers/EQFileParser.hpp"

namespace {

int g_failures = 0;

void Check(bool ok, const std::string& what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) {
        ++g_failures;
    }
}

int CountNonEmptyLines(const std::filesystem::path& path) {
    std::ifstream in(path);
    std::string line;
    int count = 0;
    while (std::getline(in, line)) {
        if (line.find_first_not_of(" \t\r") != std::string::npos) {
            ++count;
        }
    }
    return count;
}

} // namespace

int main(int argc, char** argv) {
    std::filesystem::path dbPath = "data/eq_tradeskills.db";
    std::filesystem::path dir;
    std::string character;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (std::strcmp(argv[i], "--db") == 0) {
            dbPath = argv[i + 1];
        } else if (std::strcmp(argv[i], "--dir") == 0) {
            dir = argv[i + 1];
        } else if (std::strcmp(argv[i], "--character") == 0) {
            character = argv[i + 1];
        }
    }
    if (dir.empty() || character.empty()) {
        std::printf("Usage: eq_verify --db <db> --dir <dump folder> --character <Name_server>\n");
        return 2;
    }

    Check(eq::ContainsCaseInsensitive("Velium Bar", "velium"), "ContainsCaseInsensitive matches mixed case");
    Check(eq::ContainsCaseInsensitive("Velium Bar", ""), "ContainsCaseInsensitive treats an empty needle as a match");
    Check(!eq::ContainsCaseInsensitive("Velium Bar", "steel"), "ContainsCaseInsensitive rejects a missing word");
    Check(eq::IsSafeCharacterName("Sample_test"), "a normal character name is safe");
    Check(eq::IsSafeCharacterName("Deflub_bristle"), "an underscore in a character name is safe");
    Check(!eq::IsSafeCharacterName(""), "an empty character name is not safe");
    Check(!eq::IsSafeCharacterName(".."), "a parent-folder character name is not safe");
    Check(!eq::IsSafeCharacterName("foo/../bar"), "a character name with a slash is not safe");
    Check(!eq::IsSafeCharacterName("foo\\bar"), "a character name with a backslash is not safe");

    // Currency math.
    Check(eq::FormatCopper(12345) == "12pp 3gp 4sp 5cp", "FormatCopper(12345) = 12pp 3gp 4sp 5cp");
    Check(eq::FormatCopper(0) == "0cp", "FormatCopper(0) = 0cp");
    Check(eq::ToCopper(1, 2, 3, 4) == 1234, "ToCopper(1,2,3,4) = 1234");

    // Progress formulas from System.md.
    eq::Tradeskill baking{5, "Baking", 300, 350, 14, false};
    const eq::SkillProgress p28 = eq::ComputeProgress(baking, 28);
    Check(p28.postCapPoints == 2 && p28.effectiveSkill == 302 && p28.recipesToNextPoint == 14 &&
              p28.recipesToMaxCap == 670,
          "Baking with 28 known = 302, 14 to next point, 670 to max");
    const eq::SkillProgress pMax = eq::ComputeProgress(baking, 800);
    Check(pMax.postCapPoints == 50 && pMax.isMaxed && pMax.recipesToNextPoint == 0 && pMax.recipesToMaxCap == 0,
          "Baking with 800 known is capped at 350");
    Check(eq::ComputeProgress(baking, 698).isMaxed && eq::ComputeProgress(baking, 697).postCapPoints == 49,
          "Baking reaches 350 at exactly 698 known");
    eq::Tradeskill fishing{1, "Fishing", 200, 250, 2, false};
    Check(eq::ComputeProgress(fishing, 3).effectiveSkill == 201, "Fishing with 3 known = 201");
    Check(eq::ComputeProgress(fishing, 122).isMaxed && eq::ComputeProgress(fishing, 121).postCapPoints == 49,
          "Fishing reaches 250 at exactly 122 known");
    eq::Tradeskill research{12, "Research", 300, 350, 51, false};
    Check(eq::ComputeProgress(research, 2570).isMaxed && eq::ComputeProgress(research, 2569).postCapPoints == 49,
          "Research reaches 350 at exactly 2570 known");

    // Front-loaded skills, checked against in-game skill on a live character.
    eq::Tradeskill smithing{9, "Blacksmithing", 300, 350, 39, false};
    eq::Tradeskill pottery{10, "Pottery", 300, 350, 40, false};
    eq::Tradeskill tailoringSkill{11, "Tailoring", 300, 350, 42, false};
    Check(eq::ComputeProgress(smithing, 833).effectiveSkill == 311, "Blacksmithing with 833 known = 311");
    Check(eq::ComputeProgress(pottery, 1229).effectiveSkill == 312, "Pottery with 1229 known = 312");
    Check(eq::ComputeProgress(tailoringSkill, 1451).effectiveSkill == 312, "Tailoring with 1451 known = 312");
    // Read after scribing books (Deflub, 2026-12-20): the game printed one skill-up for each.
    Check(eq::ComputeProgress(tailoringSkill, 1514).effectiveSkill == 313, "Tailoring with 1514 known = 313");
    Check(eq::ComputeProgress(pottery, 1255).effectiveSkill == 313, "Pottery with 1255 known = 313");
    const eq::SkillProgress smithMax = eq::ComputeProgress(smithing, 1939);
    Check(smithMax.isMaxed && smithMax.recipesToMaxCap == 0 && eq::ComputeProgress(smithing, 1938).postCapPoints == 49,
          "Blacksmithing reaches 350 at exactly 1939 known");
    Check(eq::ComputeProgress(smithing, 0).effectiveSkill == 300 && eq::RecipesForPoints(smithing, 1) > 0,
          "Blacksmithing with 0 known = 300");

    // In-game skill checks.
    const eq::KnownRange baking327 = eq::KnownRangeForSkill(baking, 327);
    Check(baking327.min == 377 && baking327.max == 390 && eq::ComputeProgress(baking, 377).effectiveSkill == 327 &&
              eq::ComputeProgress(baking, 390).effectiveSkill == 327 && eq::ComputeProgress(baking, 391).effectiveSkill == 328,
          "Baking 327 is 377-390 known recipes");
    const eq::KnownRange bakingMax = eq::KnownRangeForSkill(baking, 350);
    const eq::KnownRange bakingLow = eq::KnownRangeForSkill(baking, 299);
    Check(bakingMax.min == 698 && bakingMax.max == -1 && bakingLow.min > bakingLow.max,
          "Baking 350 is 698+ known; 299 has no range");
    std::vector<eq::SkillReading> readings;
    eq::RecordSkillReading(readings, {"A_s", "Baking", 327, 380, 1, false});
    eq::RecordSkillReading(readings, {"A_s", "Baking", 328, 380, 2, true});
    eq::RecordSkillReading(readings, {"A_s", "Baking", 328, 391, 3, true});
    Check(readings.size() == 2 && readings[0].actual == 328 && readings[0].when == 2 && readings[1].known == 391,
          "A new skill reading replaces one for the same character, skill and recipe count");
    eq::RecordSkillReading(readings, {"A_s", "Baking", 330, 391, 4, true, true});
    eq::RecordSkillReading(readings, {"A_s", "Baking", 331, 391, 5, true, true});
    Check(readings.size() == 3 && readings.back().actual == 331 && readings[1].known == 391 && !readings[1].pending,
          "A pending log reading replaces older pending ones for the skill but not confirmed ones");
    readings.clear();
    for (int i = 0; i < static_cast<int>(eq::kMaxSkillReadings) + 10; ++i) {
        eq::RecordSkillReading(readings, {"A_s", "Pottery", 310, i, i, true});
    }
    Check(readings.size() == eq::kMaxSkillReadings && readings.back().known == static_cast<int>(eq::kMaxSkillReadings) + 9,
          "Skill readings keep only the newest entries");

    // Settings file: safe saving and recovery from a damaged file.
    {
        namespace fs = std::filesystem;
        const fs::path cfgDir = fs::temp_directory_path() / "eq_verify_config";
        std::error_code ec;
        fs::remove_all(cfgDir, ec);
        fs::create_directories(cfgDir, ec);
        const fs::path cfgPath = cfgDir / "eq_artisan_tracker.json";
        const auto writeText = [](const fs::path& path, const std::string& text) {
            std::ofstream out(path, std::ios::trunc);
            out << text;
        };

        eq::AppConfig first;
        first.minTrivial = 42;
        first.queuedRecipes = {1, 2};
        first.showRecipeResults = true;
        eq::AppConfig missing;
        Check(missing.Load(cfgPath) == eq::AppConfig::LoadResult::Missing && first.Save(cfgPath),
              "Config: a missing file reports Missing; first save succeeds");
        eq::AppConfig roundTrip;
        Check(roundTrip.Load(cfgPath) == eq::AppConfig::LoadResult::Ok && roundTrip.minTrivial == 42 &&
                  roundTrip.queuedRecipes.size() == 2 && roundTrip.showRecipeResults &&
                  !fs::exists(cfgPath.string() + ".tmp"),
              "Config: save and load round trip, no temp file left behind");
        Check(!eq::AppConfig{}.showRecipeResults, "Config: Recipes finished-item cards start off");

        eq::AppConfig second = first;
        second.minTrivial = 77;
        second.Save(cfgPath);
        eq::AppConfig backup;
        Check(backup.Load(eq::AppConfig::BackupPath(cfgPath)) == eq::AppConfig::LoadResult::Ok &&
                  backup.minTrivial == 42,
              "Config: saving keeps the previous file as .bak");

        const std::string full = second.Serialize();
        writeText(cfgPath, full.substr(0, full.size() / 2));
        eq::AppConfig truncated;
        truncated.minTrivial = 5;
        Check(truncated.Load(cfgPath) == eq::AppConfig::LoadResult::Unreadable && truncated.minTrivial == 5,
              "Config: a truncated file is Unreadable and leaves settings unchanged");
        eq::AppConfig recovered;
        const std::string note = eq::LoadConfigWithRecovery(recovered, cfgPath);
        Check(!note.empty() && recovered.minTrivial == 42 && fs::exists(eq::AppConfig::CorruptPath(cfgPath)) &&
                  !fs::exists(cfgPath),
              "Config: a damaged file is kept as .corrupt.json and the .bak copy is restored");

        writeText(cfgPath, R"({"minTrivial": "abc", "queuedRecipes": ["x"]})");
        bool threw = false;
        eq::AppConfig wrongType;
        eq::AppConfig::LoadResult wrongResult = eq::AppConfig::LoadResult::Ok;
        try {
            wrongResult = wrongType.Load(cfgPath);
        } catch (...) {
            threw = true;
        }
        Check(!threw && wrongResult == eq::AppConfig::LoadResult::Unreadable && wrongType.minTrivial == 0,
              "Config: a wrong-typed value does not throw and leaves settings unchanged");

        fs::remove(eq::AppConfig::BackupPath(cfgPath), ec);
        eq::AppConfig noBackup;
        noBackup.minTrivial = 9;
        const std::string defaultsNote = eq::LoadConfigWithRecovery(noBackup, cfgPath);
        Check(defaultsNote.find("default") != std::string::npos && noBackup.minTrivial == 0,
              "Config: with no usable backup, defaults are used");

        writeText(cfgPath, R"({
            "character": "Alpha_test",
            "isShaman": true,
            "race": "HUM",
            "canCastEnchant": true,
            "queuedRecipes": [11, 12],
            "craftQueue": [[21, 4]],
            "userSkippedRecipes": [31],
            "extraInventoryCharacters": ["Alt_test"]
        })");
        eq::AppConfig migrated;
        Check(migrated.Load(cfgPath) == eq::AppConfig::LoadResult::Ok && migrated.isShaman && migrated.race == "HUM" &&
                  migrated.canCastEnchant && migrated.queuedRecipes == std::set<int>{11, 12} &&
                  migrated.craftQueue[21] == 4 && migrated.userSkippedRecipes.count(31) &&
                  migrated.extraInventoryCharacters.count("Alt_test") &&
                  migrated.characterProfiles.count("Alpha_test") &&
                  migrated.characterProfiles["Alpha_test"].isShaman,
              "Config: a legacy file seeds the current character profile");

        migrated.SwitchCharacterProfile("Beta_test");
        Check(migrated.character == "Beta_test" && !migrated.isShaman && migrated.race.empty() &&
                  migrated.queuedRecipes.empty() && migrated.craftQueue.empty() && migrated.userSkippedRecipes.empty(),
              "Config: switching to a new character starts with an empty profile");
        migrated.isRogue = true;
        migrated.race = "IKS";
        migrated.queuedRecipes = {41};
        migrated.craftQueue[51] = 8;
        migrated.userSkippedRecipes.insert(61);
        migrated.extraInventoryCharacters.insert("BetaAlt_test");
        migrated.SwitchCharacterProfile("Alpha_test");
        Check(migrated.character == "Alpha_test" && migrated.isShaman && !migrated.isRogue && migrated.race == "HUM" &&
                  migrated.queuedRecipes == std::set<int>{11, 12} && migrated.craftQueue[21] == 4 &&
                  migrated.userSkippedRecipes.count(31) && migrated.extraInventoryCharacters.count("Alt_test"),
              "Config: switching back restores the first character profile");
        Check(migrated.Save(cfgPath), "Config: per-character profiles save");
        eq::AppConfig reloaded;
        Check(reloaded.Load(cfgPath) == eq::AppConfig::LoadResult::Ok && reloaded.character == "Alpha_test" &&
                  reloaded.isShaman && reloaded.craftQueue[21] == 4 &&
                  reloaded.characterProfiles.count("Beta_test") && reloaded.characterProfiles["Beta_test"].isRogue &&
                  reloaded.characterProfiles["Beta_test"].craftQueue[51] == 8,
              "Config: per-character profiles round-trip through save and load");
        reloaded.SwitchCharacterProfile("Beta_test");
        Check(reloaded.isRogue && reloaded.race == "IKS" && reloaded.queuedRecipes.count(41) &&
                  reloaded.craftQueue[51] == 8 && reloaded.userSkippedRecipes.count(61),
              "Config: a reloaded second character restores its own profile");
        fs::remove_all(cfgDir, ec);
    }

    // Database.
    eq::DatabaseManager db;
    const bool opened = db.Open(dbPath);
    Check(opened, "Open database " + dbPath.string() + (opened ? "" : ": " + db.LastError()));
    if (!opened) {
        return 1;
    }
    eq::Catalog catalog;
    const bool loaded = db.LoadCatalog(catalog);
    Check(loaded, "Load catalog (" + catalog.source + ")");
    std::printf("      %zu recipes, %zu items, %zu vendors\n", catalog.recipes.size(), catalog.items.size(),
                catalog.vendors.size());
    Check(catalog.tradeskills.size() == 12, "12 tradeskills seeded");
    {
        const auto part = [&](int recipeId, int itemId) -> const eq::RecipeComponent* {
            const auto r = catalog.recipes.find(recipeId);
            if (r == catalog.recipes.end()) return nullptr;
            for (const auto& c : r->second.components) {
                if (c.itemId == itemId) return &c;
            }
            return nullptr;
        };
        const auto yieldOf = [&](int recipeId) {
            const auto r = catalog.recipes.find(recipeId);
            return r == catalog.recipes.end() ? 0 : r->second.outputQuantity;
        };
        Check(yieldOf(33173) == 40 && yieldOf(33181) == 30 && yieldOf(13452) == 10,
              "EQ Traders fixes: Arcane Thickener makes 40, Invigorating 30, Silvered Shuriken 10");
        const auto* stone = part(1964, 12056);
        const auto* spoon = part(10089, 37978);
        Check(stone && !stone->isReturned && spoon && spoon->isReturned,
              "EQ Traders fixes: Sharpening Stone is used up, Absinthe Spoon is returned");
        const auto* casings = part(65787, 62493);
        Check(casings && casings->quantity == 5 && part(65788, 62499) && part(16249, 44779) &&
                  catalog.recipes.contains(11054) && !catalog.recipes.contains(800081885),
              "EQ Traders fixes: Mana Battery casings, Shissar IV venom, real Unspoken Odds recipe id");
        const auto studs = catalog.recipes.find(13800);
        Check(studs != catalog.recipes.end() && studs->second.recipeBook.empty() && studs->second.scribeItemId == 0,
              "Vanadium Studs is not tied to the Stalwart Weapon Smithing book (the website note is wrong)");
        const auto bag = catalog.recipes.find(7813);
        Check(bag != catalog.recipes.end() &&
                  bag->second.recipeBook == "PoK_Scribe Zikett_Guide to Transcendent Bags" &&
                  bag->second.scribeItemId == 135885,
              "Unexpanded Tailored Transcendent Bag is taught by Guide to Transcendent Bags");
        const auto cutter = catalog.recipes.find(1014);
        const auto seal = catalog.recipes.find(79262);
        const auto shield = catalog.recipes.find(27650);
        const auto buckler = catalog.recipes.find(27651);
        Check(cutter != catalog.recipes.end() && cutter->second.name == "Unfired Cutter (Animal)" &&
                  seal != catalog.recipes.end() && seal->second.name == "Veiled Legging Seal" &&
                  shield != catalog.recipes.end() && shield->second.name == "Faded Bloodied Luclinite Spiked Shield" &&
                  shield->second.outputItemId == 166272 &&
                  buckler != catalog.recipes.end() && buckler->second.name == "Faded Bloodied Luclinite Buckler" &&
                  buckler->second.outputItemId == 166273,
              "EQ Traders fixes: learned recipe names and swapped Buckler/Spiked Shield ids");
        int sealsBookTailoring = 0;
        for (const auto& [id, recipe] : catalog.recipes) {
            if (recipe.recipeBook == "PoK_Scribe Zikett_Improved Ethernere Seals" && recipe.tradeskillId != 10) {
                ++sealsBookTailoring;
            }
        }
        Check(sealsBookTailoring == 0,
              "Improved Ethernere Seals lists only Pottery recipes (" + std::to_string(sealsBookTailoring) +
                  " from other skills)");
    }

    // Character dumps.
    const auto characters = eq::EQFileParser::FindCharacters(dir);
    Check(std::find(characters.begin(), characters.end(), character) != characters.end(),
          "Found character " + character + " in " + dir.string());
    const eq::CharacterState state = eq::EQFileParser::LoadCharacter(dir, character);
    for (const auto& dump : eq::EQFileParser::FindRecipeDumps(dir, character)) {
        const auto it = state.learnedBySkill.find(dump.canonicalSkillName);
        const int parsed = it == state.learnedBySkill.end() ? 0 : static_cast<int>(it->second.size());
        Check(parsed == CountNonEmptyLines(dump.path),
              dump.dumpSkillName + " -> " + dump.canonicalSkillName + ": parsed " + std::to_string(parsed) +
                  " learned recipes");
    }
    Check(state.hasInventory && !state.inventory.empty(),
          "Inventory parsed: " + std::to_string(state.inventory.size()) + " stacks");
    bool heldFound = false;
    bool depotFound = false;
    bool sharedFound = false;
    for (const auto& entry : state.inventory) {
        heldFound |= entry.location == "Held";
        depotFound |= entry.bucket == eq::InventoryBucket::Depot;
        sharedFound |= entry.bucket == eq::InventoryBucket::SharedBank;
    }
    Check(!heldFound, "Held (cursor) items are excluded");
    Check(depotFound && sharedFound, "Personal Depot and Shared Bank items are found");
    const bool wornAugmentFound = std::any_of(state.inventory.begin(), state.inventory.end(), [](const auto& e) {
        return e.location.find("-Slot") != std::string::npos && e.location.rfind("General", 0) != 0 &&
               e.location.rfind("Bank", 0) != 0 && e.location.rfind("SharedBank", 0) != 0;
    });
    Check(!wornAugmentFound, "Augments socketed in worn gear are not counted as materials");

    using Parser = eq::EQFileParser;
    Check(Parser::ClassifyLocation("Charm") == eq::InventoryBucket::Inventory &&
              !Parser::ClassifyLocation("Charm-Slot2") && !Parser::ClassifyLocation("Head-Slot1"),
          "Worn item counts, its augment slots do not");
    Check(Parser::ClassifyLocation("General 3-Slot7") == eq::InventoryBucket::Inventory &&
              Parser::ClassifyLocation("General 3-Slot7-Slot2") == eq::InventoryBucket::Inventory,
          "Bag slots count as inventory");
    Check(Parser::ClassifyLocation("Hoard 1") == eq::InventoryBucket::Hoard &&
              Parser::ClassifyLocation("Hoard12-Slot3") == eq::InventoryBucket::Hoard,
          "Dragon's Hoard gets its own bucket");
    Check(!Parser::ClassifyLocation("Collection-Depot") && !Parser::ClassifyLocation("Held"),
          "Collection Depot and cursor items are skipped");
    const auto hammer = state.holdingsById.find(95056);
    Check(hammer != state.holdingsById.end() && hammer->second.keyring == 1,
          "Equipment keyring tool (Blacksmith's Adamantine Hammer) is counted");

    // Real guild bank dump: only Public / Public If Usable / this character's own items can be taken.
    if (std::filesystem::is_regular_file(Parser::GuildBankPath(dir, character))) {
        std::ifstream in(Parser::GuildBankPath(dir, character));
        std::string line;
        std::getline(in, line);
        const auto header = eq::SplitTabs(line);
        const auto column = [&](const char* name) {
            return static_cast<size_t>(std::find(header.begin(), header.end(), name) - header.begin());
        };
        const size_t permissionCol = column("Permission");
        const size_t countCol = column("Count");
        long long usableUnits = 0;
        long long allUnits = 0;
        while (std::getline(in, line)) {
            const auto parts = eq::SplitTabs(line);
            if (parts.size() <= std::max(permissionCol, countCol)) {
                continue;
            }
            const int count = eq::ParseIntOr(parts[countCol], 1);
            const std::string permission = eq::Trim(parts[permissionCol]);
            allUnits += count;
            if (permission == "Public" || permission == "Public If Usable") {
                usableUnits += count;
            }
        }
        long long parsedUnits = 0;
        for (const auto& entry : Parser::ParseGuildBankDump(Parser::GuildBankPath(dir, character), character)) {
            parsedUnits += entry.count;
        }
        Check(state.hasGuildBank && parsedUnits == usableUnits && usableUnits > 0 && usableUnits < allUnits,
              "Guild bank: " + std::to_string(usableUnits) + " of " + std::to_string(allUnits) +
                  " units can be withdrawn (View Only and other people's items skipped)");
    }

    // Real estate dumps from any character on this server (e.g. Bigstomp_bristle for Deflub_bristle).
    for (const auto& owner : Parser::FindRealEstateCharacters(dir, character)) {
        std::ifstream in(Parser::RealEstatePath(dir, owner));
        std::string line;
        std::getline(in, line);
        const auto header = eq::SplitTabs(line);
        const auto column = [&](const char* name) {
            return static_cast<size_t>(std::find(header.begin(), header.end(), name) - header.begin());
        };
        const size_t statusCol = column("Status");
        const size_t countCol = column("Count");
        long long stored = 0;
        long long placedRows = 0;
        while (std::getline(in, line)) {
            const auto parts = eq::SplitTabs(line);
            if (parts.size() <= std::max(statusCol, countCol)) {
                continue;
            }
            if (eq::Trim(parts[statusCol]) == "Stored") {
                stored += eq::ParseIntOr(parts[countCol], 1);
            } else {
                ++placedRows;
            }
        }
        long long parsedUnits = 0;
        for (const auto& entry : Parser::ParseRealEstateDump(Parser::RealEstatePath(dir, owner))) {
            parsedUnits += entry.count;
        }
        Check(state.hasRealEstate && parsedUnits == stored && stored > 0,
              owner + " real estate: " + std::to_string(stored) + " stored units count, " +
                  std::to_string(placedRows) + " placed rows skipped");
    }

    // Engine.
    eq::RecipeEngine engine;
    engine.SetCatalog(&catalog);
    engine.SetCharacter(&state);
    eq::AppConfig cfg;
    cfg.appMode = eq::AppMode::Prize; // The checks below cover AP mode; Crafting mode is the app's default.

    std::printf("\nProgress for %s:\n", character.c_str());
    for (const auto& skill : catalog.tradeskills) {
        const eq::SkillProgress p = engine.Progress(skill.id);
        std::printf("  %-14s known %5d  skill %3d/%d  +%2d pts  next point in %3d  catalog unknown %5d\n",
                    skill.name.c_str(), p.knownCount, p.effectiveSkill, skill.maxCap, p.postCapPoints,
                    p.recipesToNextPoint, p.catalogUnknown);
    }
    cfg.isShaman = cfg.isRogue = cfg.isGnome = true;
    const int prize = engine.ArtisanPrizePoints(cfg);
    std::printf("  Artisan's Prize: %d / %d\n\n", prize, eq::kArtisanPrizeCap);

    const eq::Tradeskill* tailoring = catalog.FindTradeskillByName("Tailoring");
    const auto tailoringLearned = state.learnedBySkill.find("Tailoring");
    if (tailoring && tailoringLearned != state.learnedBySkill.end()) {
        const int known = engine.Progress(tailoring->id).knownCount;
        Check(known >= static_cast<int>(tailoringLearned->second.size()) - 5,
              "Tailoring counts cultural recipes (" + std::to_string(known) + " of " +
                  std::to_string(tailoringLearned->second.size()) + " learned)");
    }
    if (tailoring) {
        const auto raceRows = [&](const std::string& race, const std::string& reqRace) {
            eq::AppConfig raceCfg = cfg;
            raceCfg.race = race;
            raceCfg.isGnome = race.empty() || race == "GNM";
            int n = 0;
            for (const auto& row : engine.UnknownRecipes(tailoring->id, raceCfg)) {
                n += row.recipe->reqRace == reqRace ? 1 : 0;
            }
            return n;
        };
        const int iksarAnyRace = raceRows("", "IKS");
        const int elfAnyRace = raceRows("", "DEF");
        Check(iksarAnyRace > 0 && elfAnyRace > 0 && raceRows("IKS", "IKS") == iksarAnyRace &&
                  raceRows("IKS", "DEF") == 0 && raceRows("GNM", "IKS") == 0,
              "Race setting: Iksar sees the " + std::to_string(iksarAnyRace) +
                  " unknown Iksar robes and no Dark Elf ones; Not set shows every race");
    }
    {
        std::vector<int> forge;
        std::vector<int> kiln;
        for (const auto& [id, r] : catalog.recipes) {
            if (id > 0 && r.HasComponentData() && r.countsToward350) {
                if (r.container == "Forge" && forge.size() < 3) {
                    forge.push_back(id);
                } else if (r.container == "Kiln" && kiln.size() < 3) {
                    kiln.push_back(id);
                }
            }
        }
        const std::vector<int> mixed = {kiln[0], forge[0], kiln[1], forge[1], kiln[2], forge[2]};
        const std::vector<int> grouped = engine.OrderByContainer(mixed);
        const std::vector<int> expectGrouped = {forge[0], forge[1], forge[2], kiln[0], kiln[1], kiln[2]};
        const eq::Plan before = engine.BuildPlan(mixed, cfg);
        const eq::Plan after = engine.BuildPlan(grouped, cfg);
        Check(grouped == expectGrouped && before.totalCostCp == after.totalCostCp,
              "Group by container: Forge recipes then Kiln recipes, same plan cost");

        // A recipe whose component a queued recipe at a later-sorting station makes.
        int parent = 0;
        int maker = 0;
        for (const auto& [id, r] : catalog.recipes) {
            for (const auto& comp : r.components) {
                if (comp.subRecipeId <= 0 || comp.subRecipeId == id) {
                    continue;
                }
                const auto sub = catalog.recipes.find(comp.subRecipeId);
                if (sub != catalog.recipes.end() && !r.container.empty() &&
                    eq::RecipeEngine::StationName(r) < eq::RecipeEngine::StationName(sub->second)) {
                    parent = id;
                    maker = comp.subRecipeId;
                    break;
                }
            }
            if (parent != 0) {
                break;
            }
        }
        {
            const eq::Recipe& multi =
                std::find_if(catalog.recipes.begin(), catalog.recipes.end(), [](const auto& e) {
                    return e.first > 0 && e.second.outputQuantity > 1;
                })->second;
            const std::vector<int> saved = {forge[0], multi.id, kiln[0]};
            const eq::RecipeEngine::Quantities wanted = {{multi.id, multi.outputQuantity * 3}};
            const std::string csv = engine.QueueCsv(saved, wanted);
            const eq::QueueImport back = engine.ParseQueueCsv(csv);
            const bool roundTrip = back.unmatched.empty() && back.rows.size() == 3 && back.rows[0].first == forge[0] &&
                                   back.rows[0].second == 1 && back.rows[1].first == multi.id &&
                                   back.rows[1].second == 3 && back.rows[2].first == kiln[0];
            Check(csv.starts_with("Runs,RecipeID,Recipe\n") && roundTrip,
                  "Saved queue CSV loads back the same recipes and runs (3 runs of " + multi.name + ")");

            const eq::Recipe& byName = catalog.recipes.at(kiln[1]);
            const std::string shareCraft = "Recipe,RecipeID,Runs\n\"" + byName.name + "\",,2\n" +
                                           "\"Not a recipe, at all\",999999999,1\n" +
                                           catalog.recipes.at(forge[1]).name + "," + std::to_string(forge[1]) + ",x\n";
            const eq::QueueImport sc = engine.ParseQueueCsv(shareCraft);
            Check(sc.rows.size() == 2 && sc.rows[0].second == 2 && catalog.recipes.at(sc.rows[0].first).name == byName.name &&
                      sc.rows[1] == std::make_pair(forge[1], 1) && sc.unmatched.size() == 1,
                  "Queue CSV: header in any order, match by name, bad runs = 1, unknown rows reported");
        }
        const std::vector<int> deps = engine.OrderByContainer({parent, maker});
        Check(parent != 0 && deps == std::vector<int>{maker, parent},
              "Group by container keeps a recipe after the queued recipe that makes its component (" +
                  std::to_string(maker) + " before " + std::to_string(parent) + ")");
    }

    const eq::Tradeskill* bakingSkill = catalog.FindTradeskillByName("Baking");
    Check(bakingSkill != nullptr, "Baking exists in catalog");
    if (bakingSkill) {
        const auto unknown = engine.UnknownRecipes(bakingSkill->id, cfg);
        const auto progress = engine.Progress(bakingSkill->id);
        Check(!unknown.empty() && static_cast<int>(unknown.size()) <= progress.catalogUnknown,
              "Baking unknown list: " + std::to_string(unknown.size()) + " rows (catalog unknown " +
                  std::to_string(progress.catalogUnknown) + ")");
        bool anyKnownInUnknown = false;
        for (const auto& row : unknown) {
            anyKnownInUnknown |= engine.IsKnown(row.recipe->id);
        }
        Check(!anyKnownInUnknown, "No learned recipe appears in the unknown list");

        const bool noBlankExpansion = std::none_of(catalog.recipes.begin(), catalog.recipes.end(),
                                                   [](const auto& entry) { return entry.second.expansion.empty(); });
        const auto expansions = engine.Expansions();
        eq::AppConfig notSetOnly = cfg;
        notSetOnly.expansionFilter = eq::kExpansionNotSet;
        const auto notSetRows = engine.UnknownRecipes(bakingSkill->id, notSetOnly);
        const bool allNotSet = std::all_of(notSetRows.begin(), notSetRows.end(), [](const auto& row) {
            return row.recipe->expansion == eq::kExpansionNotSet;
        });
        Check(noBlankExpansion && !expansions.empty() && expansions.back() == eq::kExpansionNotSet &&
                  !notSetRows.empty() && allNotSet,
              "Recipes with no expansion are filterable as 'Not set' (" + std::to_string(notSetRows.size()) +
                  " Baking rows)");

        const auto next = engine.SelectNextSkillPoint(bakingSkill->id, cfg);
        Check(static_cast<int>(next.size()) == progress.recipesToNextPoint,
              "+1 skill point picks " + std::to_string(next.size()) + " recipes (needs " +
                  std::to_string(progress.recipesToNextPoint) + ")");
        const eq::Plan plan = engine.BuildPlan(next, cfg);
        std::int64_t sum = 0;
        for (const auto& s : plan.shopping) {
            sum += s.totalCp;
        }
        Check(sum == plan.totalCostCp, "Shopping total = sum of lines (" + eq::FormatCopper(plan.totalCostCp) + ")");
        std::printf("      shopping %zu, bank %zu, depot %zu, missing %zu, sub-combines %zu\n", plan.shopping.size(),
                    plan.bank.size(), plan.depot.size(), plan.missing.size(), plan.subCombines.size());

        eq::AppConfig noReserve = cfg;
        noReserve.batchReservation = false;
        const eq::Plan loose = engine.BuildPlan(next, noReserve);
        Check(loose.totalCostCp <= plan.totalCostCp, "Batch reservation never lowers the shopping cost");

        eq::AppConfig recursive = cfg;
        recursive.subCombineMode = eq::SubCombineMode::Recursive;
        const eq::Plan deep = engine.BuildPlan(next, recursive);
        Check(deep.recipeIds.size() == next.size() && deep.totalCostCp >= plan.totalCostCp,
              "Recursive plan covers the same recipes (" + std::to_string(deep.subCombines.size()) +
                  " sub-combines, " + std::to_string(deep.missing.size()) + " missing)");

        std::int64_t guideCost = 0;
        for (const auto& guide : engine.BuildCraftGuides(next, cfg)) {
            guideCost += guide.buyCostCp;
        }
        Check(guideCost == deep.totalCostCp,
              "Crafting guides cost the same as the recursive plan (" + eq::FormatCopper(guideCost) + ")");
    }

    // Voidstone Transmogrifant Patch needs Voidstone Infusion sub-combines.
    const auto patch = catalog.recipes.find(41105);
    if (patch != catalog.recipes.end() && !engine.IsKnown(patch->first)) {
        const auto guides = engine.BuildCraftGuides({patch->first}, cfg);
        const bool shaped = guides.size() == 1 && guides[0].steps.size() > 1 &&
                            guides[0].steps.back().recipe->id == patch->first;
        Check(shaped, "Voidstone guide has sub-combine steps and ends with the patch itself");
        bool everyStepNeeded = shaped;
        for (size_t i = 0; shaped && i + 1 < guides[0].steps.size(); ++i) {
            const int stepId = guides[0].steps[i].recipe->id;
            bool used = false;
            for (const auto& later : guides[0].steps) {
                for (const auto& part : later.parts) {
                    used |= part.craftRecipeId == stepId && part.toCraft > 0;
                }
            }
            everyStepNeeded &= used;
        }
        Check(everyStepNeeded, "Every sub-combine step in the guide is something that has to be crafted (" +
                                   std::to_string(shaped ? guides[0].steps.size() : 0) + " steps)");

        // Voidstone Infused Chainmail Links is one of those sub-combines.
        if (catalog.recipes.count(41102) && !engine.IsKnown(41102)) {
            const eq::QueueGuides queue = engine.BuildQueueGuides({patch->first, 41102}, cfg);
            Check(queue.pages.size() == 1 && queue.pages[0].recipe->id == patch->first &&
                      queue.learnedInSteps.count(41102) == 1,
                  "A queued sub-combine of another queued recipe gets no page of its own");
        }
    }

    const eq::BookNeed parsed = eq::ParseBookSource("PoK_Scribe Zikett_Magical Treats");
    Check(parsed.zone == "PoK" && parsed.vendor == "Scribe Zikett" && parsed.title == "Magical Treats",
          "Book source splits into zone, vendor and title");
    Check(eq::ZamItemSearchUrl("Voidstone Crystal") ==
              "https://everquest.allakhazam.com/search.html?q=Voidstone+Crystal" &&
              eq::ZamItemSearchUrl("Spider`s Silk") ==
                  "https://everquest.allakhazam.com/search.html?q=Spider%27s+Silk",
          "ZAM item link encodes spaces and backticks");
    Check(eq::ZamItemUrl("Dusty Marrow", 34891, 68302) == "https://everquest.allakhazam.com/db/item.html?item=68302" &&
              eq::ZamItemUrl("Dusty Marrow", 34891, -34891) == "https://lucy.allakhazam.com/item.html?id=34891" &&
              eq::ZamItemUrl("Dusty Marrow", 174096, 0) == "https://everquest.allakhazam.com/search.html?q=Dusty+Marrow",
          "ZAM item URL prefers direct ZAM id, then verified Lucy id, then search");

    {
        const auto found = engine.SearchItems("Nascent Arm", 200);
        const auto reordered = engine.SearchItems("  armor   NASCENT arms ", 200);
        const bool hasArmor = std::any_of(found.begin(), found.end(),
                                          [](const eq::Item* i) { return i->id == 170344; });
        Check(hasArmor && !reordered.empty() && reordered.front()->id == 170344,
              "Item lookup finds crafted-only items by any word order");
        const bool noMidWord = std::none_of(found.begin(), found.end(), [](const eq::Item* i) {
            return i->name.find("Harmony") != std::string::npos;
        });
        Check(noMidWord, "Item lookup matches word starts, so \"arm\" skips \"Harmony\"");
        Check(engine.RecipesMaking(170344).size() == 2, "Nascent Arms Armor is made by 2 recipes");
    }
    {
        const auto books = engine.MissingBooks(cfg);
        const bool allUnknown = std::all_of(books.begin(), books.end(), [&](const eq::MissingBook& b) {
            return !b.book.recipeIds.empty() &&
                   std::none_of(b.book.recipeIds.begin(), b.book.recipeIds.end(),
                                [&](int id) { return engine.IsKnown(id); });
        });
        const bool priced = std::any_of(books.begin(), books.end(),
                                        [](const eq::MissingBook& b) { return b.itemId != 0 && b.priceCp > 0; });
        const bool allPriced = std::all_of(books.begin(), books.end(),
                                           [](const eq::MissingBook& b) { return b.itemId != 0 && b.priceCp > 0; });
        std::printf("       %zu missing books\n", books.size());
        Check(!books.empty() && allUnknown && priced, "Missing books list only unlearned recipes and finds prices");
        Check(allPriced, "Every missing book has an item id and a vendor price");
        const bool allLocated = std::all_of(books.begin(), books.end(),
                                            [](const eq::MissingBook& b) { return !b.book.loc.empty(); });
        Check(allLocated, "Every missing book vendor has a /waypoint location");
    }
    {
        const auto tools = engine.Tools(0, cfg);
        std::printf("       %zu tools\n", tools.size());
        const bool mostUsedFirst = std::is_sorted(tools.begin(), tools.end(), [](const auto& a, const auto& b) {
            return a.recipeCount > b.recipeCount;
        });
        Check(!tools.empty() && tools.front().itemName == "Smithy Hammer" && mostUsedFirst,
              "Tools list is most used first, led by Smithy Hammer");
        const auto findTool = [&](const std::vector<eq::ToolRow>& list, int itemId) -> const eq::ToolRow* {
            const auto it = std::find_if(list.begin(), list.end(), [&](const auto& t) { return t.itemId == itemId; });
            return it == list.end() ? nullptr : &*it;
        };
        const eq::ToolRow* pliers = findTool(tools, 152401);
        Check(pliers && !pliers->vendors.empty() && pliers->vendors.front().zoneShort == "poknowledge",
              "Pliers are a tool and their first vendor is in PoK");
        const bool pokFirst = std::all_of(tools.begin(), tools.end(), [](const eq::ToolRow& t) {
            const auto firstNonPok = std::find_if(t.vendors.begin(), t.vendors.end(),
                                                  [](const auto& v) { return v.zoneShort != "poknowledge"; });
            return std::none_of(firstNonPok, t.vendors.end(), [](const auto& v) { return v.zoneShort == "poknowledge"; });
        });
        Check(pokFirst, "Every tool lists its PoK vendors before any other zone");
        const eq::ToolRow* roundCut = findTool(tools, 95827);
        Check(roundCut && !roundCut->makers.empty() && !roundCut->vendors.empty(),
              "Round Cut Tool shows both a vendor and a recipe that makes it");

        const eq::ToolRow* etching = findTool(tools, 8893);
        Check(etching && !etching->vendors.empty() && etching->vendors.front().zoneShort == "amaranth" &&
                  !etching->vendors.front().loc.empty(),
              "Etching Tools lists the Favors of Fortune merchant in Amaranth, with a /waypoint");
        Check(etching && etching->vendors.front().isFree,
              "Etching Tools from the Amaranth merchant are marked Free");

        eq::AppConfig expCfg = cfg;
        expCfg.expansionFilter = "The Burning Lands";
        const auto expTools = engine.Tools(0, expCfg);
        const bool fewerUses = std::all_of(expTools.begin(), expTools.end(), [&](const eq::ToolRow& t) {
            const eq::ToolRow* all = findTool(tools, t.itemId);
            return all && t.recipeCount <= all->recipeCount;
        });
        Check(!expTools.empty() && expTools.size() < tools.size() && fewerUses,
              "Expansion filter narrows the tools list and its use counts");

        eq::Catalog toolCat;
        eq::Tradeskill tailor;
        tailor.id = 11;
        tailor.name = "Tailoring";
        tailor.recipesPerPoint = 40;
        toolCat.tradeskills.push_back(tailor);
        toolCat.items[1] = eq::Item{1, "Collapsible Sewing Kit"};
        toolCat.items[2] = eq::Item{2, "Simple Sewing Needle"};
        eq::Recipe sew;
        sew.id = 900001;
        sew.tradeskillId = 11;
        sew.name = "Test Stitching";
        sew.container = "Collapsible Sewing Kit";
        sew.components.push_back(eq::RecipeComponent{1, "Collapsible Sewing Kit", 1, true});
        sew.components.push_back(eq::RecipeComponent{2, "Simple Sewing Needle", 1, true});
        toolCat.recipes[sew.id] = sew;
        eq::RecipeEngine toolEngine;
        toolEngine.SetCatalog(&toolCat);
        const auto testTools = toolEngine.Tools(0, eq::AppConfig{});
        Check(testTools.size() == 1 && testTools.front().itemId == 2,
              "Tools list leaves out containers such as Collapsible Sewing Kit");
    }
    {
        const bool allVendorsLocated =
            std::all_of(catalog.vendors.begin(), catalog.vendors.end(),
                        [](const auto& kv) { return kv.second.hasLoc; });
        Check(allVendorsLocated, "Every vendor in the catalog has a /waypoint location");

        int bookRecipesWithoutScribeId = 0;
        for (const auto& [id, r] : catalog.recipes) {
            if (!r.recipeBook.empty() && (r.scribeItemId <= 0 || !catalog.FindItem(r.scribeItemId))) {
                ++bookRecipesWithoutScribeId;
            }
        }
        Check(bookRecipesWithoutScribeId == 0,
              "Every book recipe has a valid scribe_item_id (" + std::to_string(bookRecipesWithoutScribeId) +
                  " missing)");

        // Verify MissingBooks resolves via scribeItemId even when the book title does not match the item name.
        eq::Catalog bookCat;
        eq::Tradeskill ts;
        ts.id = 5;
        ts.name = "Baking";
        ts.recipesPerPoint = 14;
        bookCat.tradeskills.push_back(ts);
        bookCat.items[999].id = 999;
        bookCat.items[999].name = "Actual Tome Item Name";
        bookCat.items[999].baseCostCp = 4321;
        eq::Recipe br;
        br.id = 500;
        br.tradeskillId = 5;
        br.name = "Test Book Recipe";
        br.trivial = 100;
        br.countsToward350 = true;
        br.recipeBook = "PoK_Scribe Zikett_Shortened Title";
        br.scribeItemId = 999;
        bookCat.recipes[br.id] = br;
        eq::RecipeEngine bookEngine;
        bookEngine.SetCatalog(&bookCat);
        eq::CharacterState bookChar;
        bookChar.hasInventory = true;
        eq::InventoryEntry ownedBook;
        ownedBook.itemId = 999;
        ownedBook.count = 2;
        ownedBook.bucket = eq::InventoryBucket::Bank;
        bookChar.inventory.push_back(ownedBook);
        bookChar.RebuildHoldings();
        bookEngine.SetCharacter(&bookChar);
        const auto mbs = bookEngine.MissingBooks(cfg);
        Check(mbs.size() == 1 && mbs[0].itemId == 999 && mbs[0].owned == 2 && mbs[0].priceCp == 4321,
              "MissingBooks links via scribe_item_id even when book title differs from item name");
    }

    const eq::Recipe* bookRecipe = nullptr;
    for (const auto& [id, recipe] : catalog.recipes) {
        if (!recipe.recipeBook.empty() && recipe.HasComponentData() && !engine.IsKnown(id)) {
            bookRecipe = &recipe;
            break;
        }
    }
    Check(bookRecipe != nullptr, "Found an unknown recipe-book recipe with component data");
    if (bookRecipe) {
        Check(engine.Evaluate(*bookRecipe, cfg).status == eq::Craftability::ScribeBook,
              bookRecipe->name + " shows as 'Scribe book'");
        const eq::BookNeed expected = eq::ParseBookSource(bookRecipe->recipeBook);
        const eq::Plan bookPlan = engine.BuildPlan({bookRecipe->id}, cfg);
        Check(bookPlan.books.size() == 1 && bookPlan.books[0].title == expected.title &&
                  bookPlan.books[0].vendor == expected.vendor && bookPlan.books[0].recipeIds.size() == 1,
              "Book recipe goes to the plan's book list (" + expected.title + " from " + expected.vendor + ")");
        Check(bookPlan.shopping.empty() && bookPlan.missing.empty() && bookPlan.bank.empty() &&
                  bookPlan.depot.empty(),
              "Book recipe adds nothing to the shopping, missing, bank or depot lists");

        eq::AppConfig craftBooks = cfg;
        craftBooks.craftBookRecipes = true;
        const eq::Plan craftPlan = engine.BuildPlan({bookRecipe->id}, craftBooks);
        Check(craftPlan.books.empty() && craftPlan.recipeIds.size() == 1 &&
                  engine.Evaluate(*bookRecipe, craftBooks).status != eq::Craftability::ScribeBook,
              "With 'Craft book recipes' on, the recipe is planned for crafting");

        eq::AppConfig craftMode = cfg;
        craftMode.appMode = eq::AppMode::Crafting;
        Check(engine.Evaluate(*bookRecipe, craftMode).status != eq::Craftability::ScribeBook &&
                  engine.BuildPlan({bookRecipe->id}, craftMode).books.empty(),
              "Crafting mode crafts book recipes instead of scribing them");
    }

    const auto waterFlask = engine.BestOffer(13006, cfg);
    Check(waterFlask && waterFlask->priceCp == 10 &&
              catalog.vendors.at(waterFlask->vendorId).zoneShortName == "poknowledge",
          "Water Flask is sold in PoK for 10cp");
    const auto sandpaper = engine.BestOffer(45168, cfg);
    Check(sandpaper && sandpaper->isFree && sandpaper->priceCp == 0 &&
              catalog.vendors.at(sandpaper->vendorId).zoneShortName == "poknowledge",
          "Rough Sandpaper is marked Free (0 Money) in PoK");
    const auto refinedHqOre = engine.BestOffer(33260, cfg);
    Check(refinedHqOre && refinedHqOre->isLimited,
          "Refined High Quality Ore is marked limited-stock in PoK");
    {
        eq::AppConfig anyZone = cfg;
        anyZone.pokOnly = false;
        const auto hqOreUnlimited = engine.BestOffer(10480, anyZone);
        Check(hqOreUnlimited && !hqOreUnlimited->isLimited &&
                  catalog.vendors.at(hqOreUnlimited->vendorId).zoneShortName == "crescent",
              "BestOffer prefers unlimited vendor (Smith Yahya) over limited PoK stock when PoK-only is off");

        eq::AppConfig pokOnlyCfg = cfg;
        pokOnlyCfg.pokOnly = true;
        const auto hqOrePok = engine.BestOffer(10480, pokOnlyCfg);
        Check(hqOrePok && hqOrePok->isLimited &&
                  catalog.vendors.at(hqOrePok->vendorId).zoneShortName == "poknowledge",
              "BestOffer uses limited PoK vendor when PoK-only is on");

        eq::Plan limPlan;
        eq::ShoppingLine limLine;
        limLine.itemId = 33260;
        limLine.itemName = "Large Brick of Refined High Quality Ore";
        limLine.count = 3;
        limLine.priceEachCp = 62999;
        limLine.totalCp = 188997;
        limLine.isLimited = true;
        limLine.vendorName = "Boiron Ston";
        limLine.zoneShort = "poknowledge";
        limLine.zoneFull = "The Plane of Knowledge";
        limPlan.shopping.push_back(limLine);
        limPlan.totalCostCp = limLine.totalCp;
        const std::string csv = eq::RecipeEngine::ShoppingCsv(limPlan);
        const std::string txt = engine.ShoppingText(limPlan);
        Check(csv.find(",Limited,") != std::string::npos && txt.find("(limited stock)") != std::string::npos,
              "Shopping CSV and text exports flag limited-stock vendor items");
    }

    {
        // Two recipes each need one sheet; one sheet combine makes four.
        auto part = [](int itemId, const char* name) {
            eq::RecipeComponent c;
            c.itemId = itemId;
            c.itemName = name;
            return c;
        };
        eq::Catalog small;
        small.items[1].id = 1;
        small.items[1].name = "Test Sheet";
        small.items[2].id = 2;
        small.items[2].name = "Test Fiber";
        eq::Recipe sheet;
        sheet.id = 10;
        sheet.name = "Test Sheet";
        sheet.outputItemId = 1;
        sheet.outputQuantity = 4;
        sheet.components = {part(2, "Test Fiber")};
        small.recipes[sheet.id] = sheet;
        small.recipesByOutput[1] = {sheet.id};
        for (int id : {20, 21}) {
            eq::Recipe r;
            r.id = id;
            r.name = "Test Product " + std::to_string(id);
            r.outputItemId = 100 + id;
            r.components = {part(1, "Test Sheet")};
            small.recipes[id] = r;
        }
        eq::RecipeEngine smallEngine;
        smallEngine.SetCatalog(&small);
        eq::AppConfig deepCfg;
        deepCfg.appMode = eq::AppMode::Prize;
        deepCfg.subCombineMode = eq::SubCombineMode::Recursive;
        const eq::Plan shared = smallEngine.BuildPlan({20, 21}, deepCfg);
        Check(shared.subCombines.size() == 1 && shared.subCombines[0].combines == 1 && shared.missing.size() == 1 &&
                  shared.missing[0].need == 1,
              "Leftover sub-combine output is reused by the next queued recipe");
        const auto guides = smallEngine.BuildCraftGuides({20, 21}, deepCfg);
        Check(guides.size() == 2 && guides[1].steps.size() == 1 && guides[1].steps[0].parts.size() == 1 &&
                  guides[1].steps[0].parts[0].fromLeftover == 1,
              "Second guide uses the leftover sheet instead of a new combine");

        eq::AppConfig craftCfg = deepCfg;
        craftCfg.appMode = eq::AppMode::Crafting;
        const eq::RecipeEngine::Quantities wanted = {{20, 3}, {10, 10}};
        Check(eq::RecipeEngine::CombinesFor(small.recipes.at(10), wanted) == 3 &&
                  eq::RecipeEngine::CombinesFor(small.recipes.at(20), wanted) == 3 &&
                  eq::RecipeEngine::CombinesFor(small.recipes.at(21), wanted) == 1,
              "Crafting quantities round up to whole combines (10 sheets at 4 each = 3 combines)");
        Check(eq::RecipeEngine::CombinesFor(small.recipes.at(10), {}) == 1 &&
                  eq::RecipeEngine::CombinesFor(small.recipes.at(10), {{10, 1}}) == 1 &&
                  eq::RecipeEngine::CombinesFor(small.recipes.at(10), {{10, 4}}) == 1 &&
                  eq::RecipeEngine::CombinesFor(small.recipes.at(10), {{10, 5}}) == 2,
              "A partial last combine still counts (5 sheets at 4 each = 2 combines; no quantity = 1 combine)");
        const eq::Plan bulk = smallEngine.BuildPlan({20, 10}, craftCfg, wanted);
        // Product: 3 sheets -> 1 sheet combine (1 spare). Sheets: 3 combines. Fiber: 1 + 3 = 4.
        Check(bulk.missing.size() == 1 && bulk.missing[0].need == 4,
              "Crafting plan scales ingredients by quantity (" +
                  std::to_string(bulk.missing.empty() ? 0 : bulk.missing[0].need) + " fiber)");
        const eq::QueueGuides bulkGuides = smallEngine.BuildQueueGuides({20, 10}, craftCfg, wanted);
        Check(bulkGuides.pages.size() == 2 && bulkGuides.learnedInSteps.empty() &&
                  bulkGuides.pages[0].steps.back().combines == 3,
              "Crafting mode keeps a page per queued item, with the asked-for combines");

        // Item #8: two unknown recipes sharing one rare item are never double-counted.
        eq::Catalog scanCat;
        eq::Tradeskill scanSkill;
        scanSkill.id = 5;
        scanSkill.name = "Baking";
        scanSkill.recipesPerPoint = 14;
        scanCat.tradeskills.push_back(scanSkill);
        scanCat.items[1].id = 1;
        scanCat.items[1].name = "Rare Pelt";
        scanCat.items[2].id = 2;
        scanCat.items[2].name = "Water Flask";
        scanCat.items[2].isVendorSold = true;
        scanCat.vendors[1].id = 1;
        scanCat.vendors[1].name = "Chef Denrun";
        scanCat.vendors[1].zoneShortName = "poknowledge";
        scanCat.vendors[1].zoneFullName = "The Plane of Knowledge";
        eq::VendorOffer waterOffer;
        waterOffer.vendorId = 1;
        waterOffer.itemId = 2;
        waterOffer.priceCp = 10;
        scanCat.offersByItem[2] = {waterOffer};

        eq::Recipe easy;
        easy.id = 100;
        easy.tradeskillId = 5;
        easy.name = "Easy Pelt Broth";
        easy.trivial = 30;
        easy.countsToward350 = true;
        easy.outputItemId = 500;
        easy.components = {part(1, "Rare Pelt")};
        scanCat.recipes[easy.id] = easy;

        eq::Recipe harder;
        harder.id = 101;
        harder.tradeskillId = 5;
        harder.name = "Harder Pelt Stew";
        harder.trivial = 80;
        harder.countsToward350 = true;
        harder.outputItemId = 501;
        harder.components = {part(1, "Rare Pelt"), part(2, "Water Flask")};
        scanCat.recipes[harder.id] = harder;

        eq::CharacterState onePelt;
        onePelt.hasInventory = true;
        onePelt.inventory.push_back({"Bank1", "Rare Pelt", 1, 1, eq::InventoryBucket::Bank});
        onePelt.RebuildHoldings();

        eq::RecipeEngine scanEngine;
        scanEngine.SetCatalog(&scanCat);
        scanEngine.SetCharacter(&onePelt);
        const auto invSet1 = scanEngine.SelectCraftableSet(5, cfg, false);
        const auto shopSet1 = scanEngine.SelectCraftableSet(5, cfg, true);
        Check(invSet1 == std::vector<int>{100} && shopSet1 == std::vector<int>{100},
              "Craftable-set scanner picks easier recipe and never double-counts 1 shared rare item");

        eq::CharacterState twoPelts = onePelt;
        twoPelts.inventory.push_back({"Bank2", "Rare Pelt", 1, 1, eq::InventoryBucket::Bank});
        twoPelts.RebuildHoldings();
        scanEngine.SetCharacter(&twoPelts);
        const auto invSet2 = scanEngine.SelectCraftableSet(5, cfg, false);
        const auto shopSet2 = scanEngine.SelectCraftableSet(5, cfg, true);
        Check(invSet2 == std::vector<int>{100} && shopSet2 == (std::vector<int>{100, 101}),
              "With 2 rare items, inventory set takes inventory-only while vendor set adds the vendor-assisted recipe");

        // Item #9: 'Uses my drops' keeps recipes using owned non-vendor items and excludes vendor-only owned items.
        eq::Recipe vendorOnly;
        vendorOnly.id = 102;
        vendorOnly.tradeskillId = 5;
        vendorOnly.name = "Plain Boiled Water";
        vendorOnly.trivial = 20;
        vendorOnly.countsToward350 = true;
        vendorOnly.outputItemId = 502;
        vendorOnly.components = {part(2, "Water Flask")};
        scanCat.recipes[vendorOnly.id] = vendorOnly;
        scanEngine.SetCatalog(&scanCat);

        eq::CharacterState withWaterAndPelt = onePelt;
        withWaterAndPelt.inventory.push_back({"General1", "Water Flask", 2, 10, eq::InventoryBucket::Inventory});
        withWaterAndPelt.RebuildHoldings();
        scanEngine.SetCharacter(&withWaterAndPelt);

        eq::AppConfig dropsCfg = cfg;
        dropsCfg.usesMyDrops = true;
        const auto dropRows = scanEngine.UnknownRecipes(5, dropsCfg);
        const bool hasPeltRecipes = dropRows.size() == 2 && dropRows[0].recipe->id == 100 && dropRows[1].recipe->id == 101;
        const bool excludedVendorOnly = std::none_of(dropRows.begin(), dropRows.end(),
                                                     [](const eq::RecipeRow& r) { return r.recipe->id == 102; });
        Check(hasPeltRecipes && excludedVendorOnly,
              "'Uses my drops' includes recipes using owned drops and excludes recipes whose only owned item is vendor-sold");

        // Item #10: 'How many can I make?' readout counts inventory runs and reports missing breakdown when 0.
        eq::CharacterState sevenPelts;
        sevenPelts.hasInventory = true;
        sevenPelts.inventory.push_back({"Bank1", "Rare Pelt", 1, 7, eq::InventoryBucket::Bank});
        sevenPelts.RebuildHoldings();
        scanEngine.SetCharacter(&sevenPelts);

        const eq::MakeCountReadout runsEasy = scanEngine.CountInventoryRuns(100, cfg);
        const eq::MakeCountReadout runsHarder = scanEngine.CountInventoryRuns(101, cfg);
        scanEngine.SetCharacter(nullptr);
        const eq::MakeCountReadout runsEmpty = scanEngine.CountInventoryRuns(101, cfg);
        Check(runsEasy.runsFromStock == 7 && !runsEasy.capped && runsHarder.runsFromStock == 0 &&
                  runsHarder.missingDropped == 0 && runsHarder.missingVendor == 1 && runsEmpty.runsFromStock == 0 &&
                  runsEmpty.missingDropped == 1 && runsEmpty.missingVendor == 1,
              "CountInventoryRuns reports exact inventory combines (7) and missing breakdown (1 dropped, 1 vendor)");

        // Item #13: alt inventories are loaded from their files and used only as a backup.
        {
            namespace fs = std::filesystem;
            const fs::path altDir = fs::temp_directory_path() / "eq_alt_inventory_test";
            std::error_code ec;
            fs::remove_all(altDir, ec);
            fs::create_directories(altDir);
            auto writeFile = [&](const std::string& name, const std::string& text) {
                std::ofstream out(altDir / name, std::ios::binary);
                out << text;
            };
            writeFile("Main_test-Inventory.txt",
                      "Location\tName\tID\tCount\tSlots\nBank1\tRare Pelt\t1\t1\t0\n");
            writeFile("Mule_test-Inventory.txt",
                      "Location\tName\tID\tCount\tSlots\nBank3-Slot1\tRare Pelt\t1\t4\t0\n"
                      "SharedBank1\tRare Pelt\t1\t9\t0\nGeneral1-Slot2\tWater Flask\t2\t5\t0\n");
            writeFile("Other_server-Inventory.txt", "Location\tName\tID\tCount\tSlots\nBank1\tRare Pelt\t1\t3\t0\n");

            const auto candidates = Parser::FindAltCandidates(altDir, "Main_test");
            Check(candidates == std::vector<std::string>{"Mule_test"},
                  "Alt candidates are the other characters on the same server only");

            eq::CharacterState withAlt = Parser::LoadCharacter(altDir, "Main_test", {"Mule_test"});
            const auto peltHold = withAlt.holdingsById.find(1);
            Check(peltHold != withAlt.holdingsById.end() && peltHold->second.bank == 1 &&
                      peltHold->second.alt == 4 && withAlt.altCharacters.size() == 1,
                  "Alt stock is kept apart from the main character's and skips the shared bank");

            eq::RecipeEngine altStockEngine;
            altStockEngine.SetCatalog(&scanCat);
            altStockEngine.SetCharacter(&withAlt);

            // Easy Pelt Broth + Harder Pelt Stew need 2 pelts: 1 from the bank, 1 backup from the mule.
            const eq::Plan backup = altStockEngine.BuildPlan({100, 101}, cfg);
            // The mule's water flask is also used (instead of buying one) and listed with its slot.
            const bool peltFromMule = std::any_of(backup.alts.begin(), backup.alts.end(), [](const eq::PullLine& p) {
                return p.itemId == 1 && p.count == 1 && p.where == "Mule_test - Bank3-Slot1";
            });
            const bool flaskFromMule = std::any_of(backup.alts.begin(), backup.alts.end(), [](const eq::PullLine& p) {
                return p.itemId == 2 && p.count == 1 && p.where == "Mule_test - General1-Slot2";
            });
            Check(backup.bank.size() == 1 && backup.bank[0].count == 1 && backup.alts.size() == 2 && peltFromMule &&
                      flaskFromMule && backup.shopping.empty() && backup.missing.empty(),
                  "Own stock is used first; the alt covers only the rest and the pull line names its slot");

            eq::AppConfig altsOff = cfg;
            altsOff.includeAlts = false;
            const eq::Plan noBackup = altStockEngine.BuildPlan({100, 101}, altsOff);
            Check(noBackup.alts.empty() && !noBackup.missing.empty(),
                  "Turning alt stock off leaves the shortfall on the Missing tab");

            // No Trade copies on an alt cannot be handed over; the character's own copy still counts.
            scanCat.items[1].noTrade = true;
            scanCat.items[2].noTrade = true;
            const eq::Plan boundPlan = altStockEngine.BuildPlan({100, 101}, cfg);
            Check(boundPlan.alts.empty() && boundPlan.bank.size() == 1 && boundPlan.bank[0].count == 1 &&
                      boundPlan.missing.size() == 1 && boundPlan.missing[0].itemId == 1 &&
                      boundPlan.shopping.size() == 1 && boundPlan.shopping[0].itemId == 2,
                  "No Trade alt stock is skipped: own stock is used and the rest goes to Missing or Shopping");
            Check(altStockEngine.Available(1, cfg) == 1 && altStockEngine.Available(2, cfg) == 0 &&
                      altStockEngine.Holdings(1).alt == 4 &&
                      altStockEngine.CountInventoryRuns(100, cfg).runsFromStock == 1 &&
                      altStockEngine.Evaluate(scanCat.recipes[102], cfg).status == eq::Craftability::BuyMissing,
                  "Owned counts, Max and craft status ignore No Trade alt stock, which stays visible in holdings");
            scanCat.items[2].noTrade = false;
            const eq::Plan mixedPlan = altStockEngine.BuildPlan({100, 101}, cfg);
            Check(mixedPlan.alts.size() == 1 && mixedPlan.alts[0].itemId == 2 && mixedPlan.shopping.empty(),
                  "Tradeable alt stock is still used alongside a skipped No Trade item");
            scanCat.items[1].noTrade = false;

            // Auto-reload must notice the alt's file changing.
            eq::DumpFileWatcher watcher;
            watcher.Watch(altDir, "Main_test", {"Mule_test"});
            writeFile("Mule_test-Inventory.txt", "Location\tName\tID\tCount\tSlots\nBank3-Slot1\tRare Pelt\t1\t2\t0\n");
            fs::last_write_time(altDir / "Mule_test-Inventory.txt",
                                fs::last_write_time(altDir / "Mule_test-Inventory.txt") + std::chrono::seconds(5));
            const bool altFirstLook = watcher.Poll(0.0);
            Check(!altFirstLook && watcher.Poll(0.0), "The file watcher notices a change in an alt's inventory file");

            // Items #14/#15: guild bank and housing crates.
            writeFile("Mule_test-Inventory.txt",
                      "Location\tName\tID\tCount\tSlots\nBank3-Slot1\tRare Pelt\t1\t4\t0\n");
            // Same column order as a real /outputfile realestate dump.
            writeFile("Main_test-RealEstate.txt",
                      "RealEstateLocation\tRealEstateName\tItemName\tItemOwner\tStatus\tID\tCount\n"
                      "Plot\tMule Manor, 12, Crate 1\tRare Pelt\tMain\tStored\t1\t1\n"
                      "Player House\tMule Manor, 12, Cottage\tRare Pelt\tMain\tPlaced\t1\t5\n");
            // Another character listing the same plot must not double it; their own plot adds.
            writeFile("Mule_test-RealEstate.txt",
                      "RealEstateLocation\tRealEstateName\tItemName\tItemOwner\tStatus\tID\tCount\n"
                      "Plot\tMule Manor, 12, Crate 1\tRare Pelt\tMain\tStored\t1\t1\n"
                      "Plot\tMule Hut, 7, Crate\tWater Flask\tMule\tStored\t2\t2\n");
            writeFile("Main_test-GuildBank.txt",
                      "Location\tName\tID\tCount\tPermission\n"
                      "Bank-001\tRare Pelt\t1\t3\tPublic\n"
                      "Bank-002\tRare Pelt\t1\t50\tView Only\n"
                      "Bank-003\tRare Pelt\t1\t100\tSomeoneElse\n"
                      "Bank-004\tRare Pelt\t1\t7\tMain\n");
            eq::CharacterState housed = Parser::LoadCharacter(altDir, "Main_test", {"Mule_test"});
            const auto housedPelt = housed.holdingsById.find(1);
            const auto housedFlask = housed.holdingsById.find(2);
            Check(housed.hasRealEstate && housed.hasGuildBank && housedPelt != housed.holdingsById.end() &&
                      housedPelt->second.realEstate == 1 && housedPelt->second.guildBank == 10 &&
                      housedFlask != housed.holdingsById.end() && housedFlask->second.realEstate == 2 &&
                      housed.realEstateCharacters.size() == 2,
                  "Real estate counts stored items once; guild bank skips View Only and other people's items");

            altStockEngine.SetCharacter(&housed);
            const auto peltLines = [](const std::vector<eq::PullLine>& lines) {
                return std::count_if(lines.begin(), lines.end(), [](const eq::PullLine& p) { return p.itemId == 1; });
            };
            const eq::Plan housedPlan = altStockEngine.BuildPlan({100, 101}, cfg);
            const bool peltFromCrate = std::any_of(housedPlan.storage.begin(), housedPlan.storage.end(),
                                                   [](const eq::PullLine& p) {
                                                       return p.itemId == 1 && p.where == "Mule Manor, 12, Crate 1";
                                                   });
            const bool flaskFromMuleHut = std::any_of(housedPlan.storage.begin(), housedPlan.storage.end(),
                                                      [](const eq::PullLine& p) {
                                                          return p.itemId == 2 && p.where == "Mule Hut, 7, Crate (Mule)";
                                                      });
            Check(peltFromCrate && flaskFromMuleHut && peltLines(housedPlan.alts) == 0,
                  "Housing crates are used before alts and the pull line names the plot");

            eq::AppConfig guildOn = cfg;
            guildOn.includeRealEstate = false;
            guildOn.includeGuildBank = true;
            const eq::Plan altBeforeGuild = altStockEngine.BuildPlan({100, 101}, guildOn);
            guildOn.includeAlts = false;
            const eq::Plan guildOnly = altStockEngine.BuildPlan({100, 101}, guildOn);
            Check(altBeforeGuild.storage.empty() && peltLines(altBeforeGuild.alts) == 1 &&
                      peltLines(guildOnly.storage) == 1 &&
                      std::any_of(guildOnly.storage.begin(), guildOnly.storage.end(), [](const eq::PullLine& p) {
                          return p.itemId == 1 && p.where == "Guild bank - Bank-001" &&
                                 p.bucket == eq::InventoryBucket::GuildBank;
                      }),
                  "The guild bank is used last, after alts, and is labeled 'Guild bank'");
            const eq::Plan guildOff = altStockEngine.BuildPlan({100, 101}, cfg);
            Check(std::none_of(guildOff.storage.begin(), guildOff.storage.end(),
                               [](const eq::PullLine& p) { return p.bucket == eq::InventoryBucket::GuildBank; }),
                  "The guild bank is off by default");

            scanCat.items[1].noTrade = true;
            const eq::Plan boundGuild = altStockEngine.BuildPlan({100, 101}, guildOn);
            const eq::Plan boundHoused = altStockEngine.BuildPlan({100, 101}, cfg);
            Check(peltLines(boundGuild.storage) == 0 && !boundGuild.missing.empty() &&
                      altStockEngine.Available(1, guildOn) == 1 && peltLines(boundHoused.storage) == 1,
                  "No Trade guild bank stock is skipped, while No Trade items in housing crates still count");
            scanCat.items[1].noTrade = false;
            altStockEngine.SetCharacter(nullptr);
            fs::remove_all(altDir, ec);
        }

        // Item #12: BestSubRecipe prefers fewest missing items and lowest vendor cost, and respects pinned choices.
        eq::Catalog altCat;
        eq::Tradeskill altSkill;
        altSkill.id = 5;
        altSkill.name = "Baking";
        altSkill.recipesPerPoint = 14;
        altCat.tradeskills.push_back(altSkill);
        eq::Vendor altVendor;
        altVendor.id = 1;
        altVendor.name = "Merchant";
        altVendor.zoneShortName = "poknowledge";
        altCat.vendors[1] = altVendor;
        auto addAltItem = [&](int id, const char* name, std::int64_t vendorCp, bool craftable = false) {
            eq::Item it;
            it.id = id;
            it.name = name;
            it.isVendorSold = vendorCp > 0;
            it.baseCostCp = vendorCp;
            it.isCraftable = craftable;
            altCat.items[id] = it;
            if (vendorCp > 0) {
                altCat.offersByItem[id].push_back({1, id, vendorCp, false, false});
            }
        };
        addAltItem(10, "Farmed Herb", 0);
        addAltItem(11, "Expensive Spice", 5000);
        addAltItem(12, "Cheap Flour", 50);
        addAltItem(20, "Seasoned Dough", 0, true);
        addAltItem(30, "Finished Loaf", 0, true);

        auto addAltRecipe = [&](int id, const char* name, int trivial, int outId, int compId) {
            eq::Recipe r;
            r.id = id;
            r.tradeskillId = 5;
            r.name = name;
            r.trivial = trivial;
            r.countsToward350 = true;
            r.outputItemId = outId;
            r.components = {{compId, altCat.items[compId].name, 1, false, 0}};
            altCat.recipes[id] = r;
            altCat.recipesByOutput[outId].push_back(id);
        };
        addAltRecipe(201, "Seasoned Dough (Expensive)", 30, 20, 11);
        addAltRecipe(202, "Seasoned Dough (Cheap)", 100, 20, 12);
        addAltRecipe(203, "Seasoned Dough (Farmed)", 20, 20, 10);

        eq::Recipe topLoaf;
        topLoaf.id = 300;
        topLoaf.tradeskillId = 5;
        topLoaf.name = "Finished Loaf";
        topLoaf.trivial = 150;
        topLoaf.countsToward350 = true;
        topLoaf.outputItemId = 30;
        // Even though subRecipeId points at the expensive 5000cp option, Auto should pick 202 (50cp, 0 missing).
        topLoaf.components = {{20, "Seasoned Dough", 1, false, 201}};
        altCat.recipes[topLoaf.id] = topLoaf;
        altCat.recipesByOutput[30].push_back(topLoaf.id);

        eq::RecipeEngine altEngine;
        altEngine.SetCatalog(&altCat);
        eq::AppConfig altCfg;
        altCfg.appMode = eq::AppMode::Prize;
        const eq::Plan autoPlan = altEngine.BuildPlan({300}, altCfg);
        Check(autoPlan.missing.empty() && autoPlan.totalCostCp == 50 && autoPlan.subCombines.size() == 1 &&
                  autoPlan.subCombines[0].recipeId == 202,
              "BestSubRecipe picks cheaper vendor sub-recipe (50cp) over expensive/farmed ones");

        altCfg.preferredSubRecipes[20] = 201;
        const auto tmpCfgPath = std::filesystem::temp_directory_path() / "eq_ap_test_pinned.json";
        altCfg.Save(tmpCfgPath);
        eq::AppConfig reloadedCfg;
        const bool loadedOk = reloadedCfg.Load(tmpCfgPath) == eq::AppConfig::LoadResult::Ok;
        std::error_code rmEc;
        std::filesystem::remove(tmpCfgPath, rmEc);
        const eq::Plan pinnedPlan = altEngine.BuildPlan({300}, reloadedCfg);
        Check(loadedOk && pinnedPlan.missing.empty() && pinnedPlan.totalCostCp == 5000 &&
                  pinnedPlan.subCombines.size() == 1 && pinnedPlan.subCombines[0].recipeId == 201 &&
                  altEngine.AlternateSubRecipes(20, reloadedCfg).size() == 3,
              "Pinned sub-recipe in AppConfig is persisted and respected over automatic selection");
    }

    // Item #11: Caster enchantment sub-combines ('I can cast enchant spells' toggle).
    {
        Check(!catalog.enchantments.empty(), "Catalog loaded caster enchantments (" +
                                                 std::to_string(catalog.enchantments.size()) + " spells/abilities)");
        eq::RecipeEngine cleanEngine;
        cleanEngine.SetCatalog(&catalog);
        eq::AppConfig enchOff = cfg;
        enchOff.canCastEnchant = false;
        eq::AppConfig enchOn = cfg;
        enchOn.canCastEnchant = true;

        // 34559 Half-Moon Mount Silver Earring: 1x Enchanted Silver Bar (16504) + 1x Half-Moon Cut Earring Jewelry Mold.
        const eq::Plan offPlan = cleanEngine.BuildPlan({34559}, enchOff);
        const eq::Plan onPlan = cleanEngine.BuildPlan({34559}, enchOn);
        const auto onGuides = cleanEngine.BuildCraftGuides({34559}, enchOn);
        const bool offNeedsEnchantedBar =
            std::any_of(offPlan.missing.begin(), offPlan.missing.end(),
                        [](const eq::MissingLine& m) { return m.itemId == 16504; });
        const bool onBuysPlainBar =
            std::any_of(onPlan.shopping.begin(), onPlan.shopping.end(),
                        [](const eq::ShoppingLine& s) { return s.itemId == 16500; });
        const bool onHasEnchantSub =
            std::any_of(onPlan.subCombines.begin(), onPlan.subCombines.end(),
                        [](const eq::SubCombineLine& s) { return s.recipeId == -16504 && s.tradeskill == "Enchant"; });
        const bool guideHasEnchantStep =
            onGuides.size() == 1 && onGuides[0].steps.size() == 2 && onGuides[0].steps[0].recipe->id == -16504 &&
            onGuides[0].steps[0].recipe->tradeskillId == 0;
        Check(offNeedsEnchantedBar && onPlan.missing.empty() && onBuysPlainBar && onHasEnchantSub && guideHasEnchantStep,
              "With 'I can cast enchant spells' on, Jewelcrafting plans buy Silver Bar and add an Enchant step");

        // 33608 Unfired Simple Charm (3) needs Small Block of Magic Clay -> Block of Magic Clay -> Large Block of Magic Clay.
        const eq::Plan clayOff = cleanEngine.BuildPlan({33608}, enchOff);
        const eq::Plan clayOn = cleanEngine.BuildPlan({33608}, enchOn);
        Check(!clayOff.missing.empty() && clayOff.missing[0].need <= 3 && clayOn.missing.empty(),
              "Cycle guard stops Magic Clay Pottery loop when off, and Enchant Clay resolves it when on");

        // Verify 350 progress counts and Artisan's Prize points never change either way.
        bool countsUnchanged = engine.ArtisanPrizePoints(enchOff) == engine.ArtisanPrizePoints(enchOn);
        for (const auto& skill : catalog.tradeskills) {
            const auto p = engine.Progress(skill.id);
            countsUnchanged = countsUnchanged && p.catalogQualifying > 0;
        }
        Check(countsUnchanged, "Caster enchantments never alter tradeskill 350 counts or Artisan's Prize points");

        // 74367 Duo Fossilized Kismet Ring needs Enchanted Refined Fossilized Kismet (172773), which is the
        // Refined bar (172772, 74363) plus an Enchanter's cast. Non-casters hand the bar to an Enchanter.
        const auto duoOff = cleanEngine.BuildCraftGuides({74367}, enchOff);
        const auto duoOn = cleanEngine.BuildCraftGuides({74367}, enchOn);
        const auto findStep = [](const std::vector<eq::CraftGuide>& guides, int recipeId) -> const eq::CraftStep* {
            for (const auto& guide : guides) {
                for (const auto& step : guide.steps) {
                    if (step.recipe->id == recipeId) {
                        return &step;
                    }
                }
            }
            return nullptr;
        };
        const eq::CraftStep* handOff = findStep(duoOff, -172773 - 1000000);
        const eq::CraftStep* refinedOff = findStep(duoOff, 74363);
        const eq::Plan duoOffPlan = cleanEngine.BuildPlan({74367}, enchOff);
        const bool handOffOk = handOff && handOff->recipe->enchanterHandOff && handOff->recipe->components.size() == 1 &&
                               handOff->recipe->components[0].itemId == 172772 && refinedOff &&
                               !findStep(duoOff, -172773) &&
                               std::none_of(duoOffPlan.missing.begin(), duoOffPlan.missing.end(),
                                            [](const eq::MissingLine& m) { return m.itemId == 172773; });
        const eq::CraftStep* castOn = findStep(duoOn, -172773);
        const bool castOk = castOn && !castOn->recipe->enchanterHandOff && castOn->recipe->components.size() == 2 &&
                            findStep(duoOn, 74363) && !findStep(duoOn, -172773 - 1000000);
        Check(handOffOk, "Without 'I can cast enchant spells', Enchanted Refined bars plan the Refined bar plus an "
                         "Enchanter hand-off (no Ability item)");
        Check(castOk, "With 'I can cast enchant spells', Enchanted Refined bars plan the Refined bar and the cast "
                      "that also uses the Ability item");
    }

    // Every craftable component gets a crafting step, however deep the sub-combine chain goes.
    {
        eq::RecipeEngine cleanEngine;
        cleanEngine.SetCatalog(&catalog);
        std::vector<int> counting;
        for (const auto& [id, r] : catalog.recipes) {
            if (id > 0 && r.countsToward350 && r.HasComponentData()) {
                counting.push_back(id);
            }
        }
        std::vector<std::string> cut;
        for (const auto& guide : cleanEngine.BuildCraftGuides(counting, cfg)) {
            for (const auto& step : guide.steps) {
                for (const auto& part : step.parts) {
                    if (part.depthLimited && part.component) {
                        cut.push_back(guide.recipe->name + " (" + std::to_string(guide.recipe->id) + "): item " +
                                      std::to_string(part.component->itemId));
                    }
                }
            }
        }
        for (size_t i = 0; i < cut.size() && i < 10; ++i) {
            std::printf("    depth limit hit: %s\n", cut[i].c_str());
        }
        Check(cut.empty(), "No craftable component is left as 'unknown source' by the sub-combine depth limit (" +
                               std::to_string(counting.size()) + " counting recipes, " + std::to_string(cut.size()) +
                               " cut off)");

        // 36574 Animal Shaped Chewie Chewie: Cream (9726) is 5 sub-combines deep.
        bool creamCrafted = false;
        for (const auto& guide : cleanEngine.BuildCraftGuides({36574}, cfg)) {
            for (const auto& step : guide.steps) {
                creamCrafted = creamCrafted || (step.recipe && step.recipe->outputItemId == 9726);
            }
        }
        Check(creamCrafted, "Animal Shaped Chewie Chewie crafts Cream (5 sub-combines deep) instead of 'unknown source'");
    }

    {
        eq::AppConfig scanAllCfg = cfg;
        scanAllCfg.isShaman = scanAllCfg.isRogue = scanAllCfg.isGnome = true;
        const auto t0 = std::chrono::steady_clock::now();
        const auto invAll = engine.SelectCraftableSet(0, scanAllCfg, false);
        const auto shopAll = engine.SelectCraftableSet(0, scanAllCfg, true);
        const auto scanMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        const eq::Plan invPlan = engine.BuildPlan(invAll, scanAllCfg);
        const eq::Plan shopPlan = engine.BuildPlan(shopAll, scanAllCfg);
        std::printf("      Full-catalog craftable scan (inv %zu, vendor %zu) in %lld ms\n", invAll.size(),
                    shopAll.size(), static_cast<long long>(scanMs));
        Check(!invAll.empty() && shopAll.size() >= invAll.size() && invPlan.missing.empty() &&
                  invPlan.shopping.empty() && shopPlan.missing.empty() && scanMs < 1000,
              "Full-catalog craftable-set scan has 0 missing items and finishes under 1 second");
    }

    if (bakingSkill) {
        eq::AppConfig craftCfg = cfg;
        craftCfg.appMode = eq::AppMode::Crafting;
        const auto all = engine.AllRecipes(bakingSkill->id, craftCfg);
        const auto unknown = engine.UnknownRecipes(bakingSkill->id, cfg);
        const bool hasKnown =
            std::any_of(all.begin(), all.end(), [&](const eq::RecipeRow& r) { return engine.IsKnown(r.recipe->id); });
        const bool hasNonPrize = std::any_of(all.begin(), all.end(), [](const eq::RecipeRow& r) {
            return !eq::RecipeEngine::Qualifies(*r.recipe);
        });
        Check(all.size() > unknown.size() && hasKnown && hasNonPrize,
              "Crafting mode lists known and non-prize recipes (" + std::to_string(all.size()) + " Baking recipes)");

        const eq::RecipeRow* knownRow = nullptr;
        for (const auto& row : all) {
            if (engine.IsKnown(row.recipe->id) && row.recipe->HasComponentData()) {
                knownRow = &row;
                break;
            }
        }
        Check(knownRow != nullptr, "Found a learned Baking recipe with components");
        if (knownRow) {
            const eq::RecipeRow evaluated = engine.Evaluate(*knownRow->recipe, craftCfg);
            Check(evaluated.status != eq::Craftability::ScribeBook && evaluated.status != eq::Craftability::NoData,
                  "Crafting mode evaluates a learned recipe's materials instead of treating it as already done");
        }

        craftCfg.isShaman = craftCfg.isRogue = craftCfg.isGnome = true;
        const auto start = std::chrono::steady_clock::now();
        size_t everything = 0;
        for (const auto& skill : catalog.tradeskills) {
            everything += engine.AllRecipes(skill.id, craftCfg).size();
        }
        const auto ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        std::printf("      Crafting mode, all tradeskills: %zu recipes in %lld ms\n", everything,
                    static_cast<long long>(ms));
    }

    // Item #16: search syntax.
    {
        eq::AppConfig searchCfg = cfg;
        searchCfg.appMode = eq::AppMode::Crafting;
        searchCfg.isShaman = searchCfg.isRogue = searchCfg.isGnome = true;
        auto idsFor = [&](const std::string& text) {
            searchCfg.searchText = text;
            std::set<int> ids;
            for (const auto& skill : catalog.tradeskills) {
                for (const auto& row : engine.AllRecipes(skill.id, searchCfg)) {
                    ids.insert(row.recipe->id);
                }
            }
            return ids;
        };
        auto mentions = [&](int recipeId, const char* word) {
            const eq::Recipe& r = catalog.recipes.at(recipeId);
            return eq::ContainsCaseInsensitive(r.name, word) ||
                   std::any_of(r.components.begin(), r.components.end(),
                               [&](const eq::RecipeComponent& c) { return eq::ContainsCaseInsensitive(c.itemName, word); });
        };

        const auto everything = idsFor("");
        std::set<int> plainExpected;
        for (int id : everything) {
            if (mentions(id, "Velium")) {
                plainExpected.insert(id);
            }
        }
        const auto velium = idsFor("Velium");
        Check(!velium.empty() && velium == plainExpected,
              "Plain search still matches recipe or component names (" + std::to_string(velium.size()) + " 'Velium')");

        const auto notEnchanted = idsFor("velium, !enchanted");
        const bool excludesOk = std::all_of(notEnchanted.begin(), notEnchanted.end(), [&](int id) {
            return mentions(id, "velium") && !mentions(id, "enchanted");
        });
        Check(!notEnchanted.empty() && notEnchanted.size() < velium.size() && excludesOk,
              "'velium, !enchanted' keeps velium recipes without enchanted (" + std::to_string(notEnchanted.size()) +
                  ")");
        Check(idsFor("velium AND !enchanted") == notEnchanted, "AND works like a comma");

        auto cultural = idsFor("cultural");
        const auto templ = idsFor("template");
        const auto either = idsFor("cultural OR template");
        cultural.insert(templ.begin(), templ.end());
        Check(!templ.empty() && either == cultural,
              "'cultural OR template' is the union of both searches (" + std::to_string(either.size()) + ")");

        const eq::Recipe& sample = catalog.recipes.at(*velium.begin());
        const auto byRecipeId = idsFor("#" + std::to_string(sample.id));
        const auto byItemId = idsFor("#" + std::to_string(sample.outputItemId));
        Check(byRecipeId.count(sample.id) == 1 && byItemId.count(sample.id) == 1 &&
                  std::all_of(byItemId.begin(), byItemId.end(), [&](int id) {
                      const eq::Recipe& r = catalog.recipes.at(id);
                      return r.id == sample.outputItemId || r.outputItemId == sample.outputItemId ||
                             std::any_of(r.components.begin(), r.components.end(),
                                         [&](const eq::RecipeComponent& c) { return c.itemId == sample.outputItemId; });
                  }),
              "#id finds the exact recipe ID and recipes making or using that item ID");

        // Group/raid drops find the recipes for the containers they go in (NoS to FoF).
        auto namesFor = [&](const std::set<int>& ids) {
            std::set<std::string> names;
            for (int id : ids) {
                names.insert(catalog.recipes.at(id).name);
            }
            return names;
        };
        const std::set<std::string> fofBelts = {"Forlorn Belt of the Acrobat", "Forlorn Defender's Waistguard",
                                                "Forlorn Mystic's Sash"};
        Check(namesFor(idsFor("Gilded Belt Buckle")) == fofBelts,
              "'Gilded Belt Buckle' finds the three Forlorn belt container recipes");
        Check(idsFor("Gilded Arm Armor Lining") == std::set<int>{74390, 74397},
              "'Gilded Arm Armor Lining' finds both Forlorn Arms Armor recipes (Smithing and Tailoring)");
        Check(namesFor(idsFor("Apparitional Belt Buckle")) ==
                  std::set<std::string>{"Spiritually Faded Luclinite Belt of Adroitness",
                                        "Spiritually Faded Luclinite Belt of Brilliance",
                                        "Spiritually Faded Luclinite Belt of Vigor"},
              "'Apparitional Belt Buckle' (Night of Shadows) finds its three belt containers");

        int gildedBuckle = 0;
        bool oldOreMapped = false;
        for (const auto& [id, item] : catalog.items) {
            if (item.name == "Gilded Belt Buckle") {
                gildedBuckle = id;
            }
            if ((item.name == "Crystallized Velium Ore" || item.name == "Calcified Bloodied Ore") &&
                catalog.containersForDrop.count(id)) {
                oldOreMapped = true;
            }
        }
        std::set<std::string> lookupNames;
        for (const eq::Recipe* r : engine.ContainerRecipesForDrop(gildedBuckle)) {
            lookupNames.insert(r->name);
        }
        Check(gildedBuckle != 0 && lookupNames == fofBelts &&
                  namesFor(idsFor("#" + std::to_string(gildedBuckle))) == fofBelts,
              "Item Lookup and '#id' find the containers for the Gilded Belt Buckle item");
        Check(!oldOreMapped, "Generic ores from Torment of Velious to Terror of Luclin are not mapped to containers");

        auto resultTiers = [&](const char* containerName) {
            std::set<std::string> tiers;
            for (const auto& [id, item] : catalog.items) {
                if (item.name != containerName) {
                    continue;
                }
                const auto it = catalog.resultsForContainer.find(id);
                if (it == catalog.resultsForContainer.end()) {
                    continue;
                }
                for (const eq::ContainerResult& result : it->second) {
                    tiers.insert(result.tier);
                }
            }
            return tiers;
        };
        Check(resultTiers("Forlorn Longsword") == std::set<std::string>{"Group", "Raid"},
              "Forlorn Longsword lists Group and Raid finished weapons");
        Check(resultTiers("Forlorn Gem of the Balanced") == std::set<std::string>{"Group"},
              "Forlorn Gem of the Balanced lists the Group augment only");
        int mappedContainers = 0;
        int missingStats = 0;
        for (const auto& [containerId, results] : catalog.resultsForContainer) {
            ++mappedContainers;
            for (const eq::ContainerResult& result : results) {
                if (result.resultItemId <= 0 || result.resultItemId >= 400000 || result.statsJson.empty() ||
                    result.statsJson == "{}") {
                    ++missingStats;
                }
            }
        }
        Check(mappedContainers > 0 && missingStats == 0,
              "Mapped containers have finished items with EQResource stats (" +
                  std::to_string(mappedContainers) + " containers)");
        Check(!catalog.lowestItemIdByNormalizedName.empty() && !catalog.recipeIdsByNormalizedName.empty() &&
                  !catalog.containersForResult.empty(),
              "Catalog builds item-name, recipe-name, and finished-item reverse indexes");
        int parsedStats = 0;
        int reverseMisses = 0;
        for (const auto& [containerId, results] : catalog.resultsForContainer) {
            for (const eq::ContainerResult& result : results) {
                parsedStats += result.stats.valid ? 1 : 0;
                const auto reverse = catalog.containersForResult.find(result.resultItemId);
                if (reverse == catalog.containersForResult.end() ||
                    std::find(reverse->second.begin(), reverse->second.end(), containerId) == reverse->second.end()) {
                    ++reverseMisses;
                }
            }
        }
        Check(parsedStats > 0 && reverseMisses == 0,
              "Container results keep parsed item stats and reverse container indexes");
        int nameIndexMisses = 0;
        int nameIndexChecks = 0;
        for (const auto& entry : catalog.items) {
            if (nameIndexChecks >= 25) {
                break;
            }
            const int resolved = engine.ResolveItemByName(entry.second.name);
            ++nameIndexChecks;
            if (resolved <= 0) {
                ++nameIndexMisses;
            }
        }
        Check(nameIndexChecks > 0 && nameIndexMisses == 0, "ResolveItemByName finds catalog items through the name index");
        const eq::Item* sealPattern = catalog.FindItem(33439);
        const eq::Item* tradeableFlask = catalog.FindItem(13006);
        Check(sealPattern && sealPattern->noTrade && tradeableFlask && !tradeableFlask->noTrade,
              "Catalog marks Seal Pattern as No Trade and Water Flask as tradeable");
        Check(resultTiers("Forlorn Earring of the Acrobat") == std::set<std::string>{"Group", "Raid"},
              "Forlorn Earring of the Acrobat lists Group and Raid finished earrings");
        Check(resultTiers("Forlorn Chalice") == std::set<std::string>{"Group", "Raid"},
              "Forlorn Chalice lists Group and Raid finished range idols");

        auto recipeNamesFor = [&](const std::string& text) { return namesFor(idsFor(text)); };
        Check(recipeNamesFor("Longsword of Mirrored Coins") == std::set<std::string>{"Forlorn Longsword"},
              "'Longsword of Mirrored Coins' finds the Forlorn Longsword container recipe");
        Check(recipeNamesFor("Longbow of Mirrored Coins") == std::set<std::string>{"Forlorn Longbow"},
              "'Longbow of Mirrored Coins' finds the Forlorn Longbow container recipe");
        Check(recipeNamesFor("Balanced Gem of Mirrored Coins") ==
                  std::set<std::string>{"Forlorn Gem of the Balanced"},
              "'Balanced Gem of Mirrored Coins' finds the Forlorn Gem of the Balanced container recipe");
        Check(recipeNamesFor("Acrobat's Earring of Mirrored Coins") ==
                  std::set<std::string>{"Forlorn Earring of the Acrobat"},
              "'Acrobat's Earring of Mirrored Coins' finds the Forlorn Earring of the Acrobat container recipe");
        Check(recipeNamesFor("Chalice of Gilded Thorns") == std::set<std::string>{"Forlorn Chalice"},
              "'Chalice of Gilded Thorns' finds the Forlorn Chalice container recipe");

        auto itemIdByName = [&](const char* name) {
            for (const auto& [id, item] : catalog.items) {
                if (item.name == name) {
                    return id;
                }
            }
            return 0;
        };
        const int longswordResult = itemIdByName("Longsword of Mirrored Coins");
        const int earringResult = itemIdByName("Acrobat's Earring of Mirrored Coins");
        const int chaliceResult = itemIdByName("Chalice of Gilded Thorns");
        Check(longswordResult != 0 &&
                  recipeNamesFor("#" + std::to_string(longswordResult)) == std::set<std::string>{"Forlorn Longsword"},
              "'#id' of Longsword of Mirrored Coins finds the Forlorn Longsword container recipe");
        Check(earringResult != 0 && recipeNamesFor("#" + std::to_string(earringResult)) ==
                                        std::set<std::string>{"Forlorn Earring of the Acrobat"},
              "'#id' of Acrobat's Earring of Mirrored Coins finds the Forlorn Earring container recipe");

        std::set<std::string> lookupLongsword;
        for (const eq::Recipe* r : engine.ContainerRecipesForResult(longswordResult)) {
            lookupLongsword.insert(r->name);
        }
        std::set<std::string> lookupEarring;
        for (const eq::Recipe* r : engine.ContainerRecipesForResult(earringResult)) {
            lookupEarring.insert(r->name);
        }
        std::set<std::string> lookupChalice;
        for (const eq::Recipe* r : engine.ContainerRecipesForResult(chaliceResult)) {
            lookupChalice.insert(r->name);
        }
        Check(lookupLongsword == std::set<std::string>{"Forlorn Longsword"} &&
                  lookupEarring == std::set<std::string>{"Forlorn Earring of the Acrobat"} &&
                  lookupChalice == std::set<std::string>{"Forlorn Chalice"},
              "Item Lookup finds the container recipe for a finished weapon, earring, and idol");
    }

    // Item #20: vendor faction warnings.
    {
        eq::Vendor noted;
        noted.notes = "Faction: Coalition of Tradefolk (Indifferent or better); Outside the city gate at a small camp";
        eq::Vendor plain;
        plain.notes = "Second floor";
        Check(noted.FactionRequirement() == "Coalition of Tradefolk (Indifferent or better)" &&
                  plain.FactionRequirement().empty(),
              "Faction requirement is read from the vendor note");

        int factionVendors = 0;
        int factionLines = 0;
        for (const auto& [vendorId, vendor] : catalog.vendors) {
            if (vendor.FactionRequirement().empty()) {
                continue;
            }
            ++factionVendors;
            for (const auto& [rid, recipe] : catalog.recipes) {
                const auto uses = std::find_if(recipe.components.begin(), recipe.components.end(),
                                               [&](const eq::RecipeComponent& c) {
                                                   const eq::VendorOffer* best = engine.BestOffer(c.itemId, cfg);
                                                   return best && best->vendorId == vendorId;
                                               });
                if (uses == recipe.components.end() || engine.IsKnown(rid)) {
                    continue;
                }
                const eq::Plan plan = engine.BuildPlan({rid}, cfg);
                factionLines += static_cast<int>(std::count_if(
                    plan.shopping.begin(), plan.shopping.end(), [&](const eq::ShoppingLine& s) {
                        return s.vendorId == vendorId && s.faction == vendor.FactionRequirement();
                    }));
                break;
            }
        }
        Check(factionVendors >= 4 && factionLines > 0,
              "Shopping lines from the " + std::to_string(factionVendors) + " faction vendors carry a faction warning");

        eq::Catalog factionCat;
        factionCat.items[9].id = 9;
        factionCat.items[9].name = "Coldain Ore";
        factionCat.items[9].isVendorSold = true;
        factionCat.vendors[1] = {1, "Picky Dwarf", "poknowledge", "The Plane of Knowledge", 0, 0, 0, false,
                                 "Faction: Coldain (Apprehensive or better)"};
        factionCat.vendors[2] = {2, "Friendly Gnome", "freportw", "West Freeport", 0, 0, 0, false, ""};
        eq::VendorOffer picky{1, 9, 10, false, false};
        eq::VendorOffer friendly{2, 9, 50, false, false};
        factionCat.offersByItem[9] = {picky, friendly};
        eq::RecipeEngine factionEngine;
        factionEngine.SetCatalog(&factionCat);
        const eq::VendorOffer* chosen = factionEngine.BestOffer(9, cfg);
        Check(chosen && chosen->vendorId == 2,
              "A vendor without a faction requirement is preferred over a cheaper faction-locked one");
    }

    // Item #19: unknown-recipe CSV export.
    if (bakingSkill) {
        const auto rows = engine.UnknownRecipes(bakingSkill->id, cfg);
        const std::string csv = engine.UnknownCsv(rows);
        const size_t lines = static_cast<size_t>(std::count(csv.begin(), csv.end(), '\n'));
        const bool header = csv.rfind("Skill,Recipe ID,Name,Trivial,Expansion,Source,Counts toward 350,Status,"
                                      "Missing Cost (cp),Missing Cost,EQTC URL,ZAM URL\n",
                                      0) == 0;
        const bool hasLinks = csv.find("eqtraders.com/items/show_item.php?item=") != std::string::npos &&
                              csv.find("allakhazam.com/db/recipe.html?recipe=") != std::string::npos;
        const bool hasBook = std::any_of(rows.begin(), rows.end(), [](const eq::RecipeRow& r) {
            return !r.recipe->recipeBook.empty();
        });
        Check(!rows.empty() && header && lines == rows.size() + 1 && hasLinks &&
                  csv.find(",Baking,") == std::string::npos && csv.find("\nBaking,") != std::string::npos &&
                  (!hasBook || csv.find(",Book: ") != std::string::npos),
              "Unknown list CSV has one line per recipe with skill, source and EQTC/ZAM links (" +
                  std::to_string(rows.size()) + " Baking rows)");
        eq::Recipe quoted;
        quoted.name = "Pie, \"Deluxe\"";
        quoted.recipeBook = "PoK_Baker Haldan_Pies and Pastries";
        Check(eq::RecipeEngine::RecipeSourceText(quoted) == "Book: Pies and Pastries (Baker Haldan, PoK)",
              "Recipe source text names the book, vendor and zone");
    }

    // Item #18: Recent tab ordering (ShareCraft frecency) and persistence.
    {
        const std::int64_t now = 1'800'000'000;
        const std::int64_t day = 86400;
        std::map<int, eq::RecentView> recent;
        eq::RecordRecentView(recent, 1, now - 10 * day); // Opened once, long ago.
        for (int i = 0; i < 6; ++i) {
            eq::RecordRecentView(recent, 2, now - 2 * day); // Opened often, two days ago.
        }
        eq::RecordRecentView(recent, 3, now - 2 * day); // Opened once, two days ago.
        eq::RecordRecentView(recent, 4, now);           // Opened once, just now.
        const auto order = eq::RecentOrder(recent, now);
        const double fresh = eq::RecentScore({now, 1}, now);
        const double expectedFresh = std::pow(1.0 + std::log(2.0), 0.35);
        Check(order == std::vector<int>{4, 2, 3, 1} && std::abs(fresh - expectedFresh) < 1e-9 &&
                  std::abs(eq::RecentScore({now - 3 * day, 1}, now) - expectedFresh / 2.0) < 1e-9,
              "Recent order uses recency x frequency (fresh beats frequent; frequent beats one-off of same age)");

        for (int id = 100; id < 100 + static_cast<int>(eq::kMaxRecentRecipes) + 10; ++id) {
            eq::RecordRecentView(recent, id, now + id);
        }
        Check(recent.size() == eq::kMaxRecentRecipes && recent.count(1) == 0,
              "Recent list keeps only the best " + std::to_string(eq::kMaxRecentRecipes) + " recipes");

        eq::AppConfig saved;
        saved.recentRecipes = {{42, {now, 3}}, {7, {now - day, 1}}};
        eq::AppConfig recentLoaded;
        const auto tmp = std::filesystem::temp_directory_path() / "eq_recent_config_test.json";
        saved.Save(tmp);
        recentLoaded.Load(tmp);
        std::filesystem::remove(tmp);
        Check(recentLoaded.recentRecipes.size() == 2 && recentLoaded.recentRecipes[42].count == 3 &&
                  recentLoaded.recentRecipes[42].lastViewed == now &&
                  recentLoaded.recentRecipes[7].lastViewed == now - day,
              "Recent recipes survive a save and reload of the config file");
    }

    // Item #17: every non-PoK vendor zone has a travel route, and farm-zone spellings resolve.
    {
        std::set<int> sellingVendors;
        for (const auto& [itemId, offers] : catalog.offersByItem) {
            for (const auto& offer : offers) {
                sellingVendors.insert(offer.vendorId);
            }
        }
        std::set<std::string> missingRoutes;
        for (const auto& [id, vendor] : catalog.vendors) {
            if (sellingVendors.count(id) == 0) {
                continue;
            }
            if (vendor.zoneShortName != "poknowledge" && !eq::FindZoneRoute(vendor.zoneShortName) &&
                !eq::FindZoneRoute(vendor.zoneFullName)) {
                missingRoutes.insert(vendor.zoneShortName);
            }
        }
        std::string missingText;
        for (const auto& zone : missingRoutes) {
            missingText += " " + zone;
        }
        Check(missingRoutes.empty(), "Every non-PoK vendor zone has a travel route" +
                                         (missingText.empty() ? std::string() : " (missing:" + missingText + ")"));
        const char* abysmal = eq::FindZoneRoute("The Abysmal Sea");
        Check(abysmal != nullptr && eq::FindZoneRoute("Abysmal Sea") == abysmal &&
                  eq::FindZoneRoute("Halas") != nullptr && eq::FindZoneRoute("Nowhere Special") == nullptr,
              "Farm zone names with or without 'The' find the same route; unknown zones have none");
    }

    // #21: live EverQuest log watcher.
    {
        namespace fs = std::filesystem;
        using eq::LogEvent;
        const auto learnedLine = eq::EQFileParser::ParseLogLine("[Sun Dec 20 17:31:00 2026] You have learned the recipe Bolt of Cloth!\r");
        Check(learnedLine && learnedLine->kind == LogEvent::Kind::LearnedRecipe && learnedLine->name == "Bolt of Cloth",
              "Log: 'You have learned the recipe X!' parses to X");
        const auto madeLine = eq::EQFileParser::ParseLogLine(
            "[Sun Dec 20 17:31:05 2026] You have fashioned the items together to create something new: Fish Fillet.");
        Check(madeLine && madeLine->kind == LogEvent::Kind::Fashioned && madeLine->name == "Fish Fillet",
              "Log: 'fashioned ... something new: X' parses to X");
        const auto skillUp = eq::EQFileParser::ParseLogLine("[Sun Dec 20 17:31:08 2026] You have become better at Jewelry Making! (327)\r");
        Check(skillUp && skillUp->kind == LogEvent::Kind::SkillUp && skillUp->name == "Jewelry Making" &&
                  skillUp->count == 327,
              "Log: 'You have become better at Jewelry Making! (327)' parses skill and value");
        Check(!eq::EQFileParser::ParseLogLine("[Sun Dec 20 17:31:09 2026] You have become better at Baking!") &&
                  !eq::EQFileParser::ParseLogLine("[Sun Dec 20 17:31:09 2026] You have become better at Baking! (abc)"),
              "Log: skill-up lines without a number are ignored");
        Check(!eq::EQFileParser::ParseLogLine("[Sun Dec 20 17:31:06 2026] You lacked the skills to fashion the items together.") &&
                  !eq::EQFileParser::ParseLogLine("[Sun Dec 20 17:31:07 2026] Bob tells you, 'You have learned the recipe Foo!'"),
              "Log: failures and chat that quote the message are ignored");
        const auto gain = [](const char* line, LogEvent::Kind kind, const char* name, int count) {
            const auto e = eq::EQFileParser::ParseLogLine(line);
            return e && e->kind == kind && e->name == name && e->count == count;
        };
        Check(gain("[Sun Dec 20 13:12:48 2026] --You have looted a Cloth Bolt from a hungry predator's corpse.--",
                   LogEvent::Kind::Looted, "Cloth Bolt", 1) &&
                  gain("[Sun Dec 20 13:13:23 2026] --You have looted an Urticaceae from a hungry predator's corpse.--",
                       LogEvent::Kind::Looted, "Urticaceae", 1) &&
                  gain("[Sun Dec 20 13:23:43 2026] --You have looted 3 Gigyn Eye from a fledgling gigyn's corpse.--",
                       LogEvent::Kind::Looted, "Gigyn Eye", 3),
              "Log: '--You have looted a / an / 3 <item> from ...--' parses item and count");
        Check(!eq::EQFileParser::ParseLogLine(
                  "[Wed Dec 16 21:03:26 2026] --Zasanas has looted a Glowing Mirrorshard of Relic from a wax-covered chest .--"),
              "Log: another player's loot is ignored");
        Check(gain("[Sun Dec 20 13:30:00 2026] You have scrounged up a Roots.", LogEvent::Kind::Foraged, "Roots", 1) &&
                  gain("[Sun Dec 20 13:30:01 2026] You have luckily scrounged up some Vegetables.", LogEvent::Kind::Foraged,
                       "Vegetables", 1) &&
                  gain("[Sun Dec 20 13:30:02 2026] You caught a Fresh Fish!", LogEvent::Kind::Fished, "Fresh Fish", 1) &&
                  gain("[Sun Dec 20 13:30:03 2026] You luckily caught 2 Tuna!", LogEvent::Kind::Fished, "Tuna", 2) &&
                  gain("[Sun Dec 20 13:30:04 2026] You picked up an Aged Sebilisian Marble.", LogEvent::Kind::PickedUp,
                       "Aged Sebilisian Marble", 1),
              "Log: forage, fishing and ground-spawn lines parse item and count");
        // Purchase lines copied from a real eqlog (note EverQuest's double space after "for").
        const auto bought = eq::EQFileParser::ParseLogLine(
            "[Sun Dec 20 17:58:25 2026] You purchased 2 Angelica from Alchemist Redsa for  20 platinum 9 gold 9 silver 8 copper.");
        Check(bought && bought->kind == LogEvent::Kind::Purchased && bought->name == "Angelica" && bought->count == 2 &&
                  bought->merchant == "Alchemist Redsa" && bought->priceCp == 20998,
              "Log: 'You purchased 2 Angelica from Alchemist Redsa for 20p 9g 9s 8c' parses count, item, merchant, price");
        const auto boughtStep = eq::EQFileParser::ParseLogLine(
            "[Sun Dec 20 00:47:29 2026] You purchased 1 Smithed Armor Step XII from a tradeskill armor historian for  215 platinum 3 silver 9 copper.");
        Check(boughtStep && boughtStep->name == "Smithed Armor Step XII" && boughtStep->count == 1 &&
                  boughtStep->merchant == "a tradeskill armor historian" && boughtStep->priceCp == 215039,
              "Log: purchase from a lowercase merchant with a missing gold amount parses");
        Check(!eq::EQFileParser::ParseLogLine("[Sun Dec 20 00:47:29 2026] Bob says, 'You purchased 1 Foo from Bar for  1 copper.'"),
              "Log: someone else quoting a purchase is ignored");
        Check(eq::EQFileParser::LogPath("C:/EQ", "Deflub_bristle") == fs::path("C:/EQ") / "Logs" / "eqlog_Deflub_bristle.txt",
              "Log path is <EQ>/Logs/eqlog_<Name_server>.txt");

        const fs::path logFile = fs::temp_directory_path() / "eq_log_watcher_test.txt";
        auto append = [&](const std::string& text) {
            std::ofstream out(logFile, std::ios::binary | std::ios::app);
            out << text;
        };
        fs::remove(logFile);
        append("[Sun Dec 20 10:00:00 2026] You have learned the recipe Old History!\r\n");
        eq::EqLogWatcher logWatcher;
        logWatcher.Start(logFile);
        Check(logWatcher.Poll(0.0).empty(), "Log watcher ignores lines written before it started");
        append("[Sun Dec 20 10:00:01 2026] You have learned the recipe Fresh One!\r\n"
               "[Sun Dec 20 10:00:02 2026] You have fashioned the items together to create something new: Half");
        auto events = logWatcher.Poll(0.0);
        Check(events.size() == 1 && events[0].name == "Fresh One", "Log watcher reads only new complete lines");
        append(" Done.\r\n");
        events = logWatcher.Poll(0.0);
        Check(events.size() == 1 && events[0].kind == LogEvent::Kind::Fashioned && events[0].name == "Half Done",
              "Log watcher finishes a line split across two writes");
        Check(logWatcher.Poll(60.0).empty(), "Log watcher waits for its poll interval");
        fs::remove(logFile);
        append("[Sun Dec 20 11:00:00 2026] You have learned the recipe After Reset!\n");
        events = logWatcher.Poll(0.0);
        Check(events.size() == 1 && events[0].name == "After Reset", "Log watcher starts over when the log is replaced");
        fs::remove(logFile);

        // Dump watcher: one filtered listing, and a reload only once the files stop changing.
        const fs::path watchDir = fs::temp_directory_path() / "eq_dump_watcher_test";
        fs::remove_all(watchDir);
        fs::create_directories(watchDir);
        auto write = [&](const std::string& name, const std::string& text) {
            std::ofstream out(watchDir / name, std::ios::binary | std::ios::app);
            out << text;
        };
        write("Main_srv-Baking-Recipes.txt", "1\tBread\n");
        write("Main_srv-Inventory.txt", "General 1\tWater Flask\t13006\t1\t0\n");
        write("Housing_srv-RealEstate.txt", "ItemName\tID\tCount\n");
        write("Other_far-Inventory.txt", "x\n");
        write("Unticked_srv-Inventory.txt", "x\n");
        write("Main_srv-Notes.txt", "x\n");
        eq::DumpFileWatcher dumpWatcher;
        dumpWatcher.Watch(watchDir, "Main_srv");
        Check(!dumpWatcher.Poll(0.0), "Dump watcher: no change, no reload");
        write("Main_srv-Inventory.txt", "General 2\tWater Flask\t13006\t1\t0\n");
        const bool firstLook = dumpWatcher.Poll(0.0);
        const bool secondLook = dumpWatcher.Poll(0.0);
        Check(!firstLook && secondLook && !dumpWatcher.Poll(0.0),
              "Dump watcher reloads once, after the changed file stays the same for one more check");
        write("Main_srv-Baking-Recipes.txt", "2\tPie\n");
        Check(!dumpWatcher.Poll(0.0), "Dump watcher waits while a file is changing");
        write("Main_srv-Baking-Recipes.txt", "3\tCake\n");
        Check(!dumpWatcher.Poll(0.0) && dumpWatcher.Poll(0.0),
              "Dump watcher keeps waiting until the writes stop, then reloads once");
        write("Other_far-Inventory.txt", "y\n");
        write("Unticked_srv-Inventory.txt", "y\n");
        write("Main_srv-Notes.txt", "y\n");
        Check(!dumpWatcher.Poll(0.0) && !dumpWatcher.Poll(0.0),
              "Dump watcher ignores other servers, unticked alts and unrelated files");
        write("Housing_srv-RealEstate.txt", "Chair\t1\t1\n");
        Check(!dumpWatcher.Poll(0.0) && dumpWatcher.Poll(0.0), "Dump watcher sees same-server real estate files");
        fs::remove_all(watchDir);

        // A learned name resolves to an unknown catalog recipe; adding it to the character's
        // learned list marks it known.
        const eq::Recipe* target = nullptr;
        for (const auto& [id, recipe] : catalog.recipes) {
            if (id > 0 && recipe.countsToward350 && !engine.IsKnown(id)) {
                target = &recipe;
                break;
            }
        }
        Check(target != nullptr, "Found an unknown recipe for the log test");
        if (target) {
            Check(engine.ResolveLearnedRecipe(eq::ToLower(target->name), {}) != 0,
                  "Learned recipe name resolves case-insensitively");
            Check(engine.ResolveLearnedRecipe(target->name, {target->id}) == target->id,
                  "Learned recipe resolves to the preferred (queued) recipe");
            Check(engine.ResolveLearnedRecipe("No Such Recipe Anywhere", {}) == 0, "Unknown names resolve to nothing");
            eq::CharacterState liveState = state;
            eq::RecipeEngine liveEngine;
            liveEngine.SetCatalog(&catalog);
            liveEngine.SetCharacter(&liveState);
            const eq::Tradeskill* skill = catalog.FindTradeskill(target->tradeskillId);
            liveState.learnedBySkill[skill->name].push_back(eq::LearnedRecipe{target->id, target->name});
            liveEngine.SetCharacter(&liveState);
            Check(liveEngine.IsKnown(target->id) && liveEngine.ResolveLearnedRecipe(target->name, {target->id}) != target->id,
                  "A recipe learned from the log counts as known and is not resolved again");
        }

        // AP dump matching uses recipe ID. A mismatched name still counts when the ID is known.
        {
            const eq::LearnedRecipe* learnedCatalog = nullptr;
            const eq::Tradeskill* learnedSkill = nullptr;
            for (const auto& skill : catalog.tradeskills) {
                const auto it = state.learnedBySkill.find(skill.name);
                if (it == state.learnedBySkill.end()) {
                    continue;
                }
                for (const auto& learned : it->second) {
                    if (catalog.recipes.count(learned.id) && !eq::IsPlaceholderRecipeId(learned.id)) {
                        learnedCatalog = &learned;
                        learnedSkill = &skill;
                        break;
                    }
                }
                if (learnedCatalog) {
                    break;
                }
            }
            Check(learnedCatalog != nullptr, "Found a learned catalog recipe for ID matching");
            if (learnedCatalog && learnedSkill) {
                eq::CharacterState idState = state;
                for (auto& learned : idState.learnedBySkill[learnedSkill->name]) {
                    if (learned.id == learnedCatalog->id) {
                        learned.name = "Not The Catalog Name";
                    }
                }
                eq::RecipeEngine idEngine;
                idEngine.SetCatalog(&catalog);
                idEngine.SetCharacter(&idState);
                Check(idEngine.IsKnown(learnedCatalog->id),
                      "A dump recipe stays known when the ID matches and the name does not");
            }
        }

        // Placeholder catalog IDs still match a dump by name, because the dump has the real game ID.
        {
            const eq::Recipe* placeholder = nullptr;
            for (const auto& [id, recipe] : catalog.recipes) {
                if (eq::IsPlaceholderRecipeId(id) && recipe.countsToward350) {
                    placeholder = &recipe;
                    break;
                }
            }
            Check(placeholder != nullptr, "Found a counting recipe with a placeholder ID");
            if (placeholder) {
                const eq::Tradeskill* skill = catalog.FindTradeskill(placeholder->tradeskillId);
                eq::CharacterState placeholderState = state;
                placeholderState.learnedBySkill[skill->name].push_back(
                    eq::LearnedRecipe{123456789, placeholder->name});
                eq::RecipeEngine placeholderEngine;
                placeholderEngine.SetCatalog(&catalog);
                placeholderEngine.SetCharacter(&placeholderState);
                Check(placeholderEngine.IsKnown(placeholder->id),
                      "A placeholder recipe matches a dump row by name");
            }
        }

        // A real catalog ID must not be marked learned just because a dump row shares its name.
        {
            const eq::Recipe* unknownReal = nullptr;
            for (const auto& [id, recipe] : catalog.recipes) {
                if (id > 0 && !eq::IsPlaceholderRecipeId(id) && recipe.countsToward350 && !engine.IsKnown(id)) {
                    unknownReal = &recipe;
                    break;
                }
            }
            Check(unknownReal != nullptr, "Found an unknown recipe with a real ID");
            if (unknownReal) {
                const eq::Tradeskill* skill = catalog.FindTradeskill(unknownReal->tradeskillId);
                eq::CharacterState nameState = state;
                nameState.learnedBySkill[skill->name].push_back(eq::LearnedRecipe{987654321, unknownReal->name});
                eq::RecipeEngine nameEngine;
                nameEngine.SetCatalog(&catalog);
                nameEngine.SetCharacter(&nameState);
                Check(!nameEngine.IsKnown(unknownReal->id),
                      "A real catalog recipe stays unknown when only the dump name matches");
            }
        }

        // Same-name recipes with different real IDs stay distinct.
        {
            const auto left = catalog.recipes.find(66793);
            const auto right = catalog.recipes.find(74843);
            Check(left != catalog.recipes.end() && right != catalog.recipes.end() &&
                      left->second.name == right->second.name,
                  "Poisonmaking has two Anger of the Shissar XXIII recipes");
            if (left != catalog.recipes.end() && right != catalog.recipes.end()) {
                eq::CharacterState poisonState = state;
                poisonState.learnedBySkill["Poisonmaking"].push_back(
                    eq::LearnedRecipe{left->second.id, left->second.name});
                eq::RecipeEngine poisonEngine;
                poisonEngine.SetCatalog(&catalog);
                poisonEngine.SetCharacter(&poisonState);
                Check(poisonEngine.IsKnown(left->second.id) && !poisonEngine.IsKnown(right->second.id),
                      "Learning one same-name poison recipe does not mark the other learned");
            }
        }

        // A purchase from the log goes into the bags, so the shopping list shrinks.
        eq::CharacterState buyState = state;
        eq::RecipeEngine buyEngine;
        buyEngine.SetCatalog(&catalog);
        buyEngine.SetCharacter(&buyState);
        const eq::Tradeskill* bakingForBuy = catalog.FindTradeskillByName("Baking");
        const auto buyIds = bakingForBuy ? buyEngine.SelectNextSkillPoint(bakingForBuy->id, cfg) : std::vector<int>{};
        const eq::Plan before = buyEngine.BuildPlan(buyIds, cfg);
        Check(!before.shopping.empty(), "Purchase test plan has something to buy");
        if (!before.shopping.empty()) {
            const eq::ShoppingLine line = before.shopping.front();
            Check(buyEngine.ResolveItemByName(eq::ToLower(line.itemName), &before) == line.itemId &&
                      buyEngine.ResolveItemByName(line.itemName) != 0 &&
                      buyEngine.ResolveItemByName("No Such Item Anywhere") == 0,
                  "Bought item names resolve to the shopping line's item (and unknown names to nothing)");
            const int boughtCount = line.count > 1 ? line.count - 1 : line.count;
            buyState.inventory.push_back({"Bought (EverQuest log)", line.itemName, line.itemId, boughtCount,
                                          eq::InventoryBucket::Inventory});
            buyState.RebuildHoldings();
            buyEngine.SetCharacter(&buyState);
            const eq::Plan after = buyEngine.BuildPlan(buyIds, cfg);
            int stillToBuy = 0;
            for (const auto& s : after.shopping) {
                stillToBuy += s.itemId == line.itemId ? s.count : 0;
            }
            Check(stillToBuy == line.count - boughtCount,
                  "Buying " + std::to_string(boughtCount) + " of " + std::to_string(line.count) + " " + line.itemName +
                      " leaves " + std::to_string(stillToBuy) + " on the shopping list");
        }
    }

    int countingWithoutData = 0;
    int countingWithoutOutput = 0;
    for (const auto& [id, recipe] : catalog.recipes) {
        if (recipe.countsToward350 && !recipe.HasComponentData()) {
            ++countingWithoutData;
        }
        if (recipe.countsToward350 && recipe.outputItemId <= 0) {
            ++countingWithoutOutput;
        }
    }
    Check(countingWithoutData == 0,
          "Every counting recipe has component data (" + std::to_string(countingWithoutData) + " missing)");
    Check(countingWithoutOutput == 0,
          "Every counting recipe has an output item id (" + std::to_string(countingWithoutOutput) + " missing)");

    {
        const eq::Recipe* sample = nullptr;
        for (const auto& [id, recipe] : catalog.recipes) {
            if (recipe.HasComponentData() && bakingSkill && recipe.tradeskillId == bakingSkill->id) {
                sample = &recipe;
                break;
            }
        }
        Check(sample != nullptr, "Found a Baking recipe to test skip filtering");
        if (sample) {
            eq::AppConfig skipCfg = cfg;
            skipCfg.appMode = eq::AppMode::Crafting;
            skipCfg.skipUserSkipped = true;
            skipCfg.userSkippedRecipes.insert(sample->id);
            const auto listed = engine.AllRecipes(bakingSkill->id, skipCfg);
            const bool hidden = std::none_of(listed.begin(), listed.end(),
                                             [&](const eq::RecipeRow& row) { return row.recipe->id == sample->id; });
            skipCfg.userSkippedRecipes.erase(sample->id);
            skipCfg.userSkippedRecipes.insert(sample->id + 1);
            const auto afterSwap = engine.AllRecipes(bakingSkill->id, skipCfg);
            const bool shownAgain = std::any_of(afterSwap.begin(), afterSwap.end(),
                                                [&](const eq::RecipeRow& row) { return row.recipe->id == sample->id; });
            Check(hidden && shownAgain, "Skip hides a recipe, and swapping the skipped id brings it back even when the skip count stays the same");
        }
    }

    std::printf("\n%s: %d failure(s)\n", g_failures == 0 ? "OK" : "FAILED", g_failures);
    return g_failures == 0 ? 0 : 1;
}
