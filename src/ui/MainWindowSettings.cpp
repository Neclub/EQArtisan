// Settings window and the update prompt.

#include "ui/MainWindowUtil.hpp"

namespace eq {

using namespace mwutil;

void MainWindow::DrawSettingsPopup() {
    const float font = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(font * 50.0f, font * 30.0f));
    if (!ImGui::BeginPopup("settings")) {
        return;
    }

    struct Page {
        const char* name;
        void (MainWindow::*body)();
    };
    static const Page kPages[] = {
        {"General", &MainWindow::DrawGeneralSettings},
        {"Storage", &MainWindow::DrawStorageSettings},
        {"Alt inventories", &MainWindow::DrawAltSettings},
        {"Shopping and display", &MainWindow::DrawDisplaySettings},
        {"Updates", &MainWindow::DrawUpdateSettings},
    };
    constexpr int kPageCount = static_cast<int>(sizeof(kPages) / sizeof(kPages[0]));
    settingsPage_ = std::clamp(settingsPage_, 0, kPageCount - 1);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_TitleBg));
    ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.0f, 0.5f));
    if (ImGui::BeginChild("##settingsNav", ImVec2(font * 11.0f, 0.0f), ImGuiChildFlags_Borders)) {
        ImGui::TextDisabled("SETTINGS");
        ImGui::Spacing();
        for (int i = 0; i < kPageCount; ++i) {
            if (ImGui::Selectable(kPages[i].name, settingsPage_ == i, 0, ImVec2(0.0f, font * 1.7f))) {
                settingsPage_ = i;
            }
        }
        // Close button pinned to the bottom of the category list.
        const float closeHeight = ImGui::GetFrameHeight();
        const float bottomY = ImGui::GetWindowHeight() - closeHeight - ImGui::GetStyle().WindowPadding.y;
        if (bottomY > ImGui::GetCursorPosY()) {
            ImGui::SetCursorPosY(bottomY);
        }
        if (ui::TintedButton("Close", kGold, ImVec2(-FLT_MIN, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::SetItemTooltip("Close settings (Esc also works).");
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::SameLine();
    if (ImGui::BeginChild("##settingsPage", ImVec2(0.0f, 0.0f))) {
        ImGui::PushTextWrapPos(0.0f);
        (this->*kPages[settingsPage_].body)();
        ImGui::PopTextWrapPos();
    }
    ImGui::EndChild();
    ImGui::EndPopup();
}

void MainWindow::DrawGeneralSettings() {
    ui::Heading("EverQuest folder");
    ImGui::TextDisabled("Where /outputfile recipes and /outputfile inventory write their files.");
#ifdef _WIN32
    const std::string browse = ui::WithIcon(Icon::Folder, "Browse...");
    const float browseWidth = ImGui::CalcTextSize(browse.c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    ImGui::SetNextItemWidth(-(browseWidth + ImGui::GetStyle().ItemSpacing.x));
#else
    ImGui::SetNextItemWidth(-FLT_MIN);
#endif
    if (InputString("##eqdir", "C:/.../EverQuest", cfg_.eqDirectory)) {
        RefreshCharacterList();
    }
#ifdef _WIN32
    ImGui::SameLine();
    if (ImGui::Button(browse.c_str())) {
        const std::string chosen = BrowseForFolder(cfg_.eqDirectory);
        if (!chosen.empty()) {
            cfg_.eqDirectory = chosen;
            RefreshCharacterList();
        }
    }
#endif
    ImGui::TextDisabled("%zu character%s found", characters_.size(), characters_.size() == 1 ? "" : "s");

    ImGui::Spacing();
    ui::Heading("Class and race");
    ImGui::TextDisabled("Restricted skills only count when the matching toggle is on\n"
                        "or the character already knows recipes in them.");
    ImGui::Checkbox("Shaman (Alchemy)", &cfg_.isShaman);
    ImGui::SameLine();
    ImGui::Checkbox("Rogue (Poison)", &cfg_.isRogue);
    ImGui::SameLine();
    if (ImGui::Checkbox("Gnome (Tinkering)", &cfg_.isGnome)) {
        if (cfg_.isGnome) {
            cfg_.race = "GNM";
        } else if (cfg_.race == "GNM") {
            cfg_.race.clear();
        }
    }

    const char* raceName = "Not set";
    for (const auto& r : kRaces) {
        if (cfg_.race == r.code) {
            raceName = r.name;
        }
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Race");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0f);
    if (ImGui::BeginCombo("##race", raceName)) {
        if (ImGui::Selectable("Not set", cfg_.race.empty())) {
            cfg_.race.clear();
        }
        for (const auto& r : kRaces) {
            if (ImGui::Selectable(r.name, cfg_.race == r.code)) {
                cfg_.race = r.code;
                cfg_.isGnome = cfg_.race == "GNM";
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    HelpMarker("Hides cultural recipes only another race can make (for example the race-only robes in\n"
               "Tailoring). Not set: every race's recipes show, except Gnome-only ones (see Gnome).");
    ImGui::Checkbox("I can cast enchant spells", &cfg_.canCastEnchant);
    HelpMarker("Plan Enchanter metal and clay enchantment spells/abilities (Enchant Silver, Enchant Clay, etc.)\n"
               "from their unenchanted bars instead of marking the enchanted bar missing. Never changes 350 counts.\n"
               "Not set: Enchanted Refined/Honed bars still plan the Refined/Honed bar to hand to an Enchanter.");
}

void MainWindow::DrawStorageSettings() {
    ui::Heading("Count items stored in");
    ImGui::TextDisabled("Storage that counts as owned. Items found there show on the Bank and Depot tabs.");
    ImGui::Checkbox("Bank", &cfg_.includeBank);
    ImGui::SameLine();
    ImGui::Checkbox("Shared bank", &cfg_.includeSharedBank);
    ImGui::SameLine();
    ImGui::Checkbox("Dragon's Hoard", &cfg_.includeHoard);
    ImGui::SameLine();
    ImGui::Checkbox("Depot", &cfg_.includeDepot);
    ImGui::SameLine();
    ImGui::Checkbox("Keyring tools", &cfg_.includeKeyring);
    ImGui::Checkbox("Housing crates", &cfg_.includeRealEstate);
    ImGui::SetItemTooltip("Items stored (not placed) on your housing plots, from /outputfile realestate on any\n"
                          "character of this server. Used after your bags, bank and depot.");
    ImGui::SameLine();
    ImGui::Checkbox("Guild bank", &cfg_.includeGuildBank);
    ImGui::SetItemTooltip("Items in the guild bank, from /outputfile guildbank. It belongs to the guild,\n"
                          "so it is used last, after alts. No Trade items are not used. Off by default.");
    if (characterLoaded_) {
        std::string housing;
        for (const auto& name : character_.realEstateCharacters) {
            housing += (housing.empty() ? "" : ", ") + name;
        }
        ImGui::TextDisabled("Housing files (this server): %s   Guild bank file: %s",
                            housing.empty() ? "none" : housing.c_str(), character_.hasGuildBank ? "found" : "none");
    }
}

void MainWindow::DrawAltSettings() {
    ui::Heading("Alt inventories (backup)");
    ImGui::TextDisabled("Other characters on this server. Their bags, bank and depot are only used after\n"
                        "everything this character owns. Run /outputfile inventory on each alt.\n"
                        "No Trade items on an alt are not used, since they cannot be handed over.");
    ImGui::Checkbox("Use alt stock as backup", &cfg_.includeAlts);
    if (altCandidates_.empty()) {
        ImGui::TextDisabled("No other characters with an inventory file were found.");
    }
    for (const auto& alt : altCandidates_) {
        bool checked = cfg_.extraInventoryCharacters.count(alt) > 0;
        if (ImGui::Checkbox(alt.c_str(), &checked)) {
            if (checked) {
                cfg_.extraInventoryCharacters.insert(alt);
            } else {
                cfg_.extraInventoryCharacters.erase(alt);
            }
            LoadCharacter();
        }
    }
}

void MainWindow::DrawDisplaySettings() {
    ui::Heading("Shopping and display");
    OptionCheckbox("Have materials only", &cfg_.haveMaterialsOnly,
                   "Only show recipes you can combine right now. Returned tools need one copy.");
    OptionCheckbox("Uses my drops", &cfg_.usesMyDrops,
                   "Only show recipes that consume at least one non-vendor item you already own.");
    OptionCheckbox("PoK only", &cfg_.pokOnly,
                   "Only show recipes whose missing components are all sold in Plane of Knowledge, and "
                   "only shop at PoK vendors. Anything else moves to the Missing tab.");
    OptionCheckbox("Hide maxed skills", &cfg_.hideMaxed, "Hide tradeskills already at 350 (250 for Fishing).");
    OptionCheckbox("Show finished items in Recipes", &cfg_.showRecipeResults,
                   "Hover a weapon, shield, bow, gem-augment, jewelry, or range-idol recipe name in the "
                   "Recipes lists to see the finished Group and/or Raid item with stats. The Crafting Guide "
                   "always shows these cards.");
}

void MainWindow::DrawUpdateSettings() {
    using State = UpdateChecker::State;
    ui::Heading("Updates");
    ImGui::TextDisabled("You have version %s.", kAppVersion);
    ImGui::TextLinkOpenURL("User guide", "https://github.com/Neclub/EQArtisan/wiki");
    ImGui::SetItemTooltip("Open the EQ Artisan wiki");
    ImGui::Checkbox("Check for updates on startup", &cfg_.checkForUpdates);
    ImGui::SameLine();
    ImGui::BeginDisabled(updater_.Busy());
    if (ImGui::Button(ui::WithIcon(Icon::Refresh, "Check now").c_str())) {
        updater_.StartCheck(kAppVersion);
        updatePromptPending_ = true;
    }
    ImGui::EndDisabled();

    switch (updater_.GetState()) {
    case State::Idle: break;
    case State::Checking: ImGui::TextDisabled("Checking GitHub..."); break;
    case State::UpToDate: ImGui::TextColored(kGreen, "You have the latest version."); break;
    case State::CheckFailed:
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
        ImGui::TextColored(kOrange, "Could not check for updates: %s", updater_.Error().c_str());
        ImGui::PopTextWrapPos();
        break;
    case State::UpdateAvailable:
    case State::Downloading:
    case State::Downloaded:
    case State::DownloadFailed:
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(kGold, "Version %s is available.", updater_.Release().version.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Show")) {
            updatePromptPending_ = true;
        }
        break;
    }
}

void MainWindow::DrawUpdatePopup() {
    using State = UpdateChecker::State;
    constexpr const char* kPopup = "Update available";
    const State state = updater_.GetState();
    if (updatePromptPending_ && !updater_.Busy()) {
        updatePromptPending_ = false;
        if (state != State::Idle && state != State::UpToDate && state != State::CheckFailed) {
            installAttempted_ = false;
            ImGui::OpenPopup(kPopup);
        }
    }

    const float font = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    const ReleaseInfo release = updater_.Release();
    const std::string title = "Version " + release.version + " is available";
    ui::Heading(title.c_str(), 1.2f);
    ImGui::TextDisabled("You have version %s.", kAppVersion);
    if (!release.notes.empty()) {
        ImGui::SeparatorText("What's new");
        if (ImGui::BeginChild("notes", ImVec2(font * 36.0f, font * 12.0f), ImGuiChildFlags_Borders)) {
            ImGui::TextWrapped("%s", release.notes.c_str());
        }
        ImGui::EndChild();
    }
    if (!release.pageUrl.empty()) {
        ImGui::TextLinkOpenURL("View the release on GitHub", release.pageUrl.c_str());
    }
    ImGui::Spacing();

    switch (state) {
    case State::Downloading: {
        const float progress = updater_.Progress();
        char overlay[32];
        if (progress >= 0.0f) {
            std::snprintf(overlay, sizeof(overlay), "%.0f%%", progress * 100.0f);
        } else {
            std::snprintf(overlay, sizeof(overlay), "Downloading...");
        }
        // A negative fraction draws an animated bar for downloads of unknown size.
        ImGui::ProgressBar(progress >= 0.0f ? progress : -static_cast<float>(ImGui::GetTime()),
                           ImVec2(font * 36.0f, 0.0f), overlay);
        if (ImGui::Button("Cancel")) {
            updater_.CancelDownload();
        }
        break;
    }
    case State::Downloaded: {
        const fs::path msi = updater_.InstallerPath();
        if (!installAttempted_) {
            installAttempted_ = true;
            if (LaunchInstaller(msi)) {
                cfg_.Save(configPath_);
                wantsQuit_ = true;
            }
        }
        if (wantsQuit_) {
            ImGui::TextUnformatted("Starting the installer. The app will close now.");
        } else {
            ImGui::PushTextWrapPos(font * 36.0f);
            ImGui::TextColored(kOrange, "Could not start the installer. Run it yourself from:\n%s",
                               msi.string().c_str());
            ImGui::PopTextWrapPos();
            if (ImGui::Button("Close")) {
                ImGui::CloseCurrentPopup();
            }
        }
        break;
    }
    case State::DownloadFailed:
        ImGui::PushTextWrapPos(font * 36.0f);
        ImGui::TextColored(kOrange, "Download failed: %s", updater_.Error().c_str());
        ImGui::PopTextWrapPos();
        if (!release.installerUrl.empty() && ui::PrimaryButton("Try again")) {
            updater_.StartDownload(UpdateDownloadDir(dataDir_));
        }
        ImGui::SameLine();
        if (ImGui::Button("Not now")) {
            ImGui::CloseCurrentPopup();
        }
        break;
    default:
        if (release.installerUrl.empty()) {
            ImGui::TextColored(kYellow, "This release has no installer attached. Get it from the release page.");
            if (ImGui::Button("Close")) {
                ImGui::CloseCurrentPopup();
            }
            break;
        }
        ImGui::PushTextWrapPos(font * 36.0f);
        ImGui::TextDisabled("Do you want to download and install it now? The app closes while the installer runs. "
                            "Your settings, queue and layout are kept.");
        ImGui::Spacing();
        ImGui::TextDisabled("Windows may show a SmartScreen warning because the installer is not code-signed. "
                            "Click More info, then Run anyway.");
        ImGui::PopTextWrapPos();
        if (ui::PrimaryButton(ui::WithIcon(Icon::Download, "Download and install").c_str())) {
            updater_.StartDownload(UpdateDownloadDir(dataDir_));
        }
        ImGui::SameLine();
        if (ImGui::Button("Not now")) {
            ImGui::CloseCurrentPopup();
        }
        break;
    }
    ImGui::EndPopup();
}

} // namespace eq
