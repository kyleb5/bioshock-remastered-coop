// Loader for the co-op mod. The game imports dinput8.dll, so a DLL with that
// name next to BioshockHD.exe is loaded first. It passes DirectInput through to
// the real system DLL and starts the mod on its own thread.
#include "dumper.h"
#include "lobby.h"
#include "coop.h"
#include "overlay.h"
#include "menu.h"
#include "ghost.h"
#include "ownmenu.h"
#include "logtext.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <cstring>
#include <mutex>

static HMODULE g_self = nullptr;
static HANDLE g_decided = nullptr;  // whether the mod is on this time
static volatile LONG g_ownMenu = 0;

static bool BesideDll(const wchar_t* file, wchar_t (&path)[MAX_PATH])
{
    DWORD n = GetModuleFileNameW(g_self, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;
    wchar_t* slash = wcsrchr(path, L'\\');
    return slash && !wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - path), file);
}

#ifdef BSCOOP_VIEWTEST
// Test hook: the stand-in program calls this instead of pressing the hotkey.
extern "C" __declspec(dllexport) BOOL BsDumpNow()
{
    wchar_t path[MAX_PATH];
    return BesideDll(L"bscoop-objects.txt", path) && DumpObjects(path);
}
#endif

// Logs the player once a second, only when something changed; for players, once per level.
extern "C" BOOL BsTrackNow()
{
    static PlayerState last = {};
    static bool present = false;
    PlayerState p = {};
    if (!ReadPlayer(p)) {
        if (present) Log("no player (menu or loading)");
        present = false;
        return FALSE;
    }
#ifdef BSCOOP_VIEWTEST
    if (!present || memcmp(&p, &last, sizeof p) != 0)
#else
    if (!present || strcmp(p.path, last.path) != 0)
#endif
        Log("%s  pos %.1f %.1f %.1f  yaw %d", p.path, p.location[0], p.location[1],
            p.location[2], p.rotation[1] & 0xFFFF);
    last = p;
    present = true;
    return TRUE;
}

// Test hooks for the hidden-window UI test.
extern "C" BOOL BsOverlayStart(const wchar_t* ini) { return OverlayStart(ini); }
extern "C" void BsOverlayVersion(BOOL show) { OverlayShowVersion(show != FALSE); }
extern "C" void BsOverlayShow(BOOL show) { OverlayShowButton(show != FALSE); }
extern "C" void BsOverlayTag(bool (*source)(FriendTag&)) { OverlaySetTagSource(source); }
extern "C" void BsOverlayJoin(const JoinScreen* s) { OverlaySetJoin(*s); }
extern "C" void BsOverlayLobby(const LobbyScreen* s) { OverlaySetLobby(*s); }
extern "C" void BsOverlayFriends(const FriendsScreen* s) { OverlaySetFriends(*s); }
extern "C" void BsOverlayPicture(uint64_t id, int w, int h, const uint32_t* px) { OverlaySetPicture(id, w, h, {px, px + w * h}); }
extern "C" void BsOverlayHelp(const HelpSign* s) { OverlaySetHelp(*s); }
extern "C" void BsOverlayNotice(const char* text) { OverlayNotice(text); }
extern "C" const char* BsOverlayCommand() { return OverlayTakeCommand(); }
extern "C" void BsOverlayOpen() { OverlayOpen(); }
extern "C" BOOL BsOverlayPoint(const char* id, int* x, int* y) { return OverlayPoint(id, x, y); }

extern "C" void BsLobbyStart() { LobbyTestStart(); }
extern "C" void BsLobbyPoll() { LobbyTestPoll(); }

#ifdef BSCOOP_VIEWTEST
// True once per press of Ctrl+<key> while the game window is in front.
static bool Pressed(int key, bool& wasDown)
{
    DWORD owner = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &owner);
    bool down = owner == GetCurrentProcessId() && (GetAsyncKeyState(VK_CONTROL) & 0x8000) &&
                (GetAsyncKeyState(key) & 0x8000);
    bool pressed = down && !wasDown;
    wasDown = down;
    return pressed;
}

// Test commands without a keyboard: "dump" or "lobby" written to bscoop-cmd.txt
// beside the DLL. The file is deleted once it has been read.
static void RunCommandFile()
{
    wchar_t path[MAX_PATH];
    if (!BesideDll(L"bscoop-cmd.txt", path)) return;
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return;
    FILE* f = _wfsopen(path, L"r", _SH_DENYNO);
    if (!f) return;
    char cmd[16] = {};
    int got = fscanf_s(f, "%15s", cmd, static_cast<unsigned>(sizeof cmd));
    fclose(f);
    if (!DeleteFileW(path) || got != 1) return;  // never run one twice
    Log("command: %s", cmd);
    if (strcmp(cmd, "dump") == 0) BsDumpNow();
    else if (strcmp(cmd, "lobby") == 0) LobbyTestStart();
    else if (strcmp(cmd, "host") == 0 || strcmp(cmd, "join") == 0 ||
             strcmp(cmd, "invite") == 0 || strcmp(cmd, "leave") == 0) CoopCommand(cmd);
    else Log("unknown command");
}
#endif

static std::mutex g_logLock;
static LogNames g_logNames;  // under g_logLock

void LogHide(const char* name)
{
    std::lock_guard<std::mutex> hold(g_logLock);
    g_logNames.Friend(name);
}

void Log(const char* fmt, ...)
{
    if (strncmp(fmt, "co-op: ", 7) == 0) {
        char line[160];
        va_list copy;
        va_start(copy, fmt);
        vsnprintf_s(line, sizeof line, _TRUNCATE, fmt + 7, copy);
        va_end(copy);
        if (line[0] >= 'a' && line[0] <= 'z') line[0] -= 32;
        if (!strstr(line, " is at ")) OverlaySetStatus(line);
    }
    wchar_t path[MAX_PATH];
    const wchar_t* file = L"bscoop.log";
#ifdef BSCOOP_VIEWTEST
    static const bool guest = [] {  // two copies on one PC keep separate logs
        char role[16] = {};
        return GetEnvironmentVariableA("BSCOOP_LOCAL", role, sizeof role) && strcmp(role, "guest") == 0;
    }();
    if (guest) file = L"bscoop-guest.log";
#endif
    if (!BesideDll(file, path)) return;

    va_list args;
    va_start(args, fmt);
    std::string line(static_cast<size_t>((std::max)(0, _vscprintf(fmt, args))) + 1, 0);
    va_end(args);
    va_start(args, fmt);
    if (vsnprintf_s(&line[0], line.size(), _TRUNCATE, fmt, args) < 0) line = fmt;
    va_end(args);
    line.resize(strlen(line.c_str()));

    std::lock_guard<std::mutex> hold(g_logLock);
    static bool begun = false;
    if (!begun) {
        begun = true;
        char* home = nullptr;
        size_t n = 0;
        if (_dupenv_s(&home, &n, "USERPROFILE") == 0 && home) g_logNames.Home(home);
        free(home);
#ifndef BSCOOP_VIEWTEST
        // A new log each time the game starts. The one before it stays: it is the one that
        // matters after a crash.
        wchar_t before[MAX_PATH];
        if (BesideDll(L"bscoop-last.log", before)) MoveFileExW(path, before, MOVEFILE_REPLACE_EXISTING);
#endif
    }
    FILE* f = _wfsopen(path, L"a", _SH_DENYNO);
    if (!f) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(f, "%02u:%02u:%02u.%03u %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, g_logNames.Clean(line).c_str());
    fclose(f);
}

// The mod's own thread must never take the game down with it.
template <class Step>
static bool Survives(const char* what, Step step)
{
    __try {
        step();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("%s: fault 0x%08lX; the game goes on", what, GetExceptionCode());
        return false;
    }
}

// Two launches in a row that never got as far as the main menu: the third goes without the
// mod, so that the game itself can always be played. The one after that has it again.
static volatile LONG g_off = 0;
static bool SitOut(const wchar_t* settings)
{
    const UINT tries = GetPrivateProfileIntW(L"start", L"tries", 0, settings);
    const bool out = tries >= 2;
    wchar_t next[8];
    swprintf_s(next, L"%u", out ? 0 : tries + 1);
    WritePrivateProfileStringW(L"start", L"tries", next, settings);
    return out;
}

static volatile LONG g_gameRuns = 0;  // the game has asked for its input, so its code is in place

static DWORD WINAPI ModThread(LPVOID)
{
    // The drawing test takes the buttons' commands itself.
    if (GetEnvironmentVariableW(L"BSCOOP_DRAW_TEST", nullptr, 0)) return SetEvent(g_decided), 0;
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    BYTE* base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);

    Log("loaded into %ls", exe);
    Log("image base %p, size 0x%lX, build stamp 0x%lX",
        base, nt->OptionalHeader.SizeOfImage, nt->FileHeader.TimeDateStamp);

#ifdef BSCOOP_VIEWTEST
    Log("Ctrl+F10 in a level dumps objects, Ctrl+F11 runs the Steam lobby test");
    bool dumpDown = false, lobbyDown = false;
#endif
    static wchar_t settings[MAX_PATH] = {};
    BesideDll(L"bscoop.ini", settings);
#ifndef BSCOOP_VIEWTEST
    if (SitOut(settings)) {
        g_off = 1;
        SetEvent(g_decided);
        Log("start: the last two launches did not reach the main menu; the mod is off this time");
        MessageBoxW(nullptr, L"BioShock did not start properly the last two times, so the co-op mod is off for now. "
                             L"The game starts without it.\n\n"
                             L"Next time you start BioShock, co-op is back on.",
                    L"BioShock Co-op", MB_OK | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
        return 0;
    }
#endif
    SetEvent(g_decided);
    // Without the game's own CO-OP entry there is a floating button.
    bool menuWorks = false;
    MenuSetPage({OverlayMenuChoose, OverlayMenuText});
    bool watching = false, coopReady = false, overlayTried = false;
    // Drawing may only be hooked once the game has set up its own: before that,
    // Steam's overlay and this one end up calling each other until the game dies.
    // How long that takes differs per PC, so the game's menu system is the sign.
    // However long that takes: there is no going ahead without it.
    const ULONGLONG began = GetTickCount64(), overlayFirst = began + 5000;
    ULONGLONG menuSeen = 0, coopNext = 0, drawnAt = 0;
    int coopTries = 0, faults = 0;
    bool started = false;
    ULONGLONG coopAt = GetTickCount64() + 10000;  // after the game has started Steam
    ULONGLONG nextTrack = GetTickCount64() + 10000;  // let the engine start
    for (;;) {
        Sleep(50);
        if (GetTickCount64() >= nextTrack) {
            menuWorks = menuWorks || g_ownMenu;
            bool onMenu = BsTrackNow() == FALSE;  // menu, not in a level
            OverlayShowButton(onMenu && !menuWorks);
            OverlayShowVersion(onMenu && MenuOnMain());
            nextTrack = GetTickCount64() + 1000;
        }
#ifdef BSCOOP_VIEWTEST
        if (Pressed(VK_F10, dumpDown)) {
            Log("dump requested");
            MessageBeep(MB_OK);
            bool ok = BsDumpNow() != FALSE;
            MessageBeep(ok ? MB_ICONASTERISK : MB_ICONHAND);
        }
        if (Pressed(VK_F11, lobbyDown)) {
            MessageBeep(MB_OK);
            LobbyTestStart();
        }
        RunCommandFile();
        LobbyTestPoll();
#endif
        if (!watching && (g_gameRuns || GetTickCount64() >= coopAt)) {
            watching = true;
            Survives("start: the game's code", [] { CoopWatch(settings); });
        }
        if (!coopReady && g_gameRuns && GetTickCount64() >= coopAt && GetTickCount64() >= coopNext) {
            static bool ready;
            ready = true;  // after a fault it is not asked again
            Survives("start: co-op", [] { ready = CoopInit(); });
            coopReady = ready || ++coopTries >= 60;
            coopNext = GetTickCount64() + 3000;
        }
        if (!menuSeen && MenuHooked()) menuSeen = GetTickCount64();
        if (!overlayTried && GetTickCount64() >= overlayFirst &&
            menuSeen && GetTickCount64() - menuSeen >= 3000) {
            overlayTried = true;
            Survives("start: drawing", [] { OverlayStart(settings); });
            drawnAt = GetTickCount64();
        }
        // The game's code is only looked through once it runs.
        if (g_gameRuns) Survives("menu", [] { MenuHookTick(); });
        // Past the point where it went wrong for people, or up for long enough anyway.
        if (!started && ((drawnAt && GetTickCount64() - drawnAt >= 8000) || GetTickCount64() - began >= 240000)) {
            started = true;
#ifndef BSCOOP_VIEWTEST
            WritePrivateProfileStringW(L"start", L"tries", L"0", settings);
#endif
        }
        if (!menuWorks && MenuPageWorks()) {
            menuWorks = true;
            OverlayShowButton(false);
            WritePrivateProfileStringW(L"menu", L"page", L"1", settings);
        }
        if (faults < 5 && !Survives("co-op", [] {
                if (const char* pressed = OverlayTakeCommand()) CoopCommand(pressed);
                CoopTick();
            }) && ++faults == 5) {
            Log("co-op: off until the game is started again");
            OverlayNotice("Co-op has stopped working. Restart the game to play together again.");
        }
    }
}

static FARPROC RealDirectInput(const char* name)
{
    static HMODULE real = nullptr;
    if (!real) {
        wchar_t path[MAX_PATH];
        UINT n = GetSystemDirectoryW(path, MAX_PATH);  // SysWOW64 for a 32-bit process
        if (n == 0 || n >= MAX_PATH - 16) return nullptr;
        wcscat_s(path, L"\\dinput8.dll");
        real = LoadLibraryW(path);
    }
    return real ? GetProcAddress(real, name) : nullptr;
}

extern "C" HRESULT WINAPI DirectInput8Create(HINSTANCE inst, DWORD version, REFIID iid,
                                             LPVOID* out, LPUNKNOWN outer)
{
    using Fn = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
    auto fn = reinterpret_cast<Fn>(RealDirectInput("DirectInput8Create"));
    if (!fn) return E_FAIL;
    HRESULT hr = fn(inst, version, iid, out, outer);
    Log("DirectInput8Create -> 0x%08lX", hr);
    g_gameRuns = 1;
    if (SUCCEEDED(hr) && out && !g_off) OverlayHookDirectInput(*out);
    return hr;
}

// The game is about to read its menu: it gets the one with CO-OP in it.
static void GiveMenu()
{
    WaitForSingleObject(g_decided, 5000);
    if (g_off) return;
    Survives("start: the menu", [] {
        wchar_t menu[MAX_PATH], copy[MAX_PATH];
        if (BesideDll(L"..\\..\\ContentBaked\\pc\\FlashMovies\\pausePC.swf", menu) && BesideDll(L"bscoop-menu.swf", copy))
            g_ownMenu = OwnMenuPrepare(g_self, menu, copy);
    });
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = inst;
        g_decided = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        OwnMenuServe(GiveMenu);
        DisableThreadLibraryCalls(inst);
        // Real work happens on a thread: DllMain must not block or load libraries.
        HANDLE t = CreateThread(nullptr, 0, ModThread, nullptr, 0, nullptr);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
