// The friend's face: painted on a graphics device made in software, from the
// skin in the game's own files. Nothing is written to the game.
#include "../src/dumper.h"
#include "../src/face.h"
#include "../src/friendface.h"

#include <windows.h>
#include <d3d11.h>
#include <cstdarg>
#include <cstdio>
#include <string>

static bool g_body = false;
static int g_found = 0, g_painted = 0;
bool GhostHead(float out[3]) { out[0] = out[1] = out[2] = 0; return g_body; }
void Log(const char* format, ...)
{
    char line[256];
    va_list a;
    va_start(a, format);
    vsnprintf(line, sizeof line, format, a);
    va_end(a);
    printf("      %s\n", line);
    g_found += strstr(line, "found") != nullptr, g_painted += strstr(line, "painted") != nullptr;
}

struct Picture { ID3D11Texture2D* texture = nullptr; ID3D11ShaderResourceView* view = nullptr; std::vector<uint8_t> data; int wide = 0, sizes = 0; };

static size_t Bytes(int wide) { return static_cast<size_t>(wide) * wide / 2; }
static Picture Make(ID3D11Device* device, std::vector<uint8_t> data, int wide, int sizes)
{
    Picture p;
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = d.Height = wide, d.MipLevels = sizes, d.ArraySize = 1, d.Format = DXGI_FORMAT_BC1_UNORM, d.SampleDesc.Count = 1, d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    device->CreateTexture2D(&d, nullptr, &p.texture);  // made empty and filled later, as the game does
    if (p.texture) device->CreateShaderResourceView(p.texture, nullptr, &p.view);
    p.data = data, p.wide = wide, p.sizes = sizes;
    return p;
}
static void Fill(ID3D11DeviceContext* context, const Picture& p)
{
    size_t at = 0;
    for (int i = 0; i < p.sizes; at += Bytes(p.wide >> i++)) context->UpdateSubresource(p.texture, i, nullptr, &p.data[at], static_cast<UINT>(p.wide >> i) * 2, 0);
}
// Counts the blocks that changed inside the head's part and outside it.
static void Compare(ID3D11Device* device, ID3D11DeviceContext* context, const Picture& p, int& inside, int& outside)
{
    inside = outside = 0;
    D3D11_TEXTURE2D_DESC d;
    p.texture->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* copy = nullptr;
    if (FAILED(device->CreateTexture2D(&d, nullptr, &copy))) { outside = 1; return; }
    context->CopyResource(copy, p.texture);
    size_t at = 0;
    for (int s = 0; s < p.sizes; at += Bytes(p.wide >> s++)) {
        const int wide = p.wide >> s, shrink = face::kFull / wide;
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(context->Map(copy, s, D3D11_MAP_READ, 0, &m))) { outside = 1; continue; }
        for (int y = 0; y < wide / 4; ++y)
            for (int x = 0; x < wide / 4; ++x)
                if (memcmp(static_cast<uint8_t*>(m.pData) + y * m.RowPitch + x * 8, &p.data[at + (static_cast<size_t>(y) * (wide / 4) + x) * 8], 8)) {
                    bool in = x * 4 * shrink >= face::kLeft && x * 4 * shrink < face::kLeft + face::kWide && y * 4 * shrink < face::kHigh;
                    ++(in ? inside : outside);
                }
        context->Unmap(copy, s);
    }
    copy->Release();
}

int wmain(int argc, wchar_t** argv)
{
    int failures = 0;
    auto check = [&](bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; };
    std::wstring folder = argc > 1 ? argv[1] : L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\BioShock Remastered\\ContentBaked\\pc\\BulkContent";
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context))) {
        printf("FAIL  no software graphics\n");
        return 1;
    }

    const struct { const wchar_t* file; long at; } kSkin[face::kKinds] = {{L"\\BulkChunk0_51.blk", 0x1938000}, {L"\\BulkChunk0_9.blk", 0xe18000}, {L"\\BulkChunk0_17.blk", 0xdb8000}};
    std::vector<uint8_t> skin[face::kKinds];
    for (int k = 0; k < face::kKinds; ++k) {
        FILE* f = nullptr;
        skin[k].resize(2793472);
        if (_wfopen_s(&f, (folder + kSkin[k].file).c_str(), L"rb") || fseek(f, kSkin[k].at, SEEK_SET) || fread(skin[k].data(), 1, skin[k].size(), f) != skin[k].size()) {
            printf("FAIL  cannot read the skin from the game's files\n");
            return 1;
        }
        fclose(f);
    }
    FriendFaceWatch(device);  // the mod is there before the level's pictures are
    std::vector<Picture> p;
    for (auto& s : skin) p.push_back(Make(device, s, 2048, 5));
    p.push_back(Make(device, {skin[0].begin() + Bytes(2048), skin[0].end()}, 1024, 4));  // the game was set to smaller pictures
    p.push_back(Make(device, std::vector<uint8_t>(skin[0].size(), 0x5a), 2048, 5));     // something else
    bool made = true;
    for (auto& x : p) made &= x.view != nullptr;
    check(made, "pictures made");
    auto frames = [&](int count) {
        for (int i = 0; i < count; ++i) {
            FriendFaceFrame(device, context);
            Sleep(10);
        }
    };
    int in, out;
    for (int i = 0; i < 20; ++i) FriendFaceFrame(nullptr, nullptr), Sleep(5);  // the overlay has not drawn yet
    frames(80);  // still empty at the first look
    check(!g_found, "empty pictures are not taken for the skin");
    for (auto& x : p) Fill(context, x);
    uint64_t begin = GetTickCount64();
    while (g_found < 4 && GetTickCount64() - begin < 20000) frames(5);
    frames(50);
    check(g_found == 4, "all of the skin is recognised once it is filled");
    Compare(device, context, p[0], in, out);
    check(!g_painted && !in && !out, "nothing is painted without a friend in the level");
    g_body = true;
    uint64_t start = GetTickCount64();
    while (g_painted < 4 && GetTickCount64() - start < 20000) frames(5);
    printf("      %llu ms\n", GetTickCount64() - start);
    check(g_found == 4 && g_painted == 4, "all of the skin is painted");
    const char* const kName[] = {"colours", "bumps", "shine", "smaller colours"};
    for (int i = 0; i < 4; ++i) {
        Compare(device, context, p[i], in, out);
        printf("      %s: %d blocks changed on the head, %d elsewhere\n", kName[i], in, out);
        check(in > 1000 && !out, "only the head changed");
    }
    Compare(device, context, p[4], in, out);
    check(!in && !out, "other pictures are left alone");
    frames(300);
    check(g_found == 4, "each is painted once");
    // a picture the game is done with is not kept
    Picture spare = Make(device, skin[0], 2048, 5);
    g_body = false;
    Fill(context, spare);
    while (g_found < 5 && GetTickCount64() - start < 40000) frames(5);
    spare.view->Release();
    spare.texture->AddRef();
    ULONG held = spare.texture->Release();
    spare.texture->Release();
    frames(5);
    check(g_found == 5 && held == 2, "a waiting picture is held once");
    printf("%d failures\n", failures);
    return failures != 0;
}
