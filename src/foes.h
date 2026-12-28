#pragma once
// Enemies the two games share. Both games think for every enemy; the host's
// count of its health is the true one, and the game of the player it is busy
// with says where it stands. This part is only the bookkeeping: no game calls.
#include "gait.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <set>
#include <vector>

constexpr uint8_t kStates4 = 15, kStanceAt = 4, kIsSister = 64, kIsReady = 128, kCowers = 128;  // FoeReport.states: the four states, then the stance; the last bit of one who is no sister to be saved: under fire
constexpr uint8_t kPlacedByFriend = 1, kAngry = 2, kDead = 4, kFixed = 8, kHacked = 16, kHackedHere = 32, kOff = 64, kFellHere = 128;  // FoeReport.flags; kHackedHere: by this very player

#pragma pack(push, 1)
struct FoeReport { uint64_t id; float at[3]; int16_t yaw; float health; uint8_t flags, states, turns, left[4], marked; uint32_t act; uint16_t actAt; };  // left: tenths of a second each state still lasts; act: the move it makes, by its name
struct FoeHurt { uint32_t number; uint64_t id; float amount; uint8_t kill; };
#pragma pack(pop)

// The big ones go by the moves they make: a dash carries them across the room. Each game
// picks its own, and one that is only following would dash one way and be drawn the other.
// So it makes the move it makes in the friend's game, as far into it.
constexpr float kNextWord = 120.0f;     // ms from one word of the friend's to the next, and a little
constexpr uint16_t kActLoops = 0x8000;  // FoeReport.actAt: over and over; the rest is 1/50 s into it
struct ActPlay {
    enum Do { kLeave, kPlay, kEnd };
    // One frame. `here`: what this game has it do now, 0 for nothing but walking.
    Do Step(uint32_t want, float at, bool loops, uint32_t here, uint64_t now, bool only = true)
    {
        if (!want) {  // a loop of the friend's has to be ended; anything else may be its own
            const bool theirs = act && act == here && loop_;
            act = 0;
            return here && (only || theirs) ? kEnd : kLeave;
        }
        loop_ = loops;
        const int64_t began = static_cast<int64_t>(now) - static_cast<int64_t>(at * 1000);
        const bool same = want == act && (loops || (began - began_ < 400 && began_ - began < 400));
        if (here == want) { act = want, began_ = began; return kLeave; }
        if (same && !here && !loops) return kLeave;  // it has come to its end here
        if (same && now - playedAt_ < 200) return kLeave;
        act = want, began_ = began, playedAt_ = now;
        return kPlay;
    }
    uint32_t act = 0;

private:
    int64_t began_ = 0;
    uint64_t playedAt_ = 0;
    bool loop_ = false;
};

struct Foe {                    // as it is in this game, this frame
    bool copies = false;        // one that goes on legs: it makes the friend's moves
    bool big = false;           // and none of its own meanwhile
    uint32_t act = 0;           // the move it makes
    float actAt = 0;            // seconds into it
    bool actLoops = false;
    bool isBot = false;         // one that flies
    float byOthers = 0;         // health it lost to other enemies since the last look
    uint64_t id = 0;            // the same in both games
    float at[3] = {};
    int16_t yaw = 0;
    float health = 0;
    bool angry = false;         // fighting, rather than waiting or acting out a scene
    bool fixed = false;         // a turret or camera: never moved
    bool acting = false;        // part of a scene that plays out by itself in each game
    bool route = false;         // the sister who is walked along: each game's script sends her from stop to stop
    bool cowers = false;        // and she is under fire here: she runs to hide behind this game's own player
    bool hacked = false;        // a machine on the players' side
    bool off = false;           // such a bot, switched off with the use key
    uint8_t stance = 0;         // a Spider Splicer: 0 on its feet, 1 on a wall or ceiling, 2 in a leap
    bool sister = false;        // a Little Sister: placed like the others, never hurt; health 1 until somebody has chosen
    bool ready = false;         // she sits there to be harvested or rescued
    bool throws = false;        // a bomb thrower: faces the same way in both games
    uint8_t states = 0;         // on fire, frozen, enraged, shocked: one bit each
    float left[4] = {};         // for how many seconds more
    float marked = 0;           // the bots are after it for so long, by Security Bullseye
    bool boss = false;          // Fontaine: never killed by the count of health, his fight is brought to its end by boss.h
    bool own = false;           // and right now only this game's concern
};

struct FoeOrder {               // what to do to it in this game
    float health = -1;          // set it to this; below 0 leaves it
    bool kill = false, anger = false, move = false, hack = false;
    bool push = false;          // a dead body: to where it lies in the other game
    float way[3] = {};          // how fast, and which way
    uint8_t states = 0;         // to bring about here, or to make last longer
    float left[4] = {};         // for so many seconds
    float marked = 0;           // and this
    bool sleep = false;         // a bot the friend's game has powered down
    bool turn = false;          // switch the bot off, or on again
    float to[3] = {};           // part of the way
    float goal[3] = {};         // where it is in the other game
    int16_t yaw = 0;
    bool turned = false;        // and facing that way
    bool stay = false;          // it does not walk by itself: it is moved
    bool acts = false;          // it makes the friend's moves, not its own
    uint32_t act = 0;           // and this is the one; 0 for none
    float actAt = 0;
    bool actLoops = false;
    Heading side = kForward;       // which way that is, seen from the way it faces
    float walk = 0;             // its legs stand still while it is moved: walk it, this fast
};

// The alarm that sends flying bots after a player: both are after the same thing, so
// it counts for both. It runs out in each game by itself; switched off, it ends in both.
class AlarmBook {
public:
    enum Do { kNothingToDo, kStart, kStop };
    // Each frame. `on`: bots are after this player; `left`: seconds until they give up.
    void Step(bool on, int left)
    {
        if (on && !on_ && !asked_) news_ = kStart;
        if (!on && on_ && left_ > 2 && !asked_) news_ = kStop;
        if (on != on_) asked_ = 0;
        else if (asked_) --asked_;  // the game may not have done it
        on_ = on;
        if (on) left_ = left;
    }
    Do TakeNews() { Do n = news_; news_ = kNothingToDo; return n; }
    void Unsent(Do n) { if (!news_) news_ = n; }
    // What the friend's game says; what to do about it here.
    Do Heard(Do what)
    {
        if (what != (on_ ? kStop : kStart)) return kNothingToDo;
        asked_ = 100;
        return what;
    }
    void Forget() { *this = AlarmBook(); }

private:
    bool on_ = false;
    int asked_ = 0;  // frames for which a change is the friend's doing
    int left_ = 0;
    Do news_ = kNothingToDo;
};

// An enemy is known by what it is and its number among those. That number counts what
// each game has made so far, so the same one can have another in the other game.
constexpr uint64_t kFoeStep = 0x9E3779B97F4A7C15ull;
inline bool SameKindOfFoe(uint64_t a, uint64_t b)
{
    uint64_t back = kFoeStep;  // the number that undoes the step
    for (int i = 0; i < 6; ++i) back *= 2 - kFoeStep * back;
    const int64_t apart = static_cast<int64_t>((a - b) * back);
    return apart > -100000 && apart < 100000;
}

// Bombs. Both games have the thrower throw, each at its own player and in its own
// time. What the game that places him throws counts: a bomb thrown in the other one is
// held back until it is told of a throw, then flies like that one, or goes unused. When
// the thrower does not throw here at all (he sees nobody), the bomb is made.
struct FoeBomb { uint32_t when, fuse; float after, outer, inner, lasts, near_; char cls[64], ammo[64], factory[64]; };
struct FoeThrow { uint64_t foe; float at[3], way[3]; FoeBomb bomb; };
class ThrowBook {
public:
    struct Go { uint32_t bomb; bool fly; FoeThrow as; };  // bomb 0: make one
    void Heard(const FoeThrow& t, uint64_t now)
    {
        for (float v : t.at) if (!std::isfinite(v) || std::fabs(v) > 1e6f) return;
        for (float v : t.way) if (!std::isfinite(v) || std::fabs(v) > 2e4f) return;
        const float size[] = {t.bomb.after, t.bomb.outer, t.bomb.inner, t.bomb.lasts, t.bomb.near_};
        for (float v : size) if (!std::isfinite(v) || v < 0 || v > 5000) return;
        if (told_.size() < 20) told_.push_back({t, now});
    }
    void Mine(uint32_t bomb, uint64_t foe, uint64_t now) { if (held_.size() < 20) held_.push_back({bomb, foe, now}); }
    std::vector<Go> Step(uint64_t now)
    {
        std::vector<Go> out;
        while (!made_.empty() && now - made_.front().at > kWait) made_.pop_front();
        for (auto h = held_.begin(); h != held_.end();) {
            auto t = told_.begin();
            while (t != told_.end() && t->what.foe != h->foe) ++t;
            if (t != told_.end()) out.push_back({h->bomb, true, t->what}), told_.erase(t);
            else if (now - h->at > kWait) out.push_back({h->bomb, false, {}});
            else {
                auto m = made_.begin();
                while (m != made_.end() && m->what.foe != h->foe) ++m;
                if (m == made_.end()) { ++h; continue; }
                out.push_back({h->bomb, false, {}});  // too late: that one is in the air already
                made_.erase(m);
            }
            h = held_.erase(h);
        }
        while (!told_.empty() && now - told_.front().at > kAlone) {
            out.push_back({0, true, told_.front().what});
            made_.push_back({told_.front().what, now});
            told_.pop_front();
        }
        return out;
    }

private:
    static constexpr uint64_t kWait = 1500, kAlone = 250;
    struct Told { FoeThrow what; uint64_t at; };
    struct Held { uint32_t bomb; uint64_t foe, at; };
    std::deque<Told> told_, made_;
    std::deque<Held> held_;
};

// A Little Sister. Whoever chooses first, harvest or rescue, chooses for both: the other
// game does the same to its own one, so that both players get their ADAM.
#pragma pack(push, 1)
struct SisterChoice { uint64_t sister; float at[3]; uint8_t harvest; };
#pragma pack(pop)
struct Sister { uint32_t object; uint64_t id; float at[3]; bool ready, open, onFoot; };  // ready: may be chosen now; open: nobody has yet
class SisterBook {
public:
    static constexpr float kNear = 1500;  // from here the player sees it happen
    enum Do { kNothing, kPlay, kSettle };  // settle: done at once, without the scene
    struct Now { bool paused, able; float at[3]; };  // able: up, and with free hands
    struct Go { Do what = kNothing; uint32_t object = 0; bool harvest = false; };

    // This player chose.
    void Mine(uint64_t id, const float at[3], uint64_t now) { Note(id, at, now); }
    // The friend chose. False if there is nothing to do about it.
    bool Heard(const SisterChoice& c, uint64_t now)
    {
        for (float v : c.at) if (!std::isfinite(v) || std::fabs(v) > 1e6f) return false;
        if (c.harvest > 1 || waiting_.size() > 8) return false;
        // Chosen here already, or both chose in the same moment: each keeps their own.
        for (const Done& d : done_) if (d.id == c.sister || (now - d.when < 15000 && Apart(d.at, c.at) < 800)) return false;
        waiting_.push_back({c, now, false});
        return true;
    }
    bool Waiting() const { return !waiting_.empty(); }
    // She was chosen for over there and none is here to do it with: she has to be
    // brought, or this player would get nothing. Once for each.
    bool Lacks(const std::vector<Sister>& here, uint64_t now, SisterChoice& which)
    {
        if (waiting_.empty() || waiting_.front().brought || now - waiting_.front().since < 3000) return false;
        const Wait& w = waiting_.front();
        for (const Sister& s : here) if (s.open && (s.id == w.what.sister || Apart(s.at, w.what.at) < 2000)) return false;
        waiting_.front().brought = true;
        which = w.what;
        return true;
    }
    Go Step(const std::vector<Sister>& here, const Now& me, uint64_t now)
    {
        Go go;
        if (waiting_.empty()) return go;
        Wait& w = waiting_.front();
        if (last_ && me.paused) w.since += now - last_;  // a menu is open: that time does not count
        last_ = now;
        if (me.paused) return go;
        const uint64_t waited = now - w.since;
        const Sister* pick = nullptr;
        for (const Sister& s : here) if (s.id == w.what.sister && s.open && (s.ready || waited > (s.onFoot ? 400u : 8000u))) pick = &s;  // on foot she can be had at once, though she does not sit here yet
        if (!pick) {  // the two games may number them differently
            float best = 2000;
            for (const Sister& s : here) {
                const float d = Apart(s.at, w.what.at);
                if (s.ready && s.open && d < best && (waited > 1000 || d < 300)) best = d, pick = &s;
            }
        }
        if (!pick) {
            if (waited > 20000) waiting_.pop_front(), last_ = 0;
            return go;
        }
        const bool near_ = Apart(pick->at, me.at) < kNear;
        if (near_ && !me.able && waited < 12000) return go;
        go.what = near_ && me.able ? kPlay : kSettle;
        go.object = pick->object;
        go.harvest = w.what.harvest != 0;
        Note(pick->id, pick->at, now);
        if (pick->id != w.what.sister) Note(w.what.sister, w.what.at, now);
        waiting_.pop_front();
        last_ = 0;
        return go;
    }

private:
    struct Done { uint64_t id; float at[3]; uint64_t when; };
    struct Wait { SisterChoice what; uint64_t since; bool brought; };
    static float Apart(const float a[3], const float b[3]) { return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }
    void Note(uint64_t id, const float at[3], uint64_t now) { done_.push_back({id, {at[0], at[1], at[2]}, now}); }
    std::vector<Done> done_;
    std::deque<Wait> waiting_;
    uint64_t last_ = 0;
};

class FoeBook {
public:
    static constexpr uint64_t kTakesOff = 6000;   // for how long a bot switched on is left to rise
    static constexpr uint64_t kBodyFalls = 8000;  // for how long after a death the two bodies are brought together
    explicit FoeBook(bool host) : host_(host) {}
    void Down(bool me, bool kin) { down_[0] = me, down_[1] = kin; }  // on the floor, or watching

    // One frame: what this game has, and where the two players are. `kin` is null
    // while the friend is not in this level.
    FoeOrder Step(const Foe& given, const float me[3], const float* kin, uint64_t now, float seconds)
    {
        Entry& e = book_[given.id];
        Foe f = given;
        // Under fire the sister leaves her route and hides behind a player, each game's own.
        // While that lasts in either game, the one that leads settles where she is and what
        // she does, and the other shows just that. Her route goes on from there.
        if (f.route) escorted_.insert(f.id);
        const bool cowers = f.route && f.health > 0 && (f.cowers || (e.reported && now - e.reportAt < 700 && (e.report.states & kCowers)));
        if (cowers) f.copies = true, f.route = false;
        FoeOrder o;
        const bool alive = f.health > 0;
        const bool first = !e.known;
        if (first) e.knownAt = now, e.known = true, e.seen = f.health, e.dead = !alive;
        e.seenAt = now;
        // How fast it goes by itself, apart from being moved.
        for (int i = 0; i < 2 && !first && seconds > 0; ++i)
            e.legs[i] += ((f.at[i] - e.stood[i]) / seconds - e.legs[i]) * (1.0f - std::exp(-6.0f * seconds));
        if (!first && seconds > 0) e.own += (std::hypot(f.at[0] - e.stood[0], f.at[1] - e.stood[1]) / seconds - e.own) * (1.0f - std::exp(-6.0f * seconds));
        memcpy(e.stood, f.at, sizeof e.stood);

        // His health goes up and down as he sits and gets up; none of that is a hit.
        if (f.boss && (f.own || !kin)) {
            e.seen = f.health, e.hurts.clear(), e.closing = false, e.apartSince = 0, e.dead = false;
            return o;
        }

        // Damage done here since the last frame.
        if (kin && !e.dead) {
            float lost = e.seen - f.health;
            // What enemies do to each other they do in both games; the host's counts.
            if (!host_ && alive && lost > 0) lost = (std::max)(0.0f, lost - f.byOthers);
            if (!alive) {
                e.dead = e.mine = true;
                if (!host_) Tell(f.id, lost > 0 ? lost : 0, true, now);
                else news_ = true;
            } else if (lost > 0.01f) {
                e.hurtAt[host_ ? 0 : 1] = now;
                if (!host_) Tell(f.id, lost, false, now);
            }
        } else if (!alive) {
            e.dead = true;
        }
        e.seen = f.health;
        if (!kin) return o;

        if (host_) {
            for (const FoeHurt& h : e.hurts) {
                e.hurtAt[1] = now;
                if (!alive || e.killed) continue;
                float left = (o.health >= 0 ? o.health : f.health) - h.amount;
                if (f.boss) o.health = (std::max)(1.0f, left);
                else if (h.kill || left <= 0) o.kill = true;
                else o.health = left;
                o.anger = !f.angry;
            }
            e.hurts.clear();
            if (alive && e.killed && now - e.killAt > 2000) o.kill = true;  // could not die then: it is dead for the friend
            if (o.kill) o.health = -1, e.dead = true, o.anger = false;
            else if (o.health >= 0) e.seen = o.health;
            Decide(e, f, me, kin, now);
        } else if (e.reported && now - e.reportAt < 3000) {
            e.byFriend = !(e.report.flags & kPlacedByFriend);  // the host's word for "friend" is me
            if (!(e.report.flags & kDead)) e.deadAt = 0;
            else if (!e.deadAt) e.deadAt = now;
            // Someone who dies in a scene does so in this game's scene too, a little later.
            if ((e.report.flags & kDead) && alive && f.boss) return o;
            if ((e.report.flags & kDead) && alive) o.kill = !f.acting || now - e.deadAt > 20000;
            else if (alive && !e.dead) {
                float want = e.report.health;
                for (const FoeHurt& h : unsent_) if (h.id == f.id) want -= h.amount;
                if (want > 0 && std::fabs(want - f.health) > 0.5f) o.health = e.seen = want;
            }
        }
        if (!host_ && f.fixed && alive && Lost(e, now, 4000)) o.kill = true;  // the host's game has it no more
        if (o.kill) {
            // Some cannot die yet; ask again now and then, not every frame.
            if (e.kills && now - e.killAt < (e.kills < 4 ? 1500u : 10000u)) o.kill = false;
            else e.killAt = now, ++e.kills;
        }
        if (o.kill) e.killed = true;

        const bool fresh = e.reported && now - e.reportAt < 700;
        // On fire, frozen, enraged or shocked by the friend: here too, and for as long.
        // It passes in each game by itself; the later end counts.
        for (int i = 0; i < 4; ++i) {
            const uint8_t bit = static_cast<uint8_t>(1 << i);
            State& s = e.state[i];
            const bool on = alive && (f.states & bit);
            const float have = on ? f.left[i] : 0;
            float theirs = 0;
            if (alive && fresh && !(e.report.flags & kDead) && (e.report.states & bit))
                theirs = (std::max)(0.0f, e.report.left[i] * 0.1f - (now - e.reportAt) * 0.001f);
            // Over here well before its time, as when fire melts the ice: not begun again
            // for the same reason, only when they do it anew.
            if (!on && s.had > 0.6f) s.cut = true;
            if (theirs <= 0 || theirs > s.theirs + 1) s.cut = false, s.tries = 0;
            if (on) s.ran = true;
            else if (theirs <= 0) s.ran = false;
            s.had = have, s.theirs = theirs;
            // The word is a moment old, so a small difference means nothing. Asked a few
            // times at most: some cannot be frozen or shocked at that moment.
            if (s.cut || s.tries >= 4 || now - s.at < 800 || theirs <= have + (s.ran ? 1.0f : 0.2f)) continue;
            if (i == 0 && on) continue;  // a fire is not made longer: it would hurt twice
            o.states |= bit;
            o.left[i] = (std::max)(0.2f, theirs - 0.1f);
            s.at = now, ++s.tries;
        }
        if (alive && fresh && e.report.marked && !f.sister) {
            const float theirs = e.report.marked * 0.25f - (now - e.reportAt) * 0.001f;
            if (theirs > (std::max)(0.0f, f.marked) + 1.5f && now - e.markAt > 1500) o.marked = theirs, e.markAt = now;
        }
        // Hacked by the friend: on this player's side as well. Asked a few times, as
        // one far away may not be listening yet; not for ever, scripts can undo a hack.
        if (alive && fresh && (e.report.flags & kHacked) && !f.hacked && !e.wasHacked && e.hacks < 5 && now - e.hackAt > 1500)
            o.hack = true, e.hackAt = now, ++e.hacks;
        e.wasHacked |= f.hacked;
        // Switched off or on by either player: the last one to do it counts, and it
        // then flies with the one who switched it on.
        const int newer = static_cast<int8_t>(e.report.turns - e.turns);
        if (f.off) e.upSince = 0;
        else if (!e.upSince) e.upSince = now;
        // Nobody's bot, powered down with the alarm in one game: in the other one too.
        const bool nobodys = alive && fresh && !f.hacked && !(e.report.flags & (kHacked | kDead));
        const bool oneIsOff = nobodys && f.off != ((e.report.flags & kOff) != 0);
        if (!oneIsOff || f.off) e.sleepAt = 0, e.sleeps = 0;
        else if (!e.sleepAt) e.sleepAt = now;
        else if (now - e.sleepAt > 1000 && e.sleeps < 5) o.sleep = true, e.sleepAt = now, ++e.sleeps;
        if (!f.hacked) {
            e.off = e.offYet = f.off;
            e.hackedSince = 0;
        } else {
            if (!e.hackedSince) e.hackedSince = now;
            if (f.off != e.offYet && f.off != e.off) {
                e.off = f.off;
                if (f.off || now - e.hackedSince > 2000) {  // a hack switches it on as well
                    ++e.turns;
                    if (!f.off) e.hackedHere = true;
                }
            } else if (fresh && (e.report.flags & kHacked)) {
                const bool theirOff = (e.report.flags & kOff) != 0;
                if (newer > 0 || (newer == 0 && !host_ && theirOff != e.off)) {
                    e.turns = e.report.turns;
                    if (theirOff != e.off) e.off = theirOff, e.offAsks = 0, e.offAt = 0;
                    if (e.report.flags & kHackedHere) e.hackedHere = false;
                }
            }
            e.offYet = f.off;
            if (alive && f.off != e.off && now - e.hackedSince > 2000 && (!e.offAt || now - e.offAt > 1500) && e.offAsks < 5)
                o.turn = true, e.offAt = now, ++e.offAsks;
        }
        // A hacked bot flies with the player who hacked it, in both games. One that was
        // hacked before this visit is the host's.
        const bool theirs = fresh && f.hacked && (e.report.flags & kHackedHere) && static_cast<int8_t>(e.report.turns - e.turns) >= 0;
        if (!f.hacked) e.hackedHere = false;
        else if (!e.hackedYet) e.hackedHere = first ? host_ : !theirs && !(e.hackAt && now - e.hackAt < 4000);
        if (theirs && !host_) e.hackedHere = false;  // both at once
        e.hackedYet = f.hacked;
        if (alive && theirs && !e.hackedHere && !f.fixed) {
            float far2 = 0;
            for (int i = 0; i < 3; ++i) far2 += (e.report.at[i] - f.at[i]) * (e.report.at[i] - f.at[i]);
            float part = far2 > 700.0f * 700.0f ? 1.0f : 1.0f - std::exp(-12.0f * seconds);
            // One that is off lies where it fell, and one that takes off does so by its own
            // engine: neither is pulled along, unless it is far from the friend's.
            const bool rests = f.isBot && (f.off || now - e.upSince < kTakesOff);
            if (!rests || far2 > 300.0f * 300.0f) {
                o.move = true;
                for (int i = 0; i < 3; ++i) o.goal[i] = e.report.at[i], o.to[i] = f.at[i] + (e.report.at[i] - f.at[i]) * part;
                o.yaw = f.yaw;
                Legs(e, f, o, true, now);
                memcpy(e.stood, o.to, sizeof e.stood);
            }
        }
        if (f.hacked) e.hackedAt = now;
        e.tell = f.hacked || (e.hackedAt && now - e.hackedAt < 3000);  // also when it is over
        if (fresh && !f.hacked && !(e.report.flags & kHacked)) e.wasHacked = false, e.hacks = 0;  // over in both games
        if (alive && fresh && !f.fixed && !f.hacked && !(e.report.flags & kHacked) && e.byFriend && !(e.report.flags & kDead) && !oneIsOff) {
            float d[3], far2 = 0;
            for (int i = 0; i < 3; ++i) d[i] = e.report.at[i] - f.at[i], far2 += d[i] * d[i];
            const bool there = (e.report.flags & kAngry) != 0;
            if (there && !f.angry && now - e.angerAt > 1000) o.anger = true, e.angerAt = now;
            // Fights stay together all the time, and calm ones nearly so. One in a scene is
            // left to it, as it plays out by itself in each game, unless it has strayed far.
            // The sister on her route has to get to each stop herself, or this game's script
            // does not go on; the two are often a stop apart for a moment.
            const bool scene = f.acting || f.route;
            const float loose = f.route ? 300.0f : f.acting ? 250.0f : 100.0f, close = scene ? 60.0f : 35.0f;
            // One that climbs is led by its own game along the walls: pulled at, or set
            // upright, it falls and twitches. Only along the same ceiling, or if it is lost.
            const uint8_t stance = e.report.states >> kStanceAt & 3;
            if (f.stance || stance) {
                if (f.stance == 1 && stance == 1 && std::fabs(d[2]) < 40) {
                    e.astraySince = 0;
                    if (far2 > 80.0f * 80.0f && far2 < 700.0f * 700.0f) {
                        const float part = 1.0f - std::exp(-3.0f * seconds);
                        o.move = true;
                        for (int i = 0; i < 3; ++i) o.goal[i] = e.report.at[i], o.to[i] = f.at[i] + d[i] * part;
                    }
                }
                if (far2 < 450.0f * 450.0f) e.astraySince = 0;
                else if (!e.astraySince) e.astraySince = now;
                else if (now - e.astraySince > 3000 && f.stance != 2 && stance != 2) {
                    e.astraySince = now;
                    o.move = true;
                    for (int i = 0; i < 3; ++i) o.goal[i] = o.to[i] = e.report.at[i];
                }
                e.closing = false, e.apartSince = 0;
                return o;
            }
            e.astraySince = 0;
            if (far2 < loose * loose) e.apartSince = 0;
            else if (!e.apartSince) e.apartSince = now;
            const bool goes = e.pace > 30 && !scene;  // on the way there: not let go again and again
            const float near_ = goes || (f.copies && there && f.angry && e.pace > 30) ? 5.0f : 30.0f;
            if (far2 < close * close && !goes) e.closing = false;
            else if (e.apartSince && now - e.apartSince > (scene ? 4000u : 500u)) e.closing = true;
            if (((there && f.angry && !f.route) || e.closing) && far2 > near_ * near_) {
                float part = far2 > 700.0f * 700.0f ? 1.0f : 1.0f - std::exp(-5.0f * seconds);
                o.move = true;
                for (int i = 0; i < 3; ++i) o.goal[i] = e.report.at[i], o.to[i] = f.at[i] + d[i] * part;
                o.turned = part == 1.0f || !f.angry;
                o.yaw = o.turned ? e.report.yaw : f.yaw;
            }
            // The sister on her route: both games walk her the same way, so the one that is
            // ahead is held back a little and the other hurried. Where she stands in one game,
            // or goes another way, she is let be until she has caught up with her script.
            if (f.route && !o.move && far2 > 40.0f * 40.0f && far2 < 700.0f * 700.0f && e.pace > 30 && e.own > 30
                && e.legs[0] * e.went[0] + e.legs[1] * e.went[1] > 0.7f * std::hypot(e.legs[0], e.legs[1]) * std::hypot(e.went[0], e.went[1])) {
                const float part = 1.0f - std::exp(-1.5f * seconds);
                o.move = true, o.turned = false, o.yaw = f.yaw;
                for (int i = 0; i < 3; ++i) o.goal[i] = e.report.at[i], o.to[i] = f.at[i] + d[i] * part;
            }
            // In a fight always; one that wanders, while it is on the way to where it should be.
            const bool wanders = !there && !f.angry && e.closing && goes;
            o.stay = f.copies && ((there && f.angry) || wanders || cowers) && !f.acting && !(f.states & 10);
            // Walks and dashes carry the one who makes them. Here it is carried by the friend's
            // word alone: evenly from where it was put to where it is there, in the time
            // until the next word.
            float slides = 0;
            if (o.stay && far2 < 700.0f * 700.0f) {
                float off2 = 0;
                for (int i = 0; i < 3; ++i) off2 += (e.placed[i] - f.at[i]) * (e.placed[i] - f.at[i]);
                if (!e.glued || off2 > 250.0f * 250.0f) memcpy(e.placed, f.at, sizeof e.placed), e.glued = true, e.fromReport = 0;
                if (e.fromReport != e.reportAt) memcpy(e.from, e.placed, sizeof e.from), e.fromAt = now, e.fromReport = e.reportAt;
                const float t = (std::min)(1.0f, (now - e.fromAt) / kNextWord);
                off2 = 0;
                for (int i = 0; i < 3; ++i) {
                    e.placed[i] = e.from[i] + (e.report.at[i] - e.from[i]) * t;
                    o.to[i] = e.placed[i], o.goal[i] = e.report.at[i], off2 += (o.to[i] - f.at[i]) * (o.to[i] - f.at[i]);
                }
                o.move = off2 > 0.25f, o.turned = false, o.yaw = f.yaw;
                const float dx = e.report.at[0] - e.from[0], dy = e.report.at[1] - e.from[1];
                if (t < 1) slides = std::hypot(dx, dy) / (kNextWord * 0.001f);
                if (slides > 30) e.way = HeadingOf(static_cast<int16_t>(static_cast<int>(std::atan2(dy, dx) * 10430.378f) - f.yaw), e.way);
            } else e.glued = false;
            e.slide += (slides - e.slide) * (1.0f - std::exp(-15.0f * seconds));
            Legs(e, f, o, e.closing || (there && f.angry && !f.route), now);
            if (o.move) memcpy(e.stood, o.to, sizeof e.stood);
            // In a fight it looks at whom it is after in the friend's game, not in this one.
            if ((there && f.angry && !scene) || cowers || (goes && (o.move || o.stay) && !f.angry)) {
                const float off = static_cast<int16_t>(e.report.yaw - e.face);
                if (now - e.facedAt > 500 || std::fabs(off) > 16000) e.face = e.report.yaw;
                else e.face = static_cast<int16_t>(e.face + static_cast<int>(off * (1.0f - std::exp(-14.0f * seconds))));
                e.facedAt = now;
                o.turned = true, o.yaw = e.face;
            }
            if (o.stay && f.angry) {
                o.acts = true, o.act = e.report.act;
                o.actAt = (e.report.actAt & ~kActLoops) / 50.0f + (now - e.reportAt) * 0.001f;
                o.actLoops = (e.report.actAt & kActLoops) != 0;
                if (o.act && (f.act || o.act != e.lastAct)) o.walk = 0, e.walking = false, e.glidesSince = 0;
                e.lastAct = o.act;
            }
            if (f.throws && there) o.turned = true, o.yaw = e.report.yaw;
        }
        // Each game lets a body fall its own way. It ends up where it does in the game of
        // whoever struck the blow; that is the only one that knows how hard it was.
        if (alive) e.fellAt = 0, e.lived = true;
        else if (e.lived && !e.fellAt) e.fellAt = now;
        const bool own = e.mine && !e.killed;
        if (!alive && e.fellAt && now - e.fellAt < kBodyFalls && fresh && !f.fixed && !f.hacked &&
            (e.report.flags & kFellHere) && !(own && host_) && now - e.pushedAt >= 100) {
            float d[3], far2 = 0;
            for (int i = 0; i < 3; ++i) d[i] = e.report.at[i] - f.at[i], far2 += d[i] * d[i];
            if (far2 > 45.0f * 45.0f) {
                const float away = std::sqrt(far2), speed = (std::max)(300.0f, (std::min)(700.0f, away * 4));  // less does not get a body going that has come to rest
                o.push = true;
                for (int i = 0; i < 3; ++i) o.goal[i] = e.report.at[i], o.way[i] = d[i] / away * speed;
                e.pushedAt = now;
            }
        }
        return o;
    }

    // What to tell the other game about them, most useful first.
    std::vector<FoeReport> Reports(const std::vector<Foe>& foes) const
    {
        std::vector<FoeReport> out;
        for (const Foe& f : foes) {
            auto it = book_.find(f.id);
            if (it == book_.end()) continue;
            const Entry& e = it->second;
            uint8_t flags = static_cast<uint8_t>((e.byFriend ? kPlacedByFriend : 0) | (f.angry ? kAngry : 0) | (e.dead ? kDead : 0) |
                                                 (f.fixed ? kFixed : 0) | (f.hacked ? kHacked : 0) | (e.hackedHere ? kHackedHere : 0) | ((f.hacked ? e.off : f.off) ? kOff : 0) |
                                                 (f.health <= 0 && e.lived && e.mine && !e.killed ? kFellHere : 0));
            if (!host_ && !e.tell && !f.states && !f.off && f.marked <= 0 && !f.angry && !f.ready && e.byFriend && !(flags & kFellHere)) continue;  // the host places that one
            FoeReport r = {f.id, {f.at[0], f.at[1], f.at[2]}, f.yaw, f.health, flags, static_cast<uint8_t>((f.states & kStates4) | (f.stance & 3) << kStanceAt | (f.sister ? kIsSister : 0) | (f.ready ? kIsReady : 0) | (f.route && f.cowers ? kCowers : 0)), e.turns, {}};
            for (int i = 0; i < 4; ++i)
                if (i == 0 && f.marked > 0) r.marked = static_cast<uint8_t>((std::max)(1.0f, (std::min)(255.0f, f.marked * 4)));
            for (int i = 0; i < 4; ++i)
                if (f.states & 1 << i) r.left[i] = static_cast<uint8_t>((std::max)(1.0f, (std::min)(255.0f, f.left[i] * 10)));
            if ((f.copies || (f.route && f.cowers)) && f.angry) r.act = f.act, r.actAt = static_cast<uint16_t>((std::min)(32000.0f, f.actAt * 50)) | (f.actLoops ? kActLoops : 0);
            out.push_back(r);
        }
        // Killed in this visit and already gone from the level.
        for (const auto& p : book_)
            if (host_ && p.second.killed | p.second.mine && p.second.dead) {
                bool listed = false;
                for (const FoeReport& r : out) listed |= r.id == p.first;
                if (!listed) out.push_back({p.first, {}, 0, 0, kDead, 0, 0, {}});
            }
        return out;
    }

    void Take(const FoeReport& r, uint64_t now)
    {
        for (float v : r.at) if (!std::isfinite(v) || std::fabs(v) > 1e6f) return;
        if (!std::isfinite(r.health) || (book_.size() > 2000 && !book_.count(r.id))) return;
        Entry& e = book_[r.id];
        if (!e.reported) e.firstAt = now;
        if (!heardAt_ || now - heardAt_ > 700) heardSince_ = now;
        heardAt_ = now;
        // How fast it goes in the friend's game.
        if (!e.reported || now - e.reportAt > 700) e.pace = 0, e.pacedAt = now;
        else if (now - e.pacedAt >= 60) {
            for (int i = 0; i < 2; ++i) e.went[i] += (r.at[i] - e.pacedFrom[i] - e.went[i]) * 0.5f;
            if (std::hypot(e.went[0], e.went[1]) > 1)
                e.side = HeadingOf(static_cast<int16_t>(static_cast<int>(std::atan2(e.went[1], e.went[0]) * 10430.378f) - r.yaw), e.side);
            const float gone = std::hypot(r.at[0] - e.pacedFrom[0], r.at[1] - e.pacedFrom[1]) / ((now - e.pacedAt) * 0.001f);
            e.pace += ((gone > 900 ? 0 : gone) - e.pace) * 0.4f, e.pacedAt = now;
        }
        if (e.pacedAt == now) memcpy(e.pacedFrom, r.at, sizeof e.pacedFrom);
        e.report = r;
        e.reported = true;
        e.reportAt = now;
    }

    // Damage crosses reliably, in order; the number says how far the host has got.
    std::vector<FoeHurt> Hurts() const { return {unsent_.begin(), unsent_.end()}; }
    void HurtsArrived(uint32_t upTo) { while (!unsent_.empty() && static_cast<int32_t>(unsent_.front().number - upTo) <= 0) unsent_.pop_front(); }
    uint32_t HurtsTaken() const { return taken_; }
    // The two games begin a book each for themselves. The guest's has a number of its
    // own, so that the host counts anew when that one began again, or its own did. The
    // first hit told of is always the oldest the host has not confirmed.
    uint32_t visit = 0;
    uint32_t First() const { return unsent_.empty() ? numbered_ + 1 : unsent_.front().number; }
    bool Visit(uint32_t guests, uint32_t first)
    {
        if (!host_ || !guests || guests == visit) return false;
        visit = guests, taken_ = first - 1;
        return true;
    }
    void TakeHurt(const FoeHurt& h)
    {
        if (!host_ || h.number != taken_ + 1 || !std::isfinite(h.amount) || h.amount < 0) return;
        taken_ = h.number;
        if (book_.size() > 2000 && !book_.count(h.id)) return;
        book_[h.id].hurts.push_back(h);
    }
    // Told of by the friend's game for a while, but not here.
    std::vector<FoeReport> Missing(uint64_t now, uint64_t since) const
    {
        std::vector<FoeReport> out;
        for (const auto& p : book_) {
            const Entry& e = p.second;
            if (e.reported && !(e.report.flags & kDead) && now - e.reportAt < 700 && now - e.firstAt > since && (!e.known || now - e.seenAt > since))
                out.push_back(e.report);
        }
        return out;
    }
    // Here, alive, and never told of although the friend's game does tell of others.
    bool OnlyHere(const Foe& f, uint64_t now, uint64_t since) const
    {
        auto it = book_.find(f.id);
        return it != book_.end() && f.health > 0 && !it->second.reported && it->second.knownAt && now - it->second.knownAt > since && now - heardAt_ < 700 && heardAt_;
    }
    // Here, alive, and told of once, but no more although the friend's game goes on telling of others.
    bool LostThere(const Foe& f, uint64_t now, uint64_t since) const
    {
        auto it = book_.find(f.id);
        return it != book_.end() && f.health > 0 && Lost(it->second, now, since);
    }
    // Gone from this game between two frames, last seen alive. Machines go the moment
    // they blow up. A bot also leaves by itself, so that one only counts right after a hit.
    // Returns whether it counts as dead, in both games.
    bool Vanished(uint64_t id, bool fixed, uint64_t now)
    {
        auto it = book_.find(id);
        if (it == book_.end() || it->second.dead) return false;
        Entry& e = it->second;
        const uint64_t hit = (std::max)(e.hurtAt[0], e.hurtAt[1]);
        if (!fixed && !(hit && now - hit < 3000)) return false;
        e.dead = true;
        if (e.killed) return false;  // the friend's game knows
        e.mine = true;
        if (!host_) Tell(id, 0, true, now);
        else news_ = true;
        return true;
    }
    // The friend's side, now and then: what died here but goes on living in the host's
    // game is told of again. Not while either has just come into the level.
    int Again(uint64_t now)
    {
        if (host_ || !unsent_.empty() || !heardAt_ || now - heardAt_ > 700 || now - heardSince_ < 40000) return 0;
        int n = 0;
        for (auto& p : book_) {
            Entry& e = p.second;
            const bool odd = e.dead && e.mine && !e.killed && e.reported && now - e.reportAt < 700 && !(e.report.flags & kDead);
            if (!odd) { e.oddSince = 0; continue; }
            if (!e.oddSince) e.oddSince = now;
            if (now - e.oddSince < 3000 || e.retold >= 5) continue;
            e.oddSince = now, ++e.retold, ++n;
            Tell(p.first, 0, true, now);
        }
        return n;
    }
    // What the two games do not agree on, once it has lasted; for the log. Null: nothing new.
    const char* Drift(const Foe& f, uint64_t now, float& far_)
    {
        static const char* const kWhat[] = {nullptr, "is dead for your friend, alive here", "is alive for your friend, dead here", "is hacked in one game only",
                                            "has another health", "stands elsewhere"};
        auto it = book_.find(f.id);
        if (it == book_.end()) return nullptr;
        Entry& e = it->second;
        int what = 0;
        far_ = 0;
        if (e.reported && now - e.reportAt < 700) {
            const FoeReport& r = e.report;
            const bool there = !(r.flags & kDead);
            for (int i = 0; i < 3; ++i) far_ += (r.at[i] - f.at[i]) * (r.at[i] - f.at[i]);
            far_ = std::sqrt(far_);
            if (f.health > 0 && !there) what = 1;
            else if (f.health <= 0 && there) what = 2;
            else if (f.health > 0 && f.hacked != ((r.flags & kHacked) != 0)) what = 3;
            else if (f.health > 0 && std::fabs(f.health - r.health) > 5) what = 4;
            else if (f.health > 0 && !f.fixed && far_ > 400) what = 5;
        }
        if (what != e.drift) { e.drift = what, e.driftSince = now, e.driftSaid = false; return nullptr; }
        if (!what || e.driftSaid || now - e.driftSince < 4000) return nullptr;
        e.driftSaid = true;
        return kWhat[what];
    }
    // She waits to be chosen for in the friend's game, for a while already, but not here.
    bool ReadyThere(const Foe& f, uint64_t now)
    {
        auto it = book_.find(f.id);
        if (it == book_.end()) return false;
        Entry& e = it->second;
        const bool there = f.sister && f.health > 0 && !f.ready && e.reported && now - e.reportAt < 700 && !(e.report.flags & kDead) && (e.report.states & kIsReady);
        if (!there) { e.readySince = 0; return false; }
        if (!e.readySince) e.readySince = now;
        if (now - e.readySince < 4000 || e.readies >= 3) return false;
        e.readySince = now, ++e.readies;
        return true;
    }
    // Its walk was cut short, as by something its own game has it do.
    void WalkEnded(uint64_t id) { auto it = book_.find(id); if (it != book_.end()) it->second.walking = false, it->second.glidesSince = 0; }
    void Forget(uint64_t id) { book_.erase(id); }

    bool FriendsBot(const Foe& f) const  // here only because the friend hacked it
    {
        auto it = book_.find(f.id);
        return it != book_.end() && f.hacked && !f.off && !f.fixed && f.health > 0 && !it->second.hackedHere;
    }
    bool StillTheirs(const Foe& f, uint64_t now) const  // on the players' side here because it is so in the friend's game
    {
        auto it = book_.find(f.id);
        return it != book_.end() && f.hacked && !it->second.hackedHere && it->second.reported && now - it->second.reportAt < 700 &&
               (it->second.report.flags & kHacked);
    }
    // A machine on the players' side shoots in both games, but its shots count in one:
    // a bot's where its player is, a turret's in the game of the player nearer to it.
    bool ShotsCount(const Foe& f, const float me[3], const float* kin) const
    {
        if (!kin || !f.hacked) return true;
        if (!f.fixed) {
            auto it = book_.find(f.id);
            return it == book_.end() || it->second.hackedHere || !(it->second.report.flags & kHackedHere);
        }
        float mine = 0, theirs = 0;
        for (int i = 0; i < 3; ++i) mine += (f.at[i] - me[i]) * (f.at[i] - me[i]), theirs += (f.at[i] - kin[i]) * (f.at[i] - kin[i]);
        return mine < theirs || (mine == theirs && host_);
    }
    bool PlacedByFriend(uint64_t id) const { auto it = book_.find(id); return it != book_.end() && it->second.byFriend; }

private:
    struct State {
        float had = 0, theirs = 0;  // seconds left here and there, the last time
        bool cut = false, ran = false;
        int tries = 0;
        uint64_t at = 0;
    };
    struct Entry {
        bool closing = false, known = false, dead = false, mine = false, killed = false, reported = false, byFriend = false, wasHacked = false, tell = false, hackedYet = false, hackedHere = false;
        float seen = 0;
        uint64_t firstAt = 0, knownAt = 0;  // first told of; first seen here
        uint64_t angerAt = 0, apartSince = 0, seenAt = 0, reportAt = 0, killAt = 0, hurtAt[2] = {}, ownerAt = 0;
        int16_t face = 0;           // as shown here
        uint64_t facedAt = 0, astraySince = 0;
        uint64_t deadAt = 0, fellAt = 0, pushedAt = 0;
        bool lived = false, driftSaid = false, walking = false;
        float pace = 0, own = 0, pacedFrom[3] = {}, stood[3] = {}, went[2] = {}, legs[2] = {}, slide = 0, placed[3] = {}, from[3] = {};
        bool glued = false;
        uint64_t fromAt = 0, fromReport = 0;
        Heading side = kForward, way = kForward;
        uint32_t lastAct = 0;
        uint64_t pacedAt = 0, glidesSince = 0, readySince = 0, markAt = 0, sleepAt = 0, upSince = 0;
        int readies = 0;
        int drift = 0, retold = 0;
        uint64_t driftSince = 0, oddSince = 0;
        int kills = 0, hacks = 0, sleeps = 0;
        State state[4];
        uint64_t hackAt = 0, hackedAt = 0, hackedSince = 0, offAt = 0;
        bool off = false, offYet = false;  // as it should be; as it was last frame
        uint8_t turns = 0;                 // how often it was switched
        int offAsks = 0;
        FoeReport report = {};
        std::vector<FoeHurt> hurts;
    };

    // Its own game thinks it stands still while it is moved: it would glide.
    static void Legs(Entry& e, const Foe& f, FoeOrder& o, bool led, uint64_t now)
    {
        const float pace = o.stay ? e.slide : e.pace;
        if (!led || f.acting || (f.states & 10) || pace < 20) e.walking = false, e.glidesSince = 0;
        else if (!e.walking) {
            if (pace < 35 || (!o.stay && (!o.move || e.own > e.pace * 0.4f))) e.glidesSince = 0;
            else if (!e.glidesSince) e.glidesSince = now;
            else if (now - e.glidesSince > (f.copies ? 80u : 250u)) e.walking = true;
        }
        o.walk = e.walking ? pace : 0, o.side = o.stay ? e.way : e.side;
    }

    // The host settles whose game places it: the player who last hurt it, or else the
    // one it is after while the other game has it calm, or else whoever is clearly nearer.
    void Decide(Entry& e, const Foe& f, const float me[3], const float* kin, uint64_t now)
    {
        if (down_[0] != down_[1]) {  // only one of the two is on their feet: that one it is
            if (e.byFriend != down_[0]) e.byFriend = down_[0], e.ownerAt = now;
            return;
        }
        if (e.ownerAt && now - e.ownerAt < 1000) return;
        const bool escorted = escorted_.count(f.id) != 0;  // hers is the nearer player, whoever shoots at her
        float mine = 0, theirs = 0;
        for (int i = 0; i < 3; ++i) mine += (f.at[i] - me[i]) * (f.at[i] - me[i]), theirs += (f.at[i] - kin[i]) * (f.at[i] - kin[i]);
        bool friends = e.byFriend;
        // Not in the middle of a move, or it breaks off.
        if (f.copies && (e.byFriend ? e.report.act : f.act) && e.ownerAt && now - e.ownerAt < 6000) return;
        const bool told = e.reported && now - e.reportAt < 700, there = told && (e.report.flags & kAngry);
        uint64_t last = e.hurtAt[0] > e.hurtAt[1] ? e.hurtAt[0] : e.hurtAt[1];
        if (escorted) friends = theirs < mine * 0.5f || (friends && !(mine < theirs * 0.5f));
        else if (last && now - last < 6000) friends = e.hurtAt[1] > e.hurtAt[0];
        else if (f.angry != there && (told || f.angry)) friends = there;
        else if (theirs < mine * 0.5f) friends = true;
        else if (mine < theirs * 0.5f) friends = false;
        if (friends != e.byFriend) e.byFriend = friends, e.ownerAt = now;
    }

    bool Lost(const Entry& e, uint64_t now, uint64_t since) const
    {
        return e.reported && !(e.report.flags & kDead) && now - e.reportAt > since && heardAt_ && now - heardAt_ < 700 && now - heardSince_ > since;
    }
    void Tell(uint64_t id, float amount, bool kill, uint64_t)
    {
        if (unsent_.size() < 500) unsent_.push_back({++numbered_, id, amount, static_cast<uint8_t>(kill)});
    }

    bool host_, news_ = false, down_[2] = {};
    uint64_t heardAt_ = 0, heardSince_ = 0;  // the last word of any; since when without a gap
    std::map<uint64_t, Entry> book_;
    std::set<uint64_t> escorted_;
    std::deque<FoeHurt> unsent_;
    uint32_t numbered_ = 0, taken_ = 0;
};
