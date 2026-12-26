#include "gameart.h"
#include "dumper.h"  // Log

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <share.h>
#include <cstring>
#include <functional>
#include <map>
#include <thread>

namespace {

struct Glyph { float advance = 0; std::vector<Edge> edges; };  // in font units, 1024 to the size
struct Font { float ascent = 0, descent = 0; std::map<wchar_t, Glyph> glyphs; };

ArtPicture g_pictures[kArtCount];
Font g_fonts[kArtFontCount];
std::atomic<bool> g_ready{false};

struct Want { int tag, id, to; int x = 0, y = 0, w = 0, h = 0; };  // of a big sheet of pictures, only this part (steps of 4)
constexpr int kPicture = 512, kFont = 48;  // 512 is the game's own kind of tag: a compressed texture

uint16_t U16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t U32(const uint8_t* p) { return U16(p) | static_cast<uint32_t>(U16(p + 2)) << 16; }

struct Bits {
    const uint8_t* d;
    size_t n, p = 0;
    uint32_t U(int c)
    {
        uint32_t v = 0;
        for (; c > 0; --c, ++p) v = v * 2 + (p / 8 < n ? d[p / 8] >> (7 - p % 8) & 1 : 0);
        return v;
    }
    int S(int c)
    {
        uint32_t v = U(c);
        return c && v >> (c - 1) ? static_cast<int>(v) - (1 << c) : static_cast<int>(v);
    }
};

void ReadShape(const uint8_t* d, size_t n, std::vector<Edge>& out)
{
    Bits b{d, n};
    int fill = b.U(4), line = b.U(4);
    float x = 0, y = 0;
    while (b.p / 8 < n) {
        if (b.U(1)) {
            bool straight = b.U(1) != 0;
            int c = b.U(4) + 2;
            if (straight) {
                int dx = 0, dy = 0;
                if (b.U(1)) dx = b.S(c), dy = b.S(c);
                else if (b.U(1)) dy = b.S(c);
                else dx = b.S(c);
                out.push_back({x, y, x + dx, y + dy});
                x += dx, y += dy;
            } else {
                float cx = x + b.S(c), cy = y + b.S(c), ex = cx + b.S(c), ey = cy + b.S(c), px = x, py = y;
                for (int i = 1; i <= 8; ++i) {
                    float t = i / 8.0f, u = 1 - t;
                    float qx = u * u * x + 2 * u * t * cx + t * t * ex, qy = u * u * y + 2 * u * t * cy + t * t * ey;
                    out.push_back({px, py, qx, qy});
                    px = qx, py = qy;
                }
                x = ex, y = ey;
            }
            continue;
        }
        uint32_t flags = b.U(5);
        if (!flags || flags & 16) return;  // the end; a glyph has no new styles
        if (flags & 1) {
            int c = b.U(5);
            x = static_cast<float>(b.S(c)), y = static_cast<float>(b.S(c));
        }
        if (flags & 2) b.U(fill);
        if (flags & 4) b.U(fill);
        if (flags & 8) b.U(line);
    }
}

bool ReadFont(const std::vector<uint8_t>& d, Font& f)
{
    if (d.size() < 8) return false;
    bool layout = d[2] & 0x80, wideOffsets = d[2] & 8, wideCodes = d[2] & 4;
    size_t at = 5 + d[4], step = wideOffsets ? 4 : 2;
    if (!layout || at + 2 > d.size()) return false;
    size_t n = U16(&d[at]), table = at + 2;
    if (table + (n + 1) * step > d.size()) return false;
    auto offset = [&](size_t i) { return table + (wideOffsets ? U32(&d[table + i * 4]) : U16(&d[table + i * 2])); };
    size_t codes = offset(n), metrics = codes + n * (wideCodes ? 2 : 1);
    if (metrics + 6 + n * 2 > d.size()) return false;
    f.ascent = static_cast<int16_t>(U16(&d[metrics]));
    f.descent = static_cast<int16_t>(U16(&d[metrics + 2]));
    for (size_t i = 0; i < n; ++i) {
        size_t from = offset(i), to = offset(i + 1);
        if (from > to || to > codes) return false;
        Glyph& g = f.glyphs[static_cast<wchar_t>(wideCodes ? U16(&d[codes + i * 2]) : d[codes + i])];
        g.advance = static_cast<int16_t>(U16(&d[metrics + 6 + i * 2]));
        g.edges.clear();
        ReadShape(&d[from], to - from, g.edges);
    }
    return !f.glyphs.empty();
}

bool Take(const std::vector<uint8_t>& d, ArtPicture& p, const Want& part)
{
    if (d.size() < 10) return false;
    p.w = U16(&d[2]), p.h = U16(&d[4]);
    uint32_t kind = U32(&d[6]);
    if ((kind != 0 && kind != 4) || !p.w || !p.h || p.w % 4 || p.h % 4) return false;
    p.alpha = kind == 4;
    size_t size = static_cast<size_t>(p.w) * p.h / (p.alpha ? 1 : 2);
    if (d.size() < 10 + size) return false;
    if (!part.w) {
        p.blocks.assign(d.begin() + 10, d.begin() + 10 + size);
        return true;
    }
    if (part.x + part.w > p.w || part.y + part.h > p.h) return false;
    size_t each = p.alpha ? 16 : 8, row = p.w / 4 * each;
    p.blocks.clear();
    for (int y = part.y / 4; y < (part.y + part.h) / 4; ++y) {
        auto from = d.begin() + 10 + y * row + part.x / 4 * each;
        p.blocks.insert(p.blocks.end(), from, from + part.w / 4 * each);
    }
    p.w = part.w, p.h = part.h;
    return true;
}

// Walks the file's tags, reading only the ones asked for.
int ReadFile(const std::wstring& path, const std::vector<Want>& wants)
{
    FILE* f = _wfsopen(path.c_str(), L"rb", _SH_DENYNO);
    if (!f) return 0;
    uint8_t head[9] = {};
    int found = 0;
    if (fread(head, 1, 9, f) == 9 && memcmp(head, "FWS", 3) == 0) {
        long at = 8 + (5 + (head[8] >> 3) * 4 + 7) / 8 + 4;
        uint8_t t[8];
        while (found < static_cast<int>(wants.size()) && !fseek(f, at, SEEK_SET) && fread(t, 1, 2, f) == 2) {
            int code = U16(t) >> 6;
            uint32_t size = U16(t) & 63;
            at += 2;
            if (size == 63) {
                if (fread(t, 1, 4, f) != 4) break;
                size = U32(t);
                at += 4;
            }
            if (!code || size > 64u << 20) break;
            if ((code == kPicture || code == kFont) && size > 2 && fread(t, 1, 2, f) == 2)
                for (const Want& w : wants) {
                    if (w.tag != code || w.id != U16(t)) continue;
                    std::vector<uint8_t> d(size);
                    if (fseek(f, at, SEEK_SET) || fread(d.data(), 1, size, f) != size) break;
                    found += code == kPicture ? Take(d, g_pictures[w.to], w) : ReadFont(d, g_fonts[w.to]);
                }
            at += size;
        }
    }
    fclose(f);
    return found;
}

float Width(const Font& f, const std::wstring& s, float unit)
{
    float w = 0;
    for (wchar_t c : s) {
        auto g = f.glyphs.find(c);
        if (g != f.glyphs.end()) w += g->second.advance * unit;
    }
    return w;
}

std::vector<std::wstring> Wrap(const std::wstring& text, float most, const std::function<float(const std::wstring&)>& width)
{
    std::vector<std::wstring> lines(1);
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find(L' ', at);
        if (end == std::wstring::npos) end = text.size();
        std::wstring word = text.substr(at, end - at), longer = lines.back().empty() ? word : lines.back() + L" " + word;
        if (most > 0 && !lines.back().empty() && width(longer) > most) lines.push_back(word);
        else lines.back() = longer;
        at = end + 1;
    }
    return lines;
}

// A name may use letters the game's fonts lack; Windows draws those.
Letters SystemText(const std::wstring& text, float size, int most)
{
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT font = CreateFontW(-static_cast<int>(size), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Century Gothic");
    HGDIOBJ oldFont = SelectObject(dc, font);
    RECT r = {0, 0, most > 0 ? most : 8000, 0};
    UINT how = DT_CENTER | DT_NOPREFIX | (most > 0 ? DT_WORDBREAK : DT_SINGLELINE);
    DrawTextW(dc, text.c_str(), -1, &r, how | DT_CALCRECT);
    Letters out;
    out.w = r.right + 4, out.h = r.bottom + 4;
    BITMAPINFO bi = {};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), out.w, -out.h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp) {
        HGDIOBJ old = SelectObject(dc, bmp);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        r = {2, 2, out.w - 2, out.h - 2};
        DrawTextW(dc, text.c_str(), -1, &r, how);
        GdiFlush();
        out.cover.resize(static_cast<size_t>(out.w) * out.h);
        for (size_t i = 0; i < out.cover.size(); ++i) out.cover[i] = static_cast<uint8_t>(static_cast<uint32_t*>(bits)[i] >> 8);
        SelectObject(dc, old);
        DeleteObject(bmp);
    } else {
        out = Letters();
    }
    SelectObject(dc, oldFont);
    DeleteObject(font);
    DeleteDC(dc);
    return out;
}

}  // namespace

void FillEdges(const std::vector<Edge>& edges, int w, int h, std::vector<uint8_t>& out)
{
    constexpr int kSteps = 5;
    out.assign(static_cast<size_t>(w) * h, 0);
    std::vector<float> row(w), cross;
    for (int y = 0; y < h; ++y) {
        std::fill(row.begin(), row.end(), 0.0f);
        for (int s = 0; s < kSteps; ++s) {
            float at = y + (s + 0.5f) / kSteps;
            cross.clear();
            for (const Edge& e : edges)
                if ((e.y0 <= at) != (e.y1 <= at)) cross.push_back(e.x0 + (at - e.y0) * (e.x1 - e.x0) / (e.y1 - e.y0));
            std::sort(cross.begin(), cross.end());
            for (size_t i = 0; i + 1 < cross.size(); i += 2) {
                float a = (std::max)(cross[i], 0.0f), b = (std::min)(cross[i + 1], static_cast<float>(w));
                for (int x = static_cast<int>(a); x < w && x < b; ++x)
                    row[x] += (std::min)(b, x + 1.0f) - (std::max)(a, static_cast<float>(x));
            }
        }
        for (int x = 0; x < w; ++x) out[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>((std::min)(row[x] / kSteps, 1.0f) * 255 + 0.5f);
    }
}

Letters ArtText(ArtFont font, const std::wstring& text, float size, int most)
{
    const Font& f = g_fonts[font];
    bool known = g_ready;
    for (wchar_t c : text) known = known && f.glyphs.count(c);
    if (!known) return SystemText(text, size * 0.8f, most);
    float unit = size / 1024;
    auto lines = Wrap(text, static_cast<float>(most), [&](const std::wstring& s) { return Width(f, s, unit); });
    float widest = 0, step = std::ceil((f.ascent + f.descent) * unit * 1.08f);
    for (const std::wstring& l : lines) widest = (std::max)(widest, Width(f, l, unit));
    Letters out;
    out.w = static_cast<int>(widest) + 6;
    out.h = static_cast<int>(step * lines.size()) + 6;
    std::vector<Edge> edges;
    float base = 3 + f.ascent * unit;
    for (const std::wstring& l : lines) {
        float x = (out.w - Width(f, l, unit)) / 2;
        for (wchar_t c : l) {
            const Glyph& g = f.glyphs.at(c);
            for (const Edge& e : g.edges) edges.push_back({x + e.x0 * unit, base + e.y0 * unit, x + e.x1 * unit, base + e.y1 * unit});
            x += g.advance * unit;
        }
        base += step;
    }
    FillEdges(edges, out.w, out.h, out.cover);
    return out;
}

void ArtLoad(const wchar_t* folder)
{
    static std::atomic<bool> asked{false};
    if (asked.exchange(true)) return;
    std::thread([dir = std::wstring(folder)] {
        try {
            int n = ReadFile(dir + L"\\pausePC.swf", {{kPicture, 1425, kArtFrame}, {kPicture, 1424, kArtGlow}, {kPicture, 57, kArtButton},
                                                     {kPicture, 61, kArtButtonLit}, {kFont, 145, kTitleFont}, {kFont, 8, kButtonFont}, {kFont, 4, kTextFont}});
            n += ReadFile(dir + L"\\ProgressBar.swf", {{kPicture, 19, kArtLoading}, {kPicture, 148, kArtPhoto}});
            // The player's own health and EVE bars: the two fillings, and the metal around them.
            n += ReadFile(dir + L"\\sharedlibrary.swf", {{kPicture, 1, kArtTubes, 924, 0, 1124, 44}, {kPicture, 49, kArtCase, 676, 468, 108, 584}});
            if (n == kArtCount + kArtFontCount) g_ready = true;
            else Log("overlay: only %d of the game's menu pieces found; plain screens instead", n);
        } catch (...) {
            Log("overlay: the game's menu pieces could not be read; plain screens instead");
        }
    }).detach();
}

bool ArtReady() { return g_ready; }
const ArtPicture& ArtGet(ArtId id) { return g_pictures[id]; }
