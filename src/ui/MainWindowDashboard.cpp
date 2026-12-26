// Dashboard panel: Artisan's Prize summary, tradeskill table and skill checks.

#include "ui/MainWindowUtil.hpp"

namespace eq {

using namespace mwutil;

void MainWindow::DrawDashboard() {
    if (!Crafting()) {
        DrawPrizeSummary();
    }
    DrawSkillTable();
    ImGui::Spacing();
    ImGui::TextDisabled("%s", catalog_.recipes.empty() ? "Recipe catalog not loaded" : "Bundled recipe catalog");
}

void MainWindow::DrawPrizeSummary() {
    const int points = engine_.ArtisanPrizePoints(cfg_);
    const int shown = std::min(points, kArtisanPrizeCap);
    const float fraction = static_cast<float>(shown) / static_cast<float>(kArtisanPrizeCap);
    ImGui::TextDisabled("ARTISAN'S PRIZE");
    const float lineY = ImGui::GetCursorPosY();
    ui::PushBold(2.2f);
    ImGui::TextColored(kGold, "%d", shown);
    const float bigHeight = ImGui::GetTextLineHeight();
    ui::PopBold();
    ImGui::SameLine();
    ImGui::SetCursorPosY(lineY + bigHeight * 0.92f - ImGui::GetTextLineHeight());
    ImGui::TextDisabled("/ %d points", kArtisanPrizeCap);
    ui::ColoredProgress(fraction, points >= kArtisanPrizeCap ? kGreen : kGold, "", ImGui::GetFontSize() * 0.6f);
    if (points >= kArtisanPrizeCap) {
        ImGui::TextColored(kGreen, "Prize maxed. Extra points (%d) are not needed.", points - kArtisanPrizeCap);
    } else {
        ImGui::Text("%d post-cap points to go", kArtisanPrizeCap - points);
    }
    ImGui::TextDisabled("Augment strength: about %.0f%% of maximum", fraction * 100.0f);
    HelpMarker("The Artisan's Prize augment grows with your total post-cap tradeskill points and reaches full "
               "strength at 420. This preview assumes stats scale evenly with points.");
    ImGui::Spacing();
}

void MainWindow::DrawSkillTable() {
    ImGui::SeparatorText("Tradeskills");
    bool openSkillCheck = false;
    if (ImGui::BeginTable("skills", Crafting() ? 3 : 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthStretch, 1.1f);
        ImGui::TableSetupColumn("Level", ImGuiTableColumnFlags_WidthStretch, 1.1f);
        ImGui::TableSetupColumn("Known", ImGuiTableColumnFlags_WidthStretch, 0.5f);
        if (!Crafting()) {
            ImGui::TableSetupColumn("Next", ImGuiTableColumnFlags_WidthStretch, 0.4f);
            ImGui::TableSetupColumn("Game", ImGuiTableColumnFlags_WidthStretch, 0.55f);
        }
        ImGui::TableHeadersRow();
        if (!Crafting()) {
            ImGui::SetItemTooltip("Your real skill in game. Click a row's cell to type it in; skill-ups past the\n"
                                  "cap (300, Fishing 200) in the EverQuest log are saved automatically.\n"
                                  "Green: the app's estimate agrees. Orange: it is off by the number shown.");
        }
        for (const auto& skill : catalog_.tradeskills) {
            if (!IsSkillShown(skill)) {
                continue;
            }
            const SkillProgress p = engine_.Progress(skill.id);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(skill.id);
            if (ImGui::Selectable(skill.name.c_str(), cfg_.selectedTradeskill == skill.id,
                                  ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) {
                cfg_.selectedTradeskill = skill.id;
            }
            if (ImGui::BeginItemTooltip()) {
                if (const ProgressionCurve* curve = FindProgressionCurve(skill.name)) {
                    if (curve->IsFrontLoaded()) {
                        ImGui::Text("%s: %d known recipes (front loaded, ~%.1f per point after %d)",
                                    skill.name.c_str(), p.knownCount, curve->lateRecipesPerPoint,
                                    skill.baseCap + curve->frontPoints);
                    } else {
                        ImGui::Text("%s: %d known recipes (~%.1f per point)", skill.name.c_str(), p.knownCount,
                                    static_cast<double>(curve->recipesForMax) / kMaxPostCapPoints);
                    }
                    ImGui::TextDisabled("Estimated: the game does not publish this skill's recipe curve.");
                } else {
                    ImGui::Text("%s: %d known recipes (%d per point)", skill.name.c_str(), p.knownCount,
                                skill.recipesPerPoint);
                }
                ImGui::Text("%d more recipes to reach %d", p.recipesToMaxCap, skill.maxCap);
                ImGui::Text("Catalog: %d qualifying, %d not learned", p.catalogQualifying, p.catalogUnknown);
                ImGui::EndTooltip();
            }
            ImGui::PopID();
            ImGui::TableNextColumn();
            char level[32];
            std::snprintf(level, sizeof(level), "%d / %d", p.effectiveSkill, skill.maxCap);
            const float levelFraction =
                skill.maxCap > 0 ? static_cast<float>(p.effectiveSkill) / static_cast<float>(skill.maxCap) : 0.0f;
            ui::ColoredProgress(levelFraction, p.isMaxed ? kGreen : kAccent, level, ImGui::GetTextLineHeight());
            ImGui::TableNextColumn();
            ImGui::Text("%d", p.knownCount);
            if (Crafting()) {
                continue;
            }
            ImGui::TableNextColumn();
            if (p.isMaxed) {
                ImGui::TextColored(kGreen, "max");
            } else {
                ImGui::Text("%d", p.recipesToNextPoint);
            }

            ImGui::TableNextColumn();
            const SkillReading* last = nullptr;
            for (auto it = cfg_.skillReadings.rbegin(); it != cfg_.skillReadings.rend(); ++it) {
                if (it->character == cfg_.character && it->skill == skill.name) {
                    last = &*it;
                    break;
                }
            }
            std::string label = "set";
            ImVec4 color = kGrey;
            int predicted = 0;
            if (last && last->pending) {
                label = std::to_string(last->actual) + "?";
            } else if (last) {
                predicted = ComputeProgress(skill, last->known).effectiveSkill;
                const int diff = last->actual - predicted;
                label = std::to_string(last->actual);
                if (diff != 0) {
                    label += (diff > 0 ? " +" : " ") + std::to_string(diff);
                }
                color = diff == 0 ? kGreen : kOrange;
            }
            ImGui::PushID(skill.id);
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            if (ImGui::Selectable((label + "##game").c_str())) {
                skillCheckId_ = skill.id;
                skillCheckValue_ = last ? last->actual : p.effectiveSkill;
                openSkillCheck = true;
            }
            ImGui::PopStyleColor();
            ImGui::PopID();
            if (last && last->pending) {
                ImGui::SetItemTooltip("%s reached %d in game (from the log, %s).\nWaiting for /outputfile recipes so "
                                      "the known count is exact\n(recipe books teach recipes without a log line).\n"
                                      "Click to type a value instead.",
                                      skill.name.c_str(), last->actual, DateText(last->when).c_str());
            } else if (last) {
                ImGui::SetItemTooltip("In game %d with %d known recipes (%s, %s).\nThe app's curve gives %d at that "
                                      "count.%s\nClick to enter a new value.",
                                      last->actual, last->known, last->fromLog ? "from the log" : "typed in",
                                      DateText(last->when).c_str(), predicted,
                                      last->actual == predicted ? "" : " The estimate is off for this skill.");
            } else {
                ImGui::SetItemTooltip("Click to type your real %s skill and check the app's estimate.",
                                      skill.name.c_str());
            }
        }
        ImGui::EndTable();
    }
    if (Crafting()) {
        return;
    }
    if (openSkillCheck) {
        ImGui::OpenPopup("skillcheck");
    }
    DrawSkillCheckPopup();
    if (!cfg_.skillReadings.empty() && ImGui::SmallButton("Skill checks...")) {
        skillReadingsOpen_ = true;
    }
}

void MainWindow::DrawSkillCheckPopup() {
    if (!ImGui::BeginPopup("skillcheck")) {
        return;
    }
    const Tradeskill* skill = catalog_.FindTradeskill(skillCheckId_);
    if (!skill) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const SkillProgress p = engine_.Progress(skill->id);
    ui::Heading((skill->name + " in game").c_str());
    ImGui::TextDisabled("Type the value from the Skills window in EverQuest.\n"
                        "Reload fresh recipe dumps first so the known count is right.");
    ImGui::Text("Known recipes now: %d    The app estimates: %d", p.knownCount, p.effectiveSkill);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }
    const bool enter = ImGui::InputInt("##actual", &skillCheckValue_, 1, 5, ImGuiInputTextFlags_EnterReturnsTrue);
    skillCheckValue_ = std::clamp(skillCheckValue_, 0, skill->maxCap);
    const bool valid = skillCheckValue_ >= skill->baseCap;
    if (!valid) {
        ImGui::TextColored(kOrange, "Only %d to %d checks the recipe curve.", skill->baseCap, skill->maxCap);
    }
    ImGui::BeginDisabled(!valid);
    if (ui::PrimaryButton("Save") || (enter && valid)) {
        SaveSkillReading(*skill, skillCheckValue_, false);
        const int diff = skillCheckValue_ - p.effectiveSkill;
        SetStatus(diff == 0 ? skill->name + " matches the app's estimate (" + std::to_string(p.effectiveSkill) + ")"
                            : skill->name + " is " + std::to_string(skillCheckValue_) + " in game; the app estimates " +
                                  std::to_string(p.effectiveSkill) + ". Saved under Skill checks.");
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void MainWindow::DrawSkillReadingsWindow() {
    if (!skillReadingsOpen_) {
        return;
    }
    const float font = ImGui::GetFontSize();
    ImGui::SetNextWindowSize(ImVec2(font * 46.0f, font * 22.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Skill checks", &skillReadingsOpen_)) {
        ImGui::End();
        return;
    }
    struct Row {
        size_t index;
        const Tradeskill* skill;
        int predicted;
        KnownRange range;
    };
    std::vector<Row> rows;
    int matches = 0;
    int waiting = 0;
    for (size_t i = cfg_.skillReadings.size(); i-- > 0;) {
        const SkillReading& r = cfg_.skillReadings[i];
        const Tradeskill* skill = catalog_.FindTradeskillByName(r.skill);
        if (!skill) {
            continue;
        }
        const int predicted = ComputeProgress(*skill, r.known).effectiveSkill;
        waiting += r.pending ? 1 : 0;
        matches += !r.pending && predicted == r.actual ? 1 : 0;
        rows.push_back({i, skill, predicted, KnownRangeForSkill(*skill, r.actual)});
    }
    const int checked = static_cast<int>(rows.size()) - waiting;
    ImGui::TextWrapped("Real in-game skill next to the learned recipe count at that moment. When the app's "
                       "estimate is off, \"Curve expects\" shows the recipe counts the app links to that skill; "
                       "copy the list to tune kProgressionCurves (ROADMAP #25). Skill-ups from the log wait for "
                       "the next /outputfile recipes, because recipe books teach recipes without a log line.");
    ImGui::Text("%d checked, ", checked);
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::TextColored(matches == checked ? kGreen : kOrange, "%d match the estimate", matches);
    if (waiting > 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("(%d waiting for a recipe dump)", waiting);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(ui::WithIcon(Icon::Copy, "Copy").c_str())) {
        std::ostringstream text;
        text << "Character\tSkill\tIn game\tKnown\tApp says\tDiff\tCurve expects\tFrom\tDate\n";
        for (const Row& row : rows) {
            const SkillReading& r = cfg_.skillReadings[row.index];
            text << r.character << '\t' << r.skill << '\t' << r.actual << '\t' << r.known << '\t' << row.predicted
                 << '\t' << (r.actual - row.predicted) << '\t' << row.range.min << '-'
                 << (row.range.max < 0 ? std::string("up") : std::to_string(row.range.max)) << '\t'
                 << (r.pending ? "log (waiting)" : r.fromLog ? "log" : "typed") << '\t' << DateText(r.when) << '\n';
        }
        ImGui::SetClipboardText(text.str().c_str());
        SetStatus("Copied " + std::to_string(rows.size()) + " skill checks");
    }

    int removeIndex = -1;
    if (ImGui::BeginTable("readings", 9, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Borders |
                                             ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Character");
        ImGui::TableSetupColumn("Skill");
        ImGui::TableSetupColumn("In game");
        ImGui::TableSetupColumn("Known");
        ImGui::TableSetupColumn("App says");
        ImGui::TableSetupColumn("Curve expects");
        ImGui::TableSetupColumn("From");
        ImGui::TableSetupColumn("Date", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("##remove");
        ImGui::TableHeadersRow();
        for (const Row& row : rows) {
            const SkillReading& r = cfg_.skillReadings[row.index];
            const bool ok = r.actual == row.predicted;
            ImGui::PushID(static_cast<int>(row.index));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.character.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.skill.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%d", r.actual);
            ImGui::TableNextColumn();
            ImGui::Text("%d", r.known);
            ImGui::TableNextColumn();
            if (r.pending) {
                ImGui::TextDisabled("waiting");
                ImGui::SetItemTooltip("Run /outputfile recipes in game; the count is checked when the dump loads.");
            } else if (ok) {
                ImGui::TextColored(kGreen, "%d", row.predicted);
            } else {
                ImGui::TextColored(kOrange, "%d (%+d)", row.predicted, r.actual - row.predicted);
            }
            ImGui::TableNextColumn();
            if (row.range.max < 0) {
                ImGui::Text("%d+", row.range.min);
            } else {
                ImGui::Text("%d-%d", row.range.min, row.range.max);
            }
            ImGui::SetItemTooltip("Known recipe counts the app's curve links to %s %d.", r.skill.c_str(), r.actual);
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", r.pending ? "log (waiting)" : r.fromLog ? "log" : "typed");
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", DateText(r.when).c_str());
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("x")) {
                removeIndex = static_cast<int>(row.index);
            }
            ImGui::SetItemTooltip("Remove this reading");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (removeIndex >= 0) {
        cfg_.skillReadings.erase(cfg_.skillReadings.begin() + removeIndex);
    }
    ImGui::End();
}

} // namespace eq
