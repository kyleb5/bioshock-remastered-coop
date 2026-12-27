// The friend's rockets, grenades, mines and bolts; see flight.h.
#include "shared.h"
#include "dumper.h"
#include "script.h"
#include "flight.h"

#include <mutex>
#include <string>

namespace {

enum { kDamager, kLocation, kRotationAt, kMesh, kFields };
Field g_f[kFields] = {{"ShockProjectile", "Damager", 0}, {"Actor", "Location", 0}, {"Actor", "Rotation", 0}, {"Actor", "StaticMesh", 0}};
struct Bit { const char* path; Field field; uint32_t mask; };
Bit g_deleted = {"Engine.Actor.bDeleteMe", {"Actor", "bDeleteMe", 0}, 0}, g_exploded = {"ShockGame.ExplosiveProjectile.HasExploded", {"ExplosiveProjectile", "HasExploded", 0}, 0};
enum { kSpawn, kDestroy, kSetLocation, kSetRotation, kSetStaticMesh, kSetDrawType, kSetCollision, kSetPhysics, kCalls };
const char* const kCallNames[kCalls] = {"Spawn", "Destroy", "SetLocation", "SetRotation", "SetStaticMesh", "SetDrawType", "SetCollision", "SetPhysics"};
int g_call[kCalls];
// What a blast looks like: those of these the level has.
const char* const kBlasts[] = {"FXClass.FragGrenadeExplosionB", "FXClass.FragGrenadeExplosion_Conc", "FXClass.FireballExplosionB", "FXClass.TurretExplosion_MG"};

struct Known { uint32_t object = 0, cls = 0; int name = 0, suffix = 0; };
struct New { Known it; uint64_t at; };
struct Mine { Known it; bool explodes; Flying last; FlightTeller teller; };
struct Fx { Known it; uint64_t until; };

std::vector<New> g_new;      // the game's thread alone: made while other code may hold the lock
std::mutex g_lock;           // everything below
bool g_ready = false, g_together = false, g_off = false;
uint64_t g_togetherAt = 0;
uint32_t g_forPlayer = 0, g_likeness = 0, g_blast[2] = {};
std::vector<Mine> g_mine;
std::vector<Flying> g_tell, g_ends;
std::vector<Fx> g_fx;
FlightBook g_book;
std::map<uint32_t, Known> g_made;             // by object
std::map<std::string, uint32_t> g_models;     // 0: this level has no such thing
uint32_t g_number = 0;

uint32_t Get(uint32_t at) { uint32_t v = 0; Peek(&v, at, 4); return v; }
Known Note(uint32_t o) { return {o, ClassOf(o), NameNumber(o), NameSuffix(o)}; }
bool Still(const Known& k) { return k.object && ClassOf(k.object) == k.cls && NameNumber(k.object) == k.name && NameSuffix(k.object) == k.suffix; }
bool Is(uint32_t o, const Bit& b) { return (Get(o + b.field.at) & b.mask) != 0; }

uint32_t Make(uint32_t player, uint32_t cls, const float at[3], const int turn[3])
{
    uint32_t made[64] = {};
    if (!cls || !ScriptCall(player, g_call[kSpawn], Code().Object(cls).Op(kNothing).Op(kNothing).Vector(at).Rotator(turn).Bool(true), made)) return 0;
    return made[0];
}
void Away(const Known& k) { if (Still(k) && !Is(k.object, g_deleted)) ScriptCall(k.object, g_call[kDestroy], Code()); }

// What this player has in the air or lying about.
void Fired(uint32_t player, uint64_t now)
{
    for (size_t i = 0; i < g_new.size();) {
        const New n = g_new[i];
        const uint32_t by = Still(n.it) ? Get(n.it.object + g_f[kDamager].at) : 0;
        const uint32_t mesh = by == player ? Get(n.it.object + g_f[kMesh].at) : 0;
        if (Still(n.it) && now - n.at < 1000 && (!by || (by == player && !mesh))) { ++i; continue; }  // not told yet whose it is
        g_new.erase(g_new.begin() + i);
        if (by != player || !mesh || g_mine.size() >= 24) continue;
        char model[128] = "", kind[128] = "";
        PathText(mesh, model, sizeof model);
        PathText(n.it.cls, kind, sizeof kind);
        Mine m = {};
        m.it = n.it;
        if (!*model || strlen(model) >= sizeof m.last.model) continue;
        m.explodes = IsKind(n.it.object, "ExplosiveProjectile");
        m.last.number = ++g_number;
        m.last.state = Flying::kThere;
        m.last.kind = strstr(kind, "RPG") ? Flying::kRocket : m.explodes ? Flying::kGrenade : Flying::kOther;
        memcpy(m.last.model, model, strlen(model) + 1);
        g_mine.push_back(m);
        Log("flight: you fired %s", kind);
    }
    for (size_t i = 0; i < g_mine.size();) {
        Mine& m = g_mine[i];
        const uint32_t o = m.it.object;
        const bool there = Still(m.it) && !Is(o, g_deleted), blown = Still(m.it) && m.explodes && Is(o, g_exploded);
        if (there) {
            Peek(m.last.at, o + g_f[kLocation].at, sizeof m.last.at);
            int turn[3] = {};
            Peek(turn, o + g_f[kRotationAt].at, sizeof turn);
            for (int k = 0; k < 3; ++k) m.last.turn[k] = static_cast<int16_t>(turn[k]);
        }
        if (!there || blown) {  // what explodes does not go in any other way
            m.last.state = m.explodes ? Flying::kBlast : Flying::kGone;
            if (Sound(m.last) && g_ends.size() < 50) g_ends.push_back(m.last);
            g_mine.erase(g_mine.begin() + i);
            continue;
        }
        if (m.teller.Due(m.last.at, now) && Sound(m.last) && g_tell.size() < 60) g_tell.push_back(m.last);
        ++i;
    }
}

// What the friend has.
void Watched(uint32_t player, uint64_t now, float seconds)
{
    g_book.Step(now, seconds);
    for (uint32_t o : g_book.away) if (g_made.count(o)) Away(g_made[o]), g_made.erase(o);
    g_book.away.clear();
    for (auto& p : g_book.all) {
        FlightBook::Seen& s = p.second;
        const int turn[3] = {static_cast<uint16_t>(s.last.turn[0]), static_cast<uint16_t>(s.last.turn[1]), static_cast<uint16_t>(s.last.turn[2])};
        if (s.object && !(g_made.count(s.object) && Still(g_made[s.object]))) g_made.erase(s.object), s.object = 0;
        if (!s.object) {
            auto model = g_models.find(s.last.model);
            if (model == g_models.end() || !model->second || !g_likeness) continue;
            const uint32_t o = Make(player, g_likeness, s.shown, turn);
            if (!o) continue;
            ScriptCall(o, g_call[kSetCollision], Code().Bool(false).Bool(false).Bool(false));
            ScriptCall(o, g_call[kSetPhysics], Code().Byte(0));
            ScriptCall(o, g_call[kSetStaticMesh], Code().Object(model->second));
            ScriptCall(o, g_call[kSetDrawType], Code().Byte(8));  // DT_StaticMesh
            s.object = o;
            g_made[o] = Note(o);
            Log("flight: your friend fired, shown as %s", s.last.model);
            continue;
        }
        ScriptCall(s.object, g_call[kSetLocation], Code().Vector(s.shown).Bool(true));
        ScriptCall(s.object, g_call[kSetRotation], Code().Rotator(turn));
    }
    static const int kLevel[3] = {};
    for (const Flying& b : g_book.blasts) {
        int shown = 0;
        for (uint32_t cls : g_blast) {
            const uint32_t o = g_fx.size() < 20 ? Make(player, cls, b.at, kLevel) : 0;
            if (o) g_fx.push_back({Note(o), now + 3000}), ++shown;
        }
        Log("flight: it went off at %.0f %.0f %.0f, %d effects", b.at[0], b.at[1], b.at[2], shown);
    }
    g_book.blasts.clear();
    for (size_t i = 0; i < g_fx.size();) {
        if (now < g_fx[i].until && Still(g_fx[i].it)) { ++i; continue; }
        Away(g_fx[i].it);
        g_fx.erase(g_fx.begin() + i);
    }
}

void Both(uint32_t player, uint64_t now, float seconds) { Fired(player, now), Watched(player, now, seconds); }

// A fault here turns only this off. No locks or lists of its own: they would stay behind.
void Guarded(uint32_t player, uint64_t now, float seconds)
{
    __try {
        Both(player, now, seconds);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_off = true;
        Log("flight: the game faulted (0x%08lX); shots in the air are not shared until restart", GetExceptionCode());
    }
}

void TakeAway()
{
    for (auto& p : g_made) Away(p.second);
    for (const Fx& f : g_fx) Away(f.it);
    g_made.clear(), g_fx.clear();
    for (auto& p : g_book.all) p.second.object = 0;
}

}  // namespace

void FlightPrepare(bool together)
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
        const uint32_t likeness = FindObject("Class", "Engine.SkeletalDecoration");
        uint32_t blast[2] = {};
        int n = 0;
        for (const char* name : kBlasts) if (n < 2) if (const uint32_t cls = FindObject("Class", name)) blast[n++] = cls;
        if (!all || !likeness) Log("flight: not everything was found here; shots in the air are not shared");
        if (!n) Log("flight: this level has none of the blasts");
        hold.lock();
        g_models.clear();
        g_likeness = likeness;
        memcpy(g_blast, blast, sizeof g_blast);
        g_ready = all && likeness;
    }
    g_together = together;
    g_togetherAt = GetTickCount64();
}

void FlightBegins(uint32_t projectile)
{
    if (g_new.size() < 40) g_new.push_back({Note(projectile), GetTickCount64()});
}

void FlightFrame(float seconds)
{
    std::lock_guard<std::mutex> hold(g_lock);
    const uint32_t player = PlayerObject();
    const uint64_t now = GetTickCount64();
    PlayerState me = {};
    if (g_off) { g_new.clear(); return; }
    if (player != g_forPlayer) {  // another level: all of it went with the last one
        g_forPlayer = player;
        g_new.clear(), g_mine.clear(), g_tell.clear(), g_ends.clear(), g_fx.clear(), g_made.clear(), g_book.Clear();
        if (!g_number) g_number = GetTickCount() << 8;
        return;
    }
    if (!g_ready || !PlayerNow(me)) return;
    if (!g_together || now - g_togetherAt > 5000) {
        if (!g_made.empty() || !g_fx.empty()) TakeAway();
        g_new.clear(), g_mine.clear(), g_tell.clear(), g_ends.clear(), g_book.Clear();
        return;
    }
    Guarded(player, now, seconds > 0 && seconds < 0.25f ? seconds : 0.03f);
}

// None of the likenesses may end up in a saved game; they are made again after it.
void FlightBeforeSave()
{
    std::unique_lock<std::mutex> hold(g_lock, std::try_to_lock);
    if (hold.owns_lock() && !g_off && g_ready && PlayerObject() == g_forPlayer) TakeAway();
}

int FlightTrails(Streak* out, int most)
{
    std::lock_guard<std::mutex> hold(g_lock);
    return g_together ? g_book.Trails(out, most) : 0;
}

// Message: 'V' some of what this player has in the air, or the end of one.
void FlightTalk(const NoteSender& send)
{
    std::lock_guard<std::mutex> hold(g_lock);
    for (size_t i = 0; i < g_tell.size(); i += 10) {
        const size_t n = (std::min)(g_tell.size() - i, static_cast<size_t>(10));
        std::vector<uint8_t> m(1, 'V');
        m.insert(m.end(), reinterpret_cast<const uint8_t*>(&g_tell[i]), reinterpret_cast<const uint8_t*>(&g_tell[i] + n));
        send(m, false);
    }
    g_tell.clear();
    while (!g_ends.empty()) {
        std::vector<uint8_t> m(1, 'V');
        m.insert(m.end(), reinterpret_cast<const uint8_t*>(&g_ends[0]), reinterpret_cast<const uint8_t*>(&g_ends[0] + 1));
        if (!send(m, true)) return;
        g_ends.erase(g_ends.begin());
    }
}

bool FlightHear(const std::vector<uint8_t>& note)
{
    if (note.empty() || note[0] != 'V') return false;
    if ((note.size() - 1) % sizeof(Flying)) return true;
    for (size_t at = 1; at < note.size(); at += sizeof(Flying)) {
        Flying f;
        memcpy(&f, &note[at], sizeof f);
        if (!Sound(f)) continue;
        bool look;
        {
            std::lock_guard<std::mutex> hold(g_lock);
            if (!g_together || !g_ready) return true;
            look = g_models.size() < 60 && !g_models.count(f.model);
        }
        const uint32_t model = look ? FindObject("StaticMesh", f.model) : 0;  // slow: not while the game waits
        std::lock_guard<std::mutex> hold(g_lock);
        if (look) {
            g_models[f.model] = model;
            if (!model) Log("flight: this level has no %s", f.model);
        }
        g_book.Hear(f, GetTickCount64());
    }
    return true;
}
