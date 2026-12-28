#pragma once
// Going to another level: whoever pulls the lever takes both players. No game access here.
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

// "2-Fisheries#FromSubBayPS?quiet?TRAVEL" gives "2-Fisheries"; empty if it is not one of
// the story's levels. What the other PC sends is only used if it looks like that.
inline std::string TravelMap(const std::string& way)
{
    if (way.size() > 100) return "";
    for (char c : way) if (!isalnum(static_cast<unsigned char>(c)) && !strchr("-_#?", c)) return "";
    const std::string map = way.substr(0, way.find_first_of("#?"));
    if (map.size() < 4 || map.size() > 24 || map[0] < '0' || map[0] > '7' || map[1] != '-') return "";
    for (size_t i = 2; i < map.size(); ++i) if (!isalpha(static_cast<unsigned char>(map[i]))) return "";
    return map;
}

// `path` is "2-Fisheries.ShockPlayer" or just the level.
inline bool TravelIsIn(const std::string& map, const char* path)
{
    return !map.empty() && _strnicmp(path, map.c_str(), map.size()) == 0 && (!path[map.size()] || path[map.size()] == '.');
}

inline const char* TravelPlace(const std::string& map)
{
    static const char* const kPlaces[][2] = {
        {"1-Welcome", "Welcome to Rapture"}, {"1-Medical", "the Medical Pavilion"}, {"2-Fisheries", "Neptune's Bounty"}, {"2-SubBay", "Smuggler's Hideout"},
        {"3-Arcadia", "Arcadia"}, {"3-Market", "the Farmer's Market"}, {"4-Recreation", "Fort Frolic"}, {"5-Hephaestus", "Hephaestus"},
        {"5-Ryan", "Rapture Central Control"}, {"6-Resi", "Olympus Heights"}, {"6-Slums", "Apollo Square"}, {"7-Science", "Point Prometheus"},
        {"7-Gauntlet", "the Proving Grounds"}};
    for (auto& p : kPlaces) if (!_stricmp(p[0], map.c_str())) return p[1];
    return "the next level";
}

// How long the one who is in a new level first stands still for the other. Their copy of
// the level can take minutes on a slow line, and longer with the game in the background.
struct ArrivalWait {
    uint64_t of = 0, stepAt = 0, hereAt = 0;
    int step = -1;

    // `since`: when the wait began. `here`: they are in this level, perhaps still in a menu.
    // `now_`: anything that changes as they get closer, such as how much has arrived.
    bool Over(uint64_t now, uint64_t since, bool here, int now_)
    {
        if (of != since) of = since, step = -1, hereAt = 0;
        if (now_ != step) step = now_, stepAt = now;
        if (!here) hereAt = 0;
        else if (!hereAt) hereAt = now;
        if (now - since > 600000) return true;          // never for good
        if (hereAt && now - hereAt > 30000) return true;
        return now - stepAt > 90000;                    // nothing new: stuck
    }
};
