// The last fight in this game: reads where Fontaine is in it and brings him to where
// he is in the friend's.
#include "shared.h"
#include "dumper.h"
#include "script.h"
#include "boss.h"
#include "overlay.h"

#include <atomic>
#include <mutex>

namespace {

enum { kPercent, kPart, kTimes, kStarted, kBegan, kLasts, kSits, kUps, kLeast, kGives, kHealth, kUsing, kPlayerIs, kFields };
Field g_f[kFields] = {{"Atlas", "AdamPercentage", 0}, {"Atlas", "MaxAdamDrainPercentage", 0}, {"Atlas", "NumTimesAdamDrainCompleted", 0},
                      {"Atlas", "AdamDrainCounter", 0}, {"Atlas", "AdamDrainStartTime", 0}, {"Atlas", "AdamDrainDuration", 0},
                      {"Atlas", "TeleportCounter", 0}, {"Atlas", "KnockBackCounter", 0}, {"Atlas", "RechargeThreshold", 0},
                      {"Atlas", "AdamToPlayer", 0}, {"Pawn", "Health", 0}, {"ShockPlayer", "CurrentHarvestTarget", 0}, {"Actor", "Label", 0}};
enum { bChair, bJumping, bDraining, bTeleports, bDrained, bBits };
Field g_b[bBits] = {{"Atlas", "bInChair", 0}, {"Atlas", "bIsJumping", 0}, {"Atlas", "bAdamDraining", 0}, {"Atlas", "bTeleporting", 0}, {"Atlas", "bAdamWasDrained", 0}};
uint32_t g_bit[bBits];
enum { cBegin, cStab, cAdam, cPhase, cHurt, cMost, cNeedle, cPlace, cOut, cConsole, cCalls };
const char* const kCalls[cCalls] = {"OnHarvestingStarted", "StartStabLoop", "AddADAM", "NewPhase", "TakeSimpleDamage", "GetMaxHealth", "UpdateNeedleHUD_VisualDrainEffect", "SetLocation", "EndHarvestingAdam", "ConsoleCommand"};
int g_call[cCalls];

std::mutex g_lock;             // the next few
BossBook g_book;
NeedleWatch g_needle;
std::atomic<bool> g_over{false};   // he is dead: only the ending is left
std::atomic<bool> g_inHim{false};  // this player has the needle in him, and a game together
bool g_together = false, g_ready = false;
BossWord g_tell = {};
bool g_has = false;            // he is in this level

uint32_t g_used = 0;           // the function that runs as this player uses him
uint32_t g_he = 0, g_for = 0, g_kind = 0;   // game thread, like the rest
int g_name = 0, g_suffix = 0;
bool g_theirs = false;         // drained by the friend: this player's keys were not taken away
bool g_died = false;
uint64_t g_seenAt = 0, g_drainAt = 0;

uint32_t Get(uint32_t at) { uint32_t v = 0; Peek(&v, at, 4); return v; }
float GetF(uint32_t at) { float v = 0; Peek(&v, at, 4); return v == v ? v : 0; }
void Put(uint32_t at, uint32_t v) { *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(at)) = v; }
void PutF(uint32_t at, float v) { *reinterpret_cast<float*>(static_cast<uintptr_t>(at)) = v; }
bool Is(int b) { return (Get(g_he + g_b[b].at) & g_bit[b]) != 0; }
void Set(int b, bool on) { const uint32_t at = g_he + g_b[b].at, was = Get(at); Put(at, on ? was | g_bit[b] : was & ~g_bit[b]); }
bool There() { return g_he && ClassOf(g_he) == g_kind && NameNumber(g_he) == g_name && NameSuffix(g_he) == g_suffix; }

BossNow Read(uint32_t player)
{
    BossNow n;
    auto count = [](int f) { const int v = static_cast<int>(Get(g_he + g_f[f].at)); return static_cast<uint8_t>(v < 0 ? 0 : v > 200 ? 200 : v); };
    n.word = {count(kStarted), count(kTimes), count(kSits), count(kUps), 0};
    n.alive = GetF(g_he + g_f[kHealth].at) > 0;
    n.busy = Is(bTeleports) || Is(bJumping);
    n.seated = Is(bChair) && !n.busy;
    n.using_ = Get(player + g_f[kUsing].at) == g_he;
    if (Is(bDraining)) n.word.flags |= kBossDraining;
    if (n.using_) n.word.flags |= kBossUsing;
    if (!n.alive) n.word.flags |= kBossGone;
    return n;
}

// What the game does itself when this player puts the needle in, without the needle:
// the level's scripts bring on the splicers and the music by it.
void Begin()
{
    ScriptCall(g_he, g_call[cBegin], Code().Op(kNothing));
    Set(bDraining, false);     // or this player would be walked to him and held there
    ScriptCall(g_he, g_call[cStab], Code());
    g_drainAt = GetTickCount64();
    Log("fontaine: your friend drains him, time %d", static_cast<int>(Get(g_he + g_f[kStarted].at)));
}

// One dose less in him, and this player gets the ADAM as well.
void Take(uint32_t player)
{
    const uint32_t left = g_he + g_f[kPercent].at;
    PutF(left, GetF(left) - GetF(g_he + g_f[kPart].at));
    Put(g_he + g_f[kTimes].at, Get(g_he + g_f[kTimes].at) + 1);
    ScriptCall(player, g_call[cAdam], Code().Int(static_cast<int>(Get(g_he + g_f[kGives].at))));
    ScriptCall(g_he, g_call[cNeedle], Code().Float(0));
    g_drainAt = 0;
}

// Getting up, he smashes the doors of the lift shut for good. In the game alone the
// only player is out by then, at his machine; the friend may still be inside.
void OutOfLift(uint32_t player)
{
    static uint64_t asked = 0;
    const uint64_t now = GetTickCount64();
    PlayerState me = {};
    if (now - asked < 1500 || !PlayerNow(me) || me.paused) return;
    if (me.location[0] > -2180 || me.location[0] < -2600 || me.location[1] < -200 || me.location[1] > 200 || me.location[2] > -700) return;
    asked = now;
    const float to[3] = {-1560, 15, -820};  // the first place in the hall
    ScriptCall(player, g_call[cPlace], Code().Vector(to).Bool(true));
    OverlayNotice("The lift is shut for good now. You were brought out of it.");
    Log("fontaine: this player was still in the lift, brought out");
}

}  // namespace

// Of the pawns the enemies' part goes through: this one is him. True: leave him alone,
// he is not at a point where his health and place are shared.
bool BossOwn(uint32_t pawn)
{
    if (!pawn || !IsKind(pawn, "Atlas")) return false;
    if (g_he != pawn || !There()) {
        g_he = pawn, g_kind = ClassOf(pawn), g_name = NameNumber(pawn), g_suffix = NameSuffix(pawn);
        g_theirs = g_died = false, g_drainAt = 0;
    }
    g_seenAt = GetTickCount64();
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_ready) return false;
    return !g_book.Same(Read(PlayerObject()), g_seenAt);
}
// True: not now, he is not in his machine, or the friend has the needle in him already.
bool BossUse(uint32_t function, uint32_t self)
{
    if (!function || function != g_used || self != g_he) return false;
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_together || !g_ready) return false;
    if (!Read(PlayerObject()).seated) { Log("fontaine: no needle now, he is not in his machine"); return true; }
    if (!g_book.FriendDrains(GetTickCount64())) return false;
    Log("fontaine: your friend is draining him already");
    return true;
}
bool BossOver() { return g_over; }
bool BossNeedle() { return g_inHim; }
bool BossIs(uint32_t pawn) { return pawn && pawn == g_he; }

void BossPrepare(bool together)
{
    const uint32_t player = PlayerObject();
    char map[64] = "";
    if (player && player != g_for) PathText(player, map, sizeof map);
    if (player && player != g_for && _strnicmp(map, "7-BossFight", 11)) {
        std::lock_guard<std::mutex> hold(g_lock);
        g_for = player, g_ready = g_has = false, g_over = false;
    } else if (player && player != g_for) {
        FindFields(g_f, kFields);  // his kind is there only in the last level
        FindFields(g_b, bBits);
        g_used = FindObject("Function", "ShockAI.Atlas.OnUsed");
        FindNameNumbers(kCalls, cCalls, g_call);
        bool all = true;
        static const char* const kPaths[bBits] = {"ShockAI.Atlas.bInChair", "ShockAI.Atlas.bIsJumping", "ShockAI.Atlas.bAdamDraining", "ShockAI.Atlas.bTeleporting", "ShockAI.Atlas.bAdamWasDrained"};
        for (int i = 0; i < bBits; ++i) {
            const uint32_t flag = FindObject("BoolProperty", kPaths[i]);
            if (!flag || !Peek(&g_bit[i], flag + 0x9C, 4)) g_bit[i] = 0;
            all &= g_bit[i] && g_b[i].at;
        }
        for (const Field& f : g_f) all &= f.at != 0;
        for (int c : g_call) all &= c > 0;
        std::lock_guard<std::mutex> hold(g_lock);
        g_for = player, g_ready = all, g_book = BossBook(), g_has = false, g_tell = {}, g_over = false;
        Log(all ? "fontaine: both games go through his fight together" : "fontaine: not as expected here; each game has its own fight");
    }
    std::lock_guard<std::mutex> hold(g_lock);
    if (together != g_together) g_book = BossBook();
    g_together = together;
}

void BossFrame()
{
    const uint64_t now = GetTickCount64();
    const uint32_t player = PlayerObject();
    BossDo o;
    BossNow me;
    bool drains = false, stuck = false;
    g_inHim = false;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        const bool here = g_ready && g_together && player == g_for;
        if (!here || now - g_seenAt >= 15000 || !There()) {  // dead ones are taken away at once; the friend is told for a while
            g_has = here && g_seenAt && (g_tell.flags & kBossGone) && now - g_seenAt < 15000;
            return;
        }
        g_has = true;
        me = Read(player);
        g_tell = me.word;
        o = g_book.Step(me, now);
        drains = g_book.FriendDrains(now);
        stuck = g_needle.Stuck(me, now);
    }
    g_inHim = me.using_ && me.alive;
    if (stuck) {
        ScriptCall(player, g_call[cOut], Code());
        ScriptCall(PlayerController(), g_call[cConsole], Code().Text("POPINPUTCONTEXT NullInput"));
        Set(bDraining, false);
        Log("fontaine: the needle was still in with him gone; taken out");
    }
    static BossWord was = {};
    if (memcmp(&was, &me.word, sizeof was)) {
        was = me.word;
        Log("fontaine: drained %d of %d, sat down %d, got up %d, %s, health %.0f", was.drains, was.starts, was.sits, was.ups,
            !me.alive ? "dead" : was.flags & kBossDraining ? "being drained" : me.seated ? "sits" : me.busy ? "on his way" : "fights", GetF(g_he + g_f[kHealth].at));
    }
    // Once he gets up, the game gives the keys back that it took from whoever drained
    // him. For the friend's drain it took none here.
    if (g_theirs && me.busy) g_theirs = false, Set(bDrained, false);
    if (!me.alive) { g_over = true; return; }
    if (me.word.ups || me.word.starts) OutOfLift(player);
    const uint32_t health = g_he + g_f[kHealth].at;
    float most[64] = {};
    if ((o.hold || o.stand) && (!ScriptCall(g_he, g_call[cMost], Code(), most) || !(most[0] > 0))) return;
    if (o.hold && GetF(health) > most[0] * 0.9f) PutF(health, most[0] * 0.9f);
    if (o.start) Begin();
    if (o.finish) {
        const float time = GetF(g_he + g_f[kBegan].at) - GetF(g_he + g_f[kLasts].at) - 1;
        PutF(g_he + g_f[kBegan].at, time);
        Log("fontaine: drained by both at once; done here as well");
    }
    if (o.drain) {
        Take(player);
        Set(bDrained, true);
        g_theirs = true;
        Log("fontaine: drained by your friend, %.0f%% left in him", 100 * GetF(g_he + g_f[kPercent].at));
    }
    if (o.phase) {
        Take(player);
        const float left = GetF(g_he + g_f[kPercent].at);
        if (left > 0) ScriptCall(g_he, g_call[cPhase], Code());
        else o.die = true;
        Log("fontaine: drained by your friend while he was up here, %.0f%% left in him", 100 * left);
    }
    if (o.sit) {
        const float least = GetF(g_he + g_f[kLeast].at);
        if (GetF(health) > least) PutF(health, least);
        Log("fontaine: beaten in your friend's game, so here too");
    }
    if (o.stand) {
        PutF(health, most[0]);
        Log("fontaine: he got up by himself in your friend's game, so here too");
    }
    if (o.die && !g_died) {
        g_died = true;
        ScriptCall(g_he, g_call[cHurt], Code().Byte(18).Float(100000.0f).Float(1.0f).Object(0));
        Log("fontaine: dead in your friend's game, so here too");
    }
    // The needle on the screen empties for the one who watches, too.
    if (drains && g_drainAt && me.seated) {
        const float lasts = GetF(g_he + g_f[kLasts].at) * 1000;
        const float part = lasts > 0 ? 1 - (now - g_drainAt) / lasts : 0;
        ScriptCall(g_he, g_call[cNeedle], Code().Float(part > 0 ? part * 100 : 0));
    }
}

// Message 'a': how far his fight has come. Told all the time, as he may be behind.
void BossTalk(uint64_t now, const NoteSender& send)
{
    static uint64_t next = 0;
    static BossWord said = {};
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_has || !g_together) return;
    const bool news = memcmp(&said, &g_tell, sizeof said) != 0;
    if (!news && now < next) return;
    std::vector<uint8_t> m(1, 'a');
    m.insert(m.end(), reinterpret_cast<const uint8_t*>(&g_tell), reinterpret_cast<const uint8_t*>(&g_tell + 1));
    if (send(m, news)) said = g_tell, next = now + 250;
}

bool BossHear(uint64_t now, const std::vector<uint8_t>& note)
{
    if (note.empty() || note[0] != 'a') return false;
    BossWord w;
    if (note.size() != 1 + sizeof w) return true;
    memcpy(&w, &note[1], sizeof w);
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_together) g_book.Heard(w, now);
    if (g_together && g_ready && (w.flags & kBossGone)) g_over = true;
    return true;
}
