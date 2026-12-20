#pragma once

#include <algorithm>
#include <cmath>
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

// Front-loaded skills: the first `frontPoints` post-cap points share one large block of
// recipes evenly, and every later point costs `lateRecipesPerPoint`, ending at
// `recipesFor350`. The game does not publish these numbers (a developer only confirmed that
// Smithing is front loaded), so the late rates are community measurements tuned to
// match observed in-game skill. Skills without a curve use the flat recipes_per_point.
struct ProgressionCurve {
    std::string_view skillName;
    int recipesFor350 = 0;
    double lateRecipesPerPoint = 0.0;
    int frontPoints = 0;
};

inline constexpr ProgressionCurve kProgressionCurves[] = {
    {"Blacksmithing", 1939, 28.5, 12},
    {"Pottery", 2014, 21.0, 12},
    {"Tailoring", 2078, 16.6, 12},
};

inline const ProgressionCurve* FindProgressionCurve(std::string_view skillName) {
    for (const auto& curve : kProgressionCurves) {
        if (curve.skillName == skillName) {
            return &curve;
        }
    }
    return nullptr;
}

// Total learned recipes needed to own `points` post-cap points.
inline int RecipesForPoints(const Tradeskill& skill, int points) {
    if (points <= 0) {
        return 0;
    }
    if (const ProgressionCurve* curve = FindProgressionCurve(skill.name)) {
        const double frontBlock =
            curve->recipesFor350 - (kMaxPostCapPoints - curve->frontPoints) * curve->lateRecipesPerPoint;
        const double needed = points <= curve->frontPoints
                                  ? frontBlock * points / curve->frontPoints
                                  : curve->recipesFor350 - (kMaxPostCapPoints - points) * curve->lateRecipesPerPoint;
        return static_cast<int>(std::ceil(needed - 1e-9));
    }
    return points * std::max(1, skill.recipesPerPoint);
}

inline SkillProgress ComputeProgress(const Tradeskill& skill, int knownCount) {
    SkillProgress p;
    p.tradeskillId = skill.id;
    p.knownCount = std::max(0, knownCount);
    while (p.postCapPoints < kMaxPostCapPoints && RecipesForPoints(skill, p.postCapPoints + 1) <= p.knownCount) {
        ++p.postCapPoints;
    }
    p.effectiveSkill = skill.baseCap + p.postCapPoints;
    p.isMaxed = p.postCapPoints >= kMaxPostCapPoints;
    p.recipesToNextPoint = p.isMaxed ? 0 : RecipesForPoints(skill, p.postCapPoints + 1) - p.knownCount;
    p.recipesToMaxCap = std::max(0, RecipesForPoints(skill, kMaxPostCapPoints) - p.knownCount);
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
