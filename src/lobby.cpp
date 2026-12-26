// Uses the game's own steam_api.dll and its existing Steam session, through the
// flat C exports. Nothing here initialises or shuts down Steam.
#include "lobby.h"
#include "dumper.h"

#include <atomic>
#include <cstdint>
#include <cstring>

namespace {

// Same shape as CCallbackBase in the Steamworks SDK; Steam calls into it.
struct CallResult {
    virtual void Run(void* param) = 0;
    virtual void Run(void* param, bool ioFailure, uint64_t call) = 0;
    virtual int GetCallbackSizeBytes() = 0;
    uint8_t flags = 0;
    int id = 0;
};

struct LobbyCreated {
    int result;      // 1 means OK
    uint64_t lobby;  // at offset 8
};

struct Created : CallResult {
    LobbyCreated data = {};
    bool ioFailed = false;
    std::atomic<bool> done{false};
    Created() { id = 513; }  // LobbyCreated_t
    void Run(void* p) override { Run(p, false, 0); }
    void Run(void* p, bool fail, uint64_t) override
    {
        if (p) memcpy(&data, p, sizeof data);
        ioFailed = fail;
        done = true;
    }
    int GetCallbackSizeBytes() override { return sizeof(LobbyCreated); }
} g_created;

struct Api {
    void* (__cdecl* Matchmaking)();
    void* (__cdecl* User)();
    void* (__cdecl* Utils)();
    bool (__cdecl* LoggedOn)(void*);
    uint32_t (__cdecl* AppId)(void*);
    uint64_t (__cdecl* CreateLobby)(void*, int type, int maxMembers);
    bool (__cdecl* SetLobbyData)(void*, uint64_t, const char*, const char*);
    const char* (__cdecl* GetLobbyData)(void*, uint64_t, const char*);
    void (__cdecl* LeaveLobby)(void*, uint64_t);
    void (__cdecl* Register)(CallResult*, uint64_t);
    void (__cdecl* Unregister)(CallResult*, uint64_t);
} api;

void* g_matchmaking = nullptr;
uint64_t g_call = 0;
ULONGLONG g_deadline = 0;

template <class F>
bool Get(HMODULE dll, F& fn, const char* name)
{
    fn = reinterpret_cast<F>(GetProcAddress(dll, name));
    if (!fn) Log("lobby test: Steam export missing: %s", name);
    return fn != nullptr;
}

bool Load()
{
    HMODULE dll = GetModuleHandleW(L"steam_api.dll");
    if (!dll) {
        Log("lobby test: steam_api.dll is not loaded");
        return false;
    }
    return Get(dll, api.Matchmaking, "SteamAPI_SteamMatchmaking_v009") &&
           Get(dll, api.User, "SteamAPI_SteamUser_v020") &&
           Get(dll, api.Utils, "SteamAPI_SteamUtils_v009") &&
           Get(dll, api.LoggedOn, "SteamAPI_ISteamUser_BLoggedOn") &&
           Get(dll, api.AppId, "SteamAPI_ISteamUtils_GetAppID") &&
           Get(dll, api.CreateLobby, "SteamAPI_ISteamMatchmaking_CreateLobby") &&
           Get(dll, api.SetLobbyData, "SteamAPI_ISteamMatchmaking_SetLobbyData") &&
           Get(dll, api.GetLobbyData, "SteamAPI_ISteamMatchmaking_GetLobbyData") &&
           Get(dll, api.LeaveLobby, "SteamAPI_ISteamMatchmaking_LeaveLobby") &&
           Get(dll, api.Register, "SteamAPI_RegisterCallResult") &&
           Get(dll, api.Unregister, "SteamAPI_UnregisterCallResult");
}

}  // namespace

void LobbyTestStart()
{
    if (g_call) {
        Log("lobby test: already waiting for Steam");
        return;
    }
    if (!Load()) return;
    void* user = api.User();
    void* utils = api.Utils();
    g_matchmaking = api.Matchmaking();
    if (!user || !utils || !g_matchmaking || !api.LoggedOn(user)) {
        Log("lobby test: Steam is not ready or not signed in");
        return;
    }
    Log("lobby test: app %u, asking Steam for a private lobby", api.AppId(utils));
    g_created.done = false;
    g_call = api.CreateLobby(g_matchmaking, 0 /* private */, 2);
    if (!g_call) {
        Log("lobby test: FAILED, Steam did not accept the request");
        return;
    }
    api.Register(&g_created, g_call);
    g_deadline = GetTickCount64() + 30000;
}

void LobbyTestPoll()
{
    if (!g_call) return;
    if (!g_created.done) {
        if (GetTickCount64() < g_deadline) return;
        api.Unregister(&g_created, g_call);
        g_call = 0;
        Log("lobby test: FAILED, no answer from Steam in 30 seconds");
        return;
    }
    g_call = 0;
    if (g_created.ioFailed || g_created.data.result != 1) {
        Log("lobby test: FAILED, Steam refused (result %d, io failure %d)",
            g_created.data.result, g_created.ioFailed ? 1 : 0);
        return;
    }
    uint64_t lobby = g_created.data.lobby;
    bool set = api.SetLobbyData(g_matchmaking, lobby, "bscoop", "test");
    const char* back = api.GetLobbyData(g_matchmaking, lobby, "bscoop");
    Log("lobby test: PASSED, lobby created; tag %s",
        set && back && strcmp(back, "test") == 0 ? "stored and read back" : "NOT stored");
    api.LeaveLobby(g_matchmaking, lobby);
    Log("lobby test: left the lobby");
}
