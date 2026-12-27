// Telekinesis: what one player holds, and what they throw, moves the same in the friend's game.
// The copy here is for show: what it hits counts in the game of the player who threw it.
#include "shared.h"
#include "dumper.h"
#include "script.h"
#include "carry.h"

#include <algorithm>
#include <mutex>

namespace {

enum { kActive, kTarget, kState, kLocation, kDamager, kWhen, kFuse, kEnd, kAfter, kOuter, kInner, kNear, kLevel, kTime, kFields };
Field g_f[kFields] = {{"ShockPlayer", "ActiveAbility", 0}, {"TelekinesisAbility", "Target", 0}, {"TelekinesisAbility", "State", 0}, {"Actor", "Location", 0},
                      {"ShockProjectile", "Damager", 0}, {"ExplosiveProjectile", "ExplodeOnNextImpact", 0}, {"ExplosiveProjectile", "bShouldStartFuseOnImpact", 0},
                      {"ExplosiveProjectile", "FuseEndTime", 0}, {"ExplosiveProjectile", "FuseTime", 0}, {"ExplosiveProjectile", "OuterDamageRadius", 0},
                      {"ExplosiveProjectile", "InnerDamageRadius", 0}, {"ExplosiveProjectile", "ExplodeNearOtherPawnsRadius", 0}, {"Actor", "Level", 0}, {"LevelInfo", "TimeSeconds", 0}};
struct Bit { const char* path; Field field; uint32_t mask; };
Bit g_deleted = {"Engine.Actor.bDeleteMe", {"Actor", "bDeleteMe", 0}, 0}, g_exploded = {"ShockGame.ExplosiveProjectile.HasExploded", {"ExplosiveProjectile", "HasExploded", 0}, 0};
enum { kSetLocation, kSetSpeed, kGetSpeed, kExplode, kGetAbility, kCalls };
const char* const kCallNames[kCalls] = {"SetLocation", "HavokSetLinearVelocity", "HavokGetLinearVelocity", "ExplodeOnNextTick", "GetActiveAbility"};
int g_call[kCalls];

struct Known { uint32_t object = 0, cls = 0; int name = 0, suffix = 0; };
struct Bomb { uint64_t tag; Known it; uint64_t since; };
struct Copy { uint64_t id; Known it; bool bomb; Carried last; float shown[3]; uint64_t heardAt; };

std::mutex g_lock;  // everything below
bool g_ready = false, g_together = false;
uint64_t g_togetherAt = 0;
uint32_t g_forPlayer = 0;
std::vector<Bomb> g_bombs;      // in the air
std::vector<Carried> g_tell, g_heard;
std::vector<Copy> g_copies;     // what the friend holds
std::vector<uint64_t> g_wants;  // bombs the friend holds that are not here any more
CarryHand g_hand;
Known g_mine;
float g_mineAt[3];
bool g_mineBomb = false;

uint32_t Get(uint32_t at) { uint32_t v = 0; Peek(&v, at, 4); return v; }
float GetF(uint32_t at) { float v = 0; Peek(&v, at, 4); return v == v ? v : 0; }
void Put(uint32_t at, uint32_t v) { *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(at)) = v; }
void PutF(uint32_t at, float v) { *reinterpret_cast<float*>(static_cast<uintptr_t>(at)) = v; }
Known Note(uint32_t o) { return {o, ClassOf(o), NameNumber(o), NameSuffix(o)}; }
bool Is(uint32_t o, const Bit& b) { return (Get(o + b.field.at) & b.mask) != 0; }
bool There(const Known& k, bool bomb)
{
    return k.object && ClassOf(k.object) == k.cls && NameNumber(k.object) == k.name && NameSuffix(k.object) == k.suffix && !Is(k.object, g_deleted) &&
           !(bomb && Is(k.object, g_exploded));
}
float Time(uint32_t o) { return GetF(Get(o + g_f[kLevel].at) + g_f[kTime].at); }
void Go(uint32_t o, const float at[3], const float way[3])
{
    ScriptCall(o, g_call[kSetLocation], Code().Vector(at).Bool(true));
    ScriptCall(o, g_call[kSetSpeed], Code().Vector(way));
}

// This player's hand.
void Mine(uint32_t player, uint64_t now)
{
    uint32_t target = 0;
    const uint32_t kind = Get(player + g_f[kActive].at);
    char path[128] = "";
    if (kind) PathText(kind, path, sizeof path);
    if (strstr(path, "Telekinesis")) {
        uint32_t ability[64] = {};
        if (ScriptCall(player, g_call[kGetAbility], Code(), ability) && ability[0] && IsKind(ability[0], "TelekinesisAbility")) {
            const uint32_t state = Get(ability[0] + g_f[kState].at) & 255;
            if (state == 1 || state == 2) target = Get(ability[0] + g_f[kTarget].at);  // on its way to the hand, or in it
        }
    }
    uint64_t id = 0;
    bool bomb = false;
    if (target) {
        for (const Bomb& b : g_bombs) if (b.it.object == target && There(b.it, true)) id = b.tag, bomb = true;
        if (!id) id = ThingsIdOf(target);
        for (size_t i = 0; id && i < g_copies.size(); ++i) if (g_copies[i].id == id) g_copies.erase(g_copies.begin() + i--);  // taken out of the friend's hand
    }
    const bool there = There(g_mine, g_mineBomb);
    if (there) Peek(g_mineAt, g_mine.object + g_f[kLocation].at, sizeof g_mineAt);
    const uint8_t tell = g_hand.Step(id, there, bomb, now);
    if (!tell) return;
    if (id && g_hand.Id() == id && (g_mine.object != target)) {
        g_mine = Note(target), g_mineBomb = bomb;
        Peek(g_mineAt, target + g_f[kLocation].at, sizeof g_mineAt);
        PathText(target, path, sizeof path);
        Log("carry: you hold %s_%d", path, NameSuffix(target));
    }
    Carried c = {g_hand.Id(), tell, {g_mineAt[0], g_mineAt[1], g_mineAt[2]}, {}, 0, 0, 0, 0, 0};
    if (tell != Carried::kGone) {
        const uint32_t o = g_mine.object;
        float speed[64] = {};
        if (tell == Carried::kLoose && ScriptCall(o, g_call[kGetSpeed], Code(), speed)) memcpy(c.way, speed, sizeof c.way);
        if (g_mineBomb) {
            c.when = Get(o + g_f[kWhen].at) & 3, c.fuse = Get(o + g_f[kFuse].at) & 1;
            c.after = GetF(o + g_f[kAfter].at), c.near_ = GetF(o + g_f[kNear].at);
            const float end = GetF(o + g_f[kEnd].at), time = Time(o);
            c.left = end > time ? end - time : 0;
        }
        if (tell == Carried::kLoose) Log("carry: thrown at %.0f %.0f %.0f", c.way[0], c.way[1], c.way[2]);
    } else Log("carry: it went off at %.0f %.0f %.0f", c.at[0], c.at[1], c.at[2]);
    if (Sound(c) && g_tell.size() < 100) g_tell.push_back(c);
}

// What sets the copy off, and how far it reaches: nobody is hurt by it.
void Tame(const Copy& c, bool held)
{
    const uint32_t o = c.it.object;
    Put(o + g_f[kWhen].at, (Get(o + g_f[kWhen].at) & ~3u) | (held ? 0 : c.last.when & 3));
    Put(o + g_f[kFuse].at, (Get(o + g_f[kFuse].at) & ~1u) | (held ? 0 : c.last.fuse & 1));
    PutF(o + g_f[kAfter].at, c.last.after);
    PutF(o + g_f[kNear].at, held ? 0 : c.last.near_);
    PutF(o + g_f[kOuter].at, 1), PutF(o + g_f[kInner].at, 1);
    const bool counting = GetF(o + g_f[kEnd].at) > 0;
    if (held ? counting : counting || c.last.left > 0) PutF(o + g_f[kEnd].at, Time(o) + (held ? 5 : c.last.left > 0 ? c.last.left : 5));
}

void Theirs(uint64_t now, float seconds)
{
    static const float kStill[3] = {};
    for (const Carried& h : g_heard) {
        auto c = std::find_if(g_copies.begin(), g_copies.end(), [&](const Copy& x) { return x.id == h.id; });
        if (c == g_copies.end()) {
            if (h.id == g_hand.Id() && There(g_mine, g_mineBomb)) continue;  // both reached for it: each has their own
            Copy n = {h.id, {}, false, h, {h.at[0], h.at[1], h.at[2]}, now};
            for (const Bomb& b : g_bombs) if (b.tag == h.id) n.it = b.it, n.bomb = true;
            if (!n.bomb) {
                const uint32_t o = ThingsObject(h.id);
                if (o) n.it = Note(o);
            }
            if (!There(n.it, n.bomb)) {
                if (h.state == Carried::kHeld && std::find(g_wants.begin(), g_wants.end(), h.id) == g_wants.end() && g_wants.size() < 10) g_wants.push_back(h.id);
                continue;
            }
            Peek(n.shown, n.it.object + g_f[kLocation].at, sizeof n.shown);
            g_copies.push_back(n);
            c = g_copies.end() - 1;
            Log("carry: your friend holds %s", n.bomb ? "a bomb" : "a thing");
        }
        c->last = h, c->heardAt = now;
        if (!There(c->it, c->bomb)) { g_copies.erase(c); continue; }
        if (h.state == Carried::kHeld) continue;
        const uint32_t o = c->it.object;
        if (c->bomb) Tame(*c, h.state != Carried::kLoose);
        Go(o, h.at, h.state == Carried::kLoose ? h.way : kStill);
        if (!c->bomb) ThingsCarried(h.id, h.at);
        Log(h.state == Carried::kLoose ? "carry: your friend threw it" : "carry: it went off for your friend");
        if (h.state == Carried::kGone) {
            if (c->bomb) ScriptCall(o, g_call[kExplode], Code());
            g_copies.erase(c);
        }
    }
    g_heard.clear();
    for (size_t i = 0; i < g_copies.size();) {
        Copy& c = g_copies[i];
        const uint64_t quiet = now - c.heardAt;
        if (!There(c.it, c.bomb) || (c.last.state == Carried::kLoose && quiet > 10000)) { g_copies.erase(g_copies.begin() + i); continue; }
        if (c.last.state == Carried::kHeld) {
            if (quiet > 3000) {  // no word of it any more: it drops
                c.last.state = Carried::kLoose;
                c.last.left = 5;
                if (c.bomb) Tame(c, false);
                continue;
            }
            const float part = 1 - std::exp(-15 * seconds);
            for (int k = 0; k < 3; ++k) c.shown[k] += (c.last.at[k] - c.shown[k]) * part;
            if (c.bomb) Tame(c, true);
            else ThingsCarried(c.id, c.shown);
            Go(c.it.object, c.shown, kStill);
        }
        ++i;
    }
}

void Clear()
{
    g_bombs.clear(), g_tell.clear(), g_heard.clear(), g_copies.clear(), g_wants.clear();
    g_hand = CarryHand();
    g_mine = Known();
}

void Both(uint32_t player, uint64_t now, float seconds)
{
    Mine(player, now);
    Theirs(now, seconds);
}

// A fault here turns only this off. No locks or lists of its own: they would stay behind.
bool g_off = false;
void Guarded(uint32_t player, uint64_t now, float seconds)
{
    __try {
        Both(player, now, seconds);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_off = true;
        Log("carry: the game faulted (0x%08lX); what a player holds is not shared until restart", GetExceptionCode());
    }
}

}  // namespace

void CarryPrepare(bool together)
{
    static uint32_t named = 0;
    const uint32_t player = PlayerObject();
    std::unique_lock<std::mutex> hold(g_lock);
    if (player && player != named) {
        named = player;
        g_ready = false;
        hold.unlock();  // this is slow, and the game must not wait for it
        FindFields(g_f, kFields);
        FindNameNumbers(kCallNames, kCalls, g_call);
        bool all = true;
        for (Bit* b : {&g_deleted, &g_exploded}) {
            FindFields(&b->field, 1);
            const uint32_t flag = FindObject("BoolProperty", b->path);
            if (!flag || !b->field.at || !Peek(&b->mask, flag + 0x9C, 4)) b->mask = 0;
            all &= b->mask != 0;
        }
        for (const Field& f : g_f) all &= f.at != 0;
        for (int c : g_call) all &= c > 0;
        if (!all) Log("carry: not everything was found here; what a player holds is not shared");
        hold.lock();
        g_ready = all;
    }
    g_together = together;
    g_togetherAt = GetTickCount64();
}

void CarryBomb(uint64_t tag, uint32_t object)
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_bombs.size() > 30) g_bombs.erase(g_bombs.begin());
    for (size_t i = 0; i < g_bombs.size(); ++i) if (g_bombs[i].tag == tag) g_bombs.erase(g_bombs.begin() + i--);
    g_bombs.push_back({tag, Note(object), GetTickCount64()});
}

uint64_t CarryWants()
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_wants.empty()) return 0;
    const uint64_t tag = g_wants.back();
    g_wants.pop_back();
    return tag;
}

void CarryFrame(float seconds)
{
    std::lock_guard<std::mutex> hold(g_lock);
    const uint32_t player = PlayerObject();
    const uint64_t now = GetTickCount64();
    PlayerState me = {};
    if (!g_ready || g_off || !PlayerNow(me)) return;
    if (player != g_forPlayer || !g_together || now - g_togetherAt > 5000) {
        g_forPlayer = player;
        Clear();
        return;
    }
    for (size_t i = 0; i < g_bombs.size();) {
        if (There(g_bombs[i].it, true)) ++i;
        else g_bombs.erase(g_bombs.begin() + i);
    }
    Guarded(player, now, seconds > 0 && seconds < 0.25f ? seconds : 0.03f);
}

// Message: 'Z' what this player holds, has thrown, or where a thrown bomb went off.
void CarryTalk(const NoteSender& send)
{
    std::lock_guard<std::mutex> hold(g_lock);
    while (!g_tell.empty()) {
        const Carried& c = g_tell.front();
        std::vector<uint8_t> m(1, 'Z');
        m.insert(m.end(), reinterpret_cast<const uint8_t*>(&c), reinterpret_cast<const uint8_t*>(&c + 1));
        if (!send(m, true)) return;
        g_tell.erase(g_tell.begin());
    }
}

bool CarryHear(const std::vector<uint8_t>& note)
{
    if (note.size() != 1 + sizeof(Carried) || note[0] != 'Z') return false;
    Carried c;
    memcpy(&c, &note[1], sizeof c);
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_together && g_ready && Sound(c) && g_heard.size() < 200) g_heard.push_back(c);
    return true;
}
