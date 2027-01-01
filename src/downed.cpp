// Keeps a player who runs out of health in the game, waiting for their friend.
#include "downed.h"
#include <algorithm>
#include "shared.h"
#include "dumper.h"
#include "friendtag.h"
#include "ghost.h"
#include "script.h"
#include "world.h"

#include <atomic>
#include <cmath>
#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr uint32_t kHealth = 0x57C, kMaxHealth = 0x774;                          // of a pawn
constexpr uint32_t kForward = 0x5C0, kStrafe = 0x5C8, kUp = 0x5CC, kBits = 0x594;  // of its controller

std::mutex g_lock;             // the friend, as last told
bool g_present = false, g_stopped = false, g_host = false;
float g_kinAt[3];
int g_kinTurn[3];
uint8_t g_kinLife = 0;
uint64_t g_toldAt = 0;

LifeBook g_book;               // the game's thread only, like the rest
bool g_fell = false;           // since the last frame
bool g_topUp = false;          // hit while still protected
Shelter g_shelter;
float g_giveBack = 0;          // hit while a screen was open: the health to have again
std::atomic<uint8_t> g_life{0};
std::atomic<bool> g_guard{false}, g_inside{false}, g_atChamber{false}, g_fetched{false};
std::atomic<float> g_helpFor{0};  // seconds the use key has been held over the friend
std::atomic<bool> g_mayHelp{false}, g_useHeld{false}, g_watchClose{false};
uint32_t g_use = 0, g_useStopped = 0;  // the game's own actions, whatever key they are on
uint32_t g_forPlayer = 0, g_move = 0, g_jumpBit = 0;
int g_calls[4];                // ForceCrouch, ForceUnCrouch, SetLocation, AddHealth
std::vector<uint32_t> g_keys;  // the actions someone lying on the floor cannot do

// The game's names for what is used below, and where it keeps things.
enum { kLowerHands, kRaiseHands, kCan, kLowering, kStateOf, kNoHands, kCease, kDrop, kContainer, kShut,
       kEffectOn, kEffectOff, kByScript, kKnockedOut, kKnockedOutFx, kIsDown, kHide, kShow, kPhotoSeen, kDriver, kHintsOf, kClearHint, kNone,
       kCanHere, kClosest, kComeBack, kDie, kDressed, kConsole, kArrived, kClosed, kOpening, kPlay, kGoto, kCanBeOn, kSwitchOn, kWords };
const char* const kWordText[kWords] = {
    "StartScriptedHandAnimationSequence", "StopScriptedHandAnimationSequence", "CanExecuteAction", "PlayScriptedHandAnimation",
    "GetStateName", "HandsOffscreen", "CeaseFiring", "DropObject", "GetCurrentContainer", "CloseContainer",
    "TriggerEffectEvent", "UnTriggerEffectEvent", "ScriptTrigger", "KnockedOutWakeUp", "KnockedOutWakeUpFX",
    "PlayingScriptedHandAnimation", "Hide", "Show", "FinishedPhotoDisplay",
    "GetGameDriver", "GetTrainingMessageManager", "ClearTrainingMessage", "None",
    "CanResurrectHere", "GetClosestStation", "ResurrectShockPlayer", "PrepareToDie", "PrepareToResurrect", "ConsoleCommand",
    "ResurrectedPlayer", "DoorClosed", "DoorOpening", "PlayAnimationOnChannel", "GotoState", "CanBeActivated", "ActivateStation"};
int g_word[kWords];
enum { kHandsAt, kScriptedAt, kLevelAt, kGlowsAt, kClockAt, kHeightAt, kNoHintsAt, kUnhurtAt, kStandsOnAt, kWhereAt,
       kLevelOfAt, kOpenNameAt, kMovesAt, kPlaces };
Field g_place[kPlaces] = {{"ShockPawn", "Hands", 0}, {"Hands", "CurrentlyExecutingScriptedHandAnimationSequence", 0},
                          {"Actor", "Level", 0}, {"LevelInfo", "GlowModifiers", 0}, {"LevelInfo", "TimeSeconds", 0},
                          {"Actor", "CollisionHeight", 0}, {"ShockPlayerController", "SuppressTrainingMessages", 0},
                          {"Controller", "bGodMode", 0}, {"Actor", "Base", 0}, {"Actor", "Location", 0},
                          {"Actor", "XLevel", 0}, {"BaseResurrectionStation", "OpenAnimationName", 0},
                          {"BaseResurrectionStation", "CurrentAnimationHandle", 0}};
uint32_t g_scriptedBit = 0, g_noHintsBit = 0;
uint32_t g_quiet = 0;          // the controller, while this file keeps the game's hints away

FloorView g_view;
uint32_t g_lowered = 0;        // the hands, while this file has them put away
bool g_unseen = false;         // and once they are out of sight, not drawn at all
bool g_hazy = false;           // the haze is one this file started
float g_eye[3];
bool g_eyeSet = false;

// Every enemy in this game knows one player only: this one. So while they lie on the
// floor or watch, their body, which nobody sees, goes along with the friend, and all that
// is after them is after the friend instead. Where they fell is kept for everything else.
bool g_away = false;           // under g_lock, as is the next one: the other threads ask
float g_fellAt[3];
uint32_t g_fellOn = 0, g_unhurtBit = 0, g_unhurt = 0;  // a lift, perhaps; the controller, while nothing can hurt it
float g_fellOnAt[3];

// The Vita-Chambers of this level.
std::vector<uint32_t> g_chambers;
// Those one of the two has been near in this level. Which are switched on differs between
// the games (whoever pressed the key at one did so in their own only); this does not.
std::vector<uint32_t> g_beenAt;
constexpr float kNear = 600, kNearHeight = 250;
uint32_t g_in = 0;             // the one this player stands in and has not opened yet
float g_chamberAt[3];          // under g_lock: where the friend can be brought back
bool g_chamberSet = false;

float& Number(uint32_t object, uint32_t at) { return *reinterpret_cast<float*>(static_cast<uintptr_t>(object + at)); }

// The game has just taken damage off a pawn's health and is about to see whether
// it has any left.
void __cdecl HealthChanged(uint32_t pawn, uint32_t source, float before)
{
    if (!pawn || pawn != PlayerObject()) return;
    float& health = Number(pawn, kHealth);
    // Restore only this damage call's loss, before testing for a lethal hit.
    // Other hits in the same frame have their own before value and source.
    const bool follower = FoeFollows(source);
    const float allowed = PlayerHitHealth(before, health, follower);
#ifdef BSCOOP_VIEWTEST
    if (source && health < before) {
        char kind[96] = "unknown";
        NameText(NameNumber(ClassOf(source)), kind, sizeof kind);
        Log("foeguard: %s %s_%d hp %.1f raw %.1f allowed %.1f", follower ? "blocked" : "passed",
            kind, NameSuffix(source), before, health, allowed);
    }
#endif
    health = allowed;
    if (!g_guard || pawn != g_forPlayer) return;
    const float kept = g_shelter.After(health, GetTickCount64());
    if (g_book.state != LifeBook::Up) {
        health = 1;
    } else if (kept != health) {
        health = kept;
        g_giveBack = g_shelter.Whole();
    } else if (g_book.safe > 0) {  // just got up: hits do not count yet
        float least = Number(pawn, kMaxHealth) * 0.5f;
        if (health < least) health = least - 1, g_topUp = true;  // the rest through the game, for its bar
    } else if (health <= 0) {
        health = 1;
        if (g_book.Fall()) g_fell = true;
    }
}

void* g_healthOn = nullptr;
__declspec(naked) void AtHealth()
{
    __asm {
        pushfd
        pushad
        // At the existing health check, the game's saved health is [ebp-28h]
        // and the attacking pawn is the third argument.
        push dword ptr [ebp-28h]
        push dword ptr [ebp+10h]
        push ebx
        call HealthChanged
        add esp, 12
        popad
        popfd
        jmp dword ptr [g_healthOn]
    }
}

void Call(uint32_t object, int name) { ScriptCall(object, name, Code()); }

// Half of what they can have, through the game so its health bar follows.
void Heal(uint32_t player)
{
    Code c;
    float more = Number(player, kMaxHealth) * 0.5f - Number(player, kHealth);
    if (more > 0) ScriptCall(player, g_calls[3], c.Float(more).Bool(false));
}

uint32_t Read(uint32_t at) { uint32_t v = 0; Peek(&v, at, 4); return v; }

uint32_t Ask(uint32_t object, int name, const Code& c = Code())
{
    uint32_t result[64] = {};
    return ScriptCall(object, name, c, result) ? result[0] : 0;
}

// The hands go down the way they do for the game's own scenes: the game then
// also refuses to shoot, swing, reload or use a plasmid.
void Hands(uint32_t player, bool away)
{
    if (!g_place[kHandsAt].at || !g_place[kScriptedAt].at || !g_scriptedBit) return;
    uint32_t hands = Read(player + g_place[kHandsAt].at);
    bool taken = hands && (Read(hands + g_place[kScriptedAt].at) & g_scriptedBit);
    if (g_unseen && g_lowered == hands && (!away || !taken)) Call(hands, g_word[kShow]);
    if (!away || !taken || g_lowered != hands) g_unseen = false;
    if (g_lowered && (g_lowered != hands || !taken)) g_lowered = 0;  // a scene has given them back
    if (away && !g_lowered && hands && !taken) {
        Code c;
        if (static_cast<int>(Ask(hands, g_word[kStateOf])) == g_word[kNoHands] || !Ask(hands, g_word[kCan], c.Name(g_word[kLowering]))) return;
        Call(hands, g_word[kLowerHands]);
        g_lowered = hands;
    } else if (away && g_lowered && !g_unseen) {
        // From the floor, or through the friend's eyes, they would be in the picture.
        if (static_cast<int>(Ask(hands, g_word[kStateOf])) == g_word[kIsDown]) Call(hands, g_word[kHide]), g_unseen = true;
    } else if (!away && g_lowered) {
        g_lowered = 0;
        Call(hands, g_word[kRaiseHands]);
    }
}

// The game's own haze for a player who was knocked out. It has a clock for how
// thick it is, which is set here every frame; left alone it only clears.
void Haze(uint32_t player, float thick)
{
    struct Glow { uint32_t source, observer, spec; float start, lasts, in, out; uint32_t spare[4]; };
    static_assert(sizeof(Glow) == 0x2C, "as the game has it");
    if (!g_hazy && thick <= 0) return;
    if (!g_place[kLevelAt].at || !g_place[kGlowsAt].at || !g_place[kClockAt].at || g_word[kKnockedOutFx] < 0) return;
    uint32_t level = Read(player + g_place[kLevelAt].at);
    if (!level) return;
    auto find = [&]() -> Glow* {
        uint32_t list[2] = {};
        if (!Peek(list, level + g_place[kGlowsAt].at, sizeof list) || list[1] > 64) return nullptr;
        for (uint32_t i = 0; i < list[1]; ++i) {
            uint32_t at = list[0] + i * sizeof(Glow);
            Glow g;
            if (Peek(&g, at, sizeof g) && NameNumber(g.spec) == g_word[kKnockedOutFx]) return reinterpret_cast<Glow*>(static_cast<uintptr_t>(at));
        }
        return nullptr;
    };
    if (thick <= 0) {
        if (Glow* glow = find()) glow->out = 0.001f;  // told to stop, it would fade from full
        Code c;
        ScriptCall(player, g_word[kEffectOff], c.Name(g_word[kByScript]).Name(g_word[kKnockedOut]));
        g_hazy = false;
        return;
    }
    Glow* glow = find();
    static uint64_t askedAt = 0;
    uint64_t now = GetTickCount64();
    if (!glow && now - askedAt > 1000) {
        askedAt = now;
        static const float nowhere[3] = {};
        static const int level_[3] = {};
        Code c;
        c.Name(g_word[kByScript]).Object(0).Object(0).Vector(nowhere).Rotator(level_).Bool(false).Bool(false).Object(0).Name(g_word[kKnockedOut]);
        ScriptCall(player, g_word[kEffectOn], c);
        g_hazy = true;
        glow = find();
        if (!glow) Log("down: the haze did not start");
    }
    if (!glow) return;
    glow->in = glow->lasts = 0.001f;
    glow->out = 4;  // always on its way out, as far as it should be
    glow->start = Number(level, g_place[kClockAt].at) - 0.002f - (1 - (thick < 1 ? thick : 1)) * glow->out;
}

}  // namespace

// Someone on the floor is not told to use first aid, or anything else. The switch is the
// game's own and would be kept in a save, so it is lifted while one is written.
void DownedHints(bool quiet)
{
    if (!quiet && !g_quiet) return;
    const uint32_t controller = PlayerController();
    if (!controller || !g_place[kNoHintsAt].at || !g_noHintsBit) return;
    uint32_t& bits = *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(controller + g_place[kNoHintsAt].at));
    if (g_quiet && g_quiet != controller) g_quiet = 0;  // another level
    if (!quiet) {
        if (g_quiet) bits &= ~g_noHintsBit;
        g_quiet = 0;
        return;
    }
    if (bits & g_noHintsBit) return;  // so already, by this file or by a scene
    bits |= g_noHintsBit;
    g_quiet = controller;
    uint32_t level = g_place[kLevelAt].at ? Read(PlayerObject() + g_place[kLevelAt].at) : 0;
    uint32_t hints = level ? Ask(level, g_word[kDriver]) : 0;
    if (hints) hints = Ask(hints, g_word[kHintsOf]);
    if (hints) ScriptCall(hints, g_word[kClearHint], Code().Name(g_word[kNone]));  // the one on screen, and those waiting
}

namespace {

// The game's own switch. It would be kept in a save, so it too is lifted while one is written.
void Unhurt(bool on)
{
    if (!on && !g_unhurt) return;
    const uint32_t controller = PlayerController();
    if (!controller || !g_place[kUnhurtAt].at || !g_unhurtBit) return;
    if (g_unhurt != controller) g_unhurt = 0;  // another level
    uint32_t& bits = *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(controller + g_place[kUnhurtAt].at));
    if (!on) {
        if (g_unhurt) bits &= ~g_unhurtBit;
        g_unhurt = 0;
    } else if (!(bits & g_unhurtBit)) {
        bits |= g_unhurtBit, g_unhurt = controller;
    }
}

void PutAt(uint32_t player, const float at[3]) { ScriptCall(player, g_calls[2], Code().Vector(at).Bool(true)); }

void Return(uint32_t player, bool back = true)
{
    Unhurt(false);
    CameraFrom(nullptr);
    if (!g_away) return;
    if (back) PutAt(player, g_fellAt);
    std::lock_guard<std::mutex> hold(g_lock);
    g_away = false;
}

// ---- Vita-Chambers ----

float Far(const float a[3], const float b[3])
{
    float all = 0;
    for (int i = 0; i < 3; ++i) all += (a[i] - b[i]) * (a[i] - b[i]);
    return std::sqrt(all);
}

// The nearest to `at`, 0 with none within `most`. `works`: only one that can bring somebody back:
// switched on here, or one that one of the two has been near and that could be.
uint32_t Chamber(const float at[3], bool works, float most = 1e9f, float* where = nullptr)
{
    uint32_t best = 0;
    if (!g_place[kWhereAt].at) return 0;
    for (uint32_t c : g_chambers) {
        float x[3];
        if (!Peek(x, c + g_place[kWhereAt].at, sizeof x)) continue;
        const float far_ = Far(x, at);
        if (far_ >= most || (works && !Ask(c, g_word[kCanHere]) &&
                             !(std::find(g_beenAt.begin(), g_beenAt.end(), c) != g_beenAt.end() && Ask(c, g_word[kCanBeOn])))) continue;
        most = far_, best = c;
        if (where) memcpy(where, x, sizeof x);
    }
    return best;
}

void BeenAt(const float at[3])
{
    if (!g_place[kWhereAt].at) return;
    for (uint32_t c : g_chambers) {
        float x[3];
        if (!Peek(x, c + g_place[kWhereAt].at, sizeof x) || std::fabs(x[2] - at[2]) > kNearHeight) continue;
        const float dx = x[0] - at[0], dy = x[1] - at[1];
        if (dx * dx + dy * dy < kNear * kNear && std::find(g_beenAt.begin(), g_beenAt.end(), c) == g_beenAt.end()) g_beenAt.push_back(c);
    }
}

void Console(const char* line)
{
    uint32_t text[64] = {};
    if (const uint32_t controller = PlayerController()) ScriptCall(controller, g_word[kConsole], Code().Text(line), text);
}

// Out of this chamber, by the game's own way of doing it: half dressed for dying, no health,
// then its own function, which puts the player inside with the doors shut.
bool ComeBackAt(uint32_t player, uint32_t chamber)
{
    if (!chamber || g_word[kComeBack] < 0 || !ScriptHas(player, g_word[kDie]) || !ScriptHas(player, g_word[kDressed])) return false;
    if (!Ask(chamber, g_word[kCanHere]) && Ask(chamber, g_word[kCanBeOn])) ScriptCall(chamber, g_word[kSwitchOn], Code().Object(player));
    const float before = Number(player, kHealth);
    Call(player, g_word[kDie]);
    Number(player, kHealth) = 0;
    if (Ask(chamber, g_word[kComeBack], Code().Object(player).Object(chamber))) {
        g_in = chamber;
        return true;
    }
    Number(player, kHealth) = before;
    Call(player, g_word[kDressed]);
    Log("down: the Vita-Chamber would not take the player");
    return false;
}

// Inside until the door is opened, or until something else took the player away. Then the
// keys, of which only the one for the door works in there, are given back.
void Inside(const PlayerState& me)
{
    if (!g_in) return;
    float x[3];
    const bool there = Peek(x, g_in + g_place[kWhereAt].at, sizeof x);
    if (there && static_cast<int>(Ask(g_in, g_word[kStateOf])) != g_word[kClosed]) {
        Log("down: out of the Vita-Chamber");
        g_in = 0;
    } else if (!there || Far(x, me.location) > 220) {
        Log("down: taken out of the Vita-Chamber");
        Console("POPINPUTCONTEXT InResurrectionStation");
        g_in = 0;
    }
}

// What the friend's chamber does in their game, seen in this one.
void KinInside(uint8_t life, const float kin[3])
{
    static uint8_t before = 0;
    static uint32_t in = 0;
    if (life == before) return;
    if (life == kLifeInside) {
        in = Chamber(kin, false, 400);
        // Somebody came back in it, or stands in it: it is on in the other game, so here too.
        if (in && !Ask(in, g_word[kCanHere]) && Ask(in, g_word[kCanBeOn])) ScriptCall(in, g_word[kSwitchOn], Code().Object(PlayerObject()));
        if (in) ScriptCall(in, g_word[kEffectOn], Code().Name(g_word[kArrived]));
    } else if (before == kLifeInside && in) {
        const uint32_t c = in;
        in = 0;
        bool known = false;
        for (uint32_t one : g_chambers) known = known || one == c;
        if (known && c != g_in && g_place[kOpenNameAt].at && g_place[kMovesAt].at && static_cast<int>(Ask(c, g_word[kStateOf])) == g_word[kClosed]) {
            constexpr int kThenPause = 4;
            const uint32_t moves = Ask(c, g_word[kPlay], Code().Int(0).Name(static_cast<int>(Read(c + g_place[kOpenNameAt].at))).Int(kThenPause));
            *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(c + g_place[kMovesAt].at)) = moves;
            ScriptCall(c, g_word[kGoto], Code().Name(g_word[kOpening]));
        }
    }
    before = life;
}

// One frame on the floor or watching. `me` is where the body is; it becomes where they fell.
// Knocked out in the air: how far it still is down to the floor. 0 with none in reach.
float Above(uint32_t player, const float at[3])
{
    const char* names[] = {"FastTrace"};
    int trace = 0;
    FindNameNumbers(names, 1, &trace);
    const auto open = [&](float down) {
        const float to[3] = {at[0], at[1], at[2] - down};
        uint32_t clear[64] = {};
        return trace > 0 && ScriptCall(player, trace, Code().Vector(to).Vector(at), clear) && clear[0];
    };
    float a = kStandingHeight, b = 1600;
    if (!open(a) || open(b)) return 0;
    for (int i = 0; i < 12; ++i) (open((a + b) / 2) ? a : b) = (a + b) / 2;
    const float down = a - kStandingHeight;
    Log("down: in the air, %.0f above the floor", down);
    return down;
}

void GoAlong(uint32_t player, PlayerState& me, const float* kin)
{
    if (!g_place[kWhereAt].at) return;
    if (!g_away) {
        std::lock_guard<std::mutex> hold(g_lock);
        memcpy(g_fellAt, me.location, sizeof g_fellAt);
        g_away = true;
        g_fellOn = g_place[kStandsOnAt].at ? Read(player + g_place[kStandsOnAt].at) : 0;
        // Being knocked out ends the fall, so by now the game may no longer call it one.
        if (me.stance == kInAir || !g_fellOn) g_fellAt[2] -= Above(player, g_fellAt);
        if (g_fellOn && !Peek(g_fellOnAt, g_fellOn + g_place[kWhereAt].at, sizeof g_fellOnAt)) g_fellOn = 0;
    } else if (g_fellOn) {
        float now[3], far2 = 0;
        const bool there = Peek(now, g_fellOn + g_place[kWhereAt].at, sizeof now);
        for (int i = 0; there && i < 3; ++i) far2 += (now[i] - g_fellOnAt[i]) * (now[i] - g_fellOnAt[i]);
        if (!there || !(far2 < 200.0f * 200.0f)) g_fellOn = 0;
        else {
            std::lock_guard<std::mutex> hold(g_lock);
            for (int i = 0; i < 3; ++i) g_fellAt[i] += now[i] - g_fellOnAt[i], g_fellOnAt[i] = now[i];
        }
    }
    Unhurt(true);
    if (kin) {
        float far2 = 0;
        for (int i = 0; i < 3; ++i) far2 += (kin[i] - me.location[i]) * (kin[i] - me.location[i]);
        if (far2 > 25.0f * 25.0f) PutAt(player, kin);
    }
    CameraFrom(g_fellAt);
    memcpy(me.location, g_fellAt, sizeof g_fellAt);
}

// Brings the player's own view, hands and haze in line with how they are.
void Lie(uint32_t player, const PlayerState& me, float seconds)
{
    g_view.Step(seconds, g_book);
    float half = g_place[kHeightAt].at ? Number(player, g_place[kHeightAt].at) : 40;
    constexpr float kEyes = 20;                 // above the floor
    constexpr int kBack = 1500, kTilt = 4400;   // 8 and 24 degrees
    CameraLie(g_view.low, me.location[2] - half + kEyes, kBack, kTilt);
    Hands(player, g_book.state != LifeBook::Up);
    DownedHints(g_book.state != LifeBook::Up);
    Haze(player, g_view.haze);
}

// Everything a downed player's keys must not do: attack, change or reload what
// is in the hands, use things, or use first aid: getting them up is for the friend.
std::vector<uint32_t> FindKeys()
{
    static const char* const kKeys[] = {
        "LeftMousePressed", "RightMousePressed", "BeginFiring", "UseActiveAbility", "Reload", "HandleReloadAndBioAmmo", "InjectBioAmmo",
        "NumKeyPressed", "FKeyPressed", "MouseWheelUpPressed", "MouseWheelDownPressed", "OpenWeaponMenu", "OpenAbilityMenu",
        "ActivatePausePCSelector", "ZoomCycle", "TakePhoto", "QuickEquipUp", "QuickEquipDown", "QuickEquipLeft", "QuickEquipRight",
        "Hack", "Use", "SwitchHandModes", "SwitchToPlasmids", "SwitchToWeapons",
        "UseHypoOfType", "UseActiveHypo", "UseHypoByClassName", "Function"};
    constexpr int kCount = sizeof kKeys / sizeof kKeys[0];
    int names[kCount];
    FindNameNumbers(kKeys, kCount, names);
    std::vector<uint32_t> found;
    for (uint32_t i = 0; i < 400000; ++i) {
        uint32_t o = ObjectAt(i);
        if (!o || NameNumber(ClassOf(o)) != names[kCount - 1]) continue;
        int name = NameNumber(o);
        for (int k = 0; k < kCount - 1; ++k) {
            if (names[k] != name) continue;
            char path[128];
            PathText(o, path, sizeof path);
            std::string at = path, of = kKeys[k];
            if (at.size() > of.size() && (at.compare(0, at.size() - of.size(), "ShockGame.ShockPlayerController.") == 0 ||
                                          (at.compare(0, at.size() - of.size(), "ShockGame.ShockPlayer.") == 0 && (of.compare(0, 6, "Switch") == 0 || of == "UseHypoByClassName"))))
                found.push_back(o);
        }
    }
    return found;
}

}  // namespace

// Where they lie, if their body is somewhere else.
bool DownedPlace(float at[3])
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_away) memcpy(at, g_fellAt, sizeof g_fellAt);
    return g_away;
}
void DownedBeforeSave() { DownedHints(false), Unhurt(false); }

uint8_t DownedLife() { uint8_t life = g_life; return life ? life : g_inside ? kLifeInside : g_mayHelp && g_useHeld ? kLifeHelping : 0; }
bool DownedMayHelp() { return g_mayHelp; }
int DownedHelpDone()
{
    float part = g_helpFor / LifeBook::kHelp;
    return !g_useHeld ? 0 : part >= 0.99f ? 99 : 1 + static_cast<int>(part * 98);
}
bool DownedWatchClose() { return g_watchClose; }
bool DownedAtChamber() { return g_atChamber; }
bool DownedFetched() { return g_fetched; }
bool DownedChamber(float at[3])
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_chamberSet) memcpy(at, g_chamberAt, sizeof g_chamberAt);
    return g_chamberSet;
}

void DownedPrepare(bool present, bool host, const float at[3], const int turn[3], uint8_t life, bool stopped)
{
    uint32_t player = PlayerObject();
    static uint32_t looked = 0;
    static int calls[4];
    static uint32_t move = 0, jump = 0, use = 0, stop = 0, bit = 0, hints = 0, unhurt = 0;
    static std::vector<uint32_t> keys, chambers;
    static int word[kWords];
    static Field place[kPlaces];
    if (player && player != looked) {
        looked = player;
        const char* names[] = {"ForceCrouch", "ForceUnCrouch", "SetLocation", "AddHealth"};
        FindNameNumbers(names, 4, calls);
        move = FindObject("Function", "Engine.PlayerController.PlayerWalking.PlayerMove");
        uint32_t flag = FindObject("BoolProperty", "Engine.PlayerController.bPressedJump");
        if (!flag || !Peek(&jump, flag + 0x9C, 4)) jump = 0;
        flag = FindObject("BoolProperty", "ShockGame.Hands.CurrentlyExecutingScriptedHandAnimationSequence");
        if (!flag || !Peek(&bit, flag + 0x9C, 4)) bit = 0;
        flag = FindObject("BoolProperty", "ShockGame.ShockPlayerController.SuppressTrainingMessages");
        if (!flag || !Peek(&hints, flag + 0x9C, 4)) hints = 0;
        if (!hints) Log("down: the switch for the game's hints was not found");
        flag = FindObject("BoolProperty", "Engine.Controller.bGodMode");
        if (!flag || !Peek(&unhurt, flag + 0x9C, 4)) unhurt = 0;
        if (!unhurt) Log("down: the switch against harm was not found");
        FindNameNumbers(kWordText, kWords, word);
        memcpy(place, g_place, sizeof place);
        FindFields(place, kPlaces);
        keys = FindKeys();
        chambers.clear();
        if (const uint32_t inLevel = place[kLevelOfAt].at ? Read(player + place[kLevelOfAt].at) : 0) {
            for (uint32_t i = 0; i < 400000; ++i) {
                const uint32_t o = ObjectAt(i);
                if (o && IsKind(o, "BaseResurrectionStation") && Read(o + place[kLevelOfAt].at) == inLevel) chambers.push_back(o);
            }
        }
        Log("down: %u Vita-Chambers in this level", static_cast<unsigned>(chambers.size()));
        if (!bit || !place[kHandsAt].at || !place[kGlowsAt].at || keys.size() < 10)
            Log("down: hands %X, bit %X, glows %X, %u actions; not all as expected", place[kHandsAt].at, bit, place[kGlowsAt].at,
                static_cast<unsigned>(keys.size()));
        use = FindObject("Function", "ShockGame.ShockPlayerController.Use");
        stop = FindObject("Function", "ShockGame.ShockPlayerController.UseStopped");
        if (!use || !stop) Log("down: the game's use action was not found; no reviving");
        if (!move) Log("down: no way to hold a downed player still");
    }
    std::lock_guard<std::mutex> hold(g_lock);
    memcpy(g_calls, calls, sizeof g_calls);
    g_move = move;
    g_use = use;
    g_useStopped = stop;
    g_jumpBit = jump;
    g_scriptedBit = bit;
    g_noHintsBit = hints;
    g_unhurtBit = unhurt;
    memcpy(g_word, word, sizeof g_word);
    if (place[0].at) memcpy(g_place, place, sizeof g_place);
    if (g_keys != keys) g_keys = keys;
    if (player && player == looked && g_chambers != chambers) g_chambers = chambers;
    g_present = present;
    g_host = host;
    g_stopped = stopped;
    g_kinLife = life;
    g_toldAt = GetTickCount64();
    if (at) memcpy(g_kinAt, at, sizeof g_kinAt), memcpy(g_kinTurn, turn, sizeof g_kinTurn);
}

std::atomic<uint8_t> g_holding{0};  // the weapon in hand
void DownedHolding(uint8_t weapon) { g_holding = weapon; }

// This part is switched off for good: nobody may be left lying there, or watching.
void DownedOff()
{
    g_life = 0;
    g_guard = false;
    CameraBorrow(nullptr, nullptr);
    DownedGetUp();
    g_life = 0;
}

// A scene needs the player on their feet.
void DownedGetUp()
{
    if (g_book.state == LifeBook::Up) return;
    g_book.Rise(LifeBook::Alone);
    uint32_t player = PlayerObject();
    if (player != g_forPlayer) return;
    Return(player);
    Call(player, g_calls[1]);
    Hands(player, false);  // the scene may want them
    DownedHints(false);
    Heal(player);
    Log("down: up for a scene");
}

// The game is about to turn the keys held into movement.
void DownedMove(uint32_t function, uint32_t controller)
{
    if (!g_life || function != g_move) return;
    Number(controller, kForward) = Number(controller, kStrafe) = Number(controller, kUp) = 0;
    *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(controller + kBits)) &= ~g_jumpBit;
}

// The use key goes to the friend on the floor first, and someone on the floor
// can do little themselves. True if the game should not see it.
bool DownedUse(uint32_t function)
{
    if (!function) return false;
#ifdef BSCOOP_VIEWTEST
    if (function == g_use || function == g_useStopped) Log("down: use key %s, may help %d", function == g_use ? "pressed" : "let go", g_mayHelp.load());
#endif
    if (g_life && function != g_useStopped)
        for (uint32_t key : g_keys) if (key == function) return true;
    if (function == g_useStopped) g_useHeld = false;
    if (function != g_use || !g_mayHelp) return false;
    g_useHeld = true;
    return true;
}

void DownedFrame(float seconds, bool inSight)
{
    static bool tried = false;
    if (!tried) {
        tried = true;
        static const uint8_t start[] = {0xF6, 0x83, 0x4C, 0x07, 0x00, 0x00, 0x02};
        g_healthOn = Detour(reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr)) + 0x246F41, start, sizeof start,
                            reinterpret_cast<void*>(&AtHealth));
        if (!g_healthOn) Log("down: this game build is not the one the mod knows; dying stays as it is");
    }
    bool present, stopped;
    bool host;
    uint8_t kinLife;
    float kin[3];
    PlayerState me = {};
    uint32_t player = PlayerObject();
    bool here = player && PlayerNow(me);
    {
        std::lock_guard<std::mutex> hold(g_lock);
        present = g_present && GetTickCount64() - g_toldAt < 2000;
        stopped = g_stopped;
        host = g_host;
        kinLife = g_kinLife;
        memcpy(kin, g_kinAt, sizeof kin);
    }
    if (player != g_forPlayer) {
        g_forPlayer = player;
        g_book = LifeBook();
        g_fell = g_topUp = false;
        g_giveBack = 0;
        g_shelter.Forget();
        g_life = 0;
        g_eyeSet = false;
        g_view = FloorView();
        g_lowered = 0;
        g_unseen = g_hazy = false;
        g_in = 0;
        g_beenAt.clear();
        g_inside = g_fetched = false;
        CameraFrom(nullptr);
        std::lock_guard<std::mutex> hold(g_lock);
        g_away = g_chamberSet = false;
        g_chambers.clear();  // of the level before; told anew for this one
    }
    g_guard = present && g_healthOn;
    if (here) Inside(me);
    g_inside = g_in != 0;
    if (here && present) KinInside(kinLife, kin);
    // The friend is out: where they can be brought back.
    static uint64_t looksAt = 0;
    static float chamber[3];
    static bool found = false, any = true;
    if (here && GetTickCount64() >= looksAt) {
        looksAt = GetTickCount64() + 500;
        if (g_book.state == LifeBook::Up) BeenAt(me.location);  // a downed player's body goes along with the friend
        if (present) BeenAt(kin);
        found = present && kinLife == kLifeWatching && g_book.state == LifeBook::Up && Chamber(me.location, true, 1e9f, chamber);
        any = g_book.state == LifeBook::Up || Chamber(me.location, true) != 0;
        std::lock_guard<std::mutex> hold(g_lock);
        g_chamberSet = found;
        if (found) memcpy(g_chamberAt, chamber, sizeof chamber);
    }
    bool may = here && present && !stopped && LifeDown(kinLife) && g_book.state == LifeBook::Up && !PauseWanted() && inSight;
    if (may) {
        Camera eye = {};
        float lies[3];  // where they fell, or where the body is seen, moved out of a wall
        may = CameraNow(eye) && (WithinReach(me.location, eye.rotation[1], eye.rotation[0], kin) ||
                                 (GhostMiddle(lies) && WithinReach(me.location, eye.rotation[1], eye.rotation[0], lies)));
    }
    bool fetch = found && here && present && !stopped && kinLife == kLifeWatching && g_book.state == LifeBook::Up && !g_in && !PauseWanted();
    if (fetch) {
        Camera eye = {};
        const float at[3] = {chamber[0], chamber[1], me.location[2]};  // its middle may be at its foot
        fetch = CameraNow(eye) && std::fabs(chamber[2] - me.location[2]) < 200 && WithinReach(me.location, eye.rotation[1], eye.rotation[0], at);
    }
    g_atChamber = fetch;
    may = may || fetch;
    if (!may) g_useHeld = false;  // looked away: press again
    // Counted here too, so that the bar follows the key and not the connection.
    g_helpFor = g_useHeld ? g_helpFor + seconds : 0;
    g_mayHelp = may;
    if (!here) return;
    if (g_fell) {
        g_fell = false;
        Call(player, g_calls[0]);
        uint32_t controller = PlayerController();
        Ask(controller, g_word[kDrop]);  // lets go of everything, as for the pause menu
        Code c;
        ScriptCall(controller, g_word[kCease], c.Bool(false));
        if (Ask(player, g_word[kContainer])) Call(player, g_word[kShut]);
        Log("down: out of health, waiting for the friend");
    }
    if (g_book.state == LifeBook::Up) {
        if (g_in && g_book.safe < 1) g_book.safe = 1;  // nothing reaches in there
        g_fetched = false;
        g_book.Step(seconds, present, 0, false);  // the protection after getting up runs out
        g_life = 0;
        if (g_topUp) g_topUp = false, Heal(player);
        if (g_giveBack > 0) {
            const float more = g_giveBack - Number(player, kHealth);
            g_giveBack = 0;
            if (more > 0) ScriptCall(player, g_calls[3], Code().Float(more).Bool(false));
        }
        if (g_shelter.Frame(present && !stopped && (PauseWanted() || BossNeedle()), Number(player, kHealth), GetTickCount64())) Log("down: a screen is open or the needle is in, nothing hurts meanwhile");
        // It does nothing with any other screen open.
        static PhotoLook photo;
        if (photo.Enough(present && !stopped && g_holding == kCamera && PauseWanted(), GetTickCount64()) && g_word[kPhotoSeen] > 0) Call(player, g_word[kPhotoSeen]);
        CameraBorrow(nullptr, nullptr);
        Lie(player, me, seconds);
        return;
    }
    LifeBook::Event e = g_book.Step(stopped ? 0 : seconds, present, kinLife, kinLife == kLifeHelping, any);
    g_fetched = g_book.state == LifeBook::Watching && g_book.help > 0;
    if (e == LifeBook::StartsWatching) {
        g_eyeSet = false;
        Log("down: nobody came; watching the friend");
    } else if (e != LifeBook::None) {
        static const char* const kHow[] = {"", "", "", "helped up", "brought back at a Vita-Chamber", "both were out", "alone now, up"};
        Log("down: %s", kHow[e]);
        float fell[3];  // where this one fell: the body may be with the friend until now
        if (!DownedPlace(fell)) memcpy(fell, me.location, sizeof fell);
        Return(player);
        CameraBorrow(nullptr, nullptr);
        Call(player, g_calls[1]);
        uint32_t back = 0;
        if (e == LifeBook::AtChamber) {
            back = Chamber(kin, false);  // the one the friend stands at
        } else if (e == LifeBook::BothOut && !g_chambers.empty()) {
            // The same one for both: the nearest to where the host fell.
            back = Chamber(host ? fell : kin, true);
        }
        if (back) {
            Hands(player, false);
            DownedHints(false);
            Haze(player, 0);
            g_view = FloorView();
            CameraLie(0, 0, 0, 0);
        }
        if (!ComeBackAt(player, back)) {
            if (e == LifeBook::AtChamber || e == LifeBook::BothOut) Log("down: no Vita-Chamber here, up where they fell");
            Heal(player);
        } else {
            g_inside = true;
            g_life = 0;
            return;
        }
    }
    g_life = g_book.Told();
    if (g_book.state != LifeBook::Up && present) GoAlong(player, me, kinLife == 0 || kinLife == kLifeHelping ? kin : nullptr);
    Lie(player, me, seconds);
    if (g_book.state == LifeBook::Watching && present) {
        // The friend's place comes 20 times a second; glide between.
        int turn[3];
        {
            std::lock_guard<std::mutex> hold(g_lock);
            memcpy(turn, g_kinTurn, sizeof turn);
        }
        static float way[2];
        float part = 1 - std::exp(-14 * seconds);
        kin[2] += 60;  // the eyes
        for (int i = 0; i < 3; ++i) {
            if (!g_eyeSet || std::fabs(kin[i] - g_eye[i]) > 400) g_eye[i] = kin[i];
            else g_eye[i] += (kin[i] - g_eye[i]) * part;
        }
        for (int i = 0; i < 2; ++i) {
            if (!g_eyeSet) way[i] = static_cast<float>(turn[i]);
            else way[i] += static_cast<int16_t>(turn[i] - static_cast<int>(way[i])) * part;
        }
        g_eyeSet = true;
        int look[3] = {static_cast<int>(way[0]) & 0xFFFF, static_cast<int>(way[1]) & 0xFFFF, 0};
        // As far back as nothing is in the way; in at once, out again gently.
        static int trace = 0;
        static uint32_t traceFor = 0;
        if (traceFor != player) {
            const char* names[] = {"FastTrace"};
            FindNameNumbers(names, 1, &trace), traceFor = player;
        }
        static float back = 1;
        float room = 0, at[3];
        for (float want : {1.0f, 0.8f, 0.6f, 0.45f, 0.3f}) {
            OverShoulder(g_eye, look[0], look[1], want * 1.15f, at);  // a little to spare
            uint32_t open[64] = {};
            if (!ScriptCall(player, trace, Code().Vector(at).Vector(g_eye), open) || !open[0]) continue;
            room = want;
            break;
        }
        back = room < back ? room : back + (room - back) * (1 - std::exp(-4 * seconds));
        g_watchClose = back < 0.42f;
        OverShoulder(g_eye, look[0], look[1], back, at);
        CameraBorrow(at, look);
    }
}
