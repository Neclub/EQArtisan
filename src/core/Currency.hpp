#pragma once

#include <cstdint>
#include <string>

namespace eq {

// All money is stored as a whole number of copper pieces.
// 1 platinum = 10 gold = 100 silver = 1000 copper.
inline constexpr std::int64_t kCopperPerSilver = 10;
inline constexpr std::int64_t kCopperPerGold = 100;
inline constexpr std::int64_t kCopperPerPlatinum = 1000;

struct CurrencyBreakdown {
    std::int64_t platinum = 0;
    std::int64_t gold = 0;
    std::int64_t silver = 0;
    std::int64_t copper = 0;
};

inline CurrencyBreakdown SplitCopper(std::int64_t totalCopper) {
    CurrencyBreakdown out;
    if (totalCopper < 0) {
        totalCopper = 0;
    }
    out.platinum = totalCopper / kCopperPerPlatinum;
    totalCopper %= kCopperPerPlatinum;
    out.gold = totalCopper / kCopperPerGold;
    totalCopper %= kCopperPerGold;
    out.silver = totalCopper / kCopperPerSilver;
    out.copper = totalCopper % kCopperPerSilver;
    return out;
}

inline std::int64_t ToCopper(std::int64_t platinum, std::int64_t gold, std::int64_t silver, std::int64_t copper) {
    return platinum * kCopperPerPlatinum + gold * kCopperPerGold + silver * kCopperPerSilver + copper;
}

// Formats copper as "12pp 3gp 4sp 5cp", skipping zero parts. Zero prints "0cp".
inline std::string FormatCopper(std::int64_t totalCopper) {
    const CurrencyBreakdown b = SplitCopper(totalCopper);
    std::string text;
    auto append = [&text](std::int64_t value, const char* suffix) {
        if (value == 0) {
            return;
        }
        if (!text.empty()) {
            text += ' ';
        }
        text += std::to_string(value);
        text += suffix;
    };
    append(b.platinum, "pp");
    append(b.gold, "gp");
    append(b.silver, "sp");
    append(b.copper, "cp");
    if (text.empty()) {
        text = "0cp";
    }
    return text;
}

} // namespace eq
