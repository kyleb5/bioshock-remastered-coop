#pragma once
// The last fight. Fontaine sits in his machine until somebody drains him, gets up,
// fights until he is out of health, and goes back to sit. Each game runs its own, so
// here they are kept at the same point: whoever is further on is followed. This part
// is only the bookkeeping: no game calls.
#include <algorithm>
#include <cstdint>

constexpr uint8_t kBossDraining = 1, kBossGone = 2, kBossUsing = 4;  // BossWord.flags
#pragma pack(push, 1)
struct BossWord { uint8_t starts, drains, sits, ups, flags; };  // how often each has happened so far
#pragma pack(pop)

struct BossNow {                // as he is in this game
    BossWord word = {};
    bool seated = false, busy = false;  // busy: on his way into the machine or out of it
    bool using_ = false;        // this player has put the needle to him
    bool alive = true;
};

struct BossDo {
    bool start = false;         // the friend begins to drain him
    bool finish = false;        // the friend is done with it, and so is this player
    bool drain = false;         // drained by the friend while he sits here
    bool phase = false;         // the same, but he is up and fighting here
    bool sit = false, stand = false, die = false;
    bool hold = false;          // he must not get up by himself while he is being drained
};

// The game takes the needle out of him as he gets up. One put in just then would stay in,
// with the player held where they are and nobody else able to drain him.
class NeedleWatch {
public:
    static constexpr uint64_t kGone = 1200, kLong = 12000;  // he is up and about; far longer than it ever takes
    bool Stuck(const BossNow& me, uint64_t now)
    {
        if (!me.using_) { since_ = emptySince_ = 0; return false; }
        if (!since_) since_ = now;
        if (me.seated || me.busy) emptySince_ = 0;
        else if (!emptySince_) emptySince_ = now;
        if (!(emptySince_ && now - emptySince_ > kGone) && now - since_ < kLong) return false;
        since_ = emptySince_ = 0;
        return true;
    }

private:
    uint64_t since_ = 0, emptySince_ = 0;
};

class BossBook {
public:
    void Heard(const BossWord& w, uint64_t now)
    {
        if (w.starts > 20 || w.drains > 20 || w.sits > 20 || w.ups > 20) return;
        friend_ = w, at_ = now;
    }
    // Both fight him at the same point: his health and his place are shared.
    bool Same(const BossNow& me, uint64_t now) const
    {
        return Fresh(now) && me.alive && !me.seated && !me.busy && !(friend_.flags & kBossGone) &&
               friend_.sits == me.word.sits && friend_.ups == me.word.ups;
    }
    bool FriendDrains(uint64_t now) const { return Fresh(now) && (friend_.flags & (kBossDraining | kBossUsing)); }  // one needle at a time
    BossDo Step(const BossNow& me, uint64_t now)
    {
        BossDo o;
        if (!me.using_) usingSince_ = 0;
        else if (!usingSince_) usingSince_ = now;
        if (!me.alive || !Fresh(now)) return o;
        const BossWord& w = friend_;
        const bool mine = (me.word.flags & kBossDraining) != 0;
        o.hold = me.seated && !mine && (w.flags & (kBossDraining | kBossUsing)) && w.drains == me.word.drains;
        if (!Asked(now)) return o;
        if (w.drains > me.word.drains) {
            if (mine) o.finish = true;
            else if (me.using_ && now - usingSince_ < 4000) return o;  // the needle goes in at any moment
            else if (me.busy) return o;
            else if (me.seated) o.start = w.starts > me.word.starts, o.drain = true;
            else if (w.sits > me.word.sits) o.sit = true;
            else o.start = w.starts > me.word.starts, o.phase = true;  // he had got up here just before
        } else if (me.busy || mine || me.using_) {
            return o;
        } else if (w.starts > me.word.starts && me.seated) {
            o.start = true;
        } else if (!me.seated && w.sits > me.word.sits) {
            o.sit = true;
        } else if (me.seated && w.drains == me.word.drains && w.sits == me.word.sits && w.ups > me.word.ups) {
            o.stand = true;     // nobody came: he has got up by himself
        } else if ((w.flags & kBossGone) && w.drains == me.word.drains) {
            if (!goneSince_) goneSince_ = now;
            o.die = now - goneSince_ > 3000;  // his own end comes first
        }
        if (o.start || o.finish || o.drain || o.phase || o.sit || o.stand || o.die) asked_ = now;
        return o;
    }

private:
    bool Fresh(uint64_t now) const { return at_ && now - at_ < 3000; }
    bool Asked(uint64_t now) const { return !asked_ || now - asked_ >= 400; }  // the game needs a moment to do it
    BossWord friend_ = {};
    uint64_t at_ = 0, asked_ = 0, usingSince_ = 0, goneSince_ = 0;
};
