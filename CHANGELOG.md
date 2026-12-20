# Changelog

All notable changes to EQ Artisan's Prize Tracker are recorded here.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and the project uses [Semantic Versioning](https://semver.org/). While the
version starts with `0.`, anything may change between releases.

## [Unreleased]

## [0.2.1] - 2026-12-20

### Added

- Recipe book vendors can be clicked in the Missing Recipe Books window (and the
  "Buy these recipe books first" popup) to copy their `/waypoint` command. The window
  shows a confirmation line, and "Copy list" now includes each vendor's `/waypoint`.
- Locations for the four recipe book vendors the database lacked: Garik Nogflop,
  Useful Automated Vendor, a cultural tinkering historian and a tradeskill armor
  historian (from EQ Traders).

### Changed

- Blacksmithing, Pottery and Tailoring use an estimated front-loaded recipe curve for
  post-cap points instead of a flat recipes-per-point rate.

## [0.2.0] - 2026-12-19

First build that can update itself.

### Added

- Update check: on startup the app asks GitHub for the latest release. If it is newer,
  it offers to download the installer and install it (the app closes while the
  installer runs). Settings has a "Check for updates on startup" toggle and a
  "Check now" button.
- Update verification tool (`eq_verify_update`) covering version comparison, release
  JSON parsing, and live GitHub API checks.
- Project `README.md` and 15-page GitHub Wiki user guide.

## [0.1.0] - 2026-12-19

First packaged build.

### Added

- Windows installer (`package.bat` builds `dist\EQArtisansPrizeTracker-<version>.msi`).
  Installs per user to `%LocalAppData%\Programs\EQ Artisan's Prize Tracker` with
  Start Menu and Desktop shortcuts; no admin rights needed. Settings, layout and
  exports are kept across upgrades and uninstalls.
- Reads `/outputfile recipes all` and `/outputfile inventory` dumps for any character
  found in the EverQuest folder, and reloads them automatically when they change.
- Post-cap progress for every tradeskill (300-350, Fishing 200-250) and the
  420-point Artisan's Prize total. Alchemy, Poisonmaking and Tinkering only show
  for Shaman, Rogue and Gnome characters.
- Recipe filters: have materials, Plane of Knowledge vendors only, hide maxed
  skills, trivial range, expansion, recipe source, skipped and bugged recipes.
- Inventory options for bank, shared bank, depot and keyring, plus batch
  reservation so queued recipes don't double-count the same items.
- Direct and recursive sub-combine planning.
- Recipe queue with a vendor shopping list and cost totals, exportable to CSV.
- Bundled recipe database (`data\eq_tradeskills.db`) with a sample seed fallback.
