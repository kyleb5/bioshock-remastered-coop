// Reads the level's enemies and carries out what the bookkeeping asks for.
#include "shared.h"
#include "downed.h"
#include "dumper.h"
#include "foes.h"
#include "gait.h"
#include "carry.h"
#include "script.h"
#include "world.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>

namespace {

enum { kLevel, kPawnList, kHealthAt, kLocationAt, kRotationAt, kLabelAt, kPhysicsAt, kStateAt, kMostAt, kTurretHack, kCameraHack, kBotOwner, kBotsMost, kProtects, kBurning, kFrozen, kBerserk, kShocked, kTime, kTurretShots, kBotShots, kProtectEnd, kArchetype, kSpawner, kMarked, kMarkedAt, kLift, kThrust, kFieldCount };
Field g_f[kFieldCount] = {{"Actor", "Level", 0}, {"LevelInfo", "PawnList", 0}, {"Pawn", "Health", 0}, {"Actor", "Location", 0},
                          {"Actor", "Rotation", 0}, {"Actor", "Label", 0}, {"Actor", "Physics", 0}, {"ShockAI", "AIState", 0},
                          {"ShockPawn", "MaxHealth", 0}, {"Turret", "bIsHacked", 0}, {"SecurityCamera", "bIsHacked", 0},
                          {"SecurityBot", "CurrentOwner", 0}, {"ShockPawn", "MaxBotControllables", 0},
                          {"Protector", "bProtectingPlayer", 0}, {"ShockPawn", "BurningUntil", 0}, {"ShockPawn", "FrozenUntil", 0},
                          {"ShockPawn", "BerserkUntil", 0}, {"ShockPawn", "ShockedUntil", 0}, {"LevelInfo", "TimeSeconds", 0},
                          {"Turret", "HackedDamageMultiplier", 0}, {"SecurityBot", "HackedDamageMultiplier", 0}, {"Protector", "EndProtectingPlayerTime", 0},
                          {"ShockAI", "OurAIArchetype", 0}, {"LevelInfo", "SpawningManager", 0}, {"ShockPawn", "SecurityBeaconEndTime", 0}, {"ShockPawn", "SecurityBeaconTriggeredTime", 0},
                          {"SecurityBot", "AntiGravityForcePercentage", 0}, {"SecurityBot", "ThrustPercentage", 0}, };
uint32_t g_hackBit[3];             // of the turret, the camera and the Big Daddy
enum { kTakeSimpleDamage, kRemoveHealth, kAddHealth, kBecomeAggressive, kSetLocation, kSetRotation, kSetHacked, kHackSucceeded, kHack, kStartAlarm, kStopAlarm, kProtect, kSetBurning, kSetFrozen, kSetBerserk, kSetShocked, kIsDormant, kUse, kFastTrace, kCameraMind, kEffect, kHackedEffect, kRepopulate, kSpawnAI, kNone, kDestroy, kGetSpeed, kSetSpeed, kMayChoose, kHands, kMayAct, kActChoose, kBegin, kFinish, kInterrupt, kSpawn, kPushBody, kHasAnim, kPlayAnim, kAnimOn, kAnimRuns, kAnimRate, kAnimEase, kPhysical, kSkipExit, kSetVent, kSetEscort, kSetHers, kGetHers, kStun, kShowMark, kPowerDown, kMotors, kStartAll, kFromVent, kAnimName, kAnimTime, kAnimSetTime, kAnimFlags, kAnimLength, kHerBar, kSisterMind, kAwake, kEffectOff, kAfterWhom, kCalls };
const char* const kCallNames[kCalls] = {"TakeSimpleDamage", "RemoveHealth", "AddHealth", "BecomeAggressive", "SetLocation", "SetRotation",
                                        "SetHacked", "OnHackSucceeded", "Hack", "StartAlarm", "StopAlarm",
                                        "BeginProtectingPlayer", "SetBurning", "SetFrozen", "SetBerserk", "SetShocked", "IsDormant", "Use", "FastTrace",
                                        "GetCameraCommanderAction", "TriggerEffectEvent", "HackSucceeded", "SetRepopulationEnabled", "SpawnScriptedAI", "None", "Destroy", "HavokGetLinearVelocity", "HavokSetLinearVelocity",
                                        "CanSaveOrPacify", "GetHands", "CanExecuteAction", "ExorciseGatherer", "BeginExorcisingGatherer", "OnCompletedExorcisingGatherer", "InterruptGathererInteraction", "Spawn", "HavokSetLinearVelocityAll",
                                        "IsAnimationValid", "PlayAnimationOnChannelFlatEaseIn", "GetAnimationOnChannel", "IsAnimationHandleValid", "SetAnimationPlaybackRate", "FlatEaseOutAnimation",
                                        "BecomePhysical", "SetSkipExitFlag", "SetCurrentVent", "SetEscort", "SetCurrentGatherer", "GetCurrentGatherer", "BecomeStunned", "RetriggerSecurityBeaconEffect",
                                        "OnSecuritySystemInactive", "MotorsAreEnabled", "StartEverything", "SpawnGatherer",
                                        "GetAnimationName", "GetAnimationCurrentTime", "SetAnimationCurrentTime", "GetAnimationFlags", "GetAnimationLength", "UpdateEscortedGathererHealth", "GetGathererCommanderAction", "SetNormalAILODOverrideTime", "UnTriggerEffectEvent", "GetAttackTarget"};
int g_call[kCalls];

std::mutex g_lock;                 // everything below
std::unique_ptr<FoeBook> g_book;
std::vector<Foe> g_foes;
uint32_t g_forPlayer = 0;
bool g_ready = false, g_together = false, g_host = false;
float g_kin[3];
uint64_t g_togetherAt = 0;

struct Who {
    uint64_t id;
    bool copies, big, fixed, ai, scripted, throws, bombs, sister, climbs, route;
    int machine;
    uint32_t name;
    int suffix;
    uint64_t followsUntil;
    uint64_t attackUntil;
    int stoppedBody, stoppedUpper;
};
std::atomic<uint32_t> g_combatPlayer{0};
using DamageNotify = void(__thiscall*)(void*, const uint32_t*);
DamageNotify g_nativeDamageNotify = nullptr;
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

Who& Look(uint32_t pawn)
{
    uint32_t cls = ClassOf(pawn);
    int suffix = NameSuffix(pawn), name = NameNumber(pawn);
    Who& w = g_who[pawn];
    if (w.id && w.name == static_cast<uint32_t>(name) && w.suffix == suffix) return w;
    char kind[96] = "", label[96] = "";
    NameText(NameNumber(cls), kind, sizeof kind);
    NameText(static_cast<int>(Get(pawn + g_f[kLabelAt].at)), label, sizeof label);
    w.followsUntil = 0;
    w.attackUntil = 0;
    w.stoppedBody = w.stoppedUpper = 0;
    w.name = name;
    w.suffix = suffix;
    w.id = Hash(Hash(14695981039346656037ull, kind), label) + static_cast<uint64_t>(suffix) * kFoeStep;
    w.fixed = strstr(kind, "Turret") || strstr(kind, "Camera");
    w.climbs = IsKind(pawn, "CeilingCrawler");
    w.scripted = strstr(kind, "ScriptedAI") != nullptr;
    w.big = IsKind(pawn, "Atlas") || IsKind(pawn, "Protector");
    w.copies = w.big || (IsKind(pawn, "Aggressor") && !IsKind(pawn, "CeilingCrawler"));
    w.throws = strstr(kind, "Grenadier") != nullptr;
    w.route = strstr(kind, "PlayerEscorted") != nullptr;
    w.bombs = w.throws || IsKind(pawn, "Rosie");  // hers lie about until somebody comes near
    w.machine = strstr(kind, "Turret") ? 1 : strstr(kind, "SecurityCamera") ? 2 : strstr(kind, "SecurityBot") ? 3 : IsKind(pawn, "Protector") ? 4 : 0;
    // A Little Sister walks about in each game by herself; only what becomes of her
    // is shared, see SisterBook.
    const bool sister = strstr(kind, "Gatherer") && !strstr(kind, "PlayerEscorted");
    w.sister = sister && IsKind(pawn, "Gatherer");
    w.ai = strcmp(kind, "ShockPlayer") != 0 && !strstr(kind, "Scout") && !sister && !strstr(kind, "DecoyHuman") && !strstr(kind, "InsectSwarm");  // those: props.cpp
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
    if (o.sleep && g_call[kPowerDown] > 0) {
        ScriptCall(pawn, g_call[kPowerDown], Code());
        Log("foes: bot %d powers down, as in your friend's game", NameSuffix(pawn));
    }
    if (o.turn) {
        Code c;
        ScriptCall(pawn, g_call[kUse], c.Object(PlayerObject()));
        Log("foes: bot %d switched %s by your friend", NameSuffix(pawn), f.off ? "on" : "off");
    }
    if (o.states && !o.kill)
        for (int i = 0; i < 4; ++i)
            if (o.states & 1 << i) {
                const uint32_t until = pawn + g_f[kBurning + i].at;
                const float time = GetF(Get(pawn + g_f[kLevel].at) + g_f[kTime].at);
                static const char* const kWhat[] = {"on fire", "frozen", "enraged", "shocked"};
                if (f.states & 1 << i) {  // it is already: only for longer
                    if (g_f[kBurning + i].at) *reinterpret_cast<float*>(static_cast<uintptr_t>(until)) = time + o.left[i];
                    Log("foes: number %d stays %s for %.1f s more, as for your friend", NameSuffix(pawn), kWhat[i], o.left[i]);
                    continue;
                }
                // The fire's damage is counted in the friend's game already.
                Code c;
                c.Float(i == 0 ? 0.01f : 1.0f).Object(PlayerObject());
                ScriptCall(pawn, g_call[kSetBurning + i], c);
                const bool took = g_f[kBurning + i].at && GetF(until) > time;
                if (took && i > 0) *reinterpret_cast<float*>(static_cast<uintptr_t>(until)) = time + o.left[i];
                Log("foes: number %d is %s, by your friend, for %.1f s%s", NameSuffix(pawn), kWhat[i], o.left[i], took ? "" : ", but not here");
            }
    if (o.kill) {
        Code c;
        c.Byte(18).Float(100000.0f).Float(1.0f).Object(0);  // 18 is plain damage; most of the others are burns and shocks
        ScriptCall(pawn, g_call[kTakeSimpleDamage], c);
        // The sister who is walked along takes no harm from anyone but the splicers and the
        // like, so a blow from nobody does nothing. One in her own name counts.
        if (GetF(pawn + g_f[kHealthAt].at) > 0 && IsKind(pawn, "PlayerEscortedGatherer"))
            ScriptCall(pawn, g_call[kTakeSimpleDamage], Code().Byte(18).Float(100000.0f).Float(1.0f).Object(pawn));
        char path[128];
        PathText(pawn, path, sizeof path);
        Log("foes: %s_%d killed by your friend, health now %.0f", path, NameSuffix(pawn), GetF(pawn + g_f[kHealthAt].at));
        return;
    }
    if (o.push && g_call[kPushBody] > 0) {
        uint32_t open[64] = {};
        const float up[3] = {f.at[0], f.at[1], f.at[2] + 20}, to[3] = {o.goal[0], o.goal[1], o.goal[2] + 20};
        if (ScriptCall(pawn, g_call[kFastTrace], Code().Vector(to).Vector(up), open) && open[0]) {
            ScriptCall(pawn, g_call[kPushBody], Code().Vector(o.way));
            static uint64_t said = 0;
            if (GetTickCount64() - said > 500) {
                said = GetTickCount64();
                Log("foes: the body of number %d is %.0f from where it lies for your friend", NameSuffix(pawn),
                    std::hypot(std::hypot(o.goal[0] - f.at[0], o.goal[1] - f.at[1]), o.goal[2] - f.at[2]));
            }
        }
        return;
    }
    if (o.health >= 0) {
        Code c;
        float by = f.health - o.health;
        c.Float(by > 0 ? by : -by);
        ScriptCall(pawn, g_call[by > 0 ? kRemoveHealth : kAddHealth], c);
        if (g_call[kHerBar] > 0 && IsKind(pawn, "PlayerEscortedGatherer")) ScriptCall(pawn, g_call[kHerBar], Code());  // her bar at the edge of the screen
    }
    if (o.marked > 0 && g_f[kMarked].at && g_f[kMarkedAt].at && g_f[kTime].at) {  // Security Bullseye
        const float time = GetF(Get(pawn + g_f[kLevel].at) + g_f[kTime].at);
        *reinterpret_cast<float*>(static_cast<uintptr_t>(pawn + g_f[kMarkedAt].at)) = time;
        *reinterpret_cast<float*>(static_cast<uintptr_t>(pawn + g_f[kMarked].at)) = time + o.marked;
        if (g_call[kShowMark] > 0) ScriptCall(pawn, g_call[kShowMark], Code());
        Log("foes: number %d is marked for the bots by your friend, for %.1f s", NameSuffix(pawn), o.marked);
    }
    if (o.provoke) {
        // A scratch in this player's own name, as if they had hurt him themselves: he
        // forgets it again the way he does in the game.
        ScriptCall(pawn, g_call[kTakeSimpleDamage], Code().Byte(18).Float(1.0f).Float(1.0f).Object(PlayerObject()));
        Log("foes: number %d was only after your friend, takes you on too", NameSuffix(pawn));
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

// Legs for those who are moved while their own game has them stand. The walks are
// found among the names the game knows, some each frame, and each kind is asked which it has.
struct Gait { int name[kHeadings][2][2]; };
struct Stride { int handle, kind; bool fast; Heading side; int own, suffix; };
std::vector<int> g_walks;
uint32_t g_walksFor = 0;
int g_walksNext = 0;
bool g_walksDone = false;
std::map<uint32_t, int> g_acts;     // every name the game knows, by what the two games call it
bool Deleted(uint32_t o);
struct ChannelPlay {
    ActPlay play;
    uint64_t id = 0;
    uint32_t clip = 0;
    int handle = 0;
    float length = 0;
    bool held = false;
};
std::map<uint32_t, ChannelPlay> g_plays, g_upperPlays;
// One that only follows would walk where it wants to by itself and be drawn back, its legs
// going and it getting nowhere. So its own walking takes it nowhere, and it is walked along.
struct Slow { int own, suffix; float speed; };
std::map<uint32_t, Slow> g_slow;
Field g_speedAt = {"Pawn", "GroundSpeed", 0};
std::map<int, Gait> g_gaits;        // by kind
std::map<uint32_t, Stride> g_strides;
std::map<uint32_t, int> g_fades;     // and the last one that was let go

int AskInt(uint32_t pawn, int call, const Code& c)
{
    uint32_t out[64] = {};
    return g_call[call] > 0 && ScriptCall(pawn, g_call[call], c, out) ? static_cast<int>(out[0]) : 0;
}

// A bot that is on but whose engine is not, as when its take-off was cut short, is
// started the way the game does without the slow take-off.
struct Up { int own, suffix; uint64_t since, looked; int starts; };
void Engine(uint32_t pawn, const Foe& f, uint64_t now)
{
    static std::map<uint32_t, Up> all;
    if (all.size() > 200) all.clear();
    Up& u = all[pawn];
    if (u.own != NameNumber(pawn) || u.suffix != NameSuffix(pawn)) u = {NameNumber(pawn), NameSuffix(pawn), now, 0, 0};
    if (f.off || f.health <= 0 || (f.states & 10)) { u.since = now; return; }  // off, frozen or shocked
    if (now - u.since < 12000 || now - u.looked < 1000 || u.starts >= 3 || g_call[kMotors] <= 0 || g_call[kStartAll] <= 0) return;
    u.looked = now;
    const bool runs = AskInt(pawn, kMotors, Code()) & 1;
    const float lift = g_f[kLift].at ? GetF(pawn + g_f[kLift].at) : 1, thrust = g_f[kThrust].at ? GetF(pawn + g_f[kThrust].at) : 1;
    if (runs && lift > 0.5f && thrust > 0.5f) { u.starts = 0; return; }
    if (g_f[kLift].at && lift <= 0.5f) *reinterpret_cast<float*>(static_cast<uintptr_t>(pawn + g_f[kLift].at)) = 1.0f;
    if (g_f[kThrust].at && thrust <= 0.5f) *reinterpret_cast<float*>(static_cast<uintptr_t>(pawn + g_f[kThrust].at)) = 1.0f;
    if (!runs) ScriptCall(pawn, g_call[kStartAll], Code());
    ++u.starts, u.since = now;
    Log("foes: bot %d was on but not flying (engine %s, lift %.2f, thrust %.2f), started", NameSuffix(pawn), runs ? "on" : "off", lift, thrust);
}

uint32_t ActWord(const char* text)
{
    uint32_t h = 2166136261u;
    for (; *text; ++text) h = (h ^ static_cast<uint8_t>(tolower(static_cast<uint8_t>(*text)))) * 16777619u;
    return h ? h : 1;
}

float AskFloat(uint32_t pawn, int call, const Code& c)
{
    float out[64] = {};
    return g_call[call] > 0 && ScriptCall(pawn, g_call[call], c, out) && out[0] == out[0] ? out[0] : 0;
}

// The move it makes now; walking about by itself is none.
void ReadAct(uint32_t pawn, Foe& f, int channel = 0)
{
    const int on = AskInt(pawn, kAnimOn, Code().Int(channel));
    if (!on || !(AskInt(pawn, kAnimRuns, Code().Int(on)) & 1)) return;
    const auto stride = g_strides.find(pawn);
    if (!channel && stride != g_strides.end() && stride->second.handle == on) return;
    // One of these on its way out is still not her own move. Told as one, the friend's game
    // took it over, and she walked on in a straight line there.
    const auto fades = g_fades.find(pawn);
    if (!channel && fades != g_fades.end() && fades->second == on) return;
    char text[128];
    if (!NameText(AskInt(pawn, kAnimName, Code().Int(on)), text, sizeof text) || !_stricmp(text, "None")) return;
    const float at = AskFloat(pawn, kAnimTime, Code().Int(on));
    const bool loops = (AskInt(pawn, kAnimFlags, Code().Int(on)) & 8) != 0;
    if (channel == 2) f.upper = ActWord(text), f.upperAt = at, f.upperLoops = loops;
    else f.act = ActWord(text), f.actAt = at, f.actLoops = loops;
}

// The sound responses belong to the held weapon, not the pawn. Never
// invoke the weapon's firing logic, spawn a projectile or change ammo.
Field g_gunFields[] = {{"RangedAggressor", "RangedWeapon", 0}, {"Rosie", "RangedWeapon", 0}};
uint32_t EnemyGun(uint32_t pawn)
{
    for (const Field& field : g_gunFields)
        if (field.at && IsKind(pawn, field.owner)) return Get(pawn + field.at);
    return 0;
}

bool MirroredGun(uint32_t gun)
{
    return gun && (IsKind(gun, "RangedAggressorPistolWeapon") || IsKind(gun, "SpawnedRangedAggressorPistolWeapon") ||
                   IsKind(gun, "RangedAggressorMachineGun") || IsKind(gun, "RosieRangedWeapon") ||
                   IsKind(gun, "RosieEliteRangedWeapon"));
}
enum { sShot, sBurst, sStop, sCount };
const char* const kSoundNames[sCount] = {"FiredSound", "IsFiring", "UnTriggerEffectEvent"};
int g_soundNames[sCount] = {};
uint32_t g_gunBegins = 0;           // the function that starts a gun firing
Field g_burstLeft[] = {{"Weapon", "BurstShotsRemaining", 0}};
struct GunAudio {
    uint64_t id = 0, seen = 0;
    BurstTimer burst;
    ShotCue cue;
    uint32_t gun = 0, index = 0;
    int name = 0, suffix = 0;
};
std::map<uint32_t, GunAudio> g_audio;
bool g_endAudio = false;  // latched across a disconnect and rapid reconnect, under g_lock

void StopBurst(GunAudio& a, uint32_t level)
{
    const uint32_t gun = a.gun;
    a.gun = 0;
    if (!gun || !level || ObjectAt(a.index) != gun || Get(gun + g_f[kLevel].at) != level || NameNumber(gun) != a.name ||
        NameSuffix(gun) != a.suffix || Deleted(gun) || !IsKind(gun, "RangedAggressorMachineGun")) return;
    const bool ok = ScriptCall(gun, g_soundNames[sStop], Code().Name(g_soundNames[sBurst]));
#ifdef BSCOOP_VIEWTEST
    Log("gunfx: %016llX stop IsFiring call=%d", static_cast<unsigned long long>(a.id), ok);
#else
    (void)ok;
#endif
}

void ExpireAudio(uint32_t player, uint64_t now, bool all)
{
    if (g_audio.empty()) return;
    const uint32_t level = player ? Get(player + g_f[kLevel].at) : 0;
    for (auto it = g_audio.begin(); it != g_audio.end();) {
        auto& a = it->second;
        if (a.gun && a.burst.End(now, all)) {
#ifdef BSCOOP_VIEWTEST
            Log("foeguard: %016llX burst ended on %s", static_cast<unsigned long long>(a.id), all ? "disconnect/reset" : "timeout");
#endif
            StopBurst(a, level);
        }
        if (all || now - a.seen > 1000) it = g_audio.erase(it);
        else ++it;
    }
}

void GunSound(uint32_t pawn, const Foe& f, const FoeOrder& o, uint64_t now)
{
    static const uint32_t pistol = ActWord("PI_Fire"), alt = ActWord("PI_Fire_B"),
                          smg = ActWord("smg_fire"), rivet = ActWord("MG_FireGun_Agg_mid");
    const uint32_t clip = o.mirrorUpper && !o.kill && f.health > 0 ? o.upper : 0;
    const bool burst = clip == smg;
    if (!burst && clip != pistol && clip != alt && clip != rivet) {
        auto it = g_audio.find(pawn);
        if (it != g_audio.end()) {
            if (it->second.gun) StopBurst(it->second, Get(pawn + g_f[kLevel].at));
            it->second.cue.Start(0, 0, false, now);
        }
        return;
    }
    GunAudio& a = g_audio[pawn];
    if (a.id != f.id) {
        if (a.gun) StopBurst(a, Get(pawn + g_f[kLevel].at));
        a = {};
        a.id = f.id;
    }
    a.seen = now;
    if (a.gun && !burst) StopBurst(a, Get(pawn + g_f[kLevel].at));
    if (clip == a.cue.clip && o.upperSample == a.cue.phase) return;
    const auto it = g_upperPlays.find(pawn);
    const bool mirrored = it != g_upperPlays.end() && it->second.id == f.id && it->second.handle &&
                          it->second.handle == AskInt(pawn, kAnimOn, Code().Int(2));
    const bool native = !(g_nativeDamageNotify && g_gunBegins) && !mirrored && (f.upper == clip || ((clip == pistol || clip == alt) &&
                                            (f.upper == pistol || f.upper == alt)));
    if (!a.cue.Start(clip, o.upperSample, native, now)) return;
    const uint32_t gun = EnemyGun(pawn);
    const int event = g_soundNames[burst ? sBurst : sShot];
    const bool valid = gun && !Deleted(gun) && Get(gun + g_f[kLevel].at) == Get(pawn + g_f[kLevel].at) &&
        (burst ? IsKind(gun, "RangedAggressorMachineGun") : clip == rivet ?
         (IsKind(gun, "RosieRangedWeapon") || IsKind(gun, "RosieEliteRangedWeapon")) :
         (IsKind(gun, "RangedAggressorPistolWeapon") || IsKind(gun, "SpawnedRangedAggressorPistolWeapon")));
    if (a.gun && a.gun == gun && valid) { a.burst.Shot(now); return; }
    if (a.gun) StopBurst(a, Get(pawn + g_f[kLevel].at));
    if (burst && valid && ObjectAt(a.index) != gun) a.index = ObjectIndex(gun);
    const bool ok = valid && event > 0 && g_call[kEffect] > 0 &&
                    (!burst || (g_soundNames[sStop] > 0 && ObjectAt(a.index) == gun && ScriptHas(gun, g_soundNames[sStop]))) &&
                    ScriptCall(gun, g_call[kEffect], Code().Name(event));
    if (burst && ok) {
        a.gun = gun;
        a.name = NameNumber(gun);
        a.suffix = NameSuffix(gun);
        a.burst.Shot(now);
    }
#ifdef BSCOOP_VIEWTEST
    char kind[96] = "none";
    if (gun) NameText(NameNumber(ClassOf(gun)), kind, sizeof kind);
    Log("gunfx: %016llX %s %s clip=%08X valid=%d call=%d", static_cast<unsigned long long>(f.id),
        kind, kSoundNames[burst ? sBurst : sShot], clip, valid, ok);
#endif
}

// Only slow down a clip we started. A new shot can reuse the same name
// without an intervening empty packet, so resume at its new phase.
bool UpdatePose(uint32_t pawn, int channel, ChannelPlay& state, uint32_t want,
                float at, bool loop, bool fresh)
{
    if (!state.handle || state.length <= 0) return false;
    const bool same = fresh && want && want == state.clip && !loop;
    const bool hold = same && HoldPose(at, state.length, loop);
    if (!hold && !state.held) return false;
    const int h = state.handle;
    if (AskInt(pawn, kAnimOn, Code().Int(channel)) != h || !(AskInt(pawn, kAnimRuns, Code().Int(h)) & 1)) {
        state.handle = 0;
        state.held = false;
        return false;
    }
    if (hold && !state.held) {
        AskInt(pawn, kAnimRate, Code().Int(h).Float(0.001f));
        AskInt(pawn, kAnimSetTime, Code().Int(h).Float((std::max)(0.0f, state.length - 0.005f)));
    } else if (!hold) {
        if (same) AskInt(pawn, kAnimSetTime, Code().Int(h).Float(at));
        AskInt(pawn, kAnimRate, Code().Int(h).Float(1.0f));
    }
    state.held = hold;
    return hold;
}

// The AI can install a fresh attack even while the pawn is being moved by
// the peer. End that specific clip once. Do not keep resetting its blend.
bool StopExtraAttack(uint32_t pawn, int channel, uint32_t clip, int handle)
{
    if (!clip || !handle) return false;
    char text[128];
    if (!NameText(AskInt(pawn, kAnimName, Code().Int(handle)), text, sizeof text) ||
        ActWord(text) != clip || !AttackClip(text)) return false;
    Who& w = g_who.at(pawn);
    int& last = channel ? w.stoppedUpper : w.stoppedBody;
    if (last != handle) {
        last = handle;
        w.attackUntil = GetTickCount64() + 1200;
        AskInt(pawn, kAnimEase, Code().Int(handle).Float(0.015f));
#ifdef BSCOOP_VIEWTEST
        Log("foeguard: %016llX stopped local %s channel %d", static_cast<unsigned long long>(w.id), text, channel);
#endif
    }
    return true;
}

// Weapon actions share the body with locomotion. Keep their handles separate
// and release only the animation we installed when ownership or the scene changes.
void UpperAction(uint32_t pawn, const Foe& f, const FoeOrder& o, uint64_t now)
{
    auto it = g_upperPlays.find(pawn);
    if (it != g_upperPlays.end() && it->second.id != f.id) {
        g_upperPlays.erase(it);
        it = g_upperPlays.end();
    }
    const bool stopped = o.mirrorUpper && f.upper && f.upper != o.upper && !o.kill && f.health > 0 &&
                         StopExtraAttack(pawn, 2, f.upper, AskInt(pawn, kAnimOn, Code().Int(2)));
    if (!o.mirrorUpper || !o.upper || o.kill || f.health <= 0) {
        if (it == g_upperPlays.end()) return;
        if (it->second.held && f.health > 0 && !o.kill)
            UpdatePose(pawn, 2, it->second, 0, 0, false, false);
        const int handle = it->second.handle;
        if (!stopped && handle && f.health > 0 && !f.acting && AskInt(pawn, kAnimOn, Code().Int(2)) == handle)
            AskInt(pawn, kAnimEase, Code().Int(handle).Float(0.08f));
        g_upperPlays.erase(it);
        return;
    }
    ChannelPlay& state = g_upperPlays[pawn];
    state.id = f.id;
    if (UpdatePose(pawn, 2, state, o.upper, o.upperAt, o.upperLoops, true)) return;
    const auto go = state.play.Step(o.upper, o.upperAt, o.upperLoops, f.upper, now, false);
    if (go != ActPlay::kPlay && (f.upper != o.upper || std::fabs(o.upperAt - f.upperAt) < 0.18f)) return;
    const auto name = g_acts.find(o.upper);
    if (name == g_acts.end() || !(AskInt(pawn, kHasAnim, Code().Name(name->second)) & 1)) return;
    const float length = AskFloat(pawn, kAnimLength, Code().Name(name->second));
    if (!CanMirror(o.upperAt, o.upperSample, length, o.upperLoops, o.mirrorUpper)) return;
    int handle = 0;
    if (go == ActPlay::kPlay) {
        handle = AskInt(pawn, kPlayAnim, Code().Int(2).Name(name->second).Float(0.04f).Int(o.upperLoops ? 8 : 2));
        if (handle) {
            state.handle = handle;
            state.clip = o.upper;
            state.length = length;
            if (UpdatePose(pawn, 2, state, o.upper, o.upperAt, o.upperLoops, true)) return;
        }
    } else if (state.play.CorrectPhase(o.upperAt, f.upperAt, length, o.upperLoops, now)) {
        handle = AskInt(pawn, kAnimOn, Code().Int(2));
    }
    if (handle && (go != ActPlay::kPlay || o.upperAt > 0.025f))
        AskInt(pawn, kAnimSetTime, Code().Int(handle).Float(ActPhase(o.upperAt, length, o.upperLoops)));
}

bool Act(uint32_t pawn, const Foe& f, const FoeOrder& o)
{
    auto it = g_plays.find(pawn);
    if (it != g_plays.end() && it->second.id != f.id) {
        g_plays.erase(it);
        it = g_plays.end();
    }
    const bool ended = !o.acts || f.health <= 0 || o.kill;
    if (ended && it == g_plays.end()) return false;
    ChannelPlay& state = g_plays[pawn];
    state.id = f.id;
    if (f.health > 0 && !o.kill && UpdatePose(pawn, 0, state, o.act, o.actAt, o.actLoops,
                                               !ended && o.recentBody)) return true;
    ActPlay& play = state.play;
    // What runs is not always known here: it is only read while she copies. A round one
    // that was begun for the friend's game would go on for good.
    bool round = play.act && play.act == f.act && f.actLoops;
    if (ended && !round && state.handle && !o.kill && f.health > 0 && AskInt(pawn, kAnimOn, Code().Int(0)) == state.handle)
        round = (AskInt(pawn, kAnimRuns, Code().Int(state.handle)) & 1) && (AskInt(pawn, kAnimFlags, Code().Int(state.handle)) & 8);
    const ActPlay::Do go = ended ? (round ? ActPlay::kEnd : ActPlay::kLeave)
                                 : play.Step(o.act, o.actAt, o.actLoops, f.act, GetTickCount64(), f.big);
    const bool extra = !ended && o.recentBody && f.act && f.act != o.act;
    if ((go == ActPlay::kEnd || extra) && !o.kill && f.health > 0) {
        const int handle = AskInt(pawn, kAnimOn, Code().Int(0));
        const bool stopped = extra && StopExtraAttack(pawn, 0, f.act, handle);
        if (!stopped && handle && go == ActPlay::kEnd) AskInt(pawn, kAnimEase, Code().Int(handle).Float(0.2f));
    }
    if (ended) { g_plays.erase(pawn); return false; }
    // A matching name alone is insufficient: both games may have started the
    // same attack independently, or their looping animations may have drifted.
    const bool matching = o.act && f.act == o.act;
    if (go != ActPlay::kPlay && !matching) return false;
    if (go != ActPlay::kPlay && std::fabs(o.actAt - f.actAt) < 0.18f) return true;
    const auto name = g_acts.find(o.act);
    if (name == g_acts.end() || !(AskInt(pawn, kHasAnim, Code().Name(name->second)) & 1)) return matching;
    const float lasts = AskFloat(pawn, kAnimLength, Code().Name(name->second));
    if (!CanMirror(o.actAt, o.bodySample, lasts, o.actLoops, o.recentBody)) return matching;
    if (go != ActPlay::kPlay) {
        if (play.CorrectPhase(o.actAt, f.actAt, lasts, o.actLoops, GetTickCount64())) {
            const int handle = AskInt(pawn, kAnimOn, Code().Int(0));
            if (handle) AskInt(pawn, kAnimSetTime, Code().Int(handle).Float(ActPhase(o.actAt, lasts, o.actLoops)));
        }
        return true;
    }
    const int handle = AskInt(pawn, kPlayAnim, Code().Int(0).Name(name->second).Float(0.12f).Int(o.actLoops ? 8 : 2));
    if (handle) {
        state.handle = handle;
        state.clip = o.act;
        state.length = lasts;
        if (UpdatePose(pawn, 0, state, o.act, o.actAt, o.actLoops, o.recentBody)) return true;
    }
    if (handle && o.actAt > 0.1f) AskInt(pawn, kAnimSetTime, Code().Int(handle).Float(ActPhase(o.actAt, lasts, o.actLoops)));
    return handle != 0;
}

void Stay(uint32_t pawn, bool on)
{
    auto it = g_slow.find(pawn);
    if (it != g_slow.end() && (it->second.own != NameNumber(pawn) || it->second.suffix != NameSuffix(pawn))) g_slow.erase(it), it = g_slow.end();
    if (!g_speedAt.at || (!on && it == g_slow.end())) return;
    float& speed = *reinterpret_cast<float*>(static_cast<uintptr_t>(pawn + g_speedAt.at));
    if (on) {
        if (speed > 1) g_slow[pawn] = {NameNumber(pawn), NameSuffix(pawn), speed}, speed = 1;
    } else {
        if (speed <= 1) speed = it->second.speed;
        g_slow.erase(it);
    }
}

// Before a save, and when the games part: it is the game's own to keep.
void AllWalk()
{
    for (const auto& s : std::map<uint32_t, Slow>(g_slow))
        if (!Deleted(s.first) && NameNumber(s.first) == s.second.own && NameSuffix(s.first) == s.second.suffix) Stay(s.first, false);
    g_slow.clear();
}

void FindWalks(uint32_t player)
{
    if (g_walksFor != player) g_walksFor = player, g_walks.clear(), g_gaits.clear(), g_strides.clear(), g_fades.clear(), g_acts.clear(), g_plays.clear(), g_slow.clear(), g_walksNext = 0, g_walksDone = false;
    const int count = NameCount();  // it grows as more is loaded
    const size_t had = g_walks.size();
    char text[128];
    for (int i = 0; i < 1500 && g_walksNext < count; ++i, ++g_walksNext)
        if (NameText(g_walksNext, text, sizeof text)) {
            if (strchr(text, '_')) g_acts.emplace(ActWord(text), g_walksNext);
            if (g_walks.size() < 1000 && (GaitScore(text, false, false) || GaitScore(text, false, false, kBackward) || GaitScore(text, false, false, kLeftward) || GaitScore(text, false, false, kRightward)))
                g_walks.push_back(g_walksNext);
        }
    if (g_walksDone && g_walks.size() != had) g_gaits.clear();
    if (g_walksDone || !count || g_walksNext < count) return;
    g_walksDone = true;
    Log("foes: %u names of walks", static_cast<unsigned>(g_walks.size()));
}

void Legs(uint32_t pawn, const Foe& f, float speed, Heading side)
{
    auto it = g_strides.find(pawn);
    if (it != g_strides.end() && (it->second.own != NameNumber(pawn) || it->second.suffix != NameSuffix(pawn))) it = g_strides.erase(it), it = g_strides.end();
    if (speed <= 0 || f.health <= 0) {
        if (it == g_strides.end()) return;
        if (AskInt(pawn, kAnimRuns, Code().Int(it->second.handle)) & 1) AskInt(pawn, kAnimEase, Code().Int(it->second.handle).Float(0.25f));
        g_fades[pawn] = it->second.handle;
        g_strides.erase(it);
        return;
    }
    if (!g_walksDone) return;
    const int kind = NameNumber(ClassOf(pawn));
    auto known = g_gaits.find(kind);
    if (known == g_gaits.end()) {
        Gait g;
        int best[kHeadings][2][2] = {};
        char text[128], of[96] = "";
        memset(g.name, -1, sizeof g.name);
        NameText(kind, of, sizeof of);
        for (int name : g_walks) {
            if (!(AskInt(pawn, kHasAnim, Code().Name(name)) & 1) || !NameText(name, text, sizeof text)) continue;
            for (int s = 0; s < kHeadings; ++s) for (int a = 0; a < 2; ++a) for (int r = 0; r < 2; ++r) {
                const int score = GaitScore(text, a != 0, r != 0, static_cast<Heading>(s), GaitOf(of));
                if (score > best[s][a][r]) best[s][a][r] = score, g.name[s][a][r] = name;
            }
        }
        known = g_gaits.emplace(kind, g).first;
        char walk[96] = "none", run[96] = "none", back[96] = "none", left[96] = "none";
        NameText(g.name[0][0][0], walk, sizeof walk), NameText(g.name[0][1][1], run, sizeof run);
        NameText(g.name[kBackward][1][0], back, sizeof back), NameText(g.name[kLeftward][1][0], left, sizeof left);
        Log("foes: %s walks with %s, runs with %s, back with %s, left with %s", of, walk, run, back, left);
    }
    const int body = AskInt(pawn, kAnimOn, Code().Int(0));
    const bool busy = body && (AskInt(pawn, kAnimRuns, Code().Int(body)) & 1);
    if (it != g_strides.end() && (!busy || body != it->second.handle)) {
        g_strides.erase(it);
        it = g_strides.end();
        if (!f.copies) { g_book->WalkEnded(f.id); return; }
    }
    bool fast = speed > kRunsFrom;
    if (it != g_strides.end()) {
        if (it->second.fast) fast = speed > kRunsFrom * 0.8f;
        if (it->second.fast == fast && it->second.side == side) {
            AskInt(pawn, kAnimRate, Code().Int(it->second.handle).Float(GaitRate(speed, fast)));
            return;
        }
    } else if (f.angry && busy) return;  // never cut short a blow or shot
    int name = known->second.name[side][f.angry][fast];
    // Prefer the correct direction at another speed over a forward animation
    // that would visibly run backward or sideways.
    if (name < 0) name = known->second.name[side][f.angry][!fast];
    if (name < 0) return;
    const int handle = AskInt(pawn, kPlayAnim, Code().Int(0).Name(name).Float(f.copies ? 0.08f : 0.2f).Int(8));
    if (!handle) { if (!f.copies) g_book->WalkEnded(f.id); return; }
    AskInt(pawn, kAnimRate, Code().Int(handle).Float(GaitRate(speed, fast)));
    if (it == g_strides.end()) {
        static uint64_t said = 0;
        if (GetTickCount64() - said > 1000) said = GetTickCount64(), Log("foes: number %d is walked along, %.0f a second", NameSuffix(pawn), speed);
    }
    g_strides[pawn] = {handle, kind, fast, side, NameNumber(pawn), NameSuffix(pawn)};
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

// Brings one in, looking as it does in the friend's game. 0 if the game will not.
uint32_t Bring(uint32_t player, uint32_t spawner, uint32_t cls, const Wanted& b, const float at[3])
{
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
    if (!made[0]) { Log("foes: %s could not be brought here", b.kind.c_str()); return 0; }
    ScriptCall(made[0], g_call[kSetLocation], Code().Vector(at).Bool(true));
    g_who.erase(made[0]);
    Look(made[0]);
    g_who[made[0]].id = b.id;
    if (IsKind(made[0], "Gatherer")) {
        // As the game does for one who does not come out of a vent, with a Big Daddy who has none.
        ScriptCall(made[0], g_call[kPhysical], Code());
        ScriptCall(made[0], g_call[kSkipExit], Code().Bool(true));
        const auto nearest = [&](const char* kind, bool escort) {
            uint32_t best = 0;
            float least = 1e30f;
            for (uint32_t i = 0; i < 400000; ++i) {
                const uint32_t o = ObjectAt(i);
                float where[3];
                if (!o || !ClassOf(o) || !IsKind(o, kind) || Get(o + g_f[kLevel].at) != Get(player + g_f[kLevel].at)) continue;
                if (escort && (GetF(o + g_f[kHealthAt].at) <= 0 || Hacked(o, 4) || AskInt(o, kGetHers, Code()))) continue;
                if (!Peek(where, o + g_f[kLocationAt].at, sizeof where)) continue;
                float far2 = 0;
                for (int k = 0; k < 3; ++k) far2 += (where[k] - at[k]) * (where[k] - at[k]);
                if (far2 < least) least = far2, best = o;
            }
            return best;
        };
        if (const uint32_t vent = nearest("GathererVent", false)) ScriptCall(made[0], g_call[kSetVent], Code().Object(vent));
        const uint32_t daddy = nearest("Protector", true);
        if (daddy) {
            ScriptCall(made[0], g_call[kSetEscort], Code().Object(daddy));
            ScriptCall(daddy, g_call[kSetHers], Code().Object(made[0]));
        }
        Log("sister: she has %s here", daddy ? "a Big Daddy" : "no Big Daddy");
    }
    return made[0];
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
            const bool sisters = p.second.sister && (missing[i].states & kIsSister) && !(missing[i].flags & kAngry);  // whatever the vents called them
            if (!(sisters || SameKindOfFoe(p.second.id, missing[i].id)) || NameNumber(p.first) != static_cast<int>(p.second.name) || NameSuffix(p.first) != p.second.suffix) continue;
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
        if ((m.flags & kFixed) || g_ask.size() >= 20) continue;
        uint64_t& at = g_askedAt[m.id];
        if (!at || now - at > 5000) at = now, g_ask.push_back(m.id);
    }
    for (const Wanted& b : g_bring) {
        const FoeReport* to = nullptr;
        for (const FoeReport& m : missing) if (m.id == b.id) to = &m;
        const uint32_t cls = to ? FindObject("Class", b.kind.c_str()) : 0;
        if (!cls || !(IsClass(cls, "Aggressor") || IsClass(cls, "Protector") || IsClass(cls, "SecurityBot") || (IsClass(cls, "Gatherer") && !IsClass(cls, "PlayerEscortedGatherer"))) || IsClass(cls, "ScriptedAI")) {
            static std::map<std::string, int> said;
            if (to && !said[b.kind]++) Log("drift: %s is in your friend's game only, and is not brought", b.kind.c_str());
            continue;
        }
        // An alarm sends bots in each game by itself, a little apart.
        if (IsClass(cls, "SecurityBot")) {
            bool long_ = false;
            for (const FoeReport& m : g_book->Missing(now, 6000)) long_ |= m.id == b.id;
            if (!long_) continue;
        }
        if (!Bring(player, spawner, cls, b, to->at)) continue;
        Log("foes: %s brought here, as in the host's game", b.kind.c_str());
    }
    g_bring.clear();
    // One that wanders about in this game only.
    int gone = 0;
    for (const Foe& f : g_foes) {
        if (f.fixed || f.acting || f.hacked || !((!f.angry && g_book->OnlyHere(f, now, 12000)) || g_book->LostThere(f, now, 12000))) continue;
        for (auto& p : g_who) {
            if (p.second.id != f.id || !(IsKind(p.first, "Aggressor") || (p.second.sister && !f.ready && !f.stance)) || gone) continue;
            char label[96] = "";
            NameText(static_cast<int>(Get(p.first + g_f[kLabelAt].at)), label, sizeof label);
            char kind[96] = "";
            NameText(NameNumber(ClassOf(p.first)), kind, sizeof kind);
            if (!Wanderer(label, kind)) continue;  // one a script made: it may wait for it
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
    // Bots that go after somebody else for a while, as a decoy, are no alarm switched off.
    static bool mine = false;
    const bool sounds = Get(manager + g_a[kAlarmOn].at) & 1;
    mine = sounds && (mine || Get(manager + g_a[kAlarmTarget].at) == player);
    const bool on = mine;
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
std::map<uint32_t, float> g_byOthers;  // health lost to other enemies; game thread
uint32_t g_damaged = 0;             // the function that runs whenever one is hurt
bool g_lookAgain = false;           // name everybody anew: scripts rename some, and the friend has just looked
uint32_t g_visitThere = 0, g_visit = 0;
bool g_visitHeard = false;          // the host counts by it
uint32_t g_bombBegins = 0;          // the function each projectile runs first
ThrowBook g_throws;
std::vector<FoeThrow> g_thrown;     // to tell of
enum { kDamager, kAmmo, kFactory, kWhen, kFuse, kAfter, kOuter, kInner, kLasts, kNear, kBombFields };
Field g_b[kBombFields] = {{"ShockProjectile", "Damager", 0}, {"ShockProjectile", "ProjectileData", 0}, {"ShockProjectile", "DamageFactoryClass", 0},
                          {"ExplosiveProjectile", "ExplodeOnNextImpact", 0}, {"ExplosiveProjectile", "bShouldStartFuseOnImpact", 0}, {"ExplosiveProjectile", "FuseTime", 0},
                          {"ExplosiveProjectile", "OuterDamageRadius", 0}, {"ExplosiveProjectile", "InnerDamageRadius", 0},
                          {"ExplosiveProjectile", "DamageDuration", 0}, {"ExplosiveProjectile", "ExplodeNearOtherPawnsRadius", 0}};

// Objects the game has done with stay readable for a while, but calling them is fatal.
Field g_deletedAt = {"Actor", "bDeleteMe", 0};
uint32_t g_deletedBit = 0;
bool Deleted(uint32_t o) { return g_deletedBit && (Get(o + g_deletedAt.at) & g_deletedBit); }
bool Still(const Bomb& b) { return !Deleted(b.object) && ClassOf(b.object) == b.cls && NameNumber(b.object) == b.name && NameSuffix(b.object) == b.suffix; }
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
    for (auto& w : g_who) if (w.second.id == t.foe && w.second.bombs && NameSuffix(w.first) == w.second.suffix && !Deleted(w.first)) foe = w.first;
    for (const Field& f : g_b) if (!f.at) return 0;
    const uint32_t kind = FindObject("Class", cls), ammoKind = FindObject("Class", ammoIs), factory = FindObject("Class", factoryIs);
    if (!foe || !kind || !ammoKind || !factory || !strstr(cls, "Projectile"))
        return Log("foes: for that bomb there is no%s%s%s", foe ? "" : " thrower", kind && ammoKind ? "" : " such kind", factory ? "" : " damage"), 0;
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
    // Close to a floor or a wall the game refuses to make one; a little higher it may.
    for (float up : {0.0f, 25.0f, 50.0f, 80.0f}) {
        const float at[3] = {t.at[0], t.at[1], t.at[2] + up};
        if (ScriptCall(PlayerObject(), g_call[kSpawn], Code().Object(kind).Op(kNothing).Op(kNothing).Vector(at).Rotator(level).Bool(true), made) && made[0]) break;
        made[0] = 0;
    }
    if (!made[0]) return Log("foes: no room for that bomb"), 0;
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
        if (!by || w == g_who.end() || !w->second.bombs) { g_bombs.erase(g_bombs.begin() + i); continue; }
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
enum { kTarget, kSettledAt, kScaredBy, kChoiceFields };
Field g_c[kChoiceFields] = {{"ShockPlayer", "CurrentExorcismTarget", 0}, {"Gatherer", "HasBeenSavedOrPacified", 0}, {"Gatherer", "PanicInducer", 0}};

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
        Sister s = {p, Look(p).id, {}, false, false, (Get(p + g_f[kPhysicsAt].at) & 255) == 2};
        s.open = GetF(p + g_f[kHealthAt].at) > 0 && !(Get(p + g_c[kSettledAt].at) & g_settled);
        uint32_t ready[64] = {};
        s.ready = s.open && ScriptCall(p, g_call[kMayChoose], Code(), ready) && ready[0];
        if (Peek(s.at, p + g_f[kLocationAt].at, sizeof s.at)) here.push_back(s);
    }
    SisterChoice lost = {};
    const uint32_t spawner = Get(Get(player + g_f[kLevel].at) + g_f[kSpawner].at);
    if (spawner && g_sisters.Lacks(here, now, lost)) {
        const Wanted her = {lost.sister, "ShockAIClasses.SpawnedGatherer", "", "", 0, 0};
        const uint32_t cls = FindObject("Class", her.kind.c_str());
        const bool made = cls && Bring(player, spawner, cls, her, lost.at);
        Log("sister: your friend chose for one that is not here; %s", made ? "brought, so that it counts here too" : "she could not be brought");
    }
    SisterBook::Now mine = {PauseWanted(), false, {me.location[0], me.location[1], me.location[2]}};
    uint32_t hands[64] = {}, may[64] = {};
    // With busy hands the game would take the controls away and never start the scene.
    mine.able = !DownedLife() && ScriptCall(player, g_call[kHands], Code(), hands) && hands[0] &&
                ScriptCall(hands[0], g_call[kMayAct], Code().Name(g_call[kActChoose]), may) && may[0];
    const SisterBook::Go go = g_sisters.Step(here, mine, now);
    if (go.what == SisterBook::kNothing) return;
    Log("sister: number %d, your friend chose to %s; %s", NameSuffix(go.object), go.harvest ? "harvest" : "rescue", go.what == SisterBook::kPlay ? "it plays here too" : "done here without the scene");
    Meanwhile<bool> theirs(g_choiceMine, false);
    if (go.what == SisterBook::kPlay) {
        ScriptCall(player, g_call[kBegin], Code().Object(go.object).Bool(go.harvest));
        playingSince = now;
    } else {
        uint32_t* at = reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(player + g_c[kTarget].at));
        *at = go.object;
        ScriptCall(player, g_call[kFinish], Code().Bool(go.harvest));
        *at = 0;
    }
}

}  // namespace

// A Little Sister called from a vent is made by the game of whoever called her. The
// other one calls her from the same vent, or its player would find the doors she
// opens shut, and the scripts would run on without her.
enum { vUsed, vHit, vSpawn, vWatched };
const char* const kVentWatch[vWatched] = {"ShockAI.GathererVent.OnUsed", "ShockAI.GathererVent.TakeDamage", "ShockAI.GathererVent.SpawnGatherer"};
uint32_t g_ventWatch[vWatched] = {}, g_mayCall = 0;
enum { vInside, vMay, vEscorted, vWaitsAt, vFields };
Field g_vent[vFields] = {{"GathererVent", "CurrentAI", 0}, {"GathererVent", "bPlayerCanSpawn", 0}, {"ShockPlayer", "EscortedGatherer", 0}, {"GathererCommanderAction", "DistanceForPEGToWait", 0}};
uint32_t g_ventBy = 0;
uint64_t g_ventAt = 0;
bool g_ventOurs = false;
std::vector<uint32_t> g_ventNow;              // called from by this player; game thread
std::vector<std::string> g_ventTell;
std::string g_ventLast;                       // where the last one came out, called by either player
std::vector<std::pair<std::string, uint64_t>> g_ventDo;  // and since when it waits
// She stands and waves when her own game's player is further off than this. For her the
// friend counts just as much: with either of the two by her side she walks on in both games,
// and with neither she waits in both.
const float kNeverWaits = 1000000.0f;
// Crawling through a door or out of a vent. Told to wait in the middle of it, or moved, she
// would never finish it and stand there for good.
const uint32_t kCrawls = 3;
const float kWaitsNow = 1.0f;  // and for the friend's one, who is not as far yet
struct Waits { float own; uint64_t at; bool holds; };
std::map<uint32_t, Waits> g_waits;            // sisters who walk on for the friend, and the distance the game set

float* WaitsAt(uint32_t sister)
{
    uint32_t mind[64] = {};
    if (!g_vent[vWaitsAt].at || g_call[kSisterMind] <= 0 || !ScriptCall(sister, g_call[kSisterMind], Code(), mind)) return nullptr;
    if (!mind[0] || !IsKind(mind[0], "GathererCommanderAction")) return nullptr;
    return reinterpret_cast<float*>(static_cast<uintptr_t>(mind[0] + g_vent[vWaitsAt].at));
}
// She waits for her own player again: when the friend is gone, and in every save.
void WaitAgain()
{
    for (const auto& w : g_waits) {
        if (!w.second.own || Deleted(w.first) || !IsKind(w.first, "PlayerEscortedGatherer")) continue;
        float* at = WaitsAt(w.first);
        if (at && (*at == kNeverWaits || *at == kWaitsNow)) *at = w.second.own;
    }
    g_waits.clear();
}
void WaitForEither(uint32_t sister, uint64_t now)
{
    Waits& w = g_waits[sister];
    const bool crawls = (Get(sister + g_f[kPhysicsAt].at) & 255) == kCrawls;
    if (now - w.at < (crawls ? 50u : 300u)) return;
    w.at = now;
    // The game lets whoever is far from its own player sleep. With the friend she goes on,
    // and has to here too, or this game's script is behind when this player gets there.
    // Told in seconds, so that it ends by itself.
    if (g_call[kAwake] > 0) ScriptCall(sister, g_call[kAwake], Code().Float(5.0f));
    float* at = WaitsAt(sister);
    if (!at) return;
    float x[3] = {}, far2 = 0;
    if (*at != kNeverWaits && *at != kWaitsNow) w.own = *at;      // also when the level has changed it
    if (!(w.own > 0) || !Peek(x, sister + g_f[kLocationAt].at, sizeof x)) return;
    for (int i = 0; i < 3; ++i) far2 += (x[i] - g_kin[i]) * (x[i] - g_kin[i]);
    const float most = w.own * (*at == kNeverWaits ? 1.0f : 0.8f);
    const float to = crawls ? kNeverWaits : w.holds ? kWaitsNow : far2 < most * most ? kNeverWaits : w.own;
    if (*at == to) return;
    *at = to;
    Log("sister: %s", crawls ? "crawls, nobody makes her wait" : to == kWaitsNow ? "waits, your friend's is not as far yet" : to == kNeverWaits ? "walks on, your friend is with her" : "waits for you, your friend is not near her");
}
// The friend is gone: nobody is walked along any more.
void StopWalks()
{
    for (auto& s : g_strides)
        if (!Deleted(s.first) && NameNumber(ClassOf(s.first)) == s.second.kind && NameNumber(s.first) == s.second.own && NameSuffix(s.first) == s.second.suffix &&
            (AskInt(s.first, kAnimRuns, Code().Int(s.second.handle)) & 1)) AskInt(s.first, kAnimEase, Code().Int(s.second.handle).Float(0.25f));
    g_strides.clear();
}
bool Lives(uint32_t pawn) { return pawn && ClassOf(pawn) && !Deleted(pawn) && IsKind(pawn, "Pawn") && GetF(pawn + g_f[kHealthAt].at) > 0; }
// Which vents may be called from is settled by each game's own story, and one can be
// behind: then there was a way on for one player only. While nobody is walked along, a
// vent that is open in one game is open in the other as well.
std::string VentName(uint32_t vent)
{
    char path[128] = "", kind[96] = "";
    PathText(vent, path, sizeof path), NameText(NameNumber(ClassOf(vent)), kind, sizeof kind);
    return std::string(kind) + " " + std::to_string(NameSuffix(vent)) + " " + path;
}
void Light(uint32_t vent, bool on)
{
    static const char* const kLight[] = {"QuestLightOn"};
    int light[1] = {};
    FindNameNumbers(kLight, 1, light);
    const int call = g_call[on ? kEffect : kEffectOff];
    if (light[0] > 0 && call > 0) ScriptCall(vent, call, Code().Name(light[0]));
}
void OpenVents(uint32_t player, bool walks, uint64_t now)
{
    struct Seen { int name, suffix; uint64_t openAt, toldAt; };
    static std::map<uint32_t, Seen> vents;
    static uint32_t foundFor = 0;
    static uint64_t next = 0;
    if (!g_vent[vMay].at || !g_mayCall) return;
    if (foundFor != player) {
        foundFor = player, next = now + 1000;
        vents.clear();
        const uint32_t level = Get(player + g_f[kLevel].at);
        for (uint32_t i = 0; i < 400000; ++i) {
            const uint32_t o = ObjectAt(i);
            if (o && ClassOf(o) && IsKind(o, "GathererVent") && Get(o + g_f[kLevel].at) == level) vents[o] = {NameNumber(o), NameSuffix(o), 0, 0};
        }
    }
    if (now < next) return;
    next = now + 500;
    for (auto& v : vents) {
        Seen& s = v.second;
        const bool there = !Deleted(v.first) && NameNumber(v.first) == s.name && NameSuffix(v.first) == s.suffix &&
                           (Get(v.first + g_vent[vMay].at) & g_mayCall);
        if (there && walks) {
            // One is out already, here or there: nobody calls another.
            if (!s.openAt) s.openAt = now;
            if (now - s.openAt < 4000) continue;
            s.openAt = 0;
            *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(v.first + g_vent[vMay].at)) &= ~g_mayCall;
            Light(v.first, false);
            Log("sister: vent number %d is shut, one is out already", s.suffix);
            continue;
        }
        const bool open = there && !walks;
        if (!open) { s.openAt = 0; continue; }
        if (!s.openAt) s.openAt = now, s.toldAt = 0;
        if (now - s.openAt < 4000 || (s.toldAt && now - s.toldAt < 10000) || g_ventTell.size() > 20) continue;
        s.toldAt = now;
        g_ventTell.push_back("+" + VentName(v.first));  // an older version does not know the vent "+..." and leaves it
    }
}
void OpenVent(const std::string& what)
{
    const size_t a = what.find(' '), b = a == std::string::npos ? a : what.find(' ', a + 1);
    const uint32_t vent = b == std::string::npos ? 0 : FindNumbered(what.substr(1, a - 1).c_str(), what.substr(b + 1).c_str(), atoi(what.c_str() + a + 1));
    if (!vent || !IsKind(vent, "GathererVent") || !g_vent[vMay].at || !g_mayCall) return;
    uint32_t& bits = *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(vent + g_vent[vMay].at));
    if (bits & g_mayCall) return;
    bits |= g_mayCall;
    Light(vent, true);
    Log("sister: vent number %d can be called from, as in your friend's game", NameSuffix(vent));
}
void Vents(uint32_t player, const std::vector<uint32_t>& pawns)
{
    for (uint32_t v : g_ventNow) {
        g_ventTell.push_back(g_ventLast = VentName(v));
        Log("sister: called from a vent by you");
    }
    g_ventNow.clear();
    const uint64_t now = GetTickCount64();
    std::vector<uint32_t> all;
    for (uint32_t p : pawns) if (p && IsKind(p, "PlayerEscortedGatherer") && Lives(p)) {
        char label[96] = "";  // the one who brings presents is of the same kind
        if (!NameText(static_cast<int>(Get(p + g_f[kLabelAt].at)), label, sizeof label) || _stricmp(label, "PlayerEscortedGatherer")) continue;
        all.push_back(p);
        WaitForEither(p, now);
    }
    // Never two: one more than the host has does not stay.
    for (size_t i = 0; !g_host && all.size() > 1 && i < all.size(); ++i) {
        const uint32_t p = all[i];
        const uint64_t id = Look(p).id;
        const auto f = std::find_if(g_foes.begin(), g_foes.end(), [&](const Foe& x) { return x.id == id; });
        if (f == g_foes.end() || !g_book->OnlyHere(*f, now, 4000)) continue;
        all.erase(all.begin() + i);
        uint32_t& mine = *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(player + g_vent[vEscorted].at));
        if (g_vent[vEscorted].at && mine == p) mine = all[0];
        g_waits.erase(p);
        Log("sister: number %d is not in the host's game, taken away", NameSuffix(p));
        ScriptCall(p, g_call[kDestroy], Code());
        break;
    }
    uint32_t hers = all.empty() ? 0 : all[0];
    std::vector<std::pair<std::string, uint64_t>> later;
    for (const auto& call : g_ventDo) {
        const std::string& what = call.first;
        if (what[0] == '+') {
            if (!hers && !Lives(Get(player + g_vent[vEscorted].at))) OpenVent(what);
            continue;
        }
        const size_t a = what.find(' '), b = a == std::string::npos ? a : what.find(' ', a + 1);
        const uint32_t vent = b == std::string::npos ? 0 : FindNumbered(what.substr(0, a).c_str(), what.substr(b + 1).c_str(), atoi(what.c_str() + a + 1));
        if (!vent || !IsKind(vent, "GathererVent") || !g_vent[vInside].at || !g_vent[vEscorted].at || g_call[kFromVent] <= 0) { Log("sister: the vent your friend called one from is not here"); continue; }
        g_ventLast = what;
        if (hers || Lives(Get(player + g_vent[vEscorted].at)) || Lives(Get(vent + g_vent[vInside].at))) {
            // The one before her may only just be dying here.
            if (now - call.second < 4000) later.push_back(call);
            else Log("sister: one is out here already");
            continue;
        }
        uint32_t made[64] = {};
        {
            Meanwhile<bool> ours(g_ventOurs, true);
            ScriptCall(vent, g_call[kFromVent], Code().Object(player), made);
        }
        if (made[0]) *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(player + g_vent[vEscorted].at)) = made[0];
        if (made[0] && g_vent[vMay].at && g_mayCall) *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(vent + g_vent[vMay].at)) &= ~g_mayCall;
        Log("sister: called from a vent by your friend, %s", made[0] ? "here too" : "but she did not come here");
        hers = made[0];
    }
    g_ventDo.swap(later);
    // One is walked along in the friend's game for a while, and none is here: she comes
    // out here too, where she did there, so that this game's story goes on with her.
    const bool here = hers || Lives(Get(player + g_vent[vEscorted].at));
    static const uint64_t kKind = Hash(Hash(14695981039346656037ull, "SpawnedPlayerEscortedGatherer"), "PlayerEscortedGatherer");
    static uint64_t since = 0, asked = 0;
    bool there = false;
    for (const FoeReport& m : g_book->Missing(now, 1000)) there |= SameKindOfFoe(m.id, kKind);
    if (here || !there) since = 0;
    else if (!since) since = now;
    else if (now - since > 5000 && now - asked > 15000 && !g_ventLast.empty() && g_ventDo.empty()) {
        asked = now;
        Log("sister: one is out in your friend's game and none here");
        g_ventDo.push_back({g_ventLast, now});
    }
    OpenVents(player, here || there || !g_ventDo.empty(), now);
}

// Called from the game thread, including inside ScriptCall with g_lock held.
// Consult the last frame's decision without taking that lock a second time.
bool FoeFollows(uint32_t source)
{
    const uint32_t player = g_combatPlayer.load();
    if (!source || !player || player != PlayerObject() || source == player) return false;
    const auto it = g_who.find(source);
    if (it == g_who.end()) return false;
    const Who& w = it->second;
    return w.followsUntil > GetTickCount64() && w.name == static_cast<uint32_t>(NameNumber(source)) &&
           w.suffix == NameSuffix(source) && Get(source + g_f[kLevel].at) == Get(player + g_f[kLevel].at);
}

// UAnimNotify_InitiateDamage's native virtual method. The first word of
// its context is the actor, as read by the original method before it
// resolves the damage initiator. Leave non-gun notifications alone.
static void __fastcall OnDamageNotify(void* self, void*, const uint32_t* context)
{
    uint32_t actor = 0;
    if (context) Peek(&actor, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(context)), 4);
    uint32_t pawn = actor;
    // Some damage initiators are the weapon itself. Resolve it only through
    // a current follower's equipped weapon reference.
    if (actor && IsKind(actor, "Weapon") && MirroredGun(actor)) {
        pawn = 0;
        for (const auto& entry : g_who) {
            if (FoeFollows(entry.first) && EnemyGun(entry.first) == actor) {
                pawn = entry.first;
                break;
            }
        }
    }
    if (FoeFollows(pawn) && MirroredGun(EnemyGun(pawn))) {
#ifdef BSCOOP_VIEWTEST
        Log("foeguard: stopped follower shot notify %016llX", static_cast<unsigned long long>(g_who.at(pawn).id));
#endif
        return;
    }
    g_nativeDamageNotify(self, context);
}

// A follower's gun is not to start by itself: its shot has a sound, a flash and a
// move of its own, and cutting only the move short makes the gun fire its next shot at once.
bool FoesSkip(uint32_t function, uint32_t self)
{
    if (!function || function != g_gunBegins || !MirroredGun(self)) return false;
    for (const auto& entry : g_who) {
        if (!FoeFollows(entry.first) || EnemyGun(entry.first) != self) continue;
#ifdef BSCOOP_VIEWTEST
        Log("foeguard: gun of a follower not started %016llX", static_cast<unsigned long long>(entry.second.id));
#endif
        return true;
    }
    return false;
}

void FoesBegins(uint32_t function, uint32_t self, uint32_t locals)
{
    PropsBegins(function, self);
    if (function && (function == g_ventWatch[vUsed] || function == g_ventWatch[vHit])) { g_ventBy = self, g_ventAt = GetTickCount64(); return; }
    if (function && function == g_ventWatch[vSpawn]) {
        if (!g_ventOurs && self == g_ventBy && GetTickCount64() - g_ventAt < 100 && Get(locals) == PlayerObject() && g_ventNow.size() < 4) g_ventNow.push_back(self);
        return;
    }
    if (function && function == g_choiceBegins && g_choiceMine && self == PlayerObject()) {
        const uint32_t sister = Get(locals);
        if (sister && g_choseNow.size() < 4) g_choseNow.push_back({sister, (Get(locals + 4) & 1) != 0});
        return;
    }
    if (function && function == g_damaged) {
        const uint32_t by = Get(locals + 8);
        float total = GetF(locals + 4);
        const auto w = by && by != self ? g_who.find(by) : g_who.end();
        if (w == g_who.end() || !(w->second.ai || w->second.sister) || !(total > 0) || g_byOthers.size() > 500) return;
        // A hacked machine whose shots do harm here does it for this player.
        if ((w->second.machine == 1 || w->second.machine == 3) && Hacked(by, w->second.machine)) return;
        g_byOthers[self] += total;
        return;
    }
    if (!function || function != g_bombBegins) return;
    FlightBegins(self);
    if (g_bombs.size() >= 40) return;
    g_bombs.push_back({self, ClassOf(self), NameNumber(self), NameSuffix(self), 0, GetTickCount64(), false, {}, {}});
}

std::atomic<bool> g_kinDown{false};

void FoesPrepare(bool together, bool host, const float kin[3], bool friendDown)
{
    g_kinDown = friendDown;
    uint32_t player = PlayerObject();
    if (player && !g_deletedBit) {
        FindFields(&g_deletedAt, 1);
        const uint32_t flag = FindObject("BoolProperty", "Engine.Actor.bDeleteMe");
        if (!g_deletedAt.at || !flag || !Peek(&g_deletedBit, flag + 0x9C, 4)) g_deletedBit = 0;
    }
    if (player && !g_f[kStateAt].at) {
        FindFields(g_f, kFieldCount);
        FindFields(g_a, kAlarmFields);
        FindFields(g_b, kBombFields);
        if (g_b[kDamager].at) g_bombBegins = FindObject("Function", "ShockGame.ShockProjectile.PostBeginPlay");
        FindFields(g_c, kChoiceFields);
        FindFields(&g_speedAt, 1);
        FindFields(g_gunFields, 2);
        const uint32_t settled = FindObject("BoolProperty", "ShockAI.Gatherer.HasBeenSavedOrPacified");
        if (g_c[kTarget].at && g_c[kSettledAt].at && settled && Peek(&g_settled, settled + 0x9C, 4) && g_settled)
            g_choiceBegins = FindObject("Function", "ShockGame.ShockPlayer.BeginExorcisingGatherer");
        if (!g_choiceBegins) Log("sister: not where expected, each player chooses for their own");
        if (!g_bombBegins) Log("foes: bombs not found, each game throws its own");
        g_damaged = FindObject("Function", "ShockGame.ShockPawn.OnDamaged");
        FindFields(g_burstLeft, 1);
        g_gunBegins = g_burstLeft[0].at ? FindObject("Function", "ShockGame.Weapon.BeginFiring") : 0;
        Log("foeguard: gun start watched=%d", g_gunBegins != 0);
        static const char* const kBits[] = {"ShockAI.Turret.bIsHacked", "ShockAI.SecurityCamera.bIsHacked", "ShockAI.Protector.bProtectingPlayer"};
        for (int i = 0; i < 3; ++i) {
            uint32_t flag = FindObject("BoolProperty", kBits[i]);
            if (!flag || !Peek(&g_hackBit[i], flag + 0x9C, 4)) g_hackBit[i] = 0;
        }
    }
    static uint32_t named = 0;
    if (player && named != player) {
        named = player, FindNameNumbers(kCallNames, kCalls, g_call);
        FindNameNumbers(kSoundNames, sCount, g_soundNames);
        FindFields(g_vent, vFields);
        for (int i = 0; i < vWatched; ++i) g_ventWatch[i] = FindObject("Function", kVentWatch[i]);
        for (auto& bit : {std::make_pair("ShockAI.GathererVent.bPlayerCanSpawn", &g_mayCall)}) {
            const uint32_t flag = FindObject("BoolProperty", bit.first);
            if (!flag || !Peek(bit.second, flag + 0x9C, 4)) *bit.second = 0;
        }
    }
    std::lock_guard<std::mutex> hold(g_lock);
    g_ready = player && g_f[kStateAt].at && g_f[kPawnList].at && g_call[kTakeSimpleDamage] > 0;
    if (!together || player != g_forPlayer || !g_book || g_host != host) {
        g_combatPlayer = 0;
        g_endAudio = true;
        if (together || g_book) g_book.reset(together ? new FoeBook(host) : nullptr);
        g_lookAgain = true, g_visitThere = 0, g_visitHeard = false;
        static uint32_t visits = 0;
        if (g_book) {
            g_visit = (GetTickCount() << 4 | (++visits & 15)) | 0x80000000u;
            if (!host) g_book->visit = g_visit;
            Log("foes: a new count of hits, %08X", g_visit);
        }
        g_foes.clear();
        g_upperPlays.clear();
        g_plays.clear();
        g_alarm.Forget();
        g_sisters = SisterBook();
        g_chose.clear();
        g_ventTell.clear(), g_ventDo.clear();
        if (player != g_forPlayer) g_ventLast.clear();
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
    static bool triedNotify = false;
    if (!triedNotify) {
        triedNotify = true;
        auto base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
        // Verified from the class RTTI vtable (slot 0xe8) and disassembly.
        // Complete instructions, no relative operands in the trampoline.
        static const uint8_t entry[] = {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x8b, 0x45, 0x08, 0x83, 0xec, 0x0c};
        uint32_t slot = 0;
        if (Peek(&slot, reinterpret_cast<uint32_t>(base + 0x1106614), 4) &&
            slot == reinterpret_cast<uint32_t>(base + 0x22d2c0))
            g_nativeDamageNotify = reinterpret_cast<DamageNotify>(Detour(base + 0x22d2c0, entry, sizeof entry, reinterpret_cast<void*>(&OnDamageNotify)));
        Log("foeguard: native gun notify=%d", g_nativeDamageNotify != nullptr);
    }
    std::lock_guard<std::mutex> hold(g_lock);
    uint32_t player = PlayerObject();
    uint64_t now = GetTickCount64();
    if (g_endAudio) {
        ExpireAudio(player, now, true);
        g_endAudio = false;
    }
    if (!g_ready || !g_together || !g_book || player != g_forPlayer || now - g_togetherAt > 2000) {
        g_combatPlayer = 0;
        ExpireAudio(player == g_forPlayer ? player : 0, now, true);
        if (player != g_forPlayer) g_quiet.clear(), g_bombs.clear();  // another level: they are gone
        ShotsBack();
        if (player && player == g_forPlayer) BotRoom(player, 0);
        g_byOthers.clear();
        BombsGo();
        g_choseNow.clear(), g_ventNow.clear();
        if (player && player == g_forPlayer && g_ready) WaitAgain(), StopWalks(), AllWalk();
        g_waits.clear(), g_strides.clear();
        return;
    }
    PlayerState me = {};
    ExpireAudio(player, now, false);
    if (!PlayerNow(me)) return;
    uint32_t level = Get(player + g_f[kLevel].at), list[2] = {};
    if (!level || !Peek(list, level + g_f[kPawnList].at, sizeof list) || list[1] > 2000) return;
    if (g_book) g_book->Down(DownedLife() && DownedLife() != kLifeHelping, g_kinDown);
    Alarm(player, level);
    std::vector<uint32_t> pawns(list[1]);
    if (pawns.empty() || !Peek(pawns.data(), list[0], list[1] * 4)) return;
    if (g_who.size() > 3000 || g_lookAgain) g_who.clear(), g_lookAgain = false;
    g_combatPlayer = player;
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
        // Bodies longer, until they have come to rest.
        const bool body = w != g_who.end() && !w->second.machine;
        if (now - it->second > (body ? FoeBook::kBodyFalls + 1000 : 2000)) it = listed.erase(it);
        else ++it;
    }
    // One that goes without dying: worth knowing where it was last.
    struct Last { float at[3], health; uint64_t movedAt; uint32_t physics; char name[96]; uint64_t id; bool fixed, machine; };
    static std::map<uint32_t, Last> last;
    if (lastFor != player) last.clear(), lastFor = player;
    int going = 0;  // many at once: the level is being taken down
    for (const auto& l : last) {
        auto seen = listed.find(l.first);
        going += l.second.health > 0 && (seen == listed.end() || seen->second != now);
    }
    for (auto it = last.begin(); it != last.end();) {
        auto seen = listed.find(it->first);
        if (seen != listed.end() && seen->second == now) { ++it; continue; }
        const Last& l = it->second;
        if (l.health > 0) {
            const bool dead = going <= 3 && (l.fixed || l.machine) && g_book->Vanished(l.id, l.fixed, now);
            Log("foes: %s is gone, last at %.0f %.0f %.0f, physics %u, moved from here %lld ms ago%s", l.name, l.at[0], l.at[1], l.at[2], l.physics,
                l.movedAt ? static_cast<long long>(now - l.movedAt) : -1LL, dead ? ", so for your friend as well" : "");
        }
        it = last.erase(it);
    }
    FindWalks(player);
    g_foes.clear();
    int friends = 0;
    float time = GetF(level + g_f[kTime].at);
    for (uint32_t p : pawns) {
        if (!p || p == player) continue;
        Who& w = Look(p);
        if (!w.ai && !w.sister) continue;
        const bool gone = Deleted(p);  // for the book only; nothing may be done to it
        Foe f;
        f.sister = w.sister;
        f.id = w.id;
        f.fixed = w.fixed;
        const uint32_t physics = Get(p + g_f[kPhysicsAt].at) & 255;
        f.throws = w.throws;
        if (w.climbs) {  // 4 falling, 12 on a wall; an attack up there has other physics, but it is still tilted
            int turn[3] = {};
            Peek(turn, p + g_f[kRotationAt].at, sizeof turn);
            const bool tilted = std::abs(static_cast<int16_t>(turn[0])) > 4000 || std::abs(static_cast<int16_t>(turn[2])) > 4000;
            f.stance = physics == 4 ? 2 : physics == 12 || tilted ? 1 : 0;
        }
        f.hacked = Hacked(p, w.machine);
        f.isBot = w.machine == 3;
        if (f.isBot && !gone) {
            uint32_t off[64] = {};
            f.off = ScriptCall(p, g_call[kIsDormant], Code(), off) && off[0];
        }
        if (!Peek(f.at, p + g_f[kLocationAt].at, sizeof f.at)) continue;
        f.yaw = static_cast<int16_t>(Get(p + g_f[kRotationAt].at + 4));
        f.health = GetF(p + g_f[kHealthAt].at);
        f.angry = (Get(p + g_f[kStateAt].at) & 255) == 2;
        for (int i = 0; i < 4; ++i)
            if (g_f[kBurning + i].at && GetF(p + g_f[kBurning + i].at) > time) f.states |= 1 << i, f.left[i] = GetF(p + g_f[kBurning + i].at) - time;
        // 0: a script has taken its legs away. Turrets, cameras and flying bots have none,
        // and one that is frozen or shocked cannot use them.
        f.acting = !w.fixed && (w.scripted || (physics == 0 && w.machine != 3 && !(f.states & 10)));
        if (g_f[kMarked].at) f.marked = GetF(p + g_f[kMarked].at) - time;
        if (w.sister) {
            // On his back, in a vent or in somebody's arms she is not to be moved.
            const bool open = f.health > 0 && !(Get(p + g_c[kSettledAt].at) & g_settled);
            f.health = open ? 1.0f : 0.0f, f.angry = false, f.states = 0;
            f.ready = open && !gone && (AskInt(p, kMayChoose, Code()) & 1);
            f.stance = physics == 3 || !open || Get(player + g_c[kTarget].at) == p ? 2 : 0;
        }
        f.route = w.route;
        if (f.route && f.health > 0 && physics == kCrawls) f.stance = 2;
        f.cowers = f.route && g_c[kScaredBy].at && Get(p + g_c[kScaredBy].at);
        f.own = BossOwn(p), f.boss = BossIs(p);
        f.copies = w.copies, f.big = w.big;
        f.bouncer = IsKind(p, "Bouncer");
        f.daddy = w.machine == 4;
        if (f.daddy && f.angry && f.health > 0) {
            const uint32_t after = static_cast<uint32_t>(AskInt(p, kAfterWhom, Code()));
            f.afterAny = after != 0, f.afterMe = after == player;
        }
        f.attackIntent = w.attackUntil > now;
        if ((f.copies || f.cowers) && f.angry && f.health > 0) ReadAct(p, f);
        if (f.copies && f.angry && !f.acting && f.health > 0 && !gone) ReadAct(p, f, 2);
        const auto by = g_byOthers.find(p);
        if (by != g_byOthers.end()) f.byOthers = by->second, g_byOthers.erase(by);
        if (!gone && !w.sister && g_book->SomebodyNew(f, now)) {
            // Another number, far from those the game gives. The other game may come to
            // another one; Match brings the two together.
            uint64_t id = f.id;
            for (int i = 0; i < 50 && g_book->Knows(id); ++i) id += 1000 * kFoeStep;
            f.id = g_who[p].id = id;
            Log("foes: number %d is somebody new with the name of a dead one", w.suffix);
        }
        FoeOrder o = g_book->Step(f, me.location, g_kin, now, seconds);
        if (w.route) g_waits[p].holds = o.waits;
        if (o.idleHandover) Log("foeguard: idle leader handover %016llX to %s", static_cast<unsigned long long>(f.id), o.followsUntil ? "guest" : "host");
        w.followsUntil = gone ? 0 : o.followsUntil;
        // What is left of a burst it had begun while it still led.
        if (w.followsUntil > now && g_gunBegins && f.health > 0) {
            const uint32_t gun = EnemyGun(p);
            if (gun && MirroredGun(gun) && !Deleted(gun)) {
                int* left = reinterpret_cast<int*>(static_cast<uintptr_t>(gun + g_burstLeft[0].at));
                if (*left > 0) *left = 0;
            }
        }
        if (!o.acts || o.act == f.act || !f.act) w.stoppedBody = 0;
        if (!o.mirrorUpper || o.upper == f.upper || !f.upper) w.stoppedUpper = 0;
        if (gone) { g_foes.push_back(f); continue; }
#ifdef BSCOOP_VIEWTEST
        // Sample before applying the order so a clip immediately overridden by
        // the engine doesn't count as a match. One row per enemy per 40 ms.
        if (f.copies && f.angry && f.health > 0) {
            static std::map<uint64_t, uint64_t> sampled;
            uint64_t& lastSample = sampled[f.id];
            if (now - lastSample >= 40) {
                lastSample = now;
                Log("anim: %016llX %s body=%08X/%.3f want=%08X/%.3f upper=%08X/%.3f want=%08X/%.3f fresh=%d",
                    static_cast<unsigned long long>(f.id), o.acts ? "follows" : "local",
                    f.act, f.actAt, o.act, o.actAt, f.upper, f.upperAt, o.upper, o.upperAt, o.mirrorUpper ? 1 : 0);
            }
        }
#endif
        if (w.sister) {
            o.kill = o.anger = o.push = o.hack = o.turn = false, o.health = -1, o.states = 0;
            if (g_book->ReadyThere(f, now)) {
                ScriptCall(p, g_call[kStun], Code());
                Log("sister: number %d waits to be chosen for, as in your friend's game", w.suffix);
            }
        }
        // A friend's bot does not take the place of one this player could have. The
        // room for it has to be there before it is hacked.
        if (w.machine == 3 && g_f[kBotsMost].at) friends += g_book->FriendsBot(f) || (o.hack && !f.hacked) || (o.turn && f.off);
        if ((o.hack || o.turn) && w.machine == 3) BotRoom(player, friends);
        Order(p, f, o);
        const bool bodyPlaying = (f.copies || f.route) && Act(p, f, o);
        if (f.copies || f.route) Stay(p, o.stay && !o.kill && f.health > 0);
        if (bodyPlaying) g_strides.erase(p); // channel 0 was taken over by the action
        else if (!w.machine || w.machine == 4) Legs(p, f, o.kill ? 0 : o.walk, o.side);
        if (f.copies) {
            GunSound(p, f, o, now);
            UpperAction(p, f, o, now);
        }
#ifdef BSCOOP_VIEWTEST
        {   // where everybody is, for the two logs to be held against each other
            static uint64_t next = 0, beat = 0;
            if (now >= next && beat != now) next = now + 250, beat = now;
            if (beat == now) {
                char kind[64] = "";
                NameText(NameNumber(ClassOf(p)), kind, sizeof kind);
                char does[64] = "";
                for (int ch = 0; ch < 7; ++ch) {  // 7 is the lips
                    const int h = AskInt(p, kAnimOn, Code().Int(ch));
                    if (h && (AskInt(p, kAnimRuns, Code().Int(h)) & 1) && NameText(AskInt(p, kAnimName, Code().Int(h)), does, sizeof does) && ch == 2) break;
                }
                Log("pos: %016llX %s_%d %.0f %.0f %.0f yaw %d hp %.0f %s%s%s %s", static_cast<unsigned long long>(f.id), kind, w.suffix, f.at[0], f.at[1], f.at[2], f.yaw, f.health,
                    o.stay ? "follows" : "leads", f.angry ? " angry" : " calm", f.acting ? " scene" : "", does);
            }
        }
        if (f.copies && f.health > 0) {  // is it going the way it looks?
            struct Seen { float at[2]; uint64_t when; uint64_t id; unsigned stalled; };
            static std::map<uint32_t, Seen> seen;
            Seen& s = seen[p];
            if (s.id != f.id) s = {};
            if (now - s.when >= 100) {
                const float dx = f.at[0] - s.at[0], dy = f.at[1] - s.at[1], pace = std::hypot(dx, dy) / ((now - s.when) * 0.001f);
                const int off = static_cast<int16_t>(static_cast<int>(std::atan2(dy, dx) * 10430.378f) - f.yaw) / 182;
                char text[96] = "walks";
                const int on = AskInt(p, kAnimOn, Code().Int(0));
                if (s.when && o.stay && o.move && !o.kill && pace > 40 && (!on || !(AskInt(p, kAnimRuns, Code().Int(on)) & 1)))
                    Log("glide: %d follows, speed %.0f walk %.0f side %d want %08X, no active body clip", w.suffix, pace, o.walk, static_cast<int>(o.side), o.act);
                if (on) NameText(AskInt(p, kAnimName, Code().Int(on)), text, sizeof text);
                for (int ch = 1; !on && ch < 12; ++ch) {
                    const int h = AskInt(p, kAnimOn, Code().Int(ch));
                    if (!h || !(AskInt(p, kAnimRuns, Code().Int(h)) & 1)) continue;
                    char one[64] = "";
                    NameText(AskInt(p, kAnimName, Code().Int(h)), one, sizeof one);
                    snprintf(text + strlen(text), sizeof text - strlen(text), "|%d:%s", ch, one);
                }
                if (s.when && pace > (f.angry ? 150 : 40)) Log("way: %d %s, %.0f a second, %d degrees off, %s %.1f, want %08X walk %.0f own %.0f", w.suffix, f.angry ? o.acts ? "follows" : "leads" : o.stay ? "calm-follows" : "calm-leads", pace, off, text, f.actAt, o.act, o.walk, GetF(p + g_speedAt.at));
                const auto stride = g_strides.find(p);
                const bool stepping = s.when && now - s.when < 250 && o.stay && pace > 40 &&
                    on && stride != g_strides.end() && stride->second.handle == on;
                const unsigned stalled = stepping && AskFloat(p, kAnimTime, Code().Int(on)) < 0.04f ? s.stalled + 1 : 0;
                if (stalled == 3) Log("glide: %d follows, speed %.0f, stride repeatedly near frame zero (%s)", w.suffix, pace, text);
                s = {{f.at[0], f.at[1]}, now, f.id, stalled};
            }
        }
#endif
        if (f.isBot) Engine(p, f, now);
        float apart = 0;
        if (const char* drift = g_book->Drift(f, now, apart)) {
            char kind[96] = "";
            NameText(NameNumber(p), kind, sizeof kind);
            Log("drift: %s_%d %s; health %.0f, %.0f apart%s%s", kind, NameSuffix(p), drift, f.health, apart, f.angry ? ", fighting" : "", f.acting ? ", in a scene" : "");
        }
        Last& l = last[p];
        if (!l.name[0]) {
            char path[80];
            PathText(p, path, sizeof path);
            snprintf(l.name, sizeof l.name, "%s_%d", path, NameSuffix(p));
        }
        memcpy(l.at, f.at, sizeof l.at);
        l.id = f.id, l.fixed = f.fixed, l.machine = w.machine != 0 && w.machine != 4;
        l.health = f.health, l.physics = Get(p + g_f[kPhysicsAt].at) & 255;
        if (o.move) l.movedAt = now;
        if (w.machine == 4 && g_book->StillTheirs(f, now)) KeepFollowing(p);
        if (f.hacked) Shots(p, w.machine, g_book->ShotsCount(f, me.location, g_kin));
        f.attackIntent = w.attackUntil > now;
        g_foes.push_back(f);
    }
    BotRoom(player, friends);
    Bombs(now);
    if (g_choiceBegins) Sisters(player, me, pawns, now);
    Vents(player, pawns);
    if (const int again = g_book->Again(now)) Log("drift: %d dead here but not for your friend, told again", again);
    if (g_host) Answer(pawns);
    else Match(player, level, now);
}

void FoesBeforeSave()
{
    std::unique_lock<std::mutex> hold(g_lock, std::try_to_lock);
    if (hold.owns_lock() && PlayerObject() == g_forPlayer) ShotsBack(), BotRoom(g_forPlayer, 0), WaitAgain(), AllWalk();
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
    while (!g_ventTell.empty()) {
        std::vector<uint8_t> m(1, 'E');
        m.insert(m.end(), g_ventTell.front().begin(), g_ventTell.front().end());
        if (!send(m, true)) break;
        g_ventTell.erase(g_ventTell.begin());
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
    static uint64_t nextUpper = 0;
    static uint32_t upperSequence = 0;
    if (now >= nextUpper) {
        nextUpper = now + 40;
        ++upperSequence;
        std::vector<uint8_t> packet(1, 'j');
        for (const Foe& f : g_foes) {
            UpperReport r;
            if (!g_book->UpperFor(f, upperSequence, r)) continue;
            if (packet.size() + sizeof r > 1024) {
                send(packet, false);
                packet.resize(1);
            }
            const auto bytes = reinterpret_cast<const uint8_t*>(&r);
            packet.insert(packet.end(), bytes, bytes + sizeof r);
        }
        if (packet.size() > 1) send(packet, false);
    }
    if (now >= nextReport) {
        nextReport = now + 100;
        std::vector<FoeReport> all = g_book->Reports(g_foes);
        constexpr size_t kEach = 26;
        for (size_t i = 0; i < all.size(); i += kEach) {
            std::vector<uint8_t> m(1, 'F');
            size_t n = all.size() - i < kEach ? all.size() - i : kEach;
            m.insert(m.end(), reinterpret_cast<uint8_t*>(&all[i]), reinterpret_cast<uint8_t*>(&all[i] + n));
            send(m, false);
        }
        if (g_host) {
            uint32_t taken = g_book->HurtsTaken();
            std::vector<uint8_t> m(1, 'A');
            const uint32_t words[3] = {g_book->visit, taken, g_visit};
            m.insert(m.end(), reinterpret_cast<const uint8_t*>(words), reinterpret_cast<const uint8_t*>(words + 3));
            send(m, false);
        }
    }
    if (!g_host && now >= nextHurt) {
        nextHurt = now + 50;
        std::vector<FoeHurt> hurts = g_book->Hurts();
        if (hurts.size() > 40) hurts.resize(40);
        if (!hurts.empty() || !g_visitHeard) {  // at once, so that both name everybody at the same time
            std::vector<uint8_t> m(1, 'H');
            const uint32_t words[2] = {g_visit, g_book->First()};
            m.insert(m.end(), reinterpret_cast<const uint8_t*>(words), reinterpret_cast<const uint8_t*>(words + 2));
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
    if (note.size() > 3 && note.size() < 300 && note[0] == 'E') {
        std::lock_guard<std::mutex> hold(g_lock);
        if (g_together && g_ventDo.size() < 24) g_ventDo.push_back({std::string(note.begin() + 1, note.end()), GetTickCount64()});
        return true;
    }
    if (note.size() == 1 + sizeof(SisterChoice) && note[0] == 'C') {
        std::lock_guard<std::mutex> hold(g_lock);
        SisterChoice c;
        memcpy(&c, &note[1], sizeof c);
        if (g_together && g_book && g_choiceBegins && !g_sisters.Heard(c, now)) Log("sister: your friend's choice came after one here");
        else Log("sister: your friend chose to %s, just now", c.harvest ? "harvest" : "rescue");
        return true;
    }
    if (!note.empty() && note[0] == 'j') {
        std::lock_guard<std::mutex> hold(g_lock);
        if (!g_together || !g_book || note.size() > 1024 || (note.size() - 1) % sizeof(UpperReport)) return true;
        for (size_t i = 1; i < note.size(); i += sizeof(UpperReport)) {
            UpperReport r;
            memcpy(&r, &note[i], sizeof r);
            g_book->TakeUpper(r, now);
        }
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
    else if (note[0] == 'H' && size >= 8) {
        uint32_t visit, first;
        memcpy(&visit, at, 4), memcpy(&first, at + 4, 4);
        if (g_book->Visit(visit, first)) Log("foes: your friend's hits are counted from number %u on", first), g_lookAgain = true;
        at += 8, size -= 8;
        for (; size >= sizeof(FoeHurt); at += sizeof(FoeHurt), size -= sizeof(FoeHurt)) {
            FoeHurt h;
            memcpy(&h, at, sizeof h);
            g_book->TakeHurt(h);
        }
    } else if (note[0] == 'A' && !g_host && size == 12) {
        uint32_t words[3];
        memcpy(words, at, 12);
        if (words[0] == g_book->visit) g_visitHeard = true, g_book->HurtsArrived(words[1]);
        else g_visitHeard = false;
        if (words[2] != g_visitThere) {  // the host has begun anew, and so names everybody anew
            if (g_visitThere) g_lookAgain = true;
            g_visitThere = words[2];
        }
    }
    static uint64_t said = 0;
    if (now - said > 5000) {
        said = now;
        size_t theirs = 0;
        for (const Foe& f : g_foes) theirs += g_book->PlacedByFriend(f.id);
        size_t only = 0;
        if (!g_host) for (const Foe& f : g_foes) only += g_book->OnlyHere(f, now, 3000) || g_book->LostThere(f, now, 3000);
        Log("foes: %u here, %u placed by your friend's game, %u only in theirs, %u only here", static_cast<unsigned>(g_foes.size()),
            static_cast<unsigned>(theirs), static_cast<unsigned>(g_book->Missing(now, 3000).size()), static_cast<unsigned>(only));
    }
    return true;
}
