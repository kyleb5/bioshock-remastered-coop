#pragma once
// Moves the host's world to a friend: the game saves under a name of our own,
// the file is sent across, and the friend's game loads it like any other save.
#include <cstdint>
#include <string>
#include <vector>

struct WorldEngine {
    // UGameEngine::SaveGame(name, 0, 1), as the game's own quicksave calls it.
    void(__thiscall* save)(void* engine, const wchar_t* name, int, int) = nullptr;
    // FString::operator=(text)
    void*(__thiscall* assign)(void* string, const wchar_t* text) = nullptr;
    uint32_t table = 0;      // the engine's function table, to know it by
    bool Load(uint8_t* base);  // false if the image is not the build expected
};

void WorldInit(const WorldEngine& engine, const wchar_t* saveFolder, const wchar_t* backupFolder);
std::wstring WorldSaveFolder();  // where the game keeps its saves

// Mod thread. Ask, then poll until Done or Failed.
enum class WorldStep { Idle, Waiting, Done, Failed };
void WorldAskSave(bool midScene = false);  // midScene: even while the pause menu's Save is greyed out
WorldStep WorldSaved(uint64_t now, std::vector<uint8_t>& bytes);  // removes the file once read
// Friend: loads the host's world without leaving anything in the save folder.
// The file is there only while the game reads it. From then until this player
// is back at the main menu or loads something of their own, the game's save
// function does nothing, so none of their saves are replaced or added to.
bool WorldBackUp();  // copies this player's saves aside, once per run
bool WorldAskLoad(std::vector<uint8_t> bytes);
enum class LoadStep { None, Asked, Reading, Read, Failed };
LoadStep WorldLoading();
// Two-copy test: no saves by either copy, and the host starts from this save.
void WorldTestMode(const wchar_t* hostLoads);
void WorldTestLoad();
bool WorldMenuReady();  // the main menu has been reached; loads asked for before are ignored
bool WorldHostLoaded();  // once: the player loaded a save of their own
bool WorldIsHosts();
// Pausing together: the level stops only when both players have paused. A menu
// still opens and works; only the level's own "am I paused?" gets another answer.
bool PauseHook(uint8_t* base);
void PauseShare(bool together, bool friendPaused);  // call often; it lapses by itself
bool PauseWanted();                                 // this player has a pausing menu open
int PauseAnswer(int games, uint64_t now);           // what the level is told  // playing in the host's world, so saving is off
// Something happened that the player should hear about, once. Null otherwise.
const char* WorldNews();

// Wraps the engine's save, quicksave clean-up, load and command functions.
bool WorldGuard(uint8_t* base);
// The parts the wrappers use, open for testing.
bool WorldMaySave(const wchar_t* name);
void WorldBeforeSave(void (*fn)());  // run just before each save the game makes, on its thread
void WorldBeforeLoad(const wchar_t* name);
void WorldAfterLoad(const wchar_t* name);
void WorldCommand(const wchar_t* command);
void* Detour(uint8_t* target, const uint8_t* expect, size_t size, void* hook);  // the way to the original, or null

// Game thread, between two frames. `clear` is false while our own body is in the level.
void WorldOnFrame(void* engine, bool clear);
