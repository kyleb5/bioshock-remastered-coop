#pragma once
// Loose things: only where they come to rest is shared, not their flight. No game calls here.
#include <cmath>
#include <cstdint>
#include <cstring>

#pragma pack(push, 1)
struct Placed { uint64_t id; float at[3]; int32_t turn[3]; };
#pragma pack(pop)

inline bool Sound(const Placed& p)
{
    for (float v : p.at) if (!std::isfinite(v) || std::fabs(v) > 1e6f) return false;
    return true;
}

// On fire, frozen or shocked: one bit each, and when it ends by the level's clock. Told when it
// begins or is made longer, and now and then while it lasts, as a word can be lost.
class Alight {
public:
    uint8_t Step(const float until[3], float time, uint64_t now)  // what to tell of
    {
        uint8_t news = 0;
        for (int i = 0; i < 3; ++i) {
            if (!known_) { told_[i] = until[i]; continue; }
            if (until[i] <= time) { mine_[i] = 0; continue; }
            if (until[i] > told_[i] + 0.4f) told_[i] = until[i];
            else if (!mine_[i] || now - mine_[i] < 2000 || until[i] - time < 0.7f) continue;
            news |= 1 << i, mine_[i] = now;
        }
        known_ = true;
        return news;
    }
    // `left` in tenths of a second, as the friend's game has it; what to bring about here.
    uint8_t Take(uint8_t states, const uint8_t left[3], const float until[3], float time)
    {
        uint8_t fresh = 0;
        for (int i = 0; i < 3; ++i) {
            const float theirs = time + left[i] * 0.1f;
            if (!(states & 1 << i) || theirs <= (until[i] > time ? until[i] : time) + 0.4f) continue;
            fresh |= 1 << i, told_[i] = theirs, mine_[i] = 0;
        }
        return fresh;
    }

private:
    bool known_ = false;
    float told_[3] = {};
    uint64_t mine_[3] = {};  // told of by this player, and when
};

class Resting {
public:
    // Each look at where it is. True once it lies still, away from where both games last had it.
    bool Step(const float at[3], uint64_t now)
    {
        if (!known_) known_ = true, Set(agreed_, at), Set(last_, at);
        if (Apart(at, last_) > 2) {
            Set(last_, at);
            movedAt_ = now;
            moving_ = true;
            return false;
        }
        if (!moving_ || now - movedAt_ < 600) return false;
        moving_ = false;
        const bool news = Apart(at, agreed_) > kFar && !(placedAt_ && now - placedAt_ < 4000);
        Set(agreed_, at);
        if (news) toldAt_ = now;
        return news;
    }
    // The friend's word for where it lies; true to put it there. When both moved it, the host's counts.
    bool Take(const float at[3], uint64_t now, bool host)
    {
        if (host && ((toldAt_ && now - toldAt_ < 3000) || moving_)) return false;
        if (known_ && Apart(at, last_) <= kFar) return false;
        known_ = true;
        placedAt_ = now;
        Set(agreed_, at), Set(last_, at);
        moving_ = false;
        return true;
    }
    // It is in the friend's hand, or has just left it.
    void Carry(const float at[3], uint64_t now)
    {
        known_ = true, moving_ = false, placedAt_ = now;
        Set(agreed_, at), Set(last_, at);
    }

private:
    static constexpr float kFar = 40;
    static void Set(float* to, const float* from) { memcpy(to, from, 12); }
    static float Apart(const float* a, const float* b)
    {
        float d = 0;
        for (int i = 0; i < 3; ++i) d += (a[i] - b[i]) * (a[i] - b[i]);
        return std::sqrt(d);
    }
    bool known_ = false, moving_ = false;
    float agreed_[3] = {}, last_[3] = {};
    uint64_t movedAt_ = 0, placedAt_ = 0, toldAt_ = 0;
};
