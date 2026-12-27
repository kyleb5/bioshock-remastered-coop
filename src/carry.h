#pragma once
// What a player holds with Telekinesis: the friend sees it float along and fly off.
// A bomb is known in both games by the throw it came from, a loose thing by its id.
#include <cmath>
#include <cstdint>
#include <cstring>

#pragma pack(push, 1)
struct Carried {
    enum : uint8_t { kHeld = 1, kLoose, kGone };  // gone: a bomb went off there
    uint64_t id;
    uint8_t state;
    float at[3], way[3];
    uint32_t when, fuse;        // a bomb's own: what sets it off
    float after, near_, left;   // left: seconds until it goes off; 0 is not counting
};
#pragma pack(pop)

inline bool Sound(const Carried& c)
{
    if (c.state < Carried::kHeld || c.state > Carried::kGone) return false;
    for (float v : c.at) if (!std::isfinite(v) || std::fabs(v) > 1e6f) return false;
    for (float v : c.way) if (!std::isfinite(v) || std::fabs(v) > 2e4f) return false;
    for (float v : {c.after, c.near_, c.left}) if (!std::isfinite(v) || v < 0 || v > 5000) return false;
    return true;
}

// The same number in both games: a throw is told with these very bytes.
inline uint64_t BombTag(uint64_t foe, const float at[3], const float way[3])
{
    uint64_t h = 14695981039346656037ull;
    auto add = [&](const void* p, size_t n) { for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t*>(p)[i]) * 1099511628211ull; };
    add(&foe, 8), add(at, 12), add(way, 12);
    return h ? h : 1;
}

// This player's hand. Says what to tell, from what is looked up every frame.
class CarryHand {
public:
    // `id`: what is held now, 0 for nothing. `there`: the last one still exists.
    // Returns the state to tell of `Id()`, or 0.
    uint8_t Step(uint64_t id, bool there, bool bomb, uint64_t now)
    {
        if (id && id != id_) {  // the old one, if any, is let go first
            if (id_ && held_) { held_ = false, looseAt_ = now; return there ? Carried::kLoose : Drop(); }
            id_ = id, held_ = true, bomb_ = bomb, told_ = now, looseAt_ = 0;
            return Carried::kHeld;
        }
        if (!id_) return 0;
        if (!there) return Drop();
        if (id) {
            held_ = true, looseAt_ = 0;
            if (now - told_ < 60) return 0;
            told_ = now;
            return Carried::kHeld;
        }
        if (held_) {
            // Its speed is there a frame after it leaves the hand.
            if (!looseAt_) { looseAt_ = now; return 0; }
            if (now - looseAt_ < 15) return 0;
            held_ = false, looseAt_ = now;
            return Carried::kLoose;
        }
        if (!bomb_ || now - looseAt_ > 10000) id_ = 0, looseAt_ = 0;
        return 0;
    }
    uint64_t Id() const { return id_ ? id_ : gone_; }

private:
    uint8_t Drop() { gone_ = id_; const bool tell = bomb_ || held_; id_ = 0, held_ = false, looseAt_ = 0; return tell ? Carried::kGone : 0; }
    uint64_t id_ = 0, gone_ = 0, told_ = 0, looseAt_ = 0;
    bool held_ = false, bomb_ = false;
};
