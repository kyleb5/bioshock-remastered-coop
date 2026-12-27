// The CO-OP entry is made by applying steps to the player's own pausePC.swf, so that no
// game file is carried. Used by the mod itself and by the installer.
#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace menupatch {
using Bytes = std::vector<uint8_t>;

inline bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

inline bool Read(const std::wstring& path, Bytes& out)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size = {};
    DWORD got = 0;
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart < 200 << 20;
    if (ok) {
        out.resize(static_cast<size_t>(size.QuadPart));
        ok = out.empty() || (ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &got, nullptr) && got == out.size());
    }
    CloseHandle(f);
    return ok;
}

// Written beside the target first, so a full disk or a crash never leaves half a file.
inline bool Write(const std::wstring& path, const uint8_t* data, size_t size)
{
    std::wstring temp = path + L".bscoop-new";
    HANDLE f = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = WriteFile(f, data, static_cast<DWORD>(size), &wrote, nullptr) && wrote == size;
    ok = CloseHandle(f) && ok;
    if (ok) ok = MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileW(temp.c_str());
    return ok;
}

// SHA-256, written out. Windows' own (bcrypt) loads a DLL when first used, and Steam uses it while
// it is being loaded itself: at the start of the game the two then wait for each other for ever.
inline bool IsHash(const Bytes& data, const uint8_t want[32])
{
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
        0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
        0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
        0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    auto turn = [](uint32_t x, int n) { return x >> n | x << (32 - n); };
    auto block = [&](const uint8_t* p) {
        uint32_t w[64], v[8];
        for (int i = 0; i < 16; ++i) w[i] = uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
        for (int i = 16; i < 64; ++i)
            w[i] = w[i - 16] + (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ w[i - 2] >> 10);
        memcpy(v, h, sizeof v);
        for (int i = 0; i < 64; ++i) {
            uint32_t a = v[7] + (turn(v[4], 6) ^ turn(v[4], 11) ^ turn(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            uint32_t b = (turn(v[0], 2) ^ turn(v[0], 13) ^ turn(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            memmove(v + 1, v, 7 * sizeof *v);
            v[4] += a;
            v[0] = a + b;
        }
        for (int i = 0; i < 8; ++i) h[i] += v[i];
    };
    size_t at = 0;
    for (; data.size() - at >= 64; at += 64) block(&data[at]);
    uint8_t last[128] = {};
    const size_t rest = data.size() - at, size = rest < 56 ? 64 : 128;
    if (rest) memcpy(last, &data[at], rest);
    last[rest] = 0x80;
    const uint64_t bits = uint64_t(data.size()) * 8;
    for (int i = 0; i < 8; ++i) last[size - 1 - i] = uint8_t(bits >> (8 * i));
    for (size_t i = 0; i < size; i += 64) block(last + i);
    for (int i = 0; i < 32; ++i) if (want[i] != uint8_t(h[i / 4] >> (24 - 8 * (i % 4)))) return false;
    return true;
}

struct Part { const uint8_t* data = nullptr; size_t size = 0; };
inline Part Inside(HMODULE module, int id)
{
    HRSRC r = FindResourceW(module, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    HGLOBAL g = r ? LoadResource(module, r) : nullptr;
    return g ? Part{static_cast<const uint8_t*>(LockResource(g)), SizeofResource(module, r)} : Part{};
}

struct Patch {
    uint32_t before = 0, after = 0, steps = 0;
    const uint8_t *hashBefore = nullptr, *hashAfter = nullptr, *at = nullptr, *end = nullptr;
    bool Open(Part p)
    {
        if (p.size < 80 || memcmp(p.data, "BSCP", 4)) return false;
        memcpy(&before, p.data + 4, 12);
        hashBefore = p.data + 16;
        hashAfter = p.data + 48;
        at = p.data + 80;
        end = p.data + p.size;
        return true;
    }
    bool Apply(const Bytes& from, Bytes& to) const
    {
        const uint8_t* p = at;
        auto number = [&](uint32_t& v) { if (end - p < 4) return false; memcpy(&v, p, 4); p += 4; return true; };
        to.clear();
        to.reserve(after);
        for (uint32_t i = 0; i < steps; ++i) {
            if (p >= end) return false;
            uint32_t a = 0, n = 0;
            if (*p++ == 0) {
                if (!number(a) || !number(n) || a > from.size() || n > from.size() - a) return false;
                to.insert(to.end(), from.begin() + a, from.begin() + a + n);
            } else {
                if (!number(n) || n > static_cast<size_t>(end - p)) return false;
                to.insert(to.end(), p, p + n);
                p += n;
            }
        }
        return to.size() == after && IsHash(to, hashAfter);
    }
};
}  // namespace menupatch
