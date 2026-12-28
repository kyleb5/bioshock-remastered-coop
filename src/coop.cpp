#include "coop.h"
#include "session.h"
#include "steamlink.h"
#ifdef BSCOOP_VIEWTEST
#include "locallink.h"
#endif
#include "world.h"
#include "ghost.h"
#include "menu.h"
#include "overlay.h"
#include "friendtag.h"
#include "script.h"
#include "shared.h"
#include "downed.h"
#include "travel.h"

#include <bcrypt.h>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <atomic>
#include <mutex>
#include <map>
#include <set>
#include <string>

namespace {

SteamLink g_link;
#ifdef BSCOOP_VIEWTEST
// Testing two copies on one PC: BSCOOP_LOCAL=host or guest replaces Steam. Not in what players get.
LocalLink g_localLink;
const std::string g_localRole = [] {
    char role[16] = {};
    return std::string(GetEnvironmentVariableA("BSCOOP_LOCAL", role, sizeof role) < sizeof role ? role : "");
}();
const bool g_local = g_localRole == "host" || g_localRole == "guest";
Link& g_wire = g_local ? static_cast<Link&>(g_localLink) : g_link;
#else
constexpr bool g_local = false;
Link& g_wire = g_link;
#endif
Session g_session(g_wire);
wchar_t g_ini[MAX_PATH];
bool g_ready = false;
bool g_testBody = false, g_testLobby = false;
bool g_canJoin = false;               // the save guard is in place

// The host's own password is kept apart from the last one typed to join a friend:
// two games open with the same password could not be told apart.
std::string Password(const wchar_t* whose = L"password")
{
    char text[128] = {};
    wchar_t wide[128] = {};
    GetPrivateProfileStringW(L"coop", whose, L"", wide, 128, g_ini);
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, sizeof text - 1, nullptr, nullptr);
    return text;
}

// A strong password for a host who has not chosen one.
std::string MakePassword()
{
    static const char letters[] = "abcdefghjkmnpqrstuvwxyz23456789";
    unsigned char bytes[14];
    if (BCryptGenRandom(nullptr, bytes, sizeof bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return {};
    std::wstring wide;
    std::string out;
    for (unsigned char b : bytes) {
        char c = letters[b % (sizeof letters - 1)];
        out += c;
        wide += static_cast<wchar_t>(c);
    }
    return WritePrivateProfileStringW(L"coop", L"hostpassword", wide.c_str(), g_ini) ? out : std::string();
}

// The key the player has the game's "use" on.
std::string UseKey()
{
    wchar_t path[MAX_PATH];
    if (!GetEnvironmentVariableW(L"APPDATA", path, MAX_PATH - 40)) return "E";
    wcscat_s(path, L"\\BioshockHD\\Bioshock\\User.ini");
    std::vector<wchar_t> all(32767);
    DWORD n = GetPrivateProfileSectionW(L"Default", all.data(), static_cast<DWORD>(all.size()), path);
    for (const wchar_t* p = all.data(); p < all.data() + n && *p; p += wcslen(p) + 1) {
        const wchar_t* cut = wcschr(p, L'=');
        if (!cut || _wcsnicmp(p, L"XENON", 5) == 0 || _wcsnicmp(p, L"Replaceable", 11) == 0 || _wcsnicmp(p, L"Alias", 5) == 0) continue;
        if (_wcsicmp(cut + 1, L"Use") != 0 && _wcsnicmp(cut + 1, L"Use |", 5) != 0) continue;
        std::string key;
        for (; p < cut; ++p) key += static_cast<char>(toupper(*p & 0x7F));
        return key;
    }
    return "E";
}

// The sign above the friend's head: filled in here, drawn on the game's frame.
std::mutex g_tagLock;
FriendTag g_tag;
bool g_tagOn = false;

std::atomic<bool> g_inSight{false};
std::atomic<bool> g_kinHere{false};    // the friend is in this level; also while a menu hides the sign

std::atomic<float> g_kinAt[3], g_kinYaw;

bool TagNow(FriendTag& out)
{
    {
        std::lock_guard<std::mutex> hold(g_tagLock);
        if (!g_tagOn) return false;
        out = g_tag;
    }
    out.shotCount = GhostShots(out.shots, kMostStreaks);
    out.shotCount += FlightTrails(out.shots + out.shotCount, kMostStreaks - out.shotCount);
    if (out.place) {
        out.shotCount = 0;
        out.seen = false;
        if (!CameraNow(out.camera)) return false;
        out.head[2] += 60;
        out.metres = Metres(out.camera.at, out.head);
        return true;
    }
    out.seen = g_inSight;
    if (out.elsewhere) return CameraNow(out.camera);
    if (!CameraNow(out.camera)) return false;
    if (!GhostHead(out.head)) {  // the body is not shown: too far, or both on one spot
        for (int i = 0; i < 3; ++i) out.head[i] = g_kinAt[i];
        out.head[2] += 60;
        out.seen = false;
        if (Metres(out.camera.at, out.head) < 3) return false;
    }
    out.metres = Metres(out.camera.at, out.head);
    return true;
}

void SetTag(const PlayerState* s, const std::string& name, bool elsewhere = false)
{
    std::lock_guard<std::mutex> hold(g_tagLock);
    g_tagOn = s != nullptr || elsewhere;
    g_tag.elsewhere = elsewhere && !s;
    g_tag.place = false;
    g_tag.name = name;
    if (!s) return;
    g_tag.health = s->health;
    g_tag.eve = s->eve;
    g_tag.paused = s->paused != 0;
    g_tag.life = LifeDown(s->life) ? s->life : 0;
}

// The same arrow, to a place in this level.
void PointAt(const float at[3])
{
    std::lock_guard<std::mutex> hold(g_tagLock);
    g_tagOn = g_tag.place = true;
    g_tag.elsewhere = g_tag.paused = false;
    g_tag.life = 0;
    memcpy(g_tag.head, at, sizeof g_tag.head);
}

bool Ready()
{
    if (g_ready) return true;
#ifdef BSCOOP_VIEWTEST
    if (g_local) {
        g_localLink.Slow(GetPrivateProfileIntW(L"test", L"lag", 0, g_ini), GetPrivateProfileIntW(L"test", L"lost", 0, g_ini));
        return g_ready = g_localLink.Open(g_localRole == "host");
    }
#endif
    SteamApi api = {};
    g_link.overlayAwake = OverlaySteamAwake;
    g_ready = LoadSteamApi(api) && g_link.Init(api);
    if (g_ready) Log("co-op: Steam ready, overlay %s", GetModuleHandleW(L"gameoverlayrenderer.dll") ? "present" : "missing");
    return g_ready;
}

#ifdef BSCOOP_VIEWTEST
}
void TestBot(void* engine);   // testbot.cpp
void TestBotStart();
namespace {
#endif

// A joining friend loads the host's save, so they would stand inside the host.
// Walks them a step away, behind the host if there is room; walls stop it.
std::atomic<bool> g_stepAside{false};

// Whether the friend can be seen from here, by the game's own check for a clear line.
void LookForFriend()
{
    static uint64_t next = 0;
    static uint32_t forPlayer = 0;
    static int trace = 0;
    uint64_t now = GetTickCount64();
    if (now < next) return;
    next = now + 100;
    PlayerState me = {};
    Camera eye = {};
    float head[3];
    uint32_t player = PlayerObject();
    if (!GhostHead(head) || !PlayerNow(me) || !CameraNow(eye)) {
        g_inSight = false;
        return;
    }
    if (player != forPlayer) {
        const char* names[] = {"FastTrace"};
        FindNameNumbers(names, 1, &trace);
        forPlayer = player;
    }
    bool seen = false;
    float mid[3] = {};
    const bool middle = GhostMiddle(mid);
    for (int i = 0; i < 2 + middle; ++i) {  // the head, then the chest, or all of one lying down
        float to[3] = {head[0], head[1], head[2] - (i ? 75.0f : 25.0f)};
        if (i == 2) to[0] = mid[0], to[1] = mid[1], to[2] = mid[2] - 40;
        uint32_t clear = 0;
        if (!ScriptCall(player, trace, Code().Vector(to).Vector(eye.at), &clear)) clear = 1;  // cannot tell: show it
        seen = seen || clear;
    }
    if (seen && ThingsDoorBetween(eye.at, head)) seen = false;
#ifdef BSCOOP_VIEWTEST
    if (seen != g_inSight) Log("sign: friend %s", seen ? "in sight" : "out of sight");
#endif
    g_inSight = seen;
}

// GO TO FRIEND in the pause menu: the way out when something shut between the two.
std::atomic<uint64_t> g_goTo{0};

void GoToFriend()
{
    const uint64_t asked = g_goTo;
    if (!asked) return;
    PlayerState me = {};
    if (GetTickCount64() - asked > 60000 || !g_kinHere || LifeOut(DownedLife())) { g_goTo = 0; return; }
    if (!PlayerNow(me) || me.paused || RideOn() || !SaveAllowed()) return;  // not in a scene; when it is over
    const float there[3] = {g_kinAt[0], g_kinAt[1], g_kinAt[2]};
    if (!FloorBelow(there)) return;  // on a lift that is elsewhere here: once it has come
    g_goTo = 0;
    float to[3] = {g_kinAt[0], g_kinAt[1], g_kinAt[2]};
    const char* names[] = {"SetLocation"};
    int number = 0;
    FindNameNumbers(names, 1, &number);
    Code c;
    if (number > 0 && ScriptCall(PlayerObject(), number, c.Vector(to).Bool(true))) g_stepAside = true, Log("co-op: went to the friend");
}

void StepAside()
{
    if (!g_stepAside) return;
    static uint64_t since = 0;
    uint64_t now = GetTickCount64();
    if (!since) since = now;
    PlayerState me = {};
    if (now - since > 60000 || !PlayerNow(me)) {
        if (now - since > 60000) g_stepAside = false, since = 0;
        return;
    }
    if (now - since < 700 || !SaveAllowed()) return;  // not in the middle of a scene
    g_stepAside = false;
    since = 0;
    float kin[3] = {g_kinAt[0], g_kinAt[1], g_kinAt[2]};
    float dx = me.location[0] - kin[0], dy = me.location[1] - kin[1];
    if (dx * dx + dy * dy > 60 * 60 || fabsf(me.location[2] - kin[2]) > 100) return;
    const char* names[] = {"MoveSmooth", "SetLocation"};
    int number[2] = {};
    FindNameNumbers(names, 2, number);
    static const float turns[] = {3.14159f, 2.2f, -2.2f, 1.57f, -1.57f, 0.8f, -0.8f, 0};
    for (float turn : turns) {
        float a = g_kinYaw + turn, by[3] = {cosf(a) * 95, sinf(a) * 95, 0};
        Code move;
        if (!ScriptCall(PlayerObject(), number[0], move.Vector(by))) return;
        PlayerState moved = {};
        if (!PlayerNow(moved)) return;
        float x = moved.location[0] - me.location[0], y = moved.location[1] - me.location[1];
        if (x * x + y * y > 70 * 70) {
            Log("join: stepped aside, %.0f %.0f", x, y);
            return;
        }
        Code back;
        ScriptCall(PlayerObject(), number[1], back.Vector(me.location).Bool(true));
    }
}

// ---- to another level ----

// 'R', what, and the way there. The joined player's own game never leaves by itself: it
// asks, the host's goes, and the other one is brought along as after a loaded save.
enum : uint8_t { kPleaseGo, kGoing, kNotNow };
std::mutex g_travelLock;               // the strings
std::string g_travelAsk, g_travelTell, g_travelGo, g_travelTo;  // friend: to ask for; host: to announce, to do; friend: where the host is taking them
std::string g_travelTold;              // host: where to, told last
uint64_t g_travelToldAt = 0;
std::atomic<uint32_t> g_travelGoFor{0};  // host: the player who was asked; another one is in another level
bool g_travelNo = false;               // host: say that it did not work out
std::atomic<uint64_t> g_travelGoAt{0}, g_travelToAt{0}, g_travelAskedAt{0};
std::atomic<bool> g_travelWith{false}, g_travelHost{false};  // both are playing; this is the host
std::atomic<bool> g_hostLeaves{false};
enum { tLevel, tNext, tGame, tFields };
Field g_t[tFields] = {{"Actor", "Level", 0}, {"LevelInfo", "NextURL", 0}, {"LevelInfo", "Game", 0}};
enum { tTravel, tScreens, tPlaying, tStop, tSphere, tAlarmOn, tAlarmOff, tNames };
int g_tn[tNames];
std::atomic<uint32_t> g_travelFn{0};

void TravelPrepare(bool with, bool host)
{
    static uint32_t named = 0;
    const uint32_t player = PlayerObject();
    g_travelWith = with;
    g_travelHost = host;
    if (!player || named == player) return;
    named = player;
    if (!g_t[tLevel].at) FindFields(g_t, tFields);
    static const char* const kNames[] = {"ServerTravel", "GetFlashGUIController", "GetPlayingMovie", "StopMovie", "Bathysphere", "IsSecuritySystemActive", "StopSecurityAlarmForLevelChange"};
    FindNameNumbers(kNames, tNames, g_tn);
    const uint32_t fn = FindObject("Function", "Engine.LevelInfo.ServerTravel");
    const bool good = g_t[tLevel].at && g_t[tNext].at && g_t[tGame].at && g_tn[tTravel] > 0;
    if (!fn || !good) Log("travel: not where expected; the host's lever only");
    g_travelFn = good ? fn : 0;
}

// Friend's thread of the mod: bring news to the other side, and theirs here.
void TravelTalk()
{
    std::string ask, tell;
    bool no = false;
    {
        std::lock_guard<std::mutex> hold(g_travelLock);
        ask.swap(g_travelAsk), tell.swap(g_travelTell), std::swap(no, g_travelNo);
    }
    auto send = [](uint8_t what, const std::string& way) {
        std::vector<uint8_t> m = {'R', what};
        m.insert(m.end(), way.begin(), way.end());
        g_session.SendNote(m, true);
    };
    if (no) send(kNotNow, "");
    if (!tell.empty()) send(kGoing, tell);
    if (!ask.empty()) {
        send(kPleaseGo, ask);
        OverlayNotice((std::string("Taking you both to ") + TravelPlace(TravelMap(ask)) + "...").c_str());
        BagSoon();
    }
}

bool TravelHear(uint64_t now, const std::vector<uint8_t>& note, const char* here)
{
    if (note.size() < 2 || note[0] != 'R') return false;
    const std::string way(note.begin() + 2, note.end()), map = TravelMap(way);
    if (note[1] == kNotNow && !g_wire.IsHost()) {
        g_travelAskedAt = 0;
        OverlayNotice((g_session.FriendName() + " has a menu open. Try again when it is closed.").c_str());
    }
    if (map.empty()) return true;
    if (note[1] == kPleaseGo && g_wire.IsHost()) {
        // The same lever often runs in both games at once, and this one is on its way
        // then: going again after arriving left the friend waiting for a minute.
        bool same;
        {
            std::lock_guard<std::mutex> hold(g_travelLock);
            same = !_stricmp(map.c_str(), g_travelTold.c_str()) && now - g_travelToldAt < 30000;
        }
        if (!*here || same || TravelIsIn(map, here)) {
            Log("travel: %s goes to %s as well; already on the way", g_session.FriendName().c_str(), map.c_str());
            return true;
        }
        Log("travel: %s goes to %s; so do you", g_session.FriendName().c_str(), map.c_str());
        OverlayNotice((g_session.FriendName() + " is taking you both to " + TravelPlace(map) + ".").c_str());
        std::lock_guard<std::mutex> hold(g_travelLock);
        g_travelGo = way;
        g_travelGoFor = PlayerObject();
        g_travelGoAt = now;
    } else if (note[1] == kGoing && !g_wire.IsHost()) {
        Log("travel: the host goes to %s; going along", map.c_str());
        BagSoon();
        std::lock_guard<std::mutex> hold(g_travelLock);
        g_travelTo = map;
        g_travelToAt = now;
    }
    return true;
}

// Host, game thread: go where the friend wants to go.
void TravelFrame()
{
    const uint64_t since = g_travelGoAt;
    const uint32_t player = PlayerObject();
    if (!since || !player || !g_travelFn) return;
    PlayerState me = {};
    uint32_t level = 0, game = 0;
    if (!PlayerNow(me) || !Peek(&level, player + g_t[tLevel].at, 4) || !level) return;
    if (player != g_travelGoFor) {
        g_travelGoAt = 0;
        Log("travel: in another level by now; not going again");
        return;
    }
    if (DownedLife()) DownedGetUp();
    uint32_t screens[64] = {}, movie[64] = {}, alarm[64] = {};  // the map of places may be up here as well
    if (ScriptCall(level, g_tn[tScreens], Code(), screens) && screens[0] && ScriptCall(screens[0], g_tn[tPlaying], Code().Name(g_tn[tSphere]), movie) && movie[0])
        ScriptCall(screens[0], g_tn[tStop], Code().Name(g_tn[tSphere]));
    const bool late = GetTickCount64() - since > 30000;
    if (PauseWanted() && !late) return;
    std::string way;
    {
        std::lock_guard<std::mutex> hold(g_travelLock);
        way.swap(g_travelGo);
        g_travelNo = late;
    }
    g_travelGoAt = 0;
    if (late || way.empty()) {
        Log("travel: a menu stayed open; not going");
        return;
    }
    if (Peek(&game, level + g_t[tGame].at, 4) && game && ScriptCall(game, g_tn[tAlarmOn], Code(), alarm) && alarm[0]) ScriptCall(game, g_tn[tAlarmOff], Code());
    ScriptCall(level, g_tn[tTravel], Code().Text(way.c_str()));
}

// A fault in one shared part rests that part, not the game and not the others. (Built
// with /EHa, so that its lock is let go of as well.)
struct SharedPart { const char* name; void (*frame)(float); int faults; ULONGLONG restUntil; };
SharedPart g_parts[] = {
    {"enemies", [](float s) { FoesFrame(s); }, 0, 0}, {"the last fight", [](float) { BossFrame(); }, 0, 0}, {"downed", [](float s) { DownedFrame(s, g_inSight); }, 0, 0}, {"story", [](float) { StoryFrame(); }, 0, 0},
    {"things", [](float) { ThingsFrame(); }, 0, 0}, {"telekinesis", [](float s) { CarryFrame(s); }, 0, 0}, {"shots", [](float s) { FlightFrame(s); }, 0, 0},
    {"decoys and traps", [](float) { PropsFrame(); }, 0, 0}, {"finds", [](float) { FindsFrame(); }, 0, 0}, {"belongings", [](float) { BagFrame(); }, 0, 0},
    {"travel", [](float) { TravelFrame(); }, 0, 0}, {"way to the friend", [](float) { GoToFriend(); }, 0, 0}, {"room for the friend", [](float) { StepAside(); }, 0, 0},
    {"sight of the friend", [](float) { LookForFriend(); }, 0, 0}};
LONG Fault(const char* part, EXCEPTION_POINTERS* what)
{
    // Where, and in what call: without these a fault seen once in an evening stays a riddle.
    const uintptr_t at = reinterpret_cast<uintptr_t>(what->ExceptionRecord->ExceptionAddress);
    HMODULE in = nullptr;
    wchar_t file[MAX_PATH] = L"";
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(at), &in);
    if (in) GetModuleFileNameW(in, file, MAX_PATH);
    const wchar_t* name = wcsrchr(file, L'\\');
    char call[96] = "none", kind[96] = "none";
    if (g_calling) NameText(g_calling, call, sizeof call), NameText(NameNumber(ClassOf(g_callingOn)), kind, sizeof kind);
    Log("shared level: %s, fault at %ls+0x%X, call %s on a %s", part, name ? name + 1 : L"?", static_cast<unsigned>(at - reinterpret_cast<uintptr_t>(in)), call, kind);
    g_calling = 0, g_callingOn = 0;
    return EXCEPTION_EXECUTE_HANDLER;
}
void OffForGood(const SharedPart& p)
{
    if (strcmp(p.name, "downed")) return;
    __try {
        DownedOff();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("down: could not be put right");
    }
}
void ShareFrame(float seconds)
{
    const ULONGLONG now = GetTickCount64();
    for (SharedPart& p : g_parts) {
        if (p.faults >= 4 || now < p.restUntil) continue;
        __try {
            p.frame(seconds);
        } __except (Fault(p.name, GetExceptionInformation())) {
            ++p.faults, p.restUntil = now + 5000;
            Log("shared level: %s faulted (0x%08lX), %s", p.name, GetExceptionCode(), p.faults >= 4 ? "off until restart" : "resting for 5 s");
            if (p.faults >= 4) OffForGood(p);
            if (p.faults >= 4) OverlayNotice("Part of the co-op stopped working. Restart BioShock when you can.");
        }
    }
}

void AfterFrame(void* engine)
{
#ifdef BSCOOP_VIEWTEST
    TestBot(engine);
#endif
    static bool asked = false;
    if (!asked) {
        asked = true;
        if (!CameraHook(reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr))))
            Log("camera: not where expected; no names above heads this run");
    }
    MenuOnFrame();
    WorldOnFrame(engine, !GhostShown() && LevelRuns());  // a save made on the "press a key" screen would cover it
    static LONGLONG before = 0, rate = 0;
    LARGE_INTEGER t;
    if (!rate) QueryPerformanceFrequency(&t), rate = t.QuadPart;
    QueryPerformanceCounter(&t);
    float seconds = before ? static_cast<float>(t.QuadPart - before) / rate : 0;
    before = t.QuadPart;
    ShareFrame(seconds < 0.25f ? seconds : 0.25f);
}

bool SameMap(const char* a, const char* b)
{
    const char* dot = strchr(a, '.');
    return dot && strncmp(a, b, dot - a + 1) == 0;
}

bool g_bringing = false;     // host: a save was loaded, and the friend is not in it yet
uint64_t g_sentAt = 0;       // host: the friend was sent this level, and has not been seen leaving their old one yet
bool g_sameStart = false;    // both start the same new game, each by themselves
bool g_keyPressed = false;   // this player pressed a key on the loading screen; the friend is told
bool g_startsAlong = false;  // host: the friend is starting the same new game right now

// Host: gives a friend this world when they join, and again if a level change
// leaves them behind.
void ShareWorld(uint64_t now, bool inLevel, const PlayerState& local)
{
    static uint64_t sharedWith = 0, sharedAt = 0, connectedAt = 0, mapSince = 0;
    static char map[96];
    static bool saving = false, sending = false, had = false;
    bool& bringing = g_bringing;
    static bool again = false;     // the copy on its way is from before that
    static int misses = 0;
    if (WorldHostLoaded() && (sharedWith || saving || sending)) {
        Log("world: you loaded a save; bringing %s along", g_session.FriendName().c_str());
        sharedWith = sharedAt = 0;
        again = saving || sending;
        bringing = g_session.Connected();
        mapSince = now;
        misses = 0;
    }
    static char leaving[96];       // on the way out of this level: no copy of it any more
    static uint64_t leavingAt = 0;
    if (g_hostLeaves.exchange(false) && g_session.Connected() && inLevel && (sharedWith || saving || sending)) {
        Log("travel: bringing %s along", g_session.FriendName().c_str());
        strcpy_s(leaving, local.path);
        leavingAt = now;
        sharedWith = sharedAt = 0;
        again = saving || sending;
        bringing = true;
        misses = 0;
    }
    if (leaving[0] && inLevel) {
        const bool still = SameMap(local.path, leaving);
        if (!still) leaving[0] = 0;
        else if (now - leavingAt > 20000) {
            Log("travel: still here; the friend stays, too");
            leaving[0] = 0;
            bringing = false;
            sharedWith = g_session.Peer();
            sharedAt = now;
        }
    }
    if (g_startsAlong) {  // nothing to send: both start from the same beginning
        g_startsAlong = false;
        sharedWith = g_session.Peer();
        sharedAt = mapSince = now;
    }
    if (!g_session.Connected() || misses >= 3) bringing = false;
    if (bringing) g_session.SetNotice(HostNotice::LoadingSave);
    else if (!inLevel) g_session.SetNotice(HostNotice::NotInLevel);
    else if (misses >= 3 || !g_canJoin) g_session.SetNotice(HostNotice::CannotSave);
    else g_session.SetNotice(saving ? HostNotice::Saving : SaveAllowed() ? HostNotice::None : HostNotice::Busy);
    if (!inLevel) map[0] = 0;
    else if (!SameMap(local.path, map)) strcpy_s(map, local.path), mapSince = now;
    if (!g_session.Connected()) {
        had = saving = sending = again = false;
        return;
    }
    if (!had) {
        had = true;
        connectedAt = now;
        misses = 0;
        if (!g_session.FriendInside()) sharedWith = sharedAt = 0;  // they chose to join, rather than reconnected
    }
    if (saving) {
        std::vector<uint8_t> bytes;
        WorldStep step = WorldSaved(now, bytes);
        if (step == WorldStep::Waiting) return;
        saving = false;
        sharedAt = now;
        if (again) {
            again = false;
            sharedAt = 0;
            return;
        }
        if (step == WorldStep::Done) {
            Log("world: sending %u KB to %s", static_cast<unsigned>(bytes.size() / 1024), g_session.FriendName().c_str());
            sending = g_session.SendWorld(std::move(bytes));
            misses = 0;
        } else {
            ++misses;
            Log("world: the game did not produce a save; trying again in a moment");
        }
        return;
    }
    if (sending) {
        if (g_session.WorldArrived()) {
            Log("world: %s has it", g_session.FriendName().c_str());
            sending = false;
            sharedWith = again ? 0 : g_session.Peer();
            sharedAt = again ? 0 : now;
            if (!again) bringing = false, g_sentAt = now;
            again = false;
        } else if (g_session.WorldPercent() < 0) {
            sending = again = false;
        }
        return;
    }
    if (!inLevel || leaving[0] || now - mapSince < 4000 || now - connectedAt < 1500) return;
    if (sharedAt && now - sharedAt < 10000 && sharedWith != g_session.Peer()) return;  // it just failed
    const bool seen = g_session.HasFriendState() && now - g_session.FriendSeenAt() < 3000;
    const bool here = seen && SameMap(g_session.FriendState().path, local.path);
    if (sharedWith == g_session.Peer()) {
        // Somebody who is loading sends nothing. A bulkhead only takes along the one who
        // used it, so a friend still walking about in the old level is fetched at once.
        static uint64_t behindAt = 0;
        if (here || !seen) behindAt = 0;
        else if (!behindAt) behindAt = now;
        const bool behind = behindAt && now - behindAt > 2000 && now - sharedAt > 15000;
        if (here || (!behind && (now - mapSince < 45000 || now - sharedAt < 90000))) return;
        static uint64_t said = 0;
        if (now - said > 20000) said = now, Log("world: %s is not in this level; bringing them here", g_session.FriendName().c_str());
    }
    if (misses >= 3 || !g_canJoin || DownedLife()) return;
    // During a scene the pause menu's Save is greyed out, but the game's own
    // autosave shows a save made then works: the friend gets the same scene and
    // plays it alongside. A short block passes by itself, so wait a little first.
    static uint64_t blockedAt = 0;
    bool allowed = SaveAllowed();
    if (allowed) blockedAt = 0;
    else if (!blockedAt) blockedAt = now;
    if (!allowed && (now - blockedAt < 3000 || !PlayerAlive())) return;
    blockedAt = 0;
    StoryMark();
    FindsMark();
    WorldAskSave(!allowed);
    saving = true;
}

// Both start a level at the same moment: whoever is there first stands still until the
// other is in as well, past the loading screen. Or one of them plays a scene, or a
// ride, that the other only gets to see later.
void StartTogether(uint64_t now, uint32_t player, const PlayerState& me, const PlayerState* friendHere)
{
    static uint32_t of = 0;
    static uint64_t since = 0, saidAt = 0;
    static bool waiting = false, with = false, keyDone = false;
    static uint64_t keySince = 0;
    const bool was = with;
    with = g_session.Connected() && (g_wire.IsHost() || WorldIsHosts());  // also straight from the lobby
    if (player && player != of) {
        of = player;
        since = now;
        saidAt = 0;
        waiting = with && (was || g_sameStart);
        keyDone = g_keyPressed = false;
        keySince = 0;
    }
    if (!with) g_sameStart = false;
    // The "press a key" screen: the first press counts for both, once both are there.
    // Not with a friend who still has to be sent this level: it has to run first.
    if ((me.paused != kKeyScreen && me.paused != kKeyPressed) || keyDone || !waiting || !(friendHere || g_sameStart)) {
        OverlayHoldKeys(false);
    } else {
        if (!keySince) keySince = now;
        OverlayHoldKeys(true);
        const bool pressed = g_keyPressed = OverlayKeyTried();
        const bool there = friendHere && friendHere->paused != kLoading;
        if ((there && (pressed || friendHere->paused != kKeyScreen)) || (pressed && now - keySince > 60000)) {
            keyDone = g_keyPressed = true;
            OverlayHoldKeys(false);
            OverlayPressKey();
            if (saidAt) saidAt = 0, OverlayNotice("");
            Log("start: past the loading screen %s, after %.1f s", there ? "together" : "alone", (now - keySince) / 1000.0);
        } else if (pressed && now - saidAt > 5000) {
            saidAt = now, OverlayNotice(("Waiting for " + g_session.FriendName() + "...").c_str());
        }
    }
    if (!waiting || !player) return;
    // Not before the level's first moments have passed: a copy of it cannot be made
    // until then, and the friend may need one.
    // Nor during the opening film, which both see at the same time by now.
    if ((!LevelRuns() && !PauseHeld()) || me.paused == kInMenu) {
        since = now;
        PauseHold(false);
        return;
    }
    // They may still be walking about in their old copy of this very level.
    if (g_sentAt && (now - g_session.FriendSeenAt() > 700 || (friendHere && friendHere->paused == kLoading) || now - g_sentAt > 30000)) g_sentAt = 0;
    const bool here = friendHere && !g_bringing && !g_sentAt && now - g_session.FriendSeenAt() < 700;
    // Whatever still moves on their side; their copy of the level alone can take minutes.
    const int percent = g_session.WorldPercent();
    const int step = ((friendHere ? 1 + friendHere->paused : 0) * 4 + (g_bringing ? 2 : 0) + (g_sentAt ? 1 : 0)) * 128 + percent + 1;
    static ArrivalWait patience;
    // Just before the "press a key" screen comes up, a level counts as running.
    static uint64_t playsSince = 0;
    if (!here || friendHere->paused) playsSince = 0;
    else if (!playsSince) playsSince = now;
    const bool plays = playsSince && now - playsSince > 900;
    const bool over = !with || plays || patience.Over(now, since, here && !g_sameStart, step);
    if (!over && now - since > 1500 && now - saidAt > (percent < 0 ? 5000u : 1000u)) {
        saidAt = now;
        OverlayNotice(("Waiting for " + g_session.FriendName() + (percent < 0 ? "..." : "... " + std::to_string(percent) + "%")).c_str());
    }
    if (over) {
        waiting = g_sameStart = false;
        playsSince = 0;
        Log("start: %s, after %.1f s", plays ? "both are in the level" : "not waiting any longer", (now - since) / 1000.0);
        if (saidAt) OverlayNotice("");
    }
    PauseHold(!over);
}

// ---- the lobby, and the friend list ----

bool g_lobbyOpen = false, g_saved = false, g_lobbySaved = false, g_friendsOpen = false;
std::set<uint64_t> g_invited;
bool g_goFresh = false;      // friend: started it

// 'N' and a difficulty: the host starts a new game. 'N' and 255: the friend does, too.
// A friend who cannot (they are not on the start screen) gets a copy of it later instead.
bool LobbyHear(const std::vector<uint8_t>& note, JoinFlow::Phase phase)
{
    if (note.empty() || note[0] != 'N') return false;
    if (note.size() != 2) return true;
    if (g_wire.IsHost()) {
        g_startsAlong = g_sameStart = note[1] == 255;
        Log("lobby: %s starts the new game together with you", g_session.FriendName().c_str());
    } else if (note[1] < 4 && phase == JoinFlow::Waiting && WorldMenuReady() && WorldAskFresh()) {
        Log("lobby: the host starts a new game, difficulty %d; so do you", note[1]);
        MenuFresh(note[1]);
        g_session.SendNote({'N', 255}, true);
        g_goFresh = g_sameStart = true;
    } else {
        Log("lobby: the host starts a new game; a copy of it will follow (%s, start screen %s)", JoinFlow::Name(phase), WorldMenuReady() ? "up" : "not up");
    }
    return true;
}

// Each picture is fetched once. Steam may need a moment to have it.
void ShowPicture(uint64_t user)
{
    static std::map<uint64_t, int> tries;  // -1: done
    static std::map<uint64_t, uint64_t> next;
    int& n = tries[user];
    uint64_t now = GetTickCount64();
    if (!user || g_local || n < 0 || n > 10 || now < next[user]) return;
    int w = 0, h = 0;
    std::vector<uint32_t> px;
    if (g_link.Picture(user, w, h, px)) OverlaySetPicture(user, w, h, std::move(px)), n = -1;
    else ++n, next[user] = now + 1500;
}

void ShowLobby(uint64_t now, bool waiting)  // waiting: this player is the friend, in the host's lobby
{
    const bool host = g_wire.IsHost();
    if (host) {
        int level = MenuNewGame();
        if (level >= 0 && g_session.Connected() && !g_session.FriendInside()) {
            Log("lobby: new game, difficulty %d; telling %s", level, g_session.FriendName().c_str());
            g_session.SendNote({'N', static_cast<uint8_t>(level)}, true);
        }
    } else {
        g_lobbyOpen = false;
        MenuNewGame();
    }
    LobbyScreen s;
    s.show = host ? g_lobbyOpen : waiting;
    if (s.show) {
        s.host = host;
        s.saved = g_lobbySaved;
        s.me = g_wire.SelfName(), s.meId = g_wire.SelfId();
        s.friendIn = g_session.Connected();
        s.friendName = g_session.FriendName(), s.friendId = g_session.Peer();
        ShowPicture(s.meId);
        if (s.friendIn) ShowPicture(s.friendId);
        if (!host) {
            s.line = "Waiting for " + s.friendName + " to start the game...";
        } else {
            s.password = Password(L"hostpassword");
            if (s.friendIn) s.line = "Choose how to start. You go in together.";
            else if (g_wire.Where() == Link::Way::InLobby || g_local) s.line = "Invite a friend, or tell them the password.";
            else if (g_wire.Active()) s.line = "Opening the lobby...";
            else s.line = std::string(Explain(g_wire.fail == Fail::None ? Fail::Steam : g_wire.fail).title) + ". Leave the lobby and try again.";
        }
    }
    OverlaySetLobby(s);

    if (g_friendsOpen && (g_session.Connected() || !host)) g_friendsOpen = false;
    static std::vector<SteamFriend> all;
    static uint64_t nextLook = 0;
    static bool was = false;
    if (g_friendsOpen && (!was || now >= nextLook)) {
        nextLook = now + 2000;
        all = g_link.Friends();
#ifdef BSCOOP_VIEWTEST
        if (g_local) for (int i = 0; i < 12; ++i) all.push_back({900ull + i, "Test Friend " + std::to_string(i + 1), 4 - i / 3});
#endif
    }
    FriendsScreen f;
    f.show = g_friendsOpen;
    if (g_friendsOpen) {
        for (const SteamFriend& one : all) f.rows.push_back({one.id, one.name, one.state, g_invited.count(one.id) != 0});
        if (!g_wire.Active()) f.note = "Steam is not available. Check that it is running and online.";
        int asked = 0;
        for (const SteamFriend& one : all) if (asked++ < 400) ShowPicture(one.id);
    }
    if (g_friendsOpen || was) OverlaySetFriends(f);
    was = g_friendsOpen;
}

// Friend: everything from pressing JOIN to standing in the host's level.
JoinFlow g_join;

std::atomic<uint64_t> g_following{0};  // since when: the host is loading a save, and this player goes along
std::atomic<bool> g_dropWorld{false};   // cancelled: forget what was downloaded

// The friend is in, and the host has not started yet.
std::atomic<bool> g_unpacking{false};    // the host's world is being loaded: what is carried in it is not this player's yet
bool InLobbyNow(bool inLevel)
{
    return !g_wire.IsHost() && g_join.phase == JoinFlow::Waiting && g_join.notice == HostNotice::NotInLevel && !inLevel && OverlayStyled();
}

void ShowJoin(bool inLevel = false)
{
    JoinScreen screen;
    bool failed = g_join.phase == JoinFlow::Failed;
    screen.show = (g_join.Busy() && !InLobbyNow(inLevel)) || failed;
    if (g_following && g_join.phase == JoinFlow::Joined) {
        int percent = g_session.WorldPercent();
        bool reading = WorldLoading() == LoadStep::Asked || WorldLoading() == LoadStep::Reading;
        screen.show = true;
        screen.blocking = !reading;
        std::string to;
        if (GetTickCount64() - g_travelToAt < 300000) { std::lock_guard<std::mutex> hold(g_travelLock); to = g_travelTo; }
        screen.title = to.empty() ? "Loading a save" : "Travelling together";
        screen.line = reading ? "Joining " + g_join.host + "..."
                    : percent >= 0 ? (to.empty() ? "Getting the save from " : "Getting the level from ") + g_join.host + "...  " + std::to_string(percent) + "%"
                    : to.empty() ? g_join.host + " is loading a save. You are going along."
                                 : std::string("You are both going to ") + TravelPlace(to) + ".";
        screen.percent = percent;
        screen.button = "LEAVE";
        screen.note = "To leave co-op, press LEAVE, or Esc twice.";
        OverlaySetJoin(screen);
        return;
    }
    screen.error = failed;
    // The intro and the game's own loading screen want the keys themselves.
    screen.blocking = failed || (g_join.phase != JoinFlow::Loading && (WorldMenuReady() || inLevel));
    screen.title = failed ? Explain(g_join.why).title : g_join.host.empty() ? "Joining friend" : "Joining " + g_join.host;
    screen.line = g_join.Line();
    if (failed) screen.note = g_join.Code() + "   (details are in bscoop.log)";
    screen.percent = g_join.phase == JoinFlow::Receiving ? g_join.percent : -1;
    screen.button = failed ? "OK" : "CANCEL";
    OverlaySetJoin(screen);
}

void EnterWorld(uint64_t now, bool inLevel)
{
    static uint32_t before = 0;
    static bool waiting = false, loading = false, wasOn = false;
    static uint64_t loadingSince = 0; static uint64_t readAt = 0; static bool late = false;
    static std::vector<uint8_t> bytes;
    static bool fresh = false;  // it is a new game, started together

    if (g_dropWorld.exchange(false) || g_join.attempt != g_wire.attempt) {
        waiting = loading = false;
        bytes.clear();
        g_session.SetInside(false);
    }
    Fail fail = g_session.Why() != Fail::None ? g_session.Why() : g_wire.fail;
    if (g_session.TakeWorld(bytes)) {
        waiting = true;
        Log("world: got %u KB from the host", static_cast<unsigned>(bytes.size() / 1024));
        if (g_join.phase == JoinFlow::Joined && !g_following) OverlayNotice("Catching up with your friend...");
    }
    if (g_goFresh) {
        g_goFresh = waiting = false;
        loading = fresh = true;
        loadingSince = now;
        before = 0;
    }
    if (waiting && fail == Fail::None && (inLevel || WorldMenuReady())) {
        waiting = fresh = false;
        before = inLevel ? PlayerObject() : 0;
        if (!g_canJoin) fail = Fail::GameBuild;
        else if (!WorldBackUp()) fail = Fail::Backup;
        else if (!WorldAskLoad(std::move(bytes))) fail = Fail::Damaged;
        else loading = true, loadingSince = now;
        bytes.clear();
    }
    bool arrived = false;
    if (loading) {
        LoadStep step = WorldLoading();
        if (step == LoadStep::Failed) fail = Fail::Load;
        if (step != LoadStep::Read) readAt = 0;
        else if (!readAt) readAt = now;
        // The new player can be where the old one was in memory.
        arrived = step == LoadStep::Read && inLevel && WorldIsHosts() && (PlayerObject() != before || now - readAt > 4000) &&
                  now - loadingSince > 2000;
        if (arrived) {
            late = false;
            FindsMark(true);
            std::lock_guard<std::mutex> hold(g_travelLock);
            PlayerState in = {};
            const bool trip = g_travelToAt && now - g_travelToAt < 300000 && ReadPlayer(in) && TravelIsIn(g_travelTo, in.path);
            BagArrived(fresh, trip);
            g_travelTo.clear();
            g_travelToAt = 0;
            g_travelAskedAt = 0;
        }
        if (arrived && g_join.phase == JoinFlow::Joined) {  // brought along later, not joining
            loading = false;
            if (g_following) Log("world: with the host in their save, after %.1f s", (now - g_following) / 1000.0);
            g_following = 0;
        }
    }
    // Given up on, by a lost line, but the game went on and read it after all.
    if (late && !loading) {
        const LoadStep step = WorldLoading();
        if (step == LoadStep::Failed) late = false;
        else if (step == LoadStep::Read && inLevel && WorldIsHosts() && g_join.phase == JoinFlow::Joined && (!readAt ? (readAt = now, false) : now - readAt > 4000)) {
            std::lock_guard<std::mutex> hold(g_travelLock);
            PlayerState in = {};
            BagArrived(false, g_travelToAt && now - g_travelToAt < 300000 && ReadPlayer(in) && TravelIsIn(g_travelTo, in.path));
            g_travelTo.clear(), g_travelToAt = 0, g_travelAskedAt = 0;
            late = false;
            Log("world: in the host's save after all");
        }
    }
    bool with = g_join.phase == JoinFlow::Joined && g_session.Connected();
    WorldVisiting(with && WorldIsHosts());
    MenuSetGuest(with && WorldIsHosts());
    if (with && !g_following && !arrived && g_session.Notice() == HostNotice::LoadingSave) {
        g_following = now;
        Log("world: the host is loading a save; going along");
    } else if (g_following) {
        bool idle = !waiting && !loading && g_session.WorldPercent() < 0 && g_session.Notice() != HostNotice::LoadingSave;
        if (!with || fail != Fail::None || (idle && now - g_following > 5000) || now - g_following > 240000) {
            Log("world: no longer going along with the host's save");
            if (with) OverlayNotice("The host's save did not reach you. Leave and join again.");
            g_following = 0;
            late = loading, readAt = 0;
            loading = false;
        }
    }

    JoinInput in;
    in.attempt = g_wire.attempt;
    in.searching = g_wire.Where() == Link::Way::Searching;
    in.entering = g_wire.Where() == Link::Way::Entering;
    in.inLobby = g_wire.Where() == Link::Way::InLobby;
    in.connected = g_session.Connected();
    in.percent = g_session.WorldPercent();
    in.notice = g_session.Notice();
    in.loadWaiting = waiting;
    in.loading = loading;
    in.arrived = arrived;
    in.fail = fail;
    in.detail = g_wire.failDetail;
    in.host = g_session.FriendName();
    if (g_join.Step(now, in)) {
        Log("join: %s after %.1f s", JoinFlow::Name(g_join.phase), (now - g_join.began) / 1000.0);
        if (g_join.phase == JoinFlow::Joined) {
            loading = false;
            g_session.SetInside(true);
            g_stepAside = true;
            OverlayNotice(("You joined " + g_join.host).c_str());
        } else if (g_join.phase == JoinFlow::Failed) {
            waiting = loading = false;
            Log("join: FAILED, %s (%s) while %s", Explain(g_join.why).title, g_join.Code().c_str(),
                JoinFlow::Name(g_join.failedIn));
            Log("join: lobby %s, connected %s, received %d%%, host notice %d, load step %d, in a level %s, menu seen %s, "
                "save guard %s", in.inLobby ? "yes" : "no", in.connected ? "yes" : "no", g_join.percent,
                static_cast<int>(in.notice), static_cast<int>(WorldLoading()), inLevel ? "yes" : "no",
                WorldMenuReady() ? "yes" : "no", g_canJoin ? "on" : "OFF");
            if (!g_local) g_session.Stop();
        }
    }
    g_unpacking = loading;
    ShowJoin(inLevel);

    // Once playing, the host's level belongs to this session: say when it ends.
    bool on = g_join.phase == JoinFlow::Joined && g_session.Connected();
    if (wasOn && !on && g_join.phase == JoinFlow::Joined) {
        bool left = g_session.Why() == Fail::HostLeft || g_wire.fail == Fail::HostLeft;
        OverlayNotice(left ? "Your friend stopped hosting. Your own saves were not changed."
                           : "Lost contact with your friend. Trying again...");
    }
    if (!wasOn && on && !arrived) OverlayNotice(("Back with " + g_join.host).c_str());
    wasOn = on;
    // Back at the main menu, or playing a save of their own: no longer with the host.
    if (on && !WorldIsHosts() && WorldLoading() == LoadStep::Read) {
        Log("co-op: left the host's world");
        OverlayNotice("You left your friend's game.");
        g_session.Stop();
        g_join.phase = JoinFlow::Idle;
        wasOn = false;
    }
}

}  // namespace

// The parts that listen to the game. They go in as soon as the game is running:
// with the intros skipped its main menu is up, and has said so, in 4 seconds.
void CoopWatch(const wchar_t* iniPath)
{
    wcscpy_s(g_ini, iniPath);
    WorldEngine engine;
    auto image = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    bool known = engine.Load(image);
    std::wstring beside = g_ini;
    beside.resize(beside.find_last_of(L"\\/") + 1);
    std::wstring saves = WorldSaveFolder();
    Log("world: saves are in %ls", saves.c_str());
    WorldInit(engine, saves.c_str(), (beside + L"bscoop-saves").c_str());
    BagFolder((beside + L"bscoop-friends").c_str());
    g_canJoin = known && WorldGuard(image);
#ifdef BSCOOP_VIEWTEST
    if (g_local) TestBotStart();
#endif
    if (!ScriptLoad(image)) Log("shared level: this game build is not the one the mod knows");
    if (!PauseHook(image)) Log("pause: not where expected; each game will pause on its own");
    Log(g_canJoin ? "world: save guard ready" : "world: the game's save code is not where expected; joining a level is off");
}

bool TravelBegins(uint32_t function, uint32_t level, uint32_t locals)
{
    if (function != g_travelFn || !g_travelWith) return false;
    struct { uint32_t text; int count, room; } way = {}, next = {};
    wchar_t wide[104] = {};
    if (!Peek(&way, locals, sizeof way) || way.count < 2 || way.count > 100 || !Peek(wide, way.text, way.count * 2)) return false;
    std::string to;
    for (const wchar_t* c = wide; *c; ++c) to += *c < 128 ? static_cast<char>(*c) : '!';
    char here[128] = "";
    PathText(PlayerObject(), here, sizeof here);
    if (TravelMap(to).empty() || here[0] == '0') return false;  // the opening: each rides down in their own game
    const uint64_t now = GetTickCount64();
    if (g_travelHost) {
        if (Peek(&next, level + g_t[tNext].at, sizeof next) && next.count > 1) return false;  // already leaving
        std::lock_guard<std::mutex> hold(g_travelLock);
        // Only just arrived there: that is the same lever once more, from the other game.
        if (TravelIsIn(TravelMap(to), here) && !_stricmp(TravelMap(to).c_str(), g_travelTold.c_str()) && now - g_travelToldAt < 60000) {
            Log("travel: you are in %s already; not going again", TravelMap(to).c_str());
            return true;
        }
        g_travelTell = to;
        g_travelTold = TravelMap(to);
        g_travelToldAt = now;
        Log("travel: you go to %s; telling your friend", to.c_str());
        g_hostLeaves = true;
        return false;
    }
    if (now - g_travelAskedAt < 8000 || now - g_travelToAt < 60000) return true;  // once is enough
    g_travelAskedAt = now;
    Log("travel: you go to %s; asking the host to take both", to.c_str());
    std::lock_guard<std::mutex> hold(g_travelLock);
    g_travelAsk = to;
    return true;
}

static void BeforeSave()
{
    GhostStepOut();
    ThingsBeforeSave();
    FoesBeforeSave();
    FlightBeforeSave();
    PropsBeforeSave();
    DownedBeforeSave();
}

bool CoopInit()
{
    static bool looked = false, done = false;
    if (done) return true;
    if (!looked) {
        looked = true;
        OverlaySetTagSource(TagNow);
        g_testBody = GetPrivateProfileIntW(L"test", L"body", 0, g_ini) != 0;
        WorldBeforeSave(BeforeSave);
        GhostAfterFrame(AfterFrame);
        if (!GhostHookTick(reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr))))
            Log("body: the game's frame step is not where expected; no body this run");
    }
    if (!Ready()) return false;  // a slow PC may not have Steam going yet
    done = true;
#ifdef BSCOOP_VIEWTEST
    if (g_local) {
        Log("co-op: local test, as the %s", g_localRole.c_str());
        g_session.Start("local");
        wchar_t start[128] = {};
        GetEnvironmentVariableW(L"BSCOOP_LOAD", start, 128);
        g_testLobby = wcscmp(start, L"lobby") == 0;  // stays at the menu
        WorldTestMode(start);
        return true;
    }
#endif
    g_session.Start(Password());
    // Steam starts a closed game with this when an invite is accepted.
    if (const wchar_t* arg = wcsstr(GetCommandLineW(), L"+connect_lobby ")) {
        uint64_t lobby = _wcstoui64(arg + 15, nullptr, 10);
        if (lobby) g_link.JoinLobby(lobby);
    }
    return true;
}

void CoopCommand(const char* what)
{
    auto is = [&](const char* word) { return strcmp(what, word) == 0; };
    if (is("saved")) {
        g_saved = true;
        return;
    }
    if (is("newgame") || is("continue") || is("loadgame")) {
        Log("lobby: %s", what);
        g_lobbyOpen = false;
        MenuGo(is("newgame") ? "new" : is("continue") ? "continue" : "load");
        return;
    }
    if (strncmp(what, "password:", 9) == 0) {  // typed in the lobby
        const std::string password = what + 9;
        if (password.empty() || !g_wire.IsHost() || g_session.Connected()) return;
        WritePrivateProfileStringW(L"coop", L"hostpassword", std::wstring(password.begin(), password.end()).c_str(), g_ini);
        Log("lobby: a new password");
        if (g_local) return;
        const std::string tag = DeriveFromPassword(password, "lobby-tag");
        if (tag.empty()) return;
        g_session.SetPassword(password);
        g_link.Retag(tag);
        return;
    }
    if (is("closefriends")) {
        g_friendsOpen = false;
        return;
    }
    if (strncmp(what, "invite:", 7) == 0) {
        uint64_t user = _strtoui64(what + 7, nullptr, 10);
        if (g_invited.count(user)) return;  // once is enough
        if (g_local || g_link.InviteOne(user)) g_invited.insert(user), OverlayNotice("Invite sent.");
        else OverlayNotice("Steam did not send the invite. Try again in a moment.");
        return;
    }
    if (is("leavelobby")) {
        g_lobbyOpen = g_friendsOpen = false;
        g_invited.clear();
        if (g_wire.IsHost()) {
            Log("lobby: closed");
            if (!g_local) g_session.Stop();
            return;
        }
        what = "cancel";
    }
    if (strcmp(what, "cancel") == 0 || strcmp(what, "dismiss") == 0) {
        if (g_following.exchange(0)) {
            Log("co-op: left while the host was loading a save");
            g_dropWorld = true;
            g_session.Stop();
            OverlayNotice("You left your friend's game.");
        }
        if (g_join.Busy()) {
            Log("join: cancelled while %s", JoinFlow::Name(g_join.phase));
            g_dropWorld = true;
            g_session.Stop();
        }
        g_join.phase = JoinFlow::Idle;
        return;
    }
    if (!CoopInit()) {
        if (strcmp(what, "leave") != 0) {
            g_join.End(GetTickCount64(), Fail::Steam, 0);
            ShowJoin();
        }
        return;
    }
    // From the start screen, hosting opens the lobby.
    const bool lobby = strcmp(what, "host") == 0 && MenuStartScreen();
    if (lobby) {
        g_lobbySaved = g_saved;
        g_saved = false;
        g_invited.clear();
        g_lobbyOpen = OverlayStyled();
        if (!g_lobbyOpen) MenuGo(g_lobbySaved ? "continue" : "new");  // it could not be shown
        if (!g_local && g_link.Active() && g_link.IsHost()) return;    // back in the one that is open
    }
    // The entry does what it says, also when the friend came or left with the menu up.
    if (strcmp(what, "invite") == 0 && MenuSaysMate() != g_session.Connected()) {
        OverlayNotice(g_session.Connected() ? "Your friend is here now. Open the menu again to go to them." : "Your friend has left. Open the menu again to invite them.");
        return;
    }
    if (strcmp(what, "invite") == 0 && g_session.Connected()) {  // the entry says GO TO FRIEND then
        PlayerState me = {};
        const bool here = g_kinHere && PlayerNow(me);
        if (here && LifeDown(DownedLife())) OverlayNotice("You are down. Your friend has to come to you.");
        else if (here && DownedLife() == kLifeWatching) OverlayNotice("You are out. Your friend has to bring you back at a Vita-Chamber.");
        else if (here && g_session.FriendState().life == kLifeWatching) OverlayNotice("Your friend is out. Bring them back at a Vita-Chamber.");
        else if (here) g_goTo = GetTickCount64(), OverlayNotice("Close the menu and you will be next to your friend.");
        else OverlayNotice("Your friend is in another place.");
        return;
    }
    if (strcmp(what, "invite") == 0 && !g_local && g_link.Active() && !g_link.IsHost()) {
        OverlayNotice("Only the host can invite.");
        return;
    }
    if (strcmp(what, "invite") == 0 && OverlayStyled()) {
        if (!g_local && !g_link.Active()) CoopCommand("host");  // inviting starts the session
        g_friendsOpen = true;
        return;
    }
    if (g_local) return;
    if (strcmp(what, "leave") == 0) {
        g_session.Stop();
        Log("co-op: left");
        return;
    }
    if (strcmp(what, "invite") == 0 || strcmp(what, "steam") == 0) {  // Steam's own popup
        if (!g_link.Active()) CoopCommand("host");  // inviting starts the session
        g_link.Invite();
        // Steam's popup is part of its in-game overlay, which is only there when
        // Steam started the game and the overlay is switched on.
        bool overlay = GetModuleHandleW(L"gameoverlayrenderer.dll") != nullptr;
        Log("co-op: invite asked for; Steam's overlay is %s", !overlay ? "not in this game" : OverlaySteamAwake() ? "awake" : "still waking");
        if (!overlay) OverlayNotice("Steam's popup needs the Steam overlay. Turn it on and start BioShock from Steam.");
        else if (!OverlaySteamAwake()) OverlayNotice("Steam's friend list will open in a few seconds.");
        return;
    }
    bool host = strcmp(what, "host") == 0;
    std::string password = Password(host ? L"hostpassword" : L"password");
    if (password.empty() && host) password = MakePassword();
    if (password.empty()) {
        Log("co-op: put the host's password in bscoop.ini first");
        return;
    }
    g_session.Stop();
    g_session.Start(password);
    std::string tag = DeriveFromPassword(password, "lobby-tag");
    if (tag.empty()) {
        Log("co-op: could not prepare the password");
        return;
    }
    if (host) g_link.Host(tag);
    else g_link.Join(tag);
}

void CoopTick()
{
    if (!g_ready) return;
#ifdef BSCOOP_VIEWTEST
    if (g_local && g_wire.IsHost()) {
        static bool asked = false;
        if (!asked && WorldMenuReady() && !g_testLobby) asked = true, WorldTestLoad();
    }
#endif
    static PlayerState local;
    static ULONGLONG lastReport = 0;
    bool solo = g_testBody && !g_session.Connected() && g_wire.Active() && g_wire.IsHost() && !g_local;
    bool inLevel = (g_session.Connected() || solo) && ReadPlayer(local);
    if (g_keyPressed && local.paused == kKeyScreen) local.paused = kKeyPressed;
    local.life = DownedLife();
    if (inLevel) DownedPlace(local.location);  // the body is with the friend, for the enemies' sake
    // Hands put away while down still hold the weapon, for the friend to see.
    static uint8_t carried = kNoWeapon;
    static ULONGLONG carriedAt = 0;
    if (local.life) carriedAt = GetTickCount64();
    if (LifeDown(local.life) || (!local.weapon && GetTickCount64() - carriedAt < 1500)) local.weapon = carried;
    else carried = local.weapon;
    // The scene with the needle takes the hands and the view away; the friend sees it done.
    if (inLevel && !local.life && BossNeedle()) {
        const float seat[2] = {16, 1};  // his machine never moves
        local.weapon = kNeedle;
        local.rotation[0] = 0;
        local.rotation[1] = static_cast<int>(std::atan2(seat[1] - local.location[1], seat[0] - local.location[0]) * 10430.378f);
    }
#ifdef BSCOOP_VIEWTEST
    // For a host whose window is not in front; a file says when it is paused.
    static const bool byFile = GetEnvironmentVariableW(L"BSCOOP_SHOW", nullptr, 0) != 0;
    if (byFile && g_local && g_wire.IsHost()) local.paused = GetFileAttributesW(L"bscoop-testpause") != INVALID_FILE_ATTRIBUTES;
#endif
    ULONGLONG now = GetTickCount64();
    // A friend counts as being in the level only once it is the host's.
    bool together = g_wire.IsHost() || g_join.phase == JoinFlow::Joined;
    DownedHolding(inLevel ? local.weapon : 0);
    g_session.Tick(now, inLevel && together && g_session.Connected() ? &local : nullptr);

    MenuSetMate(g_session.Connected());  // for the host as much as for the friend
    if (g_wire.IsHost()) ShareWorld(now, inLevel, local);
    else EnterWorld(now, inLevel);
    ShowLobby(now, InLobbyNow(inLevel));
    if (const char* news = WorldNews()) OverlayNotice(news);
    bool visiting = inLevel && !g_unpacking && !g_wire.IsHost() && g_join.phase == JoinFlow::Joined && WorldIsHosts();
    if (const char* news = BagPrepare(now, visiting, g_session.Peer(), local.path)) OverlayNotice(news);

    // The friend's body: the real one if they are in this level, or in the solo
    // test a pretend one following the player.
    static Trail trail;
    static ULONGLONG nextStep = 0, nextPost = 0;
    static const PlayerState* at = nullptr;
    static bool had = false;
    if (now >= nextPost) {
        nextPost = now + 50;
        at = nullptr;
        if (inLevel && solo) {
            {
                static PlayerState shown;
                if (now >= nextStep) {
                    bool rest = now / 1000 % 30 < 5;  // shows PAUSED now and then
                    if (!rest) shown = trail.Step(local, now, PlayerOnGround());
                    // The pretend friend has your health and EVE, and does what you do.
                    shown.health = local.health;
                    shown.eve = local.eve;
                    shown.weapon = local.weapon;
                    shown.rotation[0] = local.rotation[0];
                    shown.paused = rest;
                    shown.action = local.action;
                    shown.actionCount = local.actionCount;
                    shown.stance = local.stance;
                    shown.suit = local.suit;
                    nextStep = now + 50;
                }
                if (trail.ready) at = &shown;
            }
        } else if (inLevel && together && g_session.HasFriendState()) {
            const PlayerState& f = g_session.FriendState();
            if (SameMap(local.path, f.path) && now - g_session.FriendSeenAt() < 5000) at = &f;
#ifdef BSCOOP_VIEWTEST
            static PlayerState act;  // goes through weapons and bodies, to be looked at
            static ULONGLONG from = 0;
            static const bool show = GetEnvironmentVariableW(L"BSCOOP_SHOW", nullptr, 0) != 0;
            if (at && show && !g_wire.IsHost()) {
                if (!from && GhostShown()) from = now;
                int phase = from ? static_cast<int>((now - from) / 4000) : 0;
                act = f;
                static const uint8_t kShow[][2] = {{kPistol, kReload}, {kPistol, kShoot}, {kShotgun, kShoot}, {kGrenadeLauncher, kShoot},
                                                   {kCrossbow, kShoot}, {kChemThrower, kShoot}, {kMachineGun, kReload}};
                const uint8_t* show = kShow[phase % 7];
                act.weapon = show[0];
                act.action = show[1];
                act.actionCount = static_cast<uint8_t>(!from ? 0 : (now - from) / (show[1] == kShoot ? 150 : 2000));
                static float spot[3];
                static int facing = 0;
                if (!from) {
                    double yaw = local.rotation[1] * 6.2831853 / 65536;
                    spot[0] = local.location[0] + static_cast<float>(cos(yaw) * 190 - sin(yaw) * 110);
                    spot[1] = local.location[1] + static_cast<float>(sin(yaw) * 190 + cos(yaw) * 110);
                    spot[2] = local.location[2];
                    facing = local.rotation[1] + 32768 + 9000;
                }
                memcpy(act.location, spot, sizeof spot);
                act.rotation[0] = 0;
                act.rotation[1] = facing & 0xFFFF;
                static int said = -1;
                if (from && said != phase) Log("test: phase %d", said = phase);
                at = &act;
            }
#endif
        }
        // The host is told when the friend comes and goes.
        static bool here = false;
        if (g_wire.IsHost() && !solo) {
            if (at && !here) here = true, OverlayNotice((g_session.FriendName() + " joined your game.").c_str());
            else if (here && !g_session.Connected()) here = false, OverlayNotice("Your friend left the game.");
        } else {
            here = false;
        }
        bool older = false;
        if (g_session.TakeMisfit(older))
            OverlayNotice(older ? "Your friend could not join: their co-op mod is out of date." : "Your friend could not join: your co-op mod is out of date.");
        // The world stops only when both have paused.
        bool shared = at && !solo && g_session.Connected();
        g_kinHere = shared;
        static uint32_t steppedFor = 0;  // both arrive in one spot after a change of level, too
        if (at && !g_wire.IsHost() && steppedFor != PlayerObject()) steppedFor = PlayerObject(), g_stepAside = true;
        if (at) {
            for (int i = 0; i < 3; ++i) g_kinAt[i] = at->location[i];
            g_kinYaw = at->rotation[1] * 6.2831853f / 65536;
        } else if (g_join.phase == JoinFlow::Joined && g_stepAside) {
            for (auto& v : g_kinAt) v = 1e9f;
        }
        if (!solo) StartTogether(now, PlayerObject(), local, at);
        const bool held = RideOn() && !LifeDown(local.life);
        // A ride goes on in each game by itself, so one player pausing holds it for both.
        bool ride = false;
        if (shared && (held || SceneOn())) {
            float far2 = 0;
            for (int i = 0; i < 3; ++i) far2 += (at->location[i] - local.location[i]) * (at->location[i] - local.location[i]);
            ride = far2 < 3000.0f * 3000.0f && !BossOver();  // the ending is a film, to be seen by both at the same time
        }
        static bool rode = false, waited = false;
        if (ride != rode) rode = ride, Log("scene: %s", ride ? "together; one pausing holds both" : "over");
        const bool waiting = ride && at->paused && !local.paused;
        if (waiting && !waited) OverlayNotice((g_session.FriendName() + " paused. This goes on when they are back.").c_str());
        waited = waiting;
        PauseShare(shared, shared && at->paused, ride);
        FoesPrepare(shared, g_wire.IsHost(), shared ? at->location : nullptr, shared && at->life && at->life != kLifeHelping);
        BossPrepare(shared);
        DownedPrepare(shared, g_wire.IsHost(), shared ? at->location : nullptr, shared ? at->rotation : nullptr, shared ? at->life : 0,
                      shared && at->paused && local.paused);
        ThingsPrepare(shared, g_wire.IsHost());
        CarryPrepare(shared);
        FlightPrepare(shared);
        PropsPrepare(shared);
        FindsPrepare(shared, g_wire.IsHost());
        StoryPrepare(shared, shared ? at->location : nullptr, shared ? at->rotation[1] : 0);
        static int said = -1;
        int state = !shared ? 0 : !local.paused ? 1 : at->paused ? 3 : 2;
        if (state != said) {
            static const char* const kStates[] = {"each game on its own", "you are playing", "you paused, the world keeps going",
                                                  "both paused, the world stops"};
            Log("pause: %s", kStates[said = state]);
        }
        const bool scene = SceneOn() || held;  // the friend would walk into the picture
        SetTag(scene || local.paused || local.life == kLifeWatching || (at && at->life == kLifeWatching) ? nullptr : at, solo ? "TEST FRIEND" : g_session.FriendName(),
               !solo && !at && inLevel && !scene && !local.paused && together && g_session.HasFriendState() && now - g_session.FriendSeenAt() < 5000 &&
               !SameMap(local.path, g_session.FriendState().path));  // not over a menu
        // The friend is out: the way to the chamber they can be brought back at.
        float chamber[3];
        const bool fetch = at && at->life == kLifeWatching && !scene && !local.paused && !local.life && !DownedAtChamber() && DownedChamber(chamber);
        if (fetch) PointAt(chamber);
        static bool wasOut = false;
        const bool out = at && at->life == kLifeWatching;
        if (out && !wasOut && !LifeOut(local.life)) OverlayNotice((g_session.FriendName() + " is out. Follow the arrow to a Vita-Chamber to bring them back.").c_str());
        wasOut = out;
        // Walking right through each other, or both on the floor and one across the
        // other: the friend's body would fill the view, seen from inside.
        static bool inside = false;
        if (at) {
            float dx = at->location[0] - local.location[0], dy = at->location[1] - local.location[1], dz = at->location[2] - local.location[2];
            bool floor = LifeDown(local.life) && LifeDown(at->life);
            float reach = floor ? (inside ? 160.0f : 140.0f) : (at->suit ? 24.0f : 0.0f) + (inside ? 32.0f : 28.0f);  // the suit is wider
            inside = dx * dx + dy * dy < reach * reach && fabsf(dz) < 90;
        }
        // Scenes end with both on the very same spot.
        static ULONGLONG sameSince = 0;
        bool same = at && !solo && !g_wire.IsHost() && fabsf(at->location[0] - local.location[0]) + fabsf(at->location[1] - local.location[1]) < 4;
        if (local.life == kLifeInside || (at && at->life == kLifeInside)) same = false;  // both in one Vita-Chamber
        if (!same) sameSince = 0;
        else if (!sameSince) sameSince = now;
        else if (now - sameSince > 1500 && SaveAllowed()) g_stepAside = true, sameSince = 0;
        bool hide = at && at->life == kLifeWatching;
        if (local.life == kLifeWatching) inside = DownedWatchClose();  // seen from behind their shoulder
        const PlayerState* seen = hide ? nullptr : at;
        if (seen || had) {
            GhostRequest(seen != nullptr, seen, inside || scene);
            had = seen != nullptr;
        }
    }

    HelpSign help;
    help.name = g_session.FriendName().empty() ? "Your friend" : g_session.FriendName();
    if (local.paused) {
    } else if (local.life == kLifeWatching) {
        help.kind = HelpSign::Watching;
        help.chamber = DownedFetched();
        if (at) help.held = InHand(at->weapon, at->plasmid);
    } else if (LifeDown(local.life)) {
        help.kind = local.life > 100 ? HelpSign::Helped : HelpSign::Down;
        help.percent = local.life > 100 ? local.life - 100 : static_cast<int>(local.life * 100 / LifeBook::kBleed);
    } else if (at && DownedMayHelp()) {
        help.kind = HelpSign::Revive;
        help.chamber = DownedAtChamber();
        help.percent = DownedHelpDone();
        static uint64_t readAt = 0;
        static std::string key = "E";
        if (now - readAt > 10000) readAt = now, key = UseKey();
        help.key = key;
    }
    OverlaySetHelp(help);

    if (StoryBrought()) {
        g_stepAside = true;
        OverlayNotice("Your friend moved the story on. You are with them now.");
    }

    // Loading, or alone again: this player's levers are their own.
    if (!inLevel && !g_session.Connected()) g_travelWith = false;
    if (inLevel) TravelPrepare(g_session.Connected() && (g_wire.IsHost() ? g_session.HasFriendState() : g_join.phase == JoinFlow::Joined && WorldIsHosts()), g_wire.IsHost());
    std::vector<uint8_t> note;
    while (g_session.TakeNote(note)) LobbyHear(note, g_join.phase) || TravelHear(now, note, inLevel ? local.path : "") || FoesHear(now, note) || BossHear(now, note) || StoryHear(now, note) || ThingsHear(note) || CarryHear(note) || FlightHear(note) || PropsHear(note) || FindsHear(note);
    if (g_session.Connected()) {
        static const NoteSender send = [](const std::vector<uint8_t>& m, bool reliable) { return g_session.SendNote(m, reliable); };
        TravelTalk();
        FoesTalk(now, send);
        BossTalk(now, send);
        StoryTalk(send);
        ThingsTalk(send);
        CarryTalk(send);
        FlightTalk(send);
        PropsTalk(now, send);
        FindsTalk(send);
    }

    if (g_session.HasFriendState() && now - lastReport >= 1000) {
        const PlayerState& f = g_session.FriendState();
#ifndef BSCOOP_VIEWTEST
        static std::string in;  // for players, once per level is enough
        if (in != f.path)
#endif
            Log("co-op: %s is at %s  %.1f %.1f %.1f", g_session.FriendName().c_str(), f.path, f.location[0],
                f.location[1], f.location[2]);
#ifndef BSCOOP_VIEWTEST
        in = f.path;
#endif
        lastReport = now;
    }
}
