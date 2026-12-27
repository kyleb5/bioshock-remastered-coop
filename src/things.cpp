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
    bool held;        // a door open here only because the friend is in it
    uint64_t heldAt;
    uint64_t shutOutAt;  // since when it is locked here with the friend in it
    bool forFriend;   // it moves because of that, and will until it is shut again
    Resting rest;
    Alight alight;
};
#pragma pack(push, 1)
struct Lit { uint64_t id; uint8_t states; };
#pragma pack(pop)

std::mutex g_lock;
std::map<uint32_t, Thing> g_things;         // by object
std::map<uint64_t, uint32_t> g_byId;
std::set<uint64_t> g_open, g_said, g_theirs;  // doors this player is in; as last told; the friend's
bool g_openNews = false;
std::vector<uint64_t> g_broken, g_break;    // to tell; to do here
std::vector<Placed> g_moved, g_place;       // the same
std::vector<Lit> g_lit, g_light;            // and the same
uint32_t g_forPlayer = 0;
bool g_together = false, g_host = false;
uint64_t g_togetherAt = 0;

uint32_t Get(uint32_t at) { uint32_t v = 0; Peek(&v, at, 4); return v; }
float GetF(uint32_t at) { float v = 0; Peek(&v, at, 4); return v == v ? v : 0; }
bool Is(uint32_t object, int bit) { return (Get(object + g_bit[bit].field.at) & g_bit[bit].mask) != 0; }
bool Still(uint32_t object, const Thing& t) { return NameNumber(object) == t.name && NameSuffix(object) == t.suffix && !Is(object, kGone); }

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
        t.moves = !door && IsKind(o, "PhysicalReactiveActor");
        t.health = door ? 0 : GetF(o + g_f[kHealth].at);
        t.dead = !door && t.health <= 0;
        doors += door;
        moving += t.moves;
        things[o] = t;
        byId[t.id] = o;
    }
    std::lock_guard<std::mutex> hold(g_lock);
    const bool fresh = player != g_forPlayer;
    if (fresh) {
        g_open.clear(), g_said.clear(), g_theirs.clear(), g_broken.clear(), g_break.clear(), g_moved.clear(), g_place.clear(), g_lit.clear(), g_light.clear();
        g_openNews = false;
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
        const bool theirs = g_together && g_theirs.count(t.id) != 0;
        bool nobody = false;
        const bool me = moving && PlayerIn(p.first, player, nobody);
        if (!moving) t.forFriend = false;
        // One with nobody in it was opened with a button. One that a script holds
        // open is held open in the other game by the same script.
        if (moving && (me ? t.held || !Is(p.first, kHeldOpen) : nobody && !t.forFriend && !Is(p.first, kHeldOpen))) open.insert(t.id);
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
        const uint8_t begin = t.alight.Take(l.states);
        for (int i = 0; i < kStates; ++i)
            if (begin & 1 << i) {
                ScriptCall(it->second, g_call[kSetBurning + i], Code().Float(1.0f).Object(g_forPlayer));
                Say((std::string(kLit[i]) + " by your friend").c_str(), it->second);
            }
    }
    g_light.clear();
    for (auto& p : g_things) {
        Thing& t = p.second;
        if (t.door || t.dead) continue;
        if (NameNumber(p.first) != t.name || NameSuffix(p.first) != t.suffix) continue;
        float health = GetF(p.first + g_f[kHealth].at);
        if (health <= 0) {
            t.dead = true;
            if (g_broken.size() < 200) g_broken.push_back(t.id);
            Say("broken", p.first);
            continue;
        }
        t.health = health;
        if (timed) {
            uint8_t on = 0;
            for (int i = 0; i < kStates; ++i) if (g_until[i].at && GetF(p.first + g_until[i].at) > time) on |= 1 << i;
            const uint8_t news = t.alight.Step(on);
            if (news && g_lit.size() < 200) {
                g_lit.push_back({t.id, news});
                for (int i = 0; i < kStates; ++i) if (news & 1 << i) Say(kLit[i], p.first);
            }
        }
        if (!t.moves || Is(p.first, kGone)) continue;
        Placed at = {t.id, {}, {}};
        if (!Peek(at.at, p.first + g_f[kLocation].at, sizeof at.at) || !Peek(at.turn, p.first + g_f[kRotation].at, sizeof at.turn)) continue;
        if (t.rest.Step(at.at, now) && g_moved.size() < 200) g_moved.push_back(at);
    }
    for (uint64_t id : g_break) {
        auto it = g_byId.find(id);
        if (it == g_byId.end()) continue;
        Thing& t = g_things[it->second];
        if (t.dead || !Still(it->second, t)) continue;
        t.dead = true;
        // Many things give way to one kind of damage only: plain first, then the others.
        for (int type = -1; type < 28; ++type) {
            Code c;
            ScriptCall(it->second, g_call[kDamage], c.Byte(static_cast<uint8_t>(type < 0 ? 18 : type)).Float(100000.0f).Float(1.0f).Object(0));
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
    if (!together) g_theirs.clear(), g_said.clear(), g_broken.clear(), g_moved.clear(), g_lit.clear();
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
        size_t n = g_lit.size() < 50 ? g_lit.size() : 50;
        m.insert(m.end(), reinterpret_cast<uint8_t*>(g_lit.data()), reinterpret_cast<uint8_t*>(g_lit.data() + n));
        if (!send(m, true)) return;
        g_lit.erase(g_lit.begin(), g_lit.begin() + n);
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
    if (note.empty() || (note[0] != 'D' && note[0] != 'X' && note[0] != 'M' && note[0] != 'I')) return false;
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_together) return true;
    if (note[0] == 'D') g_theirs.clear();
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
    for (size_t at = 1; at + 8 <= note.size(); at += 8) {
        uint64_t id;
        memcpy(&id, &note[at], 8);
        if (note[0] == 'D') g_theirs.insert(id);
        else if (g_break.size() < 500) g_break.push_back(id);
    }
    return true;
}
