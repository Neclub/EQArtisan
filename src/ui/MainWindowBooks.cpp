// Missing recipe books window and the buy-books-first popup.

#include "ui/MainWindowUtil.hpp"

namespace eq {

using namespace mwutil;

void MainWindow::DrawBookVendor(const BookNeed& book, bool fitText) {
    const ImVec2 size = fitText ? ImGui::CalcTextSize(book.vendor.c_str()) : ImVec2(0.0f, 0.0f);
    ImGui::PushID(book.key.c_str());
    if (ImGui::Selectable(book.vendor.c_str(), false, ImGuiSelectableFlags_None, size) && !book.loc.empty()) {
        CopyWaypoint(book.loc, book.vendor);
        bookWaypointCopied_ = "Copied \"/waypoint " + book.loc + "\" for " + book.vendor +
                              ". Paste it into EverQuest chat.";
        bookWaypointCopiedAt_ = ImGui::GetTime();
    }
    ImGui::PopID();
    if (book.loc.empty()) {
        ImGui::SetItemTooltip("No location known for %s", book.vendor.c_str());
    } else {
        ImGui::SetItemTooltip("Click to copy: /waypoint %s\nPaste it into EverQuest chat to get a marker to follow.",
                              book.loc.c_str());
    }
}

void MainWindow::DrawBookWaypointNote() {
    if (ImGui::GetTime() - bookWaypointCopiedAt_ < 5.0) {
        ImGui::TextColored(kGreen, "%s", bookWaypointCopied_.c_str());
    } else {
        ImGui::TextDisabled("Click a vendor name to copy its /waypoint.");
    }
}

void MainWindow::DrawBookList() {
    for (const auto& book : plan_.books) {
        ImGui::BulletText("%s", book.title.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("-");
        ImGui::SameLine();
        DrawBookVendor(book, true);
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::TextDisabled(", %s - teaches %zu recipe%s in this plan", BookZoneName(book.zone).c_str(),
                            book.recipeIds.size(), book.recipeIds.size() == 1 ? "" : "s");
        if (ImGui::BeginItemTooltip()) {
            for (int id : book.recipeIds) {
                const auto it = catalog_.recipes.find(id);
                ImGui::TextUnformatted(it == catalog_.recipes.end() ? std::to_string(id).c_str()
                                                                    : it->second.name.c_str());
            }
            ImGui::EndTooltip();
        }
    }
}

void MainWindow::DrawBookPopup() {
    constexpr const char* kPopup = "Buy these recipe books first";
    if (openBookPopup_) {
        openBookPopup_ = false;
        if (!plan_.books.empty()) {
            ImGui::OpenPopup(kPopup);
        }
    }
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    ImGui::TextUnformatted("These recipes can be learned by scribing a recipe book, so there is no need to craft them.");
    ImGui::TextUnformatted("Buy and scribe these books before crafting anything else:");
    ImGui::Spacing();
    DrawBookList();
    ImGui::Spacing();
    DrawBookWaypointNote();
    ImGui::TextColored(kYellow, "Scribe the books, then run /outputfile recipes in game.");
    ImGui::TextColored(kGrey, "Book recipes stay out of the shopping list either way.");
    ImGui::Spacing();
    if (ImGui::Button("I scribed them - reload recipes")) {
        RefreshCharacterList();
        LoadCharacter();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Continue without books")) {
        for (const auto& book : plan_.books) {
            booksAnswered_.insert(book.key);
        }
        SetStatus("Book recipes left out of the plan. See the Books tab in Materials Needed.");
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void MainWindow::DrawMissingBooks() {
    if (!missingBooksOpen_) {
        return;
    }

    const float font = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(font * 60.0f, font * 34.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(font * 36.0f, font * 16.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (!ImGui::Begin("Missing Recipe Books###missingBooks", &missingBooksOpen_,
                      ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        missingBooksOpen_ = false;
    }

    std::vector<const MissingBook*> shown;
    std::int64_t totalCp = 0;
    int unknownPrices = 0;
    int recipes = 0;
    int prizeRecipes = 0;
    for (const MissingBook& b : missingBooks_) {
        if ((missingBooksPrizeOnly_ && b.prizeRecipes == 0) || (missingBooksHideOwned_ && b.owned > 0)) {
            continue;
        }
        if (!booksFilter_.empty() && !ContainsCaseInsensitive(b.book.title, booksFilter_) &&
            !ContainsCaseInsensitive(b.book.vendor, booksFilter_) &&
            !ContainsCaseInsensitive(BookZoneName(b.book.zone), booksFilter_)) {
            continue;
        }
        shown.push_back(&b);
        recipes += static_cast<int>(b.book.recipeIds.size());
        prizeRecipes += b.prizeRecipes;
        if (b.owned > 0) {
            continue;
        }
        if (b.priceCp > 0) {
            totalCp += b.priceCp;
        } else if (!b.isFree) {
            ++unknownPrices;
        }
    }

    ImGui::Checkbox("Only books that help Artisan's Prize", &missingBooksPrizeOnly_);
    ImGui::SetItemTooltip("Hide books whose unlearned recipes don't count toward the 350 post-cap points.");
    ImGui::SameLine();
    ImGui::Checkbox("Hide books I already own", &missingBooksHideOwned_);
    ImGui::SetItemTooltip("Owned books are in your bags, bank or depot but not scribed yet.");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
    ImGui::SetNextItemAllowOverlap();
    InputString("##booksFilter", ui::WithIcon(Icon::Search, "Filter books or vendors").c_str(), booksFilter_);
    const ImVec2 booksMin = ImGui::GetItemRectMin();
    const ImVec2 booksMax = ImGui::GetItemRectMax();
    DrawSearchClearButton("##clearBooksFilter", booksFilter_, booksMin, booksMax);
    ImGui::SameLine();
    if (ImGui::Button(ui::WithIcon(Icon::Copy, "Copy list").c_str())) {
        std::ostringstream text;
        std::string vendor;
        for (const MissingBook* b : shown) {
            if (b->owned > 0) {
                continue;
            }
            if (b->book.vendor != vendor) {
                vendor = b->book.vendor;
                text << vendor << " (" << BookZoneName(b->book.zone) << ")";
                if (!b->book.loc.empty()) {
                    text << " /waypoint " << b->book.loc;
                }
                text << ":\n";
            }
            text << "  " << b->book.title << " - "
                 << (b->isFree ? std::string("Free")
                               : (b->priceCp > 0 ? FormatCopper(b->priceCp) : std::string("price unknown")))
                 << '\n';
        }
        ImGui::SetClipboardText(text.str().c_str());
        SetStatus("Missing book list copied to the clipboard");
    }
    ImGui::SameLine();
    if (ImGui::Button(ui::WithIcon(Icon::Refresh, "I scribed some - reload").c_str())) {
        RefreshCharacterList();
        LoadCharacter();
    }
    ImGui::SetItemTooltip("Scribe the books in game, run /outputfile recipes, then click this.");

    ImGui::AlignTextToFramePadding();
    ui::PushBold();
    ImGui::Text("%zu book%s", shown.size(), shown.size() == 1 ? "" : "s");
    ui::PopBold();
    ImGui::SameLine();
    ImGui::TextDisabled("teach %d recipe%s you don't know (%d count toward Artisan's Prize).  To buy:", recipes,
                        recipes == 1 ? "" : "s", prizeRecipes);
    ImGui::SameLine();
    ImGui::TextColored(kGold, "%s", FormatCopper(totalCp).c_str());
    if (unknownPrices > 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("+ %d with no known price", unknownPrices);
    }
    if (shown.empty()) {
        ImGui::TextDisabled(missingBooks_.empty() ? "You know every recipe taught by a recipe book."
                                                  : "Nothing left with these filters.");
        ImGui::End();
        return;
    }
    DrawBookWaypointNote();

    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    int markScribedBook = -1; // Index into `shown` of the row whose "Mark scribed" button was clicked.
    if (ImGui::BeginTable("missingBooks", 8, flags)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Book", ImGuiTableColumnFlags_WidthStretch, 2.2f);
        ImGui::TableSetupColumn("Skill", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("New recipes", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Price", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Vendor", ImGuiTableColumnFlags_WidthStretch, 1.3f);
        ImGui::TableSetupColumn("Location", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Scribed already?", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        for (size_t row = 0; row < shown.size(); ++row) {
            const MissingBook* b = shown[row];
            ImGui::PushID(b->book.key.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Selectable(b->book.title.c_str(), false,
                              ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap);
            if (ImGui::BeginItemTooltip()) {
                ImGui::TextUnformatted("Teaches:");
                for (int id : b->book.recipeIds) {
                    const Recipe& r = catalog_.recipes.at(id);
                    ImGui::TextColored(RecipeEngine::Qualifies(r) ? kGreen : kGrey, "  %s  (%s)", r.name.c_str(),
                                       TrivialText(r.trivial).c_str());
                }
                ImGui::TextDisabled("Green recipes count toward Artisan's Prize.");
                ImGui::EndTooltip();
            }
            ImGui::TableNextColumn();
            std::string skills;
            for (int id : b->tradeskillIds) {
                if (const Tradeskill* s = catalog_.FindTradeskill(id)) {
                    skills += (skills.empty() ? "" : ", ") + s->name;
                }
            }
            ImGui::TextUnformatted(skills.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%zu", b->book.recipeIds.size());
            if (b->prizeRecipes != static_cast<int>(b->book.recipeIds.size())) {
                ImGui::SameLine();
                ImGui::TextDisabled("(%d count)", b->prizeRecipes);
            }
            ImGui::TableNextColumn();
            if (b->isFree) {
                ImGui::TextUnformatted("Free");
            } else if (b->priceCp > 0) {
                ImGui::TextUnformatted(FormatCopper(b->priceCp).c_str());
            } else {
                ImGui::TextDisabled("unknown");
            }
            ImGui::TableNextColumn();
            DrawBookVendor(b->book, false);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(BookZoneName(b->book.zone).c_str());
            ImGui::TableNextColumn();
            if (b->owned > 0) {
                ImGui::TextColored(kGreen, "Owned - scribe it");
            } else {
                ImGui::TextColored(kYellow, "Buy");
            }
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Mark scribed")) {
                markScribedBook = static_cast<int>(row);
            }
            ImGui::SetItemTooltip("Already scribed this book in game? Click to count its recipes as learned.\n"
                                  "This lasts until you run /outputfile recipes (or restart the app), so use that\n"
                                  "for the real list.");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (markScribedBook >= 0) {
        const MissingBook& b = *shown[static_cast<size_t>(markScribedBook)];
        int marked = 0;
        for (int id : b.book.recipeIds) {
            if (ApplyLearned(id)) {
                sessionLearned_.insert(id);
                ++marked;
            }
        }
        engine_.SetCharacter(&character_);
        ++dataGeneration_;
        SetStatus("Marked " + b.book.title + " as scribed (" + std::to_string(marked) + " recipe" +
                  (marked == 1 ? "" : "s") + "). Run /outputfile recipes in game to make it permanent.");
    }
    ImGui::End();
}

} // namespace eq
