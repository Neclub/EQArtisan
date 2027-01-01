// Crafting Guide window: steps, tree view, Make amount and Max, farming popup.

#include "ui/MainWindowUtil.hpp"

#include <nlohmann/json.hpp>

namespace eq {

using namespace mwutil;

namespace {

std::string JsonText(const nlohmann::json& stats, const char* key) {
    if (!stats.contains(key) || stats[key].is_null()) {
        return {};
    }
    if (stats[key].is_string()) {
        return stats[key].get<std::string>();
    }
    if (stats[key].is_number_integer()) {
        return std::to_string(stats[key].get<int>());
    }
    if (stats[key].is_number_float()) {
        return stats[key].dump();
    }
    return {};
}

int JsonIntValue(const nlohmann::json& stats, const char* key) {
    if (!stats.contains(key) || !stats[key].is_number()) {
        return 0;
    }
    return stats[key].get<int>();
}

void DrawStatPair(const char* label, const std::string& value) {
    if (value.empty()) {
        return;
    }
    ImGui::TextDisabled("%s", label);
    ImGui::SameLine();
    ImGui::TextUnformatted(value.c_str());
}

} // namespace

void MainWindow::DrawQuantityInput(const Recipe& recipe) {
    const int step = std::max(1, recipe.outputQuantity);
    const auto it = cfg_.craftQueue.find(recipe.id);
    int* value = nullptr;
    if (it != cfg_.craftQueue.end()) {
        value = &it->second;
    } else {
        // Not queued yet: the amount waits here until "Add to queue".
        if (pendingMakeRecipe_ != recipe.id) {
            pendingMakeRecipe_ = recipe.id;
            pendingMake_ = step;
        }
        value = &pendingMake_;
    }
    ImGui::PushID(recipe.id);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.0f);
    if (ImGui::InputInt("##qty", value, step, step * 10)) {
        *value = std::clamp(*value, 1, 100000);
    }
    if (recipe.outputQuantity > 1) {
        const long long combines = (*value + recipe.outputQuantity - 1) / recipe.outputQuantity;
        ImGui::SetItemTooltip("%lld combine%s at %d per combine makes %lld.", combines, combines == 1 ? "" : "s",
                              recipe.outputQuantity, combines * recipe.outputQuantity);
    } else {
        ImGui::SetItemTooltip("How many to make.");
    }
    ImGui::PopID();
}

void MainWindow::MakeMax(const Recipe& recipe) {
    const int yield = std::max(1, recipe.outputQuantity);
    // Each run is a full trial plan, so keep the scan short; the Make box tops out at 100000 items.
    const int maxRuns = std::min(1000, 100000 / yield);
    const MakeCountReadout readout = engine_.CountInventoryRuns(recipe.id, cfg_, maxRuns, true);
    if (!readout.hasData) {
        SetStatus("No component list for " + recipe.name + ", so Max can't be worked out");
        return;
    }
    if (readout.runsFromStock == 0) {
        SetStatus("Max: you don't have the farmed materials for even one " + recipe.name + " (" +
                  std::to_string(readout.missingDropped) + " to farm)");
        return;
    }
    if (readout.capped) {
        SetStatus("Max: nothing farmed limits " + recipe.name + " (everything can be bought), so the amount "
                  "was left as is");
        return;
    }

    const int items = readout.runsFromStock * yield;
    if (const auto it = cfg_.craftQueue.find(recipe.id); it != cfg_.craftQueue.end()) {
        it->second = items;
    } else {
        pendingMakeRecipe_ = recipe.id;
        pendingMake_ = items;
        QueueAdd(recipe.id);
        guideOnQueue_ = true;
    }
    std::string message = "Max: " + std::to_string(items) + " x " + recipe.name + " (" +
                          std::to_string(readout.runsFromStock) + " combine" +
                          (readout.runsFromStock == 1 ? "" : "s") + ")";
    if (readout.needsVendor) {
        planSource_ = PlanSource::Queue;
        if (!shoppingOpen_) {
            shoppingSetOpen_ = 2;
        }
        shoppingOpen_ = true;
        shoppingFocus_ = true;
        message += "; vendor items are on the shopping list";
    }
    SetStatus(message);
}

void MainWindow::OpenGuide(int recipeId) {
    RecordRecentView(cfg_.recentRecipes, recipeId, static_cast<std::int64_t>(std::time(nullptr)));
    selectedRecipe_ = recipeId;
    guideOpen_ = true;
    guideFocus_ = true;
    guideOnQueue_ = false;
}

void MainWindow::OpenQueueGuide() {
    const auto& pages = guides_.pages;
    const bool onPage =
        std::any_of(pages.begin(), pages.end(), [&](const CraftGuide& g) { return g.recipe->id == selectedRecipe_; });
    if (!onPage) {
        selectedRecipe_ = pages.empty() ? 0 : pages.front().recipe->id;
    }
    guideOpen_ = true;
    guideFocus_ = true;
    guideOnQueue_ = true;
}

void MainWindow::RefreshGuidesIfNeeded() {
    const std::vector<int> ids = QueueOrder();
    const RecipeEngine::Quantities wanted = QueueQuantities();
    std::ostringstream key;
    key << rowsKey_ << '|' << cfg_.batchReservation << '|';
    for (int id : ids) {
        const auto q = wanted.find(id);
        key << id << 'x' << (q == wanted.end() ? 1 : q->second) << ',';
    }
    if (key.str() == guidesKey_) {
        return;
    }
    guidesKey_ = key.str();
    guides_ = engine_.BuildQueueGuides(ids, cfg_, wanted);
}

void MainWindow::DrawCraftGuide() {
    if (!guideOpen_) {
        return;
    }
    const auto& pages = guides_.pages;
    int page = -1;
    for (size_t i = 0; i < pages.size(); ++i) {
        if (pages[i].recipe->id == selectedRecipe_) {
            page = static_cast<int>(i);
        }
    }
    if (page < 0 && guideOnQueue_ && !pages.empty()) {
        // The recipe we were on left the queue (removed or learned): show the one that took its place.
        page = std::clamp(guidePage_, 0, static_cast<int>(pages.size()) - 1);
        selectedRecipe_ = pages[static_cast<size_t>(page)].recipe->id;
    }
    if (page >= 0) {
        guidePage_ = page;
        guideOnQueue_ = true;
    }

    const CraftGuide* guide = page >= 0 ? &pages[static_cast<size_t>(page)] : nullptr;
    if (!guide && catalog_.recipes.count(selectedRecipe_)) {
        const std::string key = rowsKey_ + '|' + std::to_string(selectedRecipe_);
        if (key != previewGuideKey_) {
            previewGuideKey_ = key;
            previewGuide_ = engine_.BuildCraftGuides({selectedRecipe_}, cfg_);
        }
        guide = previewGuide_.empty() ? nullptr : &previewGuide_.front();
    }

    char title[96];
    if (page >= 0) {
        std::snprintf(title, sizeof(title), "Crafting Guide  -  %d of %zu###craftGuide", page + 1, pages.size());
    } else {
        std::snprintf(title, sizeof(title), "Crafting Guide###craftGuide");
    }
    const float font = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(font * 54.0f, font * 40.0f), ImGuiCond_FirstUseEver);
    // Narrow enough to sit in a strip beside the game; everything inside wraps to fit.
    ImGui::SetNextWindowSizeConstraints(ImVec2(font * 16.0f, font * 10.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (guideFocus_) {
        ImGui::SetNextWindowFocus();
        guideFocus_ = false;
    }
    // Always its own OS window with a native title bar, so it can sit beside the game.
    ImGuiWindowClass windowClass;
    windowClass.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge;
    windowClass.ViewportFlagsOverrideClear = ImGuiViewportFlags_NoDecoration | ImGuiViewportFlags_NoTaskBarIcon;
    if (cfg_.guideOnTop) {
        windowClass.ViewportFlagsOverrideSet |= ImGuiViewportFlags_TopMost;
    } else {
        windowClass.ViewportFlagsOverrideClear |= ImGuiViewportFlags_TopMost;
    }
    ImGui::SetNextWindowClass(&windowClass);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool visible = ImGui::Begin(title, &guideOpen_,
                                      ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);
    ImGui::PopStyleVar(2);
    if (!visible) {
        ImGui::End();
        return;
    }
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        guideOpen_ = false;
    }
    ApplyGuideOnTop(ImGui::GetCurrentWindow());

    DrawGuidePager(page);
    ImGui::Separator();
    ImGui::Spacing();
    // The pager stays put; the recipe below scrolls as one piece, so a small window still reaches the steps.
    if (ImGui::BeginChild("guideBody", ImVec2(0.0f, 0.0f))) {
        ImGui::PushTextWrapPos(0.0f);
        DrawGuideBody(guide);
        ImGui::PopTextWrapPos();
    }
    ImGui::EndChild();
    ImGui::End();
}

void MainWindow::ApplyGuideOnTop(ImGuiWindow* guideWindow) {
    // The GLFW backend only reads ImGuiViewportFlags_TopMost when it creates an OS window,
    // so turning the option on or off while the guide is open is applied here directly.
    auto setOnTop = [](ImGuiViewport* viewport, bool onTop) {
        auto* window = static_cast<GLFWwindow*>(viewport->PlatformHandle);
        if (window && viewport != ImGui::GetMainViewport() &&
            (glfwGetWindowAttrib(window, GLFW_FLOATING) != 0) != onTop) {
            glfwSetWindowAttrib(window, GLFW_FLOATING, onTop ? GLFW_TRUE : GLFW_FALSE);
        }
    };
    setOnTop(guideWindow->Viewport, cfg_.guideOnTop);
    // Dropdowns that spill out of the guide get OS windows of their own; without this they
    // would open behind it. Tooltips are already kept on top by Dear ImGui.
    for (ImGuiViewport* viewport : ImGui::GetPlatformIO().Viewports) {
        const ImGuiWindow* owner = static_cast<ImGuiViewportP*>(viewport)->Window;
        if (owner && owner != guideWindow && owner->RootWindowPopupTree == guideWindow &&
            !(owner->Flags & ImGuiWindowFlags_Tooltip)) {
            setOnTop(viewport, cfg_.guideOnTop);
        }
    }
}

void MainWindow::DrawGuideBody(const CraftGuide* guide) {
    if (!guide) {
        const char* empty = "Every queued recipe is learned or comes from a recipe book. Nothing to craft.";
        if (QueueSize() == 0) {
            empty = Crafting() ? "Your queue is empty. Tick recipes in the All recipes list."
                               : "Your queue is empty. Tick recipes in the Unknown list or use +1 Skill Point.";
        }
        ImGui::TextDisabled("%s", empty);
        return;
    }
    const Recipe& r = *guide->recipe;
    DrawGuideHeader(*guide, InQueue(r.id));
    ImGui::Spacing();

    if (const auto host = guides_.learnedInSteps.find(r.id); host != guides_.learnedInSteps.end()) {
        const auto hostRecipe = catalog_.recipes.find(host->second);
        ImGui::TextColored(kCyan, "No page of its own: you learn it while making %s.",
                           hostRecipe == catalog_.recipes.end() ? "another queued recipe"
                                                                : hostRecipe->second.name.c_str());
        if (ImGui::Button("Go to that recipe")) {
            selectedRecipe_ = host->second;
            guideOnQueue_ = true;
        }
        return;
    }
    if (!Crafting() && engine_.IsKnown(r.id)) {
        ImGui::TextColored(kGreen, "You already know this recipe, so there is nothing to craft.");
        return;
    }
    if (guide->status == Craftability::ScribeBook) {
        std::string book = r.recipeBook;
        std::replace(book.begin(), book.end(), '_', ' ');
        ImGui::TextColored(kCyan, "Learned by scribing %s - no crafting needed.", book.c_str());
        ImGui::TextDisabled("Turn on 'Craft book recipes' in Planning options to craft it anyway.");
        return;
    }
    if (guide->status == Craftability::NoData) {
        ImGui::TextColored(kGrey, "The catalog has no component list for this recipe yet.");
        return;
    }
    if (guide->steps.size() > 1 && cfg_.subCombineMode == SubCombineMode::Direct) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(kYellow, "The shopping list leaves sub-combine ingredients out.");
        SameLineIfFits(ButtonWidth("Include them"));
        if (ImGui::SmallButton("Include them")) {
            cfg_.subCombineMode = SubCombineMode::Recursive;
        }
        ImGui::SetItemTooltip("Turns on Recursive sub-combines in Planning options.");
    }

    if (cfg_.guideTreeView) {
        ImGui::SeparatorText("Ingredient tree");
        ImGui::PushID(r.id);
        DrawGuideTree(*guide);
        ImGui::PopID();
        return;
    }

    char heading[64];
    std::snprintf(heading, sizeof(heading), "%zu step%s, in order", guide->steps.size(),
                  guide->steps.size() == 1 ? "" : "s");
    ImGui::SeparatorText(heading);
    ImGui::PushID(r.id);
    for (size_t i = 0; i < guide->steps.size(); ++i) {
        DrawGuideStep(guide->steps[i], static_cast<int>(i) + 1, static_cast<int>(guide->steps.size()), guide->steps);
    }
    ImGui::PopID();
}

void MainWindow::DrawGuidePager(int page) {
    const auto& pages = guides_.pages;
    const int count = static_cast<int>(pages.size());
    auto go = [&](int target) {
        guidePage_ = target;
        selectedRecipe_ = pages[static_cast<size_t>(target)].recipe->id;
        guideOnQueue_ = true;
    };
    const bool canPrev = page > 0;
    const bool canNext = count > 0 && page < count - 1;

    ImGui::BeginDisabled(!canPrev);
    if (ImGui::Button("<  Prev")) {
        go(page - 1);
    }
    ImGui::EndDisabled();
    char position[48];
    if (page >= 0) {
        std::snprintf(position, sizeof(position), "Recipe %d of %d", page + 1, count);
    } else {
        std::snprintf(position, sizeof(position), "%s", count > 0 ? "Not in the queue" : "Queue is empty");
    }
    SameLineIfFits(ImGui::CalcTextSize(position).x);
    ImGui::AlignTextToFramePadding();
    if (page >= 0) {
        ImGui::TextUnformatted(position);
    } else {
        ImGui::TextDisabled("%s", position);
    }
    SameLineIfFits(ButtonWidth("Next  >"));
    ImGui::BeginDisabled(!canNext);
    if (ImGui::Button("Next  >")) {
        go(page < 0 ? 0 : page + 1);
    }
    ImGui::EndDisabled();
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput) {
        if (canPrev && ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {
            go(page - 1);
        } else if (canNext && ImGui::IsKeyPressed(ImGuiKey_RightArrow)) {
            go(page < 0 ? 0 : page + 1);
        }
    }

    const float font = ImGui::GetFontSize();
    SameLineIfFits(font * 10.0f, font);
    ImGui::SetNextItemWidth(std::min(font * 16.0f, ImGui::GetContentRegionAvail().x));
    const char* jumpPreview = page >= 0 ? pages[static_cast<size_t>(page)].recipe->name.c_str() : "Jump to...";
    if (ImGui::BeginCombo("##jump", jumpPreview, ImGuiComboFlags_HeightLarge)) {
        for (int i = 0; i < count; ++i) {
            const CraftGuide& g = pages[static_cast<size_t>(i)];
            ImGui::PushID(i);
            char label[256];
            std::snprintf(label, sizeof(label), "%d. %s", i + 1, g.recipe->name.c_str());
            if (ImGui::Selectable(label, i == page, ImGuiSelectableFlags_AllowOverlap)) {
                go(i);
            }
            ImGui::SameLine();
            ImGui::TextColored(StatusColor(g.status), "%s", CraftabilityLabel(g.status));
            ImGui::PopID();
        }
        if (count == 0) {
            ImGui::TextDisabled("Nothing queued to craft.");
        }
        ImGui::EndCombo();
    }
    if (!guides_.bookRecipes.empty()) {
        const std::string pill = std::to_string(guides_.bookRecipes.size()) + " from books";
        SameLineIfFits(PillWidth(pill.c_str()));
        ui::Pill(pill.c_str(), kCyan);
        ImGui::SetItemTooltip("Queued recipes taught by a recipe book are scribed, not crafted, so they get no "
                              "page here. See the Books tab in Materials Needed.");
    }
    if (!guides_.learnedInSteps.empty()) {
        const std::string pill = std::to_string(guides_.learnedInSteps.size()) + " inside other recipes";
        SameLineIfFits(PillWidth(pill.c_str()));
        ui::Pill(pill.c_str(), kCyan);
        if (ImGui::BeginItemTooltip()) {
            ImGui::TextUnformatted("These queued recipes are sub-combines of other queued recipes.\n"
                                   "You learn them while working through those pages:");
            for (const auto& [id, host] : guides_.learnedInSteps) {
                ImGui::BulletText("%s  (in %s)", catalog_.recipes.at(id).name.c_str(),
                                  catalog_.recipes.at(host).name.c_str());
            }
            ImGui::EndTooltip();
        }
    }

    const ImGuiStyle& style = ImGui::GetStyle();
    SameLineIfFits(ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize("Keep on top").x, font);
    ImGui::Checkbox("Keep on top", &cfg_.guideOnTop);
    ImGui::SetItemTooltip("Keep this window above every other window, so it can stay over the game.\n"
                          "Make it narrow to leave room to play. Works with EverQuest in windowed mode.");

    // Queue action, right-aligned.
    const auto it = catalog_.recipes.find(selectedRecipe_);
    if (it == catalog_.recipes.end()) {
        return;
    }
    const int id = selectedRecipe_;
    const bool inQueue = InQueue(id);
    if (!inQueue && !Crafting() && engine_.IsKnown(id)) {
        return;
    }
    const char* label = inQueue ? "Remove from queue" : "Add to queue";
    const float buttonWidth = ButtonWidth(label);
    if (Crafting()) {
        // "Make [ n ] [-][+] [Max]  [Add to queue]", right-aligned as one group.
        const float inputWidth = font * 6.0f;
        const float maxWidth = ButtonWidth("Max");
        const float makeWidth = ImGui::CalcTextSize("Make").x + style.ItemSpacing.x + inputWidth + style.ItemSpacing.x +
                                maxWidth + style.ItemSpacing.x;
        SameLineRightAligned(makeWidth + buttonWidth);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Make");
        SameLineIfFits(inputWidth);
        DrawQuantityInput(it->second);
        SameLineIfFits(maxWidth);
        ImGui::BeginDisabled(!it->second.HasComponentData());
        if (ImGui::Button("Max")) {
            MakeMax(it->second);
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("Make as many as your farmed materials allow (sub-combines included).\n"
                              "Vendor items are counted as bought; if any are needed, the shopping\n"
                              "list opens. Adds the recipe to the queue.");
        SameLineIfFits(buttonWidth);
    } else {
        SameLineRightAligned(buttonWidth);
    }
    if (inQueue) {
        if (ImGui::Button(label)) {
            QueueRemove(id);
            SetStatus("Removed " + it->second.name + " from the queue");
        }
        ImGui::SetItemTooltip(Crafting() ? "Take this item off the crafting queue."
                                         : "Use this once the combine succeeds. Reloading after /outputfile recipes "
                                           "also\ndrops learned recipes from the guide automatically.");
    } else if (ui::PrimaryButton(label)) {
        QueueAdd(id);
        guideOnQueue_ = true;
        SetStatus("Queued " + it->second.name);
    }
}

void MainWindow::DrawContainerResultCard(const ContainerResult& result) {
    const ImVec4 tierColor = result.tier == "Raid" ? kOrange : kCyan;
    ui::Pill(result.tier.empty() ? "Result" : result.tier.c_str(), tierColor);
    ImGui::SameLine();
    ui::PushBold(1.1f);
    ImGui::TextColored(kGold, "%s", result.resultName.c_str());
    ui::PopBold();

    nlohmann::json stats = nlohmann::json::parse(result.statsJson, nullptr, false);
    if (stats.is_discarded() || !stats.is_object()) {
        ImGui::TextDisabled("EQResource item %d", result.resultItemId);
        return;
    }

    const std::string flags = JsonText(stats, "flags");
    const std::string tierLabel = JsonText(stats, "tier_label");
    if (!flags.empty() || !tierLabel.empty()) {
        ImGui::TextDisabled("%s%s%s", flags.c_str(), flags.empty() || tierLabel.empty() ? "" : "  |  ",
                            tierLabel.c_str());
    }
    DrawStatPair("Class:", JsonText(stats, "classes"));
    DrawStatPair("Race:", JsonText(stats, "races"));
    DrawStatPair("Slot:", JsonText(stats, "slots"));

    const std::string skill = JsonText(stats, "skill");
    const int damage = JsonIntValue(stats, "damage");
    const int delay = JsonIntValue(stats, "delay");
    if (!skill.empty() || damage > 0 || delay > 0) {
        std::string combat;
        if (!skill.empty()) {
            combat += skill;
        }
        if (damage > 0) {
            combat += (combat.empty() ? "" : "  ") + std::string("DMG ") + std::to_string(damage);
        }
        if (delay > 0) {
            combat += (combat.empty() ? "" : "  ") + std::string("Delay ") + std::to_string(delay);
        }
        const int bonus = JsonIntValue(stats, "dmg_bonus");
        if (bonus > 0) {
            combat += "  Bonus " + std::to_string(bonus);
        }
        const std::string ratio = JsonText(stats, "ratio");
        if (!ratio.empty()) {
            combat += "  Ratio " + ratio;
        }
        ImGui::TextUnformatted(combat.c_str());
    }

    std::string vitals;
    auto addVital = [&](const char* label, const char* key) {
        const int value = JsonIntValue(stats, key);
        if (value <= 0) {
            return;
        }
        if (!vitals.empty()) {
            vitals += "  ";
        }
        vitals += std::string(label) + " " + std::to_string(value);
    };
    addVital("AC", "ac");
    addVital("HP", "hp");
    addVital("Mana", "mana");
    addVital("End", "endurance");
    if (!vitals.empty()) {
        ImGui::TextUnformatted(vitals.c_str());
    }

    if (stats.contains("attributes") && stats["attributes"].is_object()) {
        constexpr const char* kAttrs[] = {"STR", "STA", "INT", "WIS", "AGI", "DEX", "CHA"};
        bool any = false;
        for (const char* attr : kAttrs) {
            if (!stats["attributes"].contains(attr) || !stats["attributes"][attr].is_object()) {
                continue;
            }
            const auto& pair = stats["attributes"][attr];
            const int base = pair.value("base", 0);
            const int heroic = pair.value("heroic", 0);
            if (!any) {
                any = true;
            } else {
                ImGui::SameLine();
            }
            ImGui::Text("%s %d", attr, base);
            if (heroic > 0) {
                ImGui::SameLine(0.0f, 0.0f);
                ImGui::TextColored(kCyan, " +%d", heroic);
            }
        }
    }

    if (stats.contains("resists") && stats["resists"].is_object()) {
        std::string resists;
        for (const char* name : {"Magic", "Fire", "Cold", "Disease", "Poison", "Corruption"}) {
            if (!stats["resists"].contains(name)) {
                continue;
            }
            if (!resists.empty()) {
                resists += "  ";
            }
            resists += std::string(name) + " " + std::to_string(stats["resists"][name].get<int>());
        }
        if (!resists.empty()) {
            ImGui::TextUnformatted(resists.c_str());
        }
    }

    std::string extras;
    auto addExtra = [&](const char* label, const char* key) {
        const int value = JsonIntValue(stats, key);
        if (value <= 0) {
            return;
        }
        if (!extras.empty()) {
            extras += "  ";
        }
        extras += std::string(label) + " " + std::to_string(value);
    };
    addExtra("Attack", "attack");
    addExtra("HP Regen", "hp_regen");
    addExtra("Mana Regen", "mana_regen");
    addExtra("Heal", "heal_amount");
    addExtra("Spell Dmg", "spell_damage");
    addExtra("Clairvoyance", "clairvoyance");
    if (!extras.empty()) {
        ImGui::TextUnformatted(extras.c_str());
    }

    DrawStatPair("Effect:", JsonText(stats, "effect"));
    DrawStatPair("Focus:", JsonText(stats, "focus"));
    DrawStatPair("Aug:", JsonText(stats, "aug_type"));
    if (stats.contains("aug_slots") && stats["aug_slots"].is_array()) {
        std::string slots;
        for (const auto& slot : stats["aug_slots"]) {
            if (!slot.is_string()) {
                continue;
            }
            if (!slots.empty()) {
                slots += ", ";
            }
            slots += slot.get<std::string>();
        }
        DrawStatPair("Aug slots:", slots);
    }
    const std::string size = JsonText(stats, "size");
    const std::string weight = JsonText(stats, "weight");
    const int req = JsonIntValue(stats, "req_level");
    std::string footer;
    if (!size.empty()) {
        footer += "Size " + size;
    }
    if (!weight.empty()) {
        footer += (footer.empty() ? "" : "  ") + std::string("Wt ") + weight;
    }
    if (req > 0) {
        footer += (footer.empty() ? "" : "  ") + std::string("Req ") + std::to_string(req);
    }
    if (!footer.empty()) {
        ImGui::TextDisabled("%s", footer.c_str());
    }
    const std::string info = JsonText(stats, "info");
    if (!info.empty()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 42.0f);
        ImGui::TextDisabled("%s", info.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::TextDisabled("EQResource item %d", result.resultItemId);
}

void MainWindow::DrawContainerResultCards(int containerItemId) {
    const auto it = catalog_.resultsForContainer.find(containerItemId);
    if (it == catalog_.resultsForContainer.end() || it->second.empty()) {
        return;
    }
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 42.0f);
    bool first = true;
    for (const ContainerResult& result : it->second) {
        if (!first) {
            ImGui::Separator();
        }
        first = false;
        DrawContainerResultCard(result);
    }
    ImGui::PopTextWrapPos();
}

void MainWindow::DrawContainerResultTooltip(int containerItemId) {
    const auto it = catalog_.resultsForContainer.find(containerItemId);
    if (it == catalog_.resultsForContainer.end() || it->second.empty()) {
        return;
    }
    if (!ImGui::BeginItemTooltip()) {
        return;
    }
    DrawContainerResultCards(containerItemId);
    ImGui::EndTooltip();
}

void MainWindow::DrawGuideHeader(const CraftGuide& guide, bool inQueue) {
    const Recipe& r = *guide.recipe;
    const Tradeskill* skill = catalog_.FindTradeskill(r.tradeskillId);
    const float gap = ImGui::GetFontSize() * 1.5f;

    ImGui::PushTextWrapPos(0.0f);
    ui::Heading(r.name.c_str(), 1.3f);
    DrawContainerResultTooltip(r.outputItemId);
    ImGui::PopTextWrapPos();
    ImGui::TextDisabled("%s  |  Trivial %s  |  Recipe %d%s%s", skill ? skill->name.c_str() : "",
                        TrivialText(r.trivial).c_str(), r.id, r.expansion.empty() ? "" : "  |  ",
                        r.expansion.c_str());

    const bool known = engine_.IsKnown(r.id);
    constexpr const char* kFarmPopup = "Needs Farming###needsFarming";
    if (known) {
        ui::Pill("Learned", kGreen);
    }
    // Crafting mode still needs the material status on recipes the character already knows.
    if (!known || Crafting()) {
        if (known) {
            SameLineIfFits(PillWidth(CraftabilityLabel(guide.status)));
        }
        if (guide.status == Craftability::NeedsFarm && guide.itemsToFarm > 0) {
            if (ui::PillButton(CraftabilityLabel(guide.status), StatusColor(guide.status))) {
                ImGui::OpenPopup(kFarmPopup);
            }
            ImGui::SetItemTooltip("Click to see the %d item%s you need to farm.", guide.itemsToFarm,
                                  guide.itemsToFarm == 1 ? "" : "s");
        } else {
            ui::Pill(CraftabilityLabel(guide.status), StatusColor(guide.status));
        }
    }
    DrawFarmingPopup(kFarmPopup, guide);
    if (!inQueue && !known) {
        SameLineIfFits(PillWidth("Not queued"));
        ui::Pill("Not queued", kGrey);
    }
    if (r.isBugged) {
        SameLineIfFits(PillWidth("Bugged"));
        ui::Pill("Bugged", kOrange);
    }
    SameLineIfFits(ImGui::CalcTextSize("EQTC ZAM EQResource").x, ImGui::GetFontSize());
    DrawRecipeLinks(r, true);
    ImGui::Spacing();

    // The containers are what you need to have on hand, so make them stand out.
    const char* container = r.container.empty() ? "-" : r.container.c_str();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Container");
    SameLineForText(container);
    ui::PushBold(1.15f);
    ImGui::TextColored(kGold, "%s", container);
    ui::PopBold();
    std::vector<std::string> others;
    for (const CraftStep& step : guide.steps) {
        const std::string& c = step.recipe->container;
        if (!c.empty() && c != r.container && std::find(others.begin(), others.end(), c) == others.end()) {
            others.push_back(c);
        }
    }
    if (!others.empty()) {
        std::string list;
        for (const std::string& extra : others) {
            if (!list.empty()) {
                list += ", ";
            }
            list += extra;
        }
        list = "+ " + list;
        SameLineForText(list.c_str());
        ImGui::TextColored(kGold, "%s", list.c_str());
        ImGui::SetItemTooltip("Sub-combines in this guide use these containers too.");
    }

    // "Label value" pairs that stay together and move to the next line as a unit.
    auto stat = [&](const char* label, const std::string& value, const ImVec4& color, bool newLine) {
        const ImGuiStyle& style = ImGui::GetStyle();
        if (!newLine) {
            SameLineIfFits(ImGui::CalcTextSize(label).x + style.ItemSpacing.x + ImGui::CalcTextSize(value.c_str()).x,
                           gap);
        }
        ImGui::TextDisabled("%s", label);
        ImGui::SameLine();
        ImGui::TextColored(color, "%s", value.c_str());
    };
    const ImVec4 textColor = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    stat("Yield", std::to_string(r.outputQuantity), textColor, false);

    if (!guide.steps.empty()) {
        int combines = 0;
        for (const CraftStep& step : guide.steps) {
            combines += step.combines;
        }
        stat("Combines", std::to_string(combines), textColor, true);
        if (guide.buyCostCp > 0) {
            stat("To buy", FormatCopper(guide.buyCostCp), kGold, false);
        } else {
            stat("To buy", "nothing", kGreen, false);
        }
        if (guide.itemsToFarm > 0) {
            stat("To farm", std::to_string(guide.itemsToFarm) + (guide.itemsToFarm == 1 ? " item" : " items"),
                 kOrange, false);
        } else {
            stat("To farm", "nothing", kGreen, false);
        }
    }

    if (r.HasComponentData()) {
        const std::string rKey = rowsKey_ + '|' + std::to_string(r.id);
        if (rKey != makeReadoutKey_) {
            makeReadoutKey_ = rKey;
            makeReadout_ = engine_.CountInventoryRuns(r.id, cfg_);
        }
        if (makeReadout_.hasData) {
            if (makeReadout_.runsFromStock > 0) {
                ImGui::TextDisabled("From inventory");
                SameLineIfFits(ImGui::GetFontSize() * 8.0f);
                const int runs = makeReadout_.runsFromStock;
                if (r.outputQuantity > 1) {
                    ImGui::TextColored(kGreen, "You can make this %d%s time%s from inventory (%d%s items)", runs,
                                       makeReadout_.capped ? "+" : "", runs == 1 ? "" : "s", runs * r.outputQuantity,
                                       makeReadout_.capped ? "+" : "");
                } else {
                    ImGui::TextColored(kGreen, "You can make this %d%s time%s from inventory", runs,
                                       makeReadout_.capped ? "+" : "", runs == 1 ? "" : "s");
                }
            } else {
                ImGui::TextDisabled("Missing for one combine");
                SameLineIfFits(ImGui::GetFontSize() * 6.0f);
                std::string parts;
                if (makeReadout_.missingDropped > 0) {
                    parts += std::to_string(makeReadout_.missingDropped) + " dropped";
                }
                if (makeReadout_.missingVendor > 0) {
                    if (!parts.empty()) {
                        parts += ", ";
                    }
                    parts += std::to_string(makeReadout_.missingVendor) + " vendor";
                }
                ImGui::TextColored(makeReadout_.missingDropped > 0 ? kOrange : kYellow, "%s",
                                   parts.empty() ? "none" : parts.c_str());
            }
        }
    }

    auto detail = [](const char* label, const std::string& value, const ImVec4* color) {
        ImGui::TextDisabled("%s", label);
        SameLineForText(value.c_str());
        ImGui::PushTextWrapPos(0.0f);
        if (color) {
            ImGui::TextColored(*color, "%s", value.c_str());
        } else {
            ImGui::TextUnformatted(value.c_str());
        }
        ImGui::PopTextWrapPos();
    };
    if (!r.recipeBook.empty()) {
        std::string book = r.recipeBook;
        std::replace(book.begin(), book.end(), '_', ' ');
        detail("Recipe book", book, &kCyan);
    }
    if (!r.freebieNpc.empty()) {
        std::string npc = r.freebieNpc;
        std::replace(npc.begin(), npc.end(), '_', ' ');
        detail("Freebie NPC", npc, &kCyan);
    }
    if (!r.reqClass.empty() || !r.reqRace.empty()) {
        detail("Requires", r.reqClass + " " + r.reqRace, nullptr);
    }
    if (!r.notes.empty()) {
        detail("Notes", r.notes, nullptr);
    }

    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("View");
    ImGui::SameLine();
    if (ImGui::RadioButton("Steps", !cfg_.guideTreeView)) {
        cfg_.guideTreeView = false;
    }
    ImGui::SetItemTooltip("Numbered steps in crafting order, with a shopping table for each.");
    SameLineIfFits(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize("Tree").x);
    if (ImGui::RadioButton("Tree", cfg_.guideTreeView)) {
        cfg_.guideTreeView = true;
    }
    ImGui::SetItemTooltip("Every ingredient nested under the item it goes into, like ShareCraft.");
}

void MainWindow::DrawFarmingPopup(const char* popupId, const CraftGuide& guide) {
    if (!ImGui::BeginPopup(popupId)) {
        return;
    }
    struct FarmLine {
        int itemId = 0;
        std::string name;
        long long missing = 0;
        std::vector<std::string> usedIn;
    };
    // Sub-combines can need the same item, so total it per item.
    std::vector<FarmLine> lines;
    for (const CraftStep& step : guide.steps) {
        for (const StepPart& part : step.parts) {
            if (part.missing <= 0) {
                continue;
            }
            const int itemId = part.component->itemId;
            auto it = std::find_if(lines.begin(), lines.end(), [&](const FarmLine& l) { return l.itemId == itemId; });
            if (it == lines.end()) {
                lines.push_back(FarmLine{itemId, part.component->itemName, 0, {}});
                it = std::prev(lines.end());
            }
            it->missing += part.missing;
            if (std::find(it->usedIn.begin(), it->usedIn.end(), step.recipe->name) == it->usedIn.end()) {
                it->usedIn.push_back(step.recipe->name);
            }
        }
    }
    std::sort(lines.begin(), lines.end(), [](const FarmLine& a, const FarmLine& b) { return a.name < b.name; });

    ui::Heading("Needs Farming");
    ImGui::TextColored(kGold, "%s", guide.recipe->name.c_str());
    if (lines.empty()) {
        ImGui::TextDisabled("Nothing left to farm once sub-combines are planned.");
        ImGui::EndPopup();
        return;
    }
    ImGui::TextDisabled("No vendor sells these and you don't own enough. Click an item to look it up.");
    ImGui::Spacing();
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV |
                                  ImGuiTableFlags_SizingFixedFit;
    if (ImGui::BeginTable("farmList", 5, flags)) {
        ImGui::TableSetupColumn("Item");
        ImGui::TableSetupColumn("Need");
        ImGui::TableSetupColumn("Own");
        ImGui::TableSetupColumn("Where to get it");
        ImGui::TableSetupColumn("##eqtc");
        ImGui::TableHeadersRow();
        for (const FarmLine& line : lines) {
            const Item* item = catalog_.FindItem(line.itemId);
            ImGui::PushID(line.itemId);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(line.name.c_str())) {
                ShowInLookup(line.itemId, line.name);
                ImGui::CloseCurrentPopup();
            }
            if (ImGui::BeginItemTooltip()) {
                ImGui::TextUnformatted("Used in:");
                for (const std::string& recipe : line.usedIn) {
                    ImGui::BulletText("%s", recipe.c_str());
                }
                ImGui::EndTooltip();
            }
            ImGui::TableNextColumn();
            ImGui::TextColored(kOrange, "%lld", line.missing);
            ImGui::TableNextColumn();
            ImGui::Text("%d", engine_.Available(line.itemId, cfg_));
            ImGui::TableNextColumn();
            const std::string action = item && !item->farmAction.empty() ? item->farmAction : "Find";
            const bool hasZone = item && !item->farmZone.empty();
            if (hasZone) {
                ImGui::TextColored(kOrange, "%s: %s", action.c_str(), item->farmZone.c_str());
            } else {
                ImGui::TextColored(kOrange, "%s", action.c_str());
            }
            const char* route = hasZone ? FindZoneRoute(item->farmZone) : nullptr;
            const bool hasMob = item && !item->farmMob.empty();
            if ((route || hasMob) && ImGui::BeginItemTooltip()) {
                if (hasMob) {
                    ImGui::Text("%s: %s", MobTooltipLabel(action), item->farmMob.c_str());
                }
                if (route) {
                    ImGui::Text("How to get there:\n%s", route);
                }
                ImGui::EndTooltip();
            }
            ImGui::TableNextColumn();
            DrawEqtcItemLink(line.name, item ? item->eqtcItemId : 0);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndPopup();
}

void MainWindow::DrawGuideStep(const CraftStep& step, int number, int count, const std::vector<CraftStep>& steps) {
    const Recipe& r = *step.recipe;
    const bool isFinal = number == count;
    auto stepOf = [&](int recipeId) {
        for (size_t i = 0; i < steps.size(); ++i) {
            if (steps[i].recipe->id == recipeId) {
                return static_cast<int>(i) + 1;
            }
        }
        return 0;
    };

    // The header text is split in three so the quantity can be drawn in its own colour:
    // headPre + headNum + headPost. (headNum is empty when the step has no "make N" quantity.)
    const int made = step.combines * r.outputQuantity;
    const bool isEnchant = r.id < 0;
    const std::string madeText = std::to_string(made);
    std::string headPre;
    std::string headNum;
    std::string headPost;
    if (count == 1) {
        if (step.combines > 1) {
            headPre = "Make ";
            headNum = madeText;
            headPost = " x " + r.name;
        } else {
            headPre = "Combine " + r.name;
        }
    } else if (isFinal) {
        if (step.combines > 1) {
            headPre = "Step " + std::to_string(number) + "  -  Final: make ";
            headNum = madeText;
            headPost = " x " + r.name;
        } else {
            headPre = "Step " + std::to_string(number) + "  -  Final combine: " + r.name;
        }
    } else if (isEnchant) {
        headPre = "Step " + std::to_string(number) +
                  (r.enchanterHandOff ? "  -  Have an Enchanter enchant " : "  -  Enchant ");
        headNum = madeText;
        headPost = " x " + r.name;
    } else {
        headPre = "Step " + std::to_string(number) + "  -  Make ";
        headNum = madeText;
        headPost = " x " + r.name;
    }
    // The visible text is drawn by hand after the header, so the header itself only carries an ID.
    const char* label = "###step";
    ImGui::PushID(r.id);
    if (isFinal) {
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.35f));
    }
    // When the log shows a step's combines are all made, collapse it once and expand the next unfinished step.
    const std::string guideKey = std::to_string(steps.back().recipe->id) + ":";
    const std::string stepKey = guideKey + std::to_string(r.id);
    const auto stepDone = [&](const CraftStep& s) { return s.combines > 0 && MadeThisSession(*s.recipe) >= s.combines; };
    if (stepKey == guideStepToOpen_) {
        ImGui::SetNextItemOpen(true);
        guideStepToOpen_.clear();
    } else if (stepDone(step) && guideStepsDone_.insert(stepKey).second) {
        ImGui::SetNextItemOpen(false);
        for (size_t i = static_cast<size_t>(number); i < steps.size(); ++i) {
            if (!stepDone(steps[i])) {
                guideStepToOpen_ = guideKey + std::to_string(steps[i].recipe->id);
                break;
            }
        }
    }
    // Only the first step starts expanded; the rest start collapsed.
    const bool open = ImGui::CollapsingHeader(label, number == 1 ? ImGuiTreeNodeFlags_DefaultOpen : 0);
    DrawContainerResultTooltip(r.outputItemId);
    if (isFinal) {
        ImGui::PopStyleColor();
    }
    {
        // Draw the header text over the (empty) header. The quantity is gold while still to make, green once made.
        const ImGuiStyle& style = ImGui::GetStyle();
        const ImVec2 rectMin = ImGui::GetItemRectMin();
        const ImVec2 rectMax = ImGui::GetItemRectMax();
        ImVec2 pos(rectMin.x + ImGui::GetFontSize() + style.FramePadding.x * 3.0f, rectMin.y + style.FramePadding.y);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImU32 textCol = ImGui::GetColorU32(ImGuiCol_Text);
        const ImU32 numCol = ImGui::GetColorU32(stepDone(step) ? kGreen : kGold);
        dl->PushClipRect(rectMin, rectMax, true);
        dl->AddText(pos, textCol, headPre.c_str());
        pos.x += ImGui::CalcTextSize(headPre.c_str()).x;
        if (!headNum.empty()) {
            dl->AddText(pos, numCol, headNum.c_str());
            pos.x += ImGui::CalcTextSize(headNum.c_str()).x;
            dl->AddText(pos, textCol, headPost.c_str());
        }
        dl->PopClipRect();
    }
    if (!open) {
        ImGui::PopID();
        return;
    }

    const Tradeskill* skill = catalog_.FindTradeskill(r.tradeskillId);
    ImGui::TextColored(kGold, "%s", r.container.empty() ? "No container listed" : r.container.c_str());
    char info[256];
    if (isEnchant) {
        std::snprintf(info, sizeof(info), "|  %s  |  %d cast%s, yields %d each",
                      r.enchanterHandOff ? "Enchanter hand-off" : "Enchant", step.combines,
                      step.combines == 1 ? "" : "s", r.outputQuantity);
    } else {
        std::snprintf(info, sizeof(info), "|  %s  |  Trivial %s  |  %d combine%s, yields %d each",
                      skill ? skill->name.c_str() : "", TrivialText(r.trivial).c_str(), step.combines,
                      step.combines == 1 ? "" : "s", r.outputQuantity);
    }
    SameLineForText(info);
    ImGui::TextDisabled("%s", info);
    if (const int done = MadeThisSession(r); done > 0) {
        const bool finished = done >= step.combines;
        const std::string progress =
            std::to_string(std::min(done, step.combines)) + " / " + std::to_string(step.combines) + " made";
        SameLineIfFits(PillWidth(progress.c_str()));
        ui::Pill(progress.c_str(), finished ? kGreen : kCyan);
        ImGui::SetItemTooltip("Successful combines of this item seen in the EverQuest log this session (%d in total).",
                              done);
    }
    if (!isFinal) {
        if (isEnchant && r.enchanterHandOff) {
            SameLineIfFits(PillWidth("Needs an Enchanter"));
            ui::Pill("Needs an Enchanter", kOrange);
            ImGui::SetItemTooltip("Only an Enchanter can cast this. Make the bar listed below (anyone can), give it\n"
                                  "to an Enchanter to enchant, then use the enchanted bar in the next step.\n"
                                  "Turn on \"I can cast enchant spells\" if you are the Enchanter.");
        } else if (isEnchant) {
            SameLineIfFits(PillWidth("Enchant spell"));
            ui::Pill("Enchant spell", kCyan);
            ImGui::SetItemTooltip("Caster enchantment step (does not count toward tradeskill 350).");
        } else {
            const bool known = engine_.IsKnown(r.id);
            if (!Crafting() && InQueue(r.id) && !known) {
                SameLineIfFits(PillWidth("In your queue"));
                ui::Pill("In your queue", kGreen);
                ImGui::SetItemTooltip("Making it here learns it, so it has no page of its own.");
            } else {
                SameLineIfFits(PillWidth(known ? "Learned" : "Not learned"));
                ui::Pill(known ? "Learned" : "Not learned", known ? kGreen : kCyan);
                if (!known) {
                    ImGui::SetItemTooltip("A successful combine also teaches you this sub-combine.");
                }
            }
        }
        std::string feeds;
        for (size_t i = 0; i < steps.size(); ++i) {
            for (const StepPart& part : steps[i].parts) {
                if (part.craftRecipeId == r.id) {
                    feeds += (feeds.empty() ? "" : ", ") + std::to_string(i + 1);
                    break;
                }
            }
        }
        if (!feeds.empty()) {
            feeds = "-> used in step " + feeds;
            SameLineForText(feeds.c_str());
            ImGui::TextDisabled("%s", feeds.c_str());
        }
    }
    if (!isEnchant) {
        SameLineIfFits(ImGui::CalcTextSize("EQTC ZAM EQResource").x, ImGui::GetFontSize());
        DrawRecipeLinks(r, true);
    }

    if (!isFinal && r.outputItemId > 0) {
        const auto alternates = engine_.AlternateSubRecipes(r.outputItemId, cfg_);
        if (alternates.size() >= 2) {
            const auto pinnedIt = cfg_.preferredSubRecipes.find(r.outputItemId);
            const int pinnedId = pinnedIt == cfg_.preferredSubRecipes.end() ? 0 : pinnedIt->second;
            auto formatAlt = [&](const Recipe& alt) {
                if (alt.id < 0) {
                    return alt.name + " (Enchant - " + alt.container + ")";
                }
                const Tradeskill* altSkill = catalog_.FindTradeskill(alt.tradeskillId);
                return alt.name + " (" + (altSkill ? altSkill->name : "Craft") + ", Trivial " +
                       TrivialText(alt.trivial) + ")";
            };
            std::string preview = "Auto (" + r.name + ")";
            if (pinnedId != 0) {
                for (const Recipe* alt : alternates) {
                    if (alt->id == pinnedId) {
                        preview = "Pinned: " + formatAlt(*alt);
                        break;
                    }
                }
            }
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("Sub-recipe");
            SameLineIfFits(ImGui::GetFontSize() * 12.0f);
            ImGui::SetNextItemWidth(std::min(ImGui::GetFontSize() * 26.0f, ImGui::GetContentRegionAvail().x));
            if (ImGui::BeginCombo("##altSubRecipe", preview.c_str())) {
                if (ImGui::Selectable("Auto (fewest missing, lowest vendor cost)", pinnedId == 0)) {
                    cfg_.preferredSubRecipes.erase(r.outputItemId);
                }
                for (const Recipe* alt : alternates) {
                    const std::string itemLabel = formatAlt(*alt) + "##alt" + std::to_string(alt->id);
                    if (ImGui::Selectable(itemLabel.c_str(), pinnedId == alt->id)) {
                        cfg_.preferredSubRecipes[r.outputItemId] = alt->id;
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SetItemTooltip("More than one recipe makes %s.\n"
                                  "Pin a preferred sub-recipe here (saved in your config) or leave on Auto.",
                                  catalog_.ItemName(r.outputItemId).c_str());
        }
    }

    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_SizingStretchProp;
    if (ImGui::BeginTable("parts", 4, flags)) {
        ImGui::TableSetupColumn("Item", ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("Need", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Owned", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("How to get it", ImGuiTableColumnFlags_WidthStretch, 4.0f);
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < step.parts.size(); ++i) {
            const StepPart& part = step.parts[i];
            const RecipeComponent& comp = *part.component;
            const ItemHoldings h = engine_.Holdings(comp.itemId);
            const int owned = engine_.Available(comp.itemId, cfg_);
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();

            ImGui::TableNextColumn();
            if (WrappedSelectable("##item", comp.itemName.c_str(), ImGui::GetStyleColorVec4(ImGuiCol_Text))) {
                ShowInLookup(comp.itemId, comp.itemName);
            }
            ImGui::SetItemTooltip("Click to see other recipes that use %s", comp.itemName.c_str());
            if (comp.isReturned) {
                SameLineIfFits(PillWidth("tool"));
                ui::Pill("tool", kGrey);
                ImGui::SetItemTooltip("Returned after the combine, so one is enough.");
            }

            ImGui::TableNextColumn();
            ImGui::Text("%lld", part.need);

            ImGui::TableNextColumn();
            if (owned >= part.need) {
                ImGui::TextColored(kGreen, "%d", owned);
            } else {
                ImGui::Text("%d", owned);
            }
            if (ImGui::BeginItemTooltip()) {
                ImGui::Text("Inventory %d, keyring %d", h.inventory, h.keyring);
                ImGui::Text("Bank %d, shared bank %d", h.bank, h.sharedBank);
                ImGui::Text("Dragon's Hoard %d, depot %d", h.hoard, h.depot);
                if (h.realEstate > 0) {
                    ImGui::Text("Housing crates %d", h.realEstate);
                }
                const bool noTrade = engine_.IsNoTrade(comp.itemId);
                if (h.alt > 0) {
                    ImGui::Text("Other characters %d (%s)", h.alt, noTrade ? "No Trade, cannot be moved here" : "backup");
                }
                if (h.guildBank > 0) {
                    ImGui::Text("Guild bank %d (%s)", h.guildBank,
                                noTrade ? "No Trade, cannot be moved here" : "used last");
                }
                ImGui::TextDisabled("Storage turned off in Settings does not count as owned.");
                ImGui::EndTooltip();
            }

            ImGui::TableNextColumn();
            if (part.toolCovered) {
                int toolStep = 0;
                for (size_t s = 0; s < steps.size() && toolStep == 0; ++s) {
                    for (const StepPart& other : steps[s].parts) {
                        if (other.component->itemId == comp.itemId && !other.toolCovered) {
                            toolStep = static_cast<int>(s) + 1;
                            break;
                        }
                    }
                }
                if (toolStep > 0) {
                    ImGui::TextDisabled("Same tool as step %d", toolStep);
                } else {
                    ImGui::TextDisabled("Tool already planned for an earlier queued recipe");
                }
            }
            if (part.fromStock > 0) {
                const bool pull = h.inventory + h.keyring < part.fromStock;
                ImGui::TextColored(kGreen, "Use %lld owned%s", part.fromStock, pull ? " (pull from bank/depot)" : "");
            }
            if (part.toBuy > 0) {
                const VendorOffer* offer = engine_.BestOffer(comp.itemId, cfg_);
                const auto v = offer ? catalog_.vendors.find(offer->vendorId) : catalog_.vendors.end();
                if (offer && v != catalog_.vendors.end()) {
                    const std::string costText =
                        offer->isFree ? "Free" : FormatCopper(offer->priceCp * part.toBuy);
                    char buyText[512];
                    std::snprintf(buyText, sizeof(buyText), "Buy %lld - %s - %s (%s)", part.toBuy,
                                  costText.c_str(), v->second.name.c_str(), v->second.zoneShortName.c_str());
                    ImGui::PushID(static_cast<int>(comp.itemId));
                    if (WrappedSelectable("##buy", buyText, kYellow) && v->second.hasLoc) {
                        char loc[96];
                        std::snprintf(loc, sizeof(loc), "%.0f, %.0f, %.0f", v->second.locY, v->second.locX,
                                      v->second.locZ);
                        CopyWaypoint(loc, v->second.name);
                    }
                    ImGui::PopID();
                    if (ImGui::BeginItemTooltip()) {
                        if (offer->isFree) {
                            ImGui::TextUnformatted("Free each");
                        } else {
                            ImGui::Text("%s each", FormatCopper(offer->priceCp).c_str());
                        }
                        if (offer->isLimited) {
                            ImGui::TextColored(kOrange, "Limited vendor stock per server/zone reset");
                        }
                        if (const std::string faction = v->second.FactionRequirement(); !faction.empty()) {
                            ImGui::TextColored(kRed, "Needs faction: %s", faction.c_str());
                        }
                        if (const char* route = FindZoneRoute(v->second.zoneShortName)) {
                            ImGui::Text("How to get there: %s", route);
                        }
                        if (v->second.hasLoc) {
                            ImGui::Text("Loc %.0f, %.0f, %.0f", v->second.locY, v->second.locX, v->second.locZ);
                            ImGui::TextColored(kGreen, "Click to copy: /waypoint %.0f, %.0f, %.0f", v->second.locY,
                                               v->second.locX, v->second.locZ);
                            ImGui::TextDisabled("Paste it into EverQuest chat to get a marker to follow.");
                        } else {
                            ImGui::TextDisabled("No location known for this vendor.");
                        }
                        if (!v->second.notes.empty()) {
                            ImGui::TextUnformatted(v->second.notes.c_str());
                        }
                        ImGui::EndTooltip();
                    }
                    if (offer->isLimited) {
                        SameLineIfFits(PillWidth("limited"));
                        ui::Pill("limited", kOrange);
                        ImGui::SetItemTooltip("Vendor starts with a limited stock per server/zone reset.");
                    }
                } else {
                    ImGui::TextColored(kYellow, "Buy %lld", part.toBuy);
                }
            }
            if (part.toCraft > 0) {
                const Recipe* maker = part.craftRecipeId < 0 ? catalog_.FindRecipe(part.craftRecipeId) : nullptr;
                const char* verb = part.craftRecipeId >= 0 ? "Craft"
                                   : (maker && maker->enchanterHandOff) ? "Enchanter enchants" : "Enchant";
                ImGui::TextColored(kCyan, "%s %lld in step %d", verb, part.toCraft, stepOf(part.craftRecipeId));
            }
            if (part.fromLeftover > 0) {
                ImGui::TextColored(kCyan, "Use %lld left over from an earlier combine", part.fromLeftover);
                ImGui::SetItemTooltip("A sub-combine already planned makes more than it needs; the extra covers this.");
            }
            if (part.missing > 0) {
                const Item* item = catalog_.FindItem(comp.itemId);
                if (item && !item->farmAction.empty()) {
                    ImGui::TextColored(kOrange, "%s %lld%s%s", item->farmAction.c_str(), part.missing,
                                       item->farmZone.empty() ? "" : " - ", item->farmZone.c_str());
                } else if (item && item->isVendorSold) {
                    ImGui::TextColored(kOrange, "Buy %lld outside PoK", part.missing);
                } else {
                    ImGui::TextColored(kOrange, "Find %lld - unknown source", part.missing);
                }
                if (item && !item->farmMob.empty()) {
                    ImGui::SetItemTooltip("%s: %s", MobTooltipLabel(item->farmAction), item->farmMob.c_str());
                }
                SameLineIfFits(ImGui::CalcTextSize("ZAM").x);
                DrawZamItemLink(comp.itemName, comp.itemId, item ? item->zamItemId : 0);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    ImGui::PopID();
}

void MainWindow::DrawGuideTree(const CraftGuide& guide) {
    if (guide.steps.empty()) {
        return;
    }
    std::map<int, const CraftStep*> stepsById;
    for (const CraftStep& step : guide.steps) {
        stepsById[step.recipe->id] = &step;
    }
    ImGui::TextDisabled("Amounts are per combine. Hover an ingredient for totals, click it to look it up.");
    if (ImGui::BeginChild("tree", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) {
        ImGui::PushTextWrapPos(0.0f);
        const CraftStep& root = guide.steps.back();
        DrawGuideTreeNode(root, root.combines * root.recipe->outputQuantity, stepsById, 0);
        ImGui::PopTextWrapPos();
    }
    ImGui::EndChild();
}

void MainWindow::DrawGuideTreeNode(const CraftStep& step, int amount,
                                   const std::map<int, const CraftStep*>& stepsById, int depth) {
    const Recipe& r = *step.recipe;
    std::string recipeTag;
    if (r.id < 0) {
        recipeTag = "(Enchant, " + r.container + ")";
    } else {
        const Tradeskill* skill = catalog_.FindTradeskill(r.tradeskillId);
        const std::string where = !r.container.empty() ? r.container : skill ? skill->name : "Craft";
        recipeTag = "(" + where + ", " + TrivialText(r.trivial) + ", Yield " + std::to_string(r.outputQuantity) + ")";
    }
    const bool open = ImGui::TreeNodeEx("##recipe",
                                        ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_DrawLinesToNodes |
                                            ImGuiTreeNodeFlags_SpanLabelWidth,
                                        "%dx %s", amount, r.name.c_str());
    if (catalog_.resultsForContainer.count(r.outputItemId)) {
        DrawContainerResultTooltip(r.outputItemId);
    } else {
        ImGui::SetItemTooltip("%d combine%s in total", step.combines, step.combines == 1 ? "" : "s");
    }
    SameLineForText(recipeTag.c_str());
    ImGui::TextColored(kGold, "%s", recipeTag.c_str());
    if (!open) {
        return;
    }

    for (size_t i = 0; i < step.parts.size(); ++i) {
        const StepPart& part = step.parts[i];
        const RecipeComponent& comp = *part.component;
        ImGui::PushID(static_cast<int>(i));
        const auto sub = part.toCraft > 0 ? stepsById.find(part.craftRecipeId) : stepsById.end();
        if (sub != stepsById.end() && sub->second != &step && depth < 32) {
            DrawGuideTreeNode(*sub->second, comp.quantity, stepsById, depth + 1);
            ImGui::PopID();
            continue;
        }

        ImGui::TreeNodeEx("##item",
                          ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen |
                              ImGuiTreeNodeFlags_SpanLabelWidth,
                          "%dx %s", comp.quantity, comp.itemName.c_str());
        if (ImGui::IsItemClicked()) {
            ShowInLookup(comp.itemId, comp.itemName);
        }
        ImGui::SetItemTooltip("Need %lld in total, own %d", part.need, engine_.Available(comp.itemId, cfg_));

        // The last source added is the hardest one, so it picks the colour.
        std::string tag;
        ImVec4 color = kGreen;
        auto add = [&](const std::string& source, const ImVec4& c) {
            tag += (tag.empty() ? "(" : ", ") + source;
            color = c;
        };
        if (part.toolCovered) {
            add("Tool, planned earlier", kGrey);
        }
        if (part.fromStock > 0) {
            add("Owned", kGreen);
        }
        if (part.fromLeftover > 0) {
            add("Leftover", kCyan);
        }
        if (part.toBuy > 0) {
            add("Buy", kYellow);
        }
        if (part.missing > 0) {
            const Item* item = catalog_.FindItem(comp.itemId);
            add(item && !item->farmAction.empty() ? item->farmAction : "Find", kOrange);
        }
        if (!tag.empty()) {
            tag += ')';
            SameLineForText(tag.c_str());
            ImGui::TextColored(color, "%s", tag.c_str());
        }
        if (comp.isReturned) {
            SameLineIfFits(PillWidth("tool"));
            ui::Pill("tool", kGrey);
            ImGui::SetItemTooltip("Returned after the combine, so one is enough.");
        }
        ImGui::PopID();
    }
    ImGui::TreePop();
}

} // namespace eq
