// Stands in for the game: loads the proxy and creates DirectInput through it.
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <share.h>
#include "../src/logtext.h"

// A miniature fake of the engine's lists, with its own made-up layout.
struct Entry { int index; int flags; void* next; wchar_t text[32]; };
struct Obj { void* vtbl; int pad; int name; Obj* outer; Obj* cls; int pad2; int offset; };
static int vt = 0x12345678;
static Entry* g_names[64];
static Obj* g_slots[2048];
struct { Obj** data; int num; int max; } g_objects;
static int g_nameCount;

static int Name(const wchar_t* s)
{
    Entry* e = new Entry{g_nameCount, 0, nullptr, {}};
    wcscpy_s(e->text, s);
    g_names[g_nameCount] = e;
    return g_nameCount++;
}

static Obj* Make(const wchar_t* name, Obj* cls, Obj* outer, int offset = 0)
{
    Obj* o = new Obj{&vt, 0, Name(name), outer, cls, 0, offset};
    if (!cls) o->cls = o;
    g_slots[g_objects.num++] = o;
    return o;
}

static void BuildFakeEngine()
{
    g_objects = {g_slots, 0, 2048};
    Name(L"None"); Name(L"ByteProperty"); Name(L"IntProperty");
    Obj* core = Make(L"Core", nullptr, nullptr);
    Obj* cls = core;  // Core is made first, so it becomes Class below
    cls = Make(L"Class", nullptr, core);
    core->cls = Make(L"Package", cls, core);
    Obj* fp = Make(L"FloatProperty", cls, core);
    Obj* object = Make(L"Object", cls, core);
    Obj* vec = Make(L"Vector", cls, object);
    Make(L"X", fp, vec, 0); Make(L"Y", fp, vec, 4); Make(L"Z", fp, vec, 8);
    Obj* actor = Make(L"Actor", cls, object);
    Make(L"Location", fp, actor, 0x1C4);
    Make(L"Rotation", fp, actor, 0x1D0);
    Obj* sp = Make(L"StructProperty", cls, core);
    for (int i = 0; i < g_objects.num; ++i)
        if (g_slots[i]->offset >= 0x1C4) g_slots[i]->cls = sp;
    Obj* playerClass = Make(L"ShockPlayer", cls, object);
    Obj* level = Make(L"1-Welcome", core->cls, nullptr);
    Obj* player = Make(L"ShockPlayer", playerClass, level);
    char* big = new char[0x200]();
    memcpy(big, player, sizeof(Obj));
    float pos[3] = {100.5f, -20.0f, 7.0f};
    int rot[3] = {0, 16384, 0};
    memcpy(big + 0x1C4, pos, sizeof pos);
    memcpy(big + 0x1D0, rot, sizeof rot);
    g_slots[g_objects.num - 1] = reinterpret_cast<Obj*>(big);
    Obj* op = Make(L"ObjectProperty", cls, core);
    Obj* controllerBase = Make(L"Controller", cls, object);
    Make(L"Pawn", op, controllerBase, 0x1E0);
    Obj* controllerClass = Make(L"ShockPlayerController", cls, object);
    Obj* controller = Make(L"ShockPlayerController", controllerClass, level);
    char* ctl = new char[0x200]();
    memcpy(ctl, controller, sizeof(Obj));
    void* body = big;
    memcpy(ctl + 0x1E0, &body, sizeof body);
    g_slots[g_objects.num - 1] = reinterpret_cast<Obj*>(ctl);
    Obj* leftover = Make(L"ShockPlayer", playerClass, level);
    char* old = new char[0x200]();
    memcpy(old, leftover, sizeof(Obj));
    g_slots[g_objects.num - 1] = reinterpret_cast<Obj*>(old);
    int filler = Name(L"Filler");
    while (g_objects.num < 1500)
        g_slots[g_objects.num++] = new Obj{&vt, 0, filler, core, object, 0, 0};
}

static bool Holds(const wchar_t* file, const char* what)
{
    FILE* f = _wfsopen(file, L"rb", _SH_DENYNO);
    if (!f) return false;
    static char all[1 << 20];
    size_t n = fread(all, 1, sizeof all - 1, f);
    fclose(f);
    all[n] = 0;
    return strstr(all, what) != nullptr;
}

int main()
{
    // Everything the mod writes is beside its DLL, which is beside this program.
    wchar_t folder[MAX_PATH];
    GetModuleFileNameW(nullptr, folder, MAX_PATH);
    *wcsrchr(folder, L'\\') = 0;
    SetCurrentDirectoryW(folder);
    FILE* f = nullptr;
    DeleteFileW(L"bscoop-last.log");
    if (_wfopen_s(&f, L"bscoop.log", L"w") == 0) fputs("from the time before", f), fclose(f);
    WritePrivateProfileStringW(L"start", L"tries", L"1", L".\\bscoop.ini");
    HMODULE dll = LoadLibraryW(L".\\dinput8.dll");
    if (!dll) { printf("load failed: %lu\n", GetLastError()); return 1; }

    using Fn = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
    auto create = reinterpret_cast<Fn>(GetProcAddress(dll, "DirectInput8Create"));
    if (!create) { printf("export missing\n"); return 1; }

    // IID_IDirectInput8W
    const GUID iid = {0xBF798031, 0x483A, 0x4DA2, {0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00}};
    IUnknown* di = nullptr;
    HRESULT hr = create(GetModuleHandleW(nullptr), 0x0800, iid, reinterpret_cast<void**>(&di), nullptr);
    printf("DirectInput8Create: 0x%08lX, object %s\n", hr, di ? "created" : "missing");
    if (di) di->Release();

    BuildFakeEngine();
    auto dump = reinterpret_cast<BOOL (*)()>(GetProcAddress(dll, "BsDumpNow"));
    bool dumped = dump && dump();
    printf("dump: %s\n", dumped ? "ok" : "failed");
    auto track = reinterpret_cast<BOOL (*)()>(GetProcAddress(dll, "BsTrackNow"));
    printf("track: %s\n", track && track() ? "ok" : "failed");
    HMODULE steam = LoadLibraryW(L".\\fake\\steam_api.dll");
    if (!steam) { printf("fake steam missing\n"); return 1; }
    reinterpret_cast<void (*)()>(GetProcAddress(dll, "BsLobbyStart"))();
    reinterpret_cast<void (*)()>(GetProcAddress(steam, "SteamAPI_RunCallbacks"))();
    reinterpret_cast<void (*)()>(GetProcAddress(dll, "BsLobbyPoll"))();
    // The same test again, triggered through the command file.
    FILE* cmd = nullptr;
    fopen_s(&cmd, "bscoop-cmd.txt", "w");
    if (cmd) { fputs("lobby", cmd); fclose(cmd); }
    Sleep(500);
    reinterpret_cast<void (*)()>(GetProcAddress(steam, "SteamAPI_RunCallbacks"))();
    Sleep(300);  // give the mod thread time to write its lines
    int bad = 0;
    auto check = [&](bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); bad += !ok; };
    check(Holds(L"bscoop-last.log", "from the time before") && !Holds(L"bscoop.log", "from the time before") && Holds(L"bscoop.log", "loaded into"),
          "a new log for each start, and the last one is kept");
    check(GetFileAttributesW(L"bscoop-cmd.txt") != INVALID_FILE_ATTRIBUTES, "the test commands are not for players");
    DeleteFileW(L"bscoop-cmd.txt");
    check(GetPrivateProfileIntW(L"start", L"tries", 0, L".\\bscoop.ini") == 2, "a launch counts as failed until the menu is up");
    WritePrivateProfileStringW(L"start", L"tries", L"0", L".\\bscoop.ini");
    LogNames names;
    names.Home("C:\\Users\\somebody"), names.Friend("Ann"), names.Friend("a");
    check(names.Clean("saves are in c:\\users\\Somebody\\Documents") == "saves are in %USERPROFILE%\\Documents", "no account name in the log");
    check(names.Clean("co-op: Ann joined; Annex, a banana") == "co-op: friend joined; Annex, friend banana", "nor a friend's");
    return SUCCEEDED(hr) && di && !bad ? 0 : 1;
}
