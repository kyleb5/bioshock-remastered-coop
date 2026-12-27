#include "menu.h"
#include "dumper.h"  // Log

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace {
using Handler = void(__cdecl*)(void* movie, const char* command, const char* args, void* user);
std::atomic<Handler> g_game{nullptr};
std::atomic<bool> g_works{false}, g_guest{false}, g_mate{false}, g_saidMate{false};
std::atomic<ULONGLONG> g_polled{0}, g_startScreen{0};
std::mutex g_goLock;
std::string g_go;                    // for the menu to do next
std::atomic<int> g_level{1}, g_newGame{0};  // the difficulty last chosen; 1 more than that once a new game starts
std::atomic<int> g_fresh{-1};        // start a new game on this difficulty, with no page of the menu involved
std::atomic<void*> g_movie{nullptr}, g_user{nullptr};  // the menu, as it last gave the game a command
std::atomic<bool> g_onMain{false};
std::atomic<bool> g_legal{false};    // the game's account or legal box is open; the menu does nothing while it is
MenuPage g_page = {};
void* g_setVariable = nullptr;

// gameswf's set_variable is a virtual method. It is only called on an object
// whose own method table lists the function that was found.
// The object handed to the listener may be a wrapper whose set_variable is
// "mov ecx,[ecx+0Ch]; jump to the same method there".
void SetText(void* movie, const char* path, const char* text)
{
    static const unsigned char forward[] = {0x55, 0x8B, 0xEC, 0x8B, 0x49, 0x0C, 0x8B, 0x01, 0x5D, 0xFF, 0x60, 0x58};
    constexpr int kSetVariable = 22;  // 0x58 / 4
    if (!movie || !g_setVariable) return;
    void** table = nullptr;
    for (int depth = 0; depth < 3 && movie; ++depth) {
        table = *static_cast<void***>(movie);
        if (table[kSetVariable] == g_setVariable) {
            using Set = void(__thiscall*)(void*, const char*, const char*);
            reinterpret_cast<Set>(g_setVariable)(movie, path, text);
            return;
        }
        if (memcmp(table[kSetVariable], forward, sizeof forward) != 0) break;
        movie = *reinterpret_cast<void**>(static_cast<char*>(movie) + 0x0C);
    }
    static bool said = false;
    if (!said) Log("menu: this menu object cannot take text (table %p)", table);
    said = true;
}


void Page(void* movie, const char* args)
{
    if (strncmp(args, "do ", 3) == 0) {
        g_polled = GetTickCount64();
        if (g_page.choose) g_page.choose(args + 3);
    } else if (strncmp(args, "poll", 4) == 0) {
        g_startScreen = GetTickCount64();
        std::string go;
        {
            std::lock_guard<std::mutex> hold(g_goLock);
            go.swap(g_go);
        }
        if (!go.empty()) Log("menu: asked for \"%s\"", go.c_str()), SetText(movie, "_root.bsGo", go.c_str());
        if (args[4] == '0') return;  // no co-op page up
        g_polled = GetTickCount64();
        if (!g_works.exchange(true)) Log("menu: co-op page is up");
        int page = atoi(args + 4);
        if (!g_page.text || (page != 2 && page != 3)) return;
        std::string password, status;
        g_page.text(page, password, status);
        SetText(movie, "_root.bsPw", password.c_str());   // the page writes these
        SetText(movie, "_root.bsSt", status.c_str());     // into its own entries
    } else if (strcmp(args, "ready") == 0) {
        Log("menu: the game loaded the CO-OP menu");
    } else if (strcmp(args, "paused") == 0) {
        SetText(movie, "_root.bsGuest", g_guest ? "1" : "0");  // the screen arranges itself by it next
        g_saidMate = g_mate.load();
        SetText(movie, "_root.bsMate", g_saidMate ? "1" : "0");
    }
}

void __cdecl Listen(void* movie, const char* command, const char* args, void* user)
{
    if (command && strcmp(command, "BsCoop") == 0) {
        if (args) Page(movie, args);
        return;
    }
    if (command) {
        g_movie = movie, g_user = user;
#ifdef BSCOOP_VIEWTEST
        if (!args || !strstr(args, "Trace")) Log("menu says: %s %.80s", command, args ? args : "");
#endif
        static const char* const kLevels[] = {"EasyModeSelected", "NormalModeSelected", "HardModeSelected", "ExtremeModeSelected"};
        for (int i = 0; i < 4; ++i) if (strcmp(command, kLevels[i]) == 0) g_level = i;
        if (args && strstr(args, "Command=EnteredMainMenu")) g_onMain = true;
        if (args && (strstr(args, "Command=LeftMainMenu") || strstr(args, "LevelLoadingScreenStarted"))) g_onMain = false;
        if (args && strstr(args, "inputcontext DNAUIActive")) g_legal = strstr(args, "pushinput") != nullptr;
        if (args && strcmp(command, "RunConsoleCommand") == 0 && strstr(args, "open 0-lighthouse")) g_newGame = g_level + 1;
    }
    if (Handler game = g_game) game(movie, command, args, user);
}

bool Contains(const unsigned char* from, size_t n, const void* what, size_t len)
{
    for (size_t i = 0; i + len <= n; ++i)
        if (memcmp(from + i, what, len) == 0) return true;
    return false;
}
}  // namespace

void* FindSetVariable(const unsigned char* image, size_t size)
{
    static const char tag[] = "error: NULL passed to set_variable('%s', NULL)\n";
    for (size_t s = 0; s + sizeof tag <= size; ++s) {
        if (memcmp(image + s, tag, sizeof tag) != 0) continue;
        unsigned char push[5] = {0x68};
        uint32_t address = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(image + s));
        memcpy(push + 1, &address, 4);
        for (size_t c = 0x200; c + 0x100 <= size; ++c) {
            if (image[c] != 0x68 || memcmp(image + c, push, sizeof push) != 0) continue;
            size_t start = c;  // functions are separated by int3 padding
            while (c - start < 0x100 && !(image[start] == 0x55 && image[start - 1] == 0xCC)) --start;
            if (image[start] != 0x55) continue;
            // The 8-bit overload builds both strings with the same constructor.
            uintptr_t first = 0;
            int calls = 0;
            for (size_t i = c + 10; i < c + 0x60 && calls < 3; ++i) {
                if (image[i] != 0xE8) continue;
                int32_t rel;
                memcpy(&rel, image + i + 1, 4);
                uintptr_t target = i + 5 + rel;
                if (target >= size) continue;
                // the first call after the message is the printer itself
                if (++calls == 2) first = target;
                else if (calls == 3 && target == first) return const_cast<unsigned char*>(image + start);
                i += 4;
            }
        }
    }
    return nullptr;
}

void** FindMenuSlot(const unsigned char* image, size_t size)
{
    static const char tag[] = "FSCommand:";  // compared with its final zero
    void** found = nullptr;
    for (size_t s = 0; s + sizeof tag <= size; ++s) {
        if (memcmp(image + s, tag, sizeof tag) != 0) continue;
        uint32_t address = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(image + s));
        // push 10 / push "FSCommand:" ... add esp,12 / test eax,eax / jne / cmp [slot],eax
        unsigned char lead[7] = {0x6A, 0x0A, 0x68};
        memcpy(lead + 3, &address, 4);
        static const unsigned char test[] = {0x83, 0xC4, 0x0C, 0x85, 0xC0, 0x75};
        for (size_t c = 0; c + 48 <= size; ++c) {
            if (image[c] != lead[0] || memcmp(image + c, lead, sizeof lead) != 0) continue;
            for (size_t t = c + sizeof lead; t < c + 24; ++t) {
                if (memcmp(image + t, test, sizeof test) != 0 || image[t + 7] != 0x39 || image[t + 8] != 0x05)
                    continue;
                uint32_t slot;
                memcpy(&slot, image + t + 9, 4);
                uintptr_t base = reinterpret_cast<uintptr_t>(image);
                if (slot < base || slot > base + size - sizeof(void*)) return nullptr;
                void** here = reinterpret_cast<void**>(static_cast<uintptr_t>(slot));
                if (found && found != here) return nullptr;  // ambiguous: leave the game alone
                found = here;
                break;
            }
        }
    }
    return found;
}

void MenuGo(const char* what)
{
    std::lock_guard<std::mutex> hold(g_goLock);
    g_go = what;
}
// The same commands the difficulty screen gives, in its order.
void MenuFresh(int level) { g_fresh = level; }
void MenuOnFrame()
{
    int level = g_fresh.exchange(-1);
    Handler game = g_game;
    void *movie = g_movie, *user = g_user;
    if (level < 0 || level > 3 || !game || !movie) return;
    auto run = [&](const char* line) { game(movie, "RunConsoleCommand", line, user); };
    if (g_legal.exchange(false)) run("Command=popinputcontext DNAUIActive"), run("Command=CloseDnaPage");
    static const char* const kLevels[] = {"EasyModeSelected", "NormalModeSelected", "HardModeSelected", "ExtremeModeSelected"};
    run("Command=LeftMainMenu");
    run("Command=SELECTEDNEWGAME");
    run("Command=SetMouseVisibility FALSE");
    game(movie, kLevels[level], "", user);
    game(movie, "TriggerEffectEvent", "Event=UIStartedNewGame, Tag=", user);
    run("Command=PlayMovie FadeOut");
    run("Command=open 0-lighthouse");
    game(movie, "BeganGameFromFrontEnd", "", user);
    Log("menu: started a new game, difficulty %d", level);
}
bool MenuStartScreen() { return GetTickCount64() - g_startScreen < 1000; }
int MenuNewGame() { return g_newGame.exchange(0) - 1; }
void MenuSetGuest(bool guest) { g_guest = guest; }
void MenuSetMate(bool mate) { g_mate = mate; }
bool MenuSaysMate() { return g_saidMate; }
void MenuSetPage(const MenuPage& page) { g_page = page; }
void MenuSetSetter(void* setVariable) { g_setVariable = setVariable; }
bool MenuOnMain() { return g_onMain && !g_legal; }
bool MenuPageWorks() { return g_works; }
bool MenuPageShowing() { return GetTickCount64() - g_polled < 500; }

static std::atomic<bool> g_hooked{false};
bool MenuHooked() { return g_hooked; }

void MenuHookTick()
{
    static void** slot = nullptr;
    static bool looked = false, installed = false;
    if (!looked) {
        looked = true;
        auto image = reinterpret_cast<const unsigned char*>(GetModuleHandleW(nullptr));
        auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
        auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(image + dos->e_lfanew);
        slot = FindMenuSlot(image, nt->OptionalHeader.SizeOfImage);
        g_setVariable = FindSetVariable(image, nt->OptionalHeader.SizeOfImage);
        if (!slot) Log("menu: command handler not found, the CO-OP menu entry will not respond");
        if (!g_setVariable) Log("menu: set-text function not found, the page will show no status");
    }
    if (!slot) return;
    void* current = *slot;
    if (!current || current == reinterpret_cast<void*>(&Listen)) return;
    g_game = reinterpret_cast<Handler>(current);
    InterlockedExchangePointer(slot, reinterpret_cast<void*>(&Listen));
    if (!installed) Log("menu: listening for the CO-OP entry");
    installed = true;
    g_hooked = true;
}
