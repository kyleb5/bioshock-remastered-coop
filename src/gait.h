// Which of a character's own animations is its walk, going by what they are called.
#pragma once
#include <cctype>
#include <cstring>
#include <string>
#include <utility>

enum Heading { kForward, kBackward, kLeftward, kRightward, kHeadings };

// Which way it goes, seen from the way it faces. `off`: how far the one is turned from
// the other, clockwise, in the game's 65536ths. It keeps to the side it had near the edges.
inline Heading HeadingOf(int16_t off, Heading had)
{
    const int slack = 2700, a = off < 0 ? -static_cast<int>(off) : off;  // 15 degrees
    const auto fits = [&](Heading s, int more) {
        if (s == kForward) return a <= 8192 + more;
        if (s == kBackward) return a >= 24576 - more;
        return (s == kRightward) == (off > 0) && a >= 8192 - more && a <= 24576 + more;
    };
    if (fits(had, slack)) return had;
    for (Heading s : {kForward, kBackward, kLeftward, kRightward}) if (fits(s, 0)) return s;
    return kForward;
}

// What the walks of those with this weapon begin with; "" if there is no telling.
inline const char* GaitOf(const char* kind)
{
    for (const auto& k : {std::make_pair("Pistol", "pi_"), std::make_pair("MachineGun", "smg_"), std::make_pair("SMG", "smg_"), std::make_pair("Grenadier", "gr_"),
                          std::make_pair("Melee", "me_")})
        if (std::strstr(kind, k.first)) return k.second;
    return "";
}

// How well a name fits; 0 is not at all.
inline int GaitScore(const char* name, bool angry, bool fast, Heading side = kForward, const char* begins = "")
{
    std::string s;
    for (; *name; ++name) s += static_cast<char>(tolower(static_cast<unsigned char>(*name)));
    const auto has = [&](const char* w) { return s.find(w) != std::string::npos; };
    const bool walk = has("walk"), run = has("run");
    if (!walk && !run) return 0;
    for (const char* no : {"turn", "burn", "tired", "drag", "clang", "roll", "ceiling", "hopscotch", "march",
                           "comeon", "frompoint", "camera", "crouch", "stairs", "start", "stop", "end", "trunk", "drunk", "limp", "shock", "effect", "sound", "footstep"})
        if (has(no)) return 0;
    const bool ways[kHeadings] = {false, has("bwd") || has("back"), has("left"), has("right")};
    if (ways[1] + ways[2] + ways[3] != (side != kForward) || (side != kForward && !ways[side])) return 0;
    int n = 1;
    if (*begins && s.compare(0, std::strlen(begins), begins) == 0) n += 3;
    if (has("fwd") || has("forward")) n += 8;
    if (fast ? run : walk) n += 4;
    if (has(angry ? "agg" : "idle")) n += 2;
    if (!has("_b_") && !has("_c_") && !has("slow")) n += 1;
    return n;
}
constexpr float kRunsFrom = 210.0f;
inline float GaitRate(float speed, bool fast)
{
    // A run is held through small speed dips to avoid switching clips every frame.
    const float r = speed / (fast ? 330.0f : 110.0f);
    return r < 0.6f ? 0.6f : r > 1.6f ? 1.6f : r;
}
