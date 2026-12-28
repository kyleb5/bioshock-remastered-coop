#pragma once
// Running out of health while playing with a friend: down first, then watching
// through the friend's eyes until they get to a Vita-Chamber. With both out, both
// come back at one, as in the game alone. The rules only; no game access here, so
// they can be tested on their own.
#include <cmath>
#include <cstdint>

// What the other player is told: 0 on their feet, 1-100 down with that many
// seconds left, 101-200 being helped up (percent + 100), 201 on their feet and
// helping, 202 on their feet inside a closed Vita-Chamber, 255 watching.
constexpr uint8_t kLifeHelping = 201;
constexpr uint8_t kLifeInside = 202;
constexpr uint8_t kLifeWatching = 255;
inline bool LifeDown(uint8_t life) { return life > 0 && life <= 200; }
inline bool LifeOut(uint8_t life) { return LifeDown(life) || life == kLifeWatching; }

// Whether someone at `me`, looking along yaw and pitch (65536 to a turn), can
// reach a friend lying at `kin` and is turned to them.
inline bool WithinReach(const float me[3], int yaw, int pitch, const float kin[3])
{
    float dx = kin[0] - me[0], dy = kin[1] - me[1], flat = std::sqrt(dx * dx + dy * dy);
    if (flat > 190 || std::fabs(kin[2] - me[2]) > 110) return false;
    if (static_cast<int16_t>(pitch) > 5500) return false;  // looking up at something, 30 degrees
    if (flat < 45) return true;  // standing over them
    int off = static_cast<int16_t>(static_cast<int>(std::atan2(dy, dx) * 10430.378f) - yaw);
    return off > -7000 && off < 7000;  // 38 degrees either way
}

// Watching the friend from behind their right shoulder, so that their hands show.
// `part` of the full way back: less where a wall is behind them.
inline void OverShoulder(const float eye[3], int pitch, int yaw, float part, float out[3])
{
    float p = static_cast<int16_t>(pitch) / 10430.378f, y = static_cast<int16_t>(yaw) / 10430.378f;
    float back = 72 * part, side = 58 * part, up = 10 * part;
    out[0] = eye[0] - std::cos(p) * std::cos(y) * back - std::sin(y) * side;
    out[1] = eye[1] - std::cos(p) * std::sin(y) * back + std::cos(y) * side;
    out[2] = eye[2] - std::sin(p) * back + up;
}

struct LifeBook {
    enum State { Up, Down, Watching };
    enum Event { None, Fell, StartsWatching, HelpedUp, AtChamber, BothOut, Alone };
    static constexpr float kBleed = 40, kHelp = 5, kBoth = 4, kSafe = 4;

    State state = Up;
    float time = 0;      // spent in this state
    float help = 0;      // seconds of help so far, without letting go
    float both = 0;      // since both were first seen to be out of the fight
    float safe = 0;      // still protected after getting up

    // Health has run out. True if the player goes down now.
    bool Fall()
    {
        if (state != Up || safe > 0) return false;
        Set(Down);
        return true;
    }

    // `present`: the friend is connected and in this level. `helped`: they are
    // holding the use key over this player, or at a Vita-Chamber for one who watches.
    // `chamber`: there is one in this level that works. Without, nobody could be
    // brought back later, so the time on the floor does not run out.
    Event Step(float seconds, bool present, uint8_t friendLife, bool helped, bool chamber = true)
    {
        if (safe > 0) safe -= seconds;
        if (state == Up) return None;
        time += seconds;
        if (!present) return Rise(Alone);
        if (LifeOut(friendLife) || both > 0) {  // once seen, it stays so: the friend may already be getting up
            both += seconds;
            return both >= kBoth ? Rise(BothOut) : None;
        }
        if (helped) {
            time -= seconds;  // no bleeding while being helped
            help += seconds;
            if (help >= kHelp) return Rise(state == Watching ? AtChamber : HelpedUp);
        } else {
            help = 0;  // let go: from the start again
        }
        if (state == Watching) return None;  // however long it takes
        if (!chamber) time -= seconds;
        if (time < kBleed) return None;
        Set(Watching);
        return StartsWatching;
    }

    Event Rise(Event how)
    {
        Set(Up);
        safe = kSafe;
        return how;
    }

    uint8_t Told() const
    {
        if (state == Up) return 0;
        if (state == Watching) return kLifeWatching;
        if (help > 0) return static_cast<uint8_t>(101 + (help < kHelp ? help / kHelp * 99 : 99));
        float left = kBleed - time;
        return static_cast<uint8_t>(left < 1 ? 1 : left > 100 ? 100 : left);
    }

private:
    void Set(State s) { state = s; time = help = both = 0; }
};

// What the one on the floor sees: a quick fall and a slow way up, and a haze
// that thickens as the time runs out and clears while a friend helps.
struct FloorView {
    static constexpr float kFall = 0.75f, kRise = 1.1f;
    float low = 0;       // 0 standing, 1 lying
    float haze = 0;      // 0 none, 1 all of it

    void Step(float seconds, const LifeBook& b)
    {
        if (b.state == LifeBook::Watching) {  // through the friend's eyes, at once
            *this = FloorView();
            return;
        }
        bool down = b.state == LifeBook::Down;
        if (down != down_) down_ = down, from_ = low, t_ = 0;
        t_ += seconds;
        float t = t_ / (down ? kFall : kRise);
        if (t >= 1) low = down ? 1.0f : 0.0f;
        else if (down) low = from_ + (1 - from_) * Drop(t);
        else low = from_ * (1 - t * t * (3 - 2 * t));
        float want = 0;
        if (down) {
            float gone = b.time / LifeBook::kBleed, helped = b.help / LifeBook::kHelp;
            want = (0.30f + 0.70f * (gone < 1 ? gone : 1)) * (1 - 0.8f * (helped < 1 ? helped : 1));
        }
        haze += (want - haze) * (1 - std::exp(-(down ? 4.0f : 3.0f) * seconds));
        if (!down && haze < 0.01f) haze = 0;
    }

private:
    // Falls faster and faster, then gives a little on landing.
    static float Drop(float t) { return t < 0.72f ? (t / 0.72f) * (t / 0.72f) : 1 - 0.07f * std::sin((t - 0.72f) / 0.28f * 3.14159265f); }
    bool down_ = false;
    float from_ = 0, t_ = 0;
};

// ---- a screen is open ----

// A menu, a training film or a hacking game would stop the world for one player. With
// the friend playing on it does not, so nothing may hurt whoever is looking at one,
// nor in the moment after, when they do not see yet what is coming.
// The score of a photo holds a player still for some seconds. Its points are counted
// already; with the friend playing on it is put away early.
class PhotoLook {
public:
    static constexpr uint64_t kLong = 1300;
    // Once a frame; `shown`: the camera is in the hands and a screen is open. True: put it away.
    bool Enough(bool shown, uint64_t now)
    {
        if (!shown) { since_ = 0; return false; }
        if (!since_) since_ = now, asked_ = 0;
        if (now - since_ < kLong || now - asked_ < 500) return false;
        asked_ = now;
        return true;
    }

private:
    uint64_t since_ = 0, asked_ = 0;
};

class Shelter {
public:
    static constexpr uint64_t kAfter = 1500;
    // Once a frame, with the health of a player who is up. True: say so in the log.
    bool Frame(bool screen, float health, uint64_t now)
    {
        const bool begins = screen && !Covers(now);
        if (screen) until_ = now + kAfter;
        health_ = health;
        return begins;
    }
    void Forget() { until_ = 0, health_ = 0; }
    bool Covers(uint64_t now) const { return now < until_; }
    // What is left of the health after a hit. The last point is given back through the
    // game, so that its bar is right.
    float After(float left, uint64_t now) const
    {
        if (!Covers(now) || health_ <= 0 || left >= health_) return left;
        return health_ > 1.5f ? health_ - 1 : health_;
    }
    float Whole() const { return health_; }

private:
    uint64_t until_ = 0;
    float health_ = 0;
};
