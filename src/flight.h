#pragma once
// What a player's launcher and crossbow send out: rockets, grenades, mines, bolts. Each
// flies in the game of whoever fired it, and only there does it hurt; the friend's game
// shows a likeness of it, and the blast where it went off.
#include "friendtag.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

#pragma pack(push, 1)
struct Flying {
    enum State : uint8_t { kThere = 1, kGone, kBlast };
    enum Kind : uint8_t { kOther, kRocket, kGrenade };  // a mine is a grenade: it goes off as well
    uint32_t number;
    uint8_t state, kind;
    float at[3];
    int16_t turn[3];
    char model[60];
};
#pragma pack(pop)

inline bool Sound(const Flying& f)
{
    if (f.state < Flying::kThere || f.state > Flying::kBlast || f.kind > Flying::kGrenade || !memchr(f.model, 0, sizeof f.model)) return false;
    for (float v : f.at) if (!std::isfinite(v) || std::fabs(v) > 1e6f) return false;
    return true;
}

// The side that fired: when to tell of one.
struct FlightTeller {
    float at[3] = {};
    uint64_t told = 0;
    bool Due(const float now_[3], uint64_t now)
    {
        const float far2 = (at[0] - now_[0]) * (at[0] - now_[0]) + (at[1] - now_[1]) * (at[1] - now_[1]) + (at[2] - now_[2]) * (at[2] - now_[2]);
        if (told && now - told < (far2 > 9 ? 45u : 600u)) return false;
        told = now;
        memcpy(at, now_, sizeof at);
        return true;
    }
};

// The side that watches.
class FlightBook {
public:
    struct Seen {
        Flying last;
        float shown[3], from[3];
        float way[3] = {};          // units a second, as shown
        uint64_t heardAt;
        uint32_t object = 0;        // the likeness; the owner's business
    };
    std::map<uint32_t, Seen> all;
    std::vector<Flying> blasts;     // to show, then clear
    std::vector<uint32_t> away;     // likenesses to take away, then clear

    void Hear(const Flying& f, uint64_t now)
    {
        if (!Sound(f)) return;
        auto it = all.find(f.number);
        if (f.state == Flying::kThere) {
            if (std::find(over_.begin(), over_.end(), f.number) != over_.end()) return;  // a late word
            if (it == all.end()) {
                if (all.size() >= 30) return;
                Seen s = {f, {f.at[0], f.at[1], f.at[2]}, {f.at[0], f.at[1], f.at[2]}, {}, now, 0};
                all[f.number] = s;
            } else it->second.last = f, it->second.heardAt = now;
            return;
        }
        if (std::find(over_.begin(), over_.end(), f.number) != over_.end()) return;
        over_.push_back(f.number);
        if (over_.size() > 100) over_.erase(over_.begin());
        if (f.state == Flying::kBlast) blasts.push_back(f);
        if (it != all.end()) Drop(it);
    }
    void Step(uint64_t now, float seconds)
    {
        for (auto it = all.begin(); it != all.end();) {
            Seen& s = it->second;
            if (now - s.heardAt > 4000) { it = Drop(it); continue; }  // no word any more
            const float part = 1 - std::exp(-18 * seconds);
            for (int i = 0; i < 3; ++i) {
                const float step = (s.last.at[i] - s.shown[i]) * part;
                s.shown[i] += step;
                if (seconds > 0) s.way[i] += (step / seconds - s.way[i]) * 0.3f;
            }
            ++it;
        }
    }
    // The glow behind what flies fast, for the eye to follow.
    int Trails(Streak* out, int most) const
    {
        int n = 0;
        for (const auto& p : all) {
            const Seen& s = p.second;
            const float speed = std::sqrt(s.way[0] * s.way[0] + s.way[1] * s.way[1] + s.way[2] * s.way[2]);
            const float gone = std::sqrt((s.shown[0] - s.from[0]) * (s.shown[0] - s.from[0]) + (s.shown[1] - s.from[1]) * (s.shown[1] - s.from[1]) +
                                         (s.shown[2] - s.from[2]) * (s.shown[2] - s.from[2]));
            if (s.last.kind == Flying::kOther || speed < 300 || n >= most) continue;
            const float length = (std::min)(gone, s.last.kind == Flying::kRocket ? 350.0f : 120.0f);
            Streak& k = out[n++];
            k = Streak();
            for (int i = 0; i < 3; ++i) k.head[i] = s.shown[i], k.tail[i] = s.shown[i] - s.way[i] / speed * length;
        }
        return n;
    }
    void Clear() { all.clear(), blasts.clear(), away.clear(), over_.clear(); }

private:
    std::map<uint32_t, Seen>::iterator Drop(std::map<uint32_t, Seen>::iterator it)
    {
        if (it->second.object) away.push_back(it->second.object);
        return all.erase(it);
    }
    std::vector<uint32_t> over_;
};
