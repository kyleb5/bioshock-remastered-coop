#include "version.h"
#include "session.h"
#include "friendtag.h"

#include <bcrypt.h>
#include <cmath>
#include <cstring>

namespace {

constexpr uint32_t kMagic = 0x4F435342;  // "BSCO"
constexpr uint16_t kVersion = BSCOOP_PROTOCOL;
enum Type : uint8_t { kHello = 1, kWelcome, kReject, kState, kPing, kBye, kWorld, kPiece, kGot, kNotice, kNote };
enum Reason : uint8_t { kBadPassword = 1, kBadVersion };

#pragma pack(push, 1)
struct Header { uint32_t magic; uint16_t version; uint8_t type; uint8_t reason; };
struct Hello { Header h; char proof[64]; char name[64]; };
struct Welcome { Header h; char name[64]; };
struct State { Header h; uint32_t seq; char path[96]; float location[3]; int32_t rotation[3];
               uint8_t health, eve, paused, action, actionCount, weapon, life, stance, suit, plasmid; };
struct World { Header h; uint32_t id, size; uint64_t sum; };
struct Piece { Header h; uint32_t id, index; };          // the bytes follow
struct Got { Header h; uint32_t id, next; uint8_t bad; };  // how many pieces have come
#pragma pack(pop)

constexpr uint32_t kPieceSize = 8192, kAhead = 24, kBiggestWorld = 32u << 20;
// When Steam's connection breaks and comes back, what was on its way is gone for good,
// messages that should always arrive included. So the host sends again what is not answered.
constexpr uint64_t kResend = 4000, kResendMost = 16000, kGiveUp = 60000;

uint32_t Pieces(size_t size) { return static_cast<uint32_t>((size + kPieceSize - 1) / kPieceSize); }

uint64_t Sum(const std::vector<uint8_t>& b)  // FNV-1a, against damage
{
    uint64_t h = 14695981039346656037ull;
    for (uint8_t c : b) h = (h ^ c) * 1099511628211ull;
    return h;
}

Header MakeHeader(Type type, uint8_t reason = 0) { return {kMagic, kVersion, type, reason}; }

// Names and paths come from the other machine: keep them printable and bounded.
std::string Clean(const char* text, size_t cap)
{
    std::string s;
    for (size_t i = 0; i < cap && text[i]; ++i)
        s += (static_cast<unsigned char>(text[i]) < 0x20 || text[i] == 0x7F) ? '?' : text[i];
    return s;
}

bool Same(const char* a, const char* b, size_t n)  // constant time
{
    unsigned diff = 0;
    for (size_t i = 0; i < n; ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

}  // namespace

std::string DeriveFromPassword(const std::string& password, const std::string& purpose)
{
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0)
        return {};
    uint8_t out[32] = {};
    std::string salt = "bscoop|" + purpose;
    NTSTATUS status = BCryptDeriveKeyPBKDF2(
        alg, reinterpret_cast<PUCHAR>(const_cast<char*>(password.data())), static_cast<ULONG>(password.size()),
        reinterpret_cast<PUCHAR>(&salt[0]), static_cast<ULONG>(salt.size()), 200000, out, sizeof out, 0);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (status < 0) return {};
    static const char hex[] = "0123456789abcdef";
    std::string s;
    for (uint8_t b : out) { s += hex[b >> 4]; s += hex[b & 15]; }
    return s;
}

void Session::Start(const std::string& password)
{
    password_ = password;
    failures_ = 0;
    rejected_ = inside_ = false;
    fail_ = Fail::None;
    peer_ = 0;
    Reset();
}

void Session::Stop()
{
    if (connected_) {
        Header bye = MakeHeader(kBye);
        link_.Send(&bye, sizeof bye, true);
    }
    link_.Leave();
    peer_ = 0;
    Reset();
}

void Session::Reset()
{
    connected_ = haveFriend_ = false;
    friendName_.clear();
    friendSeq_ = 0;
    lastHello_ = lastSent_ = seenAt_ = 0;
    world_.clear();
    notes_.clear();
    sending_ = receiving_ = arrived_ = complete_ = friendInside_ = false;
    worldSize_ = 0;
    notice_ = HostNotice::None;
    noticeAt_ = 0;
}

bool Session::SendWorld(std::vector<uint8_t> bytes)
{
    if (!connected_ || !link_.IsHost() || bytes.empty() || bytes.size() > kBiggestWorld) return false;
    world_ = std::move(bytes);
    worldSum_ = Sum(world_);
    arrived_ = false;
    return sending_ = AnnounceWorld();
}

// From the first piece, under a new number.
bool Session::AnnounceWorld()
{
    ++worldId_;
    worldNext_ = worldAcked_ = 0;
    movedAt_ = 0;
    World m = {MakeHeader(kWorld), worldId_, static_cast<uint32_t>(world_.size()), worldSum_};
    return link_.Send(&m, sizeof m, true);
}

bool Session::TakeWorld(std::vector<uint8_t>& bytes)
{
    if (!complete_) return false;
    complete_ = false;
    bytes = std::move(world_);
    world_.clear();
    return true;
}

bool Session::SendNote(const std::vector<uint8_t>& note, bool reliable)
{
    if (!connected_ || note.empty() || note.size() > 1100) return false;
    std::vector<uint8_t> out(sizeof(Header) + note.size());
    Header h = MakeHeader(kNote);
    memcpy(out.data(), &h, sizeof h);
    memcpy(out.data() + sizeof h, note.data(), note.size());
    return link_.Send(out.data(), static_cast<uint32_t>(out.size()), reliable);
}

bool Session::TakeNote(std::vector<uint8_t>& note)
{
    if (notes_.empty()) return false;
    note = std::move(notes_.front());
    notes_.pop_front();
    return true;
}

int Session::WorldPercent() const
{
    if ((!sending_ && !receiving_) || world_.empty()) return -1;
    return static_cast<int>(100ull * (sending_ ? worldAcked_ : worldNext_) / Pieces(world_.size()));
}

// A few pieces at a time, so positions still get through.
void Session::PumpWorld(uint64_t now)
{
    if (!sending_) return;
    uint32_t all = Pieces(world_.size());
    if (!movedAt_) movedAt_ = resentAt_ = now, resendIn_ = kResend;
    if (now - movedAt_ > kGiveUp) {
        Log("world: no answer to piece %u of %u for a minute; starting over", worldAcked_, all);
        sending_ = false;
        world_.clear();
        return;
    }
    if (now - resentAt_ >= resendIn_) {
        Log("world: no answer to piece %u of %u; sending it again", worldAcked_, all);
        resentAt_ = now;
        resendIn_ = resendIn_ * 2 < kResendMost ? resendIn_ * 2 : kResendMost;
        if (!worldAcked_) {  // perhaps not even the announcement arrived
            World m = {MakeHeader(kWorld), worldId_, static_cast<uint32_t>(world_.size()), worldSum_};
            if (!link_.Send(&m, sizeof m, true)) return;
        }
        worldNext_ = worldAcked_;
    }
    while (sending_ && worldNext_ < all && worldNext_ < worldAcked_ + kAhead) {
        Piece p = {MakeHeader(kPiece), worldId_, worldNext_};
        size_t at = static_cast<size_t>(worldNext_) * kPieceSize;
        size_t n = world_.size() - at < kPieceSize ? world_.size() - at : kPieceSize;
        std::vector<uint8_t> out(sizeof p + n);
        memcpy(out.data(), &p, sizeof p);
        memcpy(out.data() + sizeof p, world_.data() + at, n);
        if (!link_.Send(out.data(), static_cast<uint32_t>(out.size()), true)) return;  // full; try again shortly
        ++worldNext_;
    }
}

void Session::HandleWorld(uint8_t type, const uint8_t* data, int size)
{
    if (type == kGot && link_.IsHost() && size == sizeof(Got)) {
        Got m;
        memcpy(&m, data, sizeof m);
        // After sending again, an answer can be about pieces from the first time.
        if (!sending_ || m.id != worldId_ || m.next > Pieces(world_.size()) || m.next < worldAcked_) return;
        if (m.next > worldAcked_) movedAt_ = 0;
        worldAcked_ = m.next;
        if (worldNext_ < worldAcked_) worldNext_ = worldAcked_;
        if (m.bad) {
            Log("co-op: the world arrived damaged");
            sending_ = false;
        } else if (worldAcked_ == Pieces(world_.size())) {
            sending_ = false;
            arrived_ = true;
            world_.clear();
        }
        return;
    }
    if (link_.IsHost()) return;  // only the host's world is ever loaded
    const auto answer = [&](bool bad) {
        Got g = {MakeHeader(kGot), worldId_, worldNext_, static_cast<uint8_t>(bad)};
        link_.Send(&g, sizeof g, true);
    };
    if (type == kWorld && size == sizeof(World)) {
        World m;
        memcpy(&m, data, sizeof m);
        if (!m.size || m.size > kBiggestWorld) return;
        if (worldSize_ == m.size && worldId_ == m.id && worldSum_ == m.sum) return answer(false);  // sent again
        world_.assign(m.size, 0);
        worldId_ = m.id;
        worldSum_ = m.sum;
        worldSize_ = m.size;
        worldNext_ = 0;
        receiving_ = true;
        complete_ = false;
    } else if (type == kPiece && worldSize_ && size > static_cast<int>(sizeof(Piece))) {
        Piece p;
        memcpy(&p, data, sizeof p);
        if (p.id == worldId_ && p.index < worldNext_) {  // had it: the answer got lost
            if (p.index + 1 == worldNext_ || !receiving_) answer(false);
            return;
        }
        if (!receiving_) return;
        size_t at = static_cast<size_t>(worldNext_) * kPieceSize, n = size - sizeof p;
        if (p.id != worldId_ || p.index != worldNext_ || at >= world_.size()) return;
        if (n != (world_.size() - at < kPieceSize ? world_.size() - at : kPieceSize)) return;
        memcpy(world_.data() + at, data + sizeof p, n);
        ++worldNext_;
        bool bad = false;
        if (worldNext_ == Pieces(world_.size())) {
            receiving_ = false;
            complete_ = Sum(world_) == worldSum_;
            bad = !complete_;
            if (bad) fail_ = Fail::Damaged, worldSize_ = 0;
        }
        answer(bad);
    }
}

void Session::Tick(uint64_t now, const PlayerState* local)
{
    link_.Tick();
    if (link_.attempt != attempt_) {  // an invite, too, starts with a clean slate
        attempt_ = link_.attempt;
        fail_ = Fail::None;
        rejected_ = false;
    }
    uint64_t peer = link_.HasPeer() ? link_.PeerId() : 0;
    if (peer != peer_) {
        if (connected_) Log("co-op: %s left", friendName_.c_str());
        peer_ = peer;
        rejected_ = false;
        failures_ = 0;
        lastHeard_ = now;
        Reset();
    }
    if (!peer_) return;

    buffer_.resize(kPieceSize + 256);
    uint8_t* buffer = buffer_.data();
    for (int i = 0; i < 64; ++i) {
        int size = link_.Receive(buffer, static_cast<uint32_t>(buffer_.size()));
        if (size <= 0) break;
        Handle(now, buffer, size, local);
        if (!link_.HasPeer()) return;
    }

    if (connected_ && now - lastHeard_ > 10000) {
        Log("co-op: lost contact with %s", friendName_.c_str());
        fail_ = Fail::Lost;
        Reset();
    }

    if (!connected_) {
        if (!link_.IsHost() && !rejected_ && now - lastHello_ >= 2000) {
            std::string proof = DeriveFromPassword(
                password_, "proof|" + std::to_string(link_.LobbyId()) + "|" + std::to_string(link_.SelfId()));
            Hello m = {MakeHeader(kHello, inside_ ? 1 : 0), {}, {}};
            memcpy(m.proof, proof.data(), proof.size() < 64 ? proof.size() : 64);
            strncpy_s(m.name, link_.SelfName().c_str(), _TRUNCATE);
            link_.Send(&m, sizeof m, true);
            lastHello_ = now;
        }
        return;
    }

    PumpWorld(now);
    if (link_.IsHost() && now - noticeAt_ >= 1000) {
        noticeAt_ = now;
        Header m = MakeHeader(kNotice, static_cast<uint8_t>(notice_));
        link_.Send(&m, sizeof m, false);
    }
    if (local && now - lastSent_ >= 50) {
        State m = {MakeHeader(kState), ++sendSeq_, {}, {}, {}, local->health, local->eve, local->paused, local->action,
                   local->actionCount, local->weapon, local->life, local->stance, local->suit, local->plasmid};
        memcpy(m.path, local->path, sizeof m.path);
        memcpy(m.location, local->location, sizeof m.location);
        for (int i = 0; i < 3; ++i) m.rotation[i] = local->rotation[i];
        link_.Send(&m, sizeof m, false);
        lastSent_ = now;
    } else if (!local && now - lastSent_ >= 1000) {
        Header m = MakeHeader(kPing);
        link_.Send(&m, sizeof m, false);
        lastSent_ = now;
    }
}

void Session::Handle(uint64_t now, const uint8_t* data, int size, const PlayerState*)
{
    Header h;
    if (size < static_cast<int>(sizeof h)) return;
    memcpy(&h, data, sizeof h);
    if (h.magic != kMagic) return;

    if (h.version != kVersion) {
        if (link_.IsHost() && h.type == kHello) {
            Header no = MakeHeader(kReject, kBadVersion);
            link_.Send(&no, sizeof no, true);
            misfit_ = true, misfitOlder_ = h.version < kVersion;
        }
        Log("co-op: the other player has a different mod version (theirs %u, yours %u)", h.version, kVersion);
        fail_ = h.version > kVersion ? Fail::YouOlder : Fail::FriendOlder;
        rejected_ = true;
        return;
    }

    if (h.type == kHello && link_.IsHost() && size == sizeof(Hello)) {
        Hello m;
        memcpy(&m, data, sizeof m);
        std::string want = DeriveFromPassword(
            password_, "proof|" + std::to_string(link_.LobbyId()) + "|" + std::to_string(peer_));
        bool right = want.size() == 64 && Same(want.data(), m.proof, 64);
        if (!right && !link_.PeerInvited()) {
            Header no = MakeHeader(kReject, kBadPassword);
            link_.Send(&no, sizeof no, true);
            Log("co-op: refused a player with the wrong password");
            if (++failures_ >= 3) link_.DropPeer();
            return;
        }
        Welcome ok = {MakeHeader(kWelcome), {}};
        strncpy_s(ok.name, link_.SelfName().c_str(), _TRUNCATE);
        link_.Send(&ok, sizeof ok, true);
        friendName_ = Clean(m.name, sizeof m.name);
        LogHide(friendName_.c_str());
        if (!connected_) Log("co-op: %s joined", friendName_.c_str());
        friendInside_ = h.reason == 1;
        if (connected_ && sending_) {  // they lost contact and have forgotten what had come
            Log("world: %s is back; sending the level from the start", friendName_.c_str());
            sending_ = AnnounceWorld();
        }
        connected_ = true;
        lastHeard_ = now;
    } else if (h.type == kWelcome && !link_.IsHost() && size == sizeof(Welcome)) {
        Welcome m;
        memcpy(&m, data, sizeof m);
        friendName_ = Clean(m.name, sizeof m.name);
        LogHide(friendName_.c_str());
        if (!connected_) Log("co-op: connected to %s", friendName_.c_str());
        fail_ = Fail::None;
        connected_ = true;
        lastHeard_ = now;
    } else if (h.type == kReject && !link_.IsHost()) {
        Log("co-op: the host refused (%s)", h.reason == kBadPassword ? "wrong password" : "different mod version");
        fail_ = h.reason == kBadPassword ? Fail::WrongPassword : Fail::OtherVersion;
        rejected_ = true;
    } else if (!connected_) {
        return;  // nothing else counts before the password is checked
    } else if (h.type == kNote && size > static_cast<int>(sizeof h) && size <= 1200) {
        lastHeard_ = now;
        if (notes_.size() < 1000) notes_.emplace_back(data + sizeof h, data + size);
    } else if (h.type == kState && size == sizeof(State)) {
        State m;
        memcpy(&m, data, sizeof m);
        lastHeard_ = now;
        if (haveFriend_ && static_cast<int32_t>(m.seq - friendSeq_) <= 0) return;  // old or repeated
        for (float v : m.location)
            if (!std::isfinite(v)) return;
        friendSeq_ = m.seq;
        strncpy_s(friend_.path, Clean(m.path, sizeof m.path).c_str(), _TRUNCATE);
        memcpy(friend_.location, m.location, sizeof friend_.location);
        for (int i = 0; i < 3; ++i) friend_.rotation[i] = m.rotation[i];
        friend_.health = m.health > 100 ? 100 : m.health;
        friend_.eve = m.eve > 100 ? 100 : m.eve;
        friend_.paused = m.paused > kKeyPressed ? uint8_t(kInMenu) : m.paused;
        friend_.action = m.action < kActions ? m.action : static_cast<uint8_t>(kNoAction);
        friend_.actionCount = m.actionCount;
        friend_.weapon = m.weapon < kWeapons ? m.weapon : static_cast<uint8_t>(kNoWeapon);
        friend_.life = m.life;
        friend_.stance = m.stance;
        friend_.suit = m.suit;
        friend_.plasmid = m.plasmid < kPlasmidKinds ? m.plasmid : 0;
        haveFriend_ = true;
        seenAt_ = now;
    } else if (h.type == kWorld || h.type == kPiece || h.type == kGot) {
        lastHeard_ = now;
        HandleWorld(h.type, data, size);
    } else if (h.type == kNotice && !link_.IsHost()) {
        lastHeard_ = now;
        if (h.reason <= static_cast<uint8_t>(HostNotice::LoadingSave)) notice_ = static_cast<HostNotice>(h.reason);
    } else if (h.type == kPing) {
        lastHeard_ = now;
    } else if (h.type == kBye) {
        Log("co-op: %s left", friendName_.c_str());
        Reset();
        if (!link_.IsHost()) {
            fail_ = Fail::HostLeft;
            link_.Leave();
        }
    }
}
