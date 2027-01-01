// Recipes area (Unknown, Known, Favorites, Recent, Tools tables) and Item Lookup.

#include "ui/MainWindowUtil.hpp"

#include <string_view>

namespace eq {

using namespace mwutil;

namespace {

int CompareInt(std::int64_t a, std::int64_t b) {
    return (a > b) - (a < b);
}

int StatusRank(Craftability c) {
    return c == Craftability::ScribeBook ? -1 : static_cast<int>(c);
}

int LinkRank(const Recipe& recipe) {
    return (recipe.eqtcItemId > 0 ? 1 : 0) + (recipe.zamRecipeId > 0 ? 2 : 0);
}

// Reads the table's current sort. False when the user has cleared sorting (SortTristate).
bool CurrentTableSort(int& column, bool& ascending) {
    ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs();
    if (!specs || specs->SpecsCount <= 0) {
        return false;
    }
    column = static_cast<int>(specs->Specs[0].ColumnUserID);
    ascending = specs->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
    specs->SpecsDirty = false;
    return true;
}

int CatalogRank(const KnownRow& row) {
    if (!row.recipe) {
        return 0;
    }
    return row.recipe->isCultural ? 1 : 2;
}

std::string ToolBuyAt(const ToolRow& tool) {
    if (!tool.vendors.empty()) {
        return tool.vendors.front().vendorName;
    }
    if (tool.farmAction == "Vendor") {
        return tool.farmZone.empty() ? std::string("Vendor") : tool.farmZone;
    }
    return {};
}

std::int64_t ToolPrice(const ToolRow& tool) {
    if (tool.vendors.empty()) {
        return -1;
    }
    const ShoppingLine& best = tool.vendors.front();
    if (best.isFree) {
        return 0;
    }
    return best.priceEachCp > 0 ? best.priceEachCp : -1;
}

std::string ToolMakeOrFarm(const ToolRow& tool) {
    if (!tool.makers.empty()) {
        return tool.makers.front()->name;
    }
    if (!tool.farmAction.empty() && tool.farmAction != "Vendor") {
        return tool.farmAction + tool.farmZone;
    }
    return {};
}

} // namespace

void MainWindow::DrawRecipeLinks(const Recipe& recipe, bool withItemLink) {
    char url[160];
    bool any = false;
    if (recipe.eqtcItemId > 0) {
        std::snprintf(url, sizeof(url), "https://eqtraders.com/items/show_item.php?item=%d", recipe.eqtcItemId);
        ImGui::TextLinkOpenURL("EQTC", url);
        any = true;
    }
    if (recipe.zamRecipeId > 0) {
        if (any) {
            SameLineIfFits(ImGui::CalcTextSize("ZAM").x);
        }
        std::snprintf(url, sizeof(url), "https://everquest.allakhazam.com/db/recipe.html?recipe=%d",
                      recipe.zamRecipeId);
        ImGui::TextLinkOpenURL("ZAM", url);
        any = true;
    }
    // The finished item's EQResource page. Real EverQuest item ids are below 400,000; a few
    // catalog placeholders are far above that and have no page.
    if (withItemLink && recipe.outputItemId > 0 && recipe.outputItemId < 400000) {
        if (any) {
            SameLineIfFits(ImGui::CalcTextSize("EQResource").x);
        }
        std::snprintf(url, sizeof(url), "https://items.eqresource.com/items.php?id=%d", recipe.outputItemId);
        ImGui::TextLinkOpenURL("EQResource", url);
        ImGui::SetItemTooltip("Open the finished item on EQResource");
        any = true;
    }
    if (!any) {
        ImGui::TextDisabled("-");
    }
}

void MainWindow::DrawComponentTooltip(const Recipe& recipe) {
    ImGui::Text("%s (trivial %s, %s)", recipe.name.c_str(), TrivialText(recipe.trivial).c_str(),
                recipe.container.empty() ? "no container listed" : recipe.container.c_str());
    if (!recipe.HasComponentData()) {
        ImGui::TextColored(kGrey, "No component data in the catalog for this recipe.");
        return;
    }
    for (const auto& comp : recipe.components) {
        const int have = engine_.Available(comp.itemId, cfg_);
        const int need = comp.isReturned ? 1 : comp.quantity;
        const ImVec4 color = have >= need ? kGreen : (engine_.BestOffer(comp.itemId, cfg_) ? kYellow : kOrange);
        ImGui::TextColored(color, "%d x %s%s  (have %d)", comp.quantity, comp.itemName.c_str(),
                           comp.isReturned ? " [returned]" : "", have);
    }
}

void MainWindow::DrawRecipes() {
    if (!ImGui::Begin(kRecipesWindow)) {
        ImGui::End();
        return;
    }
    const Tradeskill* skill = catalog_.FindTradeskill(cfg_.selectedTradeskill);

    ui::PushBold(1.25f);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
    const bool allSkills = cfg_.selectedTradeskill == kAllTradeskills;
    const bool skillComboOpen =
        ImGui::BeginCombo("##tradeskill", skill ? skill->name.c_str() : (allSkills ? "All tradeskills" : "Select skill"));
    ui::PopBold();
    if (skillComboOpen) {
        if (ImGui::Selectable("All tradeskills", allSkills)) {
            cfg_.selectedTradeskill = kAllTradeskills;
        }
        ImGui::Separator();
        for (const auto& t : catalog_.tradeskills) {
            if (!IsSkillShown(t)) {
                continue;
            }
            if (ImGui::Selectable(t.name.c_str(), t.id == cfg_.selectedTradeskill)) {
                cfg_.selectedTradeskill = t.id;
            }
        }
        ImGui::EndCombo();
    }

    if (skill) {
        const SkillProgress p = engine_.Progress(skill->id);
        ImGui::SameLine(0.0f, ImGui::GetFontSize());
        ImGui::AlignTextToFramePadding();
        ImGui::Text("Skill %d / %d", p.effectiveSkill, skill->maxCap);
        ImGui::SameLine(0.0f, ImGui::GetFontSize());
        ImGui::TextDisabled("Known");
        ImGui::SameLine();
        ImGui::Text("%d", p.knownCount);
    }
    if (skill && !Crafting()) {
        const SkillProgress p = engine_.Progress(skill->id);
        ImGui::SameLine(0.0f, ImGui::GetFontSize());
        ImGui::TextDisabled("Not learned");
        ImGui::SameLine();
        ImGui::Text("%d", p.catalogUnknown);

        const float fraction = static_cast<float>(p.postCapPoints) / static_cast<float>(kMaxPostCapPoints);
        char overlay[96];
        std::snprintf(overlay, sizeof(overlay), "%d / %d post-cap points   |   %d recipes to next point",
                      p.postCapPoints, kMaxPostCapPoints, p.recipesToNextPoint);
        ui::ColoredProgress(fraction, kGold, overlay);
    }

    // Filters.
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Expansion");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0f);
    if (ImGui::BeginCombo("##expansion", cfg_.expansionFilter.empty() ? "All" : cfg_.expansionFilter.c_str())) {
        if (ImGui::Selectable("All", cfg_.expansionFilter.empty())) {
            cfg_.expansionFilter.clear();
        }
        for (const auto& e : expansions_) {
            if (ImGui::Selectable(e.c_str(), e == cfg_.expansionFilter)) {
                cfg_.expansionFilter = e;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(0.0f, ImGui::GetFontSize());
    ImGui::TextDisabled("Trivial");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
    ImGui::DragIntRange2("##trivial", &cfg_.minTrivial, &cfg_.maxTrivial, 1.0f, 0, 1000);
    ImGui::SetItemTooltip("Drag or double-click to type the lowest and highest trivial to show.");
    ImGui::SameLine(0.0f, ImGui::GetFontSize());
    ImGui::TextDisabled("Source");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.5f);
    const char* sources[] = {"Any", "Recipe books", "Freebie NPCs"};
    int source = static_cast<int>(cfg_.sourceFilter);
    if (ImGui::Combo("##source", &source, sources, IM_ARRAYSIZE(sources))) {
        cfg_.sourceFilter = static_cast<RecipeSourceFilter>(source);
    }
    ImGui::SetItemTooltip("Recipe books are scribed from PoK vendors. Freebie NPCs hand out recipes\n"
                          "(Crescent Reach, Abysmal Sea). Both are easy unknown recipes to pick up first.");
    ImGui::SameLine(0.0f, ImGui::GetFontSize());
    ImGui::Checkbox("Uses my drops", &cfg_.usesMyDrops);
    ImGui::SetItemTooltip("Only show recipes that consume at least one non-vendor item you already own -\n"
                          "ignores common merchant items such as Water Flask so you can clear bank clutter.");
    ImGui::SameLine(0.0f, ImGui::GetFontSize());
    if (ImGui::Button(ui::WithIcon(Icon::Filter, "Planning options").c_str())) {
        ImGui::OpenPopup("planningOptions");
    }
    if (ImGui::BeginPopup("planningOptions")) {
        ui::Heading("Planning options");
        bool recursive = cfg_.subCombineMode == SubCombineMode::Recursive;
        if (OptionCheckbox("Recursive sub-combines", &recursive,
                           "Components not sold anywhere are crafted from their own recipes, and those "
                           "ingredients are planned instead.")) {
            cfg_.subCombineMode = recursive ? SubCombineMode::Recursive : SubCombineMode::Direct;
        }
        ImGui::Checkbox("I can cast enchant spells", &cfg_.canCastEnchant);
        HelpMarker("Plan Enchanter metal and clay enchantments (Enchant Silver, Enchant Clay, etc.) as an "
                   "Enchant step using the plain bar. Never changes 350 skill counts.\n"
                   "Not set: Enchanted Refined/Honed bars still plan the Refined/Honed bar to hand to an Enchanter.");
        OptionCheckbox("Batch reservation", &cfg_.batchReservation,
                       "An item you own is only used once across the whole plan. Turn off to check each "
                       "recipe against your full inventory.");
        ImGui::BeginDisabled(Crafting());
        OptionCheckbox("Craft book recipes", &cfg_.craftBookRecipes,
                       Crafting() ? "Crafting mode always crafts book recipes."
                                  : "Off: recipes taught by a recipe book show as 'Scribe book' and stay off the "
                                    "shopping list. Turn on to craft them anyway.");
        ImGui::EndDisabled();
        OptionCheckbox("Skip bugged", &cfg_.skipBugged, "Hide recipes the catalog flags as bugged.");
        OptionCheckbox("Skip skipped", &cfg_.skipUserSkipped, "Hide recipes you marked with Skip.");
        ImGui::EndPopup();
    }

    if (skill && !Crafting() && ImGui::CollapsingHeader("Recipe books and freebie NPCs")) {
        const auto reminders = engine_.Reminders(skill->id, cfg_);
        if (reminders.empty()) {
            ImGui::TextDisabled("No unscribed books or freebie recipes left for this skill.");
        }
        for (const auto& r : reminders) {
            std::string label = r.label;
            std::replace(label.begin(), label.end(), '_', ' ');
            ImGui::BulletText("%s %s - %d unknown recipe%s", r.isBook ? "Book:" : "Freebie:", label.c_str(),
                              r.unknownRecipes, r.unknownRecipes == 1 ? "" : "s");
        }
    }

    if (ImGui::BeginTabBar("recipeTabs")) {
        char unknownLabel[64];
        std::snprintf(unknownLabel, sizeof(unknownLabel), "%s (%zu)###unknown",
                      Crafting() ? "All recipes" : "Unknown", unknownRows_.size());
        if (ImGui::BeginTabItem(unknownLabel)) {
            DrawUnknownTable();
            ImGui::EndTabItem();
        }
        char knownLabel[64];
        std::snprintf(knownLabel, sizeof(knownLabel), "Known (%zu)###known", knownRows_.size());
        if (ImGui::BeginTabItem(knownLabel)) {
            DrawKnownTable();
            ImGui::EndTabItem();
        }
        char favoritesLabel[64];
        std::snprintf(favoritesLabel, sizeof(favoritesLabel), "Favorites (%zu)###favorites",
                      cfg_.favoriteRecipes.size());
        if (ImGui::BeginTabItem(favoritesLabel)) {
            DrawFavoritesTable();
            ImGui::EndTabItem();
        }
        char recentLabel[64];
        std::snprintf(recentLabel, sizeof(recentLabel), "Recent (%zu)###recent", cfg_.recentRecipes.size());
        if (ImGui::BeginTabItem(recentLabel)) {
            DrawRecentTable();
            ImGui::EndTabItem();
        }
        char toolsLabel[64];
        std::snprintf(toolsLabel, sizeof(toolsLabel), "Tools (%zu)###tools", toolRows_.size());
        if (ImGui::BeginTabItem(toolsLabel)) {
            DrawToolsTable();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    DrawRecipeFarmPopup();
    ImGui::End();
}

void MainWindow::DrawRecipeStatus(const Recipe& recipe, Craftability status) {
    if (status != Craftability::NeedsFarm) {
        ui::Pill(CraftabilityLabel(status), StatusColor(status));
        return;
    }
    if (ui::PillButton(CraftabilityLabel(status), StatusColor(status))) {
        farmPopupRecipe_ = recipe.id;
        farmPopupKey_.clear();
        farmPopupRequested_ = true;
    }
    ImGui::SetItemTooltip("Click to see the materials you need to farm.");
}

void MainWindow::DrawRecipeFarmPopup() {
    constexpr const char* kPopup = "Needs Farming###recipeFarmList";
    if (farmPopupRecipe_ == 0) {
        return;
    }
    // Rebuild when the character, inventory or settings change, so the list never points at stale data.
    const std::string key = rowsKey_ + '|' + std::to_string(farmPopupRecipe_);
    if (key != farmPopupKey_) {
        farmPopupKey_ = key;
        farmPopupGuide_ = engine_.BuildCraftGuides({farmPopupRecipe_}, cfg_);
    }
    if (farmPopupRequested_) {
        farmPopupRequested_ = false;
        ImGui::OpenPopup(kPopup);
    }
    if (farmPopupGuide_.empty()) {
        farmPopupRecipe_ = 0;
        return;
    }
    DrawFarmingPopup(kPopup, farmPopupGuide_.front());
    if (!ImGui::IsPopupOpen(kPopup)) {
        farmPopupRecipe_ = 0;
        farmPopupGuide_.clear();
        farmPopupKey_.clear();
    }
}

void MainWindow::DrawUnknownTable() {
    if (ImGui::Button("Queue visible")) {
        const int limit = kPlanLimits[planLimitIndex_];
        int added = 0;
        for (const auto& row : unknownRows_) {
            if (limit > 0 && added >= limit) {
                break;
            }
            if (row.status != Craftability::NoData && !InQueue(row.recipe->id)) {
                QueueAdd(row.recipe->id);
                ++added;
            }
        }
        SetStatus("Queued " + std::to_string(added) + " recipes");
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 4.0f);
    ImGui::Combo("##limit", &planLimitIndex_, kPlanLimitLabels, IM_ARRAYSIZE(kPlanLimitLabels));
    ImGui::SetItemTooltip("How many visible recipes 'Queue visible' adds, and how many the 'Visible list' plan uses.");
    ImGui::SameLine();
    ImGui::BeginDisabled(unknownRows_.empty());
    if (ImGui::Button("Export CSV")) {
        SaveExport(Crafting() ? "recipes" : "unknown", engine_.UnknownCsv(unknownRows_));
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Save this list (with the current filters and sort) to exports\\ as a CSV file:\n"
                          "skill, name, trivial, expansion, source, missing cost, and EQTC/ZAM links.");
    const bool allSkills = cfg_.selectedTradeskill == kAllTradeskills;
    if (!Crafting()) {
        ImGui::SameLine();
        ImGui::BeginDisabled(allSkills);
        if (ui::PrimaryButton(ui::WithIcon(Icon::Add, "+1 Skill Point").c_str())) {
            const auto picked = engine_.SelectNextSkillPoint(cfg_.selectedTradeskill, cfg_);
            undoQueueAvailable_ = false;
            for (int id : picked) {
                cfg_.queuedRecipes.insert(id);
            }
            planSource_ = PlanSource::Queue;
            const Tradeskill* skill = catalog_.FindTradeskill(cfg_.selectedTradeskill);
            SetStatus(picked.empty()
                          ? std::string("Nothing to add: skill is maxed or no recipes with data match the filters")
                          : "Queued " + std::to_string(picked.size()) + " cheapest recipes for the next " +
                                (skill ? skill->name : std::string("skill")) + " point");
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip(allSkills ? "Pick a single tradeskill to use +1 Skill Point."
                                        : "Queue the cheapest unknown recipes (craftable now first, then cheapest to "
                                          "buy)\nneeded for the next post-cap point in the selected tradeskill.");

        auto queueScanButton = [&](const char* label, bool allowVendorBuys, const char* tooltip) {
            const float needed = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f +
                                 ImGui::GetStyle().ItemSpacing.x;
            if (ImGui::GetContentRegionAvail().x >= needed) {
                ImGui::SameLine();
            }
            if (ImGui::Button(label)) {
                const auto picked = engine_.SelectCraftableSet(cfg_.selectedTradeskill, cfg_, allowVendorBuys);
                undoQueueAvailable_ = false;
                for (int id : picked) {
                    cfg_.queuedRecipes.insert(id);
                }
                planSource_ = PlanSource::Queue;
                const Tradeskill* skill = catalog_.FindTradeskill(cfg_.selectedTradeskill);
                const std::string scope = allSkills ? "all available skills"
                                                    : (skill ? skill->name : std::string("selected skill"));
                SetStatus(picked.empty() ? "No additional craftable recipes found in " + scope
                                         : "Queued " + std::to_string(picked.size()) + " craftable recipe" +
                                               (picked.size() == 1 ? "" : "s") + " in " + scope);
            }
            ImGui::SetItemTooltip("%s", tooltip);
        };
        queueScanButton("Queue all I can make", false,
                        "Scan unknown recipes (easiest trivial first) and queue the largest set you can\n"
                        "combine right now from owned stock alone without double-counting shared items.");
        queueScanButton("Queue all I can make with vendor items", true,
                        "Scan unknown recipes (easiest trivial first) and queue the largest set you can\n"
                        "combine from owned stock plus vendor-sold items (respecting 'PoK only') without\n"
                        "double-counting shared drops.");
    }
    {
        const float clearWidth = ImGui::CalcTextSize("Clear queue").x + ImGui::GetFontSize() * 10.0f;
        if (ImGui::GetContentRegionAvail().x >= clearWidth) {
            ImGui::SameLine();
        }
    }
    ImGui::BeginDisabled(QueueSize() == 0);
    if (ui::DangerButton(ui::WithIcon(Icon::Delete, "Clear queue").c_str())) {
        QueueClear();
        SetStatus("Queue cleared");
    }
    ImGui::SameLine();
    if (ui::PrimaryButton("Crafting guide")) {
        OpenQueueGuide();
    }
    ImGui::SetItemTooltip("Step through every queued recipe, sub-combines included.");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%zu queued", QueueSize());
    const ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter |
                                  ImGuiTableFlags_BordersV | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY |
                                  ImGuiTableFlags_Hideable | ImGuiTableFlags_Reorderable;
    if (!ImGui::BeginTable("unknown", 11, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Q", ImGuiTableColumnFlags_WidthFixed, 0.0f, 99);
    ImGui::TableSetupColumn("Fav", ImGuiTableColumnFlags_WidthFixed, 0.0f, 96);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.0f, 0);
    ImGui::TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthFixed, 0.0f, 6);
    ImGui::TableSetupColumn("Trivial", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultSort, 0.0f, 1);
    ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 0.0f, 2);
    ImGui::TableSetupColumn("Missing cost", ImGuiTableColumnFlags_WidthFixed, 0.0f, 3);
    ImGui::TableSetupColumn("Container", ImGuiTableColumnFlags_WidthFixed, 0.0f, 4);
    ImGui::TableSetupColumn("Expansion", ImGuiTableColumnFlags_WidthFixed, 0.0f, 5);
    ImGui::TableSetupColumn("Links", ImGuiTableColumnFlags_WidthFixed, 0.0f, 98);
    ImGui::TableSetupColumn("Skip", ImGuiTableColumnFlags_WidthFixed, 0.0f, 97);
    ImGui::TableSetColumnEnabled(3, allSkills);
    ImGui::TableHeadersRow();

    if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs()) {
        if (specs->SpecsDirty && specs->SpecsCount > 0) {
            sortColumn_ = static_cast<int>(specs->Specs[0].ColumnUserID);
            sortAscending_ = specs->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
            SortRows();
            specs->SpecsDirty = false;
        }
    }

    int skipRequest = 0;
    int unskipRequest = 0;
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(unknownRows_.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const RecipeRow& row = unknownRows_[static_cast<size_t>(i)];
            const Recipe& r = *row.recipe;
            ImGui::PushID(r.id);
            ImGui::TableNextRow();

            ImGui::TableNextColumn();
            bool queued = InQueue(r.id);
            if (ImGui::Checkbox("##q", &queued)) {
                if (queued) {
                    QueueAdd(r.id);
                } else {
                    QueueRemove(r.id);
                }
            }
            ImGui::TableNextColumn();
            FavoriteToggle(r.id);

            ImGui::TableNextColumn();
            if (ImGui::Selectable(r.name.c_str(), selectedRecipe_ == r.id, ImGuiSelectableFlags_AllowOverlap)) {
                OpenGuide(r.id);
            }
            if (ImGui::BeginItemTooltip()) {
                DrawComponentTooltip(r);
                if (cfg_.showRecipeResults && catalog_.resultsForContainer.count(r.outputItemId)) {
                    ImGui::Separator();
                    DrawContainerResultCards(r.outputItemId);
                }
                ImGui::EndTooltip();
            }
            if (Crafting() && engine_.IsKnown(r.id)) {
                ImGui::SameLine();
                ui::Pill("learned", kGreen);
            }
            if (r.isCultural) {
                ImGui::SameLine();
                const std::string cultural = "cultural " + r.reqRace;
                ui::Pill(cultural.c_str(), kGrey);
            }

            if (ImGui::TableNextColumn()) {
                ImGui::TextUnformatted(SkillName(r.tradeskillId).c_str());
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(TrivialText(r.trivial).c_str());
            ImGui::TableNextColumn();
            DrawRecipeStatus(r, row.status);
            ImGui::TableNextColumn();
            if (row.status == Craftability::BuyMissing || row.missingCostCp > 0) {
                ImGui::TextUnformatted(FormatCopper(row.missingCostCp).c_str());
            } else {
                ImGui::TextDisabled("-");
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.container.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.expansion.c_str());
            ImGui::TableNextColumn();
            DrawRecipeLinks(r);
            ImGui::TableNextColumn();
            if (cfg_.userSkippedRecipes.count(r.id)) {
                if (ImGui::SmallButton("Unskip")) {
                    unskipRequest = r.id;
                }
            } else if (ImGui::SmallButton("Skip")) {
                skipRequest = r.id;
            }
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
    if (skipRequest != 0) {
        cfg_.userSkippedRecipes.insert(skipRequest);
        ++skippedRevision_;
        QueueRemove(skipRequest);
        SetStatus("Skipped recipe " + std::to_string(skipRequest) + ". Untick 'Skip skipped' to see it again.");
    }
    if (unskipRequest != 0) {
        cfg_.userSkippedRecipes.erase(unskipRequest);
        ++skippedRevision_;
        SetStatus("Recipe " + std::to_string(unskipRequest) + " is no longer skipped.");
    }
}

void MainWindow::DrawKnownTable() {
    if (!characterLoaded_) {
        ImGui::TextDisabled("Select a character to see learned recipes.");
        return;
    }
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
    ImGui::SetNextItemAllowOverlap();
    InputString("##knownFilter", ui::WithIcon(Icon::Search, "Filter known recipes").c_str(), knownFilter_);
    const ImVec2 knownMin = ImGui::GetItemRectMin();
    const ImVec2 knownMax = ImGui::GetItemRectMax();
    DrawSearchClearButton("##clearKnownFilter", knownFilter_, knownMin, knownMax);
    const ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter |
                                  ImGuiTableFlags_BordersV | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("known", 7, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Fav", ImGuiTableColumnFlags_WidthFixed, 0.0f, 0);
    ImGui::TableSetupColumn("ID", ImGuiTableColumnFlags_WidthFixed, 0.0f, 1);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_DefaultSort, 0.0f, 2);
    ImGui::TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthFixed, 0.0f, 3);
    ImGui::TableSetupColumn("Trivial", ImGuiTableColumnFlags_WidthFixed, 0.0f, 4);
    ImGui::TableSetupColumn("Counts", ImGuiTableColumnFlags_WidthFixed, 0.0f, 5);
    ImGui::TableSetupColumn("Catalog", ImGuiTableColumnFlags_WidthFixed, 0.0f, 6);
    ImGui::TableSetColumnEnabled(3, cfg_.selectedTradeskill == kAllTradeskills);
    ImGui::TableHeadersRow();
    std::string stamp = rowsKey_ + '|' + knownFilter_;
    for (int id : cfg_.favoriteRecipes) {
        stamp += std::to_string(id);
        stamp += ',';
    }
    ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs();
    if (knownSortStamp_ != stamp || (specs && specs->SpecsDirty) || knownSorted_.size() > knownRows_.size()) {
        knownSorted_.clear();
        knownSorted_.reserve(knownRows_.size());
        for (const KnownRow& row : knownRows_) {
            if (knownFilter_.empty() || ContainsCaseInsensitive(row.name, knownFilter_) ||
                ContainsCaseInsensitive(SkillName(row.tradeskillId), knownFilter_) ||
                ContainsCaseInsensitive(std::to_string(row.recipeId), knownFilter_)) {
                knownSorted_.push_back(row);
            }
        }
        int column = 2;
        bool ascending = true;
        if (CurrentTableSort(column, ascending)) {
            std::stable_sort(knownSorted_.begin(), knownSorted_.end(), [&](const KnownRow& a, const KnownRow& b) {
                int cmp = 0;
                switch (column) {
                case 0:
                    cmp = static_cast<int>(a.recipe && cfg_.favoriteRecipes.count(a.recipe->id)) -
                          static_cast<int>(b.recipe && cfg_.favoriteRecipes.count(b.recipe->id));
                    break;
                case 1: cmp = CompareInt(a.recipeId, b.recipeId); break;
                case 2: cmp = a.name.compare(b.name); break;
                case 3: cmp = SkillName(a.tradeskillId).compare(SkillName(b.tradeskillId)); break;
                case 4:
                    cmp = CompareInt(a.recipe ? a.recipe->trivial : -1, b.recipe ? b.recipe->trivial : -1);
                    break;
                case 5: cmp = static_cast<int>(a.counts) - static_cast<int>(b.counts); break;
                case 6: cmp = CatalogRank(a) - CatalogRank(b); break;
                default: break;
                }
                if (cmp == 0) {
                    cmp = a.name.compare(b.name);
                }
                return ascending ? cmp < 0 : cmp > 0;
            });
        }
        knownSortStamp_ = stamp;
    }
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(knownSorted_.size()));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const KnownRow& row = knownSorted_[static_cast<size_t>(i)];
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (row.recipe) {
                FavoriteToggle(row.recipe->id);
            }
            ImGui::TableNextColumn();
            ImGui::Text("%d", row.recipeId);
            ImGui::TableNextColumn();
            if (ImGui::Selectable(row.name.c_str(), row.recipe && selectedRecipe_ == row.recipe->id) && row.recipe) {
                OpenGuide(row.recipe->id);
            }
            if (row.recipe && cfg_.showRecipeResults &&
                catalog_.resultsForContainer.count(row.recipe->outputItemId) && ImGui::BeginItemTooltip()) {
                DrawContainerResultCards(row.recipe->outputItemId);
                ImGui::EndTooltip();
            }
            if (ImGui::TableNextColumn()) {
                ImGui::TextUnformatted(SkillName(row.tradeskillId).c_str());
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.recipe ? TrivialText(row.recipe->trivial).c_str() : "?");
            ImGui::TableNextColumn();
            ImGui::TextColored(row.counts ? kGreen : kGrey, "%s", row.counts ? "yes" : "no");
            ImGui::TableNextColumn();
            if (!row.recipe) {
                ImGui::TextDisabled("not listed");
            } else if (row.recipe->isCultural) {
                ImGui::TextDisabled("cultural");
            } else {
                ImGui::TextDisabled("listed");
            }
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
}

void MainWindow::FavoriteToggle(int recipeId) {
    const bool favorite = cfg_.favoriteRecipes.count(recipeId) > 0;
    std::string label = ui::WithIcon(favorite ? Icon::StarFilled : Icon::Star, "##fav");
    if (label.rfind("##", 0) == 0) {
        label = (favorite ? "*" : "+") + label;
    }
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, favorite ? kGold : kGrey);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    if (ImGui::SmallButton(label.c_str())) {
        if (favorite) {
            cfg_.favoriteRecipes.erase(recipeId);
        } else {
            cfg_.favoriteRecipes.insert(recipeId);
        }
    }
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
    ImGui::SetItemTooltip(favorite ? "Remove from favorites" : "Add to favorites");
}

void MainWindow::DrawFavoritesTable() {
    std::vector<const Recipe*> favorites;
    for (int id : cfg_.favoriteRecipes) {
        const auto it = catalog_.recipes.find(id);
        if (it != catalog_.recipes.end()) {
            favorites.push_back(&it->second);
        }
    }
    if (favorites.empty()) {
        ImGui::TextDisabled("No favorites yet. Click the star next to a recipe in the Unknown or Known list.");
        return;
    }
    DrawRecipeListTable("favorites", favorites);
}

void MainWindow::DrawRecentTable() {
    std::vector<const Recipe*> recent;
    for (int id : RecentOrder(cfg_.recentRecipes, static_cast<std::int64_t>(std::time(nullptr)))) {
        const auto it = catalog_.recipes.find(id);
        if (it != catalog_.recipes.end()) {
            recent.push_back(&it->second);
        }
    }
    if (recent.empty()) {
        ImGui::TextDisabled("Recipes you open show up here, most used and most recent first.");
        return;
    }
    if (ImGui::SmallButton("Clear")) {
        cfg_.recentRecipes.clear();
        return;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Ordered by how recently and how often you opened them. Click a column to sort.");
    DrawRecipeListTable("recent", recent, true);
}

void MainWindow::DrawToolsTable() {
    if (toolRows_.empty()) {
        ImGui::TextDisabled("No recipes in this skill and expansion use a tool.");
        return;
    }
    size_t missingCount = 0;
    for (const ToolRow& t : toolRows_) {
        missingCount += t.owned == 0 ? 1 : 0;
    }
    ImGui::Checkbox("Missing only", &toolsMissingOnly_);
    ImGui::SetItemTooltip("Only show tools you don't have in the storage counted under Settings.");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
    ImGui::SetNextItemAllowOverlap();
    InputString("##toolsFilter", ui::WithIcon(Icon::Search, "Filter tools").c_str(), toolsFilter_);
    const ImVec2 toolsMin = ImGui::GetItemRectMin();
    const ImVec2 toolsMax = ImGui::GetItemRectMax();
    DrawSearchClearButton("##clearToolsFilter", toolsFilter_, toolsMin, toolsMax);
    ImGui::SameLine();
    ImGui::TextDisabled("%zu of %zu missing. Most used first; tools come back after each combine, so one is enough.",
                        missingCount, toolRows_.size());
    if (!characterLoaded_) {
        ImGui::TextColored(kOrange, "Select a character to see which tools you have.");
    }

    const ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter |
                                  ImGuiTableFlags_BordersV | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("tools", 7, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Tool", ImGuiTableColumnFlags_WidthStretch, 2.0f, 0);
    ImGui::TableSetupColumn("Used by",
                            ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultSort |
                                ImGuiTableColumnFlags_PreferSortDescending,
                            0.0f, 1);
    ImGui::TableSetupColumn("Have", ImGuiTableColumnFlags_WidthFixed, 0.0f, 2);
    ImGui::TableSetupColumn("Buy at", ImGuiTableColumnFlags_WidthStretch, 2.0f, 3);
    ImGui::TableSetupColumn("Price", ImGuiTableColumnFlags_WidthFixed, 0.0f, 4);
    ImGui::TableSetupColumn("Make or farm", ImGuiTableColumnFlags_WidthStretch, 2.0f, 5);
    ImGui::TableSetupColumn("Links", ImGuiTableColumnFlags_WidthFixed, 0.0f, 6);
    ImGui::TableHeadersRow();
    const std::string stamp = rowsKey_ + (toolsMissingOnly_ ? "|missing|" : "|all|") + toolsFilter_;
    ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs();
    if (toolSortStamp_ != stamp || (specs && specs->SpecsDirty)) {
        toolVisible_.clear();
        toolVisible_.reserve(toolRows_.size());
        for (const ToolRow& t : toolRows_) {
            if (toolsMissingOnly_ && t.owned > 0) {
                continue;
            }
            if (!toolsFilter_.empty() && !ContainsCaseInsensitive(t.itemName, toolsFilter_)) {
                continue;
            }
            toolVisible_.push_back(&t);
        }
        int column = 1;
        bool ascending = false;
        if (CurrentTableSort(column, ascending)) {
            std::stable_sort(toolVisible_.begin(), toolVisible_.end(), [&](const ToolRow* a, const ToolRow* b) {
                int cmp = 0;
                switch (column) {
                case 0: cmp = a->itemName.compare(b->itemName); break;
                case 1: cmp = CompareInt(a->recipeCount, b->recipeCount); break;
                case 2: cmp = CompareInt(a->owned, b->owned); break;
                case 3: cmp = ToolBuyAt(*a).compare(ToolBuyAt(*b)); break;
                case 4: cmp = CompareInt(ToolPrice(*a), ToolPrice(*b)); break;
                case 5: cmp = ToolMakeOrFarm(*a).compare(ToolMakeOrFarm(*b)); break;
                case 6: cmp = CompareInt(a->zamItemId > 0, b->zamItemId > 0); break;
                default: break;
                }
                if (cmp == 0) {
                    cmp = a->itemName.compare(b->itemName);
                }
                return ascending ? cmp < 0 : cmp > 0;
            });
        }
        toolSortStamp_ = stamp;
    }
    for (const ToolRow* tool : toolVisible_) {
        const ToolRow& t = *tool;
        ImGui::PushID(t.itemId);
        ImGui::TableNextRow();

        ImGui::TableNextColumn();
        if (ImGui::Selectable(t.itemName.c_str(), lookupItem_ == t.itemId, ImGuiSelectableFlags_AllowOverlap)) {
            ShowInLookup(t.itemId, t.itemName);
        }
        ImGui::SetItemTooltip("Click to see every recipe that uses %s", t.itemName.c_str());

        ImGui::TableNextColumn();
        ImGui::Text("%d", t.recipeCount);
        ImGui::SetItemTooltip("Recipes in the selected skill and expansion that need it");

        ImGui::TableNextColumn();
        const ItemHoldings& h = t.holdings;
        if (t.owned > 0) {
            ImGui::TextColored(kGreen, "%d", t.owned);
        } else {
            ImGui::TextColored(kRed, "0");
        }
        const std::pair<const char*, int> buckets[] = {
            {"Inventory", h.inventory}, {"Keyring", h.keyring},     {"Bank", h.bank},
            {"Shared bank", h.sharedBank}, {"Dragon's Hoard", h.hoard}, {"Depot", h.depot},
            {"Real estate", h.realEstate}, {"Alts", h.alt},          {"Guild bank", h.guildBank},
        };
        if (std::any_of(std::begin(buckets), std::end(buckets), [](const auto& b) { return b.second > 0; }) &&
            ImGui::BeginItemTooltip()) {
            for (const auto& [name, count] : buckets) {
                if (count > 0) {
                    ImGui::Text("%s: %d", name, count);
                }
            }
            const bool blocked = (h.alt > 0 || h.guildBank > 0) && engine_.IsNoTrade(t.itemId);
            if (blocked) {
                ImGui::TextColored(kOrange, "No Trade: alt and guild bank copies cannot be moved to this character.");
            }
            if (t.owned == 0 && !blocked) {
                ImGui::TextDisabled("Not in the storage counted under Settings.");
            }
            ImGui::EndTooltip();
        }

        ImGui::TableNextColumn();
        const ShoppingLine* best = t.vendors.empty() ? nullptr : &t.vendors.front();
        if (best) {
            char buyText[256];
            std::snprintf(buyText, sizeof(buyText), "%s (%s)", best->vendorName.c_str(), best->zoneShort.c_str());
            ImGui::PushStyleColor(ImGuiCol_Text, kYellow);
            if (ImGui::Selectable(buyText, false, ImGuiSelectableFlags_AllowOverlap) && !best->loc.empty()) {
                CopyWaypoint(best->loc, best->vendorName);
            }
            ImGui::PopStyleColor();
            if (ImGui::BeginItemTooltip()) {
                if (!best->loc.empty()) {
                    ImGui::TextColored(kGreen, "Click to copy: /waypoint %s", best->loc.c_str());
                } else {
                    ImGui::TextDisabled("No location known for this vendor.");
                }
                if (const char* route = FindZoneRoute(best->zoneShort)) {
                    ImGui::Text("How to get there: %s", route);
                }
                ImGui::Separator();
                ImGui::TextUnformatted("Sold by (PoK first):");
                for (const ShoppingLine& v : t.vendors) {
                    std::string text = v.vendorName + " - " + v.zoneFull + " - " +
                                       (v.isFree                ? std::string("Free")
                                        : v.priceEachCp > 0     ? FormatCopper(v.priceEachCp)
                                                                : std::string("price unknown"));
                    if (v.isLimited) {
                        text += " - limited stock";
                    }
                    if (!v.faction.empty()) {
                        text += " - needs " + v.faction + " faction";
                    }
                    ImGui::BulletText("%s", text.c_str());
                }
                ImGui::EndTooltip();
            }
            if (t.vendors.size() > 1) {
                ImGui::SameLine();
                ImGui::TextDisabled("+%zu", t.vendors.size() - 1);
            }
            if (!best->faction.empty()) {
                ImGui::SameLine();
                ui::Pill("Faction", kRed);
                ImGui::SetItemTooltip("Only sells to you at %s.", best->faction.c_str());
            }
        } else if (t.farmAction == "Vendor") {
            // The catalog only knows it is sold somewhere ("7 zones"), not by whom.
            ImGui::TextColored(kYellow, "Vendor: %s", t.farmZone.empty() ? "see ZAM" : t.farmZone.c_str());
            ImGui::SetItemTooltip("No vendor location in the catalog. Use the ZAM link to see who sells it.%s%s",
                                  t.farmMob.empty() ? "" : "\nSold by: ", t.farmMob.c_str());
        } else {
            ImGui::TextDisabled("not sold");
        }

        ImGui::TableNextColumn();
        if (!best) {
            ImGui::TextDisabled("-");
        } else if (best->isFree) {
            ImGui::TextColored(kGreen, "Free");
        } else if (best->priceEachCp > 0) {
            ImGui::TextUnformatted(FormatCopper(best->priceEachCp).c_str());
        } else {
            ImGui::TextDisabled("unknown");
        }

        ImGui::TableNextColumn();
        if (!t.makers.empty()) {
            const Recipe& maker = *t.makers.front();
            char makeText[256];
            std::snprintf(makeText, sizeof(makeText), "Make: %s %s", SkillName(maker.tradeskillId).c_str(),
                          TrivialText(maker.trivial).c_str());
            ImGui::PushStyleColor(ImGuiCol_Text, kCyan);
            if (ImGui::Selectable(makeText, selectedRecipe_ == maker.id, ImGuiSelectableFlags_AllowOverlap)) {
                OpenGuide(maker.id);
            }
            ImGui::PopStyleColor();
            if (ImGui::BeginItemTooltip()) {
                DrawComponentTooltip(maker);
                if (t.makers.size() > 1) {
                    ImGui::TextDisabled("%zu other recipes make it too (see Item Lookup).", t.makers.size() - 1);
                }
                ImGui::TextDisabled("Click to open the crafting guide.");
                ImGui::EndTooltip();
            }
            if (engine_.IsKnown(maker.id)) {
                ImGui::SameLine();
                ui::Pill("learned", kGreen);
            }
        } else if (!t.farmAction.empty() && t.farmAction != "Vendor") {
            ImGui::TextColored(kOrange, "%s%s%s", t.farmAction.c_str(), t.farmZone.empty() ? "" : ": ",
                               t.farmZone.c_str());
            if (!t.farmMob.empty()) {
                ImGui::SetItemTooltip("%s: %s", MobTooltipLabel(t.farmAction), t.farmMob.c_str());
            }
        } else {
            ImGui::TextDisabled("-");
        }

        ImGui::TableNextColumn();
        DrawZamItemLink(t.itemName, t.itemId, t.zamItemId);
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void MainWindow::DrawRecipeListTable(const char* tableId, const std::vector<const Recipe*>& recipes,
                                     bool keepIncomingOrder) {
    std::string evalKey = rowsKey_;
    evalKey += '|';
    for (const Recipe* r : recipes) {
        evalKey += std::to_string(r->id);
        evalKey += ',';
    }
    std::vector<RecipeRow>* cache = nullptr;
    std::string* cacheKey = nullptr;
    if (std::string_view(tableId) == "favorites") {
        cache = &favoriteRows_;
        cacheKey = &favoritesEvalKey_;
    } else if (std::string_view(tableId) == "recent") {
        cache = &recentRows_;
        cacheKey = &recentEvalKey_;
    }
    std::vector<RecipeRow> local;
    if (cache && *cacheKey != evalKey) {
        cache->clear();
        cache->reserve(recipes.size());
        for (const Recipe* r : recipes) {
            cache->push_back(engine_.Evaluate(*r, cfg_));
        }
        *cacheKey = evalKey;
    } else if (!cache) {
        local.reserve(recipes.size());
        for (const Recipe* r : recipes) {
            local.push_back(engine_.Evaluate(*r, cfg_));
        }
    }
    std::vector<RecipeRow> rows = cache ? *cache : std::move(local);
    ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter |
                            ImGuiTableFlags_BordersV | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (keepIncomingOrder) {
        flags |= ImGuiTableFlags_SortTristate;
    }
    if (!ImGui::BeginTable(tableId, 9, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Fav", ImGuiTableColumnFlags_WidthFixed, 0.0f, 0);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.0f, 1);
    ImGui::TableSetupColumn("Skill",
                            ImGuiTableColumnFlags_WidthFixed |
                                (keepIncomingOrder ? 0 : ImGuiTableColumnFlags_DefaultSort),
                            0.0f, 2);
    ImGui::TableSetupColumn("Trivial", ImGuiTableColumnFlags_WidthFixed, 0.0f, 3);
    ImGui::TableSetupColumn("Learned", ImGuiTableColumnFlags_WidthFixed, 0.0f, 4);
    ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 0.0f, 5);
    ImGui::TableSetupColumn("Missing cost", ImGuiTableColumnFlags_WidthFixed, 0.0f, 6);
    ImGui::TableSetupColumn("Container", ImGuiTableColumnFlags_WidthFixed, 0.0f, 7);
    ImGui::TableSetupColumn("Links", ImGuiTableColumnFlags_WidthFixed, 0.0f, 8);
    ImGui::TableHeadersRow();
    int column = 2;
    bool ascending = true;
    if (CurrentTableSort(column, ascending)) {
        std::stable_sort(rows.begin(), rows.end(), [&](const RecipeRow& a, const RecipeRow& b) {
            const Recipe& ra = *a.recipe;
            const Recipe& rb = *b.recipe;
            int cmp = 0;
            switch (column) {
            case 0:
                cmp = static_cast<int>(cfg_.favoriteRecipes.count(ra.id)) -
                      static_cast<int>(cfg_.favoriteRecipes.count(rb.id));
                break;
            case 1: cmp = ra.name.compare(rb.name); break;
            case 2: cmp = SkillName(ra.tradeskillId).compare(SkillName(rb.tradeskillId)); break;
            case 3: cmp = CompareInt(ra.trivial, rb.trivial); break;
            case 4: cmp = static_cast<int>(engine_.IsKnown(ra.id)) - static_cast<int>(engine_.IsKnown(rb.id)); break;
            case 5: cmp = StatusRank(a.status) - StatusRank(b.status); break;
            case 6: cmp = CompareInt(a.missingCostCp, b.missingCostCp); break;
            case 7: cmp = ra.container.compare(rb.container); break;
            case 8: cmp = LinkRank(ra) - LinkRank(rb); break;
            default: break;
            }
            if (cmp == 0) {
                cmp = ra.name.compare(rb.name);
            }
            return ascending ? cmp < 0 : cmp > 0;
        });
    } else if (!keepIncomingOrder) {
        std::stable_sort(rows.begin(), rows.end(), [&](const RecipeRow& a, const RecipeRow& b) {
            const std::string sa = SkillName(a.recipe->tradeskillId);
            const std::string sb = SkillName(b.recipe->tradeskillId);
            if (sa != sb) {
                return sa < sb;
            }
            if (a.recipe->trivial != b.recipe->trivial) {
                return a.recipe->trivial < b.recipe->trivial;
            }
            return a.recipe->name < b.recipe->name;
        });
    }
    for (const RecipeRow& row : rows) {
        const Recipe& r = *row.recipe;
        ImGui::PushID(r.id);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        FavoriteToggle(r.id);
        ImGui::TableNextColumn();
        if (ImGui::Selectable(r.name.c_str(), selectedRecipe_ == r.id)) {
            OpenGuide(r.id);
        }
        if (ImGui::BeginItemTooltip()) {
            DrawComponentTooltip(r);
            if (cfg_.showRecipeResults && catalog_.resultsForContainer.count(r.outputItemId)) {
                ImGui::Separator();
                DrawContainerResultCards(r.outputItemId);
            }
            ImGui::EndTooltip();
        }
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(SkillName(r.tradeskillId).c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(TrivialText(r.trivial).c_str());
        ImGui::TableNextColumn();
        if (engine_.IsKnown(r.id)) {
            ImGui::TextColored(kGreen, "yes");
        } else {
            ImGui::TextDisabled("no");
        }
        ImGui::TableNextColumn();
        DrawRecipeStatus(r, row.status);
        ImGui::TableNextColumn();
        if (row.status == Craftability::BuyMissing || row.missingCostCp > 0) {
            ImGui::TextUnformatted(FormatCopper(row.missingCostCp).c_str());
        } else {
            ImGui::TextDisabled("-");
        }
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(r.container.c_str());
        ImGui::TableNextColumn();
        DrawRecipeLinks(r);
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void MainWindow::ShowInLookup(int itemId, const std::string& name) {
    lookupItem_ = itemId;
    lookupText_ = name;
    lookupResults_ = engine_.SearchItems(lookupText_, 200);
    cfg_.showLookup = true;
}

void MainWindow::DrawItemLookup() {
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (InputString("##lookup", ui::WithIcon(Icon::Search, "Search any item...").c_str(), lookupText_)) {
        lookupResults_ = engine_.SearchItems(lookupText_, 200);
        lookupItem_ = 0;
    }
    if (ImGui::BeginChild("lookupItems", ImVec2(0.0f, ImGui::GetContentRegionAvail().y * 0.35f),
                          ImGuiChildFlags_Borders)) {
        for (const Item* item : lookupResults_) {
            ImGui::PushID(item->id);
            const int have = engine_.Available(item->id, cfg_);
            char label[256];
            std::snprintf(label, sizeof(label), "%s%s", item->name.c_str(), have > 0 ? "  (owned)" : "");
            if (ImGui::Selectable(label, lookupItem_ == item->id)) {
                lookupItem_ = item->id;
            }
            ImGui::PopID();
        }
        if (lookupResults_.empty()) {
            ImGui::TextDisabled(Trim(lookupText_).empty() ? "Type part of an item name." : "No items match.");
        }
    }
    ImGui::EndChild();

    if (lookupItem_ == 0) {
        return;
    }
    const Item* selectedItem = catalog_.FindItem(lookupItem_);
    const std::string itemName = catalog_.ItemName(lookupItem_);
    const auto making = engine_.RecipesMaking(lookupItem_);
    const auto using_ = engine_.RecipesUsing(lookupItem_);
    const auto containers = engine_.ContainerRecipesForDrop(lookupItem_);
    const auto resultContainers = engine_.ContainerRecipesForResult(lookupItem_);
    if (selectedItem && selectedItem->noTrade) {
        ui::Pill("No Trade", kOrange);
        ImGui::SetItemTooltip("This item cannot be traded, so copies on alts or in the guild bank are not used.");
        const ItemHoldings h = engine_.Holdings(lookupItem_);
        if (h.alt > 0) {
            ImGui::TextWrapped("Alts have %d, but they cannot be moved to this character.", h.alt);
        }
        if (h.guildBank > 0) {
            ImGui::TextWrapped("The guild bank has %d, but they cannot be moved to this character.", h.guildBank);
        }
    }
    if (making.empty() && using_.empty() && containers.empty() && resultContainers.empty()) {
        ImGui::TextWrapped("No recipe makes or uses %s.", itemName.c_str());
        ImGui::SameLine();
        DrawZamItemLink(itemName, lookupItem_, selectedItem ? selectedItem->zamItemId : 0);
        return;
    }
    // Split the remaining height between the lists that have rows.
    const int lists = int(!making.empty()) + int(!using_.empty()) + int(!containers.empty()) +
                      int(!resultContainers.empty());
    const float textRow = ImGui::GetTextLineHeightWithSpacing();
    const float listHeight =
        lists < 2 ? 0.0f
                  : std::max(textRow * 4.0f, (ImGui::GetContentRegionAvail().y - textRow * float(lists)) / float(lists));
    if (!containers.empty()) {
        ImGui::Text("Containers to make: %zu recipe%s", containers.size(), containers.size() == 1 ? "" : "s");
        ImGui::SetItemTooltip("%s goes into these crafted containers (No Skill combine).\n"
                              "Click a recipe to open its Crafting Guide.",
                              itemName.c_str());
        DrawLookupRecipeTable("lookupContainers", containers, listHeight);
    }
    if (!resultContainers.empty()) {
        ImGui::Text("Container to make: %zu recipe%s", resultContainers.size(),
                    resultContainers.size() == 1 ? "" : "s");
        ImGui::SetItemTooltip("%s is made by combining a group or raid drop into this crafted container.\n"
                              "Click a recipe to open its Crafting Guide.",
                              itemName.c_str());
        DrawLookupRecipeTable("lookupResultContainers", resultContainers, listHeight);
    }
    if (!making.empty()) {
        ImGui::Text("Made by %zu recipe%s", making.size(), making.size() == 1 ? "" : "s");
        DrawLookupRecipeTable("lookupMaking", making, listHeight);
    }
    if (!using_.empty()) {
        ImGui::Text("Used in %zu recipe%s", using_.size(), using_.size() == 1 ? "" : "s");
        DrawLookupRecipeTable("lookupUsing", using_, listHeight);
    }
}

void MainWindow::DrawLookupRecipeTable(const char* id, const std::vector<const Recipe*>& recipes, float height) {
    {
        const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter |
                                      ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
        if (ImGui::BeginTable(id, 4, flags, ImVec2(0.0f, height))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Recipe", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Skill");
            ImGui::TableSetupColumn("Trivial");
            ImGui::TableSetupColumn("Known");
            ImGui::TableHeadersRow();
            for (const Recipe* r : recipes) {
                ImGui::PushID(r->id);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (ImGui::Selectable(r->name.c_str(), selectedRecipe_ == r->id)) {
                    OpenGuide(r->id);
                }
                ImGui::TableNextColumn();
                const Tradeskill* skill = catalog_.FindTradeskill(r->tradeskillId);
                ImGui::TextUnformatted(skill ? skill->name.c_str() : "");
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(TrivialText(r->trivial).c_str());
                ImGui::TableNextColumn();
                const bool known = engine_.IsKnown(r->id);
                ImGui::TextColored(known ? kGreen : kGrey, "%s", known ? "yes" : "no");
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
}

} // namespace eq
