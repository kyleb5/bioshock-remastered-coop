#pragma once
// Carries a Session over the game's own Steam connection: a lobby to find each
// other and Steam's peer-to-peer messages (relayed when a direct route fails).
#include "session.h"

#include <atomic>
#include <vector>

// Same shape as CCallbackBase in the Steamworks SDK; Steam calls into it.
struct SteamCallback {
    virtual void Run(void* param) = 0;
    virtual void Run(void* param, bool ioFailure, uint64_t call) = 0;
    virtual int GetCallbackSizeBytes() = 0;
    uint8_t flags = 0;
    int id = 0;
};

struct SteamApi {
    void* (__cdecl* Matchmaking)();
    void* (__cdecl* User)();
    void* (__cdecl* Friends)();
    void* (__cdecl* Networking)();
    uint64_t (__cdecl* GetSteamID)(void*);
    const char* (__cdecl* GetPersonaName)(void*);
    uint64_t (__cdecl* CreateLobby)(void*, int type, int maxMembers);
    bool (__cdecl* SetLobbyData)(void*, uint64_t, const char*, const char*);
    void (__cdecl* AddStringFilter)(void*, const char*, const char*, int comparison);
    void (__cdecl* AddDistanceFilter)(void*, int distance);
    uint64_t (__cdecl* RequestLobbyList)(void*);
    uint64_t (__cdecl* GetLobbyByIndex)(void*, int);
    uint64_t (__cdecl* JoinLobby)(void*, uint64_t);
    void (__cdecl* LeaveLobby)(void*, uint64_t);
    int (__cdecl* NumMembers)(void*, uint64_t);
    uint64_t (__cdecl* MemberByIndex)(void*, uint64_t, int);
    uint64_t (__cdecl* LobbyOwner)(void*, uint64_t);
    bool (__cdecl* Accept)(void*, uint64_t);
    bool (__cdecl* Close)(void*, uint64_t);
    bool (__cdecl* SendPacket)(void*, uint64_t, const void*, uint32_t, int type, int channel);
    bool (__cdecl* PacketAvailable)(void*, uint32_t* size, int channel);
    bool (__cdecl* ReadPacket)(void*, void*, uint32_t cap, uint32_t* size, uint64_t* from, int channel);
    void (__cdecl* RegisterResult)(SteamCallback*, uint64_t call);
    void (__cdecl* UnregisterResult)(SteamCallback*, uint64_t call);
    void (__cdecl* RegisterCallback)(SteamCallback*, int id);
    int (__cdecl* Relationship)(void*, uint64_t user);
    void (__cdecl* InviteDialog)(void*, uint64_t lobby);
    bool (__cdecl* SetRichPresence)(void*, const char* key, const char* value);
    void* (__cdecl* Utils)();
    int (__cdecl* FriendCount)(void*, int flags);
    uint64_t (__cdecl* FriendByIndex)(void*, int index, int flags);
    const char* (__cdecl* FriendName)(void*, uint64_t);
    int (__cdecl* FriendState)(void*, uint64_t);
    bool (__cdecl* FriendGame)(void*, uint64_t, void* game);  // 24 bytes; the first 8 say which
    int (__cdecl* FriendFace)(void*, uint64_t);               // 64 x 64; 0 while Steam has none
    bool (__cdecl* AskAbout)(void*, uint64_t, bool nameOnly);
    bool (__cdecl* ImageSize)(void*, int image, uint32_t* w, uint32_t* h);
    bool (__cdecl* ImagePixels)(void*, int image, uint8_t* rgba, int bytes);
    bool (__cdecl* InviteUser)(void*, uint64_t lobby, uint64_t user);
};

bool LoadSteamApi(SteamApi& api);  // from the already loaded steam_api.dll

struct SteamFriend { uint64_t id; std::string name; int state; };  // state: offline, away, online, in another game, in this one

class SteamLink : public Link {
public:
    std::vector<SteamFriend> Friends() const;  // those in this game first, then by state and name
    bool Picture(uint64_t user, int& w, int& h, std::vector<uint32_t>& rgba) const;  // false: ask again later
    bool InviteOne(uint64_t user);             // straight to that friend, without Steam's popup
    bool Init(const SteamApi& api);
    void Host(const std::string& tag);
    void Retag(const std::string& tag);  // the host's new password; the lobby and its invites stay
    void Join(const std::string& tag);
    void JoinLobby(uint64_t lobby);  // from an invite
    // Opens Steam's own friend list. Waits for the lobby, and for Steam's overlay
    // to wake: it sleeps while the game is not on screen, and a request made then
    // is not shown until the next time the game starts.
    void Invite();
    bool (*overlayAwake)() = nullptr;

    void Tick() override;
    bool Active() const override { return step_ != Step::Off; }
    bool IsHost() const override { return host_; }
    bool HasPeer() const override { return peer_ != 0; }
    Way Where() const override
    {
        return step_ == Step::InLobby ? Way::InLobby : step_ == Step::Searching ? Way::Searching
             : step_ == Step::Off ? Way::Off : Way::Entering;
    }
    uint64_t SelfId() const override { return self_; }
    uint64_t PeerId() const override { return peer_; }
    uint64_t LobbyId() const override { return lobby_; }
    std::string SelfName() const override { return name_; }
    bool Send(const void* data, uint32_t size, bool reliable) override;
    int Receive(void* data, uint32_t capacity) override;
    bool PeerInvited() const override;
    void DropPeer() override;
    void Leave() override;

private:
    enum class Step { Off, Creating, Searching, Joining, InLobby };

    struct Result : SteamCallback {
        uint8_t data[24] = {};
        int size = 0;
        bool failed = false;
        std::atomic<bool> done{false};
        void Run(void* p) override { Run(p, false, 0); }
        void Run(void* p, bool fail, uint64_t) override;
        int GetCallbackSizeBytes() override { return size; }
    };

    struct InviteListener : SteamCallback {
        std::atomic<uint64_t> lobby{0};
        void Run(void* p) override;
        void Run(void* p, bool, uint64_t) override { Run(p); }
        int GetCallbackSizeBytes() override { return 16; }
    };

    // "Join Game" or "Invite to Game" from Steam's own friend list.
    struct JoinListener : SteamCallback {
        std::atomic<uint64_t> lobby{0};
        void Run(void* p) override;
        void Run(void* p, bool, uint64_t) override { Run(p); }
        int GetCallbackSizeBytes() override { return 264; }
    };

    struct OverlayListener : SteamCallback {
        void Run(void* p) override;
        void Run(void* p, bool, uint64_t) override { Run(p); }
        int GetCallbackSizeBytes() override { return 1; }
    };

    void ShowJoinable();
    void Quit(Fail why, int detail = 0);  // leave, remembering why

    void Await(uint64_t call, int callbackId, int size, Step step, const char* what);
    void Finish();

    SteamApi api_ = {};
    void* matchmaking_ = nullptr;
    void* friends_ = nullptr;
    void* networking_ = nullptr;
    Result result_;
    InviteListener invite_;
    JoinListener join_;
    OverlayListener shown_;
    Step step_ = Step::Off;
    std::string tag_, name_;
    uint64_t self_ = 0, peer_ = 0, blocked_ = 0, lobby_ = 0, call_ = 0, deadline_ = 0, hostId_ = 0;
    bool host_ = false, ready_ = false;
    bool wantInvite_ = false;
    std::vector<uint64_t> wanted_;   // to be invited once there is a lobby
    void* utils_ = nullptr;
    bool invitesOpen_ = false;       // the host is inviting to this lobby
};
