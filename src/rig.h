#pragma once
// How the friend's body stands, walks, crouches, uses things, falls, lies, helps
// and gets up. Works out every bone from where the hips, feet and hands should
// be, so it needs none of the game's animations and looks the same in every
// level. Only arithmetic here, no game access, so it can be tested on its own.
//
// Everything is in the body's own space: x ahead, y to the right, z up, floor at 0.
#include "friendtag.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace rig {

constexpr float kPi = 3.14159265f;
struct V { float x = 0, y = 0, z = 0; };
struct Q { float x = 0, y = 0, z = 0, w = 1; };
inline V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V operator*(V a, float k) { return {a.x * k, a.y * k, a.z * k}; }
inline float Dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V Cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float Length(V a) { return std::sqrt(Dot(a, a)); }
inline V Unit(V a, V other = {1, 0, 0}) { float l = Length(a); return l > 1e-4f ? a * (1 / l) : other; }
inline V Mix(V a, V b, float t) { return a + (b - a) * t; }
inline float Mix(float a, float b, float t) { return a + (b - a) * t; }
inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float Smooth(float t) { t = Clamp(t, 0, 1); return t * t * (3 - 2 * t); }
// Up to 1 between a and b, down again between c and d.
inline float Bump(float t, float a, float b, float c, float d) { return Smooth((t - a) / (b - a)) * (1 - Smooth((t - c) / (d - c))); }

inline Q operator*(Q a, Q b)
{
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Q Back(Q q) { return {-q.x, -q.y, -q.z, q.w}; }
inline V Turn(Q q, V v) { V u = {q.x, q.y, q.z}, t = Cross(u, v) * 2; return v + t * q.w + Cross(u, t); }
inline Q About(V axis, float degrees) { float h = degrees * kPi / 360, s = std::sin(h); return {axis.x * s, axis.y * s, axis.z * s, std::cos(h)}; }
// First tipped to the right, then leant forward, then turned to the right.
inline Q Bend(float lean, float side, float turn) { return About({0, 0, 1}, turn) * About({0, 1, 0}, lean) * About({1, 0, 0}, -side); }
// The rotation whose x runs along `x` and whose y is as near `y` as it can be.
inline Q Facing(V x, V y)
{
    x = Unit(x);
    y = y - x * Dot(x, y);
    if (Length(y) < 1e-3f) y = std::fabs(x.z) < 0.9f ? Cross({0, 0, 1}, x) : V{0, 1, 0} - x * x.y;
    y = Unit(y);
    V z = Cross(x, y);
    float t = x.x + y.y + z.z;
    Q q;
    if (t > 0) { float s = std::sqrt(t + 1) * 2; q = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, s / 4}; }
    else if (x.x > y.y && x.x > z.z) { float s = std::sqrt(1 + x.x - y.y - z.z) * 2; q = {s / 4, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s}; }
    else if (y.y > z.z) { float s = std::sqrt(1 + y.y - x.x - z.z) * 2; q = {(y.x + x.y) / s, s / 4, (z.y + y.z) / s, (z.x - x.z) / s}; }
    else { float s = std::sqrt(1 + z.z - x.x - y.y) * 2; q = {(z.x + x.z) / s, (z.y + y.z) / s, s / 4, (x.y - y.x) / s}; }
    return q;
}

// ---- a pose ----------------------------------------------------------------

struct Leg {
    V ankle;            // 8.8 above the floor when the foot is flat
    float turn = 0;     // toes to the right
    float heel = 0;     // heel up, toes staying down; negative: toes up
    V knee = {1, 0, 0}; // which way the knee points
};
struct Arm {
    V wrist;
    V elbow = {-0.3f, 0, -1};  // which way the elbow points
    V fingers = {1, 0, 0};     // which way the hand points
    V thumb = {0, 0, 1};       // which way its thumb side faces
    float curl = 30;           // each finger joint, degrees
};
// All floats, so two poses can be mixed number by number. [0] left, [1] right.
struct Pose {
    V hips = {0, 0, 94.8f};
    float lean = 0, side = 0, turn = 0;                 // of the hips
    float chestLean = 0, chestSide = 0, chestTurn = 0;  // of the chest, on top of the hips
    float headLean = 0, headSide = 0, headTurn = 0;     // of the head, on top of the chest
    Leg leg[2];
    Arm arm[2];
};
inline Pose Mix(const Pose& a, const Pose& b, float t)
{
    Pose out;
    constexpr int n = sizeof(Pose) / sizeof(float);
    float x[n], y[n];
    memcpy(x, &a, sizeof a), memcpy(y, &b, sizeof b);
    for (int i = 0; i < n; ++i) x[i] += (y[i] - x[i]) * t;
    memcpy(&out, x, sizeof out);
    return out;
}

inline Q HipsTurn(const Pose& p) { return Bend(p.lean, p.side, p.turn); }
inline Q ChestTurn(const Pose& p) { return HipsTurn(p) * Bend(p.chestLean, p.chestSide, p.chestTurn); }
// Where the middle between the shoulders is.
inline V Shoulders(const Pose& p)
{
    Q h = HipsTurn(p), half = h * Bend(p.chestLean / 2, p.chestSide / 2, p.chestTurn / 2);
    return p.hips + Turn(h, {0, 0, 15}) + Turn(half, {0, 0, 14}) + Turn(ChestTurn(p), {-2, 0, 13.5f});
}

// ---- the skeleton ----------------------------------------------------------

struct Bone { V at; float pad = 0; Q turn; float scale[4] = {1, 1, 1, 1}; };  // as the engine keeps them, each relative to its parent
static_assert(sizeof(Bone) == 48, "the engine's bone");

class Skeleton {
public:
    static constexpr int kMost = 128;
    int count = 0;

    // `name(i)` gives each bone's name. False if this is not a body it knows.
    template <class Name> bool Bind(int n, const int16_t* parents, const Bone* rest, Name name)
    {
        count = 0;
        if (n < 40 || n > kMost) return false;
        for (int i = 0; i < n; ++i) {
            if (parents[i] >= i) return false;
            parent_[i] = parents[i];
            rest_[i] = rest[i];
            Place(i, rest[i], model_);
        }
        static const char* const kNames[] = {
            "Bip01", "Bip01_Pelvis", "Bip01_Spine", "Bip01_Spine1", "Bip01_Spine2", "Bip01_Neck", "Bip01_Head",
            "Bip01_L_Clavicle", "Bip01_L_UpperArm", "Bip01_L_Forearm", "Bip01_L_Hand", "Bip01_L_Thigh", "Bip01_L_Calf", "Bip01_L_Foot", "Bip01_L_Toe0",
            "Bip01_R_Clavicle", "Bip01_R_UpperArm", "Bip01_R_Forearm", "Bip01_R_Hand", "Bip01_R_Thigh", "Bip01_R_Calf", "Bip01_R_Foot", "Bip01_R_Toe0",
            "Bip01_LUpArmTwist", "Bip01_L_ForeTwist", "Bip01_L_ForeTwist1", "Bip01_LThighTwist",
            "Bip01_RUpArmTwist", "Bip01_R_ForeTwist", "Bip01_R_ForeTwist1", "Bip01_RThighTwist"};
        static_assert(sizeof kNames / sizeof kNames[0] == kKnown, "one name for each");
        for (int k = 0; k < kKnown; ++k) {
            at_[k] = -1;
            for (int i = 0; i < n && at_[k] < 0; ++i) if (_stricmp(name(i), kNames[k]) == 0) at_[k] = i;
            if (at_[k] < 0 && k < kTwists && k != kHead) return false;
        }
        for (int i = 0; i < n; ++i) {  // finger joints, but not the thumb
            const char* s = name(i);
            finger_[i] = strstr(s, "_Finger") ? (strstr(s, "_L_") ? 1 : 2) * (strstr(s, "Finger0") ? -1 : 1) : 0;
        }
        for (int s = 0; s < 2; ++s) {
            int b = s * kSide;
            upper_[s] = Length(model_[at_[kLForearm + b]].at - model_[at_[kLUpperArm + b]].at);
            fore_[s] = Length(model_[at_[kLHand + b]].at - model_[at_[kLForearm + b]].at);
            thigh_[s] = Length(model_[at_[kLCalf + b]].at - model_[at_[kLThigh + b]].at);
            calf_[s] = Length(model_[at_[kLFoot + b]].at - model_[at_[kLCalf + b]].at);
        }
        // The diving suit has no head of its own, and is far larger than a man.
        suit_ = at_[kHead] < 0;
        // Its place for a gun is turned to suit its own; weapons here lie as the man's hand has them.
        for (int i = 0; i < n && suit_; ++i) if (_stricmp(name(i), "Dummy_GunParent") == 0) rest_[i].turn = Q{};
        count = n;
        return true;
    }
    bool InSuit() const { return suit_; }

    // Fills in every bone for this pose. `where`, if given, gets each bone in body space.
    void Solve(const Pose& man, Bone* out, Bone* where = nullptr) const
    {
        if (!count) return;
        Pose p = man;
        if (suit_) Grow(p);
        Bone m[kMost];
        Q set[kMost];
        bool has[kMost] = {};
        auto put = [&](int known, Q turn) { int i = at_[known]; if (i >= 0) set[i] = turn, has[i] = true; };
        auto from = [&](int known, Q change) { if (at_[known] >= 0) put(known, change * model_[at_[known]].turn); };  // turned this much from rest

        Q hips = HipsTurn(p), chest = ChestTurn(p);
        from(kRoot, hips);
        from(kPelvis, hips);
        from(kSpine, hips * Bend(p.chestLean * 0.25f, p.chestSide * 0.25f, p.chestTurn * 0.25f));
        from(kSpine1, hips * Bend(p.chestLean * 0.6f, p.chestSide * 0.6f, p.chestTurn * 0.6f));
        from(kSpine2, chest);
        const float bend = suit_ ? 0.7f : 0.4f;
        from(kNeck, chest * Bend(p.headLean * bend, p.headSide * bend, p.headTurn * bend));
        from(kHead, chest * Bend(p.headLean, p.headSide, p.headTurn));

        // down the back first: the shoulders and hips are where the limbs start
        auto run = [&](int upTo) {
            for (int i = 0; i <= upTo; ++i) {
                Bone b = rest_[i];
                if (i == at_[kRoot]) b.at = p.hips;
                Place(i, b, m);
                if (has[i]) m[i].turn = set[i];
            }
        };
        for (int s = 0; s < 2; ++s) from(kLClavicle + s * kSide, chest);
        run(count - 1);
        if (suit_) Reach(man, chest, (m[at_[kLUpperArm]].at + m[at_[kLUpperArm + kSide]].at) * 0.5f, p);

        for (int s = 0; s < 2; ++s) {
            const int b = s * kSide;
            const float outward = s ? 1.0f : -1.0f;
            // The collarbone follows the arm a little when it reaches up or ahead.
            {
                V joint = m[at_[kLUpperArm + b]].at, base = m[at_[kLClavicle + b]].at;
                V rest = Turn(chest, {-0.05f, 0.35f * outward, -0.94f}), want = Unit(p.arm[s].wrist - joint);
                float off = std::acos(Clamp(Dot(rest, want), -1, 1)) * 180 / kPi;
                Q lift = About(Unit(Cross(rest, want)), Clamp((off - 35) * 0.16f, 0, 16));
                put(kLClavicle + b, lift * m[at_[kLClavicle + b]].turn);
                m[at_[kLUpperArm + b]].at = base + Turn(lift, joint - base);
            }
            const Arm& a = p.arm[s];
            Q upper, fore;
            Bent(m[at_[kLUpperArm + b]].at, a.wrist, a.elbow, upper_[s], fore_[s], upper, fore);
            put(kLUpperArm + b, upper);
            put(kLForearm + b, fore);
            // Fingers along x; the thumb is on the z side of a right hand and the other side of a left.
            V thumb = a.thumb * outward;
            Q hand = Facing(a.fingers, Cross(thumb, Unit(a.fingers)));
            put(kLHand + b, hand);
            Follow(kLUpArmTwist + s * kTwin, kLUpperArm + b, upper, put);
            // The skin of the forearm turns with the hand, more so near the wrist.
            Q rest = Back(rest_[at_[kLHand + b]].turn);
            Q local = Back(fore) * hand * rest;
            float roll = 2 * std::atan2(local.x, local.w) * 180 / kPi;
            roll = roll > 180 ? roll - 360 : roll < -180 ? roll + 360 : roll;
            Q twin = fore * About({1, 0, 0}, roll * 0.3f), twin1 = fore * About({1, 0, 0}, roll * 0.7f);
            put(kLForeTwist + s * kTwin, twin);
            put(kLForeTwist1 + s * kTwin, twin1);

            const Leg& l = p.leg[s];
            Q thigh, calf;
            Bent(m[at_[kLThigh + b]].at, l.ankle, l.knee, thigh_[s], calf_[s], thigh, calf);
            put(kLThigh + b, thigh);
            put(kLCalf + b, calf);
            Follow(kLThighTwist + s * kTwin, kLThigh + b, thigh, put);
            Q flat = Bend(0, 0, l.turn), foot = flat * About({0, 1, 0}, l.heel);
            from(kLFoot + b, foot);
            from(kLToe + b, l.heel > 0 ? flat * About({0, 1, 0}, l.heel * 0.25f) : foot);
        }
        for (int i = 0; i < count; ++i) {
            Bone b = rest_[i];
            if (int f = finger_[i]) {
                const Arm& a = p.arm[(f < 0 ? -f : f) - 1];
                b.turn = b.turn * (f > 0 ? About({0, 0, 1}, -a.curl) : About({0, 0, 1}, -a.curl * 0.35f));
            }
            if (i == at_[kRoot]) b.at = p.hips;
            // the thigh's skin hangs from the back, but belongs at the hip
            for (int s = 0; s < 2; ++s)
                if (i == at_[kLThighTwist + s * kTwin])
                    b.at = Turn(Back(m[parent_[i]].turn), m[at_[kPelvis]].at + Turn(m[at_[kPelvis]].turn, rest_[at_[kLThigh + s * kSide]].at) - m[parent_[i]].at);
            Place(i, b, m);
            if (has[i]) {
                m[i].turn = set[i];
                b.turn = parent_[i] >= 0 ? Back(m[parent_[i]].turn) * set[i] : set[i];
            }
            out[i] = b;
        }
        if (where) memcpy(where, m, sizeof(Bone) * count);
    }

    int Find(const char* what) const { return !strcmp(what, "head") ? at_[suit_ ? kNeck : kHead] : !strcmp(what, "lhand") ? at_[kLHand] : !strcmp(what, "rhand") ? at_[kLHand + kSide]
        : !strcmp(what, "lfoot") ? at_[kLFoot] : !strcmp(what, "rfoot") ? at_[kLFoot + kSide] : at_[kPelvis]; }
    int Parent(int i) const { return parent_[i]; }

private:
    enum { kRoot, kPelvis, kSpine, kSpine1, kSpine2, kNeck, kHead, kLClavicle, kLUpperArm, kLForearm, kLHand, kLThigh, kLCalf, kLFoot, kLToe,
           kTwists = 23, kLUpArmTwist = 23, kLForeTwist, kLForeTwist1, kLThighTwist, kKnown = 31 };
    static constexpr int kSide = 8, kTwin = 4;  // from a left bone to its right one

    // Poses are made for a man's body. These fit one to the suit: shorter legs set
    // wide apart in tall boots, a thick body, shoulders far out and long arms.
    void Grow(Pose& p) const
    {
        const float ankle = model_[at_[kLFoot]].at.z, hips = model_[at_[kRoot]].at.z;
        const V toe = model_[at_[kLToe]].at - model_[at_[kLFoot]].at;
        const float low = 1 - Smooth((p.hips.z - 20) / 45);  // 1 when lying
        p.hips.z = ankle + (p.hips.z - 8.8f) * (hips - ankle) / 86 + 13 * low;
        for (int s = 0; s < 2; ++s) {
            Leg& l = p.leg[s];
            float h = std::fmax(l.heel, 0.0f) * kPi / 180;
            // the toes stay where a man's would be; a man's are 14 ahead of the ankle and 8.3 below it
            V more = {(14 - toe.x) * std::cos(h) - (8.3f + toe.z) * std::sin(h), (s ? 1.0f : -1.0f) * 16, (toe.x - 14) * std::sin(h) - (toe.z + 8.3f) * std::cos(h)};
            l.ankle = l.ankle + Turn(Bend(0, 0, l.turn), {more.x, 0, more.z}) + V{0, more.y, 0};
        }
        // Its legs are shorter for the same stride, so it walks lower, knees bent.
        const float side = model_[at_[kLThigh + kSide]].at.y, joint = model_[at_[kLThigh]].at.z - hips;
        float reach = p.hips.z;
        for (int s = 0; s < 2; ++s) {
            const V to = p.leg[s].ankle - V{p.hips.x, p.hips.y + (s ? side : -side), 0};
            const float leg = 0.99f * (thigh_[s] + calf_[s]), flat = to.x * to.x + to.y * to.y;
            reach = std::fmin(reach, to.z - joint + std::sqrt(std::fmax(leg * leg - flat, 0.0f)));
        }
        p.hips.z = std::fmax(reach, p.hips.z - 16 * (1 - low));
    }
    void Reach(const Pose& man, Q chest, V shoulders, Pose& p) const
    {
        const V from = Shoulders(man);
        V hand[2] = {man.arm[0].wrist - from, man.arm[1].wrist - from}, both = (hand[0] + hand[1]) * 0.5f;
        // Hands that work together keep their distance; hands apart go out with the shoulders.
        const float apart = Smooth((Length(hand[1] - hand[0]) - 30) / 14), wide = Mix(1.0f, 2.3f, apart);
        V at = shoulders + both * 1.45f + Turn(chest, {6, 0, 0});
        // Down at a friend on the floor no further than the man's: the gloves would fill that friend's view.
        const V own = from + both;
        at.x = Mix(at.x, std::fmin(at.x, own.x - 6), Clamp((60 - own.z) / 25, 0, 1));
        for (int s = 0; s < 2; ++s) {
            p.arm[s].wrist = at + (hand[s] - both) * wide;
            p.arm[s].wrist.z = std::fmax(p.arm[s].wrist.z, 15.0f);
        }
    }

    void Place(int i, const Bone& b, Bone* m) const
    {
        m[i] = b;
        if (parent_[i] < 0) return;
        const Bone& up = m[parent_[i]];
        m[i].at = up.at + Turn(up.turn, b.at);
        m[i].turn = up.turn * b.turn;
    }
    // The bones that only carry skin keep their place beside the one they go with.
    template <class Put> void Follow(int twin, int main, Q now, Put& put) const
    {
        if (at_[twin] >= 0) put(twin, now * (Back(model_[at_[main]].turn) * model_[at_[twin]].turn));
    }
    // Two bones from `a` towards `b`, bending at `pole`. Both bones run along x and bend towards y.
    static void Bent(V a, V b, V pole, float upper, float fore, Q& first, Q& second)
    {
        V way = b - a;
        float d = Clamp(Length(way), std::fabs(upper - fore) + 4, (upper + fore) * 0.998f);
        way = Unit(way, {0, 0, -1});
        V side = pole - way * Dot(pole, way);
        side = Length(side) > 1e-3f ? Unit(side) : Unit(Cross(way, {0, 1, 0}), {1, 0, 0});
        float along = (upper * upper - fore * fore + d * d) / (2 * d), off = std::sqrt(std::fmax(0.0f, upper * upper - along * along));
        V joint = way * along + side * off;
        first = Facing(joint, side * -1);
        second = Facing(way * d - joint, side * -1);
    }

    bool suit_ = false;
    int parent_[kMost] = {}, at_[kKnown] = {}, finger_[kMost] = {};
    Bone rest_[kMost], model_[kMost];
    float upper_[2] = {}, fore_[2] = {}, thigh_[2] = {}, calf_[2] = {};
};

}  // namespace rig
