// Doors a player walks through, things a player breaks, and things that end up
// somewhere else: the same in both games.
#include "shared.h"
#include "dumper.h"
#include "script.h"
#include "things.h"

#include <map>
#include <mutex>
#include <string>

namespace {

enum { kInside, kHealth, kLocation, kRotation, kXLevel, kFields };
Field g_f[kFields] = {{"ShockDoor", "PawnsInsideDoor", 0}, {"ReactiveActor", "Health", 0}, {"Actor", "Location", 0}, {"Actor", "Rotation", 0}, {"Actor", "XLevel", 0}};
// How long something is on fire, frozen or shocked. Not every build has to have these.
enum { kStates = 3 };
Field g_until[kStates] = {{"ReactiveActor", "BurningUntil", 0}, {"ReactiveActor", "FrozenUntil", 0}, {"ReactiveActor", "ShockedUntil", 0}};
Field g_clock[2] = {{"Actor", "Level", 0}, {"LevelInfo", "TimeSeconds", 0}};
// Yes-or-no fields share their place with others.
struct Bit { const char* path; Field field; uint32_t mask; };
enum { kMoving, kHeldOpen, kLocked, kBroken, kGone, kBits };
Bit g_bit[kBits] = {{"ShockGame.ShockDoor.bIsInOperation", {"ShockDoor", "bIsInOperation", 0}, 0}, {"ShockGame.ShockDoor.bInitiallyOpen", {"ShockDoor", "bInitiallyOpen", 0}, 0},
                    {"ShockGame.ShockDoor.bLocked", {"ShockDoor", "bLocked", 0}, 0}, {"ShockGame.ShockDoor.bBroken", {"ShockDoor", "bBroken", 0}, 0},
                    {"Engine.Actor.bDeleteMe", {"Actor", "bDeleteMe", 0}, 0}};
enum { kOpenAndHold, kMayClose, kUnlock, kDamage, kSetLocation, kSetRotation, kSetBurning, kSetFrozen, kSetShocked, kCalls };
const char* const kCallNames[kCalls] = {"OpenAndHold", "GivePermissionToClose", "Unlock", "TakeScriptedDamage", "SetLocation", "SetRotation", "SetBurning", "SetFrozen", "SetShocked"};
int g_call[kCalls];

struct Thing {
    uint64_t id;
    int name, suffix;
    bool door, moves;
    float health;
    bool dead;
    float at[3];      // when last looked at
    bool held;        // a door open here only because the friend is in it
    uint64_t heldAt;
    uint64_t shutOutAt;  // since when it is locked here with the friend in it
    bool forFriend;   // it moves because of that, and will until it is shut again
    Resting rest;
    Alight alight;
    float told, first[3];  // health as both have it; where it was at the start
    uint64_t hitAt;
    bool shut;             // a door locked here when last looked at
    uint64_t openSince;    // unlocked here since
};
#pragma pack(push, 1)
struct Lit { uint64_t id; uint8_t states; float at[3]; uint8_t left[3]; };
struct Broken { uint64_t id; float at[3]; uint8_t states; };  // in which state it was
struct Hit { uint64_t id; float health; };
#pragma pack(pop)

std::mutex g_lock;
std::map<uint32_t, Thing> g_things;         // by object
std::map<uint64_t, uint32_t> g_byId;
std::set<uint64_t> g_open, g_said, g_theirs;  // doors this player is in; as last told; the friend's
bool g_openNews = false;
std::vector<Broken> g_broken, g_break;     // to tell; to do here
std::vector<Placed> g_moved, g_place;       // the same
std::vector<Lit> g_lit, g_light;            // and the same
std::vector<Hit> g_hit, g_hurt;             // damaged, not broken
std::vector<uint64_t> g_unlocked;           // doors that were unlocked here, to tell of
std::map<uint64_t, uint64_t> g_unlock;      // and there, since
bool g_movedAll = false;                    // the host has told where everything is by now
std::vector<Broken> g_all, g_theirAll;      // all that broke in this visit, told again now and then
size_t g_allNext = 0;
uint64_t g_foundAt = 0, g_togetherSince = 0, g_doorsAt = 0, g_allAt = 0;
uint32_t g_forPlayer = 0;
bool g_together = false, g_host = false;
uint64_t g_togetherAt = 0;

uint32_t Get(uint32_t at) { uint32_t v = 0; Peek(&v, at, 4); return v; }
float GetF(uint32_t at) { float v = 0; Peek(&v, at, 4); return v == v ? v : 0; }
bool Is(uint32_t object, int bit) { return (Get(object + g_bit[bit].field.at) & g_bit[bit].mask) != 0; }
bool Still(uint32_t object, const Thing& t) { return NameNumber(object) == t.name && NameSuffix(object) == t.suffix && !Is(object, kGone); }

// Both have been in this level for a while. Right after the host has loaded a save, the
// other is still in the level as it was before.
bool Settled(uint64_t now) { return g_foundAt && now - g_foundAt > 60000 && g_togetherSince && now - g_togetherSince > 40000; }

void Say(const char* what, uint32_t object)
{
    char path[128] = "";
    PathText(object, path, sizeof path);
    Log("things: %s_%d %s", path, NameSuffix(object), what);
}

void Find(uint32_t player)
{
    std::map<uint32_t, Thing> things;
    std::map<uint64_t, uint32_t> byId;
    int doors = 0, moving = 0;
    const uint32_t level = Get(player + g_f[kXLevel].at);
    for (uint32_t i = 0; i < 400000; ++i) {
        uint32_t o = ObjectAt(i);
        if (!o || !ClassOf(o)) continue;
        const bool door = IsKind(o, "ShockDoor");
        // What can be picked up is every player's own.
        if (!door && (!IsKind(o, "ReactiveActor") || IsKind(o, "Pickup"))) continue;
        if (Get(o + g_f[kXLevel].at) != level || Is(o, kGone)) continue;
        char path[128] = "";
        PathText(o, path, sizeof path);
        Thing t = {};
        t.id = 14695981039346656037ull;
        for (const char* c = path; *c; ++c) t.id = (t.id ^ static_cast<uint8_t>(*c >= 'A' && *c <= 'Z' ? *c + 32 : *c)) * 1099511628211ull;
        t.name = NameNumber(o);
        t.suffix = NameSuffix(o);
        t.id += static_cast<uint64_t>(t.suffix) * 0x9E3779B97F4A7C15ull;
        t.door = door;
        t.moves = !door && (IsKind(o, "PhysicalReactiveActor") || IsKind(o, "PhysicalStaticMeshContainer") || IsKind(o, "SecurityCameraDeadBody"));
        t.shut = door && Is(o, kLocked);
        Peek(t.first, o + g_f[kLocation].at, sizeof t.first);
        t.health = door ? 0 : GetF(o + g_f[kHealth].at);
        t.told = t.health;
        t.dead = !door && t.health <= 0;
        doors += door;
        moving += t.moves;
        things[o] = t;
        byId[t.id] = o;
    }
    std::lock_guard<std::mutex> hold(g_lock);
    const bool fresh = player != g_forPlayer;
    if (fresh) {
        g_open.clear(), g_said.clear(), g_theirs.clear(), g_broken.clear(), g_break.clear(), g_moved.clear(), g_place.clear(), g_lit.clear(), g_light.clear(), g_hit.clear(), g_hurt.clear(), g_unlocked.clear(), g_unlock.clear();
        g_openNews = false;
        g_all.clear(), g_theirAll.clear(), g_allNext = 0, g_foundAt = GetTickCount64();
    } else {
        for (auto& p : things) {
            auto old = g_things.find(p.first);
            if (old != g_things.end() && old->second.id == p.second.id) p.second = old->second;
        }
    }
    static size_t said = 0;
    if (fresh || said != things.size())
        Log("things: %d doors here, %u things that can break, %d that can be moved", doors, static_cast<unsigned>(things.size() - doors), moving);
    said = things.size();
    g_things.swap(things);
    g_byId.swap(byId);
    g_forPlayer = player;
}

bool PlayerIn(uint32_t door, uint32_t player, bool& nobody)
{
    uint32_t list[2] = {};
    nobody = false;
    if (!Peek(list, door + g_f[kInside].at, sizeof list) || list[1] > 50) return false;
    nobody = !list[1];
    for (uint32_t i = 0; i < list[1]; ++i) if (Get(list[0] + 4 * i) == player) return true;
    return false;
}

void Release(uint32_t door, Thing& t)
{
    t.held = false;
    if (Still(door, t)) ScriptCall(door, g_call[kMayClose], Code());
}

void Doors(uint32_t player, uint64_t now)
{
    std::set<uint64_t> open;
    for (auto& p : g_things) {
        Thing& t = p.second;
        if (!t.door || !Still(p.first, t)) continue;
        const bool moving = Is(p.first, kMoving);
        // A door that is unlocked in one game, and stays so, is not to shut the other
        // player out. Mostly a script unlocks it in both; this is for when it does not.
        const bool locked = Is(p.first, kLocked);
        if (locked) t.shut = true, t.openSince = 0;
        else if (t.shut) {
            if (!t.openSince) t.openSince = now;
            else if (now - t.openSince > 8000) {
                t.shut = false, t.openSince = 0;
                if (g_together && g_unlocked.size() < 40) g_unlocked.push_back(t.id);
            }
        }
        const auto u = g_unlock.find(t.id);
        if (u != g_unlock.end()) {
            if (locked && !Is(p.first, kBroken)) {
                ScriptCall(p.first, g_call[kUnlock], Code());
                Say("unlocked: it has been for your friend for a while", p.first);
                t.shut = false;
            }
            g_unlock.erase(u);
        }
        const bool theirs = g_together && g_theirs.count(t.id) != 0;
        bool nobody = false;
        const bool me = moving && PlayerIn(p.first, player, nobody);
        if (!moving) t.forFriend = false;
        // One that is locked here is falling shut, by the story: saying that it is open
        // would unlock it in the other game, and from there in this one.
        // One with nobody in it was opened with a button. One that a script holds
        // open is held open in the other game by the same script.
        if (moving && !locked && (me ? t.held || !Is(p.first, kHeldOpen) : nobody && !t.forFriend && !Is(p.first, kHeldOpen))) open.insert(t.id);
        if (!theirs || !Is(p.first, kLocked)) t.shutOutAt = 0;
        if (theirs && !(t.held && moving) && now - t.heldAt > 500) {
            t.heldAt = now;
            if (!t.held && Is(p.first, kHeldOpen)) continue;
            if (Is(p.first, kLocked) || Is(p.first, kBroken)) {
                static uint64_t toldFor = 0;
                if (toldFor != t.id) toldFor = t.id, Say("is locked here, but your friend is in it", p.first);
                // A script usually unlocks it here a moment later, or is locking it in both
                // games. If not, it must not shut this player out: it is open in the other game.
                if (!t.shutOutAt) t.shutOutAt = now;
                if (Is(p.first, kBroken) || now - t.shutOutAt < 3000) continue;
                Say("unlocked, as in your friend's game", p.first);
                ScriptCall(p.first, g_call[kUnlock], Code());
                if (Is(p.first, kLocked)) { t.shutOutAt = now; continue; }
            }
            if (!t.held) Say("opens for your friend", p.first);
            t.held = t.forFriend = true;
            ScriptCall(p.first, g_call[kOpenAndHold], Code());
        } else if (t.held && !theirs) {
            Release(p.first, t);
        }
    }
    g_open.swap(open);
    if (g_open != g_said) g_openNews = true;
}

// To where it is in the friend's game, before it goes up in flames or to pieces here:
// a barrel's blast and fire would be in another place.
void PutThere(uint32_t object, Thing& t, const float at[3], uint64_t now)
{
    float here[3];
    if (!t.moves || !Peek(here, object + g_f[kLocation].at, sizeof here)) return;
    for (int i = 0; i < 3; ++i) if (!std::isfinite(at[i]) || std::fabs(at[i]) > 1e6f) return;
    if (at[0] == 0 && at[1] == 0 && at[2] == 0) return;
    const float apart = std::fabs(at[0] - here[0]) + std::fabs(at[1] - here[1]) + std::fabs(at[2] - here[2]);
    if (apart < 25) return;
    t.rest.Take(at, now, false);
    ScriptCall(object, g_call[kSetLocation], Code().Vector(at).Bool(true));
    Say("put where your friend has it", object);
}

void Loose(uint64_t now)
{
    const bool timed = g_clock[0].at && g_clock[1].at;
    const float time = timed ? GetF(Get(g_forPlayer + g_clock[0].at) + g_clock[1].at) : 0;
    static const char* const kLit[] = {"set on fire", "frozen", "shocked"};
    for (const Lit& l : g_light) {
        auto it = g_byId.find(l.id);
        if (it == g_byId.end()) continue;
        Thing& t = g_things[it->second];
        if (t.door || t.dead || !Still(it->second, t)) continue;
        float until[kStates] = {};
        for (int i = 0; i < kStates; ++i) if (g_until[i].at) until[i] = GetF(it->second + g_until[i].at);
        if (!timed) continue;
        const uint8_t begin = t.alight.Take(l.states, l.left, until, time);
        if (begin) PutThere(it->second, t, l.at, now);
        for (int i = 0; i < kStates; ++i)
            if (begin & 1 << i) {
                const bool already = until[i] > time;
                if (!already) ScriptCall(it->second, g_call[kSetBurning + i], Code().Float(1.0f).Object(g_forPlayer));
                if (g_until[i].at && GetF(it->second + g_until[i].at) > time)
                    *reinterpret_cast<float*>(static_cast<uintptr_t>(it->second + g_until[i].at)) = time + l.left[i] * 0.1f;
                if (!already) Say((std::string(kLit[i]) + " by your friend").c_str(), it->second);
            }
    }
    g_light.clear();
    for (const Hit& h : g_hurt) {
        auto it = g_byId.find(h.id);
        if (it == g_byId.end()) continue;
        Thing& t = g_things[it->second];
        const float health = GetF(it->second + g_f[kHealth].at);
        if (t.door || t.dead || !Still(it->second, t) || h.health <= 0 || health <= h.health + 0.5f) continue;
        ScriptCall(it->second, g_call[kDamage], Code().Byte(18).Float(health - h.health).Float(1.0f).Object(0));
        const float left = GetF(it->second + g_f[kHealth].at);
        if (left > h.health) *reinterpret_cast<float*>(static_cast<uintptr_t>(it->second + g_f[kHealth].at)) = h.health;
        t.told = left > 0 && left < h.health ? left : h.health;
        Say("damaged by your friend", it->second);
    }
    g_hurt.clear();
    // What moved before the friend was here, or while the line was down.
    if (!Settled(now)) g_movedAll = false;
    else if (g_host && !g_movedAll) {
        g_movedAll = true;
        for (auto& p : g_things) {
            Placed at = {p.second.id, {}, {}};
            if (!p.second.moves || p.second.dead || !Still(p.first, p.second) || g_moved.size() >= 200) continue;
            if (!Peek(at.at, p.first + g_f[kLocation].at, sizeof at.at) || !Peek(at.turn, p.first + g_f[kRotation].at, sizeof at.turn)) continue;
            float far2 = 0;
            for (int i = 0; i < 3; ++i) far2 += (at.at[i] - p.second.first[i]) * (at.at[i] - p.second.first[i]);
            if (far2 > 40 * 40) g_moved.push_back(at);
        }
    }
    for (auto& p : g_things) {
        Thing& t = p.second;
        if (t.door || t.dead) continue;
        if (NameNumber(p.first) != t.name || NameSuffix(p.first) != t.suffix) continue;
        float health = GetF(p.first + g_f[kHealth].at);
        float until[kStates] = {};
        uint8_t on = 0;
        for (int i = 0; timed && i < kStates; ++i)
            if (g_until[i].at && (until[i] = GetF(p.first + g_until[i].at)) > time) on |= 1 << i;
        if (health <= 0) {
            t.dead = true;
            float at[3];
            if (Peek(at, p.first + g_f[kLocation].at, sizeof at) && (at[0] != 0 || at[1] != 0)) memcpy(t.at, at, sizeof at);
            if (g_broken.size() < 200) g_broken.push_back({t.id, {t.at[0], t.at[1], t.at[2]}, on});
            if (g_all.size() < 400) g_all.push_back({t.id, {t.at[0], t.at[1], t.at[2]}, on});
            Say("broken", p.first);
            continue;
        }
        t.health = health;
        if (health > t.told) t.told = health;
        else if (health < t.told - 0.5f && now - t.hitAt > 250) {
            t.told = health, t.hitAt = now;
            if (g_hit.size() < 200) g_hit.push_back({t.id, health});
        }
        Peek(t.at, p.first + g_f[kLocation].at, sizeof t.at);
        if (timed) {
            const uint8_t news = t.alight.Step(until, time, now);
            if (news && g_lit.size() < 200) {
                Lit l = {t.id, news, {t.at[0], t.at[1], t.at[2]}, {}};
                for (int i = 0; i < kStates; ++i) {
                    const float left = (until[i] - time) * 10;
                    l.left[i] = static_cast<uint8_t>(left <= 0 ? 0 : left > 250 ? 250 : left);
                    static std::map<uint64_t, uint64_t> said;
                    if (said.size() > 300) said.clear();
                    if (news & 1 << i && now - said[t.id * 3 + i] > 10000) said[t.id * 3 + i] = now, Say(kLit[i], p.first);
                }
                g_lit.push_back(l);
            }
        }
        if (!t.moves || Is(p.first, kGone)) continue;
        Placed at = {t.id, {}, {}};
        if (!Peek(at.at, p.first + g_f[kLocation].at, sizeof at.at) || !Peek(at.turn, p.first + g_f[kRotation].at, sizeof at.turn)) continue;
        if (t.rest.Step(at.at, now) && g_moved.size() < 200) g_moved.push_back(at);
    }
    // Told again, and still whole here: the first word was lost, as while this game loaded.
    for (const Broken& b : g_theirAll) {
        auto it = g_byId.find(b.id);
        if (it == g_byId.end() || g_things[it->second].dead || !Still(it->second, g_things[it->second])) continue;
        Log("drift: a thing broken for your friend is whole here");
        g_break.push_back(b);
    }
    g_theirAll.clear();
    for (const Broken& b : g_break) {
        auto it = g_byId.find(b.id);
        if (it == g_byId.end()) continue;
        Thing& t = g_things[it->second];
        if (t.dead || !Still(it->second, t)) continue;
        t.dead = true;
        PutThere(it->second, t, b.at, now);
        // On fire, frozen or shocked as it was there: some go another way then.
        static const uint8_t kBy[kStates][2] = {{4, 12}, {2, 13}, {0, 14}};
        std::vector<uint8_t> types;
        for (int i = 0; i < kStates; ++i)
            if (b.states & 1 << i) {
                if (timed && g_until[i].at && GetF(it->second + g_until[i].at) <= time) ScriptCall(it->second, g_call[kSetBurning + i], Code().Float(1.0f).Object(g_forPlayer));
                types.insert(types.end(), kBy[i], kBy[i] + 2);
            }
        // Many things give way to one kind of damage only: plain first, then the others.
        types.push_back(18);
        for (uint8_t type = 0; type < 28; ++type) types.push_back(type);
        for (uint8_t type : types) {
            if (GetF(it->second + g_f[kHealth].at) <= 0) break;
            Code c;
            ScriptCall(it->second, g_call[kDamage], c.Byte(type).Float(100000.0f).Float(1.0f).Object(0));
            if (GetF(it->second + g_f[kHealth].at) <= 0 || Is(it->second, kGone)) break;
        }
        Say(GetF(it->second + g_f[kHealth].at) <= 0 || Is(it->second, kGone) ? "broken by your friend" : "broken by your friend, but not here", it->second);
    }
    g_break.clear();
    for (const Placed& w : g_place) {
        auto it = g_byId.find(w.id);
        if (it == g_byId.end()) continue;
        Thing& t = g_things[it->second];
        if (t.dead || !t.moves || !Still(it->second, t) || !t.rest.Take(w.at, now, g_host)) continue;
        Code a, b;
        ScriptCall(it->second, g_call[kSetLocation], a.Vector(w.at).Bool(true));
        ScriptCall(it->second, g_call[kSetRotation], b.Rotator(w.turn));
        Say("moved by your friend", it->second);
    }
    g_place.clear();
}

}  // namespace

// The game's own line of sight goes straight through a shut door.
bool ThingsDoorBetween(const float a[3], const float b[3])
{
    const float dx = b[0] - a[0], dy = b[1] - a[1], length = dx * dx + dy * dy;
    if (length < 1) return false;
    std::lock_guard<std::mutex> hold(g_lock);
    for (auto& p : g_things) {
        if (!p.second.door || !Still(p.first, p.second)) continue;
        if (Is(p.first, kMoving) || Is(p.first, kHeldOpen) || Is(p.first, kBroken)) continue;  // open
        float at[3];
        if (!Peek(at, p.first + g_f[kLocation].at, sizeof at)) continue;
        const float t = ((at[0] - a[0]) * dx + (at[1] - a[1]) * dy) / length;
        if (t <= 0 || t >= 1) continue;
        const float x = a[0] + t * dx - at[0], y = a[1] + t * dy - at[1], z = a[2] + t * (b[2] - a[2]) - at[2];
        if (x * x + y * y < 110 * 110 && z > -200 && z < 300) return true;
    }
    return false;
}

void ThingsPrepare(bool together, bool host)
{
    uint32_t player = PlayerObject();
    if (player && !g_f[kXLevel].at) {
        FindFields(g_f, kFields);
        FindFields(g_until, kStates);
        FindFields(g_clock, 2);
        if (!g_until[0].at || !g_clock[0].at || !g_clock[1].at) Log("things: fire is not found, it is not shared");
        for (Bit& b : g_bit) {
            FindFields(&b.field, 1);
            uint32_t flag = FindObject("BoolProperty", b.path);
            if (!flag || !b.field.at || !Peek(&b.mask, flag + 0x9C, 4)) b.mask = 0;
        }
    }
    static uint64_t next = 0;
    static int looks = 0;
    uint64_t now = GetTickCount64();
    bool all = player != 0;
    for (const Field& f : g_f) all &= f.at != 0;
    for (const Bit& b : g_bit) all &= b.mask != 0;
    static bool said = false;
    if (player && !all && !said) said = true, Log("things: this game build is not the one the mod knows; doors and loose things are not shared");
    if (all) {
        if (player != g_forPlayer) looks = 0;
        if (!looks || (looks < 5 && now >= next)) {  // some come a little later than the player
            next = now + 5000 * ++looks;
            FindNameNumbers(kCallNames, kCalls, g_call);
            Find(player);
        }
    }
    std::lock_guard<std::mutex> hold(g_lock);
    if (!together) g_theirs.clear(), g_said.clear(), g_broken.clear(), g_moved.clear(), g_lit.clear(), g_hit.clear(), g_unlocked.clear(), g_unlock.clear();
    if (!(all && together)) g_togetherSince = 0;
    else if (!g_togetherSince) g_togetherSince = now;
    g_together = all && together;
    g_host = host;
    g_togetherAt = now;
}

void ThingsFrame()
{
    std::lock_guard<std::mutex> hold(g_lock);
    uint32_t player = PlayerObject();
    uint64_t now = GetTickCount64();
    PlayerState me = {};
    if (g_things.empty() || player != g_forPlayer || !PlayerNow(me)) return;
    if (now - g_togetherAt > 5000) g_theirs.clear();
    Doors(player, now);
    static uint64_t next = 0;
    if (!g_together || now < next) return;
    next = now + 100;
    Loose(now);
}

bool ThingsSettled()
{
    std::lock_guard<std::mutex> hold(g_lock);
    return g_together && Settled(GetTickCount64());
}

uint64_t ThingsIdOf(uint32_t object)
{
    std::lock_guard<std::mutex> hold(g_lock);
    auto it = g_things.find(object);
    return it != g_things.end() && it->second.moves && !it->second.dead && Still(object, it->second) ? it->second.id : 0;
}

uint32_t ThingsObject(uint64_t id)
{
    std::lock_guard<std::mutex> hold(g_lock);
    auto it = g_byId.find(id);
    if (it == g_byId.end()) return 0;
    const Thing& t = g_things[it->second];
    return t.moves && !t.dead && Still(it->second, t) ? it->second : 0;
}

void ThingsCarried(uint64_t id, const float at[3])
{
    std::lock_guard<std::mutex> hold(g_lock);
    auto it = g_byId.find(id);
    if (it != g_byId.end()) g_things[it->second].rest.Carry(at, GetTickCount64());
}

// A save must not have a door held open for a friend in it.
void ThingsBeforeSave()
{
    std::unique_lock<std::mutex> hold(g_lock, std::try_to_lock);
    if (!hold.owns_lock() || PlayerObject() != g_forPlayer) return;
    for (auto& p : g_things) if (p.second.held) Release(p.first, p.second);
}

// Messages: 'D' the doors this player is in, 'X' things broken, 'M' things at rest elsewhere,
// 'I' things that caught fire, froze or were shocked.
void ThingsTalk(const NoteSender& send)
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_together) return;
    const uint64_t now = GetTickCount64();
    if (now - g_doorsAt > 4000) g_doorsAt = now, g_openNews = true;  // the last word may have been lost
    if (now - g_allAt > 5000 && !g_all.empty() && Settled(now)) {
        g_allAt = now;
        std::vector<uint8_t> m(1, 'O');
        for (size_t i = 0; i < 40 && i < g_all.size(); ++i) {
            const Broken& b = g_all[g_allNext++ % g_all.size()];
            m.insert(m.end(), reinterpret_cast<const uint8_t*>(&b), reinterpret_cast<const uint8_t*>(&b + 1));
        }
        send(m, false);
    }
    if (g_openNews) {
        std::vector<uint8_t> m(1, 'D');
        for (uint64_t id : g_open) if (m.size() < 400) m.insert(m.end(), reinterpret_cast<uint8_t*>(&id), reinterpret_cast<uint8_t*>(&id) + 8);
        if (send(m, true)) g_openNews = false, g_said = g_open;
    }
    while (!g_broken.empty()) {
        std::vector<uint8_t> m(1, 'X');
        size_t n = g_broken.size() < 50 ? g_broken.size() : 50;
        m.insert(m.end(), reinterpret_cast<uint8_t*>(g_broken.data()), reinterpret_cast<uint8_t*>(g_broken.data() + n));
        if (!send(m, true)) return;
        g_broken.erase(g_broken.begin(), g_broken.begin() + n);
    }
    while (!g_lit.empty()) {
        std::vector<uint8_t> m(1, 'I');
        size_t n = g_lit.size() < 40 ? g_lit.size() : 40;
        m.insert(m.end(), reinterpret_cast<uint8_t*>(g_lit.data()), reinterpret_cast<uint8_t*>(g_lit.data() + n));
        if (!send(m, true)) return;
        g_lit.erase(g_lit.begin(), g_lit.begin() + n);
    }
    while (!g_hit.empty()) {
        std::vector<uint8_t> m(1, 'J');
        const size_t n = g_hit.size() < 60 ? g_hit.size() : 60;
        m.insert(m.end(), reinterpret_cast<uint8_t*>(g_hit.data()), reinterpret_cast<uint8_t*>(g_hit.data() + n));
        if (!send(m, true)) return;
        g_hit.erase(g_hit.begin(), g_hit.begin() + n);
    }
    if (!g_unlocked.empty()) {
        std::vector<uint8_t> m(1, 'L');
        m.insert(m.end(), reinterpret_cast<uint8_t*>(g_unlocked.data()), reinterpret_cast<uint8_t*>(g_unlocked.data() + g_unlocked.size()));
        if (!send(m, true)) return;
        g_unlocked.clear();
    }
    while (!g_moved.empty()) {
        std::vector<uint8_t> m(1, 'M');
        size_t n = g_moved.size() < 20 ? g_moved.size() : 20;
        m.insert(m.end(), reinterpret_cast<uint8_t*>(g_moved.data()), reinterpret_cast<uint8_t*>(g_moved.data() + n));
        if (!send(m, true)) return;
        g_moved.erase(g_moved.begin(), g_moved.begin() + n);
    }
}

bool ThingsHear(const std::vector<uint8_t>& note)
{
    if (note.empty() || (note[0] != 'D' && note[0] != 'X' && note[0] != 'M' && note[0] != 'I' && note[0] != 'O' && note[0] != 'J' && note[0] != 'L')) return false;
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_together) return true;
    if (note[0] == 'D') g_theirs.clear();
    if (note[0] == 'J') {
        for (size_t at = 1; at + sizeof(Hit) <= note.size() && g_hurt.size() < 300; at += sizeof(Hit)) {
            Hit h;
            memcpy(&h, &note[at], sizeof h);
            if (std::isfinite(h.health)) g_hurt.push_back(h);
        }
        return true;
    }
    if (note[0] == 'L') {
        for (size_t at = 1; at + 8 <= note.size() && g_unlock.size() < 100; at += 8) {
            uint64_t id;
            memcpy(&id, &note[at], 8);
            g_unlock[id] = GetTickCount64();
        }
        return true;
    }
    if (note[0] == 'I') {
        for (size_t at = 1; at + sizeof(Lit) <= note.size() && g_light.size() < 500; at += sizeof(Lit)) {
            Lit l;
            memcpy(&l, &note[at], sizeof l);
            g_light.push_back(l);
        }
        return true;
    }
    if (note[0] == 'M') {
        for (size_t at = 1; at + sizeof(Placed) <= note.size() && g_place.size() < 500; at += sizeof(Placed)) {
            Placed p;
            memcpy(&p, &note[at], sizeof p);
            if (Sound(p)) g_place.push_back(p);
        }
        return true;
    }
    if (note[0] == 'O') {
        for (size_t at = 1; at + sizeof(Broken) <= note.size() && g_theirAll.size() < 200 && Settled(GetTickCount64()); at += sizeof(Broken)) {
            Broken b;
            memcpy(&b, &note[at], sizeof b);
            g_theirAll.push_back(b);
        }
        return true;
    }
    if (note[0] == 'X') {
        for (size_t at = 1; at + sizeof(Broken) <= note.size() && g_break.size() < 500; at += sizeof(Broken)) {
            Broken b;
            memcpy(&b, &note[at], sizeof b);
            g_break.push_back(b);
        }
        return true;
    }
    for (size_t at = 1; at + 8 <= note.size(); at += 8) {
        uint64_t id;
        memcpy(&id, &note[at], 8);
        g_theirs.insert(id);
    }
    return true;
}
