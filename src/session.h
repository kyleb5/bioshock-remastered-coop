#pragma once
// The co-op conversation between two players, independent of how bytes travel.
#include "dumper.h"
#include "joinflow.h"

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

struct Link {
    virtual ~Link() = default;
    virtual void Tick() = 0;
    virtual bool Active() const = 0;   // hosting, joining or joined
    virtual bool IsHost() const = 0;
    virtual bool HasPeer() const = 0;
    virtual uint64_t SelfId() const = 0;
    virtual uint64_t PeerId() const = 0;
    virtual uint64_t LobbyId() const = 0;
    virtual std::string SelfName() const = 0;
    virtual bool Send(const void* data, uint32_t size, bool reliable) = 0;
    virtual int Receive(void* data, uint32_t capacity) = 0;  // 0 when nothing waits
    virtual bool PeerInvited() const = 0;  // may come in without the password
    virtual void DropPeer() = 0;  // refuse this peer until the session is restarted
    virtual void Leave() = 0;
    // For the joining screen.
    enum class Way { Off, Searching, Entering, InLobby };
    virtual Way Where() const { return Active() ? Way::InLobby : Way::Off; }
    Fail fail = Fail::None;    // why the last try ended
    int failDetail = 0;        // Steam's number for it
    uint32_t attempt = 0;      // goes up with each try to join
};

// Slow hash of the password. `purpose` keeps the values for different jobs apart.
std::string DeriveFromPassword(const std::string& password, const std::string& purpose);

class Session {
public:
    explicit Session(Link& link) : link_(link) {}
    void Start(const std::string& password);
    void SetPassword(const std::string& password) { password_ = password; }  // host: for whoever joins from now on
    // Call often. `local` is null when this player is not in a level.
    void Tick(uint64_t now, const PlayerState* local);
    void Stop();  // say goodbye and leave
    bool Connected() const { return connected_; }
    bool HasFriendState() const { return haveFriend_; }
    const PlayerState& FriendState() const { return friend_; }
    const std::string& FriendName() const { return friendName_; }
    uint64_t Peer() const { return peer_; }
    Fail Why() const { return link_.attempt == attempt_ ? fail_ : Fail::None; }  // why joining or playing ended
    // Host, once each time: someone with another version of the mod tried to join.
    bool TakeMisfit(bool& theyAreOlder) { const bool is = misfit_; misfit_ = false; theyAreOlder = misfitOlder_; return is; }
    // Host: tells the friend what they are waiting for. Friend: reads it.
    void SetNotice(HostNotice n) { if (n != notice_) noticeAt_ = 0; notice_ = n; }  // a change goes out at once
    HostNotice Notice() const { return notice_; }
    // Friend: already in the host's world, so a reconnect must not load it again.
    void SetInside(bool inside) { inside_ = inside; }
    bool FriendInside() const { return friendInside_; }
    uint64_t FriendSeenAt() const { return seenAt_; }  // when their last position came

    // The host's world, as a save file. Host sends, friend takes.
    bool SendWorld(std::vector<uint8_t> bytes);
    bool WorldArrived() const { return arrived_; }  // the friend has all of it, unharmed
    bool TakeWorld(std::vector<uint8_t>& bytes);    // true once, when complete
    // Short messages about the shared level; unreliable ones may be lost.
    bool SendNote(const std::vector<uint8_t>& note, bool reliable);
    bool TakeNote(std::vector<uint8_t>& note);
    int WorldPercent() const;                       // -1 when nothing is on its way

private:
    void Reset();
    bool AnnounceWorld();
    void PumpWorld(uint64_t now);
    void HandleWorld(uint8_t type, const uint8_t* data, int size);
    void Handle(uint64_t now, const uint8_t* data, int size, const PlayerState* local);

    Link& link_;
    std::string password_, friendName_;
    PlayerState friend_ = {};
    uint64_t peer_ = 0, lastHeard_ = 0, lastHello_ = 0, lastSent_ = 0;
    uint32_t sendSeq_ = 0, friendSeq_ = 0;
    int failures_ = 0;
    std::vector<uint8_t> world_, buffer_;
    std::deque<std::vector<uint8_t>> notes_;
    Fail fail_ = Fail::None;
    uint32_t attempt_ = 0;     // the try to join that fail_ is about
    HostNotice notice_ = HostNotice::None;
    uint64_t noticeAt_ = 0;
    bool misfit_ = false, misfitOlder_ = false;
    bool inside_ = false, friendInside_ = false;
    uint64_t seenAt_ = 0, worldSum_ = 0;
    uint32_t worldId_ = 0, worldNext_ = 0, worldAcked_ = 0;  // in pieces
    uint32_t worldSize_ = 0;       // friend: of the one that is coming or came last; 0 for none
    uint64_t movedAt_ = 0, resentAt_ = 0, resendIn_ = 0;  // host: when an answer last brought it further
    bool sending_ = false, receiving_ = false, arrived_ = false, complete_ = false;
    bool connected_ = false, haveFriend_ = false, rejected_ = false;
};
