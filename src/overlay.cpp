// Hooks IDXGISwapChain::Present and draws a small panel. The panel is painted
// with GDI into a bitmap, uploaded to a texture and drawn as one quad.
#include "version.h"
#include "overlay.h"
#include "friendface.h"
#include "dumper.h"
#include "gameart.h"
#include "menu.h"

#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <bcrypt.h>
#include <windowsx.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace {

// ---- state ----------------------------------------------------------------

std::atomic<bool> g_showVersion{false}, g_showButton{false}, g_open{false}, g_dirty{true}, g_openRequest{false};
std::atomic<int> g_command{0};
const char* const kCommands[] = {nullptr, "host", "join", "invite", "leave", "cancel", "dismiss"};

std::mutex g_lock;  // status text and layout are shared between threads
std::string g_status = "Not connected";

wchar_t g_ini[MAX_PATH];
std::wstring g_password;
bool g_reveal = false, g_typing = false;
std::atomic<bool> g_menuTyping{false};  // typing into the game menu's password row

HWND g_window = nullptr;
WNDPROC g_wndProc = nullptr;
bool g_unicodeWindow = true;
JoinScreen g_join;                    // under g_lock
std::string g_notice;                 // under g_lock
std::atomic<uint64_t> g_noticeUntil{0};
std::atomic<bool> g_joinShown{false}, g_joinModal{false}, g_joinError{false}, g_joinLeaves{false};
bool Rooms();
std::atomic<uint64_t> g_keysHeldAt{0};
std::atomic<bool> g_keyTried{false};
bool KeysHeld() { return g_keysHeldAt && GetTickCount64() - g_keysHeldAt < 1000; }
bool Modal() { return g_open || g_joinModal || Rooms() || KeysHeld(); }  // the mod has the mouse and keyboard
POINT g_mouse = {};                 // in back buffer pixels
UINT g_width = 1280, g_height = 720;  // back buffer
float g_scale = 1.0f;

// ---- layout (design units at 1080p) ----------------------------------------

struct Control { const char* id; const wchar_t* text; int x, y, w, h; };
const Control kOpenButton = {"open", L"CO-OP", 0, 0, 150, 46};
const Control kPanel[] = {
    {"password", L"", 24, 92, 432, 40},
    {"reveal", L"Show", 24, 142, 102, 34},
    {"paste", L"Paste", 134, 142, 102, 34},
    {"copy", L"Copy", 244, 142, 102, 34},
    {"new", L"New", 354, 142, 102, 34},
    {"host", L"Host game", 24, 196, 212, 46},
    {"join", L"Join friend", 244, 196, 212, 46},
    {"invite", L"Invite friend", 24, 252, 212, 46},
    {"leave", L"Leave", 244, 252, 212, 46},
    {"close", L"Close", 354, 16, 102, 32},
};
constexpr int kPanelW = 480, kPanelH = 370;

int S(int v) { return static_cast<int>(v * g_scale + 0.5f); }

RECT PanelRect()
{
    int w = S(kPanelW), h = S(kPanelH);
    int x = (static_cast<int>(g_width) - w) / 2, y = (static_cast<int>(g_height) - h) / 2;
    return {x, y, x + w, y + h};
}

RECT ButtonRect()
{
    int w = S(kOpenButton.w), h = S(kOpenButton.h);
    int x = static_cast<int>(g_width) - w - S(32);
    return {x, S(32), x + w, S(32) + h};
}

constexpr int kJoinW = 760, kJoinH = 270, kStripW = 760, kStripH = 64;
const Control kJoinButton = {"joinbutton", L"", (kJoinW - 200) / 2, 200, 200, 46};

RECT JoinRect()
{
    int w = S(kJoinW), h = S(kJoinH);
    int x = (static_cast<int>(g_width) - w) / 2, y = (static_cast<int>(g_height) - h) / 2;
    return {x, y, x + w, y + h};
}

// Places on the game-styled screens, in units of a 1080-line screen around its middle.
float g_unit = 1.0f;
bool g_styled = false;  // the game's own pictures are in use
constexpr float kPlateW = 340, kPlateH = 51, kJoinPlateY = 896, kErrorPlateY = 862;

RECT JoinButtonRect()
{
    if (g_styled) {
        float mid = g_width / 2.0f, top = (g_joinError ? kErrorPlateY : kJoinPlateY) * g_unit;
        return {static_cast<LONG>(mid - kPlateW / 2 * g_unit), static_cast<LONG>(top),
                static_cast<LONG>(mid + kPlateW / 2 * g_unit), static_cast<LONG>(top + kPlateH * g_unit)};
    }
    RECT p = JoinRect();
    const Control& c = kJoinButton;
    return {p.left + S(c.x), p.top + S(c.y), p.left + S(c.x + c.w), p.top + S(c.y + c.h)};
}

RECT ControlRect(const Control& c)
{
    RECT p = PanelRect();
    return {p.left + S(c.x), p.top + S(c.y), p.left + S(c.x + c.w), p.top + S(c.y + c.h)};
}

// ---- password --------------------------------------------------------------

void SavePassword() { WritePrivateProfileStringW(L"coop", L"password", g_password.c_str(), g_ini); }

void LoadPassword()
{
    wchar_t text[65] = {};
    GetPrivateProfileStringW(L"coop", L"password", L"", text, 65, g_ini);
    g_password = text;
}

void Append(wchar_t c)
{
    if (c > 0x20 && c < 0x7F && g_password.size() < 64) g_password += c;
}

void Paste()
{
    if (!OpenClipboard(g_window)) return;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (auto text = static_cast<const wchar_t*>(GlobalLock(h))) {
            g_password.clear();
            for (size_t i = 0; i < 80 && text[i]; ++i) Append(text[i]);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
}

void Copy()
{
    if (g_password.empty() || !OpenClipboard(g_window)) return;
    EmptyClipboard();
    size_t bytes = (g_password.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        memcpy(GlobalLock(h), g_password.c_str(), bytes);
        GlobalUnlock(h);
        if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h);
    }
    CloseClipboard();
}

void NewPassword()
{
    static const wchar_t letters[] = L"abcdefghjkmnpqrstuvwxyz23456789";
    unsigned char bytes[14];
    if (BCryptGenRandom(nullptr, bytes, sizeof bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return;
    g_password.clear();
    for (unsigned char b : bytes) g_password += letters[b % 31];
}

// ---- input ----------------------------------------------------------------

void SetOpen(bool open)
{
    if (g_open == open) return;
    g_open = open;
    g_typing = false;
    if (open) {
        LoadPassword();
        ClipCursor(nullptr);
    }
    g_dirty = true;
}

void Act(const std::string& id);

void Click(POINT at)
{
    for (const Control& c : kPanel) {
        RECT r = ControlRect(c);
        if (!PtInRect(&r, at)) continue;
        Act(c.id);
        break;
    }
    g_dirty = true;
}

void AskFor(const std::string& what);
void Act(const std::string& id)
{
        if (id == "saved") return AskFor(id);
        g_typing = id == "password";
        if (id == "reveal") g_reveal = !g_reveal;
        else if (id == "paste") Paste();
        else if (id == "copy") Copy();
        else if (id == "new") NewPassword();
        else if (id == "close") SetOpen(false);
        else if (id == "host" || id == "join") {
            if (g_password.empty() && id == "host") NewPassword();
            if (g_password.empty()) {
                OverlaySetStatus("Enter the host's password first");
            } else {
                SavePassword();
                if (id == "host") WritePrivateProfileStringW(L"coop", L"hostpassword", g_password.c_str(), g_ini);
                g_command = id == "host" ? 1 : 2;
                Log("co-op menu: %s pressed", id.c_str());
            }
        } else if (id == "invite") g_command = 3;
        else if (id == "leave") g_command = 4;
    g_dirty = true;
}

POINT ToBackBuffer(LPARAM l)
{
    RECT c = {};
    GetClientRect(g_window, &c);
    POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    if (c.right > 0 && c.bottom > 0) {
        p.x = MulDiv(p.x, g_width, c.right);
        p.y = MulDiv(p.y, g_height, c.bottom);
    }
    return p;
}

LRESULT Forward(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    return g_unicodeWindow ? CallWindowProcW(g_wndProc, w, m, wp, lp) : CallWindowProcA(g_wndProc, w, m, wp, lp);
}

void TypeKey(WPARAM wp, LPARAM lp)
{
    if (wp == VK_BACK) {
        if (!g_password.empty()) g_password.pop_back();
    } else if (wp == 'V' && (GetKeyState(VK_CONTROL) & 0x8000)) {
        Paste();
    } else {
        // Translated here, so it works even if the game never asks for WM_CHAR.
        BYTE keys[256] = {};
        wchar_t out[4] = {};
        GetKeyboardState(keys);
        if (ToUnicode(static_cast<UINT>(wp), (lp >> 16) & 0xFF, keys, out, 4, 0) == 1) Append(out[0]);
    }
}

void RoomInput(UINT m, WPARAM wp, LPARAM lp);
LRESULT CALLBACK WindowProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST && m != WM_MOUSEWHEEL && m != WM_MOUSEHWHEEL)
        g_mouse = ToBackBuffer(lp);

    if (KeysHeld()) {
        if ((m == WM_KEYDOWN && !(lp & (1 << 30))) || m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN) g_keyTried = true;
        if (m == WM_INPUT) return DefWindowProcW(w, m, wp, lp);
        if (m == WM_KEYDOWN || m == WM_CHAR || (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST)) return 0;
    }

    if (g_menuTyping) {
        // Typing ends on Enter, Escape, a click, or when the page is gone.
        bool fresh = m == WM_KEYDOWN && !(lp & (1 << 30));
        if (!MenuPageShowing() || (fresh && (wp == VK_RETURN || wp == VK_ESCAPE)) || m == WM_LBUTTONDOWN) {
            g_menuTyping = false;
            SavePassword();
            if (m == WM_KEYDOWN) return 0;
        } else {
            if (m == WM_KEYDOWN) TypeKey(wp, lp);
            if ((m >= WM_KEYFIRST && m <= WM_KEYLAST) || m == WM_INPUT)
                return m == WM_INPUT ? DefWindowProcW(w, m, wp, lp) : 0;
        }
    }

    if (Rooms()) {
        if ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || (m >= WM_KEYFIRST && m <= WM_KEYLAST)) return RoomInput(m, wp, lp), 0;
        return m == WM_INPUT ? DefWindowProcW(w, m, wp, lp) : Forward(w, m, wp, lp);
    }
    if (g_joinModal) {
        RECT b = JoinButtonRect();
        bool press = (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) && PtInRect(&b, g_mouse);
        bool fresh = m == WM_KEYDOWN && !(lp & (1 << 30));
        if (fresh && (wp == VK_ESCAPE || (wp == VK_RETURN && g_joinError))) press = true;
        // On the way to another level Esc is mostly meant for the pause menu.
        static ULONGLONG escAt = 0;
        if (press && m == WM_KEYDOWN && g_joinLeaves && GetTickCount64() - escAt > 4000) escAt = GetTickCount64(), press = false;
        if (press) g_command = g_joinError ? 6 : 5;
        if ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || (m >= WM_KEYFIRST && m <= WM_KEYLAST) || m == WM_INPUT)
            return m == WM_INPUT ? DefWindowProcW(w, m, wp, lp) : 0;
        return Forward(w, m, wp, lp);
    }

    if (!g_open) {
        RECT b = ButtonRect();
        if (g_showButton && (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) && PtInRect(&b, g_mouse)) {
            SetOpen(true);
            return 0;
        }
        return Forward(w, m, wp, lp);
    }

    if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) Click(g_mouse);
    else if (m == WM_KEYDOWN) {
        if (wp == VK_ESCAPE) SetOpen(false);
        else if (g_typing) TypeKey(wp, lp);
        g_dirty = true;
    }
    // Nothing typed or clicked while the panel is open reaches the game.
    if ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || (m >= WM_KEYFIRST && m <= WM_KEYLAST) || m == WM_INPUT)
        return m == WM_INPUT ? DefWindowProcW(w, m, wp, lp) : 0;
    return Forward(w, m, wp, lp);
}

// ---- drawing ----------------------------------------------------------------

struct Image {
    ID3D11ShaderResourceView* view = nullptr;
    int w = 0, h = 0;
    void Release() { if (view) view->Release(); view = nullptr; }
};

ID3D11Device1* g_device = nullptr;
ID3D11DeviceContext1* g_context = nullptr;
ID3DDeviceContextState* g_state = nullptr;
ID3D11VertexShader* g_vs = nullptr;
ID3D11PixelShader* g_ps = nullptr;
ID3D11BlendState* g_blend = nullptr;
ID3D11SamplerState* g_sampler = nullptr;
Image g_panelImage, g_buttonImage, g_cursorImage;
bool g_broken = false;

const char kShader[] =
    "Texture2D t : register(t0); SamplerState s : register(s0);"
    "struct V { float4 p : SV_Position; float2 u : TEXCOORD0; };"
    "V vs(uint id : SV_VertexID) { V v; v.u = float2(id & 1, id >> 1);"
    "  v.p = float4(v.u.x * 2 - 1, 1 - v.u.y * 2, 0, 1); return v; }"
    "cbuffer c : register(b0) { float4 fade; };"
    "float4 ps(V v) : SV_Target { return t.Sample(s, v.u); }"
    "float4 faded(V v) : SV_Target { return t.Sample(s, v.u) * float4(1, 1, 1, fade.x); }";
ID3D11PixelShader* g_fadedPs = nullptr;

// A thin glowing line between two points of the screen (-1..1), brightest at the head.
const char kStreakShader[] =
    "cbuffer c : register(b0) { float4 ends; float4 side; float4 kind; };"
    "struct V { float4 p : SV_Position; float2 u : TEXCOORD0; };"
    "V vs(uint id : SV_VertexID) { V v; v.u = float2(id >> 1, (id & 1) * 2.0 - 1);"
    "  float2 at = lerp(ends.xy, ends.zw, v.u.x) + lerp(side.xy, side.zw, v.u.x) * v.u.y; v.p = float4(at, 0, 1); return v; }"
    "float4 ps(V v) : SV_Target { float a = saturate(1 - abs(v.u.y)); if (kind.x > 1) return float4(0.3, 0.55, 1, a * a * 0.4); return kind.x > 0 ? float4(0.25 + a * a * 0.6, 0.45 + a * 0.5, 1, a) : float4(1, 0.82, 0.45, a * v.u.x * 0.9); }";
ID3D11VertexShader* g_streakVs = nullptr;
ID3D11PixelShader* g_streakPs = nullptr;
ID3D11Buffer* g_streakEnds = nullptr;

bool Upload(Image& img, int w, int h, const uint32_t* rgba)
{
    img.Release();
    D3D11_TEXTURE2D_DESC d = {static_cast<UINT>(w), static_cast<UINT>(h), 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
                              {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    D3D11_SUBRESOURCE_DATA data = {rgba, static_cast<UINT>(w) * 4, 0};
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(g_device->CreateTexture2D(&d, &data, &tex))) return false;
    HRESULT hr = g_device->CreateShaderResourceView(tex, nullptr, &img.view);
    tex->Release();
    img.w = w;
    img.h = h;
    return SUCCEEDED(hr);
}

// Runs `paint` on a GDI canvas of the given size and uploads the result.
template <class F>
bool Paint(Image& img, int w, int h, F paint)
{
    BITMAPINFO bi = {};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dc || !bmp) {
        if (dc) DeleteDC(dc);
        return false;
    }
    HGDIOBJ old = SelectObject(dc, bmp);
    SetBkMode(dc, TRANSPARENT);
    paint(dc);
    GdiFlush();
    std::vector<uint32_t> out(static_cast<size_t>(w) * h);
    auto in = static_cast<const uint32_t*>(bits);
    for (size_t i = 0; i < out.size(); ++i) {
        uint32_t c = in[i];  // GDI is BGRX
        out[i] = 0xF2000000u | ((c & 0xFF) << 16) | (c & 0xFF00) | ((c >> 16) & 0xFF);
    }
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
    return Upload(img, w, h, out.data());
}

void Box(HDC dc, RECT r, COLORREF fill, COLORREF edge)
{
    HBRUSH b = CreateSolidBrush(fill), e = CreateSolidBrush(edge);
    FillRect(dc, &r, b);
    FrameRect(dc, &r, e);
    DeleteObject(b);
    DeleteObject(e);
}

void Text(HDC dc, RECT r, const wchar_t* text, int size, COLORREF colour, UINT align)
{
    HFONT f = CreateFontW(-S(size), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                          ANTIALIASED_QUALITY, 0, L"Segoe UI");
    HGDIOBJ old = SelectObject(dc, f);
    SetTextColor(dc, colour);
    DrawTextW(dc, text, -1, &r, align | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc, old);
    DeleteObject(f);
}

constexpr COLORREF kBack = RGB(16, 26, 32), kFace = RGB(32, 52, 62), kEdge = RGB(110, 170, 180),
                   kInk = RGB(232, 240, 240), kDim = RGB(150, 172, 176);

bool Repaint()
{
    bool ok = Paint(g_buttonImage, S(kOpenButton.w), S(kOpenButton.h), [](HDC dc) {
        RECT r = {0, 0, S(kOpenButton.w), S(kOpenButton.h)};
        Box(dc, r, kFace, kEdge);
        Text(dc, r, kOpenButton.text, 22, kInk, DT_CENTER);
    });
    return ok && Paint(g_panelImage, S(kPanelW), S(kPanelH), [](HDC dc) {
        Box(dc, {0, 0, S(kPanelW), S(kPanelH)}, kBack, kEdge);
        Text(dc, {S(24), S(16), S(340), S(48)}, L"BioShock Co-op", 26, kInk, DT_LEFT);
        Text(dc, {S(24), S(62), S(456), S(88)}, L"Password", 17, kDim, DT_LEFT);
        for (const Control& c : kPanel) {
            RECT r = {S(c.x), S(c.y), S(c.x + c.w), S(c.y + c.h)};
            if (strcmp(c.id, "password") == 0) {
                Box(dc, r, RGB(8, 14, 18), g_typing ? kInk : kEdge);
                std::wstring shown = g_reveal ? g_password : std::wstring(g_password.size(), L'\x2022');
                if (g_typing) shown += L'|';
                RECT inner = {r.left + S(10), r.top, r.right - S(10), r.bottom};
                if (shown.empty()) Text(dc, inner, L"Click to type, or press Paste", 17, kDim, DT_LEFT);
                else Text(dc, inner, shown.c_str(), 19, kInk, DT_LEFT);
            } else {
                Box(dc, r, kFace, kEdge);
                const wchar_t* label = strcmp(c.id, "reveal") == 0 && g_reveal ? L"Hide" : c.text;
                Text(dc, r, label, 18, kInk, DT_CENTER);
            }
        }
        wchar_t status[200] = {};
        {
            std::lock_guard<std::mutex> hold(g_lock);
            MultiByteToWideChar(CP_UTF8, 0, g_status.c_str(), -1, status, 199);
        }
        Text(dc, {S(24), S(318), S(456), S(350)}, status, 18, kDim, DT_LEFT);
    });
}

std::wstring Wide(const std::string& s)
{
    wchar_t out[400] = {};
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out, 399);
    return out;
}

Image g_joinImage, g_noticeImage;

// ---- the game's own look ----------------------------------------------------

const char kArtShader[] =
    "Texture2D t : register(t0); SamplerState s : register(s0);"
    "cbuffer c : register(b0) { float4 part; float4 tint; float4 turn; };"
    "struct V { float4 p : SV_Position; float2 u : TEXCOORD0; };"
    "V vs(uint id : SV_VertexID) { V v; float2 q = float2(id & 1, id >> 1); v.u = lerp(part.xy, part.zw, turn.x > 0 ? q.yx : q);"
    "  v.p = float4(q.x * 2 - 1, 1 - q.y * 2, 0, 1); return v; }"
    "float4 ps(V v) : SV_Target { return t.Sample(s, v.u) * tint; }";
ID3D11VertexShader* g_artVs = nullptr;
ID3D11PixelShader* g_artPs = nullptr;
ID3D11Buffer* g_artPart = nullptr;
Image g_art[kArtCount], g_white;

struct Colour { float r, g, b, a = 1; };
constexpr Colour kGold = {0.93f, 0.72f, 0.36f}, kPaper = {0.97f, 0.92f, 0.76f}, kPale = {0.75f, 0.70f, 0.58f}, kBlack = {0, 0, 0};
float g_fade = 1;

// Part of a picture (all of it: 0,0,1,1) in a rectangle of the screen.
void Put(const Image& img, float x, float y, float w, float h, Colour tint = {1, 1, 1}, float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1,
         bool turned = false)  // turned: the picture lies on its side in the sheet
{
    if (!img.view || w <= 0 || h <= 0) return;
    float c[12] = {u0, v0, u1, v1, tint.r, tint.g, tint.b, tint.a * g_fade, turned ? 1.0f : 0.0f};
    g_context->UpdateSubresource(g_artPart, 0, nullptr, c, 0, 0);
    D3D11_VIEWPORT vp = {x, y, w, h, 0, 1};
    g_context->RSSetViewports(1, &vp);
    g_context->PSSetShaderResources(0, 1, &img.view);
    g_context->Draw(4, 0);
}

void Fill(float x, float y, float w, float h, Colour c) { Put(g_white, x, y, w, h, c); }

struct Line {  // one text on screen, made again only when it changes
    Image image;
    std::wstring text;
    float size = 0;
    int most = 0;
};

// Text around x, from y down, with a soft shadow. Returns its height.
float Say(Line& l, ArtFont font, const std::wstring& text, float x, float y, float size, Colour colour, int most = 0)
{
    if (l.text != text || l.size != size || l.most != most || !l.image.view) {
        l.text = text, l.size = size, l.most = most;
        Letters t = ArtText(font, text, size, most);
        std::vector<uint32_t> px(t.cover.size());
        for (size_t i = 0; i < px.size(); ++i) px[i] = 0xFFFFFF | static_cast<uint32_t>(t.cover[i]) << 24;
        if (px.empty() || !Upload(l.image, t.w, t.h, px.data())) return 0;
    }
    float w = static_cast<float>(l.image.w), h = static_cast<float>(l.image.h);
    x = std::floor(x - w / 2), y = std::floor(y);
    float drop = (std::max)(1.0f, std::floor(2 * g_unit));
    Put(l.image, x + drop, y + drop, w, h, {0, 0, 0, 0.75f * colour.a});
    Put(l.image, x, y, w, h, colour);
    return h;
}

// The game's button plate, its ends kept in shape however wide it is.
void Plate(const Image& img, float x, float y, float w, float h)
{
    constexpr float kL = 76 / 1024.0f, kR = 689 / 1024.0f, kT = 2 / 128.0f, kB = 93 / 128.0f, kEnd = 60 / 1024.0f;
    x = std::floor(x), y = std::floor(y), w = std::floor(w), h = std::floor(h);  // whole pixels: no seams
    float end = std::floor(h * 60 / 91);
    Put(img, x, y, end, h, {1, 1, 1}, kL, kT, kL + kEnd, kB);
    Put(img, x + end, y, w - 2 * end, h, {1, 1, 1}, kL + kEnd, kT, kR - kEnd, kB);
    Put(img, x + w - end, y, end, h, {1, 1, 1}, kR - kEnd, kT, kR, kB);
}

bool MakeArt()
{
    static bool tried = false;
    if (g_styled || tried || !ArtReady()) return g_styled;
    tried = true;
    ID3DBlob* vs = nullptr;
    ID3DBlob* ps = nullptr;
    if (FAILED(D3DCompile(kArtShader, sizeof kArtShader - 1, nullptr, nullptr, nullptr, "vs", "vs_4_0", 0, 0, &vs, nullptr))) return false;
    g_device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_artVs);
    vs->Release();
    if (FAILED(D3DCompile(kArtShader, sizeof kArtShader - 1, nullptr, nullptr, nullptr, "ps", "ps_4_0", 0, 0, &ps, nullptr))) return false;
    g_device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &g_artPs);
    ps->Release();
    D3D11_BUFFER_DESC b = {48, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    g_device->CreateBuffer(&b, nullptr, &g_artPart);
    const uint32_t white = 0xFFFFFFFF;
    bool ok = g_artVs && g_artPs && g_artPart && Upload(g_white, 1, 1, &white);
    for (int i = 0; ok && i < kArtCount; ++i) {
        const ArtPicture& p = ArtGet(static_cast<ArtId>(i));
        D3D11_TEXTURE2D_DESC d = {static_cast<UINT>(p.w), static_cast<UINT>(p.h), 1, 1, p.alpha ? DXGI_FORMAT_BC3_UNORM : DXGI_FORMAT_BC1_UNORM,
                                  {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
        D3D11_SUBRESOURCE_DATA data = {p.blocks.data(), static_cast<UINT>(p.w) / 4 * (p.alpha ? 16 : 8), 0};
        ID3D11Texture2D* tex = nullptr;
        ok = SUCCEEDED(g_device->CreateTexture2D(&d, &data, &tex)) && SUCCEEDED(g_device->CreateShaderResourceView(tex, nullptr, &g_art[i].view));
        if (tex) tex->Release();
        g_art[i].w = p.w, g_art[i].h = p.h;
    }
    g_styled = ok;
    Log(ok ? "overlay: using the game's own menu look" : "overlay: the game's menu look could not be set up; plain screens instead");
    return ok;
}

void DrawJoinButton(const std::wstring& label)
{
    static Line text;
    RECT r = JoinButtonRect();
    float x = static_cast<float>(r.left), y = static_cast<float>(r.top), w = static_cast<float>(r.right - r.left), h = static_cast<float>(r.bottom - r.top);
    Plate(g_art[PtInRect(&r, g_mouse) ? kArtButtonLit : kArtButton], x, y, w, h);
    Say(text, kButtonFont, label, x + w / 2, y + h / 2 - 17 * g_unit, 27 * g_unit, {0.98f, 0.87f, 0.62f});
}

// Like the game's own loading screen, which follows it.
#include "rooms.h"

void DrawJoining(const JoinScreen& j)
{
    static Line top_, title, line;
    const float u = g_unit, mid = g_width / 2.0f, sx = g_width / 2048.0f, sy = g_height / 1024.0f;
    Put(g_art[kArtLoading], 0, 0, static_cast<float>(g_width), static_cast<float>(g_height));
    Put(g_art[kArtPhoto], 589 * sx, 290 * sy, (1461 - 589) * sx, (723 - 290) * sy);
    Say(top_, kTitleFont, L"CO-OP", mid, 118 * u, 36 * u, kGold);
    Fill(mid - 200 * u, 163 * u, 400 * u, 3 * u, kGold);
    std::wstring big = Wide(j.title);
    CharUpperW(&big[0]);
    Say(title, kTitleFont, big, mid, 176 * u, 76 * u, kGold);

    // The brackets the game puts its tips in.
    float l = 555 * u + mid - 960 * u, r = 2 * mid - l, top = 792 * u, low = 880 * u, t = 3 * u, arm = 22 * u;
    for (float x : {l, r - t}) Fill(x, top, t, low - top, kGold);
    for (float y : {top, low - t}) Fill(l, y, arm, t, kGold), Fill(r - arm, y, arm, t, kGold);
    Say(line, kTextFont, Wide(j.line), mid, 800 * u, 28 * u, kPaper, static_cast<int>(r - l - 60 * u));

    float bx = l + 60 * u, bw = r - l - 120 * u, by = 846 * u, bh = 18 * u;
    Fill(bx, by, bw, bh, kGold);
    Fill(bx + t, by + t, bw - 2 * t, bh - 2 * t, {0.13f, 0.03f, 0.02f});
    float in = bw - 4 * t, from = 0, to = (std::min)(j.percent, 100) / 100.0f;
    if (j.percent < 0) {  // no telling how long: a light running along the bar
        float run = static_cast<float>(GetTickCount64() % 2200) / 2200 * 1.25f;
        from = (std::max)(0.0f, run - 0.25f), to = (std::min)(1.0f, run);
    }
    Fill(bx + 2 * t + in * from, by + 2 * t, in * (to - from), bh - 4 * t, {1, 0.80f, 0.40f});
    DrawJoinButton(Wide(j.button));
}

void DrawFailed(const JoinScreen& j)
{
    static Line title, line, note;
    const float u = g_unit, mid = g_width / 2.0f;
    Fill(0, 0, static_cast<float>(g_width), static_cast<float>(g_height), {0, 0, 0, 0.72f});
    const float w = 1130 * u, k = w / 1024, x = mid - w / 2, y = 205 * u;  // the frame is 1024 x 580 of its picture
    Put(g_art[kArtGlow], x + 128 * k, y + 88 * k, 768 * k, 430 * k, {0.8f, 0.8f, 0.8f}, 0, 0, 910 / 1024.0f, 1);
    Put(g_art[kArtFrame], x, y, w, 582 * k, {1, 1, 1}, 0, 144 / 2048.0f, 1, 726 / 2048.0f);
    std::wstring big = Wide(j.title);
    CharUpperW(&big[0]);
    float at = y + 165 * k;
    at += Say(title, kTitleFont, big, mid, at, 66 * u, kGold, static_cast<int>(700 * k)) + 14 * u;
    at += Say(line, kTextFont, Wide(j.line), mid, at, 32 * u, kPaper, static_cast<int>(620 * k)) + 18 * u;
    if (!j.note.empty()) Say(note, kTextFont, Wide(j.note), mid, y + 455 * k, 21 * u, kPale);
    DrawJoinButton(Wide(j.button));
}

void DrawStrip(Line& l, const std::string& text, float y)
{
    const float u = g_unit, mid = g_width / 2.0f, h = 66 * u;
    std::wstring wide = Wide(text);
    if (l.text != wide || !l.image.view) g_fade = 0, Say(l, kTextFont, wide, mid, y, 27 * u, kPaper), g_fade = 1;  // measured first
    float w = (std::max)(420 * u, l.image.w + 110 * u);
    Plate(g_art[kArtButton], mid - w / 2, y, w, h);
    Say(l, kTextFont, wide, mid, y + (h - l.image.h) / 2, 27 * u, kPaper);
}

HelpSign g_help;  // under g_lock
std::atomic<int> g_helpKind{0};

// Under the crosshair's line like the game's own "E SEARCH"; what the player on
// the floor sees is lower and has no key.
void DrawHelp()
{
    static Line name, key, word;
    static float shown = 0;
    static int kind = 0;
    static ULONGLONG last = 0;
    HelpSign h;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        h = g_help;
    }
    ULONGLONG now = GetTickCount64();
    float want = h.percent / 100.0f, part = 1 - std::exp(-static_cast<float>(now - last) / 70);
    shown = kind != h.kind || now - last > 500 ? want : shown + (want - shown) * part;  // glides between what is told
    kind = h.kind;
    last = now;
    const float u = g_unit, mid = std::floor(g_width / 2.0f);
    const Colour red = {0.90f, 0.27f, 0.20f};
    std::wstring who = Wide(h.name);
    CharUpperW(&who[0]);
    auto bar = [&](float y, float wide, float tall, Colour c) {
        float t = (std::max)(1.0f, std::floor(2 * u)), x = std::floor(mid - wide * u / 2), w = std::floor(wide * u), th = std::floor(tall * u);
        y = std::floor(y);
        Fill(x, y, w, th, {0.62f, 0.50f, 0.31f});
        Fill(x + t, y + t, w - 2 * t, th - 2 * t, {0.07f, 0.06f, 0.05f});
        Fill(x + t, y + t, (w - 2 * t) * (std::min)(1.0f, (std::max)(0.0f, shown)), th - 2 * t, c);
    };
    if (h.kind == HelpSign::Revive) {
        float y = g_height * 0.537f;  // clear of the crosshair, and done before the game's own hints begin at 0.65
        y += Say(name, kButtonFont, who, mid, y, 34 * u, {0.86f, 0.70f, 0.40f}) + 8 * u;
        // The words are measured before the key is put beside them.
        g_fade = 0;
        const wchar_t* const what = h.chamber ? L"HOLD TO BRING BACK" : L"HOLD TO REVIVE";
        Say(word, kTextFont, what, mid, y, 27 * u, kPaper);
        Say(key, kTextFont, Wide(h.key), mid, y, 22 * u, kPaper);
        g_fade = 1;
        float plate = std::floor((std::max)(32 * u, key.image.w + 14 * u)), gap = 12 * u, all = plate + gap + word.image.w, x = std::floor(mid - all / 2);
        float tall = std::floor(32 * u), rim = (std::max)(1.0f, std::floor(2 * u));
        y = std::floor(y);
        Fill(x, y, plate, tall, {0.42f, 0.31f, 0.15f});
        Fill(x + rim, y + rim, plate - 2 * rim, tall - 2 * rim, {0.87f, 0.72f, 0.44f});
        Put(key.image, std::floor(x + (plate - key.image.w) / 2), std::floor(y + (tall - key.image.h) / 2), static_cast<float>(key.image.w),
            static_cast<float>(key.image.h), {0.12f, 0.08f, 0.04f});
        Say(word, kTextFont, what, x + plate + gap + word.image.w / 2.0f, y + (tall - word.image.h) / 2, 27 * u, kPaper);
        if (h.percent > 0) bar(y + tall + 14 * u, 260, 14, {1, 0.80f, 0.40f});
        return;
    }
    float y = g_height * 0.692f;  // between the game's own hints and its subtitles
    bool down = h.kind == HelpSign::Down;
    y += Say(name, kTitleFont, down ? L"YOU ARE DOWN" : h.kind == HelpSign::Helped ? who + L" IS REVIVING YOU" : h.chamber ? who + L" IS BRINGING YOU BACK" : L"WATCHING " + who, mid, y,
             44 * u, down ? red : kGold) + 10 * u;
    if (h.kind != HelpSign::Watching) bar(y, 340, 14, down ? red : Colour{1, 0.80f, 0.40f});
    else {
        static Line how;
        if (!h.held.empty()) y += Say(word, kButtonFont, Wide(h.held), mid, y, 26 * u, kPaper) + 6 * u;
        if (!h.chamber) Say(how, kTextFont, L"They can bring you back at a Vita-Chamber", mid, y, 22 * u, kPaper);
    }
}

// The joining screen, an error, or a message, in the game's own look.
// At the bottom right of the main menu.
void DrawVersion()
{
    static Line version, by;
    const float u = g_unit, right = g_width - 40 * u;
    g_context->VSSetShader(g_artVs, nullptr, 0);
    g_context->PSSetShader(g_artPs, nullptr, 0);
    // Written around its middle; the width is known once it has been drawn.
    auto say = [&](Line& l, const wchar_t* text, float y, float size, Colour c) {
        if (!l.image.view) g_fade = 0, Say(l, kTextFont, text, 0, y, size, c), g_fade = 1;
        Say(l, kTextFont, text, right - l.image.w / 2.0f, y, size, c);
    };
    say(version, L"CO-OP version " BSCOOP_VERSION, g_height - 92 * u, 24 * u, kGold);
    say(by, L"Made Possible By Jyle and Sah", g_height - 60 * u, 20 * u, kPaper);
    g_context->VSSetShader(g_vs, nullptr, 0);
    g_context->PSSetShader(g_ps, nullptr, 0);
}

void DrawStyled(bool notice)
{
    static ULONGLONG since = 0;
    static bool was = false;
    static Line noticeText, stripText;
    JoinScreen j;
    std::string said;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        j = g_join;
        said = g_notice;
    }
    ULONGLONG now = GetTickCount64();
    if (g_joinModal != was) was = g_joinModal, since = now;
    g_context->VSSetShader(g_artVs, nullptr, 0);
    g_context->PSSetShader(g_artPs, nullptr, 0);
    g_context->VSSetConstantBuffers(0, 1, &g_artPart);
    g_context->PSSetConstantBuffers(0, 1, &g_artPart);
    g_fade = 1;
    if (g_helpKind && !g_joinModal && !Rooms()) DrawHelp();
    if (Rooms()) {
        DrawRooms();
        if (notice) DrawStrip(noticeText, said, 20 * g_unit);
    } else if (j.show && j.blocking) {
        g_fade = (std::min)(1.0f, (now - since) / 250.0f);
        if (j.error) DrawFailed(j);
        else DrawJoining(j);
        g_fade = 1;
    } else {
        if (notice) DrawStrip(noticeText, said, 56 * g_unit);
        if (j.show) DrawStrip(stripText, j.line, g_height - 130 * g_unit);
    }
    g_context->VSSetShader(g_vs, nullptr, 0);
    g_context->PSSetShader(g_ps, nullptr, 0);
}
std::atomic<bool> g_joinDirty{true};

// In the look of the game's own menus: dark, with amber titles and cream text.
constexpr COLORREF kNight = RGB(14, 12, 10), kBrass = RGB(158, 128, 78), kAmber = RGB(240, 178, 70),
                   kCream = RGB(250, 240, 205), kFaint = RGB(170, 158, 130), kRust = RGB(228, 96, 72);

void GameText(HDC dc, RECT r, const std::wstring& text, int size, COLORREF colour, UINT how = DT_SINGLELINE | DT_VCENTER)
{
    HFONT f = CreateFontW(-S(size), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Century Gothic");
    HGDIOBJ old = SelectObject(dc, f);
    SetTextColor(dc, colour);
    DrawTextW(dc, text.c_str(), -1, &r, DT_CENTER | DT_END_ELLIPSIS | DT_NOPREFIX | how);
    SelectObject(dc, old);
    DeleteObject(f);
}

bool PaintJoin()
{
    JoinScreen j;
    std::string notice;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        j = g_join;
        notice = g_notice;
    }
    bool ok = Paint(g_noticeImage, S(kStripW), S(kStripH), [&](HDC dc) {
        Box(dc, {0, 0, S(kStripW), S(kStripH)}, kNight, kBrass);
        GameText(dc, {S(16), 0, S(kStripW - 16), S(kStripH)}, Wide(notice), 21, kCream);
    });
    if (!j.show) return ok;
    if (!j.blocking)
        return ok && Paint(g_joinImage, S(kStripW), S(kStripH), [&](HDC dc) {
            Box(dc, {0, 0, S(kStripW), S(kStripH)}, kNight, kBrass);
            GameText(dc, {S(16), 0, S(kStripW - 16), S(kStripH)}, Wide(j.line), 21, kCream);
        });
    return ok && Paint(g_joinImage, S(kJoinW), S(kJoinH), [&](HDC dc) {
        Box(dc, {0, 0, S(kJoinW), S(kJoinH)}, kNight, kBrass);
        Box(dc, {S(5), S(5), S(kJoinW - 5), S(kJoinH - 5)}, kNight, RGB(84, 68, 42));
        std::wstring title = Wide(j.title);
        CharUpperW(&title[0]);
        GameText(dc, {S(24), S(24), S(kJoinW - 24), S(66)}, title, 30, j.error ? kRust : kAmber);
        GameText(dc, {S(40), S(78), S(kJoinW - 40), S(136)}, Wide(j.line), 21, kCream, DT_WORDBREAK);
        if (!j.note.empty()) GameText(dc, {S(24), S(144), S(kJoinW - 24), S(176)}, Wide(j.note), 16, kFaint);
        if (j.percent >= 0) {
            RECT bar = {S(120), S(148), S(kJoinW - 120), S(168)};
            Box(dc, bar, RGB(30, 26, 20), kBrass);
            RECT full = {bar.left + 2, bar.top + 2, bar.left + 2 + (bar.right - bar.left - 4) * (std::min)(j.percent, 100) / 100, bar.bottom - 2};
            HBRUSH b = CreateSolidBrush(kAmber);
            FillRect(dc, &full, b);
            DeleteObject(b);
        }
        const Control& c = kJoinButton;
        RECT r = {S(c.x), S(c.y), S(c.x + c.w), S(c.y + c.h)};
        Box(dc, r, RGB(44, 36, 24), kBrass);
        GameText(dc, r, Wide(j.button), 20, kCream);
    });
}

bool PaintCursor()
{
    int n = S(30);
    float k = S(30) / 30.0f;
    auto shape = [&](float grow) {  // an arrow, its rim cream and its face dark bronze
        static const float p[][2] = {{1, 1}, {1, 21}, {6, 16.5f}, {10, 25}, {13.5f, 23.4f}, {9.6f, 15.2f}, {16, 14.6f}};
        std::vector<Edge> e;
        float cx = 6.2f, cy = 13;
        for (int i = 0; i < 7; ++i) {
            const float *a = p[i], *b = p[(i + 1) % 7];
            e.push_back({(cx + (a[0] - cx) * grow) * k, (cy + (a[1] - cy) * grow) * k, (cx + (b[0] - cx) * grow) * k, (cy + (b[1] - cy) * grow) * k});
        }
        return e;
    };
    std::vector<uint8_t> rim, face;
    FillEdges(shape(1), n, n, rim);
    FillEdges(shape(0.72f), n, n, face);
    std::vector<uint32_t> px(static_cast<size_t>(n) * n);
    for (int i = 0; i < n * n; ++i) {
        float f = face[i] / 255.0f, y = static_cast<float>(i / n) / n;
        auto mix = [&](float light, float dark) { return static_cast<uint32_t>(light * (1 - f) + dark * f); };
        px[i] = static_cast<uint32_t>(rim[i]) << 24 | mix(200, 30) << 16 | mix(232, 44 + 20 * y) << 8 | mix(245, 60 + 70 * y);
    }
    return Upload(g_cursorImage, n, n, px.data());
}

bool CreateResources(IDXGISwapChain* chain)
{
    ID3D11Device* base = nullptr;
    if (FAILED(chain->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&base)))) return false;
    HRESULT hr = base->QueryInterface(__uuidof(ID3D11Device1), reinterpret_cast<void**>(&g_device));
    base->Release();
    if (FAILED(hr)) return false;
    g_device->GetImmediateContext1(&g_context);

    D3D_FEATURE_LEVEL level = g_device->GetFeatureLevel();
    UINT flags = (g_device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED)
                     ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED : 0;
    if (FAILED(g_device->CreateDeviceContextState(flags, &level, 1, D3D11_SDK_VERSION,
                                                  __uuidof(ID3D11Device1), nullptr, &g_state)))
        return false;

    ID3DBlob* vs = nullptr;
    ID3DBlob* ps = nullptr;
    if (FAILED(D3DCompile(kShader, sizeof kShader - 1, nullptr, nullptr, nullptr, "vs", "vs_4_0", 0, 0, &vs, nullptr)) ||
        FAILED(D3DCompile(kShader, sizeof kShader - 1, nullptr, nullptr, nullptr, "ps", "ps_4_0", 0, 0, &ps, nullptr)))
        return false;
    g_device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_vs);
    g_device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &g_ps);
    vs->Release();
    ps->Release();

    if (SUCCEEDED(D3DCompile(kShader, sizeof kShader - 1, nullptr, nullptr, nullptr, "faded", "ps_4_0", 0, 0, &ps, nullptr))) {
        g_device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &g_fadedPs);
        ps->Release();
    }
    if (SUCCEEDED(D3DCompile(kStreakShader, sizeof kStreakShader - 1, nullptr, nullptr, nullptr, "vs", "vs_4_0", 0, 0, &vs, nullptr))) {
        g_device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g_streakVs);
        vs->Release();
    }
    if (SUCCEEDED(D3DCompile(kStreakShader, sizeof kStreakShader - 1, nullptr, nullptr, nullptr, "ps", "ps_4_0", 0, 0, &ps, nullptr))) {
        g_device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &g_streakPs);
        ps->Release();
    }
    D3D11_BUFFER_DESC ends = {48, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    g_device->CreateBuffer(&ends, nullptr, &g_streakEnds);
    if (!g_streakVs || !g_streakPs || !g_streakEnds) Log("overlay: no bullet streaks on this graphics card");

    D3D11_BLEND_DESC b = {};
    b.RenderTarget[0] = {TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD,
                         D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD,
                         D3D11_COLOR_WRITE_ENABLE_ALL};
    g_device->CreateBlendState(&b, &g_blend);
    D3D11_SAMPLER_DESC s = {};
    s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    s.MaxLOD = D3D11_FLOAT32_MAX;
    g_device->CreateSamplerState(&s, &g_sampler);
    return g_vs && g_ps && g_blend && g_sampler;
}

void Quad(const Image& img, int x, int y)
{
    D3D11_VIEWPORT vp = {static_cast<float>(x), static_cast<float>(y), static_cast<float>(img.w),
                         static_cast<float>(img.h), 0, 1};
    g_context->RSSetViewports(1, &vp);
    g_context->PSSetShaderResources(0, 1, &img.view);
    g_context->Draw(4, 0);
}

// ---- the sign above the friend ----------------------------------------------

std::atomic<bool (*)(FriendTag&)> g_tagSource{nullptr};
Image g_tagImage;
constexpr int kTagW = 220, kTagH = 66, kBarW = 120, kBarH = 7;

// Draws the words into a mask, then builds the picture with a dark outline so it
// reads against anything behind it.
bool PaintTag(const FriendTag& t)
{
    int w = S(kTagW), h = S(kTagH);
    BITMAPINFO bi = {};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dc || !bmp) {
        if (dc) DeleteDC(dc);
        return false;
    }
    HGDIOBJ old = SelectObject(dc, bmp);
    SetBkMode(dc, TRANSPARENT);
    auto words = [&](const wchar_t* text, int top, int size) {
        HFONT f = CreateFontW(-S(size), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0,
                              L"Century Gothic");
        HGDIOBJ was = SelectObject(dc, f);
        SetTextColor(dc, RGB(255, 255, 255));
        RECT r = {S(6), S(top), w - S(6), S(top + size + 8)};
        DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(dc, was);
        DeleteObject(f);
    };
    wchar_t name[128] = {};
    MultiByteToWideChar(CP_UTF8, 0, t.name.c_str(), -1, name, 127);
    wchar_t down[32];
    if (t.life > 100) swprintf_s(down, L"HELPING  %d%%", t.life - 100);
    else swprintf_s(down, L"DOWN  %d", t.life);
    if (t.life) words(down, 0, 13);
    else if (t.paused) words(L"PAUSED", 0, 13);
    words(name, 18, 14);
    GdiFlush();

    auto mask = static_cast<const uint32_t*>(bits);
    auto lit = [&](int x, int y) { return x < 0 || y < 0 || x >= w || y >= h ? 0 : static_cast<int>(mask[y * w + x] & 0xFF); };
    std::vector<uint32_t> out(static_cast<size_t>(w) * h, 0);
    int reach = S(1) < 1 ? 1 : S(1);
    for (int y = 0; y < h; ++y) {
        bool sign = y < S(19);  // PAUSED is in the game's amber, the name in its cream
        for (int x = 0; x < w; ++x) {
            int ink = lit(x, y), edge = 0;
            for (int dy = -reach; dy <= reach; ++dy)
                for (int dx = -reach; dx <= reach; ++dx) edge = (std::max)(edge, lit(x + dx, y + dy));
            int r = (sign ? 240 : 250) * ink / 255, g = (sign ? t.life && t.life <= 100 ? 74 : 178 : 240) * ink / 255, b = (sign ? 70 : 205) * ink / 255;
            int a = (std::max)(ink, edge * 210 / 255);
            out[y * w + x] = static_cast<uint32_t>(a) << 24 | b << 16 | g << 8 | r;
        }
    }
    auto bar = [&](int top, int percent, int r, int g, int b) {
        int x0 = (w - S(kBarW)) / 2, x1 = x0 + S(kBarW), y0 = S(top), y1 = y0 + S(kBarH), rim = (std::max)(1, S(1));
        int full = x0 + rim + (x1 - x0 - 2 * rim) * percent / 100;
        for (int y = y0; y < y1 && y < h; ++y)
            for (int x = x0; x < x1; ++x) {
                bool frame = x < x0 + rim || x >= x1 - rim || y < y0 + rim || y >= y1 - rim;
                int shine = 100 - 45 * (y - y0) / (y1 - y0);  // lighter at the top, like the game's
                uint32_t c = frame ? 0xFF000000u | 78 << 16 | 128 << 8 | 158
                           : x < full ? 0xF0000000u | (b * shine / 100) << 16 | (g * shine / 100) << 8 | (r * shine / 100)
                                      : 0xB0000000u | 18 << 16 | 16 << 8 | 14;
                out[y * w + x] = c;
            }
    };
    bar(43, t.health, 215, 62, 54);
    bar(53, t.eve, 70, 132, 235);
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
    return Upload(g_tagImage, w, h, out.data());
}

// A glass tube in its brass case, as the player's own health and EVE are shown.
void Tube(float x, float y, float w, float h, float full, bool eve)
{
    const Image &fill = g_art[kArtTubes], &metal = g_art[kArtCase];
    auto u = [](float at) { return (at - 676) / 108; };
    auto v = [](float at) { return (at - 468) / 584; };
    float in = h * 0.12f, cap = std::floor(h * 0.44f);
    Fill(x, y + in, w, h - 2 * in, {0.05f, 0.05f, 0.06f, 0.75f});
    Put(metal, x, y + in / 2, w, h - in, {1, 1, 1}, u(677.7f), v(997), u(720.7f), v(494.8f), true);
    float from = (eve ? 4.0f : 568.0f) / 1124, wide = 552.0f / 1124;
    full = (std::min)(1.0f, (std::max)(0.0f, full));
    Put(fill, x + cap / 2, y + in, (w - cap) * full, h - 2 * in, {1.12f, 1.12f, 1.12f}, from, 1 / 44.0f, from + wide * full, 41 / 44.0f);
    Put(metal, x, y, w, h, {1, 1, 1}, u(729), v(1049.5f), u(780.9f), v(494), true);
    Put(metal, x + w - cap, y - h * 0.08f, cap, h * 1.16f, {1, 1, 1}, u(729.5f), v(494), u(781.4f), v(469.5f), true);
}

ID3D11RenderTargetView* g_tagTarget = nullptr;
ID3D11BlendState* g_blendOver = nullptr;  // for a picture already multiplied by its alpha
int g_tagStyle = 0;                       // which of the two g_tagImage was made by

// The sign in the game's own lettering and metal, put together once and then
// drawn as one picture, so that nothing in it shifts as the friend moves.
bool ComposeTag(const FriendTag& t)
{
    static Line name, word;
    const float u = g_unit;
    int w = static_cast<int>(std::ceil(260 * u)), h = static_cast<int>(std::ceil(94 * u));
    if (!g_blendOver) {
        D3D11_BLEND_DESC b = {};
        b.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD,
                             D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
        if (FAILED(g_device->CreateBlendState(&b, &g_blendOver))) return false;
    }
    if (!g_tagTarget || g_tagImage.w != w || g_tagImage.h != h) {
        if (g_tagTarget) g_tagTarget->Release(), g_tagTarget = nullptr;
        g_tagImage.Release();
        D3D11_TEXTURE2D_DESC d = {static_cast<UINT>(w), static_cast<UINT>(h), 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0},
                                  D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0, 0};
        ID3D11Texture2D* tex = nullptr;
        if (FAILED(g_device->CreateTexture2D(&d, nullptr, &tex))) return false;
        g_device->CreateShaderResourceView(tex, nullptr, &g_tagImage.view);
        g_device->CreateRenderTargetView(tex, nullptr, &g_tagTarget);
        tex->Release();
        g_tagImage.w = w, g_tagImage.h = h;
        if (!g_tagImage.view || !g_tagTarget) return false;
    }
    ID3D11RenderTargetView* screen = nullptr;
    ID3D11ShaderResourceView* none = nullptr;
    g_context->OMGetRenderTargets(1, &screen, nullptr);
    g_context->PSSetShaderResources(0, 1, &none);
    const float clear[4] = {};
    g_context->ClearRenderTargetView(g_tagTarget, clear);
    g_context->OMSetRenderTargets(1, &g_tagTarget, nullptr);
    float was = g_fade;
    g_fade = 1;

    const Colour gold = {0.93f, 0.76f, 0.44f}, red = {0.95f, 0.27f, 0.19f};
    float mid = w / 2.0f, wide = std::floor(150 * u), tall = std::floor(15 * u), x = std::floor(mid - wide / 2);
    bool helped = t.life > 100;
    if (t.life) Say(word, kTitleFont, helped ? L"REVIVING" : L"DOWN", mid, 0, 27 * u, helped ? kGold : red);
    else if (t.paused) Say(word, kTitleFont, L"PAUSED", mid, 4 * u, 22 * u, kGold);
    std::wstring who = Wide(t.name);
    CharUpperW(&who[0]);
    if (t.metres >= 0) who += L"   " + std::to_wstring(t.metres) + L" M";
    float size = 21 * u;
    Letters measure = ArtText(kButtonFont, who, size);
    if (measure.w > w - 8 * u) size *= (w - 8 * u) / measure.w;  // a long name is made smaller, not cut
    Say(name, kButtonFont, who, mid, 29 * u, size, gold);
    if (t.life) {
        float left = helped ? (t.life - 100) / 100.0f : t.life / 40.0f;
        Tube(x, std::floor(58 * u), wide, tall, left, false);  // only the time they have left
    } else {
        Tube(x, std::floor(58 * u), wide, tall, t.health / 100.0f, false);
        Tube(x, std::floor(75 * u), wide, tall, t.eve / 100.0f, true);
    }
    g_fade = was;
    g_context->PSSetShaderResources(0, 1, &none);
    g_context->OMSetRenderTargets(1, &screen, nullptr);
    if (screen) screen->Release();
    return true;
}

// Repaints only when the words, a bar or the screen size changed.
bool TagReady(const FriendTag& t)
{
    static FriendTag painted;
    static float scale = 0;
    int style = g_styled ? 2 : 1;
    if (g_tagImage.view && g_tagStyle == style && scale == g_scale && painted.name == t.name && painted.health == t.health &&
        painted.eve == t.eve && painted.paused == t.paused && painted.life == t.life && painted.metres == t.metres)
        return true;
    painted = t;
    scale = g_scale;
    g_tagStyle = style;
    if (style == 1) return PaintTag(t);
    g_context->VSSetShader(g_artVs, nullptr, 0);
    g_context->PSSetShader(g_artPs, nullptr, 0);
    g_context->VSSetConstantBuffers(0, 1, &g_artPart);
    g_context->PSSetConstantBuffers(0, 1, &g_artPart);
    bool ok = ComposeTag(t);
    g_context->VSSetShader(g_vs, nullptr, 0);
    g_context->PSSetShader(g_ps, nullptr, 0);
    return ok;
}

void DrawShots(const FriendTag& t)
{
    if (!t.shotCount || !g_streakVs || !g_streakPs || !g_streakEnds) return;
    float aspect = static_cast<float>(g_width) / g_height;
    D3D11_VIEWPORT vp = {0, 0, static_cast<float>(g_width), static_cast<float>(g_height), 0, 1};
    g_context->RSSetViewports(1, &vp);
    g_context->VSSetShader(g_streakVs, nullptr, 0);
    g_context->PSSetShader(g_streakPs, nullptr, 0);
    g_context->VSSetConstantBuffers(0, 1, &g_streakEnds);
    g_context->PSSetConstantBuffers(0, 1, &g_streakEnds);
    int bolt = 0, shown = 0;
    static bool flashing = false;
    for (int i = 0; i < t.shotCount; ++i) {
        bolt += t.shots[i].lightning;
        float x0, y0, d0, x1, y1, d1;
        if (!OnScreen(t.camera, t.shots[i].tail, aspect, x0, y0, d0) || !OnScreen(t.camera, t.shots[i].head, aspect, x1, y1, d1)) continue;
        float dx = (x1 - x0) * g_width, dy = (y1 - y0) * g_height, length = std::sqrt(dx * dx + dy * dy);
        if (length < 1) continue;
        // thinner with distance, but never less than a pixel or two
        auto half = [&](float depth) { float p = 900.0f / depth * g_height / 1080; return p < 1.2f ? 1.2f : p > 6 ? 6.0f : p; };
        float nx = dy / length * 2 / g_width, ny = dx / length * 2 / g_height, w0 = half(d0), w1 = half(d1);
        const bool lightning = t.shots[i].lightning;
        if (lightning) {  // never thinner than the eye catches, with a glow around it
            const float least = 2.5f * g_height / 1080;
            w0 = (std::max)(w0, least) * 1.6f, w1 = (std::max)(w1, least) * 1.6f;
            ++shown;
            float glow[12] = {x0 * 2 - 1, 1 - y0 * 2, x1 * 2 - 1, 1 - y1 * 2, nx * w0 * 4, ny * w0 * 4, nx * w1 * 4, ny * w1 * 4, 2.0f};
            g_context->UpdateSubresource(g_streakEnds, 0, nullptr, glow, 0, 0);
            g_context->Draw(4, 0);
        }
        float c[12] = {x0 * 2 - 1, 1 - y0 * 2, x1 * 2 - 1, 1 - y1 * 2, nx * w0, ny * w0, nx * w1, ny * w1, lightning ? 1.0f : 0.0f};
        g_context->UpdateSubresource(g_streakEnds, 0, nullptr, c, 0, 0);
        g_context->Draw(4, 0);
    }
    if (bolt && !flashing) Log("overlay: your friend's lightning, %d of %d pieces in view", shown, bolt);
    flashing = bolt > 0;
    g_context->VSSetShader(g_vs, nullptr, 0);
    g_context->PSSetShader(g_ps, nullptr, 0);
}

// The game's own metal and gold, as an arrow head pointing any way.
bool PaintArrow(Image& to, int size, float right, float down, Colour c)
{
    std::vector<uint32_t> px(static_cast<size_t>(size) * size);
    const float half = size / 2.0f;
    // How far inside the head a point is, in pixels; its notch makes it an arrow and not a wedge.
    auto inside = [&](float x, float y, float grow) {
        const float along = (x * right + y * down) / half, across = std::fabs(-x * down + y * right) / half;
        const float side = (0.86f - along) * 0.62f - across, notch = along + 0.62f - (0.62f - (std::min)(across, 0.62f)) * 0.55f;
        return (std::min)(side * 0.85f, notch) * half + grow;
    };
    auto part = [](float v) { return v < 0 ? 0.0f : v > 1 ? 1.0f : v; };
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float fx = x + 0.5f - half, fy = y + 0.5f - half;
            const float body = part(inside(fx, fy, -half * 0.10f) + 0.5f), edge = part(inside(fx, fy, 0) + 0.5f);
            const float shine = 1.12f - 0.5f * (y + 0.5f) / size;  // lit from above, like the game's lettering
            auto mix = [&](float v) { return static_cast<uint32_t>(255 * (std::min)(1.0f, v * shine) * body + 0.5f); };
            px[y * size + x] = static_cast<uint32_t>(255 * (std::max)(body, edge * 0.85f)) << 24 | mix(c.b) << 16 | mix(c.g) << 8 | mix(c.r);
        }
    return Upload(to, size, size, px.data());
}

// Where the friend is when they are not in plain view: an arrow at the edge of the
// screen, or a small mark on the wall between, and how far.
void DrawWay(const FriendTag& t, float shown)
{
    static Image arrow;
    static Line metres, away;
    static int painted = -1;
    if (!g_styled || shown <= 0) return;
    g_context->VSSetShader(g_artVs, nullptr, 0);
    g_context->PSSetShader(g_artPs, nullptr, 0);
    g_context->VSSetConstantBuffers(0, 1, &g_artPart);
    g_context->PSSetConstantBuffers(0, 1, &g_artPart);
    const float was = g_fade, u = g_unit, wide = static_cast<float>(g_width), high = static_cast<float>(g_height);
    g_fade = 0.92f * shown;
    const Colour gold = {0.93f, 0.76f, 0.44f}, red = {0.95f, 0.27f, 0.19f}, colour = t.life && t.life <= 100 ? red : gold;
    if (t.elsewhere) {
        std::wstring who = Wide(t.name);
        CharUpperW(&who[0]);
        Say(away, kButtonFont, who + L" IS IN ANOTHER PLACE", wide / 2, 34 * u, 20 * u, gold);
    } else {
        float x, y, depth, right = 0, down = 1;
        bool on = OnScreen(t.camera, t.head, wide / high, x, y, depth) && x > 0.03f && x < 0.97f && y > 0.05f && y < 0.93f;
        if (on) {
            x *= wide, y *= high;
        } else {
            OffScreen(t.camera, t.head, right, down);
            // From the middle to the edge, a little inside it.
            const float rx = wide * 0.5f - 74 * u, ry = high * 0.5f - 92 * u;
            const float reach = (std::min)(std::fabs(right) > 0.001f ? rx / std::fabs(right) : 1e9f, std::fabs(down) > 0.001f ? ry / std::fabs(down) : 1e9f);
            x = wide / 2 + right * reach, y = high / 2 + down * reach;
        }
        const int size = static_cast<int>((on ? 26 : 46) * u) | 1, turn = static_cast<int>(std::floor(std::atan2(down, right) * 32 / 3.14159265f + 0.5f));
        const int key = (turn + 64) * 1000 + size + (colour.g < 0.5f ? 500000 : 0);
        if (key != painted || !arrow.view) {
            const float a = turn * 3.14159265f / 32;
            if (PaintArrow(arrow, size, std::cos(a), std::sin(a), colour)) painted = key;
        }
        Put(arrow, std::floor(x - size / 2.0f), std::floor(y - size / 2.0f), static_cast<float>(size), static_cast<float>(size));
        if (t.metres >= 0) Say(metres, kButtonFont, (t.place ? L"VITA-CHAMBER  " : L"") + std::to_wstring(t.metres) + L" M", x, on ? y - size / 2.0f - 23 * u : y + size / 2.0f + 2 * u, (on ? 17 : 20) * u, colour);
    }
    g_fade = was;
    g_context->VSSetShader(g_vs, nullptr, 0);
    g_context->PSSetShader(g_ps, nullptr, 0);
}

void DrawTag(const FriendTag& t)
{
    // Only while the friend is in plain view, unless they are down and need finding.
    static float shown = -1;
    static ULONGLONG last = 0;
    ULONGLONG now = GetTickCount64();
    float want = t.seen || t.life ? 1.0f : 0.0f, step = (now - last) / 200.0f;
    if (shown < 0 || now - last > 1000) shown = want;
    else shown = want > shown ? (std::min)(want, shown + step) : (std::max)(want, shown - step);
    last = now;
    if (t.elsewhere) return DrawWay(t, 1);
    float x, y, depth;
    const bool on = OnScreen(t.camera, t.head, static_cast<float>(g_width) / g_height, x, y, depth) && depth <= 6000;
    const bool edge = !on || x < 0.0f || x > 1.0f || y < 0.0f || y > 1.02f;
    if (edge) return t.metres >= 2 || t.life || t.place ? DrawWay(t, 1) : void();  // right beside one another there is nothing to find
    if (shown < 1) DrawWay(t, 1 - shown);
    if (shown <= 0) return;
    if (!TagReady(t)) return;
    float size = 500.0f / depth;
    size = size > 1.0f ? 1.0f : size < 0.55f ? 0.55f : size;
    float w = g_tagImage.w * size, h = g_tagImage.h * size;
    D3D11_VIEWPORT vp = {x * g_width - w / 2, y * g_height - h, w, h, 0, 1};
    g_context->RSSetViewports(1, &vp);
    if (g_tagStyle == 2) {
        float whole[4] = {};
        g_context->OMSetBlendState(g_blendOver, whole, 0xFFFFFFFF);
        g_context->VSSetShader(g_artVs, nullptr, 0);
        g_context->PSSetShader(g_artPs, nullptr, 0);
        g_context->VSSetConstantBuffers(0, 1, &g_artPart);
        g_context->PSSetConstantBuffers(0, 1, &g_artPart);
        Put(g_tagImage, vp.TopLeftX, vp.TopLeftY, w, h, {shown, shown, shown, shown});
        g_context->OMSetBlendState(g_blend, whole, 0xFFFFFFFF);
        g_context->VSSetShader(g_vs, nullptr, 0);
        g_context->PSSetShader(g_ps, nullptr, 0);
        return;
    }
    g_context->PSSetShaderResources(0, 1, &g_tagImage.view);
    if (g_fadedPs && g_streakEnds && shown < 1) {
        float c[12] = {shown};
        g_context->UpdateSubresource(g_streakEnds, 0, nullptr, c, 0, 0);
        g_context->PSSetConstantBuffers(0, 1, &g_streakEnds);
        g_context->PSSetShader(g_fadedPs, nullptr, 0);
    }
    g_context->Draw(4, 0);
    g_context->PSSetShader(g_ps, nullptr, 0);
}

#ifdef BSCOOP_VIEWTEST
}
int TestYaw();
extern std::atomic<uint32_t> g_testFrame, g_testRecord;
namespace {
// Test build: keeps a strip of each frame and the camera the tag would use.
void Record(IDXGISwapChain* chain)
{
    static ID3D11Texture2D* copy = nullptr;
    static FILE* f = nullptr;
    static int frames = 0;
    if (!g_testRecord || frames > 300 || !g_device) return;
    ID3D11Texture2D* back = nullptr;
    if (FAILED(chain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back)))) return;
    D3D11_TEXTURE2D_DESC d;
    back->GetDesc(&d);
    UINT top = d.Height * 30 / 100;
    if (!copy) {
        Log("test: recording %ux%u format %d samples %u", d.Width, d.Height, d.Format, d.SampleDesc.Count);
        d.Height = 24;
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = d.MiscFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        g_device->CreateTexture2D(&d, nullptr, &copy);
        _wfopen_s(&f, L"viewtest.bin", L"wb");
    }
    if (copy && f) {
        D3D11_BOX box = {0, top, 0, d.Width, top + 24, 1};
        g_context->CopySubresourceRegion(copy, 0, 0, 0, 0, back, 0, &box);
        D3D11_MAPPED_SUBRESOURCE m;
        Camera c = {};
        CameraNow(c);
        if (SUCCEEDED(g_context->Map(copy, 0, D3D11_MAP_READ, 0, &m))) {
            uint32_t head[4] = {g_testFrame, GetCurrentThreadId(), static_cast<uint32_t>(TestYaw() & 0xFFFF), d.Width};
            fwrite(head, 4, 4, f);
            fwrite(&c, sizeof c, 1, f);
            LARGE_INTEGER q, r; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&r);
            double at = double(q.QuadPart) / r.QuadPart;
            fwrite(&at, 8, 1, f);
            for (int y = 0; y < 24; ++y) fwrite(static_cast<char*>(m.pData) + y * m.RowPitch, 4, d.Width, f);
            g_context->Unmap(copy, 0);
            if (++frames == 300) fclose(f), f = nullptr, Log("test: recorded");
        }
    }
    back->Release();
}
#endif

void Draw(IDXGISwapChain* chain)
{
#ifdef BSCOOP_VIEWTEST
    Record(chain);
#endif
    if (g_openRequest.exchange(false) && !g_open) SetOpen(true);
    if (g_broken) return;

    DXGI_SWAP_CHAIN_DESC desc;
    if (FAILED(chain->GetDesc(&desc))) return;
    if (!g_window) {
        g_window = desc.OutputWindow;
        g_unicodeWindow = IsWindowUnicode(g_window) != FALSE;
        LONG_PTR proc = reinterpret_cast<LONG_PTR>(&WindowProc);
        // The previous procedure must be known before ours can be called.
        g_wndProc = reinterpret_cast<WNDPROC>(g_unicodeWindow ? GetWindowLongPtrW(g_window, GWLP_WNDPROC)
                                                              : GetWindowLongPtrA(g_window, GWLP_WNDPROC));
        if (g_unicodeWindow) SetWindowLongPtrW(g_window, GWLP_WNDPROC, proc);
        else SetWindowLongPtrA(g_window, GWLP_WNDPROC, proc);
    }
    FriendTag tag;
    auto source = g_tagSource.load();
    bool tagged = source && source(tag);
    bool notice = GetTickCount64() < g_noticeUntil;
    const bool version = g_showVersion && !g_joinShown && !Rooms();
    if (!g_open && !g_showButton && !version && !tagged && !g_joinShown && !notice && !g_helpKind && !Rooms()) return;
    if (!g_device) {
        if (!CreateResources(chain)) {
            g_broken = true;
            Log("overlay: could not set up drawing, panel disabled");
            return;
        }
        Log("overlay: drawing on a %ux%u frame", desc.BufferDesc.Width, desc.BufferDesc.Height);
    }
    if (desc.BufferDesc.Width != g_width || desc.BufferDesc.Height != g_height) g_dirty = true;
    g_width = desc.BufferDesc.Width;
    g_height = desc.BufferDesc.Height;
    float scale = g_height / 1080.0f;
    g_scale = scale < 0.7f ? 0.7f : scale > 2.0f ? 2.0f : scale;
    if (g_dirty.exchange(false)) {
        g_joinDirty = true;
        if (!Repaint() || !PaintCursor()) return;
    }
    g_unit = scale;
    bool styled = (version || g_joinShown || notice || g_helpKind || Rooms()) && MakeArt();
    if (!styled && (g_joinShown || notice) && g_joinDirty.exchange(false) && !PaintJoin()) return;

    ID3D11Texture2D* back = nullptr;
    ID3D11RenderTargetView* target = nullptr;
    if (FAILED(chain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back)))) return;
    HRESULT hr = g_device->CreateRenderTargetView(back, nullptr, &target);
    back->Release();
    if (FAILED(hr)) return;

    ID3DDeviceContextState* theirs = nullptr;
    g_context->SwapDeviceContextState(g_state, &theirs);  // leaves the game's settings untouched
    g_context->OMSetRenderTargets(1, &target, nullptr);
    float factor[4] = {};
    g_context->OMSetBlendState(g_blend, factor, 0xFFFFFFFF);
    g_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    g_context->VSSetShader(g_vs, nullptr, 0);
    g_context->PSSetShader(g_ps, nullptr, 0);
    g_context->PSSetSamplers(0, 1, &g_sampler);
    if (tagged) DrawShots(tag);
    if (tagged) MakeArt();
    if (tagged && !(styled && g_helpKind == HelpSign::Revive)) DrawTag(tag);  // the prompt has the name
    if (g_open) {
        RECT p = PanelRect();
        Quad(g_panelImage, p.left, p.top);
        Quad(g_cursorImage, g_mouse.x, g_mouse.y);
    } else if (g_showButton) {
        RECT b = ButtonRect();
        Quad(g_buttonImage, b.left, b.top);
    }
    int side = (static_cast<int>(g_width) - S(kStripW)) / 2;
    if (styled) {
        DrawStyled(notice);
        if (version) DrawVersion();
        if (g_joinModal || Rooms()) Quad(g_cursorImage, g_mouse.x, g_mouse.y);
    } else if (notice) {
        Quad(g_noticeImage, side, S(60));
    }
    if (styled) {
    } else if (g_joinModal) {
        RECT p = JoinRect();
        Quad(g_joinImage, p.left, p.top);
        Quad(g_cursorImage, g_mouse.x, g_mouse.y);
    } else if (g_joinShown) {
        Quad(g_joinImage, side, static_cast<int>(g_height) - S(kStripH + 60));
    }
    g_context->OMSetRenderTargets(0, nullptr, nullptr);
    g_context->SwapDeviceContextState(theirs, nullptr);
    theirs->Release();
    target->Release();
}

// ---- hooks ----------------------------------------------------------------

bool Patch(void** slot, void* value, void** original)
{
    DWORD old;
    if (*slot == value) return true;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) return false;
    if (original) *original = *slot;
    *slot = value;
    VirtualProtect(slot, sizeof(void*), old, &old);
    return true;
}

using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
PresentFn g_present = nullptr;

// Steam's overlay sleeps when the game stops showing frames (alt-tabbed out) and
// took 10 to 16 seconds to wake once they came back.
constexpr uint64_t kAsleepAfter = 5000, kWakeTime = 18000;
std::atomic<uint64_t> g_lastFrame{0}, g_steadySince{0};

HRESULT STDMETHODCALLTYPE Present(IDXGISwapChain* chain, UINT sync, UINT flags)
{
    uint64_t now = GetTickCount64();
    if (now - g_lastFrame > kAsleepAfter) g_steadySince = now;
    g_lastFrame = now;
    if (!(flags & DXGI_PRESENT_TEST)) Draw(chain), FriendFaceFrame(g_device, g_context);
    return g_present(chain, sync, flags);
}

// While the panel is open the game must not move the mouse back to the middle.
using SetCursorFn = BOOL(WINAPI*)(int, int);
using ClipFn = BOOL(WINAPI*)(const RECT*);
SetCursorFn g_setCursorPos = nullptr;
ClipFn g_clipCursor = nullptr;
BOOL WINAPI MySetCursorPos(int x, int y) { return Modal() ? TRUE : g_setCursorPos(x, y); }
BOOL WINAPI MyClipCursor(const RECT* r) { return Modal() ? TRUE : g_clipCursor(r); }

void HookImport(const char* name, void* replacement, void** original)
{
    auto base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return;
    for (auto d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; ++d) {
        if (!d->OriginalFirstThunk) continue;
        auto names = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->OriginalFirstThunk);
        auto slots = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            auto by = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (strcmp(by->Name, name) == 0)
                Patch(reinterpret_cast<void**>(&slots->u1.Function), replacement, original);
        }
    }
}

// DirectInput: the game reads devices directly, so those reads are blanked too.
struct DeviceHook { void** vtable; void* state; void* data; };
DeviceHook g_devices[4];
int g_deviceCount = 0;

DeviceHook* HookFor(void* device)
{
    void** vt = *static_cast<void***>(device);
    for (int i = 0; i < g_deviceCount; ++i)
        if (g_devices[i].vtable == vt) return &g_devices[i];
    return nullptr;
}

#ifdef BSCOOP_VIEWTEST
}  // namespace
std::atomic<uint32_t> g_testKey{0};         // held down for the game, with no window in front needed
std::atomic<uint64_t> g_testKeyUntil{0};
std::atomic<uint32_t> g_keyAsked[4];  // how often the game asked: state and data, of the keyboard and of anything else
namespace {
void* g_keyboard = nullptr;
bool TestKeyState(void* self, HRESULT& hr, DWORD size, void* out)
{
    ++g_keyAsked[self == g_keyboard ? 0 : 2];
    if (self != g_keyboard || size != 256 || !out || !g_testKeyUntil) return false;
    if (FAILED(hr)) memset(out, 0, size), hr = S_OK;
    if (GetTickCount64() < g_testKeyUntil) static_cast<uint8_t*>(out)[g_testKey & 255] = 0x80;
    return true;
}
void TestKeyData(void* self, HRESULT& hr, DWORD size, void* data, DWORD* count, DWORD room)
{
    static bool down = false;
    bool want = GetTickCount64() < g_testKeyUntil;
    ++g_keyAsked[self == g_keyboard ? 1 : 3];
    if (self != g_keyboard || !g_testKeyUntil || !count) return;
    if (FAILED(hr)) *count = 0, hr = S_OK;
    if (want == down || !data || size < 16 || *count >= room) return;
    down = want;
    auto e = reinterpret_cast<DWORD*>(static_cast<uint8_t*>(data) + size * (*count)++);
    memset(e, 0, size);
    e[0] = g_testKey & 255, e[1] = down ? 0x80 : 0, e[2] = GetTickCount();
}
#endif

HRESULT STDMETHODCALLTYPE DeviceState(void* self, DWORD size, void* out)
{
    using Fn = HRESULT(STDMETHODCALLTYPE*)(void*, DWORD, void*);
    HRESULT hr = reinterpret_cast<Fn>(HookFor(self)->state)(self, size, out);
#ifdef BSCOOP_VIEWTEST
    TestKeyState(self, hr, size, out);
#endif
    if (Modal() && SUCCEEDED(hr) && out) memset(out, 0, size);
    return hr;
}

HRESULT STDMETHODCALLTYPE DeviceData(void* self, DWORD size, void* data, DWORD* count, DWORD flags)
{
    using Fn = HRESULT(STDMETHODCALLTYPE*)(void*, DWORD, void*, DWORD*, DWORD);
#ifdef BSCOOP_VIEWTEST
    DWORD room = count ? *count : 0;
#endif
    HRESULT hr = reinterpret_cast<Fn>(HookFor(self)->data)(self, size, data, count, flags);
#ifdef BSCOOP_VIEWTEST
    TestKeyData(self, hr, size, data, count, room);
#endif
    if (Modal() && SUCCEEDED(hr) && count) *count = 0;
    return hr;
}

using CreateDeviceFn = HRESULT(STDMETHODCALLTYPE*)(void*, REFGUID, void**, IUnknown*);
CreateDeviceFn g_createDevice = nullptr;

HRESULT STDMETHODCALLTYPE CreateDevice(void* self, REFGUID guid, void** out, IUnknown* outer)
{
    HRESULT hr = g_createDevice(self, guid, out, outer);
#ifdef BSCOOP_VIEWTEST
    static const GUID kKeyboard = {0x6F1D2B61, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0, 0}};
    if (SUCCEEDED(hr) && out && guid == kKeyboard) g_keyboard = *out;
#endif
    if (SUCCEEDED(hr) && out && *out && !HookFor(*out) && g_deviceCount < 4) {
        void** vt = *static_cast<void***>(*out);
        DeviceHook& h = g_devices[g_deviceCount];
        h = {vt, vt[9], vt[10]};
        ++g_deviceCount;  // before patching, so the hooks can find their entry
        Patch(&vt[9], reinterpret_cast<void*>(&DeviceState), nullptr);
        Patch(&vt[10], reinterpret_cast<void*>(&DeviceData), nullptr);
    }
    return hr;
}

}  // namespace

void OverlayHookDirectInput(void* directInput)
{
    if (!directInput) return;
    void** vt = *static_cast<void***>(directInput);
    Patch(&vt[3], reinterpret_cast<void*>(&CreateDevice), reinterpret_cast<void**>(&g_createDevice));
}

bool OverlayStart(const wchar_t* iniPath)
{
    static bool started = false;
    if (started) return true;
    wcscpy_s(g_ini, iniPath);

    // A throwaway swap chain shows where the shared Present function is listed.
    HWND w = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPED, 0, 0, 16, 16, nullptr, nullptr, nullptr, nullptr);
    DXGI_SWAP_CHAIN_DESC d = {};
    d.BufferCount = 1;
    d.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.OutputWindow = w;
    d.SampleDesc.Count = 1;
    d.Windowed = TRUE;
    IDXGISwapChain* chain = nullptr;
    ID3D11Device* device = nullptr;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                                               D3D11_SDK_VERSION, &d, &chain, &device, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        void** vt = *reinterpret_cast<void***>(chain);
        g_present = reinterpret_cast<PresentFn>(vt[8]);
        started = Patch(&vt[8], reinterpret_cast<void*>(&Present), nullptr);
        if (started) FriendFaceWatch(device);
        chain->Release();
        device->Release();
    }
    if (w) DestroyWindow(w);
    if (!started) {
        Log("overlay: could not hook the game's frame (0x%08lX)", hr);
        return false;
    }
    HookImport("SetCursorPos", reinterpret_cast<void*>(&MySetCursorPos), reinterpret_cast<void**>(&g_setCursorPos));
    HookImport("ClipCursor", reinterpret_cast<void*>(&MyClipCursor), reinterpret_cast<void**>(&g_clipCursor));
    wchar_t art[MAX_PATH] = {};  // the pictures sit beside the program's own Build folder
    if (!GetEnvironmentVariableW(L"BSCOOP_ART", art, MAX_PATH)) {
        GetModuleFileNameW(nullptr, art, MAX_PATH);
        for (int up = 0; up < 3; ++up)
            if (wchar_t* cut = wcsrchr(art, L'\\')) *cut = 0;
        wcscat_s(art, L"\\ContentBaked\\pc\\FlashMovies");
    }
    ArtLoad(art);
    Log("overlay: ready");
    return true;
}

void OverlayShowButton(bool show)
{
    if (g_showButton.exchange(show) != show && !show) SetOpen(false);  // a level has loaded
}

void OverlayShowVersion(bool show) { g_showVersion = show; }

void OverlaySetStatus(const char* text)
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_status != text) {
        g_status = text;
        g_dirty = true;
    }
}

const char* OverlayTakeCommand()
{
    static std::string asked;
    {
        std::lock_guard<std::mutex> hold(g_roomLock);
        if (!g_asked.empty()) {
            asked = g_asked.front();
            g_asked.pop_front();
            return asked.c_str();
        }
    }
    return kCommands[g_command.exchange(0)];
}

void OverlaySetLobby(const LobbyScreen& s)
{
    std::lock_guard<std::mutex> hold(g_roomLock);
    g_lobby = s;
    bool show = s.show && ArtReady();
    if (show && !g_lobbyShown) g_pickAgain = true;
    if (g_lobbyShown.exchange(show) != show && show && g_clipCursor) g_clipCursor(nullptr);
}

void OverlaySetFriends(const FriendsScreen& s)
{
    std::lock_guard<std::mutex> hold(g_roomLock);
    g_friends = s;
    bool show = s.show && ArtReady();
    if (show && !g_friendsShown) g_search.clear(), g_friendAt = g_scroll = 0;
    if (g_friendsShown.exchange(show) != show && show && g_clipCursor) g_clipCursor(nullptr);
}

void OverlaySetPicture(uint64_t id, int w, int h, std::vector<uint32_t> rgba)
{
    if (w <= 0 || h <= 0 || rgba.size() < static_cast<size_t>(w) * h) return;
    std::lock_guard<std::mutex> hold(g_roomLock);
    g_newFaces[id] = {w, h, std::move(rgba)};
}

bool OverlayStyled() { return ArtReady(); }
void OverlayOpen() { g_openRequest = true; }
bool OverlayWantsInput() { return Modal() || (g_menuTyping && MenuPageShowing()); }

void OverlayMenuChoose(const char* what)
{
    if (strcmp(what, "password") == 0) {
        g_password.clear();  // typed fresh each time
        g_menuTyping = true;
        return;
    }
    g_menuTyping = false;
    if (strcmp(what, "host") == 0) {  // with the host's own password, not the one typed here to join
        g_command = 1;
        return;
    }
    Act(what);
    if (strcmp(what, "new") == 0) SavePassword();
    if (strcmp(what, "copy") == 0) OverlaySetStatus("Password copied");
}

void OverlayMenuText(int, std::string& password, std::string& status)
{
    std::string plain(g_password.size(), ' ');  // printable ASCII only
    for (size_t i = 0; i < plain.size(); ++i) plain[i] = static_cast<char>(g_password[i]);
    if (g_menuTyping) password = "PASSWORD - " + plain + "_";
    else if (plain.empty()) password = "ENTER PASSWORD";
    else password = "PASSWORD - " + std::string(plain.size(), '*');
    std::lock_guard<std::mutex> hold(g_lock);
    status = g_status.compare(0, 6, "Enter ") == 0 ? g_status : "";  // only what the player should do; the rest has screens of its own
}

bool OverlayPoint(const char* control, int* x, int* y)
{
    RECT r = {};
    if (strcmp(control, "joinbutton") == 0) {
        r = JoinButtonRect();
        *x = (r.left + r.right) / 2;
        *y = (r.top + r.bottom) / 2;
        return true;
    }
    if (Rooms()) {
        LobbyScreen l;
        {
            std::lock_guard<std::mutex> hold(g_roomLock);
            l = g_lobby;
        }
        std::vector<Spot> spots = g_friendsShown ? FriendsSpots() : LobbySpots(l);
        if (g_friendsShown) for (int i = 0; i < kRows; ++i) spots.push_back(RowSpot(i)), spots.back().id = "row" + std::to_string(i);
        for (const Spot& s : spots) {
            if (s.id != control) continue;
            r = On(s);
            *x = (r.left + r.right) / 2;
            *y = (r.top + r.bottom) / 2;
            return true;
        }
    }
    bool found = strcmp(control, "open") == 0;
    if (found) r = ButtonRect();
    for (const Control& c : kPanel)
        if (strcmp(control, c.id) == 0) {
            r = ControlRect(c);
            found = true;
        }
    *x = (r.left + r.right) / 2;
    *y = (r.top + r.bottom) / 2;
    return found;
}

bool OverlaySteamAwake()
{
    uint64_t now = GetTickCount64();
    return now - g_lastFrame < kAsleepAfter && now - g_steadySince >= kWakeTime;
}

void OverlaySetTagSource(bool (*source)(FriendTag&)) { g_tagSource = source; }

void OverlaySetHelp(const HelpSign& s)
{
    {
        std::lock_guard<std::mutex> hold(g_lock);
        g_help = s;
    }
    if (g_helpKind.exchange(s.kind) == s.kind || !s.kind || ArtReady()) return;
    // Without the game's pictures it is said in plain words.
    if (s.kind == HelpSign::Revive) OverlayNotice(("Hold " + s.key + (s.chamber ? " to bring back " : " to revive ") + s.name + ".").c_str());
    else if (s.kind == HelpSign::Down) OverlayNotice("You are down. Your friend can revive you.");
    else if (s.kind == HelpSign::Watching) OverlayNotice("You are out. Your friend can bring you back at a Vita-Chamber.");
}

void OverlaySetJoin(const JoinScreen& n)
{
    std::lock_guard<std::mutex> hold(g_lock);
    JoinScreen& o = g_join;
    if (o.show == n.show && o.error == n.error && o.blocking == n.blocking && o.percent == n.percent &&
        o.title == n.title && o.line == n.line && o.note == n.note && o.button == n.button)
        return;
    bool opening = n.show && n.blocking && !(o.show && o.blocking);
    o = n;
    g_joinError = n.error;
    g_joinLeaves = n.button == "LEAVE";
    g_joinShown = n.show;
    g_joinModal = n.show && n.blocking;
    g_joinDirty = true;
    if (opening && g_clipCursor) g_clipCursor(nullptr);
}

void OverlayHoldKeys(bool on)
{
    if (on && !g_keysHeldAt) g_keyTried = false;
    g_keysHeldAt = on ? GetTickCount64() : 0;
}
bool OverlayKeyTried() { return g_keyTried; }
void OverlayPressKey()
{
    if (!g_window) return;
    const LPARAM scan = 57 << 16;
    PostMessageW(g_window, WM_KEYDOWN, VK_SPACE, scan | 1);
    PostMessageW(g_window, WM_KEYUP, VK_SPACE, scan | 0xC0000001);
}

void OverlayNotice(const char* text)
{
    {
        std::lock_guard<std::mutex> hold(g_lock);
        g_notice = text;
    }
    g_joinDirty = true;
    g_noticeUntil = *text ? GetTickCount64() + 6000 : 0;
}
