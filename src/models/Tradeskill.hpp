#pragma once

#include <algorithm>
#include <string>
#include <string_view>

#include "core/Config.hpp"
#include "core/TextUtil.hpp"

namespace eq {

struct Tradeskill {
    int id = 0;
    std::string name;
    int baseCap = 300;
    int maxCap = 350;
    int recipesPerPoint = 1;
    bool isRestricted = false;
};

// Progress for one tradeskill, using the formulas from System.md.
struct SkillProgress {
    int tradeskillId = 0;
    int knownCount = 0;           // Learned recipes that count toward the cap.
    int postCapPoints = 0;        // 0..50
    int effectiveSkill = 0;       // base cap + post-cap points
    int recipesToNextPoint = 0;   // 0 once maxed
    int recipesToMaxCap = 0;
    int catalogQualifying = 0;    // Qualifying recipes the catalog knows about.
    int catalogUnknown = 0;       // Of those, how many the character has not learned.
    bool isMaxed = false;
};

inline SkillProgress ComputeProgress(const Tradeskill& skill, int knownCount) {
    SkillProgress p;
    p.tradeskillId = skill.id;
    p.knownCount = std::max(0, knownCount);
    const int rpp = std::max(1, skill.recipesPerPoint);
    p.postCapPoints = std::min(kMaxPostCapPoints, p.knownCount / rpp);
    p.effectiveSkill = skill.baseCap + p.postCapPoints;
    p.isMaxed = p.postCapPoints >= kMaxPostCapPoints;
    p.recipesToNextPoint = p.isMaxed ? 0 : rpp - (p.knownCount % rpp);
    p.recipesToMaxCap = std::max(0, kMaxPostCapPoints * rpp - p.knownCount);
    return p;
}

// Maps the skill name used in EverQuest dump file names to the name stored in
// the database ("Jewelry Making" -> "Jewelcrafting", "Make Poison" -> "Poisonmaking").
inline std::string CanonicalSkillName(std::string_view dumpName) {
    const std::string n = NormalizeName(dumpName);
    if (n == "jewelry making" || n == "jewelcraft") {
        return "Jewelcrafting";
    }
    if (n == "make poison" || n == "poison making") {
        return "Poisonmaking";
    }
    if (n == "spell research") {
        return "Research";
    }
    return Trim(dumpName);
}

} // namespace eq
