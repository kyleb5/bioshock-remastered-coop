// Two players talking through a fake Steam: no game and no real Steam involved.
#include "../src/session.h"
#include "../src/steamlink.h"
#include "../src/locallink.h"
#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

void LogHide(const char*) {}
void Log(const char* fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    printf("    ");
    vprintf(fmt, a);
    printf("\n");
    va_end(a);
}

namespace {

struct Packet { uint64_t from; int channel; std::string data; };
struct User { uint64_t id; const char* name; std::deque<Packet> inbox; SteamCallback* invite = nullptr; SteamCallback* join = nullptr; };
User host{1001, "Hosty", {}}, guest{2002, "Guesty", {}};
User* current;  // whose link is being driven, for calls that carry no self pointer

constexpr uint64_t kLobby = 555;
std::vector<uint64_t> members;
std::string lobbyTag, filter;
struct Waiting { SteamCallback* cb; uint64_t call; std::string data; };
std::vector<Waiting> pending;
std::string nextData;
uint64_t nextCall = 1;
int sent = 0;
bool friends = true;
int dialogs = 0;
std::string presence;
bool cut = false;  // simulates a dead connection
uint16_t guestVersion = 0, hostVersion = 0;
// Steam's connection breaking and coming back: what was on its way then is gone, also
// what should always arrive. Of one kind of message, from the `loseFrom`th on, so many.
int loseType = 0, loseFrom = 0, loseCount = 0, lostSoFar = 0;
bool hostMute = false;  // the friend hears nothing, the host still does

User& Get(void* p) { return *static_cast<User*>(p); }

uint64_t Call(const void* data, size_t size)
{
    nextData.assign(static_cast<const char*>(data), size);
    return nextCall++;
}

void* __cdecl Self() { return current; }
uint64_t __cdecl SteamId(void* s) { return Get(s).id; }
const char* __cdecl Persona(void* s) { return Get(s).name; }
void __cdecl DialogFn(void*, uint64_t lobby)
{
    ++dialogs;
    if (guest.invite) guest.invite->Run(&lobby);  // the friend is picked and accepts
}
bool awake = true;
bool AwakeFn() { return awake; }
bool __cdecl PresenceFn(void*, const char* key, const char* value)
{
    if (!strcmp(key, "connect")) presence = value;
    return true;
}
uint64_t __cdecl Create(void*, int, int)
{
    struct { int result; int pad; uint64_t lobby; } r = {1, 0, kLobby};
    members = {current->id};
    return Call(&r, sizeof r);
}
bool __cdecl SetData(void*, uint64_t, const char*, const char* v) { lobbyTag = v; return true; }
void __cdecl Filter(void*, const char*, const char* v, int) { filter = v; }
void __cdecl Distance(void*, int) {}
uint64_t __cdecl List(void*)
{
    uint32_t n = (!members.empty() && filter == lobbyTag) ? 1u : 0u;
    return Call(&n, sizeof n);
}
uint64_t __cdecl ByIndex(void*, int) { return kLobby; }
uint64_t __cdecl JoinFn(void*, uint64_t lobby)
{
    struct { uint64_t lobby; uint32_t perms; uint32_t locked; uint32_t response; uint32_t pad; } r =
        {lobby, 0, 0, 1, 0};
    members.push_back(current->id);
    return Call(&r, sizeof r);
}
void __cdecl LeaveFn(void* s, uint64_t)
{
    for (size_t i = 0; i < members.size(); ++i)
        if (members[i] == Get(s).id) { members.erase(members.begin() + i); break; }
}
int __cdecl Count(void*, uint64_t) { return static_cast<int>(members.size()); }
uint64_t __cdecl Member(void*, uint64_t, int i) { return members[i]; }
uint64_t __cdecl Owner(void*, uint64_t) { return members.empty() ? 0 : members[0]; }
bool __cdecl AcceptFn(void*, uint64_t) { return true; }
bool __cdecl CloseFn(void*, uint64_t) { return true; }
bool __cdecl SendFn(void* s, uint64_t to, const void* d, uint32_t n, int type, int channel)
{
    if (cut || (hostMute && Get(s).id == 1001)) return true;
    if (loseCount && type != 0 && n >= 8 && static_cast<const uint8_t*>(d)[6] == loseType) {
        if (loseFrom > 0) --loseFrom;
        else return --loseCount, ++lostSoFar, true;
    }
    ++sent;
    if (type == 0 && sent % 4 == 0) return true;  // lose some unreliable ones
    User& target = to == host.id ? host : guest;
    Packet p{Get(s).id, channel, std::string(static_cast<const char*>(d), n)};
    // as if the friend had another version: the number follows the four bytes that mark a message
    if (guestVersion && p.from == guest.id && p.data.size() >= 8) memcpy(&p.data[4], &guestVersion, 2);
    if (hostVersion && p.from == host.id && p.data.size() >= 8) memcpy(&p.data[4], &hostVersion, 2);
    target.inbox.push_back(p);
    if (type == 0 && sent % 5 == 0) target.inbox.push_front(p);  // duplicate, out of order
    return true;
}
bool __cdecl Available(void* s, uint32_t* n, int)
{
    if (Get(s).inbox.empty()) return false;
    *n = static_cast<uint32_t>(Get(s).inbox.front().data.size());
    return true;
}
bool __cdecl ReadFn(void* s, void* d, uint32_t cap, uint32_t* n, uint64_t* from, int)
{
    Packet p = Get(s).inbox.front();
    Get(s).inbox.pop_front();
    *n = static_cast<uint32_t>(p.data.size() < cap ? p.data.size() : cap);
    memcpy(d, p.data.data(), *n);
    *from = p.from;
    return true;
}
void __cdecl RegisterResultFn(SteamCallback* cb, uint64_t call) { pending.push_back({cb, call, nextData}); }
void __cdecl UnregisterResultFn(SteamCallback* cb, uint64_t)
{
    for (size_t i = 0; i < pending.size(); ++i)
        if (pending[i].cb == cb) { pending.erase(pending.begin() + i); break; }
}
void __cdecl RegisterCallbackFn(SteamCallback* cb, int id)
{
    if (id == 333) current->invite = cb;
    if (id == 337) current->join = cb;
}

int __cdecl RelationFn(void*, uint64_t) { return friends ? 3 : 0; }

int __cdecl FriendCountFn(void*, int flags) { return flags == 4 ? 4 : 0; }
uint64_t __cdecl FriendAtFn(void*, int i, int) { return 50 + i; }
const char* __cdecl FriendNameFn(void*, uint64_t id) { static const char* const n[] = {"Zed", "amy", "Bob", "Cat"}; return n[id - 50]; }
int __cdecl FriendStateFn(void*, uint64_t id) { static const int s[] = {1, 1, 0, 3}; return s[id - 50]; }
bool __cdecl FriendGameFn(void*, uint64_t id, void* game) { uint64_t g = id == 50 ? 409710 : 0; memcpy(game, &g, 8); return g != 0; }
int asked = 0;
int __cdecl FaceFn(void*, uint64_t id) { return id == 50 ? 7 : 0; }
bool __cdecl AskFn(void*, uint64_t, bool) { ++asked; return true; }
bool __cdecl SizeFn(void*, int, uint32_t* w, uint32_t* h) { *w = *h = 64; return true; }
bool __cdecl PixelsFn(void*, int image, uint8_t* px, int n) { memset(px, image, n); return n == 64 * 64 * 4; }
std::vector<uint64_t> invitedTo;
bool __cdecl InviteFn(void*, uint64_t lobby, uint64_t user) { invitedTo = {lobby, user}; return true; }

SteamApi Fake()
{
    return {Self, Self, Self, Self, SteamId, Persona, Create, SetData, Filter, Distance, List, ByIndex,
            JoinFn, LeaveFn, Count, Member, Owner, AcceptFn, CloseFn, SendFn, Available, ReadFn,
            RegisterResultFn, UnregisterResultFn, RegisterCallbackFn, RelationFn,
            DialogFn, PresenceFn, Self, FriendCountFn, FriendAtFn, FriendNameFn, FriendStateFn, FriendGameFn, FaceFn, AskFn, SizeFn, PixelsFn, InviteFn};
}

struct Player {
    User& user;
    SteamLink link;
    Session session{link};
    PlayerState state = {};
    Player(User& u, float x) : user(u)
    {
        current = &u;
        link.Init(Fake());
        strcpy_s(state.path, "1-Welcome.ShockPlayer");
        state.health = 55;
        state.eve = 250;  // more than there can be
        state.paused = 1;
        state.action = 3;
        state.actionCount = 9;
        state.location[0] = x;
    }
};

uint64_t now = 1000;

void Run(Player& a, Player& b, int ticks)
{
    for (int i = 0; i < ticks; ++i, now += 50) {
        std::vector<Waiting> due;
        due.swap(pending);
        for (Waiting& w : due) {
            if (w.data.size() != static_cast<size_t>(w.cb->GetCallbackSizeBytes())) {
                printf("    size mismatch for callback %d\n", w.cb->id);
                continue;
            }
            w.cb->Run(&w.data[0], false, w.call);
        }
        current = &a.user;
        a.session.Tick(now, &a.state);
        current = &b.user;
        b.session.Tick(now, &b.state);
    }
}

int failures = 0;
void Check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++failures;
}

void Fresh(Player& h, Player& g, const char* hostPassword, const char* guestPassword)
{
    current = &h.user; h.session.Stop(); h.session.Start(hostPassword);
    current = &g.user; g.session.Stop(); g.session.Start(guestPassword);
    pending.clear(); members.clear(); lobbyTag.clear(); host.inbox.clear(); guest.inbox.clear();
    cut = false;
}

}  // namespace

int main()
{
    Player h(host, 10.f), g(guest, 20.f);
    std::string tag = DeriveFromPassword("little-fish", "lobby-tag");

    Fresh(h, g, "little-fish", "little-fish");
    current = &h.user; h.link.Host(tag);
    Run(h, g, 3);
    current = &g.user; g.link.Join(tag);
    Run(h, g, 60);
    Check(h.session.Connected() && g.session.Connected(), "right password connects both players");
    std::vector<SteamFriend> list = h.link.Friends();
    Check(list.size() == 4 && list[0].name == "Zed" && list[0].state == 4 && list[1].name == "amy" && list[2].state == 1 && list[3].state == 0,
          "the friend list: in this game first, then online, away and offline");
    int wide = 0, high = 0;
    std::vector<uint32_t> px;
    Check(h.link.Picture(50, wide, high, px) && wide == 64 && px[9] == 0x07070707 && !h.link.Picture(51, wide, high, px) && asked == 1,
          "their pictures, asked for when Steam has none yet");
    current = &h.user;
    Check(h.link.InviteOne(51) && invitedTo == std::vector<uint64_t>{kLobby, 51} && !g.link.InviteOne(51), "one friend is invited straight to the lobby, by the host only");
    Check(h.session.FriendName() == "Guesty" && g.session.FriendName() == "Hosty", "names arrive");
    Check(h.session.HasFriendState() && h.session.FriendState().location[0] == 20.f &&
          g.session.HasFriendState() && g.session.FriendState().location[0] == 10.f, "positions arrive");
    const PlayerState& seen = h.session.FriendState();
    Check(seen.health == 55 && seen.eve == 100 && seen.paused == 1 && seen.action == 3 && seen.actionCount == 9,
          "health, EVE, pausing and actions arrive, kept within bounds");
    g.state.location[0] = 99.f;
    Run(h, g, 20);
    Check(h.session.FriendState().location[0] == 99.f, "movement updates despite lost and repeated packets");

    cut = true;
    Run(h, g, 260);
    Check(!h.session.Connected() && !g.session.Connected(), "silence for 10 seconds counts as disconnected");
    cut = false;
    Run(h, g, 80);
    Check(h.session.Connected() && g.session.Connected(), "reconnects when the link returns");

    current = &h.user; h.session.Stop();
    Run(h, g, 10);
    Check(!g.session.Connected() && !g.link.Active(), "guest drops out when the host leaves");

    Fresh(h, g, "little-fish", "wrong-guess");
    current = &h.user; h.link.Host(tag);
    Run(h, g, 3);
    current = &g.user; g.link.JoinLobby(kLobby);
    Run(h, g, 60);
    Check(!h.session.Connected() && !g.session.Connected() && !h.session.HasFriendState(),
          "wrong password is refused and receives nothing");

    Fresh(h, g, "little-fish", "little-fish");
    current = &h.user; h.link.Host(tag);
    Run(h, g, 3);
    current = &h.user; h.link.Invite();
    Run(h, g, 60);
    Check(h.session.Connected() && g.session.Connected(), "accepting an invite connects");

    Fresh(h, g, "little-fish", "other");
    current = &h.user; h.link.Host(tag);
    Run(h, g, 3);
    current = &g.user; g.link.Join(DeriveFromPassword("other", "lobby-tag"));
    Run(h, g, 10);
    Check(!g.link.Active(), "searching with another password finds nothing");

    // Invites: no password needed, but only for the host's friends.
    Fresh(h, g, "little-fish", "");
    dialogs = 0;
    awake = false;
    h.link.overlayAwake = AwakeFn;
    current = &h.user; h.link.Invite();
    Check(dialogs == 0, "with no game open there is nothing to invite to");
    current = &h.user; h.link.Host(tag);
    h.link.Invite();  // before Steam has made the lobby
    Run(h, g, 60);
    Check(dialogs == 0 && presence == "+connect_lobby 555", "the popup waits while Steam's overlay is asleep");
    awake = true;
    Run(h, g, 60);
    Check(dialogs == 1, "and opens once when it wakes");
    Check(h.session.Connected() && g.session.Connected(), "an invited friend needs no password");
    current = &h.user; h.session.Stop();
    Check(presence.empty(), "Steam is told when the game is closed to others");

    Fresh(h, g, "little-fish", "");
    current = &h.user; h.link.Host(tag);
    Run(h, g, 3);
    awake = false;
    current = &h.user; h.link.Invite();
    struct { uint64_t who; char connect[256]; } ask = {host.id, {}};
    strcpy_s(ask.connect, presence.c_str());
    guest.join->Run(&ask);
    Check(guest.join->GetCallbackSizeBytes() == static_cast<int>(sizeof ask), "Steam's join message has the right size");
    Run(h, g, 60);
    Check(h.session.Connected(), "Invite to Game in Steam's friend list works too");
    awake = true;

    Fresh(h, g, "little-fish", "");
    friends = false;
    current = &h.user; h.link.Host(tag);
    Run(h, g, 3);
    current = &h.user; h.link.Invite();
    current = &g.user; g.link.JoinLobby(kLobby);
    Run(h, g, 60);
    Check(!h.session.Connected() && !h.session.HasFriendState(), "someone who is not a friend still needs it");
    friends = true;

    Fresh(h, g, "little-fish", "");
    current = &h.user; h.link.Host(tag);
    Run(h, g, 3);
    current = &g.user; g.link.JoinLobby(kLobby);
    Run(h, g, 60);
    Check(!h.session.Connected(), "a friend needs it too when the host is not inviting");

    // the host's world
    Fresh(h, g, "little-fish", "little-fish");
    std::vector<uint8_t> world(1114538), other;
    for (size_t i = 0; i < world.size(); ++i) world[i] = static_cast<uint8_t>(i * 31 + i / 777);
    current = &h.user;
    Check(!h.session.SendWorld(world), "no world is sent to nobody");
    h.link.Host(tag);
    Run(h, g, 3);
    current = &g.user; g.link.Join(tag);
    Run(h, g, 60);
    current = &g.user;
    Check(!g.session.SendWorld(world), "a friend cannot push a world onto the host");
    current = &h.user;
    Check(h.session.SendWorld(world), "the host sends a 1 MB save");
    Run(h, g, 2);
    int part = g.session.WorldPercent();
    Check(part > 0 && part < 100 && !g.session.TakeWorld(other), "it arrives bit by bit");
    g.state.location[0] = 77.f;
    int ticks = 0;
    for (; ticks < 200 && !h.session.WorldArrived(); ++ticks) Run(h, g, 1);
    printf("    took %d ms\n", ticks * 50);
    Check(h.session.WorldArrived() && g.session.TakeWorld(other) && other == world, "and arrives whole");
    Check(!g.session.TakeWorld(other), "it is handed over once");
    Run(h, g, 5);
    Check(h.session.Connected() && h.session.FriendState().location[0] == 77.f, "positions keep flowing meanwhile");
    current = &h.user; h.session.SendWorld(world);
    Run(h, g, 2);
    current = &h.user; h.session.Stop();
    Run(h, g, 5);
    Check(!g.session.TakeWorld(other) && g.session.WorldPercent() == -1, "a world cut off halfway is dropped");

    // pieces of it that get lost
    const auto crosses = [&](int type, int from, int count, const char* what) {
        Fresh(h, g, "little-fish", "little-fish");
        current = &h.user; h.link.Host(tag);
        Run(h, g, 3);
        current = &g.user; g.link.Join(tag);
        Run(h, g, 60);
        loseType = type, loseFrom = from, loseCount = count, lostSoFar = 0;
        other.clear();
        current = &h.user; h.session.SendWorld(world);
        int n = 0;
        bool have = false;
        for (; n < 1200 && !(have && h.session.WorldArrived()); ++n) Run(h, g, 1), have = g.session.TakeWorld(other) || have;
        printf("    %d lost, %d ms, friend at %d%%, host at %d%%\n", lostSoFar, n * 50, g.session.WorldPercent(), h.session.WorldPercent());
        Check(lostSoFar == count && have && other == world && h.session.WorldArrived() && h.session.Connected(), what);
        loseCount = 0;
        Run(h, g, 20);
        Check(!g.session.TakeWorld(other), "and is handed over once");
    };
    enum { kWorldMessage = 7, kPieceMessage, kGotMessage };
    crosses(kPieceMessage, 2, 1, "a lost piece near the start is sent again");
    crosses(kPieceMessage, 2, 24, "and so is everything that was on its way");
    crosses(kPieceMessage, 136, 1, "the last piece, too");
    crosses(kWorldMessage, 0, 1, "the announcement, too");
    crosses(kGotMessage, 0, 5, "answers that get lost do not stop it");
    crosses(kGotMessage, 136, 1, "nor does the last one");

    // The friend loses contact halfway and comes back; the host never noticed.
    Fresh(h, g, "little-fish", "little-fish");
    current = &h.user; h.link.Host(tag);
    Run(h, g, 3);
    current = &g.user; g.link.Join(tag);
    Run(h, g, 60);
    current = &h.user; h.session.SendWorld(world);
    Run(h, g, 2);
    hostMute = true;
    Run(h, g, 215);
    Check(!g.session.Connected() && h.session.Connected(), "only the friend loses contact");
    hostMute = false;
    bool again = false;
    for (int i = 0; i < 1200 && !again; ++i) Run(h, g, 1), again = g.session.TakeWorld(other);
    Check(again && other == world, "the level is sent afresh once they are back");
    Run(h, g, 5);
    Check(h.session.WorldArrived(), "and the host knows it is there");

    // Nothing gets through at all: not for ever.
    Fresh(h, g, "little-fish", "little-fish");
    current = &h.user; h.link.Host(tag);
    Run(h, g, 3);
    current = &g.user; g.link.Join(tag);
    Run(h, g, 60);
    loseType = kPieceMessage, loseFrom = 3, loseCount = 1 << 30;
    current = &h.user; h.session.SendWorld(world);
    Run(h, g, 1400);
    loseCount = 0;
    Check(h.session.Connected() && h.session.WorldPercent() < 0 && !h.session.WorldArrived(), "a transfer that is stuck is given up, so that the host can start another");
    current = &h.user; h.session.SendWorld(world);
    again = false;
    for (int i = 0; i < 1200 && !again; ++i) Run(h, g, 1), again = g.session.TakeWorld(other);
    Check(again && other == world, "and that one arrives");

    // why joining failed
    Fresh(h, g, "little-fish", "wrong-guess");
    current = &h.user; h.link.Host(tag);
    Run(h, g, 3);
    current = &g.user; g.link.JoinLobby(kLobby);
    Run(h, g, 60);
    Check(g.session.Why() == Fail::WrongPassword, "a wrong password is told apart");
    // Each message is given another version on its way, so each player sees the other as older or newer.
    auto versions = [&](uint16_t guests, uint16_t hosts, Fail told, bool older, const char* what) {
        Fresh(h, g, "little-fish", "little-fish");
        bool said = false;
        h.session.TakeMisfit(said);
        guestVersion = guests, hostVersion = hosts;
        current = &h.user; h.link.Host(tag);
        Run(h, g, 3);
        current = &g.user; g.link.JoinLobby(kLobby);
        Run(h, g, 60);
        const bool toldHost = h.session.TakeMisfit(said);
        Check(!g.session.Connected() && !h.session.Connected() && g.session.Why() == told && toldHost && said == older, what);
        Check(!h.session.TakeMisfit(said), "the host is told once");
        guestVersion = hostVersion = 0;
    };
    versions(16, 60000, Fail::YouOlder, true, "a friend with an older version is refused, and both know whose is older");
    versions(60000, 16, Fail::FriendOlder, false, "the same with an older host");
    Fresh(h, g, "little-fish", "other");
    current = &h.user; h.link.Host(tag);
    Run(h, g, 3);
    uint32_t tries = g.link.attempt;
    current = &g.user; g.link.Join(DeriveFromPassword("other", "lobby-tag"));
    Check(g.link.attempt == tries + 1 && g.link.Where() == Link::Way::Searching, "a try starts by searching");
    Run(h, g, 10);
    Check(g.link.fail == Fail::NoGame, "no game with that password is told apart");
    // the host changes the password while the lobby is open
    Fresh(h, g, "little-fish", "big-fish");
    current = &h.user; h.link.Host(tag);
    Run(h, g, 3);
    const uint64_t sameLobby = h.link.LobbyId();
    const std::string newTag = DeriveFromPassword("big-fish", "lobby-tag");
    h.session.SetPassword("big-fish"), h.link.Retag(newTag);
    Check(lobbyTag == newTag && h.link.LobbyId() == sameLobby && sameLobby, "a new password keeps the lobby, so invites stay good");
    current = &g.user; g.link.Join(tag);
    Run(h, g, 10);
    Check(g.link.fail == Fail::NoGame, "the old password finds nothing any more");
    current = &g.user; g.link.Join(newTag);
    Run(h, g, 60);
    Check(h.session.Connected() && g.session.Connected(), "the new password lets a friend in");
    Fresh(h, g, "little-fish", "little-fish");
    current = &h.user; h.link.Host(tag);
    Run(h, g, 3);
    current = &g.user; g.link.Join(tag);
    h.session.SetNotice(HostNotice::NotInLevel);
    Run(h, g, 60);
    Check(g.link.fail == Fail::None && g.session.Why() == Fail::None, "trying again clears the last failure");
    h.session.SetNotice(HostNotice::Busy);
    Run(h, g, 60);
    Check(g.session.Notice() == HostNotice::Busy, "the friend hears what they are waiting for");
    h.session.SetNotice(HostNotice::LoadingSave);
    Run(h, g, 4);
    Check(g.session.Notice() == HostNotice::LoadingSave, "and at once when the host loads a save");
    h.session.SetNotice(HostNotice::Busy);
    g.session.SetInside(true);
    cut = true;
    Run(h, g, 260);
    Check(g.session.Why() == Fail::Lost, "a dropped connection is told apart");
    cut = false;
    Run(h, g, 80);
    Check(h.session.Connected() && h.session.FriendInside(), "a friend who reconnects says they are already in the level");
    current = &h.user; h.session.Stop();
    Run(h, g, 5);
    Check(g.session.Why() == Fail::HostLeft || g.link.fail == Fail::HostLeft, "the host leaving is told apart");
    ++g.link.attempt;
    Check(g.session.Why() == Fail::None, "a new invite does not start with the old failure");
    Run(h, g, 2);
    Check(g.session.Why() == Fail::None, "nor find it again a moment later");

    // what the joining player sees
    JoinFlow f;
    JoinInput in;
    uint64_t t = 5000;
    f.Step(t, in);
    Check(f.phase == JoinFlow::Idle, "nothing is shown before joining");
    in.attempt = 1; in.searching = true;
    f.Step(t += 50, in);
    Check(f.phase == JoinFlow::Searching && f.Busy(), "searching");
    in.searching = false; in.entering = true; f.Step(t += 50, in);
    in.entering = false; in.inLobby = true; f.Step(t += 50, in);
    Check(f.phase == JoinFlow::Contacting, "connecting");
    in.connected = true; in.host = "Hosty"; in.notice = HostNotice::NotInLevel; f.Step(t += 50, in);
    Check(f.phase == JoinFlow::Waiting && f.Line().find("Waiting for Hosty") == 0, "waiting for the host to play");
    f.Step(t += 600000, in);
    Check(f.phase == JoinFlow::Waiting, "for as long as it takes");
    in.percent = 40; f.Step(t += 50, in);
    Check(f.phase == JoinFlow::Receiving && f.Line().find("40%") != std::string::npos, "downloading, with a percentage");
    JoinFlow still = f;
    JoinInput same = in;
    uint64_t later = t;
    for (int i = 0; i < 100; ++i) same.percent = i / 2 + 40, still.Step(later += 60000, same);
    Check(still.phase == JoinFlow::Receiving, "a slow download goes on for as long as it takes");
    for (int i = 0; i < 4; ++i) still.Step(later += 60000, same);
    Check(still.phase == JoinFlow::Failed && still.why == Fail::Lost, "one that stands still is an error, not a hang");
    in.percent = -1; in.loadWaiting = true; f.Step(t += 50, in);
    in.loadWaiting = false; in.loading = true; f.Step(t += 50, in);
    Check(f.phase == JoinFlow::Loading, "loading");
    JoinFlow stuck = f;
    stuck.Step(t + 300000, in);
    Check(stuck.phase == JoinFlow::Failed && stuck.why == Fail::Load, "a level that never loads is an error, not a hang");
    in.arrived = true;
    Check(f.Step(t += 50, in) && f.phase == JoinFlow::Joined && !f.Step(t += 50, in), "joined, said once");
    in = JoinInput(); in.attempt = 2; in.inLobby = true;
    f.Step(t += 50, in); f.Step(t += 50, in);
    f.Step(t += 26000, in);
    Check(f.phase == JoinFlow::Failed && f.why == Fail::NoAnswer && f.Code() == "Error BC-09", "failed to connect, with a code");
    in.attempt = 3; f.Step(t += 50, in);
    Check(f.phase != JoinFlow::Failed, "and trying again starts over");
    in.fail = Fail::Refused; in.detail = 5; f.Step(t += 50, in);
    Check(f.Code() == "Error BC-06-5" && !f.Line().empty(), "Steam's own number is in the code");
    for (int k = 1; k < static_cast<int>(Fail::kCount); ++k)
        if (!*Explain(static_cast<Fail>(k)).title || !*Explain(static_cast<Fail>(k)).help) Check(false, "every error is explained");

    // two copies on one PC
    LocalLink a, b;
    bool open = a.Open(true, 47820) && b.Open(false, 47820);
    Check(open, "the local test link opens");
    Session sa(a), sb(b);
    sa.Start("local");
    sb.Start("local");
    PlayerState pa = h.state, pb = g.state;
    for (int i = 0; i < 40; ++i, now += 50, Sleep(5)) sa.Tick(now, &pa), sb.Tick(now, &pb);
    Check(sa.Connected() && sb.Connected() && sa.HasFriendState() && sb.HasFriendState(), "two local copies find each other");
    sa.SendWorld(world);
    other.clear();
    for (int i = 0; i < 100 && !sa.WorldArrived(); ++i, now += 50, Sleep(5)) sa.Tick(now, &pa), sb.Tick(now, &pb);
    Check(sb.TakeWorld(other) && other == world, "and the world crosses between them");

    // and over a slow line that loses messages
    a.Slow(60, 15), b.Slow(60, 15);
    pa.location[0] += 50, pb.location[0] -= 50;
    auto big = world;
    big.insert(big.end(), world.begin(), world.end());
    sa.SendWorld(big);
    other.clear();
    bool got = false;
    for (int i = 0; i < 1500 && !got; ++i, now += 10, Sleep(5)) sa.Tick(now, &pa), sb.Tick(now, &pb), got = sb.TakeWorld(other);
    Check(got && other == big, "the world crosses whole over a slow line that loses messages");
    Check(sa.Connected() && sb.Connected(), "and they stay together");

    printf("%d failure(s)\n", failures);
    return failures;
}
