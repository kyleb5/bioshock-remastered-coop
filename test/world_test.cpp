// Saving, checking and loading a world with a pretend engine and temporary folders.
#include "../src/world.h"
#include "../src/dumper.h"

#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>

// The game itself is not here.
bool Peek(void*, uint32_t, uint32_t) { return false; }
uint32_t FindObject(const char*, const char*) { return 0; }

void Log(const char* fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    printf("    ");
    vprintf(fmt, a);
    printf("\n");
    va_end(a);
}

static bool allowed = false;
bool SaveAllowed() { return allowed; }
static bool alive = true;
bool PlayerAlive() { return alive; }

static std::wstring saves, backups;
static int saved = 0;
static bool crash = false;
static std::wstring told;
static std::vector<uint8_t> content;
struct Engine { uint32_t table; uint8_t rest[0x300]; } engine = {0x1234, {}};

static std::vector<uint8_t> Read(const std::wstring& path)
{
    std::vector<uint8_t> b;
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return b;
    for (int c; (c = fgetc(f)) != EOF;) b.push_back(static_cast<uint8_t>(c));
    fclose(f);
    return b;
}
static void Put(const std::wstring& path, const std::vector<uint8_t>& b)
{
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") || !f) return;
    fwrite(b.data(), 1, b.size(), f);
    fclose(f);
}

static void __fastcall Save(void* self, void*, const wchar_t* name, int a, int b)
{
    if (crash) *reinterpret_cast<volatile int*>(4) = 1;
    if (self != &engine || a != 0 || b != 1) return;
    ++saved;
    Put(saves + L"\\" + name + L".bsb", content);
}
static void* __fastcall Assign(void* self, void*, const wchar_t* text)
{
    if (self == reinterpret_cast<uint8_t*>(&engine) + 0x1E8) told = text;
    return self;
}

static int failures;
static void Check(bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; }

int main()
{
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    std::wstring root = std::wstring(temp) + L"bscoop-world-" + std::to_wstring(GetCurrentProcessId());
    saves = root + L"\\saves";
    backups = root + L"\\backups";
    CreateDirectoryW(root.c_str(), nullptr);
    CreateDirectoryW(saves.c_str(), nullptr);
    content.assign(5000, 7);
    memcpy(content.data(), "RGMH", 4);
    std::vector<uint8_t> mine(300, 9);
    Put(saves + L"\\AutoSave_MainGame.bsb", mine);

    WorldEngine e;
    e.save = reinterpret_cast<decltype(e.save)>(&Save);
    e.assign = reinterpret_cast<decltype(e.assign)>(&Assign);
    e.table = 0x1234;
    WorldInit(e, saves.c_str(), backups.c_str());

    std::vector<uint8_t> got;
    Check(WorldSaved(0, got) == WorldStep::Idle, "nothing happens unasked");
    WorldAskSave();
    WorldOnFrame(&engine, true);
    Check(saved == 0 && WorldSaved(100, got) == WorldStep::Waiting, "waits while the game would not allow a save");
    allowed = true;
    WorldOnFrame(&engine, false);
    Check(saved == 0, "waits while the friend's body is in the level");
    uint32_t other[200] = {99};
    WorldOnFrame(other, true);
    Check(saved == 0, "never calls into anything but the engine");
    WorldOnFrame(&engine, true);
    WorldOnFrame(&engine, true);
    Check(saved == 1, "saves once");
    Check(WorldSaved(200, got) == WorldStep::Waiting, "lets the file settle");
    Check(WorldSaved(800, got) == WorldStep::Done && got == content, "reads the whole save");
    Check(GetFileAttributesW((saves + L"\\BsCoopShare.bsb").c_str()) == INVALID_FILE_ATTRIBUTES &&
          Read(saves + L"\\AutoSave_MainGame.bsb") == mine, "removes its own file and leaves the player's alone");

    allowed = false;
    alive = false;
    WorldAskSave(true);
    WorldOnFrame(&engine, true);
    Check(saved == 1, "never saves a dead player for a friend");
    alive = true;
    WorldOnFrame(&engine, true);
    Check(saved == 2 && WorldSaved(820, got) == WorldStep::Waiting && WorldSaved(1500, got) == WorldStep::Done,
          "a friend can come in the middle of a scene");
    allowed = true;

    crash = true;
    WorldAskSave();
    WorldOnFrame(&engine, true);
    Check(WorldSaved(900, got) == WorldStep::Failed && WorldSaved(950, got) == WorldStep::Idle, "a fault while saving is survived");
    crash = false;
    content[0] = 'X';
    WorldAskSave();
    WorldOnFrame(&engine, true);
    WorldSaved(1000, got);
    Check(WorldSaved(1600, got) == WorldStep::Failed, "a file that is not a save is refused");
    content[0] = 'R';

    std::vector<uint8_t> junk(500, 1);
    Check(!WorldAskLoad(junk), "junk from the other side is never loaded");
    // Copies from before: the first and the ten newest stay, and what is not one is left alone.
    auto old = [&](int day) { wchar_t n[40]; swprintf_s(n, L"\\200101%02d-120000", day); return backups + n; };
    CreateDirectoryW(backups.c_str(), nullptr);
    for (int day = 1; day <= 15; ++day) CreateDirectoryW(old(day).c_str(), nullptr), CopyFileW((saves + L"\\AutoSave_MainGame.bsb").c_str(), (old(day) + L"\\one.bsb").c_str(), FALSE);
    CopyFileW((saves + L"\\AutoSave_MainGame.bsb").c_str(), (old(3) + L"\\notes.txt").c_str(), FALSE);
    CreateDirectoryW((backups + L"\\my own copy").c_str(), nullptr);
    Check(WorldBackUp() && WorldAskLoad(content), "a real save is taken");
    auto kept = [&](const std::wstring& at) { return GetFileAttributesW(at.c_str()) != INVALID_FILE_ATTRIBUTES; };
    Check(kept(old(1) + L"\\one.bsb") && !kept(old(2)) && !kept(old(6)) && kept(old(7) + L"\\one.bsb") && kept(old(15)), "the first copy and the ten newest stay");
    Check(kept(old(3) + L"\\notes.txt") && kept(backups + L"\\my own copy"), "nothing that is not such a copy is removed");
    const std::wstring joined = saves + L"\\BsCoopJoin.bsb";
    auto there = [&] { return GetFileAttributesW(joined.c_str()) != INVALID_FILE_ATTRIBUTES; };
    Check(!there() && WorldMaySave(L"mine"), "nothing is in the save folder yet, and saving still works");
    WIN32_FIND_DATAW d;
    HANDLE find = FindFirstFileW((backups + L"\\202*").c_str(), &d);
    Check(find != INVALID_HANDLE_VALUE && Read(backups + L"\\" + d.cFileName + L"\\AutoSave_MainGame.bsb") == mine,
          "the player's own saves are backed up first");
    std::wstring copy = backups + L"\\" + d.cFileName;
    FindClose(find);
    WorldOnFrame(&engine, true);
    Check(told == L"BsCoopJoin", "the game is told to load it by name");
    WorldBeforeLoad(L"BsCoopJoin");
    Check(there() && Read(joined) == content, "the file is there while the game reads it");
    Check(!WorldMaySave(L"AutoSave_MainGame"), "an autosave during the load is stopped");
    WorldAfterLoad(L"BsCoopJoin");
    Check(!there() && WorldLoading() == LoadStep::Read, "and gone right after");
    Check(!WorldMaySave(L"QuickSave") && !WorldMaySave(L"anything") && WorldNews() && !WorldNews(),
          "no save of any kind in the host's world, and the player is told");
    WorldCommand(L"SAVEGAME x");
    WorldCommand(L"PUSHINPUTCONTEXT NullInput");
    Check(!WorldMaySave(L"QuickSave"), "other commands do not turn saving on");
    Check(WorldMayLoad(L"mine"), "without the friend there, loading is this player's own business");
    WorldNews();
    WorldVisiting(true);
    Check(!WorldMaySave(L"AutoSave_MainGame") && !WorldNews(), "the game's own autosave is stopped without a word");
    Check(!WorldMayLoad(L"mine") && WorldNews() && WorldIsHosts(), "with the friend, only the host can load, and the player is told");
    Check(!WorldCommand(L"LOADGAME mine") && !WorldCommand(L"LOADGAMEFROMINDEX 0") && !WorldCommand(L" NativeQuickLoad"),
          "from the menu or with the quick load key");
    Check(WorldCommand(L"LOADGAME BsCoopJoin") && WorldMayLoad(L"BsCoopJoin") && WorldCommand(L"PauseGame"),
          "the host's world still loads, and other commands work");
    WorldBeforeLoad(L"BsCoopJoin");
    Check(there() && Read(joined) == content, "dying can load the host's level again");
    WorldAfterLoad(L"BsCoopJoin");
    Check(!WorldMenuReady(), "the main menu has not been reached yet");
    WorldCommand(L"EnteredMainMenu");
    Check(WorldMenuReady(), "until the game says so");
    Check(WorldMayLoad(L"mine") && WorldCommand(L"LOADGAME mine"), "at the main menu they can load again");
    Check(WorldMaySave(L"QuickSave") && !WorldIsHosts(), "back at the main menu, saving works again");
    WorldCommand(L"open 0-lighthouse");
    Check(WorldMaySave(L"AutoSave_MainGame") && !WorldIsHosts(), "a new game of their own saves as always");
    Check(WorldAskFresh() && WorldMaySave(L"QuickSave"), "asked to start a new game with the host");
    WorldCommand(L"open 0-lighthouse");
    Check(WorldIsHosts() && WorldLoading() == LoadStep::Read && !WorldMaySave(L"AutoSave_MainGame"), "which is the host's from the start: nothing is saved");
    WorldCommand(L"EnteredMainMenu");
    WorldCommand(L"open 0-lighthouse");
    Check(!WorldIsHosts() && WorldMaySave(L"AutoSave_MainGame"), "and the next one is their own again");
    WorldBeforeLoad(L"BsCoopJoin"); WorldAfterLoad(L"BsCoopJoin");
    WorldBeforeLoad(L"AutoSave_MainGame");
    Check(WorldMaySave(L"QuickSave"), "and after loading a save of their own");
    WorldAfterLoad(L"AutoSave_MainGame");
    WorldBeforeLoad(L"BsCoopJoin"); WorldAfterLoad(L"BsCoopJoin");
    WorldNews();
    WorldBeforeLoad(L"Damaged"); WorldAfterLoad(L"Damaged"); WorldLoadFailed(true);
    Check(WorldIsHosts() && !WorldMaySave(L"AutoSave_MainGame") && WorldNews(), "a save of their own that does not load leaves saving off in the host's world");
    WorldCommand(L"EnteredMainMenu");
    WorldBeforeLoad(L"Damaged"); WorldAfterLoad(L"Damaged"); WorldLoadFailed(false);
    Check(!WorldIsHosts() && WorldMaySave(L"QuickSave"), "but not in a world of their own");
    int files = 0;
    find = FindFirstFileW((saves + L"\\*.bsb").c_str(), &d);
    do ++files; while (FindNextFileW(find, &d));
    FindClose(find);
    Check(files == 1 && Read(saves + L"\\AutoSave_MainGame.bsb") == mine, "the save folder ends exactly as it began");

    // pausing together
    uint64_t t = GetTickCount64();
    Check(PauseAnswer(1, t) == 1 && PauseAnswer(0, t) == 0, "alone, pausing works as always");
    PauseShare(true, false);
    Check(PauseAnswer(1, t) == 0 && PauseWanted(), "with a friend still playing, the world keeps going");
    Check(PauseAnswer(0, t) == 0, "and nothing else changes");
    PauseShare(true, true);
    Check(PauseAnswer(1, t) == 1, "both paused: everything stops");
    Check(PauseAnswer(0, t) == 0, "a paused friend never stops the one playing");
    PauseShare(true, true, true);
    Check(PauseAnswer(0, t) == 1, "but in a ride together it waits for them");
    PauseShare(true, false, true);
    Check(PauseAnswer(1, t) == 1 && PauseAnswer(0, t) == 0, "and one's own pause holds the ride as well");
    PauseShare(true, false);
    Check(PauseAnswer(1, t + 5000) == 1, "if the friend goes quiet, pausing works as always");
    PauseShare(false, false);
    Check(PauseAnswer(1, t) == 1, "and when they have left");
    PauseHold(true);
    t = GetTickCount64();
    Check(PauseHeld() && PauseAnswer(0, t) != 0, "waiting for the friend at the start of a level, it stands still");
    Check(PauseAnswer(0, t + 5000) == 0, "but never for good if nothing more is heard");
    PauseHold(false);
    Check(!PauseHeld() && PauseAnswer(0, t) == 0, "and goes on once they are in");

    // wrapping a function: add(ecx unused, a, b), starting as the game's do
    static const uint8_t code[] = {0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x8B, 0x45, 0x08, 0x03, 0x45, 0x0C, 0x8B, 0xE5, 0x5D, 0xC2, 0x08, 0x00};
    auto target = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    memcpy(target, code, sizeof code);
    auto call = reinterpret_cast<int(__thiscall*)(void*, int, int)>(target);
    static int(__thiscall * original)(void*, int, int) = nullptr;
    static const uint8_t wrong[] = {0x55, 0x8B, 0xEC, 0x6A, 0x00};
    struct Hook { static int __fastcall Fn(void* self, void*, int a, int b) { return original(self, a, b) * 10; } };
    Check(!Detour(target, wrong, 5, reinterpret_cast<void*>(&Hook::Fn)) && call(nullptr, 2, 3) == 5, "unknown code is left alone");
    original = reinterpret_cast<int(__thiscall*)(void*, int, int)>(Detour(target, code, 5, reinterpret_cast<void*>(&Hook::Fn)));
    Check(original && call(nullptr, 2, 3) == 50, "a wrapped function runs through the mod and still works");

    DeleteFileW((copy + L"\\AutoSave_MainGame.bsb").c_str());
    RemoveDirectoryW(copy.c_str());
    for (int day = 1; day <= 15; ++day) DeleteFileW((old(day) + L"\\one.bsb").c_str()), DeleteFileW((old(day) + L"\\notes.txt").c_str()), RemoveDirectoryW(old(day).c_str());
    RemoveDirectoryW((backups + L"\\my own copy").c_str());
    RemoveDirectoryW(backups.c_str());
    DeleteFileW((saves + L"\\AutoSave_MainGame.bsb").c_str());
    RemoveDirectoryW(saves.c_str());
    RemoveDirectoryW(root.c_str());

    // the real game's file, laid out as Windows loads it
    HMODULE exe = LoadLibraryExW(L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\BioShock Remastered\\Build\\Final\\BioshockHD.exe",
                                 nullptr, DONT_RESOLVE_DLL_REFERENCES);
    WorldEngine real;
    Check(exe && real.Load(reinterpret_cast<uint8_t*>(exe)), "the save and load code is where expected in the installed game");
    Check(exe && WorldGuard(reinterpret_cast<uint8_t*>(exe)), "and every way of saving there can be guarded");
    Check(exe && PauseHook(reinterpret_cast<uint8_t*>(exe)), "and the pause check is where expected");
    wprintf(L"    saves: %s (%s)\n", WorldSaveFolder().c_str(),
            GetFileAttributesW((WorldSaveFolder() + L"\\AutoSave_MainGame.bsb").c_str()) != INVALID_FILE_ATTRIBUTES ? L"found" : L"MISSING");
    printf("%d failure(s)\n", failures);
    return failures;
}
