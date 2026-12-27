#include "steamlink.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {
constexpr int kChannel = 7;  // away from channel 0 in case the game uses it
constexpr int kUnreliable = 0, kReliable = 2;
constexpr int kInvisible = 3;  // searchable, but not shown to friends
constexpr int kWorldwide = 3;
constexpr int kFriend = 3;     // k_EFriendRelationshipFriend
constexpr int kReal = 4;       // k_EFriendFlagImmediate: friends, not requests or blocked people
constexpr uint32_t kThisGame = 409710;

template <class F>
bool Get(HMODULE dll, F& fn, const char* name)
{
    fn = reinterpret_cast<F>(GetProcAddress(dll, name));
    if (!fn) Log("co-op: Steam export missing: %s", name);
    return fn != nullptr;
}
}  // namespace

bool LoadSteamApi(SteamApi& a)
{
    HMODULE dll = GetModuleHandleW(L"steam_api.dll");
    if (!dll) {
        Log("co-op: steam_api.dll is not loaded");
        return false;
    }
#define NEED(field, name) if (!Get(dll, a.field, name)) return false
    NEED(Matchmaking, "SteamAPI_SteamMatchmaking_v009");
    NEED(User, "SteamAPI_SteamUser_v020");
    NEED(Friends, "SteamAPI_SteamFriends_v017");
    NEED(Networking, "SteamAPI_SteamNetworking_v006");
    NEED(GetSteamID, "SteamAPI_ISteamUser_GetSteamID");
    NEED(GetPersonaName, "SteamAPI_ISteamFriends_GetPersonaName");
    NEED(CreateLobby, "SteamAPI_ISteamMatchmaking_CreateLobby");
    NEED(SetLobbyData, "SteamAPI_ISteamMatchmaking_SetLobbyData");
    NEED(AddStringFilter, "SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter");
    NEED(AddDistanceFilter, "SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter");
    NEED(RequestLobbyList, "SteamAPI_ISteamMatchmaking_RequestLobbyList");
    NEED(GetLobbyByIndex, "SteamAPI_ISteamMatchmaking_GetLobbyByIndex");
    NEED(JoinLobby, "SteamAPI_ISteamMatchmaking_JoinLobby");
    NEED(LeaveLobby, "SteamAPI_ISteamMatchmaking_LeaveLobby");
    NEED(NumMembers, "SteamAPI_ISteamMatchmaking_GetNumLobbyMembers");
    NEED(MemberByIndex, "SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex");
    NEED(LobbyOwner, "SteamAPI_ISteamMatchmaking_GetLobbyOwner");
    NEED(Accept, "SteamAPI_ISteamNetworking_AcceptP2PSessionWithUser");
    NEED(Close, "SteamAPI_ISteamNetworking_CloseP2PSessionWithUser");
    NEED(SendPacket, "SteamAPI_ISteamNetworking_SendP2PPacket");
    NEED(PacketAvailable, "SteamAPI_ISteamNetworking_IsP2PPacketAvailable");
    NEED(ReadPacket, "SteamAPI_ISteamNetworking_ReadP2PPacket");
    NEED(RegisterResult, "SteamAPI_RegisterCallResult");
    NEED(UnregisterResult, "SteamAPI_UnregisterCallResult");
    NEED(RegisterCallback, "SteamAPI_RegisterCallback");
    NEED(Relationship, "SteamAPI_ISteamFriends_GetFriendRelationship");
    NEED(InviteDialog, "SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog");
    NEED(SetRichPresence, "SteamAPI_ISteamFriends_SetRichPresence");
    NEED(Utils, "SteamAPI_SteamUtils_v009");
    NEED(FriendCount, "SteamAPI_ISteamFriends_GetFriendCount");
    NEED(FriendByIndex, "SteamAPI_ISteamFriends_GetFriendByIndex");
    NEED(FriendName, "SteamAPI_ISteamFriends_GetFriendPersonaName");
    NEED(FriendState, "SteamAPI_ISteamFriends_GetFriendPersonaState");
    NEED(FriendGame, "SteamAPI_ISteamFriends_GetFriendGamePlayed");
    NEED(FriendFace, "SteamAPI_ISteamFriends_GetMediumFriendAvatar");
    NEED(AskAbout, "SteamAPI_ISteamFriends_RequestUserInformation");
    NEED(ImageSize, "SteamAPI_ISteamUtils_GetImageSize");
    NEED(ImagePixels, "SteamAPI_ISteamUtils_GetImageRGBA");
    NEED(InviteUser, "SteamAPI_ISteamMatchmaking_InviteUserToLobby");
#undef NEED
    return true;
}

void SteamLink::Result::Run(void* p, bool broke, uint64_t)
{
    if (p) memcpy(data, p, size);
    failed = broke;
    done = true;
}

void SteamLink::InviteListener::Run(void* p)
{
    uint64_t invited = 0;
    if (p) memcpy(&invited, p, sizeof invited);
    lobby = invited;
}

void SteamLink::JoinListener::Run(void* p)
{
    if (!p) return;
    char connect[257] = {};
    memcpy(connect, static_cast<const char*>(p) + 8, 256);
    if (const char* at = strstr(connect, "+connect_lobby ")) lobby = _strtoui64(at + 15, nullptr, 10);
}

void SteamLink::OverlayListener::Run(void* p)
{
    if (p) Log("co-op: Steam's overlay %s", *static_cast<const uint8_t*>(p) ? "opened" : "closed");
}

bool SteamLink::Init(const SteamApi& api)
{
    if (ready_) return true;
    api_ = api;
    void* user = api_.User();
    matchmaking_ = api_.Matchmaking();
    friends_ = api_.Friends();
    networking_ = api_.Networking();
    utils_ = api_.Utils();
    if (!user || !matchmaking_ || !friends_ || !networking_) {
        Log("co-op: Steam is not ready");
        return false;
    }
    self_ = api_.GetSteamID(user);
    const char* name = api_.GetPersonaName(friends_);
    name_ = name ? name : "player";
    api_.RegisterCallback(&invite_, 333);  // GameLobbyJoinRequested_t: an accepted invite
    api_.RegisterCallback(&join_, 337);    // GameRichPresenceJoinRequested_t
    api_.RegisterCallback(&shown_, 331);   // GameOverlayActivated_t
    ready_ = true;
    return true;
}

void SteamLink::Await(uint64_t call, int callbackId, int size, Step step, const char* what)
{
    if (!call) {
        Log("co-op: Steam did not accept the request to %s", what);
        Quit(Fail::Steam);
        return;
    }
    result_.id = callbackId;
    result_.size = size;
    result_.done = false;
    call_ = call;
    step_ = step;
    deadline_ = GetTickCount64() + 30000;
    api_.RegisterResult(&result_, call);
}

void SteamLink::Quit(Fail why, int detail)
{
    Leave();
    fail = why;
    failDetail = detail;
}

void SteamLink::Host(const std::string& tag)
{
    Leave();
    fail = Fail::None;
    host_ = true;
    tag_ = tag;
    Log("co-op: creating a lobby");
    Await(api_.CreateLobby(matchmaking_, kInvisible, 2), 513, 16, Step::Creating, "create a lobby");
}

void SteamLink::Retag(const std::string& tag)
{
    if (!host_ || step_ == Step::Off) return;
    tag_ = tag;  // a lobby still being made gets it when it is there
    if (lobby_) api_.SetLobbyData(matchmaking_, lobby_, "bscoop", tag_.c_str());
}

void SteamLink::Join(const std::string& tag)
{
    Leave();
    fail = Fail::None;
    failDetail = 0;
    ++attempt;
    host_ = false;
    api_.AddStringFilter(matchmaking_, "bscoop", tag.c_str(), 0 /* equal */);
    api_.AddDistanceFilter(matchmaking_, kWorldwide);
    Log("co-op: searching for the host");
    Await(api_.RequestLobbyList(matchmaking_), 510, 4, Step::Searching, "search");
}

void SteamLink::JoinLobby(uint64_t lobby)
{
    Leave();
    fail = Fail::None;
    failDetail = 0;
    ++attempt;
    host_ = false;
    Log("co-op: joining a lobby");
    Await(api_.JoinLobby(matchmaking_, lobby), 504, 24, Step::Joining, "join");
}

void SteamLink::Invite()
{
    if (!host_ || step_ == Step::Off) {
        Log("co-op: only the host can invite");
        return;
    }
    wantInvite_ = invitesOpen_ = true;
    ShowJoinable();
    if (overlayAwake && !overlayAwake()) Log("co-op: Invite Friend is waiting for Steam's overlay to wake");
}

std::vector<SteamFriend> SteamLink::Friends() const
{
    std::vector<SteamFriend> out;
    if (!ready_) return out;
    int n = api_.FriendCount(friends_, kReal);
    for (int i = 0; i < n && i < 2000; ++i) {
        uint64_t id = api_.FriendByIndex(friends_, i, kReal);
        const char* name = id ? api_.FriendName(friends_, id) : nullptr;
        if (!name) continue;
        int state = api_.FriendState(friends_, id);  // 0 offline, 1 online, 2 busy, 3 away, 4 snooze, 5 and 6 online
        SteamFriend f = {id, name, state == 0 || state == 7 ? 0 : state == 3 || state == 4 ? 1 : 2};
        uint64_t game[4] = {};
        if (f.state && api_.FriendGame(friends_, id, game) && game[0]) f.state = static_cast<uint32_t>(game[0] & 0xFFFFFF) == kThisGame ? 4 : 3;
        out.push_back(f);
    }
    std::sort(out.begin(), out.end(), [](const SteamFriend& a, const SteamFriend& b) {
        if (a.state != b.state) return a.state > b.state;
        int by = _stricmp(a.name.c_str(), b.name.c_str());
        return by ? by < 0 : a.id < b.id;
    });
    return out;
}

bool SteamLink::Picture(uint64_t user, int& w, int& h, std::vector<uint32_t>& rgba) const
{
    if (!ready_ || !utils_ || !user) return false;
    int image = api_.FriendFace(friends_, user);
    if (image <= 0) {
        api_.AskAbout(friends_, user, false);
        return false;
    }
    uint32_t wide = 0, high = 0;
    if (!api_.ImageSize(utils_, image, &wide, &high) || !wide || !high || wide > 256 || high > 256) return false;
    rgba.resize(static_cast<size_t>(wide) * high);
    w = static_cast<int>(wide), h = static_cast<int>(high);
    return api_.ImagePixels(utils_, image, reinterpret_cast<uint8_t*>(rgba.data()), static_cast<int>(rgba.size() * 4));
}

bool SteamLink::InviteOne(uint64_t user)
{
    if (!host_ || step_ == Step::Off || !user) return false;
    invitesOpen_ = true;
    ShowJoinable();
    if (step_ != Step::InLobby) {
        wanted_.push_back(user);
        return true;
    }
    bool sent = api_.InviteUser(matchmaking_, lobby_, user);
    Log(sent ? "co-op: invite sent" : "co-op: Steam did not send the invite");
    return sent;
}

// What makes Steam offer "Invite to Game" and "Join Game".
void SteamLink::ShowJoinable()
{
    if (!invitesOpen_ || step_ != Step::InLobby) return;
    std::string connect = "+connect_lobby " + std::to_string(lobby_);
    if (!api_.SetRichPresence(friends_, "connect", connect.c_str())) Log("co-op: Steam refused the join info");
}

// An invite can also come from Steam's own friend list, where the mod does not
// see who was picked. So once the host has started inviting, it is the host's
// Steam friends who may skip the password. Steam
// vouches for the sender's identity.
bool SteamLink::PeerInvited() const
{
    return host_ && invitesOpen_ && peer_ && api_.Relationship(friends_, peer_) == kFriend;
}

void SteamLink::Finish()
{
    Step step = step_;
    call_ = 0;
    if (result_.failed) {
        Log("co-op: Steam request failed");
        Quit(Fail::Steam, 1);
    } else if (step == Step::Creating) {
        int32_t ok;
        memcpy(&ok, result_.data, 4);
        memcpy(&lobby_, result_.data + 8, 8);
        if (ok != 1) {
            Log("co-op: Steam refused the lobby (result %d)", ok);
            Leave();
            return;
        }
        api_.SetLobbyData(matchmaking_, lobby_, "bscoop", tag_.c_str());
        step_ = Step::InLobby;
        Log("co-op: hosting, waiting for a friend");
        ShowJoinable();
        std::vector<uint64_t> wanted;
        wanted.swap(wanted_);
        for (uint64_t user : wanted) InviteOne(user);
    } else if (step == Step::Searching) {
        uint32_t count;
        memcpy(&count, result_.data, 4);
        if (!count) {
            Log("co-op: no game found with that password");
            Quit(Fail::NoGame);
            return;
        }
        uint64_t found = api_.GetLobbyByIndex(matchmaking_, 0);
        Await(api_.JoinLobby(matchmaking_, found), 504, 24, Step::Joining, "join");
    } else if (step == Step::Joining) {
        uint32_t response;
        memcpy(&lobby_, result_.data, 8);
        memcpy(&response, result_.data + 16, 4);
        if (response != 1) {
            Log("co-op: could not enter the lobby (response %u)", response);
            Quit(response == 2 ? Fail::Closed : response == 4 ? Fail::Full : Fail::Refused, static_cast<int>(response));
            return;
        }
        step_ = Step::InLobby;
        hostId_ = api_.LobbyOwner(matchmaking_, lobby_);
    }
}

void SteamLink::Tick()
{
    if (!ready_) return;
    uint64_t invited = invite_.lobby.exchange(0);
    if (uint64_t join = join_.lobby.exchange(0)) invited = join;
    if (invited) JoinLobby(invited);

    if (call_) {
        if (result_.done) Finish();
        else if (GetTickCount64() > deadline_) {
            Log("co-op: no answer from Steam");
            Quit(Fail::SteamSilent);
        }
        return;
    }
    if (step_ != Step::InLobby) return;
    if (wantInvite_ && (!overlayAwake || overlayAwake())) {
        wantInvite_ = false;
        Log("co-op: opening Steam's invite popup");
        api_.InviteDialog(friends_, lobby_);
    }

    uint64_t found = 0;
    if (host_) {
        int n = api_.NumMembers(matchmaking_, lobby_);
        for (int i = 0; i < n; ++i) {
            uint64_t m = api_.MemberByIndex(matchmaking_, lobby_, i);
            if (m != self_ && m != blocked_) found = m;
        }
    } else {
        // Steam hands the lobby to the joiner when the host leaves it.
        if (api_.LobbyOwner(matchmaking_, lobby_) != hostId_) {
            Log("co-op: the host left");
            Quit(Fail::HostLeft);
            return;
        }
        found = hostId_;
    }
    if (found != peer_) {
        if (peer_) api_.Close(networking_, peer_);
        peer_ = found;
        if (peer_) api_.Accept(networking_, peer_);
    }
}

bool SteamLink::Send(const void* data, uint32_t size, bool reliable)
{
    return peer_ && api_.SendPacket(networking_, peer_, data, size, reliable ? kReliable : kUnreliable, kChannel);
}

int SteamLink::Receive(void* data, uint32_t capacity)
{
    if (!peer_) return 0;
    for (int i = 0; i < 32; ++i) {
        uint32_t waiting = 0, size = 0;
        uint64_t from = 0;
        if (!api_.PacketAvailable(networking_, &waiting, kChannel)) return 0;
        if (!api_.ReadPacket(networking_, data, capacity, &size, &from, kChannel)) return 0;
        // Anyone else's packets, and oversized ones, are read and thrown away.
        if (from == peer_ && waiting <= capacity) return static_cast<int>(size);
    }
    return 0;
}

void SteamLink::DropPeer()
{
    blocked_ = peer_;
    if (peer_) api_.Close(networking_, peer_);
    peer_ = 0;
}

void SteamLink::Leave()
{
    if (!ready_) return;
    if (call_) api_.UnregisterResult(&result_, call_);
    if (peer_) api_.Close(networking_, peer_);
    if (lobby_) api_.LeaveLobby(matchmaking_, lobby_);
    call_ = lobby_ = peer_ = blocked_ = hostId_ = 0;
    step_ = Step::Off;
    if (invitesOpen_) api_.SetRichPresence(friends_, "connect", "");
    invitesOpen_ = false;
    wantInvite_ = false;
    wanted_.clear();
}
