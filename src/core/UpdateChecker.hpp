#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace eq {

// GitHub repository that publishes the installer builds.
inline constexpr const char* kUpdateRepo = "Neclub/EQArtisan";

struct ReleaseInfo {
    std::string version;       // Tag without the leading "v", e.g. "0.2.0".
    std::string notes;         // Release description as written on GitHub.
    std::string pageUrl;       // The release page in a browser.
    std::string installerName; // e.g. "EQArtisan-0.2.0.msi". Empty if no .msi is attached.
    std::string installerUrl;
    // Lowercase hex SHA-256 from the asset's "digest" ("sha256:<hex>"). Empty if GitHub gave none.
    std::string installerSha256;
};

// True when `candidate` is a higher version than `current`. Both may start with "v";
// anything after the numbers (such as "-beta") is ignored.
bool IsNewerVersion(const std::string& candidate, const std::string& current);

// Reads the JSON returned by GitHub's "latest release" API.
std::optional<ReleaseInfo> ParseLatestRelease(const std::string& json);

// True for an HTTPS URL whose host is GitHub or a GitHubusercontent download host.
bool IsTrustedUpdateUrl(const std::string& url);

// SHA-256 of a file as lowercase hex, or an empty string if it could not be read (or off Windows).
std::string Sha256FileHex(const std::filesystem::path& file);

// True when the release publishes a SHA-256 for its installer and `file` matches it.
bool InstallerDigestMatches(const ReleaseInfo& release, const std::filesystem::path& file);

// Checks GitHub for a newer release and downloads its installer, each on a
// background thread so the UI keeps running. Poll State() every frame.
class UpdateChecker {
public:
    enum class State {
        Idle,
        Checking,
        UpToDate,
        UpdateAvailable,
        CheckFailed,
        Downloading,
        Downloaded,
        DownloadFailed,
    };

    UpdateChecker() = default;
    UpdateChecker(const UpdateChecker&) = delete;
    UpdateChecker& operator=(const UpdateChecker&) = delete;
    ~UpdateChecker();

    // Optional hook called from the worker thread when a check or download finishes,
    // so a sleeping UI loop can wake up immediately.
    void SetWakeCallback(std::function<void()> callback);

    // Ignored while a check or download is already running.
    void StartCheck(const std::string& currentVersion);
    // Downloads the installer of the release found by the last check into `dir`.
    void StartDownload(const std::filesystem::path& dir);
    void CancelDownload();

    State GetState() const { return state_; }
    bool Busy() const;
    ReleaseInfo Release() const;
    std::string Error() const;
    std::filesystem::path InstallerPath() const;
    // Download progress from 0 to 1, or a negative value when the size is unknown.
    float Progress() const { return progress_; }

private:
    void Join();
    void Fail(State state, const std::string& error);
    void Wake() const;

    std::thread worker_;
    mutable std::mutex mutex_;
    std::function<void()> wake_;
    std::atomic<State> state_{State::Idle};
    std::atomic<float> progress_{0.0f};
    std::atomic<bool> cancel_{false};
    ReleaseInfo release_;
    std::string error_;
    std::filesystem::path installerPath_;
};

// Starts the Windows installer on `msi`. Returns false if it could not be started.
bool LaunchInstaller(const std::filesystem::path& msi);

} // namespace eq
