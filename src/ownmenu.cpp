#include "ownmenu.h"

#include "dumper.h"
#include "menupatch.h"
#include <mutex>

namespace {
using namespace menupatch;
std::wstring g_copy;   // set when the game first asks, and not changed after
std::string g_copyA;

template <class C>
bool IsMenu(const C* path)
{
    static const char name[] = "pausepc.swf";
    const size_t n = sizeof name - 1;
    if (!path) return false;
    size_t len = 0;
    while (path[len]) ++len;
    if (len < n || (len > n && path[len - n - 1] != '\\' && path[len - n - 1] != '/')) return false;
    for (size_t i = 0; i < n; ++i) {
        C c = path[len - n + i];
        if (c >= 'A' && c <= 'Z') c = static_cast<C>(c + 32);
        if (c != static_cast<C>(name[i])) return false;
    }
    return true;
}

void (*g_ask)() = nullptr;
bool Ours()
{
    static std::once_flag once;
    std::call_once(once, [] {
        if (g_ask) g_ask();
        if (!g_copy.empty()) Log("menu: the game reads the mod's copy");
    });
    return !g_copy.empty();
}
const wchar_t* Which(const wchar_t* path) { return IsMenu(path) && Ours() ? g_copy.c_str() : path; }
const char* Which(const char* path) { return IsMenu(path) && Ours() && !g_copyA.empty() ? g_copyA.c_str() : path; }

decltype(&CreateFileW) g_createW = CreateFileW;
decltype(&CreateFileA) g_createA = CreateFileA;
decltype(&GetFileAttributesExW) g_attributesW = GetFileAttributesExW;
decltype(&GetFileAttributesExA) g_attributesA = GetFileAttributesExA;
using OpenW = FILE*(__cdecl*)(const wchar_t*, const wchar_t*);
using OpenA = FILE*(__cdecl*)(const char*, const char*);
OpenW g_openW = nullptr;
OpenA g_openA = nullptr;

HANDLE WINAPI CreateW(LPCWSTR p, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES s, DWORD how, DWORD flags, HANDLE like)
{
    return g_createW(access & (GENERIC_WRITE | GENERIC_ALL) ? p : Which(p), access, share, s, how, flags, like);
}
HANDLE WINAPI CreateA(LPCSTR p, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES s, DWORD how, DWORD flags, HANDLE like)
{
    return g_createA(access & (GENERIC_WRITE | GENERIC_ALL) ? p : Which(p), access, share, s, how, flags, like);
}
BOOL WINAPI AttributesW(LPCWSTR p, GET_FILEEX_INFO_LEVELS level, LPVOID out) { return g_attributesW(Which(p), level, out); }
BOOL WINAPI AttributesA(LPCSTR p, GET_FILEEX_INFO_LEVELS level, LPVOID out) { return g_attributesA(Which(p), level, out); }
FILE* __cdecl FileW(const wchar_t* p, const wchar_t* mode) { return g_openW(mode && mode[0] == L'r' ? Which(p) : p, mode); }
FILE* __cdecl FileA(const char* p, const char* mode) { return g_openA(mode && mode[0] == 'r' ? Which(p) : p, mode); }

// Puts ours in the program's own list of the functions it calls.
template <class F>
bool Swap(const char* name, F ours, F* theirs)
{
    BYTE* base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;
    for (auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; ++d) {
        if (!d->OriginalFirstThunk || !d->FirstThunk) continue;
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->OriginalFirstThunk);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            if (strcmp(reinterpret_cast<const char*>(reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData)->Name), name)) continue;
            DWORD old = 0;
            if (!VirtualProtect(slots, sizeof *slots, PAGE_READWRITE, &old)) return false;
            *theirs = reinterpret_cast<F>(slots->u1.Function);
            slots->u1.Function = reinterpret_cast<ULONG_PTR>(ours);
            VirtualProtect(slots, sizeof *slots, old, &old);
            return true;
        }
    }
    return false;
}
}  // namespace

bool OwnMenuPrepare(HMODULE self, const wchar_t* gamesMenu, const wchar_t* copy)
{
    Patch menu;
    Bytes now, made;
    if (!menu.Open(Inside(self, 102))) return Log("menu: the mod's file is damaged"), false;
    if (!Read(gamesMenu, now)) return Log("menu: the game's menu file could not be read"), false;
    if (IsHash(now, menu.hashAfter)) return Log("menu: CO-OP is in the game's own file"), true;  // by the installer
    if (!IsHash(now, menu.hashBefore)) return Log("menu: the game's menu file is changed by something else; CO-OP gets a button of its own"), false;
    if (!Read(copy, made) || !IsHash(made, menu.hashAfter)) {
        if (!menu.Apply(now, made)) return Log("menu: the copy could not be made"), false;
        if (!Write(copy, made.data(), made.size())) return Log("menu: the copy could not be written (error %lu)", GetLastError()), false;
        Log("menu: made a copy with CO-OP in it; the game's file is as it was");
    }
    // The 8-bit functions need a name they can spell.
    char narrow[MAX_PATH] = {};
    wchar_t brief[MAX_PATH] = {};
    BOOL lost = FALSE;
    WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, copy, -1, narrow, MAX_PATH, nullptr, &lost);
    if (lost && GetShortPathNameW(copy, brief, MAX_PATH)) WideCharToMultiByte(CP_ACP, 0, brief, -1, narrow, MAX_PATH, nullptr, nullptr);
    g_copyA = narrow;
    g_copy = copy;
    return true;
}

void OwnMenuServe(void (*ask)())
{
    g_ask = ask;
    Swap("CreateFileW", &CreateW, &g_createW);
    Swap("CreateFileA", &CreateA, &g_createA);
    Swap("GetFileAttributesExW", &AttributesW, &g_attributesW);
    Swap("GetFileAttributesExA", &AttributesA, &g_attributesA);
    Swap("_wfopen", &FileW, &g_openW);
    Swap("fopen", &FileA, &g_openA);
}
