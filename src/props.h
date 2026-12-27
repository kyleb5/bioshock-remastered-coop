// What a player puts into the world that is no shot: decoys, cyclone traps, insect
// swarms, and water under current. Each game tells all it has of its own; the other
// has the same, and what ends in one ends in both.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

#pragma pack(push, 1)
struct Prop {
    enum Kind : uint8_t { kDecoy, kTrap, kSwarm, kKinds };
    uint32_t number;
    uint8_t kind;
    float at[3];
    int16_t yaw;
};
struct Current { uint64_t water; float at[3]; float left, amount; };  // seconds it still lasts
#pragma pack(pop)

inline bool PlaceSound(const float at[3]) { for (int i = 0; i < 3; ++i) if (!std::isfinite(at[i]) || std::fabs(at[i]) > 1e6f) return false; return true; }
inline float Between(const float a[3], const float b[3]) { return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }

class PropBook {
public:
    struct Seen { Prop last; uint32_t object = 0; bool made = false, used = false; int tries = 0; };
    // The friend's whole list: what is not on it any more is over.
    void Hear(const std::vector<Prop>& list)
    {
        for (auto& p : all) p.second.listed = false;
        for (const Prop& r : list) {
            if (r.kind >= Prop::kKinds || !PlaceSound(r.at) || (all.size() >= 40 && !all.count(r.number))) continue;
            Entry& e = all[r.number];
            e.seen.last = r, e.listed = true;
        }
        for (auto it = all.begin(); it != all.end();) {
            if (it->second.listed) { ++it; continue; }
            if (it->second.seen.object) over.push_back(it->second.seen.object);
            it = all.erase(it);
        }
    }
    // Its likeness here is gone, as a trap somebody stepped into: so is the real one.
    void Used(uint32_t number)
    {
        auto it = all.find(number);
        if (it == all.end() || it->second.seen.used) return;
        it->second.seen.used = true, it->second.seen.object = 0;
        ended.push_back(number);
    }
    void Clear() { all.clear(), over.clear(), ended.clear(); }

    struct Entry { Seen seen; bool listed = false; };
    std::map<uint32_t, Entry> all;
    std::vector<uint32_t> over;    // objects to take away
    std::vector<uint32_t> ended;   // numbers to tell of
};
