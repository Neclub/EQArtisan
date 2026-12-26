#include "core/UpdateChecker.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <winhttp.h>
#endif

namespace eq {

namespace fs = std::filesystem;

namespace {

constexpr size_t kMaxReleaseJson = 4 * 1024 * 1024;

std::vector<long> VersionParts(const std::string& text) {
    std::vector<long> parts;
    size_t i = 0;
    if (i < text.size() && (text[i] == 'v' || text[i] == 'V')) {
        ++i;
    }
    while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) {
        long value = 0;
        while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) {
            if (value < 100000000) {
                value = value * 10 + (text[i] - '0');
            }
            ++i;
        }
        parts.push_back(value);
        if (i < text.size() && text[i] == '.') {
            ++i;
        } else {
            break;
        }
    }
    return parts;
}

bool EndsWithNoCase(const std::string& text, const std::string& suffix) {
    if (text.size() < suffix.size()) {
        return false;
    }
    for (size_t i = 0; i < suffix.size(); ++i) {
        const auto a = static_cast<unsigned char>(text[text.size() - suffix.size() + i]);
        const auto b = static_cast<unsigned char>(suffix[i]);
        if (std::tolower(a) != std::tolower(b)) {
            return false;
        }
    }
    return true;
}

std::string JsonText(const nlohmann::json& object, const char* key) {
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

std::string LowerAscii(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

bool HostIsTrusted(const std::string& host) {
    const std::string lower = LowerAscii(host);
    if (lower == "github.com" || lower == "api.github.com") {
        return true;
    }
    constexpr const char* kSuffix = ".githubusercontent.com";
    return lower.size() > std::char_traits<char>::length(kSuffix) &&
           lower.compare(lower.size() - std::char_traits<char>::length(kSuffix),
                         std::char_traits<char>::length(kSuffix), kSuffix) == 0;
}

// "sha256:<64 hex digits>" as lowercase hex; empty for any other algorithm or a malformed value.
std::string Sha256FromDigest(const std::string& digest) {
    const std::string prefix = "sha256:";
    if (digest.size() != prefix.size() + 64) {
        return {};
    }
    std::string hex;
    for (size_t i = 0; i < digest.size(); ++i) {
        const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(digest[i])));
        if (i < prefix.size()) {
            if (c != prefix[i]) {
                return {};
            }
        } else if (std::isxdigit(static_cast<unsigned char>(c))) {
            hex += c;
        } else {
            return {};
        }
    }
    return hex;
}

// Receives each chunk of the response body plus the total size (0 if unknown).
// Returning false stops the transfer.
using BodySink = std::function<bool(const char* data, size_t size, std::uint64_t total)>;

#ifdef _WIN32
std::wstring Widen(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

struct InternetHandle {
    HINTERNET handle = nullptr;
    explicit InternetHandle(HINTERNET h) : handle(h) {}
    InternetHandle(const InternetHandle&) = delete;
    InternetHandle& operator=(const InternetHandle&) = delete;
    ~InternetHandle() {
        if (handle) {
            WinHttpCloseHandle(handle);
        }
    }
};

std::string NetworkError(const char* what) {
    const DWORD code = GetLastError();
    switch (code) {
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
    case ERROR_WINHTTP_CANNOT_CONNECT: return "Could not reach GitHub. Check your internet connection.";
    case ERROR_WINHTTP_TIMEOUT: return "GitHub took too long to answer.";
    default: return std::string(what) + " failed (Windows error " + std::to_string(code) + ").";
    }
}

std::string Narrow(const std::wstring& text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr,
                                         nullptr);
    std::string narrow(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), narrow.data(), size, nullptr, nullptr);
    return narrow;
}

std::string ResolveRedirect(const std::string& current, const std::string& location) {
    if (location.size() >= 8 && LowerAscii(location.substr(0, 8)) == "https://") {
        return location;
    }
    if (location.size() >= 7 && LowerAscii(location.substr(0, 7)) == "http://") {
        return {};
    }
    const auto schemeEnd = current.find("://");
    if (schemeEnd == std::string::npos) {
        return {};
    }
    const auto hostStart = schemeEnd + 3;
    const auto pathStart = current.find('/', hostStart);
    const std::string origin = pathStart == std::string::npos ? current : current.substr(0, pathStart);
    if (!location.empty() && location[0] == '/') {
        return origin + location;
    }
    const auto slash = current.rfind('/');
    if (slash == std::string::npos || slash < hostStart) {
        return origin + "/" + location;
    }
    return current.substr(0, slash + 1) + location;
}

// HTTPS GET. Redirects are followed only to trusted GitHub hosts. `status` is the final HTTP status code.
bool HttpGet(const std::string& startUrl, const wchar_t* accept, const BodySink& sink, int& status, std::string& error) {
    status = 0;
    std::string url = startUrl;
    for (int hop = 0; hop < 8; ++hop) {
        if (!IsTrustedUpdateUrl(url)) {
            error = "The download address is not a GitHub HTTPS link.";
            return false;
        }
        const std::wstring wideUrl = Widen(url);
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        parts.dwHostNameLength = static_cast<DWORD>(-1);
        parts.dwUrlPathLength = static_cast<DWORD>(-1);
        parts.dwExtraInfoLength = static_cast<DWORD>(-1);
        if (!WinHttpCrackUrl(wideUrl.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) {
            error = "Bad download address: " + url;
            return false;
        }
        const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
        std::wstring object(parts.lpszUrlPath, parts.dwUrlPathLength);
        if (parts.lpszExtraInfo) {
            object.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
        }

        InternetHandle session(WinHttpOpen(L"EQArtisan", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                           WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
        if (!session.handle) {
            error = NetworkError("Starting the connection");
            return false;
        }
        WinHttpSetTimeouts(session.handle, 10000, 10000, 15000, 30000);
        DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(session.handle, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));
        InternetHandle connection(WinHttpConnect(session.handle, host.c_str(), parts.nPort, 0));
        if (!connection.handle) {
            error = NetworkError("Connecting");
            return false;
        }
        InternetHandle request(WinHttpOpenRequest(connection.handle, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                  WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
        if (!request.handle) {
            error = NetworkError("Opening the request");
            return false;
        }
        const std::wstring headers = std::wstring(L"Accept: ") + accept + L"\r\n";
        if (!WinHttpSendRequest(request.handle, headers.c_str(), static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0, 0,
                                0) ||
            !WinHttpReceiveResponse(request.handle, nullptr)) {
            error = NetworkError("Contacting GitHub");
            return false;
        }

        DWORD code = 0;
        DWORD size = sizeof(code);
        WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
        status = static_cast<int>(code);
        if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
            DWORD locationBytes = 0;
            WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, nullptr,
                                &locationBytes, WINHTTP_NO_HEADER_INDEX);
            if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || locationBytes < sizeof(wchar_t)) {
                error = "GitHub sent a redirect the app could not follow.";
                return false;
            }
            std::wstring location(locationBytes / sizeof(wchar_t), L'\0');
            if (!WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, location.data(),
                                     &locationBytes, WINHTTP_NO_HEADER_INDEX)) {
                error = "GitHub sent a redirect the app could not follow.";
                return false;
            }
            if (!location.empty() && location.back() == L'\0') {
                location.pop_back();
            }
            url = ResolveRedirect(url, Narrow(location));
            if (url.empty()) {
                error = "GitHub redirected the download to an address that is not HTTPS.";
                return false;
            }
            continue;
        }
        if (code != 200) {
            error = "GitHub answered with HTTP " + std::to_string(code) + ".";
            return false;
        }
        DWORD length = 0;
        size = sizeof(length);
        std::uint64_t total = 0;
        if (WinHttpQueryHeaders(request.handle, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &length, &size, WINHTTP_NO_HEADER_INDEX)) {
            total = length;
        }

        std::vector<char> buffer(64 * 1024);
        for (;;) {
            DWORD read = 0;
            if (!WinHttpReadData(request.handle, buffer.data(), static_cast<DWORD>(buffer.size()), &read)) {
                error = NetworkError("Downloading");
                return false;
            }
            if (read == 0) {
                return true;
            }
            if (!sink(buffer.data(), read, total)) {
                error = "Stopped.";
                return false;
            }
        }
    }
    error = "GitHub redirected the download too many times.";
    return false;
}
#else
bool HttpGet(const std::string&, const wchar_t*, const BodySink&, int& status, std::string& error) {
    status = 0;
    error = "Update checks are only available on Windows.";
    return false;
}
#endif

} // namespace

bool IsTrustedUpdateUrl(const std::string& url) {
    const std::string lower = LowerAscii(url);
    constexpr const char* kPrefix = "https://";
    if (lower.size() <= std::char_traits<char>::length(kPrefix) ||
        lower.compare(0, std::char_traits<char>::length(kPrefix), kPrefix) != 0) {
        return false;
    }
    const size_t hostStart = std::char_traits<char>::length(kPrefix);
    if (lower.find('@', hostStart) != std::string::npos &&
        (lower.find('/', hostStart) == std::string::npos || lower.find('@', hostStart) < lower.find('/', hostStart))) {
        return false;
    }
    size_t hostEnd = lower.find_first_of("/?#", hostStart);
    if (hostEnd == std::string::npos) {
        hostEnd = lower.size();
    }
    std::string host = lower.substr(hostStart, hostEnd - hostStart);
    const size_t colon = host.find(':');
    if (colon != std::string::npos) {
        if (host.substr(colon) != ":443") {
            return false;
        }
        host.resize(colon);
    }
    return HostIsTrusted(host);
}

bool IsNewerVersion(const std::string& candidate, const std::string& current) {
    std::vector<long> a = VersionParts(candidate);
    std::vector<long> b = VersionParts(current);
    if (a.empty()) {
        return false;
    }
    const size_t count = std::max(a.size(), b.size());
    a.resize(count, 0);
    b.resize(count, 0);
    return a > b;
}

std::optional<ReleaseInfo> ParseLatestRelease(const std::string& json) {
    const nlohmann::json j = nlohmann::json::parse(json, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        return std::nullopt;
    }
    const std::string tag = JsonText(j, "tag_name");
    if (VersionParts(tag).empty()) {
        return std::nullopt;
    }
    ReleaseInfo release;
    release.version = (tag[0] == 'v' || tag[0] == 'V') ? tag.substr(1) : tag;
    release.notes = JsonText(j, "body");
    release.pageUrl = JsonText(j, "html_url");
    if (!IsTrustedUpdateUrl(release.pageUrl)) {
        release.pageUrl.clear();
    }
    if (const auto assets = j.find("assets"); assets != j.end() && assets->is_array()) {
        for (const auto& asset : *assets) {
            if (!asset.is_object()) {
                continue;
            }
            const std::string name = JsonText(asset, "name");
            const std::string url = JsonText(asset, "browser_download_url");
            if (EndsWithNoCase(name, ".msi") && IsTrustedUpdateUrl(url)) {
                release.installerName = fs::path(name).filename().string();
                release.installerUrl = url;
                release.installerSha256 = Sha256FromDigest(JsonText(asset, "digest"));
                break;
            }
        }
    }
    return release;
}

std::string Sha256FileHex(const fs::path& file) {
#ifdef _WIN32
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return {};
    }
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0))) {
        return {};
    }
    std::string result;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCRYPT_SUCCESS(BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0))) {
        std::vector<char> buffer(64 * 1024);
        bool ok = true;
        while (ok && in) {
            in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            const std::streamsize got = in.gcount();
            if (got > 0) {
                ok = BCRYPT_SUCCESS(
                    BCryptHashData(hash, reinterpret_cast<PUCHAR>(buffer.data()), static_cast<ULONG>(got), 0));
            }
        }
        unsigned char digest[32];
        if (ok && !in.bad() && BCRYPT_SUCCESS(BCryptFinishHash(hash, digest, sizeof(digest), 0))) {
            constexpr const char* kHex = "0123456789abcdef";
            for (const unsigned char b : digest) {
                result += kHex[b >> 4];
                result += kHex[b & 0x0F];
            }
        }
        BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return result;
#else
    (void)file;
    return {};
#endif
}

bool InstallerDigestMatches(const ReleaseInfo& release, const fs::path& file) {
    if (release.installerSha256.empty()) {
        return false;
    }
    return Sha256FileHex(file) == release.installerSha256;
}

UpdateChecker::~UpdateChecker() {
    cancel_ = true;
    Join();
}

void UpdateChecker::Join() {
    if (worker_.joinable()) {
        worker_.join();
    }
}

bool UpdateChecker::Busy() const {
    const State s = state_;
    return s == State::Checking || s == State::Downloading;
}

ReleaseInfo UpdateChecker::Release() const {
    std::lock_guard lock(mutex_);
    return release_;
}

std::string UpdateChecker::Error() const {
    std::lock_guard lock(mutex_);
    return error_;
}

fs::path UpdateChecker::InstallerPath() const {
    std::lock_guard lock(mutex_);
    return installerPath_;
}

void UpdateChecker::SetWakeCallback(std::function<void()> callback) {
    std::lock_guard lock(mutex_);
    wake_ = std::move(callback);
}

void UpdateChecker::Wake() const {
    std::function<void()> cb;
    {
        std::lock_guard lock(mutex_);
        cb = wake_;
    }
    if (cb) {
        cb();
    }
}

void UpdateChecker::Fail(State state, const std::string& error) {
    {
        std::lock_guard lock(mutex_);
        error_ = error;
    }
    state_ = state;
    Wake();
}

void UpdateChecker::StartCheck(const std::string& currentVersion) {
    if (Busy()) {
        return;
    }
    Join();
    cancel_ = false;
    state_ = State::Checking;
    worker_ = std::thread([this, currentVersion] {
        const std::string url = std::string("https://api.github.com/repos/") + kUpdateRepo + "/releases/latest";
        std::string body;
        int status = 0;
        std::string error;
        const bool ok = HttpGet(
            url, L"application/vnd.github+json",
            [&](const char* data, size_t size, std::uint64_t) {
                body.append(data, size);
                return !cancel_ && body.size() <= kMaxReleaseJson;
            },
            status, error);
        if (!ok) {
            if (status == 404) {
                // No release has been published yet.
                state_ = State::UpToDate;
                Wake();
            } else {
                Fail(State::CheckFailed, error);
            }
            return;
        }
        const std::optional<ReleaseInfo> release = ParseLatestRelease(body);
        if (!release) {
            Fail(State::CheckFailed, "GitHub sent a reply the app could not read.");
            return;
        }
        const bool newer = IsNewerVersion(release->version, currentVersion);
        {
            std::lock_guard lock(mutex_);
            release_ = *release;
            error_.clear();
        }
        state_ = newer ? State::UpdateAvailable : State::UpToDate;
        Wake();
    });
}

void UpdateChecker::StartDownload(const fs::path& dir) {
    if (Busy()) {
        return;
    }
    const ReleaseInfo release = Release();
    if (release.installerUrl.empty()) {
        Fail(State::DownloadFailed, "This release has no installer attached.");
        return;
    }
    if (!IsTrustedUpdateUrl(release.installerUrl)) {
        Fail(State::DownloadFailed, "The installer address is not a GitHub HTTPS link.");
        return;
    }
    if (release.installerSha256.empty()) {
        Fail(State::DownloadFailed, "This release has no SHA-256 fingerprint, so the installer was not downloaded.");
        return;
    }
    Join();
    cancel_ = false;
    progress_ = 0.0f;
    state_ = State::Downloading;
    worker_ = std::thread([this, release, dir] {
        std::error_code ec;
        fs::create_directories(dir, ec);
        const fs::path target = dir / fs::path(release.installerName).filename();
        fs::path partial = target;
        partial += ".part";

        int status = 0;
        std::string error;
        bool ok = false;
        {
            std::ofstream out(partial, std::ios::binary | std::ios::trunc);
            if (!out) {
                Fail(State::DownloadFailed, "Could not write " + partial.string());
                return;
            }
            std::uint64_t done = 0;
            ok = HttpGet(
                release.installerUrl, L"application/octet-stream",
                [&](const char* data, size_t size, std::uint64_t total) {
                    out.write(data, static_cast<std::streamsize>(size));
                    done += size;
                    progress_ = total > 0 ? static_cast<float>(static_cast<double>(done) / static_cast<double>(total))
                                          : -1.0f;
                    return !cancel_ && static_cast<bool>(out);
                },
                status, error);
            out.close();
            if (ok && !out) {
                ok = false;
                error = "Could not finish writing " + partial.string();
            }
        }
        if (!ok) {
            fs::remove(partial, ec);
            if (cancel_) {
                state_ = State::UpdateAvailable;
                Wake();
            } else {
                Fail(State::DownloadFailed, error);
            }
            return;
        }
        if (!InstallerDigestMatches(release, partial)) {
            fs::remove(partial, ec);
            Fail(State::DownloadFailed, "The download was damaged or changed on the way, so it was not installed. "
                                        "Try again, or download it from the release page.");
            return;
        }
        fs::remove(target, ec);
        fs::rename(partial, target, ec);
        if (ec) {
            Fail(State::DownloadFailed, "Could not save " + target.string() + ": " + ec.message());
            return;
        }
        {
            std::lock_guard lock(mutex_);
            installerPath_ = target;
        }
        progress_ = 1.0f;
        state_ = State::Downloaded;
        Wake();
    });
}

void UpdateChecker::CancelDownload() {
    cancel_ = true;
}

bool LaunchInstaller(const fs::path& msi) {
#ifdef _WIN32
    const std::wstring params = L"/i \"" + msi.wstring() + L"\"";
    const HINSTANCE result = ShellExecuteW(nullptr, L"open", L"msiexec.exe", params.c_str(), nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(result) > 32;
#else
    (void)msi;
    return false;
#endif
}

} // namespace eq
