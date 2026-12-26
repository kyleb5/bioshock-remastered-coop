// Stands in for steam_api.dll so the lobby test never touches real Steam.
#include <cstdint>
#include <cstring>
struct CallResult {
    virtual void Run(void* param) = 0;
    virtual void Run(void* param, bool ioFailure, uint64_t call) = 0;
    virtual int GetCallbackSizeBytes() = 0;
    uint8_t flags = 0;
    int id = 0;
};
static CallResult* waiting;
static char tag[64];
#define API extern "C" __declspec(dllexport)
API void* SteamAPI_SteamMatchmaking_v009() { return &tag; }
API void* SteamAPI_SteamUser_v020() { return &tag; }
API void* SteamAPI_SteamUtils_v009() { return &tag; }
API bool SteamAPI_ISteamUser_BLoggedOn(void*) { return true; }
API uint32_t SteamAPI_ISteamUtils_GetAppID(void*) { return 409710; }
API uint64_t SteamAPI_ISteamMatchmaking_CreateLobby(void*, int type, int max) { return type == 0 && max == 2 ? 42 : 0; }
API bool SteamAPI_ISteamMatchmaking_SetLobbyData(void*, uint64_t, const char*, const char* v) { strcpy_s(tag, v); return true; }
API const char* SteamAPI_ISteamMatchmaking_GetLobbyData(void*, uint64_t, const char*) { return tag; }
API void SteamAPI_ISteamMatchmaking_LeaveLobby(void*, uint64_t) {}
API void SteamAPI_RegisterCallResult(CallResult* c, uint64_t) { waiting = c; }
API void SteamAPI_UnregisterCallResult(CallResult*, uint64_t) { waiting = nullptr; }
API void SteamAPI_RunCallbacks()
{
    if (!waiting || waiting->id != 513 || waiting->GetCallbackSizeBytes() != 16) return;
    struct { int result; uint64_t lobby; } created = {1, 0x1122334455667788ULL};
    waiting->Run(&created, false, 42);
    waiting = nullptr;
}
