#include "friendface.h"
#include "dumper.h"
#include "face.h"
#include "ghost.h"

#include <windows.h>
#include <d3d11.h>
#include <atomic>
#include <mutex>
#include <thread>
#include <unordered_set>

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

using SetViews = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, ID3D11ShaderResourceView* const*);
SetViews g_setViews = nullptr;
std::atomic<bool> g_look{false};
std::mutex g_lock;
std::unordered_set<void*> g_seen;           // views already looked at, for a while
std::vector<ID3D11Texture2D*> g_found;      // pictures of the right size and kind; each held
// {5E0C1A57-2D7B-4B8E-9C35-6F0B7D2A41C3}: a picture that was looked at carries this
const GUID kLooked = {0x5e0c1a57, 0x2d7b, 0x4b8e, {0x9c, 0x35, 0x6f, 0x0b, 0x7d, 0x2a, 0x41, 0xc3}};

bool Blocks(DXGI_FORMAT f) { return f == DXGI_FORMAT_BC1_UNORM || f == DXGI_FORMAT_BC1_UNORM_SRGB || f == DXGI_FORMAT_BC1_TYPELESS; }

void Consider(ID3D11ShaderResourceView* view)
{
    if (!g_seen.insert(view).second) return;
    ID3D11Resource* r = nullptr;
    view->GetResource(&r);
    if (!r) return;
    ID3D11Texture2D* t = nullptr;
    if (SUCCEEDED(r->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&t)))) {
        D3D11_TEXTURE2D_DESC d;
        t->GetDesc(&d);
        uint8_t one = 1;
        UINT size = 1;
        if (d.Width == d.Height && Blocks(d.Format) && d.Width >= (face::kFull >> (kFirsts - 1)) && d.Width <= face::kFull &&
            FAILED(t->GetPrivateData(kLooked, &size, &one))) {
            t->SetPrivateData(kLooked, 1, &one);
            t->AddRef();
            g_found.push_back(t);
        }
        t->Release();
    }
    r->Release();
}

void STDMETHODCALLTYPE Views(ID3D11DeviceContext* self, UINT first, UINT count, ID3D11ShaderResourceView* const* views)
{
    if (g_look && views) {
        std::lock_guard<std::mutex> hold(g_lock);
        for (UINT i = 0; i < count; ++i) if (views[i]) Consider(views[i]);
    }
    g_setViews(self, first, count, views);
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

// One picture on its way: is it the man's? Then its head is read, painted and put back.
struct Job {
    ID3D11Texture2D* picture;
    enum { kAsking, kReading, kPainting } at = kAsking;
    ID3D11Texture2D* copy[face::kSizes] = {};
    int kind = 0, first = 0, count = 0;
    std::vector<uint8_t> sizes[face::kSizes];
    std::atomic<bool> done{false};
};
std::vector<Job*> g_jobs;

// False when there is nothing more to do for it.
bool Step(ID3D11Device* device, ID3D11DeviceContext* context, Job* j)
{
    if (j->at == Job::kAsking) {
        std::vector<uint8_t> mouth;
        HRESULT hr = j->copy[0] ? Read(context, j->copy[0], mouth) : E_FAIL;
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return true;
        if (FAILED(hr)) return false;
        j->copy[0]->Release(), j->copy[0] = nullptr;
        const uint64_t n = Number(mouth.data(), mouth.size(), kStart);
        while (j->kind < face::kKinds && n != kKnown[j->kind][j->first]) ++j->kind;
        if (j->kind == face::kKinds) return false;
        D3D11_TEXTURE2D_DESC d;
        j->picture->GetDesc(&d);
        Log("face: picture %d found, %u wide, %u sizes, use %d", j->kind, d.Width, d.MipLevels, d.Usage);
        if (d.Usage == D3D11_USAGE_IMMUTABLE) return false;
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

void FriendFaceFrame(ID3D11Device* device, ID3D11DeviceContext* context)
{
    if (!device || !context) return;
    for (size_t i = 0; i < g_jobs.size(); ++i) {
        Job* j = g_jobs[i];
        if (Step(device, context, j)) continue;
        for (auto* c : j->copy) if (c) c->Release();
        j->picture->Release();
        delete j;
        g_jobs.erase(g_jobs.begin() + i--);
    }

    static uint64_t forgetAt = 0;
    float head[3];
    bool shown = GhostHead(head);
    uint64_t now = GetTickCount64();
    if (shown && !g_setViews) {
        void** table = *reinterpret_cast<void***>(context);
        constexpr int kSetViews = 8;  // ID3D11DeviceContext::PSSetShaderResources
        DWORD old = 0;
        if (!VirtualProtect(&table[kSetViews], sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) return;
        g_setViews = reinterpret_cast<SetViews>(table[kSetViews]);
        InterlockedExchangePointer(&table[kSetViews], reinterpret_cast<void*>(&Views));
        VirtualProtect(&table[kSetViews], sizeof(void*), old, &old);
    }
    g_look = shown;
    std::vector<ID3D11Texture2D*> found;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        if (now >= forgetAt) g_seen.clear(), forgetAt = now + 2000;  // pictures come and go
        for (int i = 0; i < 8 && !g_found.empty(); ++i) found.push_back(g_found.back()), g_found.pop_back();
    }
    for (ID3D11Texture2D* t : found) {
        D3D11_TEXTURE2D_DESC d;
        t->GetDesc(&d);
        auto* j = new Job;
        j->picture = t;
        while ((face::kFull >> j->first) > static_cast<int>(d.Width)) ++j->first;
        j->copy[0] = Ask(device, context, t, 0, kMouthX >> j->first, kMouthY >> j->first, kMouth, kMouth);
        g_jobs.push_back(j);
    }
}
