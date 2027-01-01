#include "ui/MainWindowUtil.hpp"

namespace eq {

using namespace mwutil;

namespace {

bool CanWriteTo(const fs::path& dir) {
    const fs::path probe = dir / ".eq_write_test.tmp";
    bool ok = false;
    {
        std::ofstream out(probe, std::ios::trunc);
        ok = static_cast<bool>(out << 'x');
    }
    std::error_code ec;
    fs::remove(probe, ec);
    return ok;
}

// Next to the exe when that folder can be written to (the per-user install), otherwise
// %AppData%\EQArtisan, e.g. when the app was copied into Program Files.
fs::path UserDataDir(const fs::path& appDir) {
    if (CanWriteTo(appDir)) {
        return appDir;
    }
#ifdef _WIN32
    if (const wchar_t* appData = _wgetenv(L"APPDATA"); appData && *appData) {
        const fs::path dir = fs::path(appData) / "EQArtisan";
        std::error_code ec;
        fs::create_directories(dir, ec);
        if (!ec) {
            return dir;
        }
    }
#endif
    return appDir;
}

void CopyIfMissing(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    if (!fs::exists(from, ec) || fs::exists(to, ec)) {
        return;
    }
    fs::create_directories(to.parent_path(), ec);
    fs::copy(from, to, fs::copy_options::skip_existing, ec);
}

void CopyTreeIfMissing(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    if (!fs::is_directory(from, ec)) {
        return;
    }
    fs::create_directories(to, ec);
    for (const auto& entry : fs::recursive_directory_iterator(from, ec)) {
        const fs::path dest = to / fs::relative(entry.path(), from, ec);
        if (entry.is_directory(ec)) {
            fs::create_directories(dest, ec);
        } else if (entry.is_regular_file(ec)) {
            CopyIfMissing(entry.path(), dest);
        }
    }
}

// If this install has no settings yet, copy them from the previous product name.
void MigrateLegacyUserData(const fs::path& dataDir) {
    std::error_code ec;
    if (fs::exists(dataDir / "eq_artisan_tracker.json", ec)) {
        return;
    }

    fs::path sources[2];
    int sourceCount = 0;
#ifdef _WIN32
    if (const wchar_t* appData = _wgetenv(L"APPDATA"); appData && *appData) {
        sources[sourceCount++] = fs::path(appData) / "EQArtisansPrizeTracker";
    }
    if (const wchar_t* localAppData = _wgetenv(L"LOCALAPPDATA"); localAppData && *localAppData) {
        sources[sourceCount++] = fs::path(localAppData) / "Programs" / "EQ Artisan's Prize Tracker";
    }
#endif
    for (int i = 0; i < sourceCount; ++i) {
        const fs::path& src = sources[i];
        if (!fs::exists(src / "eq_artisan_tracker.json", ec)) {
            continue;
        }
        CopyIfMissing(src / "eq_artisan_tracker.json", dataDir / "eq_artisan_tracker.json");
        CopyIfMissing(src / "eq_artisan_tracker.json.bak", dataDir / "eq_artisan_tracker.json.bak");
        CopyIfMissing(src / "imgui_layout_v3.ini", dataDir / "imgui_layout_v3.ini");
        CopyTreeIfMissing(src / "queues", dataDir / "queues");
        CopyTreeIfMissing(src / "exports", dataDir / "exports");
        return;
    }
}

} // namespace

MainWindow::MainWindow(fs::path appDir)
    : appDir_(std::move(appDir)),
      dataDir_(UserDataDir(appDir_)),
      configPath_(dataDir_ / AppConfig::DefaultPath()),
      iniPath_((dataDir_ / "imgui_layout_v3.ini").string()) {}

void MainWindow::Initialize() {
    {
        const fs::path updates = UpdateDownloadDir(dataDir_);
        std::error_code ec;
        if (fs::is_directory(updates, ec)) {
            for (const auto& entry : fs::directory_iterator(updates, ec)) {
                if (ec || !entry.is_regular_file(ec)) {
                    continue;
                }
                const std::string name = ToLower(entry.path().filename().string());
                const bool leftover = (name.size() >= 4 && name.compare(name.size() - 4, 4, ".msi") == 0) ||
                                      (name.size() >= 9 && name.compare(name.size() - 9, 9, ".msi.part") == 0);
                if (leftover) {
                    fs::remove(entry.path(), ec);
                }
            }
        }
    }
    MigrateLegacyUserData(dataDir_);
    const std::string configNote = LoadConfigWithRecovery(cfg_, configPath_);
    if (cfg_.eqDirectory.empty()) {
        cfg_.eqDirectory = DefaultEverQuestDir();
    }
    lastSavedConfig_ = cfg_.Serialize();
    searchDraft_ = cfg_.searchText;
    dashboardShown_ = cfg_.showDashboard ? 1.0f : 0.0f;
    lookupShown_ = cfg_.showLookup ? 1.0f : 0.0f;
    resultsShown_ = cfg_.showResults ? 1.0f : 0.0f;
    LoadDatabase();
    RefreshCharacterList();
    if (!cfg_.character.empty() && !characterLoaded_) {
        LoadCharacter();
    }
    if (!configNote.empty()) {
        SetStatus(configNote);
    }
    updater_.SetWakeCallback([] { glfwPostEmptyEvent(); });
    if (cfg_.checkForUpdates) {
        updater_.StartCheck(kAppVersion);
        updatePromptPending_ = true;
    }
}

void MainWindow::RememberWindowPlacement(int width, int height, bool maximized) {
    cfg_.windowMaximized = maximized;
    if (!maximized) {
        cfg_.windowWidth = std::max(800, width);
        cfg_.windowHeight = std::max(600, height);
    }
}

void MainWindow::Shutdown() {
    cfg_.Save(configPath_);
}

fs::path MainWindow::DatabasePath() const {
    if (!cfg_.databasePath.empty()) {
        return fs::path(cfg_.databasePath);
    }
    return appDir_ / "data" / "eq_tradeskills.db";
}

void MainWindow::SetStatus(const std::string& text) {
    status_ = "[" + NowClock() + "] " + text;
}

void MainWindow::LoadDatabase() {
    const fs::path path = DatabasePath();
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) {
        SetStatus("The recipe database is missing. Reinstall EQ Artisan from the official installer.");
        return;
    }
    if (!db_.Open(path)) {
        SetStatus("Database error: " + db_.LastError());
        return;
    }
    if (db_.CountRecipes() == 0) {
        SetStatus("The recipe database is empty. Reinstall EQ Artisan from the official installer.");
        return;
    }
    if (!db_.LoadCatalog(catalog_)) {
        SetStatus("Could not load catalog: " + db_.LastError());
        return;
    }
    engine_.SetCatalog(&catalog_);
    expansions_ = engine_.Expansions();
    ++dataGeneration_;
    if (status_.empty()) {
        SetStatus("Loaded " + std::to_string(catalog_.recipes.size()) + " recipes from " + path.filename().string());
    }
}

void MainWindow::RefreshCharacterList() {
    characters_ = EQFileParser::FindCharacters(cfg_.eqDirectory);
    altCandidates_ = EQFileParser::FindAltCandidates(cfg_.eqDirectory, cfg_.character);
    if (cfg_.character.empty() && characters_.size() == 1) {
        cfg_.SwitchCharacterProfile(characters_.front());
        ++skippedRevision_;
        LoadCharacter();
    }
}

void MainWindow::LoadCharacter() {
    if (cfg_.character.empty() || cfg_.eqDirectory.empty() || !IsSafeCharacterName(cfg_.character)) {
        return;
    }
    if (booksCharacter_ != cfg_.character) {
        booksCharacter_ = cfg_.character;
        booksAnswered_.clear();
        missingBooksSeen_ = false;
        missingBooksPulseUntil_ = ImGui::GetTime() + 5.0;
    }
    // Alts: other characters on this server with an inventory file that are ticked in Settings.
    altCandidates_ = EQFileParser::FindAltCandidates(cfg_.eqDirectory, cfg_.character);
    std::vector<std::string> alts;
    for (const auto& name : altCandidates_) {
        if (cfg_.extraInventoryCharacters.count(name) > 0) {
            alts.push_back(name);
        }
    }
    character_ = EQFileParser::LoadCharacter(cfg_.eqDirectory, cfg_.character, alts);
    characterLoaded_ = true;
    if (logCharacter_ != cfg_.character) {
        logCharacter_ = cfg_.character;
        sessionLearned_.clear();
        sessionMade_.clear();
        guideStepsDone_.clear();
        guideStepToOpen_.clear();
        sessionPurchases_.clear();
        sessionGains_.clear();
    }
    // Purchases and gains stay in the bags until an inventory dump written after them is loaded.
    if (character_.hasInventory && (!sessionPurchases_.empty() || !sessionGains_.empty())) {
        std::error_code ec;
        const auto written = fs::last_write_time(EQFileParser::InventoryPath(cfg_.eqDirectory, cfg_.character), ec);
        if (!ec) {
            const auto dumpTime = std::chrono::clock_cast<std::chrono::system_clock>(written);
            std::erase_if(sessionPurchases_, [&](const SessionPurchase& p) { return p.when <= dumpTime; });
            std::erase_if(sessionGains_, [&](const SessionGain& g) { return g.when <= dumpTime; });
        }
    }
    if (!sessionPurchases_.empty() || !sessionGains_.empty()) {
        for (const auto& purchase : sessionPurchases_) {
            ApplyPurchase(purchase);
        }
        for (const auto& gain : sessionGains_) {
            ApplyGain(gain);
        }
        character_.RebuildHoldings();
    }
    // Recipes learned in game since the last recipe dump stay learned across reloads; once a
    // fresh dump lists one, the log copy is no longer needed.
    for (auto it = sessionLearned_.begin(); it != sessionLearned_.end();) {
        it = ApplyLearned(*it) ? std::next(it) : sessionLearned_.erase(it);
    }
    engine_.SetCharacter(&character_);
    ConfirmPendingSkillReadings();
    watcher_.Watch(cfg_.eqDirectory, cfg_.character, alts);
    if (logWatcher_.Path() != EQFileParser::LogPath(cfg_.eqDirectory, cfg_.character)) {
        RestartLogWatcher();
    }
    lastReload_ = NowClock();
    ++dataGeneration_;

    size_t learned = 0;
    for (const auto& [skill, list] : character_.learnedBySkill) {
        learned += list.size();
    }
    std::string text = "Loaded " + cfg_.character + ": " + std::to_string(learned) + " learned recipes";
    text += character_.hasInventory ? ", " + std::to_string(character_.inventory.size()) + " inventory stacks"
                                    : ", no inventory file (run /outputfile inventory)";
    if (!character_.altCharacters.empty()) {
        text += ", " + std::to_string(character_.altCharacters.size()) + " alt inventor" +
                (character_.altCharacters.size() == 1 ? "y" : "ies");
    }
    if (character_.hasRealEstate) {
        text += ", housing crates";
    }
    if (character_.hasGuildBank) {
        text += ", guild bank";
    }
    SetStatus(text);
}

void MainWindow::RestartLogWatcher() {
    if (cfg_.watchLog && !cfg_.character.empty() && !cfg_.eqDirectory.empty()) {
        logWatcher_.Start(EQFileParser::LogPath(cfg_.eqDirectory, cfg_.character));
    } else {
        logWatcher_.Stop();
    }
}

bool MainWindow::ApplyLearned(int recipeId) {
    const auto recipe = catalog_.recipes.find(recipeId);
    const Tradeskill* skill = recipe == catalog_.recipes.end() ? nullptr : catalog_.FindTradeskill(recipe->second.tradeskillId);
    if (!skill) {
        return false;
    }
    auto& list = character_.learnedBySkill[skill->name];
    const std::string key = NormalizeName(recipe->second.name);
    for (const auto& learned : list) {
        if (learned.id == recipeId) {
            return false;
        }
        // A dump lists the real game ID, while a log-learned placeholder still has the
        // catalog's made-up ID. The shared name means this recipe is already counted.
        if (IsPlaceholderRecipeId(recipeId) && NormalizeName(learned.name) == key) {
            return false;
        }
    }
    list.push_back(LearnedRecipe{recipeId, recipe->second.name});
    return true;
}

void MainWindow::ApplyPurchase(const SessionPurchase& purchase) {
    character_.inventory.push_back(
        InventoryEntry{"Bought (EverQuest log)", purchase.itemName, purchase.itemId, purchase.count, InventoryBucket::Inventory});
}

void MainWindow::ApplyGain(const SessionGain& gain) {
    character_.inventory.push_back(
        InventoryEntry{gain.how + " (EverQuest log)", gain.itemName, gain.itemId, gain.count, InventoryBucket::Inventory});
}

void MainWindow::PollLog() {
    if (!characterLoaded_ || !cfg_.watchLog) {
        return;
    }
    std::string learnedNames;
    std::string boughtNames;
    std::string gainedNames;
    std::string skillNotes;
    bool changed = false;
    bool bought = false;
    bool gotItems = false;
    bool countsStale = false; // Recipes learned in this batch are not in the engine's counts yet.
    for (const auto& event : logWatcher_.Poll(kReloadIntervalSeconds)) {
        if (event.kind == LogEvent::Kind::SkillUp) {
            const Tradeskill* skill = catalog_.FindTradeskillByName(event.name);
            if (!skill || event.count <= skill->baseCap || event.count > skill->maxCap) {
                continue; // Only post-cap values say anything about the recipe curve.
            }
            if (countsStale) {
                engine_.SetCharacter(&character_);
                countsStale = false;
            }
            SaveSkillReading(*skill, event.count, true);
            skillNotes += (skillNotes.empty() ? "" : ", ") + skill->name + " " + std::to_string(event.count);
            continue;
        }
        if (event.kind == LogEvent::Kind::Fashioned) {
            ++sessionMade_[NormalizeName(event.name)];
            continue;
        }
        if (event.kind == LogEvent::Kind::Purchased) {
            const int itemId = engine_.ResolveItemByName(event.name, &plan_);
            if (itemId == 0) {
                continue;
            }
            SessionPurchase purchase{itemId, catalog_.ItemName(itemId), event.count, event.merchant, event.priceCp,
                                     std::chrono::system_clock::now()};
            if (purchase.itemName.empty()) {
                purchase.itemName = event.name;
            }
            ApplyPurchase(purchase);
            sessionPurchases_.push_back(std::move(purchase));
            bought = true;
            boughtNames += (boughtNames.empty() ? "" : ", ") + std::to_string(event.count) + " " + event.name;
            continue;
        }
        if (event.kind == LogEvent::Kind::Looted || event.kind == LogEvent::Kind::Foraged ||
            event.kind == LogEvent::Kind::Fished || event.kind == LogEvent::Kind::PickedUp) {
            const int itemId = engine_.ResolveItemByName(event.name, &plan_);
            if (itemId == 0) {
                continue; // Not a tradeskill item the catalog knows.
            }
            const char* how = event.kind == LogEvent::Kind::Looted    ? "Looted"
                              : event.kind == LogEvent::Kind::Foraged ? "Foraged"
                              : event.kind == LogEvent::Kind::Fished  ? "Fished"
                                                                      : "Picked up";
            SessionGain gain{itemId, catalog_.ItemName(itemId), event.count, how, std::chrono::system_clock::now()};
            if (gain.itemName.empty()) {
                gain.itemName = event.name;
            }
            ApplyGain(gain);
            sessionGains_.push_back(std::move(gain));
            gotItems = true;
            gainedNames += (gainedNames.empty() ? "" : ", ") + std::to_string(event.count) + " " + event.name;
            continue;
        }
        std::set<int> preferred(cfg_.queuedRecipes.begin(), cfg_.queuedRecipes.end());
        for (const auto& [id, qty] : cfg_.craftQueue) {
            preferred.insert(id);
        }
        if (selectedRecipe_ != 0) {
            preferred.insert(selectedRecipe_);
        }
        const int id = engine_.ResolveLearnedRecipe(event.name, preferred);
        if (id == 0 || !ApplyLearned(id)) {
            continue;
        }
        sessionLearned_.insert(id);
        changed = true;
        countsStale = true;
        learnedNames += (learnedNames.empty() ? "" : ", ") + event.name;
    }
    if (bought || gotItems) {
        character_.RebuildHoldings();
    }
    if (changed || bought || gotItems) {
        engine_.SetCharacter(&character_);
        ++dataGeneration_;
    }
    if (changed) {
        SetStatus("Learned " + learnedNames + " (from the EverQuest log)");
    } else if (bought) {
        SetStatus("Bought " + boughtNames + " (from the EverQuest log); the shopping list is updated");
    } else if (gotItems) {
        SetStatus("Got " + gainedNames + " (from the EverQuest log); now counted as in your bags");
    } else if (!skillNotes.empty()) {
        SetStatus("Skill check from the EverQuest log: " + skillNotes);
    }
}

void MainWindow::SaveSkillReading(const Tradeskill& skill, int actual, bool fromLog) {
    SkillReading reading;
    reading.character = cfg_.character;
    reading.skill = skill.name;
    reading.actual = actual;
    reading.known = engine_.Progress(skill.id).knownCount;
    reading.when = std::chrono::duration_cast<std::chrono::seconds>(
                       std::chrono::system_clock::now().time_since_epoch()).count();
    reading.fromLog = fromLog;
    reading.pending = fromLog;
    RecordSkillReading(cfg_.skillReadings, std::move(reading));
}

void MainWindow::ConfirmPendingSkillReadings() {
    const auto mine = [&](const SkillReading& r) { return r.pending && r.character == cfg_.character; };
    if (std::none_of(cfg_.skillReadings.begin(), cfg_.skillReadings.end(), mine)) {
        return;
    }
    std::map<std::string, std::chrono::system_clock::time_point> dumpWritten;
    for (const auto& dump : EQFileParser::FindRecipeDumps(cfg_.eqDirectory, cfg_.character)) {
        std::error_code ec;
        const auto written = fs::last_write_time(dump.path, ec);
        if (!ec) {
            dumpWritten[dump.canonicalSkillName] = std::chrono::clock_cast<std::chrono::system_clock>(written);
        }
    }
    std::vector<SkillReading> confirmed;
    std::erase_if(cfg_.skillReadings, [&](const SkillReading& r) {
        if (!mine(r)) {
            return false;
        }
        const auto dump = dumpWritten.find(r.skill);
        if (dump == dumpWritten.end() ||
            dump->second < std::chrono::system_clock::time_point(std::chrono::seconds(r.when))) {
            return false;
        }
        const Tradeskill* skill = catalog_.FindTradeskillByName(r.skill);
        if (!skill) {
            return false;
        }
        SkillReading fresh = r;
        fresh.pending = false;
        fresh.known = engine_.Progress(skill->id).knownCount;
        confirmed.push_back(std::move(fresh));
        return true;
    });
    for (auto& reading : confirmed) {
        RecordSkillReading(cfg_.skillReadings, std::move(reading));
    }
}

int MainWindow::MadeThisSession(const Recipe& recipe) const {
    if (sessionMade_.empty()) {
        return 0;
    }
    auto it = sessionMade_.find(NormalizeName(catalog_.ItemName(recipe.outputItemId)));
    if (it == sessionMade_.end()) {
        it = sessionMade_.find(NormalizeName(recipe.name));
    }
    return it == sessionMade_.end() ? 0 : it->second;
}

void MainWindow::AutoSaveConfig() {
    const double now = ImGui::GetTime();
    if (now - lastConfigCheck_ < 3.0) {
        return;
    }
    lastConfigCheck_ = now;
    std::string current = cfg_.Serialize();
    if (current != lastSavedConfig_ && cfg_.Save(configPath_)) {
        lastSavedConfig_ = std::move(current);
    }
}

bool MainWindow::MissingBooksPulsing() const {
    if (Crafting() || missingBooksSeen_ || ImGui::GetTime() >= missingBooksPulseUntil_) {
        return false;
    }
    for (const MissingBook& b : missingBooks_) {
        if (!missingBooksPrizeOnly_ || b.prizeRecipes > 0) {
            return true;
        }
    }
    return false;
}

double MainWindow::IdleWaitSeconds() const {
    // Active animations and one-shot next-frame UI requests run at full refresh rate.
    if (dashboardShown_ != (cfg_.showDashboard ? 1.0f : 0.0f) ||
        resultsShown_ != (cfg_.showResults ? 1.0f : 0.0f) ||
        lookupShown_ != (cfg_.showLookup ? 1.0f : 0.0f)) {
        return 0.0;
    }
    if (MissingBooksPulsing() || updater_.GetState() == UpdateChecker::State::Downloading) {
        return 0.0;
    }
    if (openBookPopup_ || (updatePromptPending_ && !updater_.Busy()) || guideFocus_ || shoppingFocus_ ||
        shoppingSetOpen_ >= 0 || !guideStepToOpen_.empty()) {
        return 0.0;
    }

    double wait = (characterLoaded_ && (cfg_.autoReload || cfg_.watchLog)) ? 1.0 : 3.0;
    if (ImGui::GetIO().WantTextInput) {
        // Keep the text cursor blinking normally while a search/input box is focused.
        wait = std::min(wait, 0.45);
    }
    const double now = ImGui::GetTime();
    for (double copiedAt : {bookWaypointCopiedAt_, shoppingCopiedAt_}) {
        const double elapsed = now - copiedAt;
        if (elapsed >= 0.0 && elapsed < 5.0) {
            wait = std::min(wait, std::max(0.05, 5.0 - elapsed + 0.02));
        }
    }
    if (searchDraft_ != cfg_.searchText) {
        const double remain = 0.15 - (now - searchDraftChangedAt_);
        wait = std::min(wait, std::max(0.0, remain));
    }
    return wait;
}

std::string MainWindow::SaveExport(const std::string& kind, const std::string& content) {
    const fs::path dir = dataDir_ / "exports";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string who =
        cfg_.character.empty() || !IsSafeCharacterName(cfg_.character) ? std::string("character") : cfg_.character;
    const fs::path file = dir / (who + "-" + kind + "-" + FileStamp() + ".csv");
    std::ofstream out(file, std::ios::binary);
    out << content;
    if (!out) {
        SetStatus("Could not write " + file.string());
        return {};
    }
    SetStatus("Saved " + file.string());
    return file.string();
}

bool MainWindow::IsSkillShown(const Tradeskill& skill) const {
    if (!RecipeEngine::IsSkillAvailable(skill, cfg_)) {
        return false;
    }
    if (cfg_.hideMaxed && engine_.Progress(skill.id).isMaxed) {
        return false;
    }
    return true;
}

std::string MainWindow::SkillName(int tradeskillId) const {
    const Tradeskill* skill = catalog_.FindTradeskill(tradeskillId);
    return skill ? skill->name : std::string();
}

std::vector<KnownRow> MainWindow::KnownRows() const {
    if (cfg_.selectedTradeskill != kAllTradeskills) {
        return engine_.KnownRecipes(cfg_.selectedTradeskill);
    }
    std::vector<KnownRow> rows;
    for (const auto& skill : catalog_.tradeskills) {
        if (IsSkillShown(skill)) {
            auto known = engine_.KnownRecipes(skill.id);
            rows.insert(rows.end(), known.begin(), known.end());
        }
    }
    return rows;
}

void MainWindow::RefreshRowsIfNeeded() {
    std::ostringstream key;
    key << dataGeneration_ << '|' << cfg_.selectedTradeskill << '|' << cfg_.haveMaterialsOnly << cfg_.usesMyDrops
        << cfg_.pokOnly
        << cfg_.skipBugged << cfg_.skipUserSkipped << cfg_.includeBank << cfg_.includeSharedBank
        << cfg_.includeDepot << cfg_.includeHoard << cfg_.includeKeyring << cfg_.includeAlts << cfg_.includeRealEstate
        << cfg_.includeGuildBank << cfg_.isShaman << cfg_.isRogue << cfg_.isGnome << cfg_.race << '|'
        << cfg_.canCastEnchant
        << static_cast<int>(cfg_.subCombineMode) << static_cast<int>(cfg_.sourceFilter) << '|' << cfg_.minTrivial
        << '|' << cfg_.maxTrivial << '|' << cfg_.expansionFilter << '|' << cfg_.searchText << '|'
        << skippedRevision_ << '|' << cfg_.craftBookRecipes << cfg_.hideMaxed << '|'
        << static_cast<int>(cfg_.appMode) << '|';
    for (const auto& [outId, recId] : cfg_.preferredSubRecipes) {
        key << outId << '=' << recId << ',';
    }
    if (key.str() == rowsKey_) {
        return;
    }
    rowsKey_ = key.str();
    auto rowsFor = [&](int skillId) {
        return Crafting() ? engine_.AllRecipes(skillId, cfg_) : engine_.UnknownRecipes(skillId, cfg_);
    };
    if (cfg_.selectedTradeskill == kAllTradeskills) {
        unknownRows_.clear();
        for (const auto& skill : catalog_.tradeskills) {
            if (IsSkillShown(skill)) {
                auto rows = rowsFor(skill.id);
                unknownRows_.insert(unknownRows_.end(), rows.begin(), rows.end());
            }
        }
    } else {
        unknownRows_ = rowsFor(cfg_.selectedTradeskill);
    }
    SortRows();
    knownRows_ = KnownRows();
    toolRows_ = engine_.Tools(cfg_.selectedTradeskill == kAllTradeskills ? 0 : cfg_.selectedTradeskill, cfg_);
}

void MainWindow::SortRows() {
    const int column = sortColumn_;
    const bool ascending = sortAscending_;
    auto statusRank = [](Craftability c) { return c == Craftability::ScribeBook ? -1 : static_cast<int>(c); };
    std::stable_sort(unknownRows_.begin(), unknownRows_.end(), [&](const RecipeRow& a, const RecipeRow& b) {
        int cmp = 0;
        switch (column) {
        case 0: cmp = a.recipe->name.compare(b.recipe->name); break;
        case 1: cmp = (a.recipe->trivial > b.recipe->trivial) - (a.recipe->trivial < b.recipe->trivial); break;
        case 2: cmp = statusRank(a.status) - statusRank(b.status); break;
        case 3: cmp = (a.missingCostCp > b.missingCostCp) - (a.missingCostCp < b.missingCostCp); break;
        case 4: cmp = a.recipe->container.compare(b.recipe->container); break;
        case 5:
            cmp = RecipeEngine::ExpansionRank(a.recipe->expansion) - RecipeEngine::ExpansionRank(b.recipe->expansion);
            break;
        case 6: cmp = SkillName(a.recipe->tradeskillId).compare(SkillName(b.recipe->tradeskillId)); break;
        case 96: // Fav
            cmp = static_cast<int>(cfg_.favoriteRecipes.count(a.recipe->id)) -
                  static_cast<int>(cfg_.favoriteRecipes.count(b.recipe->id));
            break;
        case 97: // Skip
            cmp = static_cast<int>(cfg_.userSkippedRecipes.count(a.recipe->id)) -
                  static_cast<int>(cfg_.userSkippedRecipes.count(b.recipe->id));
            break;
        case 98: { // Links
            auto linkRank = [](const Recipe& r) {
                return (r.eqtcItemId > 0 ? 1 : 0) + (r.zamRecipeId > 0 ? 2 : 0);
            };
            cmp = linkRank(*a.recipe) - linkRank(*b.recipe);
            break;
        }
        case 99: // Q
            cmp = static_cast<int>(InQueue(a.recipe->id)) - static_cast<int>(InQueue(b.recipe->id));
            break;
        default: break;
        }
        if (cmp == 0) {
            cmp = a.recipe->name.compare(b.recipe->name);
        }
        return ascending ? cmp < 0 : cmp > 0;
    });
}

std::vector<int> MainWindow::QueueOrder() const {
    std::vector<const Recipe*> recipes;
    for (int id : QueuedIds()) {
        const auto it = catalog_.recipes.find(id);
        if (it != catalog_.recipes.end() && (Crafting() || !engine_.IsKnown(id))) {
            recipes.push_back(&it->second);
        }
    }
    std::sort(recipes.begin(), recipes.end(), [&](const Recipe* a, const Recipe* b) {
        const Tradeskill* sa = catalog_.FindTradeskill(a->tradeskillId);
        const Tradeskill* sb = catalog_.FindTradeskill(b->tradeskillId);
        const std::string& na = sa ? sa->name : a->name;
        const std::string& nb = sb ? sb->name : b->name;
        return std::tie(na, a->trivial, a->name) < std::tie(nb, b->trivial, b->name);
    });
    std::vector<int> ids;
    for (const Recipe* r : recipes) {
        ids.push_back(r->id);
    }
    return cfg_.groupByContainer ? engine_.OrderByContainer(ids) : ids;
}

std::vector<int> MainWindow::PlanRecipeIds() const {
    if (planSource_ == PlanSource::Queue) {
        // Same order as the crafting guide, so both share owned items out the same way.
        std::vector<int> ids = QueueOrder();
        if (!Crafting() && cfg_.subCombineMode == SubCombineMode::Recursive) {
            // Already made as a sub-combine of another queued recipe; planning it again would buy twice.
            std::erase_if(ids, [&](int id) { return guides_.learnedInSteps.count(id) > 0; });
        }
        return ids;
    }
    std::vector<int> ids;
    const int limit = kPlanLimits[planLimitIndex_];
    for (const auto& row : unknownRows_) {
        if (limit > 0 && static_cast<int>(ids.size()) >= limit) {
            break;
        }
        if (row.status != Craftability::NoData) {
            ids.push_back(row.recipe->id);
        }
    }
    return ids;
}

void MainWindow::RefreshPlanIfNeeded() {
    const std::vector<int> ids = PlanRecipeIds();
    std::ostringstream key;
    const bool fromQueue = planSource_ == PlanSource::Queue;
    const RecipeEngine::Quantities wanted = fromQueue ? QueueQuantities() : RecipeEngine::Quantities{};
    key << rowsKey_ << '|' << static_cast<int>(planSource_) << '|' << cfg_.batchReservation << '|';
    for (int id : ids) {
        const auto q = wanted.find(id);
        key << id << 'x' << (q == wanted.end() ? 1 : q->second) << ',';
    }
    if (key.str() == planKey_) {
        return;
    }
    planKey_ = key.str();
    plan_ = engine_.BuildPlan(ids, cfg_, wanted);
    for (const auto& book : plan_.books) {
        if (!booksAnswered_.count(book.key)) {
            openBookPopup_ = true;
            break;
        }
    }
}

void MainWindow::Draw() {
    if (characterLoaded_ && cfg_.autoReload && watcher_.Poll(kReloadIntervalSeconds)) {
        LoadCharacter();
    }
    PollLog();

    RefreshRowsIfNeeded();
    RefreshGuidesIfNeeded();
    RefreshPlanIfNeeded();
    std::ostringstream booksKey;
    booksKey << dataGeneration_ << '|' << cfg_.isShaman << cfg_.isRogue << cfg_.isGnome << cfg_.race << '|'
             << cfg_.pokOnly;
    if (booksKey.str() != missingBooksKey_) {
        missingBooksKey_ = booksKey.str();
        missingBooks_ = engine_.MissingBooks(cfg_);
    }

    // Side bars shrink the viewport work area, so draw them before the dockspace.
    // Order matters: the dashboard spans the full height, results run under the
    // recipes and item lookup, and item lookup sits above results.
    DrawToolbar();
    DrawSetupBanner();
    DrawStatusBar();
    DrawEdgePanel("dashboard", "Dashboard", ImGuiDir_Left, cfg_.showDashboard, dashboardShown_, cfg_.dashboardWidth,
                  &MainWindow::DrawDashboard);
    DrawEdgePanel("results", "Materials Needed", ImGuiDir_Down, cfg_.showResults, resultsShown_, cfg_.resultsHeight,
                  &MainWindow::DrawResults);
    DrawEdgePanel("lookup", "Item Lookup", ImGuiDir_Right, cfg_.showLookup, lookupShown_, cfg_.lookupWidth,
                  &MainWindow::DrawItemLookup);

    const ImGuiID dockspaceId = ImGui::GetID("MainDockspace");
    if (!layoutChecked_) {
        layoutChecked_ = true;
        if (ImGui::DockBuilderGetNode(dockspaceId) == nullptr) {
            BuildDefaultLayout(dockspaceId);
        }
    }
    ImGui::DockSpaceOverViewport(dockspaceId, ImGui::GetMainViewport());

    DrawRecipes();
    DrawCraftGuide();
    DrawShoppingWindow();
    if (!Crafting()) {
        DrawMissingBooks();
        DrawBookPopup();
        DrawSkillReadingsWindow();
    }
    DrawUpdatePopup();

    AutoSaveConfig();
}

void MainWindow::BuildDefaultLayout(unsigned int dockspaceId) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, viewport->WorkSize);
    ImGui::DockBuilderDockWindow(kRecipesWindow, dockspaceId);
    ImGui::DockBuilderFinish(dockspaceId);
}

void MainWindow::DrawToolbar() {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float padY = style.FramePadding.y + 4.0f;
    const float height = ImGui::GetFrameHeight() + padY * 2.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(style.WindowPadding.x, padY));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_TitleBg));
    const bool open = ImGui::BeginViewportSideBar("##toolbar", ImGui::GetMainViewport(), ImGuiDir_Up, height,
                                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    if (!open) {
        ImGui::End();
        return;
    }

    // Title, vertically centred against the frame-height widgets.
    ui::PushBold(1.15f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(kGold, "EQ Artisan");
    ui::PopBold();
    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 1.5f);

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, style.ItemSpacing.y));
    if (ui::ToggleButton("Crafting mode", Crafting())) {
        cfg_.appMode = AppMode::Crafting;
    }
    ImGui::SetItemTooltip("General crafting: pick any recipe, known or not, set how many to make, and get the\n"
                          "shopping list and crafting guide for that amount. Each mode keeps its own queue.");
    ImGui::SameLine();
    if (ui::ToggleButton("AP mode", !Crafting())) {
        cfg_.appMode = AppMode::Prize;
    }
    ImGui::SetItemTooltip("Artisan's Prize: find recipes you haven't made yet and learn them for skill points.");
    ImGui::PopStyleVar();
    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 1.5f);

    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Character");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 11.0f);
    if (ImGui::BeginCombo("##character", cfg_.character.empty() ? "Select..." : cfg_.character.c_str())) {
        for (const auto& name : characters_) {
            if (ImGui::Selectable(name.c_str(), name == cfg_.character) && name != cfg_.character) {
                cfg_.SwitchCharacterProfile(name);
                ++skippedRevision_;
                LoadCharacter();
            }
        }
        if (characters_.empty()) {
            ImGui::TextDisabled("No dump files found. Set the EverQuest folder in Settings.");
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button(ui::WithIcon(Icon::Refresh, "Reload").c_str())) {
        RefreshCharacterList();
        LoadCharacter();
    }
    ImGui::SetItemTooltip("Re-read this character's recipe and inventory dumps.");
    ImGui::SameLine();
    ImGui::Checkbox("Auto-reload", &cfg_.autoReload);
    ImGui::SetItemTooltip("Check the dump files every 2 seconds and reload when EverQuest rewrites them.");
    ImGui::SameLine();
    if (ImGui::Checkbox("Watch log", &cfg_.watchLog)) {
        RestartLogWatcher();
    }
    if (ImGui::BeginItemTooltip()) {
        ImGui::TextUnformatted("Follow the EverQuest chat log (turn logging on in game with /log on).");
        ImGui::TextUnformatted("Recipes you learn are marked learned within a few seconds, without a new");
        ImGui::TextUnformatted("recipe dump, and each combine you make is counted in the Crafting Guide.");
        ImGui::TextUnformatted("Items you buy from merchants come off the shopping list straight away.");
        if (!sessionLearned_.empty()) {
            ImGui::TextColored(kGreen, "Learned from the log this session: %zu", sessionLearned_.size());
        }
        ImGui::EndTooltip();
    }

    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 1.5f);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 18.0f);
    ImGui::BeginGroup();
    if (focusSearch_) {
        ImGui::SetKeyboardFocusHere();
        focusSearch_ = false;
    }
    ImGui::SetNextItemAllowOverlap();
    const bool searchEdited =
        InputString("##search", ui::WithIcon(Icon::Search, "Search recipes or components").c_str(), searchDraft_);
    if (searchEdited) {
        searchDraftChangedAt_ = ImGui::GetTime();
    }
    const bool searchEnter = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Enter);
    const bool searchDeactivated = ImGui::IsItemDeactivated();
    const ImVec2 searchMin = ImGui::GetItemRectMin();
    const ImVec2 searchMax = ImGui::GetItemRectMax();
    ImGui::SetItemTooltip("Type a recipe, component, drop, or finished weapon, augment, or jewelry name.\n"
                          "Use a comma to match both words, ! to leave one out,\n"
                          "or OR to match either.");
    if (DrawSearchClearButton("##clearSearch", searchDraft_, searchMin, searchMax)) {
        cfg_.searchText.clear();
        focusSearch_ = true;
    } else if (searchDraft_ != cfg_.searchText &&
               (searchEnter || searchDeactivated || ImGui::GetTime() - searchDraftChangedAt_ >= 0.15)) {
        cfg_.searchText = searchDraft_;
    }
    ImGui::EndGroup();
    if (!Crafting()) {
        ImGui::SameLine();
        int bookCount = 0;
        for (const MissingBook& b : missingBooks_) {
            bookCount += !missingBooksPrizeOnly_ || b.prizeRecipes > 0 ? 1 : 0;
        }
        if (ui::BadgeButton(ui::WithIcon(Icon::Library, "Missing books").c_str(), bookCount, MissingBooksPulsing())) {
            missingBooksOpen_ = !missingBooksOpen_;
            missingBooksSeen_ = true;
        }
        if (bookCount > 0) {
            ImGui::SetItemTooltip("You're missing %d recipe book%s that teach recipes you haven't learned.\n"
                                  "Click to see them and where to buy them.",
                                  bookCount, bookCount == 1 ? "" : "s");
        } else {
            ImGui::SetItemTooltip("You have every recipe book you need.");
        }
    }

    // Settings, right-aligned.
    const std::string settingsLabel = ui::WithIcon(Icon::Settings, "Settings");
    const float settingsWidth = ImGui::CalcTextSize(settingsLabel.c_str()).x + style.FramePadding.x * 2.0f;
    SameLineRightAligned(settingsWidth);
    if (ui::TintedButton(settingsLabel.c_str(), kGold)) {
        ImGui::OpenPopup("settings");
    }
    ImGui::SetItemTooltip("EverQuest folder, class and race, storage and shopping options.");
    DrawSettingsPopup();
    ImGui::End();
}

void MainWindow::DrawSetupBanner() {
    if (characterLoaded_) {
        return;
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const float wrapWidth = ImGui::GetMainViewport()->WorkSize.x - style.WindowPadding.x * 2.0f;
    const char* line1 = "Get started";
    const char* line2 = nullptr;
    if (cfg_.eqDirectory.empty() || characters_.empty()) {
        line2 = "Open Settings, choose your EverQuest folder, then in game run /outputfile recipes all and "
                "/outputfile inventory. Pick your character from the Character box after the files appear.";
    } else {
        line2 = "Pick your character from the Character box on the toolbar.";
    }
    const float textHeight = ImGui::CalcTextSize(line2, nullptr, false, wrapWidth).y;
    const float height = ImGui::GetTextLineHeight() + textHeight + ImGui::GetFrameHeight() + style.ItemSpacing.y +
                         style.WindowPadding.y * 2.0f + 8.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(style.WindowPadding.x, 8.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_TitleBg));
    const bool open = ImGui::BeginViewportSideBar("##setup", ImGui::GetMainViewport(), ImGuiDir_Up, height,
                                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    if (open) {
        ImGui::TextColored(kGold, "%s", line1);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextWrapped("%s", line2);
        ImGui::PopTextWrapPos();
        if (ImGui::SmallButton("Copy /outputfile recipes all")) {
            ImGui::SetClipboardText("/outputfile recipes all");
            SetStatus("Copied /outputfile recipes all");
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Copy /outputfile inventory")) {
            ImGui::SetClipboardText("/outputfile inventory");
            SetStatus("Copied /outputfile inventory");
        }
    }
    ImGui::End();
}

void MainWindow::DrawStatusBar() {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float height = ImGui::GetTextLineHeight() + 12.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(style.WindowPadding.x, 6.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_TitleBg));
    const bool open = ImGui::BeginViewportSideBar("##statusbar", ImGui::GetMainViewport(), ImGuiDir_Down, height,
                                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    if (open) {
        ImGui::TextDisabled("%s", status_.c_str());

        std::string info = lastReload_.empty() ? std::string() : "Last load " + lastReload_ + "   |   ";
        info += std::to_string(catalog_.recipes.size()) + " recipes   |   " +
                std::to_string(catalog_.vendors.size()) + " vendors";
        SameLineRightAligned(ImGui::CalcTextSize(info.c_str()).x);
        ImGui::TextDisabled("%s", info.c_str());
    }
    ImGui::End();
}

void MainWindow::DrawEdgePanel(const char* id, const char* title, int dirValue, bool& open, float& shown,
                               float& size, void (MainWindow::*body)()) {
    const ImGuiDir dir = static_cast<ImGuiDir>(dirValue);
    const bool horizontal = dir == ImGuiDir_Down || dir == ImGuiDir_Up; // Size is a height.
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImGuiStyle& style = ImGui::GetStyle();
    const float font = ImGui::GetFontSize();

    const float viewportExtent = horizontal ? viewport->Size.y : viewport->Size.x;
    if (size <= 0.0f) {
        size = viewportExtent * (horizontal ? 0.38f : dir == ImGuiDir_Left ? 0.18f : 0.27f);
    }
    const float minSize = font * (horizontal ? 8.0f : 14.0f);
    const float maxSize = std::max(minSize, viewportExtent * (horizontal ? 0.7f : 0.45f));
    size = std::clamp(size, minSize, maxSize);

    // Ease toward the target at the same speed whatever the frame rate.
    const float target = open ? 1.0f : 0.0f;
    const float dt = std::min(ImGui::GetIO().DeltaTime, 0.05f);
    shown += (target - shown) * std::min(1.0f, dt * 12.0f);
    if (std::abs(target - shown) < 0.002f) {
        shown = target;
    }

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoSavedSettings;
    char name[64];

    // The tab on the window edge.
    const float tab = horizontal ? ImGui::GetFrameHeight() : font * 1.6f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_TitleBg));
    std::snprintf(name, sizeof(name), "##%sTab", id);
    if (ImGui::BeginViewportSideBar(name, viewport, dir, tab, flags)) {
        const ImVec2 pos = ImGui::GetWindowPos();
        const ImVec2 area = ImGui::GetWindowSize();
        ImGui::SetCursorScreenPos(pos);
        if (ImGui::InvisibleButton("toggle", area)) {
            open = !open;
        }
        const bool hovered = ImGui::IsItemHovered();
        ImGui::SetItemTooltip("%s %s", open ? "Hide" : "Show", title);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (hovered) {
            draw->AddRectFilled(pos, ImVec2(pos.x + area.x, pos.y + area.y), ImGui::GetColorU32(ImGuiCol_HeaderHovered));
        }
        const ImU32 color = ImGui::GetColorU32(hovered ? ImGuiCol_Text : ImGuiCol_TextDisabled);
        // The arrow points the way the panel moves on click.
        const ImGuiDir arrow = open ? dir : OppositeDir(dir);
        const float arrowSize = font * 0.7f;
        const ImVec2 text = ImGui::CalcTextSize(title);
        if (horizontal) {
            const float width = arrowSize + style.ItemInnerSpacing.x + text.x;
            const float x = pos.x + (area.x - width) * 0.5f;
            ImGui::RenderArrow(draw, ImVec2(x, pos.y + (area.y - arrowSize) * 0.5f), color, arrow, 0.7f);
            draw->AddText(ImVec2(x + arrowSize + style.ItemInnerSpacing.x, pos.y + (area.y - text.y) * 0.5f), color,
                          title);
        } else {
            const float top = pos.y + font * 0.6f;
            ImGui::RenderArrow(draw, ImVec2(pos.x + (area.x - arrowSize) * 0.5f, top), color, arrow, 0.7f);
            AddVerticalText(draw, ImVec2(pos.x + area.x * 0.5f, top + arrowSize + font * 0.6f + text.x * 0.5f), color,
                            title);
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();

    // The panel, slid in by `shown`. Its content keeps full size and is clipped, so it
    // glides toward the edge instead of squashing.
    const float extent = std::floor(size * shown);
    if (extent < 1.0f) {
        ImGui::PopStyleVar(2);
        return;
    }
    std::snprintf(name, sizeof(name), "##%sPanel", id);
    const bool visible = ImGui::BeginViewportSideBar(name, viewport, dir, extent, flags);
    ImGui::PopStyleVar(2);
    if (visible) {
        const ImVec2 pos = ImGui::GetWindowPos();
        const ImVec2 area = ImGui::GetWindowSize();
        const float grip = std::max(4.0f, font * 0.3f);
        ImVec2 gripPos = pos;
        ImVec2 gripSize = horizontal ? ImVec2(area.x, grip) : ImVec2(grip, area.y);
        ImVec2 bodyPos = horizontal ? ImVec2(pos.x, pos.y + grip) : ImVec2(pos.x + grip, pos.y);
        const ImVec2 bodySize = horizontal ? ImVec2(area.x, size - grip) : ImVec2(size - grip, area.y);
        if (dir == ImGuiDir_Left) {
            gripPos = ImVec2(pos.x + extent - grip, pos.y);
            bodyPos = ImVec2(pos.x + extent - size, pos.y);
        }

        ImGui::SetCursorScreenPos(bodyPos);
        if (ImGui::BeginChild("body", bodySize, ImGuiChildFlags_AlwaysUseWindowPadding)) {
            ui::Heading(title);
            (this->*body)();
        }
        ImGui::EndChild();

        ImGui::SetCursorScreenPos(gripPos);
        ImGui::InvisibleButton("resize", gripSize);
        const bool gripHot = ImGui::IsItemHovered() || ImGui::IsItemActive();
        if (gripHot) {
            ImGui::SetMouseCursor(horizontal ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_ResizeEW);
        }
        if (ImGui::IsItemActive() && shown >= 1.0f) {
            const ImVec2 delta = ImGui::GetIO().MouseDelta;
            size += dir == ImGuiDir_Left ? delta.x : dir == ImGuiDir_Right ? -delta.x : -delta.y;
            size = std::clamp(size, minSize, maxSize);
        }
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (gripHot) {
            draw->AddRectFilled(gripPos, ImVec2(gripPos.x + gripSize.x, gripPos.y + gripSize.y),
                                ImGui::GetColorU32(ImGui::IsItemActive() ? ImGuiCol_SeparatorActive
                                                                         : ImGuiCol_SeparatorHovered));
        } else {
            // A hairline on the edge that touches the recipes area.
            const float lineX = dir == ImGuiDir_Left ? gripPos.x + gripSize.x - 1.0f : gripPos.x;
            const ImVec2 a = horizontal ? ImVec2(gripPos.x, gripPos.y) : ImVec2(lineX, gripPos.y);
            const ImVec2 b = horizontal ? ImVec2(gripPos.x + gripSize.x, gripPos.y + 1.0f)
                                        : ImVec2(lineX + 1.0f, gripPos.y + gripSize.y);
            draw->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_Border));
        }
    }
    ImGui::End();
}

} // namespace eq
