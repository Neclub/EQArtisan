// Materials Needed panel: shopping tab and window, pull tabs and the Missing tab.

#include "ui/MainWindowUtil.hpp"

namespace eq {

using namespace mwutil;

void MainWindow::DrawResults() {
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Plan for");
    ImGui::SameLine();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, ImGui::GetStyle().ItemSpacing.y));
    if (ui::ToggleButton("Queue", planSource_ == PlanSource::Queue)) {
        planSource_ = PlanSource::Queue;
    }
    ImGui::SameLine();
    if (ui::ToggleButton(Crafting() ? "Visible list" : "Visible unknown list", planSource_ == PlanSource::VisibleList)) {
        planSource_ = PlanSource::VisibleList;
    }
    ImGui::PopStyleVar();
    ImGui::SetItemTooltip("Queue: the recipes you ticked. Visible list: one combine each of the first N recipes in "
                          "the recipe list (N is the number next to 'Queue visible').");

    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 1.5f);
    ImGui::TextDisabled("Recipes");
    ImGui::SameLine();
    ui::PushBold();
    ImGui::Text("%zu", plan_.recipeIds.size());
    ui::PopBold();
    ImGui::SameLine(0.0f, ImGui::GetFontSize());
    ImGui::TextDisabled("Total to buy");
    ImGui::SameLine();
    ui::PushBold();
    ImGui::TextColored(kGold, "%s", FormatCopper(plan_.totalCostCp).c_str());
    ui::PopBold();
    HelpMarker("Prices are base vendor prices. Charisma and faction change what you actually pay.");
    if (!plan_.recipesWithoutData.empty()) {
        ImGui::SameLine();
        ui::Pill((std::to_string(plan_.recipesWithoutData.size()) + " without component data").c_str(), kGrey);
    }

    // A tab that needs the user's attention is tinted (selected or not) until it is empty.
    auto pushAlertTab = [](const ImVec4& c) {
        ImGui::PushStyleColor(ImGuiCol_Tab, ImVec4(c.x, c.y, c.z, 0.38f));
        ImGui::PushStyleColor(ImGuiCol_TabDimmed, ImVec4(c.x, c.y, c.z, 0.30f));
        ImGui::PushStyleColor(ImGuiCol_TabHovered, ImVec4(c.x, c.y, c.z, 0.70f));
        ImGui::PushStyleColor(ImGuiCol_TabSelected, ImVec4(c.x, c.y, c.z, 0.62f));
        ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected, ImVec4(c.x, c.y, c.z, 0.50f));
        ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, c);
        ImGui::PushStyleColor(ImGuiCol_TabDimmedSelectedOverline, c);
    };
    constexpr int kAlertTabColors = 7;

    if (ImGui::BeginTabBar("resultTabs")) {
        char label[64];
        std::snprintf(label, sizeof(label), "Shopping (%zu)###shopping", plan_.shopping.size());
        const bool mustShop = !plan_.shopping.empty();
        if (mustShop) {
            pushAlertTab(kGold);
        }
        const bool shoppingTab = ImGui::BeginTabItem(label);
        if (mustShop) {
            ImGui::PopStyleColor(kAlertTabColors);
            ImGui::SetItemTooltip("%zu item%s to buy from vendors (%s).", plan_.shopping.size(),
                                  plan_.shopping.size() == 1 ? "" : "s", FormatCopper(plan_.totalCostCp).c_str());
        }
        if (shoppingTab) {
            DrawShoppingTab();
            ImGui::EndTabItem();
        }
        std::snprintf(label, sizeof(label), "Bank (%zu)###bank", plan_.bank.size());
        if (ImGui::BeginTabItem(label)) {
            DrawPullTab(plan_.bank, "bank");
            ImGui::EndTabItem();
        }
        std::snprintf(label, sizeof(label), "Depot (%zu)###depot", plan_.depot.size());
        if (ImGui::BeginTabItem(label)) {
            DrawPullTab(plan_.depot, "depot");
            ImGui::EndTabItem();
        }
        if (!plan_.alts.empty()) {
            std::snprintf(label, sizeof(label), "Alts (%zu)###alts", plan_.alts.size());
            if (ImGui::BeginTabItem(label)) {
                DrawPullTab(plan_.alts, "alts");
                ImGui::EndTabItem();
            }
        }
        if (!plan_.storage.empty()) {
            std::snprintf(label, sizeof(label), "Housing & guild (%zu)###storage", plan_.storage.size());
            if (ImGui::BeginTabItem(label)) {
                DrawPullTab(plan_.storage, "storage");
                ImGui::EndTabItem();
            }
        }
        std::snprintf(label, sizeof(label), "Missing (%zu)###missing", plan_.missing.size());
        const bool hasMissing = !plan_.missing.empty();
        if (hasMissing) {
            pushAlertTab(kRed);
        }
        const bool missingTab = ImGui::BeginTabItem(label);
        if (hasMissing) {
            ImGui::PopStyleColor(kAlertTabColors);
            ImGui::SetItemTooltip("%zu item%s no vendor sells: farm, forage or get them from another player.",
                                  plan_.missing.size(), plan_.missing.size() == 1 ? "" : "s");
        }
        if (missingTab) {
            DrawMissingTab();
            ImGui::EndTabItem();
        }
        std::snprintf(label, sizeof(label), "Books (%zu)###books", plan_.books.size());
        if (ImGui::BeginTabItem(label)) {
            if (plan_.books.empty()) {
                ImGui::TextDisabled("No recipe books needed for this plan.");
            } else {
                if (ImGui::Button("Ask again")) {
                    booksAnswered_.clear();
                    openBookPopup_ = true;
                }
                HelpMarker("Shows the 'Buy these recipe books first' popup again.");
                ImGui::TextColored(kYellow, "Buy and scribe these, then run /outputfile recipes in game:");
                DrawBookList();
            }
            ImGui::EndTabItem();
        }
        std::snprintf(label, sizeof(label), "Queue (%zu)###queue", QueueSize());
        if (ImGui::BeginTabItem(label)) {
            DrawQueueTab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void MainWindow::DrawShoppingTab() {
    if (ui::PrimaryButton(ui::WithIcon(Icon::Library, "Open shopping list").c_str())) {
        if (!shoppingOpen_) {
            shoppingSetOpen_ = 2; // Fresh open: only the first merchant starts unfolded.
        }
        shoppingOpen_ = true;
        shoppingFocus_ = true;
    }
    ImGui::SetItemTooltip("Opens the list in its own window to keep beside EverQuest: merchants you can\n"
                          "collapse, click a merchant to copy its /waypoint, tick items as you buy them.");
    ImGui::SameLine();
    if (ImGui::Button(ui::WithIcon(Icon::Save, "Save CSV").c_str())) {
        SaveExport("shopping", RecipeEngine::ShoppingCsv(plan_));
    }
    ImGui::SameLine();
    ImGui::Checkbox("Group by zone and vendor", &groupShopping_);

    // One entry per vendor, in shopping-list order.
    std::vector<const ShoppingLine*> stops;
    for (const auto& s : plan_.shopping) {
        if (std::none_of(stops.begin(), stops.end(), [&](const ShoppingLine* x) { return x->vendorId == s.vendorId; })) {
            stops.push_back(&s);
        }
    }
    const ShoppingLine* selected = nullptr;
    for (const ShoppingLine* stop : stops) {
        if (stop->vendorId == waypointVendorId_) {
            selected = stop;
        }
    }
    if (!selected) {
        const auto firstWithLoc =
            std::find_if(stops.begin(), stops.end(), [](const ShoppingLine* x) { return !x->loc.empty(); });
        selected = firstWithLoc != stops.end() ? *firstWithLoc : nullptr;
        waypointVendorId_ = selected ? selected->vendorId : 0;
    }

    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 1.5f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Waypoint to");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
    const std::string preview = selected ? selected->vendorName + "  (" + selected->zoneShort + ")" : "No vendors";
    if (ImGui::BeginCombo("##waypointVendor", preview.c_str())) {
        for (const ShoppingLine* stop : stops) {
            ImGui::PushID(stop->vendorId);
            const std::string label = stop->vendorName + "  (" + stop->zoneShort + ")";
            ImGui::BeginDisabled(stop->loc.empty());
            if (ImGui::Selectable(label.c_str(), stop->vendorId == waypointVendorId_)) {
                waypointVendorId_ = stop->vendorId;
            }
            ImGui::EndDisabled();
            if (stop->loc.empty()) {
                ImGui::SameLine();
                ImGui::TextDisabled("no loc");
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!selected || selected->loc.empty());
    if (ImGui::Button(ui::WithIcon(Icon::Copy, "Copy /waypoint").c_str()) && selected) {
        CopyWaypoint(selected->loc, selected->vendorName);
    }
    ImGui::EndDisabled();
    if (selected && !selected->loc.empty()) {
        ImGui::SetItemTooltip("Copies: /waypoint %s\nPaste it into EverQuest chat to get a marker to follow.",
                              selected->loc.c_str());
    }

    if (!plan_.subCombines.empty()) {
        ImGui::TextColored(kCyan, "Sub-combines to make first:");
        for (const auto& s : plan_.subCombines) {
            ImGui::SameLine();
            ImGui::Text("%dx %s (%s);", s.combines, s.recipeName.c_str(), s.tradeskill.c_str());
        }
    }

    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("shopping", 7, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Price");
    ImGui::TableSetupColumn("Count");
    ImGui::TableSetupColumn("Total");
    ImGui::TableSetupColumn("Vendor");
    ImGui::TableSetupColumn("Zone");
    ImGui::TableSetupColumn("Loc");
    ImGui::TableHeadersRow();

    const ImU32 zoneBg = ImGui::GetColorU32(ImVec4(kAccent.x, kAccent.y, kAccent.z, 0.24f));
    const ImU32 vendorBg = ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 0.06f));
    std::string zone;
    std::string vendor;
    for (size_t i = 0; i < plan_.shopping.size(); ++i) {
        const ShoppingLine& s = plan_.shopping[i];
        if (groupShopping_ && s.zoneFull != zone) {
            zone = s.zoneFull;
            vendor.clear();
            std::int64_t subtotal = 0;
            for (const auto& other : plan_.shopping) {
                subtotal += other.zoneFull == zone ? other.totalCp : 0;
            }
            ImGui::TableNextRow();
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, zoneBg);
            ImGui::TableNextColumn();
            ui::PushBold();
            ImGui::Text("%s", zone.c_str());
            ui::PopBold();
            ZoneRouteTooltip(s.zoneShort, s.zoneFull);
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(FormatCopper(subtotal).c_str());
        }
        if (groupShopping_ && s.vendorName != vendor) {
            vendor = s.vendorName;
            std::int64_t subtotal = 0;
            for (const auto& other : plan_.shopping) {
                subtotal += (other.zoneFull == zone && other.vendorName == vendor) ? other.totalCp : 0;
            }
            ImGui::TableNextRow();
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, vendorBg);
            ImGui::TableNextColumn();
            ImGui::PushID(s.vendorId);
            const std::string vendorLabel = "  " + vendor;
            if (ImGui::Selectable(vendorLabel.c_str(), waypointVendorId_ == s.vendorId, ImGuiSelectableFlags_AllowOverlap) &&
                !s.loc.empty()) {
                waypointVendorId_ = s.vendorId;
            }
            if (!s.faction.empty()) {
                ImGui::SameLine();
                ImGui::TextColored(kRed, "needs %s", s.faction.c_str());
            }
            if (ImGui::BeginItemTooltip()) {
                if (!s.vendorNotes.empty()) {
                    ImGui::TextUnformatted(s.vendorNotes.c_str());
                }
                ImGui::TextDisabled("%s", s.loc.empty() ? "No location known" : "Click to pick this vendor for the waypoint");
                ImGui::EndTooltip();
            }
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(FormatCopper(subtotal).c_str());
            ImGui::TableSetColumnIndex(6);
            if (s.loc.empty()) {
                ImGui::TextDisabled("no loc");
            } else {
                ImGui::TextUnformatted(s.loc.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("/waypoint")) {
                    waypointVendorId_ = s.vendorId;
                    CopyWaypoint(s.loc, s.vendorName);
                }
                ImGui::SetItemTooltip("Copy /waypoint %s", s.loc.c_str());
            }
            ImGui::PopID();
        }
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (groupShopping_) {
            ImGui::Indent();
        }
        ImGui::TextUnformatted(s.itemName.c_str());
        if (s.isLimited) {
            ImGui::SameLine();
            ui::Pill("limited", kOrange);
            ImGui::SetItemTooltip("Vendor starts with a limited stock per server/zone reset; if none are "
                                  "available, another player has already bought them.");
        }
        if (!s.faction.empty()) {
            ImGui::SameLine();
            ui::Pill("faction", kRed);
            ImGui::SetItemTooltip("%s only sells to you at %s faction.\nRaise that faction first, or this vendor "
                                  "will refuse to trade.",
                                  s.vendorName.c_str(), s.faction.c_str());
        }
        if (groupShopping_) {
            ImGui::Unindent();
        }
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.isFree ? "Free" : (s.priceEachCp > 0 ? FormatCopper(s.priceEachCp).c_str() : "unknown"));
        ImGui::TableNextColumn();
        ImGui::Text("%d", s.count);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.isFree ? "Free" : FormatCopper(s.totalCp).c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.vendorName.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.zoneShort.c_str());
        ZoneRouteTooltip(s.zoneShort, s.zoneFull);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(s.loc.c_str());
    }
    ImGui::EndTable();
}

void MainWindow::DrawShoppingWindow() {
    if (!shoppingOpen_) {
        return;
    }
    const float font = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(font * 34.0f, font * 40.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(font * 24.0f, font * 14.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (shoppingFocus_) {
        ImGui::SetNextWindowFocus();
        shoppingFocus_ = false;
    }
    // Its own OS window with a native title bar, like the Crafting Guide.
    ImGuiWindowClass windowClass;
    windowClass.ViewportFlagsOverrideSet = ImGuiViewportFlags_NoAutoMerge;
    windowClass.ViewportFlagsOverrideClear = ImGuiViewportFlags_NoDecoration | ImGuiViewportFlags_NoTaskBarIcon;
    if (cfg_.shoppingOnTop) {
        windowClass.ViewportFlagsOverrideSet |= ImGuiViewportFlags_TopMost;
    } else {
        windowClass.ViewportFlagsOverrideClear |= ImGuiViewportFlags_TopMost;
    }
    ImGui::SetNextWindowClass(&windowClass);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool visible = ImGui::Begin("Shopping List###shoppingList", &shoppingOpen_,
                                      ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);
    ImGui::PopStyleVar(2);
    if (!visible) {
        ImGui::End();
        return;
    }
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        shoppingOpen_ = false;
    }
    ApplyWindowOnTop(ImGui::GetCurrentWindow(), cfg_.shoppingOnTop);

    // Zone -> merchant -> lines, in shopping-list order.
    struct Merchant {
        const ShoppingLine* first = nullptr;
        std::vector<const ShoppingLine*> lines;
        std::int64_t totalCp = 0;
        int bought = 0;
    };
    struct Zone {
        const ShoppingLine* first = nullptr;
        std::vector<Merchant> merchants;
        std::int64_t totalCp = 0;
    };
    std::vector<Zone> zones;
    std::int64_t totalCp = 0;
    std::int64_t leftCp = 0;
    int boughtLines = 0;
    for (const ShoppingLine& s : plan_.shopping) {
        auto zone = std::find_if(zones.begin(), zones.end(), [&](const Zone& z) { return z.first->zoneFull == s.zoneFull; });
        if (zone == zones.end()) {
            zones.push_back({&s, {}, 0});
            zone = zones.end() - 1;
        }
        auto merchant = std::find_if(zone->merchants.begin(), zone->merchants.end(),
                                     [&](const Merchant& m) { return m.first->vendorId == s.vendorId; });
        if (merchant == zone->merchants.end()) {
            zone->merchants.push_back({&s, {}, 0, 0});
            merchant = zone->merchants.end() - 1;
        }
        const bool bought = shoppingBought_.count({s.vendorId, s.itemId}) > 0;
        merchant->lines.push_back(&s);
        merchant->totalCp += s.totalCp;
        merchant->bought += bought ? 1 : 0;
        zone->totalCp += s.totalCp;
        totalCp += s.totalCp;
        leftCp += bought ? 0 : s.totalCp;
        boughtLines += bought ? 1 : 0;
    }
    size_t merchantCount = 0;
    for (const Zone& z : zones) {
        merchantCount += z.merchants.size();
    }

    // Toolbar, like the Crafting Guide's pager row.
    if (ImGui::Button("Expand all")) {
        shoppingSetOpen_ = 1;
    }
    ImGui::SameLine();
    if (ImGui::Button("Collapse all")) {
        shoppingSetOpen_ = 0;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(shoppingBought_.empty());
    if (ImGui::Button("Clear ticks")) {
        shoppingBought_.clear();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::Checkbox("Keep on top", &cfg_.shoppingOnTop);
    ImGui::SetItemTooltip("Keep this window above every other window, so it can stay over the game.\n"
                          "Works with EverQuest in windowed mode.");
    const char* copyLabel = "Copy as text";
    SameLineRightAligned(ImGui::CalcTextSize(copyLabel).x + ImGui::GetStyle().FramePadding.x * 2.0f);
    if (ImGui::Button(copyLabel)) {
        ImGui::SetClipboardText(engine_.ShoppingText(plan_).c_str());
        SetStatus("Shopping list copied to the clipboard");
    }
    ImGui::Separator();
    ImGui::Spacing();

    // Header, like the Crafting Guide's recipe header.
    const float gap = ImGui::GetFontSize() * 1.5f;
    ui::Heading("Shopping list", 1.3f);
    ImGui::TextDisabled("%zu item%s  |  %zu merchant%s  |  %zu zone%s", plan_.shopping.size(),
                        plan_.shopping.size() == 1 ? "" : "s", merchantCount, merchantCount == 1 ? "" : "s",
                        zones.size(), zones.size() == 1 ? "" : "s");
    ImGui::TextDisabled("Total");
    ImGui::SameLine();
    ImGui::TextColored(kGold, "%s", FormatCopper(totalCp).c_str());
    ImGui::SameLine(0.0f, gap);
    ImGui::TextDisabled("Ticked");
    ImGui::SameLine();
    ImGui::TextColored(boughtLines > 0 ? kGreen : ImGui::GetStyleColorVec4(ImGuiCol_Text), "%d", boughtLines);
    ImGui::SameLine(0.0f, gap);
    ImGui::TextDisabled("Left to buy");
    ImGui::SameLine();
    if (leftCp > 0) {
        ImGui::TextColored(kGold, "%s", FormatCopper(leftCp).c_str());
    } else {
        ImGui::TextColored(kGreen, "nothing");
    }
    if (!sessionPurchases_.empty()) {
        std::int64_t spent = 0;
        int units = 0;
        for (const auto& p : sessionPurchases_) {
            spent += p.priceCp;
            units += p.count;
        }
        ImGui::TextDisabled("Bought this session");
        ImGui::SameLine();
        ImGui::TextColored(kGreen, "%d item%s for %s", units, units == 1 ? "" : "s", FormatCopper(spent).c_str());
        if (ImGui::BeginItemTooltip()) {
            ImGui::TextDisabled("Seen in the EverQuest log; already taken off this list.");
            for (const auto& p : sessionPurchases_) {
                ImGui::Text("%d x %s  from %s  (%s)", p.count, p.itemName.c_str(), p.merchant.c_str(),
                            FormatCopper(p.priceCp).c_str());
            }
            ImGui::EndTooltip();
        }
    }
    const bool justCopied = ImGui::GetTime() - shoppingCopiedAt_ < 5.0;
    if (justCopied) {
        ImGui::TextColored(kGreen, "Copied the /waypoint. Paste it into EverQuest chat.");
    } else {
        ImGui::TextDisabled("Click a merchant to copy its /waypoint. The arrow folds the merchant away.");
    }
    ImGui::Spacing();

    if (zones.empty()) {
        ImGui::SeparatorText("Nothing to buy");
        if (QueueSize() == 0) {
            ImGui::TextDisabled("Your queue is empty, so there is nothing to buy.");
        } else if (!sessionPurchases_.empty()) {
            ImGui::TextColored(kGreen, "All bought! You have everything the queue needs.");
        } else {
            ImGui::TextDisabled("You have everything the queue needs.");
        }
        ImGui::End();
        return;
    }

    if (ImGui::BeginChild("##shoppingItems", ImVec2(0.0f, 0.0f))) {
        int merchantIndex = 0;
        for (const Zone& zone : zones) {
            const std::string& zoneName = zone.first->zoneFull.empty() ? zone.first->zoneShort : zone.first->zoneFull;
            const std::string zoneHeading = zoneName + "  -  " + FormatCopper(zone.totalCp);
            ImGui::SeparatorText(zoneHeading.c_str());
            ZoneRouteTooltip(zone.first->zoneShort, zone.first->zoneFull);

            for (const Merchant& m : zone.merchants) {
                const ShoppingLine& v = *m.first;
                const bool done = m.bought == static_cast<int>(m.lines.size());
                ImGui::PushID(v.vendorId);
                if (shoppingSetOpen_ >= 0) {
                    // 1 = expand all, 0 = collapse all, 2 = only the very first merchant open.
                    ImGui::SetNextItemOpen(shoppingSetOpen_ == 1 || (shoppingSetOpen_ == 2 && merchantIndex == 0));
                }
                ++merchantIndex;
                // A step-style bar: the arrow folds it, a click on the name copies the waypoint.
                char bar[256];
                std::snprintf(bar, sizeof(bar), "%s  -  %zu item%s###merchant", v.vendorName.c_str(), m.lines.size(),
                              m.lines.size() == 1 ? "" : "s");
                if (done) {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                }
                const bool open = ImGui::CollapsingHeader(
                    bar, ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_AllowOverlap |
                             (merchantIndex == 1 ? ImGuiTreeNodeFlags_DefaultOpen : 0));
                if (done) {
                    ImGui::PopStyleColor();
                }
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen() && !v.loc.empty()) {
                    waypointVendorId_ = v.vendorId;
                    CopyWaypoint(v.loc, v.vendorName);
                    shoppingCopiedVendor_ = v.vendorId;
                    shoppingCopiedAt_ = ImGui::GetTime();
                }
                if (ImGui::BeginItemTooltip()) {
                    if (v.loc.empty()) {
                        ImGui::TextDisabled("No location known for this merchant.");
                    } else {
                        ImGui::Text("Click to copy: /waypoint %s", v.loc.c_str());
                    }
                    if (!v.faction.empty()) {
                        ImGui::TextColored(kRed, "Needs %s faction.", v.faction.c_str());
                    }
                    if (!v.vendorNotes.empty()) {
                        ImGui::TextDisabled("%s", v.vendorNotes.c_str());
                    }
                    ImGui::EndTooltip();
                }
                // Ticked count and subtotal on the right end of the bar.
                char right[96];
                std::snprintf(right, sizeof(right), "%d/%zu items   %s", m.bought, m.lines.size(),
                              FormatCopper(m.totalCp).c_str());
                const float rightWidth = ImGui::CalcTextSize(right).x + ImGui::GetStyle().FramePadding.x * 2.0f;
                ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - rightWidth);
                ImGui::TextDisabled("%s", right);

                if (!open) {
                    ImGui::PopID();
                    continue;
                }

                // Detail line, like a guide step's container line.
                if (v.loc.empty()) {
                    ImGui::TextDisabled("No location known");
                } else {
                    ImGui::TextColored(kGold, "/waypoint %s", v.loc.c_str());
                }
                ImGui::SameLine();
                ImGui::TextDisabled("|  %s", v.zoneShort.c_str());
                ZoneRouteTooltip(v.zoneShort, v.zoneFull);
                if (justCopied && shoppingCopiedVendor_ == v.vendorId) {
                    ImGui::SameLine();
                    ui::Pill("Copied", kGreen);
                }
                if (!v.faction.empty()) {
                    ImGui::SameLine();
                    ui::Pill("Faction", kRed);
                    ImGui::SetItemTooltip("Only sells to you at %s.", v.faction.c_str());
                }
                if (done) {
                    ImGui::SameLine();
                    ui::Pill("All ticked", kGreen);
                }

                const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter |
                                              ImGuiTableFlags_BordersV | ImGuiTableFlags_SizingStretchProp;
                if (ImGui::BeginTable("items", 5, flags)) {
                    ImGui::TableSetupColumn("##ticked", ImGuiTableColumnFlags_WidthFixed);
                    ImGui::TableSetupColumn("Item", ImGuiTableColumnFlags_WidthStretch, 4.0f);
                    ImGui::TableSetupColumn("Count", ImGuiTableColumnFlags_WidthFixed);
                    ImGui::TableSetupColumn("Each", ImGuiTableColumnFlags_WidthStretch, 1.6f);
                    ImGui::TableSetupColumn("Cost", ImGuiTableColumnFlags_WidthStretch, 1.8f);
                    ImGui::TableHeadersRow();
                    for (const ShoppingLine* line : m.lines) {
                        ImGui::PushID(line->itemId);
                        ImGui::TableNextRow();
                        const std::pair<int, int> key{line->vendorId, line->itemId};
                        bool bought = shoppingBought_.count(key) > 0;

                        ImGui::TableNextColumn();
                        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2.0f, 0.0f));
                        if (ImGui::Checkbox("##bought", &bought)) {
                            if (bought) {
                                shoppingBought_.insert(key);
                            } else {
                                shoppingBought_.erase(key);
                            }
                        }
                        ImGui::PopStyleVar();
                        ImGui::SetItemTooltip("Tick when bought.");

                        ImGui::TableNextColumn();
                        if (bought) {
                            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                        }
                        if (ImGui::Selectable(line->itemName.c_str(), false, ImGuiSelectableFlags_AllowOverlap)) {
                            ShowInLookup(line->itemId, line->itemName);
                        }
                        if (bought) {
                            ImGui::PopStyleColor();
                        }
                        ImGui::SetItemTooltip("Click to see other recipes that use %s", line->itemName.c_str());
                        if (line->isLimited) {
                            ImGui::SameLine();
                            ui::Pill("limited", kOrange);
                            ImGui::SetItemTooltip("Limited stock per server/zone reset; another player may have bought it.");
                        }

                        ImGui::TableNextColumn();
                        ImGui::Text("%d", line->count);

                        ImGui::TableNextColumn();
                        if (line->isFree) {
                            ImGui::TextColored(kGreen, "Free");
                        } else if (line->priceEachCp > 0) {
                            ImGui::TextUnformatted(FormatCopper(line->priceEachCp).c_str());
                        } else {
                            ImGui::TextDisabled("unknown");
                        }

                        ImGui::TableNextColumn();
                        if (line->isFree) {
                            ImGui::TextColored(kGreen, "Free");
                        } else if (line->priceEachCp > 0) {
                            ImGui::TextColored(bought ? ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled) : kGold, "%s",
                                               FormatCopper(line->totalCp).c_str());
                        } else {
                            ImGui::TextDisabled("unknown");
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }
                ImGui::Spacing();
                ImGui::PopID();
            }
        }
        shoppingSetOpen_ = -1;
    }
    ImGui::EndChild();
    ImGui::End();
}

void MainWindow::ZoneRouteTooltip(const std::string& shortName, const std::string& fullName) {
    const char* route = FindZoneRoute(shortName);
    if (!route) {
        route = FindZoneRoute(fullName);
    }
    if (route) {
        ImGui::SetItemTooltip("How to get there:\n%s", route);
    }
}

void MainWindow::CopyWaypoint(const std::string& loc, const std::string& vendorName) {
    const std::string command = "/waypoint " + loc;
    ImGui::SetClipboardText(command.c_str());
    SetStatus("Copied \"" + command + "\" for " + vendorName + ". Paste it into EverQuest chat.");
}

void MainWindow::DrawPullTab(const std::vector<PullLine>& lines, const char* kind) {
    if (ImGui::Button("Save CSV")) {
        SaveExport(kind, RecipeEngine::PullCsv(lines));
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Items the plan uses from storage - pull these out before crafting.");
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable(kind, 3, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Item", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Count");
    ImGui::TableSetupColumn("Location");
    ImGui::TableHeadersRow();
    for (const auto& p : lines) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(p.itemName.c_str());
        ImGui::TableNextColumn();
        ImGui::Text("%d", p.count);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(p.where.empty() ? BucketName(p.bucket) : p.where.c_str());
    }
    ImGui::EndTable();
}

void MainWindow::DrawMissingTab() {
    if (ImGui::Button("Save CSV")) {
        SaveExport("missing", RecipeEngine::MissingCsv(plan_));
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Items no vendor sells: farm, forage, fish, quest or craft them.");
    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                                  ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("missing", 7, flags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Item", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Need");
    ImGui::TableSetupColumn("Inv");
    ImGui::TableSetupColumn("Bank");
    ImGui::TableSetupColumn("Depot");
    ImGui::TableSetupColumn("Action");
    ImGui::TableSetupColumn("Zone", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableHeadersRow();
    for (const auto& m : plan_.missing) {
        ImGui::PushID(m.itemId);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(m.itemName.c_str());
        if (!m.mob.empty() && ImGui::BeginItemTooltip()) {
            ImGui::Text("%s: %s", MobTooltipLabel(m.action), m.mob.c_str());
            ImGui::EndTooltip();
        }
        ImGui::TableNextColumn();
        ImGui::Text("%d", m.need);
        ImGui::TableNextColumn();
        ImGui::Text("%d", m.inventory);
        ImGui::TableNextColumn();
        ImGui::Text("%d", m.bank);
        ImGui::TableNextColumn();
        ImGui::Text("%d", m.depot);
        ImGui::TableNextColumn();
        ImGui::TextColored(kOrange, "%s", m.action.c_str());
        ImGui::TableNextColumn();
        if (!m.zone.empty()) {
            ImGui::TextUnformatted(m.zone.c_str());
            ZoneRouteTooltip({}, m.zone);
            ImGui::SameLine();
        }
        DrawZamItemLink(m.itemName, m.itemId, m.zamItemId);
        ImGui::PopID();
    }
    ImGui::EndTable();
}

} // namespace eq
