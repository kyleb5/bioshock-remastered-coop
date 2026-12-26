#pragma once
// The one ordinary man every level has is painted as a dead one: wounds, bare
// teeth, white eyes. This gives him a living face, painted from his own skin and
// hair as they lie in the player's own game. Only arithmetic here.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace face {

// The part of the 2048 wide picture that holds the head. Lines up with whole
// 4x4 blocks down to the sixth size.
constexpr int kFull = 2048, kLeft = 896, kWide = 1152, kHigh = 768, kSizes = 6;
enum Kind { kColour, kBumps, kShine, kKinds };

struct Dot { float c[3]; };
inline Dot Mix(Dot a, Dot b, float t) { for (int i = 0; i < 3; ++i) a.c[i] += (b.c[i] - a.c[i]) * t; return a; }
inline float Smooth(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return t * t * (3 - 2 * t); }
inline float Light(const Dot& d) { return d.c[0] * 0.3f + d.c[1] * 0.59f + d.c[2] * 0.11f; }

inline void Unpack565(uint16_t v, Dot& d) { d = {{(v >> 11) * 255 / 31.0f, (v >> 5 & 63) * 255 / 63.0f, (v & 31) * 255 / 31.0f}}; }
inline uint16_t Pack565(const Dot& d)
{
    auto q = [](float v, int most) { int i = static_cast<int>(v * most / 255 + 0.5f); return i < 0 ? 0 : i > most ? most : i; };
    return static_cast<uint16_t>(q(d.c[0], 31) << 11 | q(d.c[1], 63) << 5 | q(d.c[2], 31));
}
inline void Palette(uint16_t a, uint16_t b, Dot p[4])
{
    Unpack565(a, p[0]), Unpack565(b, p[1]);
    p[2] = Mix(p[0], p[1], a > b ? 1 / 3.0f : 0.5f);
    p[3] = a > b ? Mix(p[0], p[1], 2 / 3.0f) : Dot{};
}
// One block of 4x4 dots (BC1), `row` dots from one line to the next.
inline void Read(const uint8_t* block, Dot* out, int row)
{
    uint16_t e[2];
    uint32_t bits;
    memcpy(e, block, 4), memcpy(&bits, block + 4, 4);
    Dot p[4];
    Palette(e[0], e[1], p);
    for (int i = 0; i < 16; ++i) out[i / 4 * row + i % 4] = p[bits >> i * 2 & 3];
}
inline void Write(const Dot* in, int row, uint8_t* block)
{
    // the ends are the darkest and the brightest along the way the dots differ most
    Dot mean = {}, lo = {{255, 255, 255}}, hi = {};
    for (int i = 0; i < 16; ++i)
        for (int k = 0; k < 3; ++k) {
            float v = in[i / 4 * row + i % 4].c[k];
            mean.c[k] += v / 16, lo.c[k] = std::fmin(lo.c[k], v), hi.c[k] = std::fmax(hi.c[k], v);
        }
    float way[3] = {hi.c[0] - lo.c[0], hi.c[1] - lo.c[1], hi.c[2] - lo.c[2]}, len = 0;
    for (int turn = 0; turn < 4; ++turn) {
        float next[3] = {};
        for (int i = 0; i < 16; ++i) {
            const Dot& d = in[i / 4 * row + i % 4];
            float along = 0;
            for (int k = 0; k < 3; ++k) along += (d.c[k] - mean.c[k]) * way[k];
            for (int k = 0; k < 3; ++k) next[k] += (d.c[k] - mean.c[k]) * along;
        }
        len = std::sqrt(next[0] * next[0] + next[1] * next[1] + next[2] * next[2]);
        if (len < 1e-3f) break;
        for (int k = 0; k < 3; ++k) way[k] = next[k] / len;
    }
    float from = 0, to = 0;
    if (len >= 1e-3f)
        for (int i = 0; i < 16; ++i) {
            float along = 0;
            for (int k = 0; k < 3; ++k) along += (in[i / 4 * row + i % 4].c[k] - mean.c[k]) * way[k];
            from = std::fmin(from, along), to = std::fmax(to, along);
        }
    Dot a, b, p[4];
    for (int k = 0; k < 3; ++k) a.c[k] = mean.c[k] + way[k] * to * 0.94f, b.c[k] = mean.c[k] + way[k] * from * 0.94f;
    uint16_t e[2] = {Pack565(a), Pack565(b)};
    if (e[0] < e[1]) { uint16_t t = e[0]; e[0] = e[1], e[1] = t; }
    uint32_t bits = 0;
    if (e[0] != e[1]) {
        Palette(e[0], e[1], p);
        for (int i = 0; i < 16; ++i) {
            float best = 1e9f;
            int which = 0;
            for (int j = 0; j < 4; ++j) {
                float away = 0;
                for (int k = 0; k < 3; ++k) { float d = in[i / 4 * row + i % 4].c[k] - p[j].c[k]; away += d * d; }
                if (away < best) best = away, which = j;
            }
            bits |= static_cast<uint32_t>(which) << i * 2;
        }
    }
    memcpy(block, e, 4), memcpy(block + 4, &bits, 4);
}

class Painter {
public:
    // `at(x, y)` in the picture's full size, measured from the left edge of the head's part.
    std::vector<Dot> now, was;

    void Paint(Kind kind)
    {
        was = now;
        if (kind == kColour) Calm();
        const std::vector<Dot> skin = now;
        // Whole skin over the wounds: the brow, the nose, both sides of the mouth.
        Clone(skin, 586, 124, 704, 118, 62, 34, 0.6f, 1);
        Clone(skin, 627, 268, 754, 330, 62, 62, 0.5f, kind == kColour ? 0.95f : 1);
        Clone(skin, 534, 330, 504, 250, 70, 60, 0.6f, 1);
        Clone(skin, 724, 330, 764, 300, 60, 60, 0.6f, 1);
        if (kind == kColour) Eyes();
        Beard(kind);
        if (kind == kColour) Hair();
    }

private:
    Dot& At(int x, int y) { return now[static_cast<size_t>(y) * kWide + x]; }
    static const Dot& Of(const std::vector<Dot>& p, float x, float y)
    {
        int i = static_cast<int>(x), j = static_cast<int>(y);
        i = i < 0 ? 0 : i >= kWide ? kWide - 1 : i, j = j < 0 ? 0 : j >= kHigh ? kHigh - 1 : j;
        return p[static_cast<size_t>(j) * kWide + i];
    }
    // 1 in the middle of an oval, falling to 0 at its edge over `soft` of the way.
    static float Oval(float x, float y, float cx, float cy, float rx, float ry, float soft)
    {
        float u = (x - cx) / rx, v = (y - cy) / ry;
        return Smooth((1 - std::sqrt(u * u + v * v)) / soft);
    }
    template <class Do> void Over(float cx, float cy, float rx, float ry, float soft, Do act)
    {
        for (int y = static_cast<int>(cy - ry); y <= cy + ry; ++y)
            for (int x = static_cast<int>(cx - rx); x <= cx + rx; ++x) {
                if (x < 0 || y < 0 || x >= kWide || y >= kHigh) continue;
                float m = Oval(static_cast<float>(x), static_cast<float>(y), cx, cy, rx, ry, soft);
                if (m > 0) act(At(x, y), m, x, y);
            }
    }
    // No redder than skin.
    void Calm()
    {
        Over(629, 270, 230, 260, 0.35f, [](Dot& d, float m, int, int) {
            float l = std::fmax(Light(d), 18.0f);
            d = Mix(d, {{l * 1.32f, l * 0.94f, l * 0.72f}}, m * 0.85f);
        });
    }
    void Clone(const std::vector<Dot>& from, float cx, float cy, float fx, float fy, float rx, float ry, float soft, float gain)
    {
        Over(cx, cy, rx, ry, soft, [&](Dot& d, float m, int x, int y) {
            Dot s = Of(from, x - cx + fx, y - cy + fy);
            for (float& v : s.c) v *= gain;
            d = Mix(d, s, m);
        });
    }
    void Shade(float cx, float cy, float rx, float ry, float soft, float by, Dot to = {})
    {
        Over(cx, cy, rx, ry, soft, [&](Dot& d, float m, int, int) { d = Mix(d, to, m * by); });
    }
    void Eyes()
    {
        Shade(609, 282, 10, 6, 0.8f, 0.45f), Shade(647, 282, 10, 6, 0.8f, 0.45f);  // under the nose
        Shade(628, 292, 34, 10, 0.9f, 0.18f);
        for (int i = 0; i < 2; ++i) {
            float x = i ? 703.0f : 551.0f, y = i ? 214.0f : 213.0f;
            Shade(x, y, 34, 10, 0.6f, 0.3f);
            Shade(x, y, 10, 10, 0.35f, 1, {{46, 34, 26}});
            Shade(x, y, 4.5f, 4.5f, 0.4f, 1, {{6, 6, 6}});
            Shade(x - 3, y - 4, 2.2f, 2.2f, 0.6f, 0.6f, {{150, 150, 140}});
        }
    }
    // Beard and moustache out of the hair beside the ears, each half from its own side.
    void Beard(Kind kind)
    {
        for (int y = 300; y < 540; ++y)
            for (int x = 460; x < 800; ++x) {
                float dx = x - 629.0f, side = std::fabs(dx), wave = 6 * std::sin(x * 0.35f) + 4 * std::sin(x * 0.83f + y * 0.2f);
                float jaw = Smooth((1 - std::sqrt(dx / 152 * (dx / 152) + (y - 405 + wave * 0.4f) / 118 * ((y - 405 + wave * 0.4f) / 118))) / 0.22f);
                float top = Smooth((y - (314 + side * 0.22f - wave * 0.5f)) / 16);
                float m = jaw * top;
                if (m <= 0) continue;
                float down = 190 + (y - 310) * 1.05f;
                Dot l = Of(was, 254 - side * 0.55f, down), r = Of(was, 984 + side * 0.55f, down);
                Dot h = Mix(l, r, Smooth((dx + wave * 2.5f) / 36 + 0.5f));  // no parting in the middle
                if (kind == kColour) {
                    float lip = 1 - 0.55f * Oval(static_cast<float>(x), static_cast<float>(y), 629, 372, 56, 6, 0.9f);
                    float l2 = Light(h) * lip;
                    h = {{l2 * 0.95f, l2 * 0.70f, l2 * 0.50f}};
                }
                At(x, y) = Mix(At(x, y), h, m);
            }
    }
    // Grey to brown, wherever there is hair and not skin.
    void Hair()
    {
        for (int y = 20; y < 560; ++y)
            for (int x = 90; x < kWide; ++x) {
                Dot& d = At(x, y);
                float l = Light(d), grey = Smooth((d.c[2] * 1.18f - d.c[0] + 5) / 14) * Smooth((l - 8) / 10) * Smooth((520 - y) / 60.0f);
                if (grey > 0) d = Mix(d, {{l * 0.95f, l * 0.70f, l * 0.50f}}, grey);
            }
    }
};

// Paints one of the man's pictures. `sizes[k]` are the blocks of the head's part
// at 1/2^k of the full size, line by line; `first` is the size sizes[0] is in.
inline void Paint(Kind kind, std::vector<uint8_t>* sizes, int first, int count)
{
    const int w0 = kWide >> first, h0 = kHigh >> first, big = 1 << first;
    Painter p;
    std::vector<Dot> little(static_cast<size_t>(w0) * h0);
    for (int y = 0; y < h0; y += 4) for (int x = 0; x < w0; x += 4) Read(&sizes[0][(static_cast<size_t>(y) / 4 * (w0 / 4) + x / 4) * 8], &little[static_cast<size_t>(y) * w0 + x], w0);
    p.now.resize(static_cast<size_t>(kWide) * kHigh);
    for (int y = 0; y < kHigh; ++y) for (int x = 0; x < kWide; ++x) p.now[static_cast<size_t>(y) * kWide + x] = little[static_cast<size_t>(y / big) * w0 + x / big];
    p.Paint(kind);
    std::vector<Dot> now = p.now;
    std::vector<uint8_t> hit(now.size());
    for (size_t i = 0; i < now.size(); ++i) hit[i] = memcmp(&now[i], &p.was[i], sizeof(Dot)) != 0;
    int w = kWide, h = kHigh;
    for (int size = 0; size < first + count; ++size) {
        if (size) {  // half as large
            for (int y = 0; y < h / 2; ++y)
                for (int x = 0; x < w / 2; ++x) {
                    Dot sum = {};
                    uint8_t any = 0;
                    for (int k = 0; k < 4; ++k) {
                        size_t i = static_cast<size_t>(y * 2 + k / 2) * w + x * 2 + k % 2;
                        for (int c = 0; c < 3; ++c) sum.c[c] += now[i].c[c] / 4;
                        any |= hit[i];
                    }
                    now[static_cast<size_t>(y) * (w / 2) + x] = sum, hit[static_cast<size_t>(y) * (w / 2) + x] = any;
                }
            w /= 2, h /= 2;
        }
        if (size < first) continue;
        for (int y = 0; y < h; y += 4)
            for (int x = 0; x < w; x += 4) {
                bool any = false;
                for (int k = 0; k < 16 && !any; ++k) any = hit[static_cast<size_t>(y + k / 4) * w + x + k % 4] != 0;
                if (any) Write(&now[static_cast<size_t>(y) * w + x], w, &sizes[size - first][(static_cast<size_t>(y) / 4 * (w / 4) + x / 4) * 8]);
            }
    }
}

}  // namespace face
