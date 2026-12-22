#pragma once

#include <string>
#include <string_view>

#include "core/TextUtil.hpp"

namespace eq {

// How to get from the Plane of Knowledge to zones that vendors or farm sources send players to.
// Hops are tested travel steps: PoK book doors, Guild Lobby teleporter NPCs, and zone-to-zone walks.
// Bazaar, Feerrott and Barren Coast are inferred and should be checked in game.
// Add zones here as routes are confirmed.
struct ZoneRoute {
    const char* shortName; // EverQuest short zone name, as in vendors.zone_short_name.
    const char* fullName;  // Long name, as in vendors.zone_full_name / items.farm_zone.
    const char* route;
};

inline constexpr ZoneRoute kZoneRoutes[] = {
    {"freportw", "West Freeport", "PoK: Freeport book -> West Freeport"},
    {"greatdivide", "The Great Divide", "PoK: Great Divide book -> The Great Divide"},
    {"thurgadin", "The City of Thurgadin", "PoK: Great Divide book -> The Great Divide -> Thurgadin"},
    {"potranquility", "The Plane of Tranquility", "PoK: Plane of Tranquility book -> Plane of Tranquility"},
    {"stratos", "Stratos: Zephyr's Flight",
     "PoK: Plane of Tranquility book -> Plane of Tranquility -> Stratos: Zephyr's Flight"},
    {"amaranth", "Amaranth, Plane of Love",
     "PoK: Plane of Tranquility book -> Plane of Tranquility -> rift at /way -119, -1372, -911 -> Amaranth"},
    {"blightfire", "Blightfire Moors", "PoK: Blightfire Moors book -> Blightfire Moors"},
    {"crescent", "Crescent Reach", "PoK: Blightfire Moors book -> Blightfire Moors -> Crescent Reach"},
    {"guildlobby", "The Guild Lobby", "PoK: Guild Lobby door -> The Guild Lobby"},
    {"bazaar", "The Bazaar", "PoK: Guild Lobby door -> The Guild Lobby -> The Bazaar"},
    {"neighborhood", "Sunrise Hills", "PoK: Guild Lobby door -> The Guild Lobby -> Neighborhood door"},
    {"nedaria", "Nedaria's Landing",
     "PoK: Guild Lobby door -> Guild Lobby -> Magus Alaria (say \"Nedaria's Landing\")"},
    {"abysmal", "The Abysmal Sea",
     "PoK: Guild Lobby door -> Guild Lobby -> Magus Alaria to Nedaria's Landing -> "
     "Magus Wenla (say \"Abysmal Sea\")"},
    {"everfrost", "Everfrost Peaks", "PoK: Everfrost book -> Everfrost Peaks"},
    {"halas", "Halas", "PoK: Everfrost book -> Everfrost Peaks -> Halas"},
    {"tox", "Toxxulia Forest", "PoK: Toxxulia Forest book -> Toxxulia Forest"},
    {"barren", "Barren Coast", "PoK: Toxxulia Forest book -> Toxxulia Forest -> Barren Coast"},
    {"feerrott", "The Feerrott", "PoK: Feerrott book -> The Feerrott"},
    {"oggok", "Oggok", "PoK: Feerrott book -> The Feerrott -> Oggok"},
};

// Lower-case name without a leading "The " or a trailing "[ToV]"-style expansion tag.
inline std::string ZoneKey(std::string_view zone) {
    std::string key = NormalizeName(zone);
    const size_t bracket = key.find(" [");
    if (bracket != std::string::npos) {
        key.erase(bracket);
    }
    if (key.rfind("the ", 0) == 0) {
        key.erase(0, 4);
    }
    return key;
}

// Route text for a zone given by short or long name, or nullptr when none is known.
inline const char* FindZoneRoute(std::string_view zone) {
    if (zone.empty()) {
        return nullptr;
    }
    const std::string key = ZoneKey(zone);
    for (const ZoneRoute& r : kZoneRoutes) {
        if (key == r.shortName || key == ZoneKey(r.fullName)) {
            return r.route;
        }
    }
    return nullptr;
}

} // namespace eq
