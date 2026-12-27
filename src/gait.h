// Which of a character's own animations is its walk, going by what they are called.
#pragma once
#include <cctype>
#include <cstring>
#include <string>

// How well a name fits; 0 is not at all.
inline int GaitScore(const char* name, bool angry, bool fast)
{
    std::string s;
    for (; *name; ++name) s += static_cast<char>(tolower(static_cast<unsigned char>(*name)));
    const auto has = [&](const char* w) { return s.find(w) != std::string::npos; };
    const bool walk = has("walk"), run = has("run");
    if (!walk && !run) return 0;
    for (const char* no : {"turn", "bwd", "back", "left", "right", "burn", "tired", "drag", "clang", "roll", "ceiling", "hopscotch", "march",
                           "comeon", "frompoint", "camera", "crouch", "stairs", "start", "stop", "end", "trunk", "drunk", "limp", "shock", "effect", "sound", "footstep"})
        if (has(no)) return 0;
    int n = 1;
    if (has("fwd") || has("forward")) n += 8;
    if (fast ? run : walk) n += 4;
    if (has(angry ? "agg" : "idle")) n += 2;
    if (!has("_b_") && !has("_c_") && !has("slow")) n += 1;
    return n;
}
constexpr float kRunsFrom = 210.0f;
inline float GaitRate(float speed) { const float r = speed / (speed > kRunsFrom ? 330.0f : 110.0f); return r < 0.6f ? 0.6f : r > 1.6f ? 1.6f : r; }
