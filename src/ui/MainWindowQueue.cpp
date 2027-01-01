// The recipe queue for both modes, the Queue tab and saved queue files.

#include "ui/MainWindowUtil.hpp"

namespace eq {

using namespace mwutil;

bool MainWindow::InQueue(int recipeId) const {
    return Crafting() ? cfg_.craftQueue.count(recipeId) > 0 : cfg_.queuedRecipes.count(recipeId) > 0;
}

void MainWindow::QueueAdd(int recipeId) {
    undoQueueAvailable_ = false;
    if (!Crafting()) {
        cfg_.queuedRecipes.insert(recipeId);
        return;
    }
    const auto it = catalog_.recipes.find(recipeId);
    const int amount = pendingMakeRecipe_ == recipeId
                           ? pendingMake_
                           : (it == catalog_.recipes.end() ? 1 : std::max(1, it->second.outputQuantity));
    cfg_.craftQueue.emplace(recipeId, amount);
}

void MainWindow::QueueRemove(int recipeId) {
    undoQueueAvailable_ = false;
    if (Crafting()) {
        cfg_.craftQueue.erase(recipeId);
    } else {
        cfg_.queuedRecipes.erase(recipeId);
    }
}

void MainWindow::QueueClear() {
    undoQueueMode_ = cfg_.appMode;
    undoApQueue_ = cfg_.queuedRecipes;
    undoCraftQueue_ = cfg_.craftQueue;
    undoQueueAvailable_ = true;
    if (Crafting()) {
        cfg_.craftQueue.clear();
    } else {
        cfg_.queuedRecipes.clear();
    }
}

void MainWindow::QueueUndoClear() {
    if (!CanUndoQueueClear()) {
        return;
    }
    if (undoQueueMode_ == AppMode::Crafting) {
        cfg_.craftQueue = undoCraftQueue_;
    } else {
        cfg_.queuedRecipes = undoApQueue_;
    }
    undoQueueAvailable_ = false;
}

bool MainWindow::CanUndoQueueClear() const {
    return undoQueueAvailable_ && undoQueueMode_ == cfg_.appMode;
}

size_t MainWindow::QueueSize() const {
    return Crafting() ? cfg_.craftQueue.size() : cfg_.queuedRecipes.size();
}

std::vector<int> MainWindow::QueuedIds() const {
    if (!Crafting()) {
        return {cfg_.queuedRecipes.begin(), cfg_.queuedRecipes.end()};
    }
    std::vector<int> ids;
    for (const auto& [id, count] : cfg_.craftQueue) {
        ids.push_back(id);
    }
    return ids;
}

RecipeEngine::Quantities MainWindow::QueueQuantities() const {
    return Crafting() ? RecipeEngine::Quantities(cfg_.craftQueue.begin(), cfg_.craftQueue.end())
                      : RecipeEngine::Quantities{};
}

void MainWindow::LoadQueueFile(const fs::path& file, bool replace) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        queueFileMessage_ = "Could not read " + file.string();
        return;
    }
    std::ostringstream text;
    text << in.rdbuf();
    const QueueImport loaded = engine_.ParseQueueCsv(text.str());
    if (replace) {
        QueueClear();
    }
    undoQueueAvailable_ = false;
    for (const auto& [id, runs] : loaded.rows) {
        if (Crafting()) {
            const Recipe* r = catalog_.FindRecipe(id);
            cfg_.craftQueue[id] = runs * std::max(1, r ? r->outputQuantity : 1);
        } else {
            cfg_.queuedRecipes.insert(id);
        }
    }
    const std::string name = file.stem().string();
    queueFileMessage_ = (replace ? "Loaded " : "Added ") + std::to_string(loaded.rows.size()) + " recipe" +
                        (loaded.rows.size() == 1 ? "" : "s") + " from " + name + ".";
    if (!loaded.unmatched.empty()) {
        queueFileMessage_ += " " + std::to_string(loaded.unmatched.size()) + " row" +
                             (loaded.unmatched.size() == 1 ? " was" : "s were") + " not found:";
        for (size_t i = 0; i < loaded.unmatched.size() && i < 10; ++i) {
            queueFileMessage_ += "\n  " + loaded.unmatched[i];
        }
        if (loaded.unmatched.size() > 10) {
            queueFileMessage_ += "\n  ...";
        }
    }
    SetStatus(queueFileMessage_.substr(0, queueFileMessage_.find('\n')));
}

void MainWindow::DrawQueueFileButtons() {
    ImGui::BeginDisabled(QueueSize() == 0);
    if (ImGui::Button("Save as...")) {
        ImGui::OpenPopup("saveQueue");
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Save this queue under a name (queues\\<name>.csv) to load again later or share.");
    ImGui::SameLine();
    if (ImGui::Button("Load...")) {
        queueFileMessage_.clear();
        ImGui::OpenPopup("loadQueue");
    }
    ImGui::SetItemTooltip("Load a saved queue. ShareCraft craft lists (Runs,RecipeID,Recipe) load too.");

    if (ImGui::BeginPopup("saveQueue")) {
        ImGui::TextUnformatted("Queue name");
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
        }
        InputString("##queueName", "e.g. Tailoring PoK only", queueFileName_);
        const bool enter = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Enter);
        std::string clean;
        for (char c : queueFileName_) {
            if (std::string_view("<>:\"/\\|?*").find(c) == std::string_view::npos && static_cast<unsigned char>(c) >= 32) {
                clean += c;
            }
        }
        clean = Trim(clean);
        const fs::path file = QueuesDir() / (clean + ".csv");
        std::error_code ec;
        if (!clean.empty() && fs::exists(file, ec)) {
            ImGui::TextColored(kOrange, "Replaces the saved queue \"%s\".", clean.c_str());
        }
        ImGui::BeginDisabled(clean.empty());
        if (ui::PrimaryButton("Save") || (enter && !clean.empty())) {
            fs::create_directories(QueuesDir(), ec);
            std::vector<int> ids = QueueOrder();
            for (int id : QueuedIds()) {
                if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
                    ids.push_back(id);
                }
            }
            std::ofstream out(file, std::ios::binary);
            out << engine_.QueueCsv(ids, QueueQuantities());
            SetStatus(out ? "Saved queue " + file.string() : "Could not write " + file.string());
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (ImGui::BeginPopup("loadQueue")) {
        std::vector<fs::path> files;
        std::error_code ec;
        for (fs::directory_iterator it(QueuesDir(), ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_regular_file(ec) && ToLower(it->path().extension().string()) == ".csv") {
                files.push_back(it->path());
            }
        }
        std::sort(files.begin(), files.end());
        if (files.empty()) {
            ImGui::TextDisabled("No saved queues yet. Save one, or put a .csv file in:\n%s",
                                QueuesDir().string().c_str());
        }
        fs::path toDelete;
        if (!files.empty() && ImGui::BeginTable("queueFiles", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
            for (const auto& file : files) {
                ImGui::PushID(file.string().c_str());
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(file.stem().string().c_str());
                ImGui::TableNextColumn();
                if (ImGui::SmallButton("Replace queue")) {
                    LoadQueueFile(file, true);
                }
                ImGui::SetItemTooltip("Clear the current queue, then load this one.");
                ImGui::TableNextColumn();
                if (ImGui::SmallButton("Add to queue")) {
                    LoadQueueFile(file, false);
                }
                ImGui::SetItemTooltip("Add this queue's recipes to the current queue.");
                ImGui::TableNextColumn();
                if (ImGui::SmallButton("Delete")) {
                    toDelete = file;
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        if (!toDelete.empty()) {
            fs::remove(toDelete, ec);
            queueFileMessage_ = "Deleted " + toDelete.stem().string() + ".";
        }
        if (!queueFileMessage_.empty()) {
            ImGui::Separator();
            ImGui::TextUnformatted(queueFileMessage_.c_str());
        }
        if (ImGui::Button("Close")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void MainWindow::DrawQueueTab() {
    ImGui::BeginDisabled(QueueSize() == 0);
    if (ui::PrimaryButton("Crafting guide")) {
        OpenQueueGuide();
    }
    ImGui::SetItemTooltip("Step through every queued recipe, sub-combines included.");
    ImGui::SameLine();
    if (ui::DangerButton(ui::WithIcon(Icon::Delete, "Clear queue").c_str())) {
        QueueClear();
        SetStatus("Queue cleared");
    }
    ImGui::EndDisabled();
    if (CanUndoQueueClear()) {
        ImGui::SameLine();
        if (ImGui::Button("Undo clear")) {
            QueueUndoClear();
            SetStatus("Queue restored");
        }
    }
    ImGui::SameLine();
    DrawQueueFileButtons();
    ImGui::SameLine();
    ImGui::Checkbox("Group by container", &cfg_.groupByContainer);
    ImGui::SetItemTooltip("Order the queue and crafting guide by station (Forge, Kiln, Loom...) so you finish\n"
                          "everything at one station before walking to the next. Off: by skill, then trivial.");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", Crafting() ? "Set how many of each item to make; the shopping list and guide follow."
                                         : "Learned recipes drop out of the plan automatically after a reload.");
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("queue", Crafting() ? 7 : 6, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Recipe", ImGuiTableColumnFlags_WidthStretch);
    if (Crafting()) {
        ImGui::TableSetupColumn("Make");
    }
    ImGui::TableSetupColumn("Skill");
    ImGui::TableSetupColumn("Container");
    ImGui::TableSetupColumn("Trivial");
    ImGui::TableSetupColumn("Status");
    ImGui::TableSetupColumn("##remove");
    ImGui::TableHeadersRow();
    // Guide order first; recipes already learned (left out of the guide) after them.
    std::vector<int> rows = QueueOrder();
    for (int id : QueuedIds()) {
        if (std::find(rows.begin(), rows.end(), id) == rows.end()) {
            rows.push_back(id);
        }
    }
    std::string queueEvalKey = rowsKey_;
    queueEvalKey += '|';
    for (int id : rows) {
        queueEvalKey += std::to_string(id);
        queueEvalKey += ',';
    }
    if (queueEvalKey != queueEvalKey_) {
        queueStatus_.clear();
        for (int id : rows) {
            const auto it = catalog_.recipes.find(id);
            if (it == catalog_.recipes.end()) {
                continue;
            }
            if (!Crafting() && engine_.IsKnown(id)) {
                continue;
            }
            queueStatus_[id] = engine_.Evaluate(it->second, cfg_).status;
        }
        queueEvalKey_ = queueEvalKey;
    }
    int removeId = 0;
    for (int id : rows) {
        const auto it = catalog_.recipes.find(id);
        if (it == catalog_.recipes.end()) {
            continue;
        }
        const Recipe& r = it->second;
        ImGui::PushID(id);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (ImGui::Selectable(r.name.c_str(), selectedRecipe_ == id)) {
            OpenGuide(id);
        }
        if (Crafting()) {
            ImGui::TableNextColumn();
            DrawQuantityInput(r);
        }
        ImGui::TableNextColumn();
        const Tradeskill* skill = catalog_.FindTradeskill(r.tradeskillId);
        ImGui::TextUnformatted(skill ? skill->name.c_str() : "");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(r.container.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(TrivialText(r.trivial).c_str());
        ImGui::TableNextColumn();
        if (!Crafting() && engine_.IsKnown(id)) {
            ui::Pill("Learned", kGreen);
        } else {
            const auto statusIt = queueStatus_.find(id);
            const Craftability status = statusIt != queueStatus_.end() ? statusIt->second : engine_.Evaluate(r, cfg_).status;
            ui::Pill(CraftabilityLabel(status), StatusColor(status));
        }
        ImGui::TableNextColumn();
        if (ImGui::SmallButton("Remove")) {
            removeId = id;
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
    if (removeId != 0) {
        QueueRemove(removeId);
    }
}

} // namespace eq
