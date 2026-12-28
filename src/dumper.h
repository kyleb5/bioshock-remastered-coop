#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>

void Log(const char* fmt, ...);
void LogHide(const char* name);  // a friend's name: the log says "friend" instead

// Finds the engine's name and object lists in this process and writes every
// object to outPath. Only reads game memory. Returns false if a list was not found.
bool DumpObjects(const wchar_t* outPath);

struct PlayerState {
    char path[96];
    float location[3];
    int rotation[3];  // 65536 units to a full turn
    uint8_t health, eve;          // percent
    uint8_t paused;  // one of Paused; 0 while playing
    uint8_t action, actionCount;  // see ActionWatch
    uint8_t weapon;               // see Weapon
    uint8_t life;                 // see downed.h
    uint8_t stance;               // see Stance
    uint8_t suit;                 // wearing the Big Daddy suit
    uint8_t plasmid;              // in the hands instead of a weapon, see PlasmidOf
};
enum Stance : uint8_t { kUpright, kCrouched, kInAir };

// Reads the player in the loaded level. False at menus and while loading.
// The height given is that of someone standing: crouching does not lower it, so
// it is always kStandingHeight above the floor when on the ground.
constexpr float kStandingHeight = 68.0f;
bool ReadPlayer(PlayerState& out);
bool PlayerOnGround();  // false while jumping or falling

// For the game-object work; all need the tracker that ReadPlayer sets up.
struct Camera;
bool CameraHook(uint8_t* base);  // copies the camera as each frame is drawn; call it between frames, on the game's thread
bool RideOn();              // held in place by a scene, as in the bathysphere; quick, any thread
bool CameraNow(Camera& out);  // what the player sees through; quick, any thread
void CameraBorrow(const float* at, const int* turn);  // look from here instead; null ends it. Game's thread
// Brings the player's own view down to this height and tilts it, by `part` of the
// way (0 ends it). Has to be kept up: it lets go by itself after a second. Game's thread.
void CameraFrom(const float* at);  // the view starts from here instead of from the body; null ends it
void CameraLie(float part, float height, int pitch, int roll);
bool PlayerAlive();
// Paused: in a menu or a film; loading; on the "press a key" screen after it; and a key was pressed there.
enum Paused : uint8_t { kPlaying, kInMenu, kLoading, kKeyScreen, kKeyPressed };
bool LevelRuns();    // the player is past the loading screen. Any thread
bool SaveAllowed();  // alive, and the game itself would let the player save now
uint32_t PlayerObject();  // the pawn ReadPlayer last found, or 0
// Checks that pawn is still the player and reads where it is. Quick enough for
// every frame: it never searches. Leaves the path alone.
bool PlayerNow(PlayerState& out);
// The engine's numbers for some names, -1 where it has none. Ignores case.
void FindNameNumbers(const char* const* texts, int count, int* out);
uint32_t FindObject(const char* className, const char* path);
uint32_t ObjectAt(uint32_t index);
uint32_t ObjectIndex(uint32_t object);
uint32_t ClassOf(uint32_t object);
bool SceneOn();  // the game shows a scene: its display is off and the player is held. Not on the game's thread
bool IsKind(uint32_t object, const char* cls);  // of that class or one made from it; quick after the first time
bool IsClass(uint32_t object, const char* cls);  // the same for a class itself

// Property offsets looked up by name once the game's classes are loaded.
struct Field { const char* owner; const char* name; uint32_t at; };
void FindFields(Field* fields, int count);  // slow; not on the game's thread
bool Peek(void* out, uint32_t at, uint32_t size);  // reads game memory; false if it is not there
uint32_t PlayerController();
int NameNumber(uint32_t object);     // which name, and
int NameSuffix(uint32_t object);     // the number after it
bool NameText(int number, char* out, int size);
int NameCount();                     // how many the game has now
void PathText(uint32_t object, char* out, int size);
