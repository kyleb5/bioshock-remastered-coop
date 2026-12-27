// Reads the level's enemies and carries out what the bookkeeping asks for.
#include "shared.h"
#include "dumper.h"
#include "foes.h"
#include "carry.h"
#include "script.h"
#include "world.h"

#include <algorithm>
#include <memory>
#include <mutex>
#include <string>

namespace {

enum { kLevel, kPawnList, kHealthAt, kLocationAt, kRotationAt, kLabelAt, kPhysicsAt, kStateAt, kMostAt, kTurretHack, kCameraHack, kBotOwner, kBotsMost, kProtects, kBurning, kFrozen, kBerserk, kShocked, kTime, kTurretShots, kBotShots, kProtectEnd, kArchetype, kSpawner, kFieldCount };
Field g_f[kFieldCount] = {{"Actor", "Level", 0}, {"LevelInfo", "PawnList", 0}, {"Pawn", "Health", 0}, {"Actor", "Location", 0},
                          {"Actor", "Rotation", 0}, {"Actor", "Label", 0}, {"Actor", "Physics", 0}, {"ShockAI", "AIState", 0},
                          {"ShockPawn", "MaxHealth", 0}, {"Turret", "bIsHacked", 0}, {"SecurityCamera", "bIsHacked", 0},
                          {"SecurityBot", "CurrentOwner", 0}, {"ShockPawn", "MaxBotControllables", 0},
                          {"Protector", "bProtectingPlayer", 0}, {"ShockPawn", "BurningUntil", 0}, {"ShockPawn", "FrozenUntil", 0},
                          {"ShockPawn", "BerserkUntil", 0}, {"ShockPawn", "ShockedUntil", 0}, {"LevelInfo", "TimeSeconds", 0},
                          {"Turret", "HackedDamageMultiplier", 0}, {"SecurityBot", "HackedDamageMultiplier", 0}, {"Protector", "EndProtectingPlayerTime", 0},
                          {"ShockAI", "OurAIArchetype", 0}, {"LevelInfo", "SpawningManager", 0}, };
uint32_t g_hackBit[3];             // of the turret, the camera and the Big Daddy
enum { kTakeSimpleDamage, kRemoveHealth, kAddHealth, kBecomeAggressive, kSetLocation, kSetRotation, kSetHacked, kHackSucceeded, kHack, kStartAlarm, kStopAlarm, kProtect, kSetBurning, kSetFrozen, kSetBerserk, kSetShocked, kIsDormant, kUse, kFastTrace, kCameraMind, kEffect, kHackedEffect, kRepopulate, kSpawnAI, kNone, kDestroy, kGetSpeed, kSetSpeed, kMayChoose, kHands, kMayAct, kActChoose, kBegin, kFinish, kInterrupt, kSpawn, kCalls };
const char* const kCallNames[kCalls] = {"TakeSimpleDamage", "RemoveHealth", "AddHealth", "BecomeAggressive", "SetLocation", "SetRotation",
                                        "SetHacked", "OnHackSucceeded", "Hack", "StartAlarm", "StopAlarm",
                                        "BeginProtectingPlayer", "SetBurning", "SetFrozen", "SetBerserk", "SetShocked", "IsDormant", "Use", "FastTrace",
                                        "GetCameraCommanderAction", "TriggerEffectEvent", "HackSucceeded", "SetRepopulationEnabled", "SpawnScriptedAI", "None", "Destroy", "HavokGetLinearVelocity", "HavokSetLinearVelocity",
                                        "CanSaveOrPacify", "GetHands", "CanExecuteAction", "ExorciseGatherer", "BeginExorcisingGatherer", "OnCompletedExorcisingGatherer", "InterruptGathererInteraction", "Spawn"};
int g_call[kCalls];

std::mutex g_lock;                 // everything below
std::unique_ptr<FoeBook> g_book;
std::vector<Foe> g_foes;
uint32_t g_forPlayer = 0;
bool g_ready = false, g_together = false, g_host = false;
float g_kin[3];
uint64_t g_togetherAt = 0;

struct Who { uint64_t id; bool fixed, ai, scripted, throws, sister; int machine;  uint32_t name; int suffix; };
std::map<uint32_t, Who> g_who;     // by object; game thread

enum { kGame, kManager, kAlarmOn, kAlarmTarget, kAlarmLeft, kAlarmBots, kAlarmCount, kAlarmFields };
Field g_a[kAlarmFields] = {{"LevelInfo", "Game", 0}, {"ShockGameInfo", "SecurityManager", 0}, {"SecurityManager", "bIsAlarmOn", 0},
                           {"SecurityManager", "AlarmTarget", 0}, {"SecurityManager", "AlarmTimeRemaining", 0},
                           {"SecurityManager", "AlarmBotClass", 0}, {"SecurityManager", "NumDesiredBotsForAlarm", 0}};
AlarmBook g_alarm;
AlarmBook::Do g_alarmDo = AlarmBook::kNothingToDo;  // what the friend's game asks for
uint32_t g_alarmBots = 0, g_alarmMine = 0;          // classes: to start with, and this game's own
int g_alarmCount = 0, g_alarmMany = 0;

// The host's game decides who wanders about. The friend's has what is missing brought
// in, looking the same.
struct Wanted { uint64_t id; std::string kind, look, label; int lookSuffix, labelSuffix; };
std::vector<uint64_t> g_ask, g_asked;   // to ask the host about; the host is asked about
std::vector<Wanted> g_answer, g_bring;  // what to say about those; what to bring here
std::map<uint64_t, uint64_t> g_askedAt;

uint32_t Get(uint32_t at) { uint32_t v = 0; Peek(&v, at, 4); return v; }
float GetF(uint32_t at) { float v = 0; Peek(&v, at, 4); return v == v ? v : 0; }

uint64_t Hash(uint64_t h, const char* s)
{
    for (; *s; ++s) h = (h ^ static_cast<uint8_t>(*s >= 'A' && *s <= 'Z' ? *s + 32 : *s)) * 1099511628211ull;
    return (h ^ 255) * 1099511628211ull;
}

const Who& Look(uint32_t pawn)
{
    uint32_t cls = ClassOf(pawn);
    int suffix = NameSuffix(pawn), name = NameNumber(pawn);
    Who& w = g_who[pawn];
    if (w.id && w.name == static_cast<uint32_t>(name) && w.suffix == suffix) return w;
    char kind[96] = "", label[96] = "";
    NameText(NameNumber(cls), kind, sizeof kind);
    NameText(static_cast<int>(Get(pawn + g_f[kLabelAt].at)), label, sizeof label);
    w.name = name;
    w.suffix = suffix;
    w.id = Hash(Hash(14695981039346656037ull, kind), label) + static_cast<uint64_t>(suffix) * kFoeStep;
    w.fixed = strstr(kind, "Turret") || strstr(kind, "Camera");
    w.scripted = strstr(kind, "ScriptedAI") != nullptr;
    w.throws = strstr(kind, "Grenadier") != nullptr;
    w.machine = strstr(kind, "Turret") ? 1 : strstr(kind, "SecurityCamera") ? 2 : strstr(kind, "SecurityBot") ? 3 : IsKind(pawn, "Protector") ? 4 : 0;
    // A Little Sister walks about in each game by herself; only what becomes of her
    // is shared, see SisterBook.
    const bool sister = strstr(kind, "Gatherer") && !strstr(kind, "PlayerEscorted");
    w.sister = sister && IsKind(pawn, "Gatherer");
    w.ai = strcmp(kind, "ShockPlayer") != 0 && !strstr(kind, "Scout") && !sister;
    return w;
}

bool Hacked(uint32_t pawn, int machine)
{
    if (machine == 3) return g_f[kBotOwner].at && Get(pawn + g_f[kBotOwner].at) != 0;
    int which = machine == 4 ? 2 : machine - 1;  // a Big Daddy made to follow counts like a hacked bot
    uint32_t at = machine ? g_f[which == 2 ? kProtects : which ? kCameraHack : kTurretHack].at : 0;
    return machine && at && (Get(pawn + at) & g_hackBit[which]) != 0;
}

void BotRoom(uint32_t player, int friends)
{
    uint32_t at = player + g_f[kBotsMost].at;
    int now = static_cast<int>(Get(at));
    static int own = 0;
    if (!g_f[kBotsMost].at || now < 1 || now > 20) return;
    if (!own || now < own) own = now;
    if (now != own + friends) *reinterpret_cast<int*>(static_cast<uintptr_t>(at)) = own + friends;
}

struct Quiet { int name, suffix; uint32_t at; float own; };
std::map<uint32_t, Quiet> g_quiet;  // machines whose shots do not count here now

// How hard a hacked machine hits: as the game has it, or not at all.
void Shots(uint32_t pawn, int machine, bool count)
{
    static std::map<int, float> own;  // by kind of machine; the same for all of a kind
    uint32_t at = machine == 1 ? g_f[kTurretShots].at : machine == 3 ? g_f[kBotShots].at : 0;
    if (!at) return;
    float now = GetF(pawn + at);
    int kind = NameNumber(ClassOf(pawn));
    if (now > 0) own[kind] = now;
    auto it = own.find(kind);
    if (it == own.end() || (now > 0) == count) return;
    *reinterpret_cast<float*>(static_cast<uintptr_t>(pawn + at)) = count ? it->second : 0.0f;
    Log("foes: the shots of machine %d count %s, %.2f", NameSuffix(pawn), count ? "here" : "in your friend's game", GetF(pawn + at));
    if (count) g_quiet.erase(pawn);
    else g_quiet[pawn] = {NameNumber(pawn), NameSuffix(pawn), at, it->second};
}

// Without the friend, and in a save, they all hit as the game has it.
void ShotsBack()
{
    for (const auto& q : g_quiet)
        if (NameNumber(q.first) == q.second.name && NameSuffix(q.first) == q.second.suffix)
            *reinterpret_cast<float*>(static_cast<uintptr_t>(q.first + q.second.at)) = q.second.own;
    g_quiet.clear();
}

// How long a Big Daddy follows depends on the plasmid of the one who made him. Here
// he goes on for as long as he does in the friend's game, and a little.
void KeepFollowing(uint32_t pawn)
{
    if (g_f[kProtectEnd].at)
        *reinterpret_cast<float*>(static_cast<uintptr_t>(pawn + g_f[kProtectEnd].at)) = GetF(Get(pawn + g_f[kLevel].at) + g_f[kTime].at) + 3.0f;
}

// What the game does itself when a camera is hacked, without the "press any key"
// message: that is for the one who hacked it, not for a friend in a fight.
void HackCamera(uint32_t pawn)
{
    uint32_t mind[64] = {};
    if (!ScriptCall(pawn, g_call[kCameraMind], Code(), mind) || !mind[0]) return;  // not awake yet: again later
    ScriptCall(pawn, g_call[kEffect], Code().Name(g_call[kHackedEffect]));
    *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(pawn + g_f[kCameraHack].at)) |= g_hackBit[1];
    ScriptCall(mind[0], g_call[kHackSucceeded], Code().Object(PlayerObject()));
}

void Order(uint32_t pawn, const Foe& f, const FoeOrder& o)
{
    if (o.hack && g_who[pawn].machine) {
        static const int kHow[] = {kSetHacked, kHackSucceeded, kHack, kProtect};
        int machine = g_who[pawn].machine;
        Code c;
        c.Object(PlayerObject());
        if (machine == 2) HackCamera(pawn);
        else ScriptCall(pawn, g_call[kHow[machine - 1]], c);
        if (machine == 4) KeepFollowing(pawn);
        char path[128];
        PathText(pawn, path, sizeof path);
        Log("foes: %s_%d hacked by your friend, %s", path, NameSuffix(pawn), Hacked(pawn, machine) ? "on your side too" : "not listening yet");
    }
    if (o.turn) {
        Code c;
        ScriptCall(pawn, g_call[kUse], c.Object(PlayerObject()));
        Log("foes: bot %d switched %s by your friend", NameSuffix(pawn), f.off ? "on" : "off");
    }
    if (o.states && !o.kill)
        for (int i = 0; i < 4; ++i)
            if (o.states & 1 << i) {
                // The fire's damage is counted in the friend's game already.
                Code c;
                c.Float(i == 0 ? 0.01f : 1.0f).Object(PlayerObject());
                ScriptCall(pawn, g_call[kSetBurning + i], c);
                static const char* const kWhat[] = {"on fire", "frozen", "enraged", "shocked"};
                Log("foes: number %d is %s, by your friend", NameSuffix(pawn), kWhat[i]);
            }
    if (o.kill) {
        Code c;
        c.Byte(18).Float(100000.0f).Float(1.0f).Object(0);  // 18 is plain damage; most of the others are burns and shocks
        ScriptCall(pawn, g_call[kTakeSimpleDamage], c);
        char path[128];
        PathText(pawn, path, sizeof path);
        Log("foes: %s_%d killed by your friend, health now %.0f", path, NameSuffix(pawn), GetF(pawn + g_f[kHealthAt].at));
        return;
    }
    if (o.health >= 0) {
        Code c;
        float by = f.health - o.health;
        c.Float(by > 0 ? by : -by);
        ScriptCall(pawn, g_call[by > 0 ? kRemoveHealth : kAddHealth], c);
    }
    if (o.anger) {
        Code c;
        ScriptCall(pawn, g_call[kBecomeAggressive], c);
    }
    if (o.move) {
        // The game deletes whatever ends up inside a wall or floor, so it slides only
        // where the way is open; one far from everybody goes straight there.
        const bool asleep = (Get(pawn + g_f[kPhysicsAt].at) & 255) == 9;
        uint32_t open[64] = {};
        bool slide = !asleep && ScriptCall(pawn, g_call[kFastTrace], Code().Vector(o.goal).Vector(f.at), open) && open[0];
        Code c;
        c.Vector(slide ? o.to : o.goal).Bool(true);
        ScriptCall(pawn, g_call[kSetLocation], c);
    }
    if (o.turned) {
        const int turn[3] = {0, static_cast<uint16_t>(o.yaw), 0};
        ScriptCall(pawn, g_call[kSetRotation], Code().Rotator(turn));
    }
}

Code& Named(Code& c, int name, int suffix) { return c.Op(kName).Raw(&name, 4).Raw(&suffix, 4); }

// The host: what those are that the friend's game does not have.
void Answer(const std::vector<uint32_t>& pawns)
{
    for (uint32_t p : pawns) {
        auto w = g_who.find(p);
        if (g_asked.empty() || !p || w == g_who.end() || std::find(g_asked.begin(), g_asked.end(), w->second.id) == g_asked.end()) continue;
        char kind[128] = "", look[96] = "", label[96] = "";
        PathText(ClassOf(p), kind, sizeof kind);
        const uint32_t type = Get(p + g_f[kArchetype].at);
        if (type) NameText(NameNumber(type), look, sizeof look);
        NameText(static_cast<int>(Get(p + g_f[kLabelAt].at)), label, sizeof label);
        g_answer.push_back({w->second.id, kind, look, label, type ? NameSuffix(type) : 0, static_cast<int>(Get(p + g_f[kLabelAt].at + 4))});
    }
    g_asked.clear();
}

// The friend's side: the same enemies as the host's game has.
void Match(uint32_t player, uint32_t level, uint64_t now)
{
    static uint64_t next = 0;
    static uint32_t quietFor = 0;
    if (now < next) return;
    next = now + 500;
    const uint32_t spawner = Get(level + g_f[kSpawner].at);
    if (!spawner || !g_f[kArchetype].at) return;
    if (quietFor != spawner) {
        quietFor = spawner;
        g_askedAt.clear(), g_bring.clear(), g_ask.clear();
        ScriptCall(spawner, g_call[kRepopulate], Code().Bool(false));
        Log("foes: who wanders about is up to the host's game");
    }
    std::vector<FoeReport> missing = g_book->Missing(now, 700);
    // The same kind with another number: it is that one.
    for (size_t i = 0; i < missing.size();) {
        uint32_t best = 0;
        float least = 1e30f;
        for (auto& p : g_who) {
            if (!SameKindOfFoe(p.second.id, missing[i].id) || NameNumber(p.first) != static_cast<int>(p.second.name) || NameSuffix(p.first) != p.second.suffix) continue;
            const Foe* f = nullptr;
            for (const Foe& x : g_foes) if (x.id == p.second.id) f = &x;
            if (!f || !g_book->OnlyHere(*f, now, 700)) continue;
            float far2 = 0;
            for (int k = 0; k < 3; ++k) far2 += (f->at[k] - missing[i].at[k]) * (f->at[k] - missing[i].at[k]);
            if (far2 < least) least = far2, best = p.first;
        }
        if (!best) { ++i; continue; }
        Log("foes: number %d here is another number in the host's game", g_who[best].suffix);
        g_book->Forget(g_who[best].id);
        g_who[best].id = missing[i].id;
        missing.erase(missing.begin() + i);
    }
    for (const FoeReport& m : g_book->Missing(now, 3000)) {
        if ((m.flags & (kFixed | kHacked)) || g_ask.size() >= 20) continue;
        uint64_t& at = g_askedAt[m.id];
        if (!at || now - at > 5000) at = now, g_ask.push_back(m.id);
    }
    for (const Wanted& b : g_bring) {
        const FoeReport* to = nullptr;
        for (const FoeReport& m : missing) if (m.id == b.id) to = &m;
        const uint32_t cls = to ? FindObject("Class", b.kind.c_str()) : 0;
        if (!cls || !(IsClass(cls, "Aggressor") || IsClass(cls, "Protector")) || IsClass(cls, "ScriptedAI")) continue;
        int names[2] = {};
        const char* texts[] = {b.look.c_str(), b.label.c_str()};
        FindNameNumbers(texts, 2, names);
        uint32_t made[64] = {};
        Code c;
        c.Object(cls);
        Named(c, static_cast<int>(Get(player + g_f[kLabelAt].at)), static_cast<int>(Get(player + g_f[kLabelAt].at + 4)));
        if (b.label.empty() || names[1] <= 0) c.Name(g_call[kNone]);
        else Named(c, names[1], b.labelSuffix);
        c.Object(0).Name(g_call[kNone]).Float(0).Float(0).Bool(false).Op(kNothing);
        if (b.look.empty() || names[0] <= 0) c.Name(g_call[kNone]);
        else Named(c, names[0], b.lookSuffix);
        c.Bool(true).Bool(true);
        ScriptCall(spawner, g_call[kSpawnAI], c, made);
        if (!made[0]) { Log("foes: %s could not be brought here", b.kind.c_str()); continue; }
        ScriptCall(made[0], g_call[kSetLocation], Code().Vector(to->at).Bool(true));
        g_who.erase(made[0]);
        Look(made[0]);
        g_who[made[0]].id = b.id;
        Log("foes: %s brought here, as in the host's game", b.kind.c_str());
    }
    g_bring.clear();
    // One that wanders about in this game only.
    int gone = 0;
    for (const Foe& f : g_foes) {
        if (f.fixed || f.acting || f.hacked || f.angry || !g_book->OnlyHere(f, now, 12000)) continue;
        for (auto& p : g_who) {
            if (p.second.id != f.id || !(IsKind(p.first, "Aggressor")) || gone) continue;
            char label[96] = "";
            NameText(static_cast<int>(Get(p.first + g_f[kLabelAt].at)), label, sizeof label);
            char kind[96] = "";
            NameText(NameNumber(ClassOf(p.first)), kind, sizeof kind);
            if (*label && _stricmp(label, "None") && _stricmp(label, kind)) continue;  // one a script made: it may wait for it
            uint32_t seen = 1;
            ScriptCall(player, g_call[kFastTrace], Code().Vector(f.at), &seen);
            if (seen) continue;
            Log("foes: number %d is in this game only, and goes", p.second.suffix);
            ScriptCall(p.first, g_call[kDestroy], Code());
            ++gone;
        }
    }
}

void Alarm(uint32_t player, uint32_t level)
{
    for (const Field& f : g_a) if (!f.at) return;
    uint32_t game = Get(level + g_a[kGame].at), manager = game ? Get(game + g_a[kManager].at) : 0;
    if (!manager || g_call[kStartAlarm] <= 0 || g_call[kStopAlarm] <= 0) return;
    bool on = (Get(manager + g_a[kAlarmOn].at) & 1) && Get(manager + g_a[kAlarmTarget].at) == player;
    if (on) g_alarmMine = Get(manager + g_a[kAlarmBots].at), g_alarmMany = static_cast<int>(Get(manager + g_a[kAlarmCount].at));
    g_alarm.Step(on, static_cast<int>(Get(manager + g_a[kAlarmLeft].at)));
    AlarmBook::Do now = g_alarm.Heard(g_alarmDo);
    g_alarmDo = AlarmBook::kNothingToDo;
    Code c;
    if (now == AlarmBook::kStart && g_alarmBots) {
        ScriptCall(manager, g_call[kStartAlarm], c.Object(player).Object(player).Object(g_alarmBots).Int(g_alarmCount));
        Log("foes: your friend set off an alarm, %d bots", g_alarmCount);
    } else if (now == AlarmBook::kStop) {
        ScriptCall(manager, g_call[kStopAlarm], c.Bool(true));
        Log("foes: your friend switched the alarm off");
    }
}

// Bombs just made, by the enemies of either kind of game; game thread.
struct Bomb { uint32_t object, cls; int name, suffix; uint64_t foe, madeAt; bool held; float at[3], way[3]; };
std::vector<Bomb> g_bombs;
uint32_t g_bombBegins = 0;          // the function each projectile runs first
ThrowBook g_throws;
std::vector<FoeThrow> g_thrown;     // to tell of
enum { kDamager, kAmmo, kFactory, kWhen, kFuse, kAfter, kOuter, kInner, kLasts, kNear, kBombFields };
Field g_b[kBombFields] = {{"ShockProjectile", "Damager", 0}, {"ShockProjectile", "ProjectileData", 0}, {"ShockProjectile", "DamageFactoryClass", 0},
                          {"ExplosiveProjectile", "ExplodeOnNextImpact", 0}, {"ExplosiveProjectile", "bShouldStartFuseOnImpact", 0}, {"ExplosiveProjectile", "FuseTime", 0},
                          {"ExplosiveProjectile", "OuterDamageRadius", 0}, {"ExplosiveProjectile", "InnerDamageRadius", 0},
                          {"ExplosiveProjectile", "DamageDuration", 0}, {"ExplosiveProjectile", "ExplodeNearOtherPawnsRadius", 0}};

bool Still(const Bomb& b) { return ClassOf(b.object) == b.cls && NameNumber(b.object) == b.name && NameSuffix(b.object) == b.suffix; }
void Fly(const Bomb& b, const float at[3], const float way[3])
{
    ScriptCall(b.object, g_call[kSetLocation], Code().Vector(at).Bool(true));
    ScriptCall(b.object, g_call[kSetSpeed], Code().Vector(way));
}

// What a bomb of this game is like, to be made in the other one.
FoeBomb Like(uint32_t bomb)
{
    FoeBomb b = {};
    for (const Field& f : g_b) if (!f.at) return b;
    if (!IsKind(bomb, "ExplosiveProjectile")) return b;
    const uint32_t ammo = Get(bomb + g_b[kAmmo].at), factory = Get(bomb + g_b[kFactory].at);
    if (!ammo || !factory) return b;
    PathText(ClassOf(ammo), b.ammo, sizeof b.ammo);
    PathText(factory, b.factory, sizeof b.factory);
    b.when = Get(bomb + g_b[kWhen].at) & 3, b.fuse = Get(bomb + g_b[kFuse].at) & 1;
    b.after = GetF(bomb + g_b[kAfter].at), b.outer = GetF(bomb + g_b[kOuter].at), b.inner = GetF(bomb + g_b[kInner].at);
    b.lasts = GetF(bomb + g_b[kLasts].at), b.near_ = GetF(bomb + g_b[kNear].at);
    PathText(ClassOf(bomb), b.cls, sizeof b.cls);  // last: empty means that it cannot be told
    return b;
}

// Throws one the thrower of this game does not throw.
uint32_t Make(const FoeThrow& t)
{
    char cls[64], ammoIs[64], factoryIs[64];
    memcpy(cls, t.bomb.cls, 64), memcpy(ammoIs, t.bomb.ammo, 64), memcpy(factoryIs, t.bomb.factory, 64);
    cls[63] = ammoIs[63] = factoryIs[63] = 0;
    for (const char* name : {cls, ammoIs, factoryIs}) if (strncmp(name, "Shock", 5)) return 0;
    uint32_t foe = 0;
    for (auto& w : g_who) if (w.second.id == t.foe && w.second.throws) foe = w.first;
    for (const Field& f : g_b) if (!f.at) return 0;
    const uint32_t kind = FindObject("Class", cls), ammoKind = FindObject("Class", ammoIs), factory = FindObject("Class", factoryIs);
    if (!foe || !kind || !ammoKind || !factory || !strstr(cls, "Projectile")) return 0;
    static uint32_t ammo = 0, ammoIndex = 0;
    if (!ammo || ObjectAt(ammoIndex) != ammo || ClassOf(ammo) != ammoKind) {
        ammo = 0;
        char path[128], map[64] = "";
        PathText(PlayerObject(), map, sizeof map);
        map[strcspn(map, ".")] = 0;
        for (uint32_t i = 0; i < 400000 && !ammo; ++i) {
            const uint32_t o = ObjectAt(i);
            if (!o || ClassOf(o) != ammoKind) continue;
            PathText(o, path, sizeof path);
            if (!_strnicmp(path, map, strlen(map))) ammo = o, ammoIndex = i;
        }
        if (!ammo) return 0;
    }
    const size_t before = g_bombs.size();
    const int level[3] = {};
    uint32_t made[64] = {};
    if (!ScriptCall(PlayerObject(), g_call[kSpawn], Code().Object(kind).Op(kNothing).Op(kNothing).Vector(t.at).Rotator(level).Bool(true), made) || !made[0]) return 0;
    if (g_bombs.size() > before) g_bombs.resize(before);  // the mod's own, not one to hold back
    const uint32_t o = made[0];
    if (ClassOf(o) != kind || !IsKind(o, "ExplosiveProjectile")) return 0;
    auto put = [&](int field, uint32_t v) { *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(o + g_b[field].at)) = v; };
    auto putF = [&](int field, float v) { *reinterpret_cast<float*>(static_cast<uintptr_t>(o + g_b[field].at)) = v; };
    put(kAmmo, ammo), put(kFactory, factory), put(kDamager, foe), put(kWhen, t.bomb.when & 3), put(kFuse, t.bomb.fuse & 1);
    putF(kAfter, t.bomb.after), putF(kOuter, t.bomb.outer), putF(kInner, t.bomb.inner), putF(kLasts, t.bomb.lasts), putF(kNear, t.bomb.near_);
    ScriptCall(o, g_call[kSetSpeed], Code().Vector(t.way));
    return o;
}

// The last ones thrown, for the friend may still catch one that is gone here.
std::deque<FoeThrow> g_flown;
void Flies(const FoeThrow& t, uint32_t object)
{
    CarryBomb(BombTag(t.foe, t.at, t.way), object);
    g_flown.push_back(t);
    if (g_flown.size() > 20) g_flown.pop_front();
}

void Bombs(uint64_t now)
{
    static const float kStill[3] = {};
    if (const uint64_t tag = CarryWants())
        for (size_t i = 0; i < g_flown.size(); ++i) {
            if (BombTag(g_flown[i].foe, g_flown[i].at, g_flown[i].way) != tag) continue;
            const uint32_t o = g_flown[i].bomb.cls[0] ? Make(g_flown[i]) : 0;
            if (o) CarryBomb(tag, o);
            Log("foes: a bomb your friend caught, gone here, %s", o ? "made again" : "could not be made again");
            break;
        }
    for (const ThrowBook::Go& go : g_throws.Step(now)) {
        if (!go.bomb) {
            if (!go.as.bomb.cls[0]) continue;
            const uint32_t made = Make(go.as);
            if (made) Flies(go.as, made);
            Log("foes: a bomb only your friend's game threw, %s, from %.0f %.0f %.0f", made ? "made here" : "could not be made", go.as.at[0], go.as.at[1], go.as.at[2]);
            continue;
        }
        for (size_t i = 0; i < g_bombs.size(); ++i) {
            const Bomb b = g_bombs[i];
            if (b.object != go.bomb || !b.held) continue;
            g_bombs.erase(g_bombs.begin() + i);
            if (!Still(b)) break;
            if (go.fly) Fly(b, go.as.at, go.as.way), Flies(go.as, b.object);
            else ScriptCall(b.object, g_call[kDestroy], Code());
            Log(go.fly ? "foes: a bomb flies as in your friend's game, from %.0f %.0f %.0f" : "foes: a bomb your friend's game did not throw, taken away at %.0f %.0f %.0f",
                go.fly ? go.as.at[0] : b.at[0], go.fly ? go.as.at[1] : b.at[1], go.fly ? go.as.at[2] : b.at[2]);
            break;
        }
    }
    for (size_t i = 0; i < g_bombs.size();) {
        Bomb& b = g_bombs[i];
        if (!Still(b) || now - b.madeAt > 6000) { g_bombs.erase(g_bombs.begin() + i); continue; }
        if (b.held) { Fly(b, b.at, kStill); ++i; continue; }
        const uint32_t by = Get(b.object + g_b[kDamager].at);
        if (!by && now - b.madeAt < 1000) { ++i; continue; }  // not told yet whose it is
        auto w = g_who.find(by);
        if (!by || w == g_who.end() || !w->second.throws) { g_bombs.erase(g_bombs.begin() + i); continue; }
        // Some are carried a while first; it is thrown once it moves.
        float speed[64] = {};
        if (!ScriptCall(b.object, g_call[kGetSpeed], Code(), speed) || !Peek(b.at, b.object + g_f[kLocationAt].at, sizeof b.at)) { g_bombs.erase(g_bombs.begin() + i); continue; }
        if (std::fabs(speed[0]) + std::fabs(speed[1]) + std::fabs(speed[2]) < 150) { ++i; continue; }
        memcpy(b.way, speed, sizeof b.way);
        b.foe = w->second.id;
        if (g_book->PlacedByFriend(b.foe)) {
            b.held = true;
            b.madeAt = now;
            g_throws.Mine(b.object, b.foe, now);
            ++i;
            continue;
        }
        FoeThrow t = {b.foe, {b.at[0], b.at[1], b.at[2]}, {b.way[0], b.way[1], b.way[2]}, Like(b.object)};
        g_thrown.push_back(t);
        Flies(t, b.object);
        Log("foes: number %d throws a bomb from %.0f %.0f %.0f", w->second.suffix, b.at[0], b.at[1], b.at[2]);
        g_bombs.erase(g_bombs.begin() + i);
    }
}

// The friend is gone: whatever is held back flies on as it was thrown.
void BombsGo()
{
    for (const Bomb& b : g_bombs) if (b.held && Still(b)) Fly(b, b.at, b.way);
    g_bombs.clear();
    g_throws = ThrowBook();
    g_thrown.clear();
    g_flown.clear();
}

// Little Sisters. The first list is the game thread's alone: a choice is seen while
// other code may hold the lock.
struct Chosen { uint32_t sister; bool harvest; };
std::vector<Chosen> g_choseNow;
std::vector<SisterChoice> g_chose;  // to tell of
SisterBook g_sisters;
uint32_t g_choiceBegins = 0;        // the function that starts either scene
uint32_t g_settled = 0;             // the bit that says somebody has chosen
bool g_choiceMine = true;           // not while carrying out the friend's
enum { kTarget, kSettledAt, kChoiceFields };
Field g_c[kChoiceFields] = {{"ShockPlayer", "CurrentExorcismTarget", 0}, {"Gatherer", "HasBeenSavedOrPacified", 0}};

void Sisters(uint32_t player, const PlayerState& me, const std::vector<uint32_t>& pawns, uint64_t now)
{
    static uint64_t playingSince = 0;
    for (const Chosen& c : g_choseNow) {
        SisterChoice s = {Look(c.sister).id, {}, static_cast<uint8_t>(c.harvest)};
        if (!Peek(s.at, c.sister + g_f[kLocationAt].at, sizeof s.at)) continue;
        g_sisters.Mine(s.sister, s.at, now);
        g_chose.push_back(s);
        Log("sister: number %d, you chose to %s; told your friend", NameSuffix(c.sister), c.harvest ? "harvest" : "rescue");
    }
    g_choseNow.clear();
    const uint32_t target = Get(player + g_c[kTarget].at);
    if (!target) playingSince = 0;
    else if (playingSince && now - playingSince > 45000) {  // it must never keep the player's hands
        playingSince = 0;
        Log("sister: the scene did not end by itself; ended");
        ScriptCall(player, g_call[kInterrupt], Code());
    }
    if (!g_sisters.Waiting() || target) return;
    std::vector<Sister> here;
    for (uint32_t p : pawns) {
        if (!p || !Look(p).sister) continue;
        Sister s = {p, Look(p).id, {}, false, false};
        s.open = GetF(p + g_f[kHealthAt].at) > 0 && !(Get(p + g_c[kSettledAt].at) & g_settled);
        uint32_t ready[64] = {};
        s.ready = s.open && ScriptCall(p, g_call[kMayChoose], Code(), ready) && ready[0];
        if (Peek(s.at, p + g_f[kLocationAt].at, sizeof s.at)) here.push_back(s);
    }
    SisterBook::Now mine = {PauseWanted(), false, {me.location[0], me.location[1], me.location[2]}};
    uint32_t hands[64] = {}, may[64] = {};
    // With busy hands the game would take the controls away and never start the scene.
    mine.able = !DownedLife() && ScriptCall(player, g_call[kHands], Code(), hands) && hands[0] &&
                ScriptCall(hands[0], g_call[kMayAct], Code().Name(g_call[kActChoose]), may) && may[0];
    const SisterBook::Go go = g_sisters.Step(here, mine, now);
    if (go.what == SisterBook::kNothing) return;
    Log("sister: number %d, your friend chose to %s; %s", NameSuffix(go.object), go.harvest ? "harvest" : "rescue", go.what == SisterBook::kPlay ? "it plays here too" : "done here without the scene");
    g_choiceMine = false;
    if (go.what == SisterBook::kPlay) {
        ScriptCall(player, g_call[kBegin], Code().Object(go.object).Bool(go.harvest));
        playingSince = now;
    } else {
        uint32_t* at = reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(player + g_c[kTarget].at));
        *at = go.object;
        ScriptCall(player, g_call[kFinish], Code().Bool(go.harvest));
        *at = 0;
    }
    g_choiceMine = true;
}

}  // namespace

void FoesBegins(uint32_t function, uint32_t self, uint32_t locals)
{
    if (function && function == g_choiceBegins && g_choiceMine && self == PlayerObject()) {
        const uint32_t sister = Get(locals);
        if (sister && g_choseNow.size() < 4) g_choseNow.push_back({sister, (Get(locals + 4) & 1) != 0});
        return;
    }
    if (!function || function != g_bombBegins || g_bombs.size() >= 40) return;
    g_bombs.push_back({self, ClassOf(self), NameNumber(self), NameSuffix(self), 0, GetTickCount64(), false, {}, {}});
}

void FoesPrepare(bool together, bool host, const float kin[3])
{
    uint32_t player = PlayerObject();
    if (player && !g_f[kStateAt].at) {
        FindFields(g_f, kFieldCount);
        FindFields(g_a, kAlarmFields);
        FindFields(g_b, kBombFields);
        if (g_b[kDamager].at) g_bombBegins = FindObject("Function", "ShockGame.ShockProjectile.PostBeginPlay");
        FindFields(g_c, kChoiceFields);
        const uint32_t settled = FindObject("BoolProperty", "ShockAI.Gatherer.HasBeenSavedOrPacified");
        if (g_c[kTarget].at && g_c[kSettledAt].at && settled && Peek(&g_settled, settled + 0x9C, 4) && g_settled)
            g_choiceBegins = FindObject("Function", "ShockGame.ShockPlayer.BeginExorcisingGatherer");
        if (!g_choiceBegins) Log("sister: not where expected, each player chooses for their own");
        if (!g_bombBegins) Log("foes: bombs not found, each game throws its own");
        static const char* const kBits[] = {"ShockAI.Turret.bIsHacked", "ShockAI.SecurityCamera.bIsHacked", "ShockAI.Protector.bProtectingPlayer"};
        for (int i = 0; i < 3; ++i) {
            uint32_t flag = FindObject("BoolProperty", kBits[i]);
            if (!flag || !Peek(&g_hackBit[i], flag + 0x9C, 4)) g_hackBit[i] = 0;
        }
    }
    static uint32_t named = 0;
    if (player && named != player) named = player, FindNameNumbers(kCallNames, kCalls, g_call);
    std::lock_guard<std::mutex> hold(g_lock);
    g_ready = player && g_f[kStateAt].at && g_f[kPawnList].at && g_call[kTakeSimpleDamage] > 0;
    if (!together || player != g_forPlayer || !g_book || g_host != host) {
        if (together || g_book) g_book.reset(together ? new FoeBook(host) : nullptr);
        g_foes.clear();
        g_alarm.Forget();
        g_sisters = SisterBook();
        g_chose.clear();
        g_alarmDo = AlarmBook::kNothingToDo;
        g_forPlayer = player;
        g_host = host;
    }
    g_together = together;
    g_togetherAt = GetTickCount64();
    if (kin) memcpy(g_kin, kin, sizeof g_kin);
}

void FoesFrame(float seconds)
{
    std::lock_guard<std::mutex> hold(g_lock);
    uint32_t player = PlayerObject();
    uint64_t now = GetTickCount64();
    if (!g_ready || !g_together || !g_book || player != g_forPlayer || now - g_togetherAt > 2000) {
        if (player != g_forPlayer) g_quiet.clear(), g_bombs.clear();  // another level: they are gone
        ShotsBack();
        BombsGo();
        g_choseNow.clear();
        return;
    }
    PlayerState me = {};
    if (!PlayerNow(me)) return;
    uint32_t level = Get(player + g_f[kLevel].at), list[2] = {};
    if (!level || !Peek(list, level + g_f[kPawnList].at, sizeof list) || list[1] > 2000) return;
    Alarm(player, level);
    std::vector<uint32_t> pawns(list[1]);
    if (pawns.empty() || !Peek(pawns.data(), list[0], list[1] * 4)) return;
    if (g_who.size() > 3000) g_who.clear();
    // The game takes the dead off its list at once; look at those a little longer.
    static std::map<uint32_t, uint64_t> listed;
    static uint32_t listedFor = 0, lastFor = 0;
    if (listedFor != player) listed.clear(), listedFor = player;
    for (uint32_t p : pawns) listed[p] = now;
    for (auto it = listed.begin(); it != listed.end();) {
        auto w = g_who.find(it->first);
        if (it->second != now && w != g_who.end() && static_cast<int>(w->second.name) == NameNumber(it->first) &&
            w->second.suffix == NameSuffix(it->first) && GetF(it->first + g_f[kHealthAt].at) <= 0)
            pawns.push_back(it->first);
        if (now - it->second > 2000) it = listed.erase(it);
        else ++it;
    }
    // One that goes without dying: worth knowing where it was last.
    struct Last { float at[3], health; uint64_t movedAt; uint32_t physics; char name[96]; };
    static std::map<uint32_t, Last> last;
    if (lastFor != player) last.clear(), lastFor = player;
    for (auto it = last.begin(); it != last.end();) {
        auto seen = listed.find(it->first);
        if (seen != listed.end() && seen->second == now) { ++it; continue; }
        const Last& l = it->second;
        if (l.health > 0)
            Log("foes: %s is gone, last at %.0f %.0f %.0f, physics %u, moved from here %lld ms ago", l.name, l.at[0], l.at[1], l.at[2], l.physics,
                l.movedAt ? static_cast<long long>(now - l.movedAt) : -1LL);
        it = last.erase(it);
    }
    g_foes.clear();
    int friends = 0;
    float time = GetF(level + g_f[kTime].at);
    for (uint32_t p : pawns) {
        if (!p || p == player) continue;
        const Who& w = Look(p);
        if (!w.ai) continue;
        Foe f;
        f.id = w.id;
        f.fixed = w.fixed;
        const uint32_t physics = Get(p + g_f[kPhysicsAt].at) & 255;
        // 0: a script has taken its legs away. A flying bot has none, and is like that all the time.
        f.acting = w.scripted || (physics == 0 && w.machine != 3);
        f.throws = w.throws;
        f.hacked = Hacked(p, w.machine);
        if (w.machine == 3 && f.hacked) {
            uint32_t off[64] = {};
            f.off = ScriptCall(p, g_call[kIsDormant], Code(), off) && off[0];
        }
        if (!Peek(f.at, p + g_f[kLocationAt].at, sizeof f.at)) continue;
        f.yaw = static_cast<int16_t>(Get(p + g_f[kRotationAt].at + 4));
        f.health = GetF(p + g_f[kHealthAt].at);
        f.angry = (Get(p + g_f[kStateAt].at) & 255) == 2;
        for (int i = 0; i < 4; ++i) if (g_f[kBurning + i].at && GetF(p + g_f[kBurning + i].at) > time) f.states |= 1 << i;
        FoeOrder o = g_book->Step(f, me.location, g_kin, now, seconds);
        // A friend's bot does not take the place of one this player could have. The
        // room for it has to be there before it is hacked.
        if (w.machine == 3 && g_f[kBotsMost].at) friends += g_book->FriendsBot(f) || (o.hack && !f.hacked) || (o.turn && f.off);
        if ((o.hack || o.turn) && w.machine == 3) BotRoom(player, friends);
        Order(p, f, o);
        Last& l = last[p];
        if (!l.name[0]) {
            char path[80];
            PathText(p, path, sizeof path);
            snprintf(l.name, sizeof l.name, "%s_%d", path, NameSuffix(p));
        }
        memcpy(l.at, f.at, sizeof l.at);
        l.health = f.health, l.physics = Get(p + g_f[kPhysicsAt].at) & 255;
        if (o.move) l.movedAt = now;
        if (w.machine == 4 && g_book->StillTheirs(f, now)) KeepFollowing(p);
        if (f.hacked) Shots(p, w.machine, g_book->ShotsCount(f, me.location, g_kin));
        g_foes.push_back(f);
    }
    BotRoom(player, friends);
    Bombs(now);
    if (g_choiceBegins) Sisters(player, me, pawns, now);
    if (g_host) Answer(pawns);
    else Match(player, level, now);
}

void FoesBeforeSave()
{
    std::unique_lock<std::mutex> hold(g_lock, std::try_to_lock);
    if (hold.owns_lock() && PlayerObject() == g_forPlayer) ShotsBack();
}

// Messages: 'F' reports, 'H' damage done, 'A' how much of it the host has taken,
// 'B' the alarm: on or off, how many bots, their class; 'T' a bomb thrown,
// 'C' what a player chose to do with a Little Sister.
void FoesTalk(uint64_t now, const NoteSender& send)
{
    static uint64_t nextReport = 0, nextHurt = 0;
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_together || !g_book) return;
    if (AlarmBook::Do news = g_alarm.TakeNews()) {
        char path[128] = "";
        PathText(g_alarmMine, path, sizeof path);
        std::vector<uint8_t> m = {'B', static_cast<uint8_t>(news), static_cast<uint8_t>(g_alarmMany < 1 ? 1 : g_alarmMany > 8 ? 8 : g_alarmMany)};
        m.insert(m.end(), path, path + strlen(path));
        if (!send(m, true)) g_alarm.Unsent(news);
    }
    for (const FoeThrow& t : g_thrown) {
        std::vector<uint8_t> m(1, 'T');
        m.insert(m.end(), reinterpret_cast<const uint8_t*>(&t), reinterpret_cast<const uint8_t*>(&t + 1));
        send(m, true);
    }
    g_thrown.clear();
    while (!g_chose.empty()) {
        std::vector<uint8_t> m(1, 'C');
        m.insert(m.end(), reinterpret_cast<const uint8_t*>(&g_chose[0]), reinterpret_cast<const uint8_t*>(&g_chose[0] + 1));
        if (!send(m, true)) break;
        g_chose.erase(g_chose.begin());
    }
    if (!g_ask.empty()) {
        std::vector<uint8_t> m(1, 'W');
        m.insert(m.end(), reinterpret_cast<uint8_t*>(g_ask.data()), reinterpret_cast<uint8_t*>(g_ask.data() + g_ask.size()));
        send(m, false);
        g_ask.clear();
    }
    for (const Wanted& w : g_answer) {
        std::vector<uint8_t> m(1, 'Y');
        m.insert(m.end(), reinterpret_cast<const uint8_t*>(&w.id), reinterpret_cast<const uint8_t*>(&w.id) + 8);
        const std::string words = w.kind + "|" + w.look + "|" + std::to_string(w.lookSuffix) + "|" + w.label + "|" + std::to_string(w.labelSuffix);
        m.insert(m.end(), words.begin(), words.end());
        send(m, false);
    }
    g_answer.clear();
    if (now >= nextReport) {
        nextReport = now + 100;
        std::vector<FoeReport> all = g_book->Reports(g_foes);
        constexpr size_t kEach = 30;
        for (size_t i = 0; i < all.size(); i += kEach) {
            std::vector<uint8_t> m(1, 'F');
            size_t n = all.size() - i < kEach ? all.size() - i : kEach;
            m.insert(m.end(), reinterpret_cast<uint8_t*>(&all[i]), reinterpret_cast<uint8_t*>(&all[i] + n));
            send(m, false);
        }
        if (g_host) {
            uint32_t taken = g_book->HurtsTaken();
            std::vector<uint8_t> m(1, 'A');
            m.insert(m.end(), reinterpret_cast<uint8_t*>(&taken), reinterpret_cast<uint8_t*>(&taken) + 4);
            send(m, false);
        }
    }
    if (!g_host && now >= nextHurt) {
        nextHurt = now + 50;
        std::vector<FoeHurt> hurts = g_book->Hurts();
        if (hurts.size() > 40) hurts.resize(40);
        if (!hurts.empty()) {
            std::vector<uint8_t> m(1, 'H');
            m.insert(m.end(), reinterpret_cast<uint8_t*>(hurts.data()), reinterpret_cast<uint8_t*>(hurts.data() + hurts.size()));
            send(m, false);  // repeated until the host says it has them
        }
    }
}

bool FoesHear(uint64_t now, const std::vector<uint8_t>& note)
{
    if (note.size() > 2 && note[0] == 'B') {
        std::string path(note.begin() + 3, note.end());
        // Only bots: the name comes from another PC.
        uint32_t cls = path.size() < 120 && path.find("Bot") != std::string::npos ? FindObject("Class", path.c_str()) : 0;
        std::lock_guard<std::mutex> hold(g_lock);
        if (!g_together || !g_book || (note[1] != AlarmBook::kStart && note[1] != AlarmBook::kStop)) return true;
        g_alarmDo = static_cast<AlarmBook::Do>(note[1]);
        g_alarmBots = cls;
        g_alarmCount = note[2] < 1 ? 1 : note[2] > 8 ? 8 : note[2];
        if (!cls && note[1] == AlarmBook::kStart) Log("foes: your friend's alarm sends bots this game does not know, %s", path.c_str());
        return true;
    }
    if (note.size() > 8 && (note[0] == 'W' || note[0] == 'Y')) {
        std::lock_guard<std::mutex> hold(g_lock);
        if (!g_together || g_host != (note[0] == 'W')) return true;
        uint64_t id = 0;
        if (note[0] == 'W') {
            for (size_t i = 1; i + 8 <= note.size() && g_asked.size() < 40; i += 8) memcpy(&id, &note[i], 8), g_asked.push_back(id);
            return true;
        }
        memcpy(&id, &note[1], 8);
        std::string words(note.begin() + 9, note.end()), part[5];
        for (int i = 0; i < 5; ++i) {
            const size_t end = words.find('|');
            part[i] = words.substr(0, end);
            words = end == std::string::npos ? "" : words.substr(end + 1);
        }
        if (part[0].size() > 120 || part[1].size() > 90 || part[3].size() > 90 || g_bring.size() > 40) return true;
        g_bring.push_back({id, part[0], part[1], part[3], atoi(part[2].c_str()), atoi(part[4].c_str())});
        return true;
    }
    if (note.size() == 1 + sizeof(FoeThrow) && note[0] == 'T') {
        std::lock_guard<std::mutex> hold(g_lock);
        FoeThrow t;
        memcpy(&t, &note[1], sizeof t);
        if (g_together && g_book) g_throws.Heard(t, now);
        return true;
    }
    if (note.size() == 1 + sizeof(SisterChoice) && note[0] == 'C') {
        std::lock_guard<std::mutex> hold(g_lock);
        SisterChoice c;
        memcpy(&c, &note[1], sizeof c);
        if (g_together && g_book && g_choiceBegins && !g_sisters.Heard(c, now)) Log("sister: your friend's choice came after one here");
        return true;
    }
    if (note.empty() || (note[0] != 'F' && note[0] != 'H' && note[0] != 'A')) return false;
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_together || !g_book) return true;
    const uint8_t* at = note.data() + 1;
    size_t size = note.size() - 1;
    if (note[0] == 'F')
        for (; size >= sizeof(FoeReport); at += sizeof(FoeReport), size -= sizeof(FoeReport)) {
            FoeReport r;
            memcpy(&r, at, sizeof r);
            g_book->Take(r, now);
        }
    else if (note[0] == 'H')
        for (; size >= sizeof(FoeHurt); at += sizeof(FoeHurt), size -= sizeof(FoeHurt)) {
            FoeHurt h;
            memcpy(&h, at, sizeof h);
            g_book->TakeHurt(h);
        }
    else if (!g_host && size == 4) {
        uint32_t upTo;
        memcpy(&upTo, at, 4);
        g_book->HurtsArrived(upTo);
    }
    static uint64_t said = 0;
    if (now - said > 5000) {
        said = now;
        size_t theirs = 0;
        for (const Foe& f : g_foes) theirs += g_book->PlacedByFriend(f.id);
        size_t only = 0;
        if (!g_host) for (const Foe& f : g_foes) only += g_book->OnlyHere(f, now, 3000);
        Log("foes: %u here, %u placed by your friend's game, %u only in theirs, %u only here", static_cast<unsigned>(g_foes.size()),
            static_cast<unsigned>(theirs), static_cast<unsigned>(g_book->Missing(now, 3000).size()), static_cast<unsigned>(only));
    }
    return true;
}
