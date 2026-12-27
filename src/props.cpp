// Decoys, cyclone traps, insect swarms and water under current; see props.h.
#include "shared.h"
#include "dumper.h"
#include "script.h"
#include "props.h"

#include <mutex>
#include <string>

namespace {

enum { kLevel, kPawns, kTime, kLocation, kRotationAt, kXLevel, kOwner, kSwarmHurts, kUntil, kElectric, kShock, kEffect, kEffectClass, kFields };
Field g_f[kFields] = {{"Actor", "Level", 0}, {"LevelInfo", "PawnList", 0}, {"LevelInfo", "TimeSeconds", 0}, {"Actor", "Location", 0}, {"Actor", "Rotation", 0}, {"Actor", "XLevel", 0},
                      {"InsectSwarm", "SwarmPlayerOwner", 0}, {"InsectSwarm", "DamagePerSecond", 0}, {"FluidVolume", "WaterShockedUntil", 0},
                      {"FluidVolume", "WaterElectricAmount", 0}, {"FluidVolume", "WaterShockAmount", 0}, {"FluidVolume", "ShockEffectInstance", 0}, {"FluidVolume", "ShockEffectClass", 0}};
Field g_deletedAt = {"Actor", "bDeleteMe", 0};
uint32_t g_deleted = 0;
enum { kSpawn, kDestroy, kSetLocation, kSetRotation, kSetOwner, kCalls };
const char* const kCallNames[kCalls] = {"Spawn", "Destroy", "SetLocation", "SetRotation", "SetSwarmPlayerOwner"};
int g_call[kCalls];
const char* const kWhat[] = {"decoy", "cyclone trap", "insect swarm"};
const char* const kClasses[] = {"ShockAIClasses.SpawnedDecoyHumanAI", "ShockGame.SpringBoardTrapMarker", "ShockAIClasses.SpawnedInsectSwarm"};

struct Known { uint32_t object = 0, cls = 0; int name = 0, suffix = 0; };
struct Mine { Known it; Prop last; };
struct Water { uint64_t id; float told; Known effect; float until; bool theirs; };

std::vector<uint32_t> g_new;                  // traps just made; the game's thread alone
uint32_t g_trapBegins = 0;                    // the function each runs first
bool g_making = false;
std::mutex g_lock;                            // everything below
bool g_ready = false, g_together = false, g_off = false, g_news = false;
uint64_t g_togetherAt = 0, g_toldAt = 0;
int g_quiet = 0;                              // how often it was told that there is nothing
uint32_t g_forPlayer = 0, g_class[3] = {}, g_number = 0, g_shine = 0;
std::vector<uint32_t> g_found;                // traps a save brought along
std::vector<Mine> g_mine;
std::vector<uint32_t> g_used;                 // the friend says these of mine are over
PropBook g_book;
std::map<uint32_t, Known> g_made, g_glow;
std::map<uint32_t, Water> g_water;            // by object
std::vector<Current> g_tell, g_heard;

uint32_t Get(uint32_t at) { uint32_t v = 0; Peek(&v, at, 4); return v; }
float GetF(uint32_t at) { float v = 0; Peek(&v, at, 4); return v == v ? v : 0; }
void Put(uint32_t at, float v) { *reinterpret_cast<float*>(static_cast<uintptr_t>(at)) = v; }
Known Note(uint32_t o) { return {o, ClassOf(o), NameNumber(o), NameSuffix(o)}; }
bool Still(const Known& k)
{
    return k.object && ClassOf(k.object) == k.cls && NameNumber(k.object) == k.name && NameSuffix(k.object) == k.suffix && !(Get(k.object + g_deletedAt.at) & g_deleted);
}
void Away(const Known& k) { if (Still(k)) ScriptCall(k.object, g_call[kDestroy], Code()); }
int KindOf(uint32_t o) { return IsKind(o, "DecoyHumanAI") ? Prop::kDecoy : IsKind(o, "SpringBoardTrapMarker") ? Prop::kTrap : IsKind(o, "InsectSwarm") ? Prop::kSwarm : -1; }

uint32_t Make(uint32_t player, uint32_t cls, const float at[3], int yaw)
{
    uint32_t made[64] = {};
    const int turn[3] = {0, static_cast<uint16_t>(yaw), 0};
    g_making = true;
    if (cls) ScriptCall(player, g_call[kSpawn], Code().Object(cls).Op(kNothing).Op(kNothing).Vector(at).Rotator(turn).Bool(true), made);
    g_making = false;
    return made[0];
}

void Mind(uint32_t player, uint32_t o)
{
    const int kind = KindOf(o);
    if (kind < 0 || g_made.count(o) || g_mine.size() >= 20) return;
    if (kind == Prop::kSwarm && Get(o + g_f[kOwner].at) != player) return;  // an enemy's, or not told yet whose
    for (const Mine& m : g_mine) if (m.it.object == o) return;
    // One a save brought to both of us, and which the friend tells of already.
    float at[3];
    if (!Peek(at, o + g_f[kLocation].at, sizeof at)) return;
    Mine m = {Note(o), {++g_number, static_cast<uint8_t>(kind), {at[0], at[1], at[2]}, static_cast<int16_t>(Get(o + g_f[kRotationAt].at + 4))}};
    g_mine.push_back(m);
    g_news = true;
    Log("props: you have a %s out", kWhat[kind]);
}

void Own(uint32_t player)
{
    for (auto it = g_made.begin(); it != g_made.end();) if (Still(it->second)) ++it; else it = g_made.erase(it);
    for (uint32_t o : g_new) Mind(player, o);
    g_new.clear();
    for (uint32_t o : g_found) if (ClassOf(o)) Mind(player, o);
    g_found.clear();
    uint32_t list[2] = {};
    const uint32_t level = Get(player + g_f[kLevel].at);
    if (level && Peek(list, level + g_f[kPawns].at, sizeof list) && list[1] && list[1] < 2000) {
        std::vector<uint32_t> pawns(list[1]);
        if (Peek(pawns.data(), list[0], list[1] * 4)) for (uint32_t p : pawns) if (p && p != player) Mind(player, p);
    }
    for (uint32_t n : g_used)
        for (const Mine& m : g_mine) if (m.last.number == n) { Log("props: your %s is used up in your friend's game", kWhat[m.last.kind]); Away(m.it); }
    g_used.clear();
    for (size_t i = 0; i < g_mine.size();) {
        Mine& m = g_mine[i];
        if (!Still(m.it)) { g_mine.erase(g_mine.begin() + i), g_news = true; continue; }
        Peek(m.last.at, m.it.object + g_f[kLocation].at, sizeof m.last.at);
        m.last.yaw = static_cast<int16_t>(Get(m.it.object + g_f[kRotationAt].at + 4));
        ++i;
    }
}

void Theirs(uint32_t player)
{
    for (uint32_t o : g_book.over) {
        if (g_glow.count(o)) Away(g_glow[o]), g_glow.erase(o);
        if (g_made.count(o)) Away(g_made[o]), g_made.erase(o);
        else for (const Mine& m : g_mine) if (m.it.object == o) Away(m.it);  // the same one, from a save
    }
    g_book.over.clear();
    for (auto& p : g_book.all) {
        PropBook::Seen& s = p.second.seen;
        if (s.used) continue;
        const Prop& r = s.last;
        if (s.object) {
            const bool mine = !g_made.count(s.object);
            bool here = !mine && Still(g_made[s.object]);
            if (mine) for (const Mine& m : g_mine) here |= m.it.object == s.object;
            if (!here) {
                if (g_glow.count(s.object)) Away(g_glow[s.object]), g_glow.erase(s.object);
                if (r.kind == Prop::kTrap) g_book.Used(r.number);  // the others end by themselves, about when it does there
                else s.used = true, s.object = 0;
                continue;
            }
            float at[3];
            if (!mine && r.kind == Prop::kSwarm && Peek(at, s.object + g_f[kLocation].at, sizeof at) && Between(at, r.at) > 250)
                ScriptCall(s.object, g_call[kSetLocation], Code().Vector(r.at).Bool(true));
            continue;
        }
        if (r.kind == Prop::kTrap)
            for (const Mine& m : g_mine) if (m.last.kind == Prop::kTrap && Between(m.last.at, r.at) < 40) s.object = m.it.object;
        if (s.object) continue;
        if (s.tries >= 3) continue;
        ++s.tries;
        const uint32_t o = Make(player, g_class[r.kind], r.at, r.yaw);
        Log("props: your friend has a %s out, %s", kWhat[r.kind], o ? "here too" : "but it cannot be made here");
        if (!o) continue;
        s.object = o, s.made = true;
        g_made[o] = Note(o);
        if (r.kind == Prop::kTrap && g_shine) if (const uint32_t glow = Make(player, g_shine, r.at, r.yaw)) g_glow[o] = Note(glow);
        if (r.kind == Prop::kSwarm) {  // it stings in the friend's game, and must not turn on this player
            ScriptCall(o, g_call[kSetOwner], Code().Object(player));
            if (g_f[kSwarmHurts].at) Put(o + g_f[kSwarmHurts].at, 0);
        }
    }
}

void Waters(uint32_t player)
{
    const float time = GetF(Get(player + g_f[kLevel].at) + g_f[kTime].at);
    for (auto& p : g_water) {
        Water& w = p.second;
        const float until = GetF(p.first + g_f[kUntil].at), left = until - time;
        if (w.theirs) {
            if (left > 0) continue;
            w.theirs = false;
            Put(p.first + g_f[kElectric].at, 0);
        }
        if (left > 0.2f && until > w.told + 0.3f) {
            w.told = until;
            Current c = {w.id, {}, left, GetF(p.first + g_f[kElectric].at)};
            const uint32_t fx = Get(p.first + g_f[kEffect].at);
            Peek(c.at, (fx ? fx : p.first) + g_f[kLocation].at, sizeof c.at);
            if (PlaceSound(c.at) && c.left < 60 && g_tell.size() < 20) g_tell.push_back(c);
            Log("props: water under current, for %.1f s", left);
        }
    }
    for (const Current& c : g_heard)
        for (auto& p : g_water) {
            Water& w = p.second;
            if (w.id != c.water) continue;
            if (GetF(p.first + g_f[kUntil].at) - time > c.left) break;
            // Who is shocked by it is told by itself; here it is only seen.
            Put(p.first + g_f[kShock].at, 0);
            Put(p.first + g_f[kElectric].at, c.amount > 0 ? c.amount : 1.0f);
            Put(p.first + g_f[kUntil].at, time + c.left);
            w.told = time + c.left, w.theirs = true;
            const uint32_t cls = Get(p.first + g_f[kEffectClass].at);
            if (!Still(w.effect)) if (const uint32_t o = Make(player, cls, c.at, 0)) w.effect = Note(o);
            w.until = time + c.left;
            Log("props: water under current by your friend, for %.1f s, %s", c.left, w.effect.object ? "with sparks" : "without sparks");
        }
    g_heard.clear();
    for (auto& p : g_water) {
        Water& w = p.second;
        if (w.effect.object && time > w.until) Away(w.effect), w.effect = {};
    }
}

void All(uint32_t player) { Own(player), Theirs(player), Waters(player); }
void Guarded(uint32_t player)
{
    __try {
        All(player);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_off = true;
        Log("props: the game faulted (0x%08lX); decoys, traps and water are not shared until restart", GetExceptionCode());
    }
}

void TakeAway()
{
    for (auto& p : g_glow) Away(p.second);
    for (auto& p : g_made) Away(p.second);
    for (auto& p : g_water) if (p.second.effect.object) Away(p.second.effect), p.second.effect = {};
    g_glow.clear();
    for (auto& p : g_book.all) if (g_made.count(p.second.seen.object)) p.second.seen.object = 0, p.second.seen.tries = 0;
    g_made.clear();
}

}  // namespace

void PropsPrepare(bool together)
{
    static uint32_t named = 0;
    const uint32_t player = PlayerObject();
    std::unique_lock<std::mutex> hold(g_lock);
    if (player && player != named) {
        named = player;
        g_ready = false;
        hold.unlock();  // slow
        FindFields(g_f, kFields);
        FindFields(&g_deletedAt, 1);
        FindNameNumbers(kCallNames, kCalls, g_call);
        const uint32_t flag = FindObject("BoolProperty", "Engine.Actor.bDeleteMe");
        uint32_t mask = 0;
        bool all = flag && g_deletedAt.at && Peek(&mask, flag + 0x9C, 4) && mask;
        for (const Field& f : g_f) all &= f.at != 0;
        for (int c : g_call) all &= c > 0;
        uint32_t cls[3];
        for (int i = 0; i < 3; ++i) cls[i] = FindObject("Class", kClasses[i]);
        const uint32_t shine = FindObject("Class", "FXClass.SpringBoard_Set");
        const uint32_t begins = FindObject("Function", "ShockGame.SpringBoardTrapMarker.PostBeginPlay");
        std::map<uint32_t, Water> water;
        std::vector<uint32_t> found;
        const uint32_t level = all ? Get(player + g_f[kXLevel].at) : 0;
        for (uint32_t i = 0; level && i < 400000; ++i) {
            const uint32_t o = ObjectAt(i);
            if (!o || !ClassOf(o)) continue;
            const bool wet = IsKind(o, "FluidVolume");
            if ((!wet && !IsKind(o, "SpringBoardTrapMarker")) || Get(o + g_f[kXLevel].at) != level) continue;
            if (!wet) { found.push_back(o); continue; }
            char path[160] = "";
            PathText(o, path, sizeof path);
            uint64_t id = 14695981039346656037ull;
            for (const char* c = path; *c; ++c) id = (id ^ static_cast<uint8_t>(*c >= 'A' && *c <= 'Z' ? *c + 32 : *c)) * 1099511628211ull;
            water[o] = {id + static_cast<uint64_t>(NameSuffix(o)) * 0x9E3779B97F4A7C15ull, 0, {}, 0, false};
        }
        if (!all) Log("props: not everything was found here; decoys, traps and water are not shared");
        else Log("props: %u waters here; decoy %s, trap %s, swarm %s", static_cast<unsigned>(water.size()), cls[0] ? "yes" : "no", cls[1] ? "yes" : "no", cls[2] ? "yes" : "no");
        hold.lock();
        g_deleted = mask, g_trapBegins = begins, g_shine = shine;
        memcpy(g_class, cls, sizeof g_class);
        g_forPlayer = player;
        g_mine.clear(), g_book.Clear(), g_made.clear(), g_glow.clear(), g_tell.clear(), g_heard.clear(), g_used.clear();
        g_found.swap(found), g_water.swap(water);
        if (!g_number) g_number = GetTickCount() << 8;
        g_ready = all;
        g_news = true, g_quiet = 0;
    }
    g_together = together;
    g_togetherAt = GetTickCount64();
}

void PropsBegins(uint32_t function, uint32_t self)
{
    if (function && function == g_trapBegins && !g_making && g_new.size() < 20) g_new.push_back(self);
}

void PropsFrame()
{
    std::lock_guard<std::mutex> hold(g_lock);
    const uint32_t player = PlayerObject();
    const uint64_t now = GetTickCount64();
    PlayerState me = {};
    if (g_off || !g_ready || player != g_forPlayer || !PlayerNow(me)) { g_new.clear(); return; }
    if (!g_together || now - g_togetherAt > 5000) {
        TakeAway();
        g_new.clear(), g_mine.clear(), g_book.Clear(), g_tell.clear(), g_heard.clear();
        g_quiet = 0;
        return;
    }
    Guarded(player);
}

// None of the friend's may end up in a saved game; they are made again after it.
void PropsBeforeSave()
{
    std::unique_lock<std::mutex> hold(g_lock, std::try_to_lock);
    if (hold.owns_lock() && !g_off && g_ready && PlayerObject() == g_forPlayer) TakeAway();
}

// Message: 'Q' and 0: all this player has out; 1: numbers of the friend's that are over; 2: water.
void PropsTalk(uint64_t now, const NoteSender& send)
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_ready || g_off || !g_together) return;
    if (g_news || now - g_toldAt > 400) {
        g_quiet = g_mine.empty() ? g_quiet + 1 : 0;
        if (g_news || g_quiet < 6 || g_quiet % 12 == 0) {
            std::vector<uint8_t> m = {'Q', 0};
            for (const Mine& p : g_mine) m.insert(m.end(), reinterpret_cast<const uint8_t*>(&p.last), reinterpret_cast<const uint8_t*>(&p.last + 1));
            send(m, false);
        }
        if (g_news) g_quiet = 0;
        g_news = false, g_toldAt = now;
    }
    while (!g_book.ended.empty()) {
        std::vector<uint8_t> m = {'Q', 1};
        const uint32_t n = g_book.ended.front();
        m.insert(m.end(), reinterpret_cast<const uint8_t*>(&n), reinterpret_cast<const uint8_t*>(&n + 1));
        if (!send(m, true)) return;
        g_book.ended.erase(g_book.ended.begin());
    }
    while (!g_tell.empty()) {
        std::vector<uint8_t> m = {'Q', 2};
        m.insert(m.end(), reinterpret_cast<const uint8_t*>(&g_tell[0]), reinterpret_cast<const uint8_t*>(&g_tell[0] + 1));
        if (!send(m, true)) return;
        g_tell.erase(g_tell.begin());
    }
}

bool PropsHear(const std::vector<uint8_t>& note)
{
    if (note.size() < 2 || note[0] != 'Q') return false;
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_together || !g_ready) return true;
    const uint8_t* at = note.data() + 2;
    const size_t size = note.size() - 2;
    if (note[1] == 0 && size % sizeof(Prop) == 0) {
        std::vector<Prop> list(size / sizeof(Prop));
        if (size) memcpy(list.data(), at, size);
        g_book.Hear(list);
    } else if (note[1] == 1 && size == 4) {
        uint32_t n;
        memcpy(&n, at, 4);
        if (g_used.size() < 40) g_used.push_back(n);
    } else if (note[1] == 2 && size == sizeof(Current)) {
        Current c;
        memcpy(&c, at, sizeof c);
        if (PlaceSound(c.at) && std::isfinite(c.left) && c.left > 0 && c.left < 60 && std::isfinite(c.amount) && c.amount >= 0 && c.amount < 100 && g_heard.size() < 20) g_heard.push_back(c);
    }
    return true;
}
