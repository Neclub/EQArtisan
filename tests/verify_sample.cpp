// Command-line check of the parser, database and planner against real
// EverQuest output files.
//
//   eq_verify --db data/eq_tradeskills.db --dir <folder with dumps> --character Name_server

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "core/Currency.hpp"
#include "core/TextUtil.hpp"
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

    // Currency math.
    Check(eq::FormatCopper(12345) == "12pp 3gp 4sp 5cp", "FormatCopper(12345) = 12pp 3gp 4sp 5cp");
    Check(eq::FormatCopper(0) == "0cp", "FormatCopper(0) = 0cp");
    Check(eq::ToCopper(1, 2, 3, 4) == 1234, "ToCopper(1,2,3,4) = 1234");

    // Progress formulas from System.md.
    eq::Tradeskill baking{5, "Baking", 300, 350, 14, false};
    const eq::SkillProgress p28 = eq::ComputeProgress(baking, 28);
    Check(p28.postCapPoints == 2 && p28.effectiveSkill == 302 && p28.recipesToNextPoint == 14 &&
              p28.recipesToMaxCap == 672,
          "Baking with 28 known = 302, 14 to next point, 672 to max");
    const eq::SkillProgress pMax = eq::ComputeProgress(baking, 800);
    Check(pMax.postCapPoints == 50 && pMax.isMaxed && pMax.recipesToNextPoint == 0 && pMax.recipesToMaxCap == 0,
          "Baking with 800 known is capped at 350");
    eq::Tradeskill fishing{1, "Fishing", 200, 250, 2, false};
    Check(eq::ComputeProgress(fishing, 2).effectiveSkill == 201, "Fishing with 2 known = 201");

    // Front-loaded skills, checked against in-game skill on a live character.
    eq::Tradeskill smithing{9, "Blacksmithing", 300, 350, 39, false};
    eq::Tradeskill pottery{10, "Pottery", 300, 350, 40, false};
    eq::Tradeskill tailoringSkill{11, "Tailoring", 300, 350, 42, false};
    Check(eq::ComputeProgress(smithing, 833).effectiveSkill == 311, "Blacksmithing with 833 known = 311");
    Check(eq::ComputeProgress(pottery, 1229).effectiveSkill == 312, "Pottery with 1229 known = 312");
    Check(eq::ComputeProgress(tailoringSkill, 1451).effectiveSkill == 312, "Tailoring with 1451 known = 312");
    const eq::SkillProgress smithMax = eq::ComputeProgress(smithing, 1939);
    Check(smithMax.isMaxed && smithMax.recipesToMaxCap == 0 && eq::ComputeProgress(smithing, 1938).postCapPoints == 49,
          "Blacksmithing reaches 350 at exactly 1939 known");
    Check(eq::ComputeProgress(smithing, 0).effectiveSkill == 300 && eq::RecipesForPoints(smithing, 1) > 0,
          "Blacksmithing with 0 known = 300");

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
    const auto hammer = state.holdingsById.find(95056);
    Check(hammer != state.holdingsById.end() && hammer->second.keyring == 1,
          "Equipment keyring tool (Blacksmith's Adamantine Hammer) is counted");

    // Engine.
    eq::RecipeEngine engine;
    engine.SetCatalog(&catalog);
    engine.SetCharacter(&state);
    eq::AppConfig cfg;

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
    }

    const auto waterFlask = engine.BestOffer(13006, cfg);
    Check(waterFlask && waterFlask->priceCp == 10 &&
              catalog.vendors.at(waterFlask->vendorId).zoneShortName == "poknowledge",
          "Water Flask is sold in PoK for 10cp");

    int countingWithoutData = 0;
    for (const auto& [id, recipe] : catalog.recipes) {
        if (recipe.countsToward350 && !recipe.HasComponentData()) {
            ++countingWithoutData;
        }
    }
    Check(countingWithoutData == 0,
          "Every counting recipe has component data (" + std::to_string(countingWithoutData) + " missing)");

    std::printf("\n%s: %d failure(s)\n", g_failures == 0 ? "OK" : "FAILED", g_failures);
    return g_failures == 0 ? 0 : 1;
}
