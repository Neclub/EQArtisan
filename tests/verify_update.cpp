// Checks version comparison and GitHub release parsing used by the update check.
// Pass --live to also ask GitHub for the latest release over the network.

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#include "core/UpdateChecker.hpp"

namespace {

int failures = 0;

void Check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) {
        ++failures;
    }
}

const char* StateName(eq::UpdateChecker::State s) {
    using S = eq::UpdateChecker::State;
    switch (s) {
    case S::Idle: return "Idle";
    case S::Checking: return "Checking";
    case S::UpToDate: return "UpToDate";
    case S::UpdateAvailable: return "UpdateAvailable";
    case S::CheckFailed: return "CheckFailed";
    case S::Downloading: return "Downloading";
    case S::Downloaded: return "Downloaded";
    case S::DownloadFailed: return "DownloadFailed";
    }
    return "?";
}

} // namespace

int main(int argc, char** argv) {
    using eq::IsNewerVersion;
    Check(IsNewerVersion("v0.2.0", "0.1.0"), "v0.2.0 is newer than 0.1.0");
    Check(IsNewerVersion("0.1.1", "0.1.0"), "0.1.1 is newer than 0.1.0");
    Check(IsNewerVersion("0.10.0", "0.9.0"), "0.10.0 is newer than 0.9.0 (numeric, not text)");
    Check(IsNewerVersion("1.0", "0.9.9"), "1.0 is newer than 0.9.9");
    Check(!IsNewerVersion("v0.1.0", "0.1.0"), "same version is not newer");
    Check(!IsNewerVersion("0.1", "0.1.0"), "0.1 equals 0.1.0");
    Check(!IsNewerVersion("0.0.9", "0.1.0"), "older version is not newer");
    Check(!IsNewerVersion("latest", "0.1.0"), "a tag without numbers is ignored");
    Check(!IsNewerVersion("v0.1.0-beta", "0.1.0"), "suffix after the numbers is ignored");

    const std::string json = R"({
        "tag_name": "v0.2.0",
        "html_url": "https://github.com/Neclub/EQArtisan/releases/tag/v0.2.0",
        "body": "Adds update checking.",
        "assets": [
            {"name": "notes.txt", "browser_download_url": "https://example.com/notes.txt"},
            {"name": "EQArtisan-0.2.0.MSI",
             "browser_download_url": "https://github.com/Neclub/EQArtisan/releases/download/v0.2.0/EQArtisan-0.2.0.MSI",
             "digest": "SHA256:BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD"}
        ]
    })";
    const auto release = eq::ParseLatestRelease(json);
    Check(release.has_value(), "release JSON parses");
    if (release) {
        Check(release->version == "0.2.0", "leading v is removed from the version");
        Check(release->notes == "Adds update checking.", "release notes are read");
        Check(release->installerName == "EQArtisan-0.2.0.MSI", "the .msi asset is found (any case)");
        Check(release->installerUrl ==
                  "https://github.com/Neclub/EQArtisan/releases/download/v0.2.0/EQArtisan-0.2.0.MSI",
              "the installer URL is read");
        Check(release->pageUrl == "https://github.com/Neclub/EQArtisan/releases/tag/v0.2.0",
              "the GitHub release page URL is kept");
        Check(release->installerSha256 == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
              "the installer's sha256 digest is read (any case)");
    }
    const auto noInstaller = eq::ParseLatestRelease(R"({"tag_name": "v0.3.0", "assets": []})");
    Check(noInstaller && noInstaller->installerUrl.empty(), "a release without an .msi has no installer URL");
    Check(!eq::ParseLatestRelease("not json"), "bad JSON is rejected");
    Check(!eq::ParseLatestRelease(R"({"message": "Not Found"})"), "a reply without a tag is rejected");
    const auto oddDigest = eq::ParseLatestRelease(R"({"tag_name": "v0.3.0", "assets": [
        {"name": "a.msi", "browser_download_url": "https://github.com/Neclub/EQArtisan/releases/download/v0.3.0/a.msi",
         "digest": "md5:abc"}]})");
    Check(oddDigest && oddDigest->installerSha256.empty(), "a digest that is not sha256 is ignored");
    const auto httpInstaller = eq::ParseLatestRelease(R"({"tag_name": "v0.3.0", "assets": [
        {"name": "a.msi", "browser_download_url": "http://github.com/Neclub/EQArtisan/releases/download/v0.3.0/a.msi",
         "digest": "sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"}]})");
    Check(httpInstaller && httpInstaller->installerUrl.empty(), "an HTTP installer URL is rejected");
    const auto foreignInstaller = eq::ParseLatestRelease(R"({"tag_name": "v0.3.0", "html_url": "https://example.com/rel",
        "assets": [{"name": "a.msi", "browser_download_url": "https://example.com/a.msi",
         "digest": "sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"}]})");
    Check(foreignInstaller && foreignInstaller->installerUrl.empty() && foreignInstaller->pageUrl.empty(),
          "a non-GitHub installer or release page URL is rejected");
    Check(eq::IsTrustedUpdateUrl("https://github.com/Neclub/EQArtisan/releases/download/v0.4.2/EQArtisan-0.4.2.msi"),
          "a GitHub HTTPS release URL is trusted");
    Check(eq::IsTrustedUpdateUrl("https://objects.githubusercontent.com/github-production-release-asset/file.msi"),
          "a GitHubusercontent HTTPS download URL is trusted");
    Check(!eq::IsTrustedUpdateUrl("https://example.com/a.msi"), "a non-GitHub HTTPS URL is not trusted");
    Check(!eq::IsTrustedUpdateUrl("http://github.com/Neclub/EQArtisan"), "an HTTP GitHub URL is not trusted");

    // Installer hash check.
    const auto hashFile = std::filesystem::temp_directory_path() / "eq_verify_update_hash.bin";
    {
        std::ofstream out(hashFile, std::ios::binary | std::ios::trunc);
        out << "abc";
    }
    Check(eq::Sha256FileHex(hashFile) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "SHA-256 of \"abc\" matches the standard test value");
    eq::ReleaseInfo signedRelease;
    signedRelease.installerSha256 = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    Check(eq::InstallerDigestMatches(signedRelease, hashFile), "an installer matching the digest is accepted");
    signedRelease.installerSha256[0] = 'c';
    Check(!eq::InstallerDigestMatches(signedRelease, hashFile), "an installer that differs from the digest is rejected");
    Check(!eq::InstallerDigestMatches(eq::ReleaseInfo{}, hashFile), "a release with no digest is rejected");
    std::filesystem::remove(hashFile);

    if (argc > 1 && std::string(argv[1]) == "--live") {
        eq::UpdateChecker checker;
        checker.StartCheck("0.0.1");
        while (checker.Busy()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        const auto state = checker.GetState();
        std::printf("LIVE  state=%s version=%s installer=%s error=%s\n", StateName(state),
                    checker.Release().version.c_str(), checker.Release().installerName.c_str(),
                    checker.Error().c_str());
        Check(state == eq::UpdateChecker::State::UpToDate || state == eq::UpdateChecker::State::UpdateAvailable,
              "live check reached GitHub");
    }

    std::printf("%s\n", failures == 0 ? "All update checks passed." : "Some update checks FAILED.");
    return failures == 0 ? 0 : 1;
}
