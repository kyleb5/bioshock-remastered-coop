#pragma once
// Enemies the two games share. Both games think for every enemy; the host's
// count of its health is the true one, and the game of the player it is busy
// with says where it stands. This part is only the bookkeeping: no game calls.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <vector>

constexpr uint8_t kPlacedByFriend = 1, kAngry = 2, kDead = 4, kFixed = 8, kHacked = 16, kHackedHere = 32, kOff = 64;  // FoeReport.flags; kHackedHere: by this very player

#pragma pack(push, 1)
struct FoeReport { uint64_t id; float at[3]; int16_t yaw; float health; uint8_t flags, states, turns; };
struct FoeHurt { uint32_t number; uint64_t id; float amount; uint8_t kill; };
#pragma pack(pop)

struct Foe {                    // as it is in this game, this frame
    uint64_t id = 0;            // the same in both games
    float at[3] = {};
    int16_t yaw = 0;
    float health = 0;
    bool angry = false;         // fighting, rather than waiting or acting out a scene
    bool fixed = false;         // a turret or camera: never moved
    bool acting = false;        // part of a scene that plays out by itself in each game
    bool hacked = false;        // a machine on the players' side
    bool off = false;           // such a bot, switched off with the use key
    bool throws = false;        // a bomb thrower: faces the same way in both games
    uint8_t states = 0;         // on fire, frozen, enraged, shocked: one bit each
};

struct FoeOrder {               // what to do to it in this game
    float health = -1;          // set it to this; below 0 leaves it
    bool kill = false, anger = false, move = false, hack = false;
    uint8_t states = 0;         // to bring about here
    bool turn = false;          // switch the bot off, or on again
    float to[3] = {};           // part of the way
    float goal[3] = {};         // where it is in the other game
    int16_t yaw = 0;
    bool turned = false;        // and facing that way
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
struct Sister { uint32_t object; uint64_t id; float at[3]; bool ready, open; };  // ready: may be chosen now; open: nobody has yet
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
        waiting_.push_back({c, now});
        return true;
    }
    bool Waiting() const { return !waiting_.empty(); }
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
        for (const Sister& s : here) if (s.id == w.what.sister && s.open && (s.ready || waited > 8000)) pick = &s;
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
    struct Wait { SisterChoice what; uint64_t since; };
    static float Apart(const float a[3], const float b[3]) { return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }
    void Note(uint64_t id, const float at[3], uint64_t now) { done_.push_back({id, {at[0], at[1], at[2]}, now}); }
    std::vector<Done> done_;
    std::deque<Wait> waiting_;
    uint64_t last_ = 0;
};

class FoeBook {
public:
    explicit FoeBook(bool host) : host_(host) {}

    // One frame: what this game has, and where the two players are. `kin` is null
    // while the friend is not in this level.
    FoeOrder Step(const Foe& f, const float me[3], const float* kin, uint64_t now, float seconds)
    {
        Entry& e = book_[f.id];
        FoeOrder o;
        const bool alive = f.health > 0;
        const bool first = !e.known;
        if (first) e.knownAt = now, e.known = true, e.seen = f.health, e.dead = !alive;
        e.seenAt = now;

        // Damage done here since the last frame.
        if (kin && !e.dead) {
            float lost = e.seen - f.health;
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
                if (h.kill || left <= 0) o.kill = true;
                else o.health = left;
                o.anger = !f.angry;
            }
            e.hurts.clear();
            if (o.kill) o.health = -1, e.dead = true, o.anger = false;
            else if (o.health >= 0) e.seen = o.health;
            Decide(e, f, me, kin, now);
        } else if (e.reported && now - e.reportAt < 3000) {
            e.byFriend = !(e.report.flags & kPlacedByFriend);  // the host's word for "friend" is me
            if (!(e.report.flags & kDead)) e.deadAt = 0;
            else if (!e.deadAt) e.deadAt = now;
            // Someone who dies in a scene does so in this game's scene too, a little later.
            if ((e.report.flags & kDead) && alive) o.kill = !f.acting || now - e.deadAt > 20000;
            else if (alive && !e.dead) {
                float want = e.report.health;
                for (const FoeHurt& h : unsent_) if (h.id == f.id) want -= h.amount;
                if (want > 0 && std::fabs(want - f.health) > 0.5f) o.health = e.seen = want;
            }
        }
        if (o.kill) {
            // Some cannot die yet; ask again now and then, not every frame.
            if (now - e.killAt < 1500 || e.kills >= 4) o.kill = false;
            else e.killAt = now, ++e.kills;
        }
        if (o.kill) e.killed = true;

        const bool fresh = e.reported && now - e.reportAt < 700;
        // On fire, frozen, enraged or shocked by the friend: here too, once. It passes in
        // each game by itself, and counts as new only after it was over in both.
        if (alive) e.states |= f.states;
        if (alive && fresh && !(e.report.flags & kDead)) {
            o.states = e.report.states & ~e.states;
            e.states = (e.states | o.states) & (e.report.states | f.states);
        } else {
            e.states &= f.states;  // no word of it any more: over there
        }
        // Hacked by the friend: on this player's side as well. Asked a few times, as
        // one far away may not be listening yet; not for ever, scripts can undo a hack.
        if (alive && fresh && (e.report.flags & kHacked) && !f.hacked && !e.wasHacked && e.hacks < 5 && now - e.hackAt > 1500)
            o.hack = true, e.hackAt = now, ++e.hacks;
        e.wasHacked |= f.hacked;
        // Switched off or on by either player: the last one to do it counts, and it
        // then flies with the one who switched it on.
        const int newer = static_cast<int8_t>(e.report.turns - e.turns);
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
            o.move = true;
            for (int i = 0; i < 3; ++i) o.goal[i] = e.report.at[i], o.to[i] = f.at[i] + (e.report.at[i] - f.at[i]) * part;
            o.yaw = f.yaw;
        }
        if (f.hacked) e.hackedAt = now;
        e.tell = f.hacked || (e.hackedAt && now - e.hackedAt < 3000);  // also when it is over
        if (fresh && !f.hacked && !(e.report.flags & kHacked)) e.wasHacked = false, e.hacks = 0;  // over in both games
        if (alive && fresh && !f.fixed && !f.hacked && !(e.report.flags & kHacked) && e.byFriend && !(e.report.flags & kDead)) {
            float d[3], far2 = 0;
            for (int i = 0; i < 3; ++i) d[i] = e.report.at[i] - f.at[i], far2 += d[i] * d[i];
            const bool there = (e.report.flags & kAngry) != 0;
            if (there && !f.angry && now - e.angerAt > 1000) o.anger = true, e.angerAt = now;
            // Fights stay together all the time, and calm ones nearly so. One in a scene is
            // left to it, as it plays out by itself in each game, unless it has strayed far.
            const float loose = f.acting ? 250.0f : 100.0f, close = f.acting ? 60.0f : 35.0f;
            if (far2 < loose * loose) e.apartSince = 0;
            else if (!e.apartSince) e.apartSince = now;
            if (far2 < close * close) e.closing = false;
            else if (e.apartSince && now - e.apartSince > (f.acting ? 4000u : 500u)) e.closing = true;
            if (((there && f.angry) || e.closing) && far2 > 30.0f * 30.0f) {
                float part = far2 > 700.0f * 700.0f ? 1.0f : 1.0f - std::exp(-5.0f * seconds);
                o.move = true;
                for (int i = 0; i < 3; ++i) o.goal[i] = e.report.at[i], o.to[i] = f.at[i] + d[i] * part;
                o.turned = part == 1.0f || !f.angry;
                o.yaw = o.turned ? e.report.yaw : f.yaw;
            }
            if (f.throws && there) o.turned = true, o.yaw = e.report.yaw;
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
                                                 (f.fixed ? kFixed : 0) | (f.hacked ? kHacked : 0) | (e.hackedHere ? kHackedHere : 0) | (e.off && f.hacked ? kOff : 0));
            if (!host_ && !e.tell && !f.states && !f.angry && e.byFriend) continue;  // the host places that one
            out.push_back({f.id, {f.at[0], f.at[1], f.at[2]}, f.yaw, f.health, flags, f.states, e.turns});
        }
        // Killed in this visit and already gone from the level.
        for (const auto& p : book_)
            if (host_ && p.second.killed | p.second.mine && p.second.dead) {
                bool listed = false;
                for (const FoeReport& r : out) listed |= r.id == p.first;
                if (!listed) out.push_back({p.first, {}, 0, 0, kDead, 0, 0});
            }
        return out;
    }

    void Take(const FoeReport& r, uint64_t now)
    {
        for (float v : r.at) if (!std::isfinite(v) || std::fabs(v) > 1e6f) return;
        if (!std::isfinite(r.health) || (book_.size() > 2000 && !book_.count(r.id))) return;
        Entry& e = book_[r.id];
        if (!e.reported) e.firstAt = now;
        heardAt_ = now;
        e.report = r;
        e.reported = true;
        e.reportAt = now;
    }

    // Damage crosses reliably, in order; the number says how far the host has got.
    std::vector<FoeHurt> Hurts() const { return {unsent_.begin(), unsent_.end()}; }
    void HurtsArrived(uint32_t upTo) { while (!unsent_.empty() && static_cast<int32_t>(unsent_.front().number - upTo) <= 0) unsent_.pop_front(); }
    uint32_t HurtsTaken() const { return taken_; }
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
    struct Entry {
        bool closing = false, known = false, dead = false, mine = false, killed = false, reported = false, byFriend = false, wasHacked = false, tell = false, hackedYet = false, hackedHere = false;
        float seen = 0;
        uint64_t firstAt = 0, knownAt = 0;  // first told of; first seen here
        uint64_t angerAt = 0, apartSince = 0, seenAt = 0, reportAt = 0, killAt = 0, hurtAt[2] = {}, ownerAt = 0;
        uint64_t deadAt = 0;
        int kills = 0, hacks = 0;
        uint8_t states = 0;  // there now, or brought about and not over yet
        uint64_t hackAt = 0, hackedAt = 0, hackedSince = 0, offAt = 0;
        bool off = false, offYet = false;  // as it should be; as it was last frame
        uint8_t turns = 0;                 // how often it was switched
        int offAsks = 0;
        FoeReport report = {};
        std::vector<FoeHurt> hurts;
    };

    // The host settles whose game places it: the player who last hurt it, or else the
    // one it is after while the other game has it calm, or else whoever is clearly nearer.
    void Decide(Entry& e, const Foe& f, const float me[3], const float* kin, uint64_t now)
    {
        if (e.ownerAt && now - e.ownerAt < 1000) return;
        float mine = 0, theirs = 0;
        for (int i = 0; i < 3; ++i) mine += (f.at[i] - me[i]) * (f.at[i] - me[i]), theirs += (f.at[i] - kin[i]) * (f.at[i] - kin[i]);
        bool friends = e.byFriend;
        const bool told = e.reported && now - e.reportAt < 700, there = told && (e.report.flags & kAngry);
        uint64_t last = e.hurtAt[0] > e.hurtAt[1] ? e.hurtAt[0] : e.hurtAt[1];
        if (last && now - last < 6000) friends = e.hurtAt[1] > e.hurtAt[0];
        else if (f.angry != there && (told || f.angry)) friends = there;
        else if (theirs < mine * 0.5f) friends = true;
        else if (mine < theirs * 0.5f) friends = false;
        if (friends != e.byFriend) e.byFriend = friends, e.ownerAt = now;
    }

    void Tell(uint64_t id, float amount, bool kill, uint64_t)
    {
        if (unsent_.size() < 500) unsent_.push_back({++numbered_, id, amount, static_cast<uint8_t>(kill)});
    }

    bool host_, news_ = false;
    uint64_t heardAt_ = 0;
    std::map<uint64_t, Entry> book_;
    std::deque<FoeHurt> unsent_;
    uint32_t numbered_ = 0, taken_ = 0;
};
