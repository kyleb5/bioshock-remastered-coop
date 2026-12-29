#pragma once
// For testing with two copies of the game on one PC: carries a Session over
// this computer's own loopback address. Never reachable from the network.
#include "session.h"

#include <deque>

class LocalLink : public Link {
public:
    bool Open(bool host, unsigned short firstPort = 47810);
    void Tick() override;
    bool Active() const override { return socket_ != ~uintptr_t(0); }
    bool IsHost() const override { return host_; }
    bool HasPeer() const override { return Active() && (!host_ || heard_); }
    uint64_t SelfId() const override { return host_ ? 1 : 2; }
    uint64_t PeerId() const override { return host_ ? 2 : 1; }
    uint64_t LobbyId() const override { return 1; }
    std::string SelfName() const override { return host_ ? "Local host" : "Local friend"; }
    bool Send(const void* data, uint32_t size, bool reliable) override;
    int Receive(void* data, uint32_t capacity) override;
    bool PeerInvited() const override { return true; }
    void DropPeer() override {}
    void Leave() override;
    // As over the internet: every message takes `delay` ms and up to half as much
    // again, and `lost` of 100 that may get lost do.
    void Slow(int delay, int lost) { delay_ = delay, lost_ = lost; }

private:
    bool Now(const void* data, uint32_t size);
    // As when Steam's connection breaks and comes back: with a number in the file
    // "bscoop-testlose", that piece of the next level sent is lost, once.
    bool Loses(const uint8_t* data, uint32_t size);
    int pieces_ = 0;
    struct Waiting { uint64_t at; std::string data; };
    std::deque<Waiting> loose_, sure_;
    int delay_ = 0, lost_ = 0;
    uintptr_t socket_ = ~uintptr_t(0);
    bool host_ = false;
    unsigned short port_ = 0;
    uint64_t heard_ = 0;
    std::deque<std::string> inbox_;
};
