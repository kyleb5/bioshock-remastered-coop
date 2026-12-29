#include <winsock2.h>  // before windows.h, which would bring in its older version
#include <windows.h>

#include "locallink.h"
#include <cstdlib>
#include <cstring>

namespace {
sockaddr_in Address(bool host, u_short firstPort)
{
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(static_cast<u_short>(host ? firstPort : firstPort + 1));
    return a;
}
}  // namespace

bool LocalLink::Open(bool host, unsigned short firstPort)
{
    WSADATA w;
    if (WSAStartup(MAKEWORD(2, 2), &w)) return false;
    host_ = host;
    port_ = firstPort;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in me = Address(host, port_);
    u_long now = 1;
    int room = 4 << 20;
    if (s == INVALID_SOCKET || bind(s, reinterpret_cast<sockaddr*>(&me), sizeof me) || ioctlsocket(s, FIONBIO, &now)) {
        if (s != INVALID_SOCKET) closesocket(s);
        return false;
    }
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<char*>(&room), sizeof room);
    socket_ = s;
    ++attempt;
    return true;
}

void LocalLink::Tick()
{
    if (!Active()) return;
    const uint64_t now = GetTickCount64();
    for (size_t i = 0; i < loose_.size();)
        if (loose_[i].at <= now) Now(loose_[i].data.data(), static_cast<uint32_t>(loose_[i].data.size())), loose_.erase(loose_.begin() + i);
        else ++i;
    while (!sure_.empty() && sure_.front().at <= now && Now(sure_.front().data.data(), static_cast<uint32_t>(sure_.front().data.size()))) sure_.pop_front();
    char data[16384];
    for (int i = 0; i < 256; ++i) {
        sockaddr_in from = {};
        int size = sizeof from;
        int got = recvfrom(socket_, data, sizeof data, 0, reinterpret_cast<sockaddr*>(&from), &size);
        if (got < 0) {
            if (WSAGetLastError() == WSAECONNRESET) continue;  // the other copy is not running yet
            break;
        }
        if (from.sin_port != Address(!host_, port_).sin_port) continue;
        heard_ = GetTickCount64();
        inbox_.emplace_back(data, got);
    }
    if (heard_ && GetTickCount64() - heard_ > 15000) heard_ = 0;
}

bool LocalLink::Loses(const uint8_t* data, uint32_t size)
{
    if (size < 8 || (data[6] != 7 && data[6] != 8)) return false;  // a level announced, and a piece of one
    if (data[6] == 7) return pieces_ = 0, false;
    ++pieces_;
    char text[16] = {};
    DWORD got = 0;
    HANDLE f = CreateFileW(L"bscoop-testlose", GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    ReadFile(f, text, sizeof text - 1, &got, nullptr);
    CloseHandle(f);
    if (atoi(text) != pieces_) return false;
    DeleteFileW(L"bscoop-testlose");
    return true;
}

bool LocalLink::Send(const void* data, uint32_t size, bool reliable)
{
    if (!Active()) return false;
    if (reliable && Loses(static_cast<const uint8_t*>(data), size)) return true;
    if (!delay_ && !lost_) return Now(data, size);
    if (!reliable && rand() % 100 < lost_) return true;
    // A lost one that has to arrive is sent again, and the ones after it wait.
    uint64_t at = GetTickCount64() + delay_ + (delay_ > 1 ? rand() % (delay_ / 2 + 1) : 0);
    if (reliable && rand() % 100 < lost_) at += 2 * delay_ + 50;
    (reliable ? sure_ : loose_).push_back({at, std::string(static_cast<const char*>(data), size)});
    return true;
}

bool LocalLink::Now(const void* data, uint32_t size)
{
    sockaddr_in to = Address(!host_, port_);
    return sendto(socket_, static_cast<const char*>(data), size, 0, reinterpret_cast<sockaddr*>(&to), sizeof to) ==
           static_cast<int>(size);
}

int LocalLink::Receive(void* data, uint32_t capacity)
{
    while (!inbox_.empty()) {
        std::string m = std::move(inbox_.front());
        inbox_.pop_front();
        if (m.empty() || m.size() > capacity) continue;
        memcpy(data, m.data(), m.size());
        return static_cast<int>(m.size());
    }
    return 0;
}

void LocalLink::Leave()
{
    if (Active()) closesocket(socket_);
    socket_ = ~uintptr_t(0);
    heard_ = 0;
    inbox_.clear();
    loose_.clear();
    sure_.clear();
}
