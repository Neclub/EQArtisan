#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace eq {

// True when `name` is a single file-name component (no folders or wildcards).
// Used for "Name_server" dump prefixes so a hand-edited settings file cannot
// point the app at a path outside the EverQuest folder.
inline bool IsSafeCharacterName(std::string_view name) {
    if (name.empty() || name == "." || name == "..") {
        return false;
    }
    for (char raw : name) {
        const unsigned char c = static_cast<unsigned char>(raw);
        if (c < 32 || c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' ||
            c == '?' || c == '*') {
            return false;
        }
    }
    return true;
}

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
    if (needle.size() > haystack.size()) {
        return false;
    }
    const auto same = [](char left, char right) {
        return std::tolower(static_cast<unsigned char>(left)) == std::tolower(static_cast<unsigned char>(right));
    };
    return std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(), same) != haystack.end();
}

// Search box syntax:
//   velium              contains "velium" (plain text behaves as a simple contains-match)
//   velium, !enchanted  every comma/AND part must match; "!" excludes
//   cultural OR template  either side may match
//   #12345              exact recipe or item ID
struct SearchQuery {
    struct Term {
        std::string text; // Lower-case; empty for ID terms.
        int id = 0;       // Set for "#12345".
        bool exclude = false;
    };
    std::vector<std::vector<Term>> alternatives; // OR of ANDs.

    bool Empty() const { return alternatives.empty(); }

    // termMatches(term) reports whether a positive term matches the recipe; exclusions are
    // the opposite of that.
    template <typename Fn>
    bool Matches(Fn&& termMatches) const {
        if (alternatives.empty()) {
            return true;
        }
        for (const auto& all : alternatives) {
            const bool ok = std::all_of(all.begin(), all.end(),
                                        [&](const Term& t) { return termMatches(t) != t.exclude; });
            if (ok) {
                return true;
            }
        }
        return false;
    }
};

inline std::vector<std::string> SplitOnWord(std::string_view text, std::string_view word) {
    std::vector<std::string> parts;
    const std::string sep = " " + std::string(word) + " ";
    size_t start = 0;
    while (true) {
        const size_t at = text.find(sep, start);
        if (at == std::string_view::npos) {
            parts.emplace_back(text.substr(start));
            break;
        }
        parts.emplace_back(text.substr(start, at - start));
        start = at + sep.size();
    }
    return parts;
}

inline SearchQuery ParseSearchQuery(std::string_view text) {
    SearchQuery query;
    for (const auto& alternative : SplitOnWord(text, "OR")) {
        std::vector<SearchQuery::Term> terms;
        for (const auto& andPart : SplitOnWord(alternative, "AND")) {
            size_t start = 0;
            while (start <= andPart.size()) {
                size_t comma = andPart.find(',', start);
                if (comma == std::string::npos) {
                    comma = andPart.size();
                }
                std::string piece = Trim(std::string_view(andPart).substr(start, comma - start));
                start = comma + 1;
                SearchQuery::Term term;
                if (!piece.empty() && piece[0] == '!') {
                    term.exclude = true;
                    piece = Trim(std::string_view(piece).substr(1));
                }
                if (piece.size() > 1 && piece[0] == '#' && ParseIntOr(std::string_view(piece).substr(1), 0) != 0) {
                    term.id = ParseIntOr(std::string_view(piece).substr(1), 0);
                } else if (!piece.empty()) {
                    term.text = ToLower(piece);
                } else {
                    continue;
                }
                terms.push_back(std::move(term));
            }
        }
        if (!terms.empty()) {
            query.alternatives.push_back(std::move(terms));
        }
    }
    return query;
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

// EQ Traders Corner uses its own item numbers, not in-game IDs. Items whose EQ Traders number
// is not known yet fall back to its item search, which accepts the name in the query string.
inline std::string EqtcItemSearchUrl(std::string_view itemName) {
    constexpr char kHex[] = "0123456789ABCDEF";
    const std::string trimmed = Trim(itemName);
    std::string url = "https://eqtraders.com/search/search.php?menustr=035000000000&min=0&hits=0&data%5Bitem%5D=";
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

// The item's own EQ Traders page when its number is known, otherwise the name search.
inline std::string EqtcItemUrl(std::string_view itemName, int eqtcItemId = 0) {
    if (eqtcItemId > 0) {
        return "https://eqtraders.com/items/show_item.php?item=" + std::to_string(eqtcItemId) +
               "&menustr=035000000000";
    }
    return EqtcItemSearchUrl(itemName);
}

// Direct ZAM item page when zamItemId > 0; verified Lucy item page when zamItemId < 0
// (set from Lucy's itemlist.txt so newer items not on Lucy yet never hit a 404);
// otherwise ZAM name search.
inline std::string ZamItemUrl(std::string_view itemName, int itemId = 0, int zamItemId = 0) {
    (void)itemId;
    if (zamItemId > 0) {
        return "https://everquest.allakhazam.com/db/item.html?item=" + std::to_string(zamItemId);
    }
    if (zamItemId < 0) {
        return "https://lucy.allakhazam.com/item.html?id=" + std::to_string(-zamItemId);
    }
    return ZamItemSearchUrl(itemName);
}

} // namespace eq
