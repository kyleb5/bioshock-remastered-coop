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

// On fire, frozen, shocked: one bit each. Told when it begins, not when it has burned out.
class Alight {
public:
    uint8_t Step(uint8_t now)  // each look at it; what began here since the last
    {
        const uint8_t news = known_ ? now & ~on_ : 0;
        known_ = true, on_ = now;
        return news;
    }
    uint8_t Take(uint8_t theirs)  // what began in the friend's game; what to bring about here
    {
        const uint8_t fresh = theirs & ~on_;
        known_ = true, on_ |= theirs;
        return fresh;
    }

private:
    bool known_ = false;
    uint8_t on_ = 0;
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
