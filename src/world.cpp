#include "world.h"
#include "dumper.h"

#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <cstring>

namespace {

constexpr wchar_t kShare[] = L"BsCoopShare", kJoin[] = L"BsCoopJoin";
constexpr uint32_t kPendingLoad = 0x1E8;  // UGameEngine: name of the save to load on the next frame
constexpr size_t kBiggest = 32u << 20;

WorldEngine g_engine;
std::wstring g_folder, g_backup;
bool g_backedUp = false;
std::atomic<int> g_save{0};  // 0 nothing, 1 asked, 2 the game has saved, 3 it could not
std::atomic<LoadStep> g_load{LoadStep::None};
std::atomic<bool> g_atMenu{false};
std::atomic<bool> g_loadedOwn{false};
void *g_testSelf = nullptr, *g_testOut = nullptr;
std::atomic<bool> g_testing{false}, g_testLoad{false};
std::wstring g_testName;
std::atomic<bool> g_visiting{false};
std::atomic<uint64_t> g_freshAsked{0};
std::atomic<bool> g_hosts{false};           // the level being played came from the host
std::atomic<const char*> g_news{nullptr};
std::mutex g_worldLock;
std::vector<uint8_t> g_world;               // kept, as dying can make the game load it again
uint64_t g_askedAt = 0, g_steadySince = 0;
int64_t g_size = -1;

std::wstring File(const wchar_t* name) { return g_folder + L"\\" + name + L".bsb"; }
// The game leaves a small .bsh beside some saves.
void Remove(const wchar_t* name)
{
    DeleteFileW(File(name).c_str());
    DeleteFileW((g_folder + L"\\" + name + L".bsh").c_str());
}

bool ReadAll(const std::wstring& path, std::vector<uint8_t>& bytes)
{
    // no sharing for writing: opening fails while the game is still at it
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size = {};
    DWORD got = 0;
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart > 64 && size.QuadPart <= static_cast<LONGLONG>(kBiggest);
    if (ok) {
        bytes.resize(static_cast<size_t>(size.QuadPart));
        ok = ReadFile(f, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr) && got == bytes.size();
    }
    CloseHandle(f);
    return ok;
}

bool IsSave(const std::vector<uint8_t>& b) { return b.size() > 64 && b.size() <= kBiggest && !memcmp(b.data(), "RGMH", 4); }

// The first copy and the ten newest stay. Only what WorldBackUp made is taken away: folders
// with a date for a name, and the saves in them. One with anything else in it stays, too.
void DropOldCopies()
{
    constexpr size_t kNewest = 10;
    std::vector<std::wstring> copies;
    WIN32_FIND_DATAW d;
    HANDLE find = FindFirstFileW((g_backup + L"\\*").c_str(), &d);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name = d.cFileName;
        bool dated = (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && name.size() == 15;
        for (size_t i = 0; dated && i < name.size(); ++i) dated = i == 8 ? name[i] == L'-' : name[i] >= L'0' && name[i] <= L'9';
        if (dated) copies.push_back(name);
    } while (FindNextFileW(find, &d));
    FindClose(find);
    std::sort(copies.begin(), copies.end());
    int gone = 0;
    for (size_t i = 1; i + kNewest < copies.size(); ++i) {
        const std::wstring at = g_backup + L"\\" + copies[i];
        find = FindFirstFileW((at + L"\\*.bsb").c_str(), &d);
        if (find != INVALID_HANDLE_VALUE) {
            do DeleteFileW((at + L"\\" + d.cFileName).c_str()); while (FindNextFileW(find, &d));
            FindClose(find);
        }
        gone += RemoveDirectoryW(at.c_str()) != 0;
    }
    if (gone) Log("world: %d old copies of your saves removed; the first and the %u newest stay", gone, static_cast<unsigned>(kNewest));
}

}  // namespace

// Nothing is meant to touch them; this is in case something does anyway.
bool WorldBackUp()
{
    if (g_backedUp) return true;
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stamp[32];
    swprintf_s(stamp, L"\\%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    std::wstring to = g_backup + stamp;
    WIN32_FIND_DATAW d;
    HANDLE find = FindFirstFileW((g_folder + L"\\*.bsb").c_str(), &d);
    if (find == INVALID_HANDLE_VALUE) {  // no saves yet, or never played: then the game has not made the folder either
        const DWORD why = GetLastError();
        if (why == ERROR_PATH_NOT_FOUND) {
            const int made = SHCreateDirectoryExW(nullptr, g_folder.c_str(), nullptr);
            return g_backedUp = made == ERROR_SUCCESS || made == ERROR_ALREADY_EXISTS;
        }
        return g_backedUp = why == ERROR_FILE_NOT_FOUND;
    }
    CreateDirectoryW(g_backup.c_str(), nullptr);
    CreateDirectoryW(to.c_str(), nullptr);
    bool ok = true;
    int count = 0;
    do {
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY || wcsncmp(d.cFileName, L"BsCoop", 6) == 0) continue;
        ok = CopyFileW((g_folder + L"\\" + d.cFileName).c_str(), (to + L"\\" + d.cFileName).c_str(), FALSE) && ok;
        ++count;
    } while (FindNextFileW(find, &d));
    FindClose(find);
    if (ok) {
        Log("world: backed up %d of your own saves first", count);
        DropOldCopies();
    }
    return g_backedUp = ok;
}

namespace {

void (*g_beforeSave)() = nullptr;

bool CallSave(void* engine)
{
    __try {
        g_engine.save(engine, kShare, 0, 1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CallLoad(void* engine, const wchar_t* name)
{
    __try {
        g_engine.assign(static_cast<uint8_t*>(engine) + kPendingLoad, name);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

bool WorldEngine::Load(uint8_t* base)
{
    constexpr uint32_t kImage = 0x10900000;
    static const uint8_t saveCode[] = {0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68};
    static const uint8_t assignCode[] = {0x55, 0x8B, 0xEC, 0x56, 0x8B, 0xF1, 0x57, 0x8B, 0x7D, 0x08, 0x39, 0x3E};
    uint8_t *s = base + (0x10DE1B70 - kImage), *a = base + (0x10AFC380 - kImage);
    __try {
        if (memcmp(s, saveCode, sizeof saveCode) || memcmp(a, assignCode, sizeof assignCode)) return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    save = reinterpret_cast<decltype(save)>(s);
    assign = reinterpret_cast<decltype(assign)>(a);
    table = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(base)) + (0x11A86F18 - kImage);
    return true;
}

std::wstring WorldSaveFolder()
{
    // The game asks Windows for Documents the same way. OneDrive can move it.
    const std::wstring inside = L"\\BioshockHD\\Bioshock\\SaveGames";
    wchar_t documents[MAX_PATH] = {}, drive[MAX_PATH] = {};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, documents))) documents[0] = 0;
    std::wstring first = documents + inside;
    if (GetFileAttributesW(first.c_str()) != INVALID_FILE_ATTRIBUTES) return first;
    for (const wchar_t* base : {L"OneDrive", L"USERPROFILE"}) {
        DWORD n = GetEnvironmentVariableW(base, drive, MAX_PATH);
        if (!n || n >= MAX_PATH) continue;
        std::wstring at = drive + std::wstring(wcscmp(base, L"OneDrive") ? L"\\OneDrive" : L"") + L"\\Documents" + inside;
        if (GetFileAttributesW(at.c_str()) != INVALID_FILE_ATTRIBUTES) return at;
    }
    return documents[0] ? first : std::wstring();
}

void WorldInit(const WorldEngine& engine, const wchar_t* saveFolder, const wchar_t* backupFolder)
{
    g_engine = engine;
    g_folder = saveFolder;
    g_backup = backupFolder;
    g_backedUp = false;
    g_save = 0;
    g_load = LoadStep::None;
    g_hosts = false;
    g_news = nullptr;
    if (!g_folder.empty())
        for (const wchar_t* name : {kShare, kJoin}) DeleteFileW(File(name).c_str());  // left from an earlier run
}

std::atomic<bool> g_midScene{false};

void WorldAskSave(bool midScene)
{
    g_midScene = midScene;
    if (!g_engine.save) {
        g_save = 3;
        return;
    }
    Remove(kShare);  // left from a run that was cut short
    g_askedAt = 0;
    g_size = -1;
    g_save = 1;
}

WorldStep WorldSaved(uint64_t now, std::vector<uint8_t>& bytes)
{
    if (!g_save) return WorldStep::Idle;
    if (!g_askedAt) g_askedAt = now;
    auto end = [&](WorldStep s) {
        Remove(kShare);
        g_save = 0;
        return s;
    };
    if (g_save == 3) return end(WorldStep::Failed);
    if (g_save == 2) {
        WIN32_FILE_ATTRIBUTE_DATA d;
        if (GetFileAttributesExW(File(kShare).c_str(), GetFileExInfoStandard, &d)) {
            int64_t size = static_cast<int64_t>(d.nFileSizeHigh) << 32 | d.nFileSizeLow;
            if (size != g_size) {
                g_size = size;
                g_steadySince = now;
            } else if (now - g_steadySince >= 500 && ReadAll(File(kShare), bytes)) {
                return end(IsSave(bytes) ? WorldStep::Done : WorldStep::Failed);
            }
        }
        if (now - g_askedAt > 30000) return end(WorldStep::Failed);
    }
    return WorldStep::Waiting;
}

#ifdef BSCOOP_VIEWTEST
void WorldTestSave(void* engine, bool bare)  // bare: without taking the body out first
{
    void (*before)() = g_beforeSave;
    if (bare) g_beforeSave = nullptr;
    Log("test: saved a copy, %s", CallSave(engine) ? "ok" : "it faulted");
    g_beforeSave = before;
}
#endif

#ifdef BSCOOP_VIEWTEST
void WorldTestRun(const wchar_t* command);
void WorldTestExec(const char* command)  // as if a menu had asked for it
{
    if (g_testSelf) WorldTestRun(std::wstring(command, command + strlen(command)).c_str());
}
#endif

bool WorldAskLoad(std::vector<uint8_t> bytes)
{
    if (!g_engine.assign || !IsSave(bytes)) return false;
    std::lock_guard<std::mutex> hold(g_worldLock);
    g_world = std::move(bytes);
    g_load = LoadStep::Asked;
    return true;
}

bool WorldAskFresh()
{
    if (!g_engine.assign || !WorldBackUp()) return false;
    g_load = LoadStep::Reading;
    g_freshAsked = GetTickCount64();
    return true;
}

LoadStep WorldLoading() { return g_load; }
void WorldTestMode(const wchar_t* name) { g_testName = name; g_testing = true; }
void WorldTestLoad() { g_testLoad = true; }
bool WorldMenuReady() { return g_atMenu; }
bool WorldIsHosts() { return g_hosts; }
std::atomic<int> g_joinReads{0};
int WorldJoinReads() { return g_joinReads; }

// The game writes a player's New Game Plus when a playthrough ends. In a host's world
// that is the host's to have: this player's own stays as it is.
using NativeFn = void(__thiscall*)(void* self, void* frame, void* result);
NativeFn g_plusOn = nullptr;
void __fastcall MyPlus(void* self, void*, void* frame, void* result)
{
    if (!g_hosts) return g_plusOn(self, frame, result);
    ++static_cast<uint8_t**>(frame)[3];  // past the end of a call without parameters
    Log("world: New Game Plus is the host's, yours is left as it was");
}
void WorldGuardPlus()
{
    static uint32_t guarded = 0;
    const uint32_t plus = FindObject("Function", "ShockGame.ShockPlayer.SaveGamePlusData");
    const uint32_t script = FindObject("Function", "ShockGame.ShockPlayer.OnPickedUpInventoryItem");
    if (!plus || !script) return Log("world: New Game Plus is not where expected");
    // Where a function keeps its code: every one written in script has the same there.
    const uint32_t run = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))) + 0x725930;
    for (uint32_t at = 0x40; at < 0x120; at += 4) {
        uint32_t code = 0, own = 0;
        if (!Peek(&code, script + at, 4) || code != run || !Peek(&own, plus + at, 4)) continue;
        if (own == static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&MyPlus))) return;
        MEMORY_BASIC_INFORMATION m = {};
        if (!VirtualQuery(reinterpret_cast<void*>(static_cast<uintptr_t>(own)), &m, sizeof m) || !(m.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) break;
        g_plusOn = reinterpret_cast<NativeFn>(static_cast<uintptr_t>(own));
        *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(plus + at)) = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&MyPlus));
        if (!guarded) Log("world: New Game Plus is guarded");
        guarded = plus;
        return;
    }
    Log("world: New Game Plus could not be guarded");
}
bool WorldHostLoaded() { return g_loadedOwn.exchange(false); }
const char* WorldNews() { return g_news.exchange(nullptr); }

bool WorldMaySave(const wchar_t* name)
{
    if (name && wcscmp(name, kShare) == 0 && !g_hosts) return true;  // our own copy, removed once read
    if (!g_hosts && !g_testing) return true;
    bool asked = !name || wcsncmp(name, L"AutoSave", 8) != 0;  // by the player, not by the game itself
#ifdef BSCOOP_VIEWTEST
    // To try saving in a test: it makes new files only, never the autosave.
    if (!g_hosts && asked && GetFileAttributesW(L"bscoop-testsave") != INVALID_FILE_ATTRIBUTES) return true;
#endif
    Log("world: kept the game from saving \"%ls\" (%s)", name ? name : L"", g_hosts ? "this is the host's world" : "a test window");
    if (asked) g_news = g_hosts ? "Only the host can save the game. Your own things are kept for you."
                                : "This is a test window: saving is switched off here.";
    return false;
}

void WorldVisiting(bool on) { g_visiting = on; }

// While with a friend, loading would put this player in a world of their own.
bool WorldMayLoad(const wchar_t* name)
{
    if (!g_visiting || !g_hosts || (name && wcscmp(name, kJoin) == 0)) return true;
    Log("world: kept this player from loading \"%ls\"; only the host can", name ? name : L"");
    g_news = "Only the host can load a save.";
    return false;
}

void WorldBeforeLoad(const wchar_t* name)
{
    if (!name) return;
    if (wcscmp(name, kJoin) != 0) {
        if (g_hosts.exchange(false)) Log("world: loading one of your own saves; saving is on again");
        return;
    }
    std::lock_guard<std::mutex> hold(g_worldLock);
    HANDLE f = CreateFileW(File(kJoin).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    DWORD wrote = 0;
    bool ok = f != INVALID_HANDLE_VALUE && !g_world.empty() &&
              WriteFile(f, g_world.data(), static_cast<DWORD>(g_world.size()), &wrote, nullptr) && wrote == g_world.size();
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (!ok) {
        Log("world: could not write the level for the game to read (error %lu)", GetLastError());
        g_load = LoadStep::Failed;
        return;
    }
    g_hosts = true;  // before the game reads it: loading may set off an autosave
    g_load = LoadStep::Reading;
}

// The save was missing or damaged: this player is still where they were, in the host's world.
void WorldLoadFailed(bool wasHosts)
{
    if (!wasHosts || g_hosts.exchange(true)) return;
    Log("world: that save did not load, so this is still the host's world; saving is off again");
    g_news = "That save could not be loaded. You are still in the host's world, where saving is off.";
}

void WorldAfterLoad(const wchar_t* name)
{
    if (!name || wcscmp(name, kJoin) != 0) return;
    Remove(kJoin);
    bool gone = GetFileAttributesW(File(kJoin).c_str()) == INVALID_FILE_ATTRIBUTES;
    Log("world: the game has read the level%s", gone ? "" : ", but its file could not be removed yet");
    ++g_joinReads;
    if (g_load == LoadStep::Reading) g_load = LoadStep::Read;
}

bool WorldCommand(const wchar_t* command)
{
    if (!command) return true;
    while (*command == L' ') ++command;
    auto is = [&](const wchar_t* word) { return _wcsnicmp(command, word, wcslen(word)) == 0; };
    bool menu = is(L"ENTEREDMAINMENU"), start = is(L"START ") || is(L"OPEN ") || is(L"DISCONNECT");
    bool load = is(L"LOADGAME"), quick = is(L"NATIVEQUICKLOAD");
    if (!menu && !start && !load && !quick) return true;
    Log("game command: %.80ls", command);
    if (load || quick) {
        const wchar_t* name = load && command[8] == L' ' ? command + 9 : command;  // LOADGAME name, LOADGAMEFROMINDEX n
        return WorldMayLoad(name);
    }
    if (menu) g_atMenu = true;
    if (is(L"OPEN 0-LIGHTHOUSE") && GetTickCount64() - g_freshAsked.exchange(0) < 15000) {
        std::lock_guard<std::mutex> hold(g_worldLock);
        g_world.clear();
        g_hosts = true;  // before the level starts: it may set off an autosave
        g_load = LoadStep::Read;
        Log("world: starting a new game together with the host; saving is off");
        return true;
    }
    // Travelling between levels does not come through here; these are menu choices.
    if ((menu || start) && g_hosts.exchange(false)) Log("world: out of the host's world; saving is on again");
    return true;
}

namespace {

using SaveFn = int(__thiscall*)(void*, const wchar_t*, int, int);
using CleanFn = int(__thiscall*)(void*, const wchar_t*, int);
using LoadFn = int(__thiscall*)(void*, const wchar_t*);
using ExecFn = int(__thiscall*)(void*, const wchar_t*, void*);
SaveFn g_saveOn = nullptr;
CleanFn g_cleanOn = nullptr;
LoadFn g_loadOn = nullptr;
ExecFn g_execOn = nullptr;

int __fastcall MySave(void* self, void*, const wchar_t* name, int a, int b)
{
    if (!WorldMaySave(name)) return 0;  // 0 is what the game returns with nowhere to save
    if (g_beforeSave) g_beforeSave();
    return g_saveOn(self, name, a, b);
}
// Changing levels stores the one being left, to be found again as it was.
uint8_t* g_travelOn = nullptr;
void __cdecl Leaving()
{
#ifdef BSCOOP_VIEWTEST
    if (GetFileAttributesW(L"bscoop-testleave") != INVALID_FILE_ATTRIBUTES) return;  // leaves the body behind, as older versions did
#endif
    if (g_beforeSave) g_beforeSave();
}
__declspec(naked) void MyTravel()
{
    __asm {
        pushad
        call Leaving
        popad
        jmp dword ptr [g_travelOn]
    }
}
int __fastcall MyClean(void* self, void*, const wchar_t* name, int a)
{
    return WorldMaySave(name) ? g_cleanOn(self, name, a) : 0;
}
// The game makes itself a new number each time a load has gone through, and at no other time.
struct LoadNumber { uint32_t part[4] = {}; bool known = false; };
uint32_t g_loadNumberAt = 0;
LoadNumber LoadNumberNow()
{
    LoadNumber n;
    uint32_t in = 0;
    n.known = g_loadNumberAt && Peek(&in, g_loadNumberAt, 4) && in && Peek(n.part, in + 0xA98, sizeof n.part);
    return n;
}
int __fastcall MyLoad(void* self, void*, const wchar_t* name)
{
    std::wstring kept = name ? name : L"";  // the game empties its own copy
    Log("world: the game is loading \"%ls\"", kept.c_str());
    if (!WorldMayLoad(kept.c_str())) return 0;
    const bool wasHosts = g_hosts;
    const LoadNumber before = LoadNumberNow();
    WorldBeforeLoad(kept.c_str());
    if (!g_hosts) g_loadedOwn = true;
    int result = g_loadOn(self, name);
    WorldAfterLoad(kept.c_str());
    const LoadNumber after = LoadNumberNow();
    if (before.known && after.known && !memcmp(before.part, after.part, sizeof after.part)) {
        Log("world: \"%ls\" did not load", kept.c_str());
        WorldLoadFailed(wasHosts);
    }
    return result;
}
int __fastcall MyExec(void* self, void*, const wchar_t* command, void* out)
{
    if (g_testing) g_testSelf = self, g_testOut = out;
    if (!WorldCommand(command)) return 1;  // dealt with
    return g_execOn(self, command, out);
}

}  // namespace

// Replaces the start of a function with a jump. `expect` must be whole
// instructions that work from anywhere.
void* Detour(uint8_t* target, const uint8_t* expect, size_t size, void* hook)
{
    if (size < 5) return nullptr;
    auto jump = [](uint8_t* from, const void* to) {
        int32_t far_ = static_cast<int32_t>(reinterpret_cast<intptr_t>(to) - reinterpret_cast<intptr_t>(from) - 5);
        from[0] = 0xE9;
        memcpy(from + 1, &far_, 4);
    };
    __try {
        if (memcmp(target, expect, size) != 0) return nullptr;
        auto way = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        DWORD old = 0;
        if (!way || !VirtualProtect(target, size, PAGE_EXECUTE_READWRITE, &old)) return nullptr;
        memcpy(way, target, size);
        jump(way + size, target + size);
        jump(target, hook);
        for (size_t i = 5; i < size; ++i) target[i] = 0x90;
        VirtualProtect(target, size, old, &old);
        FlushInstructionCache(GetCurrentProcess(), target, size);
        return way;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool WorldGuard(uint8_t* base)
{
    if (g_saveOn) return true;
    constexpr uint32_t kImage = 0x10900000;
    static const uint8_t plain[] = {0x55, 0x8B, 0xEC, 0x6A, 0xFF};
    static const uint8_t clean[] = {0x55, 0x8B, 0xEC, 0x64, 0xA1, 0, 0, 0, 0};
    auto at = [&](uint32_t va) { return base + (va - kImage); };
    // Order matters: without the save guard there must be no loading at all.
    auto exec = reinterpret_cast<void**>(at(0x11A86EF0));
    DWORD old = 0;
    __try {
        if (*exec != at(0x10DD3A10) || memcmp(at(0x10DE1B70), plain, 5) || memcmp(at(0x10DE2EE0), plain, 5) ||
            memcmp(at(0x10DE3B00), clean, sizeof clean))
            return false;
        g_cleanOn = reinterpret_cast<CleanFn>(Detour(at(0x10DE3B00), clean, sizeof clean, reinterpret_cast<void*>(&MyClean)));
        g_loadOn = reinterpret_cast<LoadFn>(Detour(at(0x10DE2EE0), plain, 5, reinterpret_cast<void*>(&MyLoad)));
        if (!g_cleanOn || !g_loadOn || !VirtualProtect(exec, sizeof *exec, PAGE_READWRITE, &old)) return false;
        g_loadNumberAt = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(at(0x12166FF4)));
        g_execOn = reinterpret_cast<ExecFn>(*exec);
        InterlockedExchangePointer(exec, reinterpret_cast<void*>(&MyExec));
        VirtualProtect(exec, sizeof *exec, old, &old);
        g_travelOn = static_cast<uint8_t*>(Detour(at(0x10DE0D20), plain, 5, reinterpret_cast<void*>(&MyTravel)));
        if (!g_travelOn) return false;
        g_saveOn = reinterpret_cast<SaveFn>(Detour(at(0x10DE1B70), plain, 5, reinterpret_cast<void*>(&MySave)));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return g_saveOn != nullptr;
}

#ifdef BSCOOP_VIEWTEST
void WorldTestRun(const wchar_t* command) { MyExec(g_testSelf, nullptr, command, g_testOut); }
#endif

void WorldOnFrame(void* engine, bool clear)
{
    if (g_save != 1 && g_load != LoadStep::Asked && !g_testLoad) return;
    if (!engine || *static_cast<uint32_t*>(engine) != g_engine.table) return;
    if (g_testLoad.exchange(false)) {
        Log("test: loading %ls", g_testName.c_str());
        if (g_testName.compare(0, 6, L"start ") == 0 && g_testSelf) MyExec(g_testSelf, nullptr, g_testName.c_str(), g_testOut);
        else if (g_testSelf) MyExec(g_testSelf, nullptr, (L"LOADGAME " + g_testName).c_str(), g_testOut);  // as the menu does: keeps the other levels
        else CallLoad(engine, g_testName.c_str());
    }
    // A scene may have begun just after the copy was asked for; its end can be a long way off.
    const bool scene = g_midScene || (g_askedAt && GetTickCount64() - g_askedAt > 3000);
    if (g_save == 1 && clear && (SaveAllowed() || (scene && PlayerAlive()))) {
        Log("world: saving a copy for your friend%s", SaveAllowed() ? "" : ", in the middle of a scene");
        bool ok = CallSave(engine);
        g_save = ok ? 2 : 3;
        if (!ok) Log("world: the game faulted while saving");
    }
    if (g_load == LoadStep::Asked) {
        Log("world: loading the host's world");
        g_load = CallLoad(engine, kJoin) ? LoadStep::Reading : LoadStep::Failed;
    }
}

namespace {
std::atomic<uint64_t> g_ranAt{0}, g_wantedAt{0}, g_sharedAt{0}, g_heldAt{0};
std::atomic<bool> g_friendPaused{false}, g_ride{false};
constexpr uint64_t kWantLasts = 300, kShareLasts = 2000;
using PausedFn = int(__thiscall*)(void*);
PausedFn g_paused = nullptr;
bool RideWaits(uint64_t now) { return g_ride && g_friendPaused && g_sharedAt && now - g_sharedAt < kShareLasts; }

int __fastcall MyPaused(void* level, void*) { return PauseAnswer(g_paused(level), GetTickCount64()); }
}  // namespace

int PauseAnswer(int games, uint64_t now)
{
    g_ranAt = now;
    const bool held = g_heldAt && now - g_heldAt < kShareLasts;
    if (!games) return held || RideWaits(now);
    g_wantedAt = now;
    if (held) return games;
    // Without word from the co-op side the game pauses as it always did.
    bool together = g_sharedAt && now - g_sharedAt < kShareLasts;
    return together && !g_friendPaused && !g_ride ? 0 : games;
}

void PauseShare(bool together, bool friendPaused, bool ride)
{
    g_ride = ride;
    g_friendPaused = friendPaused;
    g_sharedAt = together ? GetTickCount64() : 0;
}

void PauseHold(bool on) { g_heldAt = on ? GetTickCount64() : 0; }
bool PauseHeld() { return (g_heldAt && GetTickCount64() - g_heldAt < kShareLasts) || (RideWaits(GetTickCount64()) && !PauseWanted()); }

bool PauseAsked() { return g_ranAt && GetTickCount64() - g_ranAt < 700; }
bool PauseWanted() { return g_wantedAt && GetTickCount64() - g_wantedAt < kWantLasts; }

// ULevel::IsPaused, in the level's own table.
bool PauseHook(uint8_t* base)
{
    constexpr uint32_t kSlot = 0x11A865C4 - 0x10900000, kPaused = 0x10E4FF40 - 0x10900000;
    if (g_paused) return true;
    auto slot = reinterpret_cast<void**>(base + kSlot);
    DWORD old = 0;
    __try {
        if (*slot != base + kPaused || !VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) return false;
        g_paused = reinterpret_cast<PausedFn>(*slot);
        InterlockedExchangePointer(slot, reinterpret_cast<void*>(&MyPaused));
        VirtualProtect(slot, sizeof *slot, old, &old);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

void WorldBeforeSave(void (*fn)()) { g_beforeSave = fn; }
