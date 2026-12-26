#include "coop.h"
#include "session.h"
#include "steamlink.h"
#include "locallink.h"
#include "world.h"
#include "ghost.h"
#include "overlay.h"
#include "friendtag.h"
#include "script.h"
#include "shared.h"
#include "downed.h"

#include <bcrypt.h>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <atomic>
#include <mutex>
#include <string>

namespace {

SteamLink g_link;
// Testing two copies on one PC: BSCOOP_LOCAL=host or guest replaces Steam.
LocalLink g_localLink;
const std::string g_localRole = [] {
    char role[16] = {};
    return std::string(GetEnvironmentVariableA("BSCOOP_LOCAL", role, sizeof role) < sizeof role ? role : "");
}();
const bool g_local = g_localRole == "host" || g_localRole == "guest";
Link& g_wire = g_local ? static_cast<Link&>(g_localLink) : g_link;
Session g_session(g_wire);
wchar_t g_ini[MAX_PATH];
bool g_ready = false;
bool g_testBody = false;
bool g_canJoin = false;               // the save guard is in place

std::string Password()
{
    char text[128] = {};
    wchar_t wide[128] = {};
    GetPrivateProfileStringW(L"coop", L"password", L"", wide, 128, g_ini);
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
    return WritePrivateProfileStringW(L"coop", L"password", wide.c_str(), g_ini) ? out : std::string();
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

bool TagNow(FriendTag& out)
{
    {
        std::lock_guard<std::mutex> hold(g_tagLock);
        if (!g_tagOn) return false;
        out = g_tag;
    }
    out.shotCount = GhostShots(out.shots, 32);
    out.seen = g_inSight;
    return GhostHead(out.head) && CameraNow(out.camera);
}

void SetTag(const PlayerState* s, const std::string& name)
{
    std::lock_guard<std::mutex> hold(g_tagLock);
    g_tagOn = s != nullptr;
    if (!s) return;
    g_tag.name = name;
    g_tag.health = s->health;
    g_tag.eve = s->eve;
    g_tag.paused = s->paused != 0;
    g_tag.life = LifeDown(s->life) ? s->life : 0;
}

bool Ready()
{
    if (g_ready) return true;
    if (g_local) {
        g_localLink.Slow(GetPrivateProfileIntW(L"test", L"lag", 0, g_ini), GetPrivateProfileIntW(L"test", L"lost", 0, g_ini));
        return g_ready = g_localLink.Open(g_localRole == "host");
    }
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
std::atomic<float> g_kinAt[3], g_kinYaw;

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
    for (float down : {25.0f, 75.0f}) {  // the head, then the chest
        float to[3] = {head[0], head[1], head[2] - down};
        uint32_t clear = 0;
        if (!ScriptCall(player, trace, Code().Vector(to).Vector(eye.at), &clear)) clear = 1;  // cannot tell: show it
        seen = seen || clear;
    }
#ifdef BSCOOP_VIEWTEST
    if (seen != g_inSight) Log("sign: friend %s", seen ? "in sight" : "out of sight");
#endif
    g_inSight = seen;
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

// A fault in one shared part turns that part off, not the game.
void ShareFrame(float seconds)
{
    static bool broken = false;
    if (broken) return;
    __try {
        FoesFrame(seconds);
        DownedFrame(seconds, g_inSight);
        StoryFrame();
        ThingsFrame();
        BagFrame();
        StepAside();
        LookForFriend();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        broken = true;
        Log("shared level: the game faulted (0x%08lX); turned off until restart", GetExceptionCode());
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

// Host: gives a friend this world when they join, and again if a level change
// leaves them behind.
void ShareWorld(uint64_t now, bool inLevel, const PlayerState& local)
{
    static uint64_t sharedWith = 0, sharedAt = 0, connectedAt = 0, mapSince = 0;
    static char map[96];
    static bool saving = false, sending = false, had = false;
    static int misses = 0;
    if (!inLevel) g_session.SetNotice(HostNotice::NotInLevel);
    else if (misses >= 3 || !g_canJoin) g_session.SetNotice(HostNotice::CannotSave);
    else g_session.SetNotice(saving ? HostNotice::Saving : SaveAllowed() ? HostNotice::None : HostNotice::Busy);
    if (!inLevel) map[0] = 0;
    else if (!SameMap(local.path, map)) strcpy_s(map, local.path), mapSince = now;
    if (WorldHostLoaded() && sharedWith) {
        Log("world: you loaded a save; bringing %s along", g_session.FriendName().c_str());
        sharedWith = sharedAt = 0;
        mapSince = now;
        misses = 0;
    }
    if (!g_session.Connected()) {
        had = saving = sending = false;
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
            sharedWith = g_session.Peer();
            sending = false;
            sharedAt = now;
        } else if (g_session.WorldPercent() < 0) {
            sending = false;
        }
        return;
    }
    if (!inLevel || now - mapSince < 4000 || now - connectedAt < 1500) return;
    if (sharedAt && now - sharedAt < 10000 && sharedWith != g_session.Peer()) return;  // it just failed
    bool here = g_session.HasFriendState() && now - g_session.FriendSeenAt() < 3000 &&
                SameMap(g_session.FriendState().path, local.path);
    if (sharedWith == g_session.Peer()) {
        // They normally follow by themselves; loading a level takes a while.
        if (here || now - mapSince < 45000 || now - sharedAt < 90000) return;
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
    WorldAskSave(!allowed);
    saving = true;
}

// Friend: everything from pressing JOIN to standing in the host's level.
JoinFlow g_join;

std::atomic<bool> g_dropWorld{false};   // cancelled: forget what was downloaded

void ShowJoin(bool inLevel = false)
{
    JoinScreen screen;
    bool failed = g_join.phase == JoinFlow::Failed;
    screen.show = g_join.Busy() || failed;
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
    static uint64_t loadingSince = 0;
    static std::vector<uint8_t> bytes;

    if (g_dropWorld.exchange(false) || g_join.attempt != g_wire.attempt) {
        waiting = loading = false;
        bytes.clear();
        g_session.SetInside(false);
    }
    Fail fail = g_session.Why() != Fail::None ? g_session.Why() : g_wire.fail;
    if (g_session.TakeWorld(bytes)) {
        waiting = true;
        Log("world: got %u KB from the host", static_cast<unsigned>(bytes.size() / 1024));
        if (g_join.phase == JoinFlow::Joined) OverlayNotice("Catching up with your friend...");
    }
    if (waiting && fail == Fail::None && (inLevel || WorldMenuReady())) {
        waiting = false;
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
        arrived = step == LoadStep::Read && inLevel && WorldIsHosts() && PlayerObject() != before &&
                  now - loadingSince > 2000;
        if (arrived) BagArrived();
        if (arrived && g_join.phase == JoinFlow::Joined) loading = false;  // brought along later, not joining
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

static void BeforeSave()
{
    GhostStepOut();
    ThingsBeforeSave();
    FoesBeforeSave();
}

void CoopInit()
{
    OverlaySetTagSource(TagNow);
    g_testBody = GetPrivateProfileIntW(L"test", L"body", 0, g_ini) != 0;
    WorldBeforeSave(BeforeSave);
    GhostAfterFrame(AfterFrame);
    if (!GhostHookTick(reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr))))
        Log("body: the game's frame step is not where expected; no body this run");
    if (!Ready()) return;
    if (g_local) {
        Log("co-op: local test, as the %s", g_localRole.c_str());
        g_session.Start("local");
        wchar_t start[128] = {};
        GetEnvironmentVariableW(L"BSCOOP_LOAD", start, 128);
        WorldTestMode(start);
        return;
    }
    g_session.Start(Password());
    // Steam starts a closed game with this when an invite is accepted.
    if (const wchar_t* arg = wcsstr(GetCommandLineW(), L"+connect_lobby ")) {
        uint64_t lobby = _wcstoui64(arg + 15, nullptr, 10);
        if (lobby) g_link.JoinLobby(lobby);
    }
}

void CoopCommand(const char* what)
{
    if (strcmp(what, "cancel") == 0 || strcmp(what, "dismiss") == 0) {
        if (g_join.Busy()) {
            Log("join: cancelled while %s", JoinFlow::Name(g_join.phase));
            g_dropWorld = true;
            g_session.Stop();
        }
        g_join.phase = JoinFlow::Idle;
        return;
    }
    if (!Ready()) {
        if (strcmp(what, "leave") != 0) {
            g_join.End(GetTickCount64(), Fail::Steam, 0);
            ShowJoin();
        }
        return;
    }
    if (g_local) {
        if (strcmp(what, "invite") == 0) OverlayNotice("This is a test copy without Steam. Start BioShock from Steam to invite.");
        return;
    }
    if (strcmp(what, "leave") == 0) {
        g_session.Stop();
        Log("co-op: left");
        return;
    }
    if (strcmp(what, "invite") == 0) {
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
    std::string password = Password();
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
    if (g_local && g_wire.IsHost()) {
        static bool asked = false;
        if (!asked && WorldMenuReady()) asked = true, WorldTestLoad();
    }
    static PlayerState local;
    static ULONGLONG lastReport = 0;
    bool solo = g_testBody && !g_session.Connected() && g_wire.Active() && g_wire.IsHost() && !g_local;
    bool inLevel = (g_session.Connected() || solo) && ReadPlayer(local);
    local.life = DownedLife();
    // Hands put away while down still hold the weapon, for the friend to see.
    static uint8_t carried = kNoWeapon;
    static ULONGLONG carriedAt = 0;
    if (local.life) carriedAt = GetTickCount64();
    if (LifeDown(local.life) || (!local.weapon && GetTickCount64() - carriedAt < 1500)) local.weapon = carried;
    else carried = local.weapon;
#ifdef BSCOOP_VIEWTEST
    // For a host whose window is not in front; a file says when it is paused.
    static const bool byFile = GetEnvironmentVariableW(L"BSCOOP_SHOW", nullptr, 0) != 0;
    if (byFile && g_local && g_wire.IsHost()) local.paused = GetFileAttributesW(L"bscoop-testpause") != INVALID_FILE_ATTRIBUTES;
#endif
    ULONGLONG now = GetTickCount64();
    // A friend counts as being in the level only once it is the host's.
    bool together = g_wire.IsHost() || g_join.phase == JoinFlow::Joined;
    g_session.Tick(now, inLevel && together && g_session.Connected() ? &local : nullptr);

    if (g_wire.IsHost()) ShareWorld(now, inLevel, local);
    else EnterWorld(now, inLevel);
    if (const char* news = WorldNews()) OverlayNotice(news);
    bool visiting = inLevel && !g_wire.IsHost() && g_join.phase == JoinFlow::Joined && WorldIsHosts();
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
        // The world stops only when both have paused.
        bool shared = at && !solo && g_session.Connected();
        static uint32_t steppedFor = 0;  // both arrive in one spot after a change of level, too
        if (at && !g_wire.IsHost() && steppedFor != PlayerObject()) steppedFor = PlayerObject(), g_stepAside = true;
        if (at) {
            for (int i = 0; i < 3; ++i) g_kinAt[i] = at->location[i];
            g_kinYaw = at->rotation[1] * 6.2831853f / 65536;
        } else if (g_join.phase == JoinFlow::Joined && g_stepAside) {
            for (auto& v : g_kinAt) v = 1e9f;
        }
        PauseShare(shared, shared && at->paused);
        FoesPrepare(shared, g_wire.IsHost(), shared ? at->location : nullptr);
        DownedPrepare(shared, shared ? at->location : nullptr, shared ? at->rotation : nullptr, shared ? at->life : 0,
                      shared && at->paused && local.paused);
        ThingsPrepare(shared, g_wire.IsHost());
        StoryPrepare(shared, shared ? at->location : nullptr, shared ? at->rotation[1] : 0);
        static int said = -1;
        int state = !shared ? 0 : !local.paused ? 1 : at->paused ? 3 : 2;
        if (state != said) {
            static const char* const kStates[] = {"each game on its own", "you are playing", "you paused, the world keeps going",
                                                  "both paused, the world stops"};
            Log("pause: %s", kStates[said = state]);
        }
        const bool scene = SceneOn();  // the friend would walk into the picture
        SetTag(scene || local.paused || local.life == kLifeWatching || (at && at->life == kLifeWatching) ? nullptr : at, solo ? "TEST FRIEND" : g_session.FriendName());  // not over a menu
        // Walking right through each other, or both on the floor and one across the
        // other: the friend's body would fill the view, seen from inside.
        static bool inside = false;
        if (at) {
            float dx = at->location[0] - local.location[0], dy = at->location[1] - local.location[1], dz = at->location[2] - local.location[2];
            bool floor = LifeDown(local.life) && LifeDown(at->life);
            float reach = floor ? (inside ? 160.0f : 140.0f) : inside ? 32.0f : 28.0f;
            inside = dx * dx + dy * dy < reach * reach && fabsf(dz) < 90;
        }
        // Scenes end with both on the very same spot.
        static ULONGLONG sameSince = 0;
        bool same = at && !solo && !g_wire.IsHost() && fabsf(at->location[0] - local.location[0]) + fabsf(at->location[1] - local.location[1]) < 4;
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
        if (at) help.held = InHand(at->weapon, at->plasmid);
    } else if (LifeDown(local.life)) {
        help.kind = local.life > 100 ? HelpSign::Helped : HelpSign::Down;
        help.percent = local.life > 100 ? local.life - 100 : static_cast<int>(local.life * 100 / LifeBook::kBleed);
    } else if (at && DownedMayHelp()) {
        help.kind = HelpSign::Revive;
        help.percent = DownedHelpDone();
        static uint64_t readAt = 0;
        static std::string key = "E";
        if (now - readAt > 10000) readAt = now, key = UseKey();
        help.key = key;
    }
    OverlaySetHelp(help);
    if (DownedBack()) g_stepAside = true;

    if (StoryBrought()) {
        g_stepAside = true;
        OverlayNotice("Your friend moved the story on. You are with them now.");
    }

    std::vector<uint8_t> note;
    while (g_session.TakeNote(note)) FoesHear(now, note) || StoryHear(now, note) || ThingsHear(note);
    if (g_session.Connected()) {
        static const NoteSender send = [](const std::vector<uint8_t>& m, bool reliable) { return g_session.SendNote(m, reliable); };
        FoesTalk(now, send);
        StoryTalk(send);
        ThingsTalk(send);
    }

    if (g_session.HasFriendState() && now - lastReport >= 1000) {
        const PlayerState& f = g_session.FriendState();
        Log("co-op: %s is at %s  %.1f %.1f %.1f", g_session.FriendName().c_str(), f.path, f.location[0],
            f.location[1], f.location[2]);
        lastReport = now;
    }
}
