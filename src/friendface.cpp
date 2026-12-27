#include "friendface.h"
#include "dumper.h"
#include "face.h"
#include "ghost.h"

#include <windows.h>
#include <d3d11.h>
#include <atomic>
#include <mutex>
#include <thread>

namespace {

// The square around the mouth in each of the man's three pictures, at full size
// and at the two next smaller ones, as a number to know them by.
constexpr int kFirsts = 3, kMouthX = face::kLeft + 608, kMouthY = 320, kMouth = 64;
const uint64_t kKnown[face::kKinds][kFirsts] = {
    {0x229E5414714F093CULL, 0x18754B46838B7B34ULL, 0x7D9A8E913BECB67BULL},
    {0xBD021C4AF7D35F2FULL, 0xD16B7DC1CE80A1CDULL, 0x6C7D53E56C447B8EULL},
    {0xABDE0812E7A5C5F0ULL, 0x599B2F3BEEA24DD7ULL, 0x38331B6D4F92F46AULL},
};

uint64_t Number(const uint8_t* p, size_t n, uint64_t h) { while (n--) h = (h ^ *p++) * 1099511628211ull; return h; }
constexpr uint64_t kStart = 14695981039346656037ull;

// The game makes every picture empty and fills it a little later. So new ones of
// the right size and kind are noted here, and looked at once they are filled.
// (Watching which pictures it draws with does not work: Direct3D keeps the list
// of the context's functions inside the context and writes it anew all the time.)
using MakePicture = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D**);
MakePicture g_make = nullptr;
struct New { ID3D11Texture2D* picture; uint64_t at; int looks; };  // holds the picture
std::mutex g_lock;
std::vector<New> g_new;
constexpr uint64_t kLookAfter[] = {500, 3000, 15000};  // ms; then it is something else
constexpr int kLooks = sizeof kLookAfter / sizeof *kLookAfter;

bool Blocks(DXGI_FORMAT f) { return f == DXGI_FORMAT_BC1_UNORM || f == DXGI_FORMAT_BC1_UNORM_SRGB || f == DXGI_FORMAT_BC1_TYPELESS; }

HRESULT STDMETHODCALLTYPE Make(ID3D11Device* self, const D3D11_TEXTURE2D_DESC* d, const D3D11_SUBRESOURCE_DATA* data, ID3D11Texture2D** out)
{
    HRESULT hr = g_make(self, d, data, out);
    if (SUCCEEDED(hr) && d && out && *out && d->Usage == D3D11_USAGE_DEFAULT && d->Width == d->Height && Blocks(d->Format) &&
        d->Width >= (face::kFull >> (kFirsts - 1)) && d->Width <= face::kFull) {
        (*out)->AddRef();
        std::lock_guard<std::mutex> hold(g_lock);
        g_new.push_back({*out, GetTickCount64(), 0});
    }
    return hr;
}

// Lets go of a picture that nobody else uses any more.
bool Gone(ID3D11Texture2D* t)
{
    t->AddRef();
    if (t->Release() > 1) return false;
    t->Release();
    return true;
}

// Copies a part of one size of a picture back from the graphics card. Asking and
// reading are apart, since reading at once would make the game wait for the card.
ID3D11Texture2D* Ask(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11Texture2D* from, UINT size, int x, int y, int w, int h)
{
    D3D11_TEXTURE2D_DESC d;
    from->GetDesc(&d);
    d.Width = w, d.Height = h, d.MipLevels = 1, d.ArraySize = 1;
    d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ, d.MiscFlags = 0;
    ID3D11Texture2D* t = nullptr;
    if (FAILED(device->CreateTexture2D(&d, nullptr, &t))) return nullptr;
    D3D11_BOX box = {static_cast<UINT>(x), static_cast<UINT>(y), 0, static_cast<UINT>(x + w), static_cast<UINT>(y + h), 1};
    context->CopySubresourceRegion(t, 0, 0, 0, 0, from, size, &box);
    return t;
}
// S_OK, DXGI_ERROR_WAS_STILL_DRAWING when it is too early, or a failure.
HRESULT Read(ID3D11DeviceContext* context, ID3D11Texture2D* t, std::vector<uint8_t>& out)
{
    D3D11_TEXTURE2D_DESC d;
    t->GetDesc(&d);
    D3D11_MAPPED_SUBRESOURCE m;
    HRESULT hr = context->Map(t, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
    if (FAILED(hr)) return hr;
    const size_t row = static_cast<size_t>(d.Width) / 4 * 8, rows = d.Height / 4;
    out.resize(row * rows);
    for (size_t i = 0; i < rows; ++i) memcpy(&out[row * i], static_cast<uint8_t*>(m.pData) + m.RowPitch * i, row);
    context->Unmap(t, 0);
    return S_OK;
}

// One picture on its way: is it the man's? Then, once a friend is shown, its head
// is read, painted and put back.
struct Job {
    ID3D11Texture2D* picture;
    New from;
    enum { kAsking, kWaiting, kReading, kPainting } at = kAsking;
    ID3D11Texture2D* copy[face::kSizes] = {};
    int kind = 0, first = 0, count = 0;
    std::vector<uint8_t> sizes[face::kSizes];
    std::atomic<bool> done{false};
};
std::vector<Job*> g_jobs;

// False when there is nothing more to do for it.
bool Step(ID3D11Device* device, ID3D11DeviceContext* context, Job* j, bool shown)
{
    if (j->at == Job::kAsking) {
        std::vector<uint8_t> mouth;
        HRESULT hr = j->copy[0] ? Read(context, j->copy[0], mouth) : E_FAIL;
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return true;
        if (FAILED(hr)) return false;
        j->copy[0]->Release(), j->copy[0] = nullptr;
        const uint64_t n = Number(mouth.data(), mouth.size(), kStart);
        while (j->kind < face::kKinds && n != kKnown[j->kind][j->first]) ++j->kind;
        if (j->kind == face::kKinds) {
            if (++j->from.looks < kLooks) {  // perhaps not filled yet
                j->picture->AddRef();
                std::lock_guard<std::mutex> hold(g_lock);
                g_new.push_back(j->from);
            }
            return false;
        }
        D3D11_TEXTURE2D_DESC d;
        j->picture->GetDesc(&d);
        Log("face: picture %d found, %u wide, %u sizes", j->kind, d.Width, d.MipLevels);
        j->at = Job::kWaiting;
        return true;
    }
    if (j->at == Job::kWaiting) {
        if (Gone(j->picture)) { j->picture = nullptr; return false; }
        if (!shown) return true;
        D3D11_TEXTURE2D_DESC d;
        j->picture->GetDesc(&d);
        for (int s = j->first; s < face::kSizes && s - j->first < static_cast<int>(d.MipLevels); ++s, ++j->count)
            if (!(j->copy[j->count] = Ask(device, context, j->picture, s - j->first, face::kLeft >> s, 0, face::kWide >> s, face::kHigh >> s))) break;
        j->at = Job::kReading;
        return j->count > 0;
    }
    if (j->at == Job::kReading) {
        for (int s = 0; s < j->count; ++s) {
            if (!j->copy[s]) continue;
            HRESULT hr = Read(context, j->copy[s], j->sizes[s]);
            if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return true;
            if (FAILED(hr)) return false;
            j->copy[s]->Release(), j->copy[s] = nullptr;
        }
        j->at = Job::kPainting;
        std::thread([j] { face::Paint(static_cast<face::Kind>(j->kind), j->sizes, j->first, j->count); j->done = true; }).detach();
        return true;
    }
    if (!j->done) return true;
    for (int s = 0; s < j->count; ++s) {
        int at = s + j->first, w = face::kWide >> at, h = face::kHigh >> at;
        D3D11_BOX box = {static_cast<UINT>(face::kLeft >> at), 0, 0, static_cast<UINT>((face::kLeft >> at) + w), static_cast<UINT>(h), 1};
        context->UpdateSubresource(j->picture, s, &box, j->sizes[s].data(), w / 4 * 8, 0);
    }
    Log("face: picture %d painted", j->kind);
    return false;
}

}  // namespace

void FriendFaceWatch(ID3D11Device* any)
{
    void** table = *reinterpret_cast<void***>(any);  // one list for all devices
    constexpr int kMake = 5;                         // ID3D11Device::CreateTexture2D
    DWORD old = 0;
    if (g_make || !VirtualProtect(&table[kMake], sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) return;
    g_make = reinterpret_cast<MakePicture>(table[kMake]);
    InterlockedExchangePointer(&table[kMake], reinterpret_cast<void*>(&Make));
    VirtualProtect(&table[kMake], sizeof(void*), old, &old);
}

void FriendFaceFrame(ID3D11Device* device, ID3D11DeviceContext* context)
{
    float head[3];
    const bool shown = GhostHead(head);
    for (size_t i = 0; i < g_jobs.size(); ++i) {
        Job* j = g_jobs[i];
        if (Step(device, context, j, shown)) continue;
        for (auto* c : j->copy) if (c) c->Release();
        if (j->picture) j->picture->Release();
        delete j;
        g_jobs.erase(g_jobs.begin() + i--);
    }

    const uint64_t now = GetTickCount64();
    std::vector<New> ready;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        for (size_t i = 0; i < g_new.size(); ++i) {
            const bool gone = Gone(g_new[i].picture), look = !gone && device && context && ready.size() < 8 && now - g_new[i].at >= kLookAfter[g_new[i].looks];
            if (!gone && !look) continue;
            if (look) ready.push_back(g_new[i]);
            g_new[i] = g_new.back(), g_new.pop_back(), --i;
        }
    }
    for (const New& n : ready) {
        D3D11_TEXTURE2D_DESC d;
        n.picture->GetDesc(&d);
        auto* j = new Job;
        j->picture = n.picture, j->from = n;
        while ((face::kFull >> j->first) > static_cast<int>(d.Width)) ++j->first;
        j->copy[0] = Ask(device, context, n.picture, 0, kMouthX >> j->first, kMouthY >> j->first, kMouth, kMouth);
        g_jobs.push_back(j);
    }
}
