// Checks the menu listener against the real game program, mapped as data with
// its addresses fixed up but never run, and against a stand-in handler slot.
#include "../src/menu.h"
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>

void Log(const char* fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    vprintf(fmt, a);
    va_end(a);
    putchar('\n');
}

// A stand-in for the game inside this program: the same instructions around a
// handler slot, so the listener can be clicked without the game.
static char fakeTag[] = "FSCommand:";
static unsigned char fakeCode[64];
static void* fakeSlot;
static int forwarded;
static std::string chosen, written;
static void Choose(const char* what) { chosen = what; }
static void Text(int page, std::string& a, std::string& b) { a = "pw" + std::to_string(page); b = "st"; }
static void __fastcall FakeSet(void*, void*, const char* path, const char* value) { written += std::string(path) + "=" + value + ";"; }
// The real wrapper's forwarding method, byte for byte; only ever compared.
static unsigned char fakeForward[] = {0x55, 0x8B, 0xEC, 0x8B, 0x49, 0x0C, 0x8B, 0x01, 0x5D, 0xFF, 0x60, 0x58};
static void* innerTable[40];
static void** inner = innerTable;
static void* outerTable[40];
static struct { void** table; int a, b; void* movie; } fakeMovie = {outerTable, 0, 0, &inner};
static void __cdecl GameHandler(void*, const char*, const char*, void*) { ++forwarded; }

static int Behaviour()
{
    unsigned char* c = fakeCode;
    auto word = [&](const void* p) { memcpy(c, &p, 4); c += 4; };
    auto bytes = [&](std::initializer_list<unsigned char> b) { for (unsigned char x : b) *c++ = x; };
    bytes({0x6A, 0x0A, 0x68});
    word(fakeTag);
    bytes({0x53, 0xFF, 0x15, 0, 0, 0, 0, 0x83, 0xC4, 0x0C, 0x85, 0xC0, 0x75, 0x10, 0x39, 0x05});
    word(&fakeSlot);

    int failures = 0;
    auto check = [&](bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; };
    using Handler = void(__cdecl*)(void*, const char*, const char*, void*);
    auto send = [&](const char* name) { reinterpret_cast<Handler>(fakeSlot)(nullptr, name, "open", nullptr); };

    MenuHookTick();
    check(fakeSlot == nullptr, "waits until the game has set its own handler");
    fakeSlot = reinterpret_cast<void*>(&GameHandler);
    MenuHookTick();
    check(fakeSlot != reinterpret_cast<void*>(&GameHandler), "listener installed");
    auto page = [&](const char* args) { reinterpret_cast<Handler>(fakeSlot)(&fakeMovie, "BsCoop", args, nullptr); };
    innerTable[22] = reinterpret_cast<void*>(&FakeSet);
    outerTable[22] = fakeForward;
    MenuSetPage({Choose, Text});
    MenuSetSetter(reinterpret_cast<void*>(&FakeSet));
    send("RunConsoleCommand");
    check(forwarded == 1 && chosen.empty(), "the game's own commands still reach the game");
    page("ready");
    check(forwarded == 1 && !MenuPageWorks(), "loading the menu is not passed to the game");
    page("poll1");
    check(MenuPageWorks() && MenuPageShowing() && written.empty(), "the page is known to be up");
    page("poll2");
    check(written == "_root.bsPw=pw2;_root.bsSt=st;", "hosting page gets its text through the wrapper");
    written.clear();
    page("poll3");
    check(written == "_root.bsPw=pw3;_root.bsSt=st;", "join page gets its text");
    written.clear();
    page("paused");
    check(written == "_root.bsGuest=0;_root.bsMate=0;", "the pause menu is told this player is not a guest");
    written.clear();
    MenuSetGuest(true);
    page("paused");
    check(written == "_root.bsGuest=1;_root.bsMate=0;", "and when they are");
    written.clear();
    MenuSetGuest(false);
    MenuSetMate(true);
    check(!MenuSaysMate(), "a friend who comes while the pause menu is up does not change what it says");
    page("paused");
    check(written == "_root.bsGuest=0;_root.bsMate=1;" && MenuSaysMate(), "a host with a friend there gets GO TO FRIEND");
    MenuSetMate(false);
    check(MenuSaysMate(), "nor does one who leaves");
    page("paused");
    check(!MenuSaysMate(), "until it is opened again");
    written.clear();
    check(MenuNewGame() < 0, "no new game yet");
    MenuGo("continue");
    page("poll0");
    page("poll0");
    check(written == "_root.bsGo=continue;" && MenuStartScreen(), "the menu is told once what to do");
    auto game = [&](const char* name, const char* args) { reinterpret_cast<Handler>(fakeSlot)(const_cast<char*>("menu"), name, args, nullptr); };
    int had = forwarded;
    game("HardModeSelected", "");
    game("RunConsoleCommand", "Command=open 0-lighthouse");
    check(MenuNewGame() == 2 && MenuNewGame() < 0 && forwarded == had + 2, "a new game and its difficulty are seen, and still reach the game");
    MenuFresh(2);
    MenuOnFrame();
    MenuOnFrame();
    check(MenuNewGame() < 0 && forwarded == had + 10, "a friend's new game gives the game its commands, once");
    forwarded = had;
    page("do host");
    check(chosen == "host" && forwarded == 1, "a chosen entry reaches the mod");
    page("do invite");
    check(chosen == "invite", "Invite Friend reaches the mod");
    fakeSlot = reinterpret_cast<void*>(&GameHandler);
    MenuHookTick();
    page("do join");
    check(chosen == "join", "listens again if the game resets its handler");
    return failures;
}

int wmain(int argc, wchar_t** argv)
{
    const wchar_t* game = argc > 1 ? argv[1]
        : L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\BioShock Remastered\\Build\\Final\\BioshockHD.exe";
    HMODULE m = LoadLibraryExW(game, nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!m) {
        printf("could not map the game (%lu)\n", GetLastError());
        return 1;
    }
    auto image = reinterpret_cast<const unsigned char*>(m);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
        image + reinterpret_cast<const IMAGE_DOS_HEADER*>(image)->e_lfanew);
    void** slot = FindMenuSlot(image, nt->OptionalHeader.SizeOfImage);
    printf("%s: command slot %s", slot ? "ok" : "FAIL", slot ? "found" : "not found");
    if (slot) printf(" at image+0x%zX", reinterpret_cast<const unsigned char*>(slot) - image);
    printf("\n");
    void* set = FindSetVariable(image, nt->OptionalHeader.SizeOfImage);
    size_t at = set ? reinterpret_cast<const unsigned char*>(set) - image : 0;
    // 0x110DE980 in the file, whose preferred base is 0x10900000
    // the wrapper class the game really hands over (table at file address 0x11AB9778)
    if (set) {
        void* const* wrapper = reinterpret_cast<void* const*>(image + 0x11B9778);
        bool same = memcmp(wrapper[22], fakeForward, sizeof fakeForward) == 0;
        printf("%s: the game's wrapper forwards set-text as expected\n", same ? "ok" : "FAIL");
        if (!same) return 1;
    }
    printf("%s: set-text function at image+0x%zX\n", at == 0x7DE980 ? "ok" : "FAIL", at);
    FreeLibrary(m);
    int failures = Behaviour() + !slot + (at != 0x7DE980);
    printf("%d failure(s)\n", failures);
    return failures;
}
