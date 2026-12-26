// Reads the level's enemies and carries out what the bookkeeping asks for.
#include "shared.h"
#include "dumper.h"
#include "foes.h"
#include "script.h"

#include <memory>
#include <mutex>
#include <string>

namespace {

enum { kLevel, kPawnList, kHealthAt, kLocationAt, kRotationAt, kLabelAt, kPhysicsAt, kStateAt, kMostAt, kTurretHack, kCameraHack, kBotOwner, kBotsMost, kProtects, kBurning, kFrozen, kBerserk, kShocked, kTime, kTurretShots, kBotShots, kProtectEnd, kFieldCount };
Field g_f[kFieldCount] = {{"Actor", "Level", 0}, {"LevelInfo", "PawnList", 0}, {"Pawn", "Health", 0}, {"Actor", "Location", 0},
                          {"Actor", "Rotation", 0}, {"Actor", "Label", 0}, {"Actor", "Physics", 0}, {"ShockAI", "AIState", 0},
                          {"ShockPawn", "MaxHealth", 0}, {"Turret", "bIsHacked", 0}, {"SecurityCamera", "bIsHacked", 0},
                          {"SecurityBot", "CurrentOwner", 0}, {"ShockPawn", "MaxBotControllables", 0},
                          {"Protector", "bProtectingPlayer", 0}, {"ShockPawn", "BurningUntil", 0}, {"ShockPawn", "FrozenUntil", 0},
                          {"ShockPawn", "BerserkUntil", 0}, {"ShockPawn", "ShockedUntil", 0}, {"LevelInfo", "TimeSeconds", 0},
                          {"Turret", "HackedDamageMultiplier", 0}, {"SecurityBot", "HackedDamageMultiplier", 0}, {"Protector", "EndProtectingPlayerTime", 0}};
uint32_t g_hackBit[3];             // of the turret, the camera and the Big Daddy
enum { kTakeSimpleDamage, kRemoveHealth, kAddHealth, kBecomeAggressive, kSetLocation, kSetRotation, kSetHacked, kHackSucceeded, kHack, kStartAlarm, kStopAlarm, kProtect, kSetBurning, kSetFrozen, kSetBerserk, kSetShocked, kIsDormant, kUse, kFastTrace, kCameraMind, kEffect, kHackedEffect, kCalls };
const char* const kCallNames[kCalls] = {"TakeSimpleDamage", "RemoveHealth", "AddHealth", "BecomeAggressive", "SetLocation", "SetRotation",
                                        "SetHacked", "OnHackSucceeded", "Hack", "StartAlarm", "StopAlarm",
                                        "BeginProtectingPlayer", "SetBurning", "SetFrozen", "SetBerserk", "SetShocked", "IsDormant", "Use", "FastTrace",
                                        "GetCameraCommanderAction", "TriggerEffectEvent", "HackSucceeded"};
int g_call[kCalls];

std::mutex g_lock;                 // everything below
std::unique_ptr<FoeBook> g_book;
std::vector<Foe> g_foes;
uint32_t g_forPlayer = 0;
bool g_ready = false, g_together = false, g_host = false;
float g_kin[3];
uint64_t g_togetherAt = 0;

struct Who { uint64_t id; bool fixed, ai; int machine;  uint32_t name; int suffix; };
std::map<uint32_t, Who> g_who;     // by object; game thread

enum { kGame, kManager, kAlarmOn, kAlarmTarget, kAlarmLeft, kAlarmBots, kAlarmCount, kAlarmFields };
Field g_a[kAlarmFields] = {{"LevelInfo", "Game", 0}, {"ShockGameInfo", "SecurityManager", 0}, {"SecurityManager", "bIsAlarmOn", 0},
                           {"SecurityManager", "AlarmTarget", 0}, {"SecurityManager", "AlarmTimeRemaining", 0},
                           {"SecurityManager", "AlarmBotClass", 0}, {"SecurityManager", "NumDesiredBotsForAlarm", 0}};
AlarmBook g_alarm;
AlarmBook::Do g_alarmDo = AlarmBook::kNothingToDo;  // what the friend's game asks for
uint32_t g_alarmBots = 0, g_alarmMine = 0;          // classes: to start with, and this game's own
int g_alarmCount = 0, g_alarmMany = 0;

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
    w.id = Hash(Hash(14695981039346656037ull, kind), label) + static_cast<uint64_t>(suffix) * 0x9E3779B97F4A7C15ull;
    w.fixed = strstr(kind, "Turret") || strstr(kind, "Camera");
    w.machine = strstr(kind, "Turret") ? 1 : strstr(kind, "SecurityCamera") ? 2 : strstr(kind, "SecurityBot") ? 3 : IsKind(pawn, "Protector") ? 4 : 0;
    // A Little Sister is left to each game: saving or harvesting her is every
    // player's own choice, and a saved one runs off while the other still waits.
    bool sister = strstr(kind, "Gatherer") && !strstr(kind, "PlayerEscorted");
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

}  // namespace

void FoesPrepare(bool together, bool host, const float kin[3])
{
    uint32_t player = PlayerObject();
    if (player && !g_f[kStateAt].at) {
        FindFields(g_f, kFieldCount);
        FindFields(g_a, kAlarmFields);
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
        if (player != g_forPlayer) g_quiet.clear();  // another level: they are gone
        ShotsBack();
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
}

void FoesBeforeSave()
{
    std::unique_lock<std::mutex> hold(g_lock, std::try_to_lock);
    if (hold.owns_lock() && PlayerObject() == g_forPlayer) ShotsBack();
}

// Messages: 'F' reports, 'H' damage done, 'A' how much of it the host has taken,
// 'B' the alarm: on or off, how many bots, their class.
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
        Log("foes: %u here, %u placed by your friend's game, %u only in theirs", static_cast<unsigned>(g_foes.size()),
            static_cast<unsigned>(theirs), static_cast<unsigned>(g_book->Unmatched()));
    }
    return true;
}
