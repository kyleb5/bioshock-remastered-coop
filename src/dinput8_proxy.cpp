// Loader for the co-op mod. The game imports dinput8.dll, so a DLL with that
// name next to BioshockHD.exe is loaded first. It passes DirectInput through to
// the real system DLL and starts the mod on its own thread.
#include "dumper.h"
#include "lobby.h"
#include "coop.h"
#include "overlay.h"
#include "menu.h"
#include "ghost.h"
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <cstring>

static HMODULE g_self = nullptr;

static bool BesideDll(const wchar_t* file, wchar_t (&path)[MAX_PATH])
{
    DWORD n = GetModuleFileNameW(g_self, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;
    wchar_t* slash = wcsrchr(path, L'\\');
    return slash && !wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - path), file);
}

// Test hook: the stand-in program calls this instead of pressing the hotkey.
extern "C" BOOL BsDumpNow()
{
    wchar_t path[MAX_PATH];
    return BesideDll(L"bscoop-objects.txt", path) && DumpObjects(path);
}

// Logs the player once a second, only when something changed.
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
    if (!present || memcmp(&p, &last, sizeof p) != 0)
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
    static const bool guest = [] {  // two copies on one PC keep separate logs
        char role[16] = {};
        return GetEnvironmentVariableA("BSCOOP_LOCAL", role, sizeof role) && strcmp(role, "guest") == 0;
    }();
    if (!BesideDll(guest ? L"bscoop-guest.log" : L"bscoop.log", path)) return;

    FILE* f = _wfsopen(path, L"a", _SH_DENYNO);
    if (!f) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(f, "%02u:%02u:%02u.%03u ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list args;
    va_start(args, fmt);
    vfprintf(f, fmt, args);
    va_end(args);
    fputc('\n', f);
    fclose(f);
}

static volatile LONG g_gameRuns = 0;  // the game has asked for its input, so its code is in place

static DWORD WINAPI ModThread(LPVOID)
{
    // The drawing test takes the buttons' commands itself.
    if (GetEnvironmentVariableW(L"BSCOOP_DRAW_TEST", nullptr, 0)) return 0;
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    BYTE* base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);

    Log("loaded into %ls", exe);
    Log("image base %p, size 0x%lX, build stamp 0x%lX",
        base, nt->OptionalHeader.SizeOfImage, nt->FileHeader.TimeDateStamp);

    Log("Ctrl+F10 in a level dumps objects, Ctrl+F11 runs the Steam lobby test");
    wchar_t settings[MAX_PATH] = {};
    BesideDll(L"bscoop.ini", settings);
    // Once the game's own CO-OP entry has worked, the floating button goes away.
    bool menuWorks = GetPrivateProfileIntW(L"menu", L"page", 0, settings) != 0;
    MenuSetPage({OverlayMenuChoose, OverlayMenuText});
    bool watching = false, coopReady = false, overlayTried = false;
    // Drawing may only be hooked once the game has set up its own: before that,
    // Steam's overlay and this one end up calling each other until the game dies.
    // How long that takes differs per PC, so the game's menu system is the sign.
    const ULONGLONG overlayFirst = GetTickCount64() + 5000, overlayLast = GetTickCount64() + 60000;
    ULONGLONG menuSeen = 0;
    ULONGLONG coopAt = GetTickCount64() + 10000;  // after the game has started Steam
    bool dumpDown = false, lobbyDown = false;
    ULONGLONG nextTrack = GetTickCount64() + 10000;  // let the engine start
    for (;;) {
        Sleep(50);
        if (GetTickCount64() >= nextTrack) {
            bool onMenu = BsTrackNow() == FALSE;  // menu, not in a level
            OverlayShowButton(onMenu && !menuWorks);
            OverlayShowVersion(onMenu && MenuOnMain());
            nextTrack = GetTickCount64() + 1000;
        }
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
        if (!watching && (g_gameRuns || GetTickCount64() >= coopAt)) {
            watching = true;
            CoopWatch(settings);
        }
        if (!coopReady && GetTickCount64() >= coopAt) {
            coopReady = true;
            CoopInit();
        }
        if (!menuSeen && MenuHooked()) menuSeen = GetTickCount64();
        if (!overlayTried && GetTickCount64() >= overlayFirst &&
            ((menuSeen && GetTickCount64() - menuSeen >= 3000) || GetTickCount64() >= overlayLast)) {
            overlayTried = true;
            wchar_t ini[MAX_PATH];
            if (BesideDll(L"bscoop.ini", ini)) OverlayStart(ini);
        }
        MenuHookTick();
        if (!menuWorks && MenuPageWorks()) {
            menuWorks = true;
            OverlayShowButton(false);
            WritePrivateProfileStringW(L"menu", L"page", L"1", settings);
        }
        if (const char* pressed = OverlayTakeCommand()) CoopCommand(pressed);
        CoopTick();
        RunCommandFile();
        LobbyTestPoll();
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
    if (SUCCEEDED(hr) && out) OverlayHookDirectInput(*out);
    return hr;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = inst;
        DisableThreadLibraryCalls(inst);
        // Real work happens on a thread: DllMain must not block or load libraries.
        HANDLE t = CreateThread(nullptr, 0, ModThread, nullptr, 0, nullptr);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
