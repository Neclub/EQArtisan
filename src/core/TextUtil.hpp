#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace eq {

inline std::string Trim(std::string_view text) {
    size_t start = 0;
    size_t end = text.size();
    while (start < end && std::isspace(static_cast<unsigned char>(text[start]))) {
        ++start;
    }
    while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1]))) {
        --end;
    }
    return std::string(text.substr(start, end - start));
}

inline std::string ToLower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// Lower-case, trimmed, single-spaced name. EverQuest uses both ` and ' for
// apostrophes, so both are folded to '.
inline std::string NormalizeName(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    bool lastWasSpace = true;
    for (char raw : text) {
        unsigned char c = static_cast<unsigned char>(raw);
        if (c == '`') {
            c = '\'';
        }
        if (std::isspace(c)) {
            if (!lastWasSpace) {
                out += ' ';
                lastWasSpace = true;
            }
            continue;
        }
        out += static_cast<char>(std::tolower(c));
        lastWasSpace = false;
    }
    if (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

inline std::vector<std::string> SplitTabs(std::string_view line) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (true) {
        const size_t tab = line.find('\t', start);
        if (tab == std::string_view::npos) {
            parts.emplace_back(line.substr(start));
            break;
        }
        parts.emplace_back(line.substr(start, tab - start));
        start = tab + 1;
    }
    for (auto& part : parts) {
        if (!part.empty() && part.back() == '\r') {
            part.pop_back();
        }
    }
    return parts;
}

// Parses a whole-number field. Returns fallback when the text is not a number.
inline int ParseIntOr(std::string_view text, int fallback) {
    const std::string trimmed = Trim(text);
    if (trimmed.empty()) {
        return fallback;
    }
    size_t i = 0;
    bool negative = false;
    if (trimmed[0] == '-' || trimmed[0] == '+') {
        negative = trimmed[0] == '-';
        i = 1;
    }
    if (i >= trimmed.size()) {
        return fallback;
    }
    long long value = 0;
    for (; i < trimmed.size(); ++i) {
        const char c = trimmed[i];
        if (c < '0' || c > '9') {
            return fallback;
        }
        value = value * 10 + (c - '0');
        if (value > 2147483647LL) {
            return fallback;
        }
    }
    return static_cast<int>(negative ? -value : value);
}

inline bool ContainsCaseInsensitive(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) {
        return true;
    }
    const std::string h = ToLower(haystack);
    const std::string n = ToLower(needle);
    return h.find(n) != std::string::npos;
}

// Allakhazam uses its own item IDs rather than EverQuest's in-game item IDs,
// so item links go to ZAM's search page by name.
inline std::string ZamItemSearchUrl(std::string_view itemName) {
    constexpr char kHex[] = "0123456789ABCDEF";
    const std::string trimmed = Trim(itemName);
    std::string url = "https://everquest.allakhazam.com/search.html?q=";
    url.reserve(url.size() + trimmed.size() * 3);
    for (char raw : trimmed) {
        unsigned char c = static_cast<unsigned char>(raw == '`' ? '\'' : raw);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
            c == '.' || c == '~') {
            url += static_cast<char>(c);
        } else if (c == ' ') {
            url += '+';
        } else {
            url += '%';
            url += kHex[(c >> 4) & 0x0F];
            url += kHex[c & 0x0F];
        }
    }
    return url;
}

} // namespace eq
