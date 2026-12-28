#pragma once
// What the friend's body does, moment by moment: turns what the other player's
// game says about them into a pose for rig.h.
#include "downed.h"
#include "rig.h"

namespace rig {

struct Seen {
    float ahead = 0, right = 0;  // how fast they move, in their own directions, units a second
    float yaw = 0, pitch = 0;    // where they look, degrees; up is positive
    bool crouched = false, inAir = false;
    uint8_t weapon = 0, action = 0, count = 0, life = 0;
};

class Motion {
public:
    // What the hand should hold instead of the weapon.
    enum Prop { TheWeapon, Nothing, EveHypo, FirstAid };
    Prop prop = TheWeapon;

    Pose Step(float seconds, const Seen& s)
    {
        clock_ += seconds;
        Ease(crouch_, s.crouched ? 1.0f : 0.0f, 9, seconds);
        Ease(air_, s.inAir ? 1.0f : 0.0f, s.inAir ? 12.0f : 9.0f, seconds);
        Ease(pitch_, Clamp(s.pitch, -80, 80), 14, seconds);
        Ease(ahead_, s.ahead, 10, seconds);
        Ease(right_, s.right, 10, seconds);
        Acting(seconds, s);
        needle_ = s.weapon == kNeedle ? needle_ + seconds : 0;
        Pose p = OnFeet(seconds, s);

        // Down, helping, and the ways in and out of both.
        bool down = LifeDown(s.life), helping = s.life == kLifeHelping;
        if (first_) down_ = down, first_ = false, since_ = down ? 100.0f : 0.0f, gettingUp_ = false;
        if (down != down_) {
            down_ = down;
            since_ = 0;
            before_ = shown_;
            gettingUp_ = !down;
        }
        since_ += seconds;
        Ease(helped_, down && s.life > 100 ? Clamp((s.life - 100) / 90.0f, 0.15f, 1) : 0, 5, seconds);
        Ease(help_, helping ? 1.0f : 0.0f, helping ? 6.0f : 7.0f, seconds);
        if (help_ > 0.002f) p = Mix(p, Helping(s), Smooth(help_));
        if (down_) p = Falling(since_, Lying());
        else if (gettingUp_) p = GettingUp(since_, p);
        prop = down_ && since_ < 0.5f ? TheWeapon : down_ || (gettingUp_ && since_ < 0.9f) || help_ > 0.35f ? Nothing
             : doing_ == kEveHypo && done_ > 0.18f && done_ < 1.45f ? EveHypo : doing_ == kHeal && done_ > 0.18f && done_ < 1.45f ? FirstAid : TheWeapon;
        return shown_ = p;
    }

    void Forget() { *this = Motion(); }
    static constexpr float kFall = 0.95f, kUp = 1.25f;

private:
    static void Ease(float& v, float to, float rate, float seconds) { v += (to - v) * (1 - std::exp(-rate * seconds)); }

    // ---- on their feet

    // One foot of someone moving. `t` runs 0..1 over two steps; on the floor for the first `stays` of it.
    struct Step1 { float along, up, heel; };
    static Step1 Foot(float t, float stays, float reach, float lift, float roll)
    {
        t -= std::floor(t);
        if (t < stays) {  // carried back by the floor: heel first, then flat, then up on the toes
            float u = t / stays, heel = u < 0.16f ? -roll * 0.35f * (1 - u / 0.16f) : u > 0.55f ? roll * Smooth((u - 0.55f) / 0.45f) : 0;
            return {reach * (1 - 2 * u), 0, heel};
        }
        float u = (t - stays) / (1 - stays);
        float way = Smooth(u) * 0.75f + u * 0.25f;
        return {reach * (2 * way - 1), lift * std::sin(kPi * std::pow(u, 0.8f)), Mix(roll * (1 + 0.35f * std::sin(kPi * std::fmin(1.0f, u * 2))), -roll * 0.35f, Smooth(u * 1.15f))};
    }

    // Puts the ankle where it has to be for a foot tipped onto its toes or its heel.
    static void Plant(Leg& l, V flat, float heel, float turn)
    {
        l.turn = turn;
        l.heel = heel;
        V pivot = heel > 0 ? V{13, 0, 0} : V{-5, 0, 0};
        Q yaw = Bend(0, 0, turn);
        l.ankle = flat + Turn(yaw, pivot + Turn(About({0, 1, 0}, heel), V{0, 0, 8.8f} - pivot));
    }

    Pose OnFeet(float seconds, const Seen& s)
    {
        float speed = std::hypot(ahead_, right_);
        // Standing still, the feet stay where they are until the turn is too far for them.
        if (!looked_) feetYaw_ = s.yaw, looked_ = true;
        float off = Wrap(s.yaw - feetYaw_);
        if (std::fabs(off) > 50) shuffle_ = true;
        if (speed > 25 || std::fabs(off) > 100) {
            feetYaw_ += off * (1 - std::exp(-12 * seconds));
            shuffle_ = false;
        } else if (shuffle_) {
            feetYaw_ += Clamp(off, -260 * seconds, 260 * seconds);
            if (std::fabs(off) < 4) shuffle_ = false;
        }
        off = Clamp(Wrap(s.yaw - feetYaw_), -100, 100);
        Ease(moving_, Clamp((speed - 12) / 45, 0, 1), 10, seconds);
        Ease(stepping_, shuffle_ ? 1.0f : 0.0f, 10, seconds);

        float run = Smooth((speed - 170) / 130) * (1 - 0.7f * crouch_);
        float sideways = speed > 1 ? std::fabs(right_) / speed : 0;
        float stays = Mix(0.62f, 0.40f, run);
        float round = (70 + 0.56f * speed) * (1 - 0.30f * sideways) * (1 - 0.22f * crouch_);  // ground covered in two steps
        float reach = Clamp(round * stays * 0.5f, 0, 46);
        phase_ += (speed > 12 ? speed / Clamp(reach * 2 / stays, 40, 400) : shuffle_ ? 1.6f : 0) * seconds;
        phase_ -= std::floor(phase_);

        // Which way the legs go: the hips turn into it, and running backwards is not running forwards.
        float way = speed > 1 ? std::atan2(right_, ahead_) * 180 / kPi : 0;
        bool backwards = std::fabs(way) > 110;
        float into = backwards ? Wrap(way + 180) : way;
        Ease(into_, Clamp(into, -90, 90) * 0.5f * moving_, 8, seconds);

        Pose p;
        float swing = std::sin(phase_ * 2 * kPi), twice = std::cos((phase_ - (stays - 0.5f) * 0.5f) * 4 * kPi);
        float m = moving_, breath = std::sin(clock_ * 1.7f);
        float shift = std::sin(clock_ * 0.43f) * (1 - m) * (1 - crouch_);
        float low = 1 + m * Mix(2.5f, 7, run) + crouch_ * 33;
        p.hips = {-1 - 9 * crouch_, shift * 2.2f + m * 1.8f * -std::cos((phase_ - stays / 2) * 2 * kPi) * (1 - run),
                  94.8f - low + m * Mix(-1.6f, 3.2f, run) * twice + breath * 0.25f};
        float lead = backwards ? -0.5f : 1.0f;
        p.lean = m * Mix(2, 9, run) * lead * (1 - 0.6f * sideways) + crouch_ * 20;
        p.side = m * 2.5f * swing + shift * 1.2f + m * run * 4 * (speed > 1 ? right_ / speed : 0);
        p.turn = into_ - off * 0.6f + m * Mix(5, 9, run) * std::cos(phase_ * 2 * kPi) * lead * (1 - sideways);
        p.chestTurn = -p.turn * 0.92f;
        p.chestSide = -p.side * 0.8f;
        p.chestLean = 2 + breath * 0.6f + crouch_ * 8 - pitch_ * 0.32f;
        p.headLean = -(p.lean + 2 + crouch_ * 8) * 0.9f - pitch_ * 0.5f;
        p.headTurn = -(p.turn + p.chestTurn);
        V along = speed > 1 ? V{ahead_ / speed, right_ / speed, 0} : V{1, 0, 0};
        for (int i = 0; i < 2; ++i) {
            float o = i ? 1.0f : -1.0f, t = phase_ + (i ? 0.5f : 0);
            Step1 f = Foot(t, stays, reach, Mix(7, 20, run) * (1 - 0.3f * crouch_), Mix(26, 48, run) * (1 - 0.6f * sideways));
            float tip = f.heel * m * (backwards ? -0.4f : 1.0f);
            float wide = Mix(10.5f, Mix(8, 5, run), m) + crouch_ * 5 + sideways * m * 3;
            Q yaw = Bend(0, 0, -off);
            V still = Turn(yaw, {(i ? -5.0f : 5.0f) + crouch_ * (i ? -11.0f : 13.0f), o * wide, 0});  // the left foot leads
            if (stepping_ > 0.01f && m < 0.5f) still.z += stepping_ * 7 * std::fmax(0.0f, std::sin((phase_ + (i ? 0.5f : 0)) * 2 * kPi));
            V going = along * f.along + V{0, o * wide, f.up};
            float toes = Mix(o * 9 - off, into_ * 1.6f + o * 4, m);
            V at = Mix(still, going, m);
            // In the air: one knee up, the other leg trailing.
            at = Mix(at, V{i ? 14.0f : -16.0f, o * 9, i ? 24.0f : 12.0f}, air_);
            tip = Mix(tip, i ? 22.0f : 48.0f, air_);
            at.x -= 6;  // the ankles are behind the middle of the hips
            Plant(p.leg[i], at, tip, toes);
            float open = (toes + o * 4) * kPi / 180;
            p.leg[i].knee = V{std::cos(open), std::sin(open) + o * 0.22f * crouch_, 0.05f};
        }
        p.hips.z = Mix(p.hips.z, 92, air_ * (1 - crouch_));
        Hands(p, s, m, run, swing);
        return p;
    }

    // ---- the hands

    static bool TwoHanded(uint8_t w) { return w == kMachineGun || w == kShotgun || w == kGrenadeLauncher || w == kCrossbow || w == kChemThrower; }

    // Everything the hands do on their feet hangs from the shoulders and follows the look up and down.
    void Hands(Pose& p, const Seen& s, float m, float run, float swing)
    {
        const V top = Shoulders(p);
        const Q body = Bend(0, 0, (p.turn + p.chestTurn)), aim = body * Bend(-pitch_ * 0.95f, 0, 0);
        float bob = std::sin(phase_ * 4 * kPi) * m * Mix(0.8f, 2.2f, run), breath = std::sin(clock_ * 1.7f - 0.6f) * 0.5f;
        auto at = [&](Q q, V v) { return top + Turn(q, v); };
        auto set = [&](Arm& a, Q q, V wrist, V elbow, V fingers, V thumb, float curl) {
            a.wrist = at(q, wrist), a.elbow = Turn(q, elbow), a.fingers = Turn(q, fingers), a.thumb = Turn(q, thumb), a.curl = curl;
        };
        Arm &l = p.arm[0], &r = p.arm[1];
        // Hanging, swinging against the legs; bent when running.
        for (int i = 0; i < 2; ++i) {
            float o = i ? 1.0f : -1.0f, go = (i ? swing : -swing) * m;
            V down = {3 + go * 14, o * 22, -43 + std::fabs(go) * 2 + breath}, fast = {13 + go * 21, o * (20 - go * 4), -27 + go * 9};
            V f = Unit(Mix(V{0.18f + go * 0.3f, -o * 0.05f, -1}, V{0.9f, -o * 0.25f, 0.25f + go * 0.4f}, run * m));
            set(p.arm[i], body, Mix(down, fast, run * m), {-1, o * 0.35f, -0.25f}, f, Unit(Mix(V{1, -o * 0.2f, 0.2f}, V{0.1f, -o * 0.2f, 1}, run * m)), Mix(20, 48, run * m));
        }
        V kick = {-kick_ * 5, 0, kick_ * 2.5f};
        if (s.weapon == kPistol) {
            set(r, aim, V{39, 7, -5 + bob + breath} + kick, {-0.2f, 0.7f, -1}, {1, -0.04f, kick_ * 0.14f}, {0, 0.05f, 1}, 44);
            set(l, aim, V{35, 0.5f, -9 + bob + breath} + kick, {-0.1f, -0.7f, -1}, {0.75f, 0.62f, 0.2f}, {-0.1f, -0.3f, 1}, 46);
        } else if (TwoHanded(s.weapon)) {
            bool heavy = s.weapon == kChemThrower || s.weapon == kGrenadeLauncher;
            V drop = {0, 0, heavy ? -9.0f : 0.0f};
            set(r, aim, V{19, 14, -17 + bob + breath} + kick + drop, {-0.7f, 0.8f, -0.7f}, {1, -0.06f, kick_ * 0.06f}, {0, 0, 1}, 46);
            set(l, aim, V{42, 1, -15 + bob + breath} + kick + drop, {0, -0.7f, -1}, {0.55f, 0.7f, 0.35f}, {-0.3f, -0.75f, 0.6f}, 40);
        } else if (s.weapon == kWrench) {
            set(r, body, {17, 21, -29 + bob * 1.4f + breath + pitch_ * 0.08f}, {-0.8f, 0.5f, -0.8f}, {1, -0.2f, 0.12f}, {-0.1f, 0.1f, 1}, 58);
        } else if (s.weapon == kNeedle) {
            // Drawn back in both hands, driven in with the whole body behind it, and held there.
            const float in = Smooth((needle_ - 0.3f) / 0.18f), press = std::sin(clock_ * 5) * in;
            const V to = Mix(V{10, 15, -20}, V{34 + press, 7, -14}, in);
            set(r, body, to, {-0.8f, 0.7f, -0.6f}, {1, -0.1f, 0.05f}, {0, 0.05f, 1}, 50);
            set(l, body, to + V{13, -8, 1}, {-0.1f, -0.9f, -0.8f}, {0.6f, 0.75f, 0.15f}, {-0.2f, -0.5f, 0.8f}, 44);
            p.chestLean += Mix(-3, 13, in);
            p.chestTurn += Mix(16, -6, in);
            p.headTurn -= Mix(14, -5, in);
            p.headLean -= 6 * in;
        }
        Doing(p, s, at, set, body, aim);
    }

    static float Wrap(float d) { d = std::fmod(d, 360.0f); return d > 180 ? d - 360 : d < -180 ? d + 360 : d; }

    static float Lasts(int a) { return a == kMelee ? 0.45f : a == kPlasmid ? 0.75f : a == kReload ? 1.6f : a == kEveHypo || a == kHeal ? 1.65f : 0; }

    void Acting(float seconds, const Seen& s)
    {
        kick_ *= std::exp(-13 * seconds);
        if (kick_ < 0.01f) kick_ = 0;
        done_ += seconds;
        if (done_ >= Lasts(doing_)) doing_ = kNoAction;
        if (count_ < 0) count_ = s.count;  // done before the body was here
        if (count_ == s.count) return;
        count_ = s.count;
        if (s.action == kHeal && (down_ || (gettingUp_ && since_ < 3))) return;  // the health a friend gives back is not a first aid kit
        if (s.action == kShoot) { kick_ = s.weapon == kMachineGun ? 0.55f : 1.0f; return; }
        doing_ = s.action;
        done_ = 0;
    }

    template <class At, class Set> void Doing(Pose& p, const Seen& s, At at, Set set, Q body, Q aim)
    {
        (void)at;
        if (!doing_) return;
        const float t = done_;
        Pose a = p;  // what it looks like in full; mixed in and out
        Arm &l = a.arm[0], &r = a.arm[1];
        float part = 1;
        if (doing_ == kMelee) {
            // Back over the shoulder, down across to the other side, and back.
            V up = {-4, 27, 14}, hit = {41, 0, -12}, past = {20, -16, -27};
            float go = Smooth((t - 0.13f) / 0.12f), on = Smooth((t - 0.23f) / 0.12f);
            V w = Mix(Mix(up, hit, go), past, on);
            V fingers = Mix(Mix(V{-0.2f, -0.2f, 1}, V{0.9f, -0.35f, 0.1f}, go), V{0.4f, -0.9f, -0.3f}, on);
            V thumb = Mix(Mix(V{-0.9f, 0.1f, 0.3f}, V{0.35f, -0.1f, 0.9f}, go), V{0.8f, -0.2f, 0}, on);
            set(r, aim, w, {-0.4f, 1, -0.4f}, fingers, thumb, 58);
            a.chestTurn += Mix(26, -28, go);
            a.chestLean += 9 * go;
            a.headTurn -= Mix(26, -28, go) * 0.9f;
            part = Bump(t, 0, 0.09f, 0.32f, 0.45f);
        } else if (doing_ == kPlasmid) {
            // The left hand comes up and is thrown open towards the target.
            float go = Smooth((t - 0.08f) / 0.1f);
            set(l, aim, Mix(V{16, -17, -6}, V{45, -10, 0}, go), {-0.2f, -1, -0.6f}, Mix(V{0.2f, 0.1f, 1}, V{0.45f, 0, 0.9f}, go), {-0.1f, 1, 0.1f}, Mix(38, 4, go));
            a.chestTurn += 14 * go;
            a.headTurn -= 13 * go;
            part = Bump(t, 0, 0.09f, 0.45f, 0.75f);
        } else if (doing_ == kReload) {
            // The weapon tips up and the left hand goes to the belt and back to it.
            float fetch = Bump(t, 0.15f, 0.45f, 0.6f, 0.95f), push = Bump(t, 0.95f, 1.05f, 1.1f, 1.25f);
            V hold = TwoHanded(s.weapon) ? V{20, 13, -18} : V{27, 8, -12};
            set(r, body, hold + V{0, 0, push * 1.5f}, {-0.5f, 0.8f, -0.9f}, {0.85f, -0.35f, 0.45f}, {-0.35f, -0.35f, 0.85f}, 46);
            set(l, body, Mix(hold + V{3, -8, -9 + push * 5}, V{6, -19, -38}, fetch), {-0.4f, -0.9f, -0.5f}, Mix(V{0.5f, 0.6f, 0.6f}, V{0.3f, 0.2f, -1}, fetch), {0, -0.4f, 1}, 46);
            a.headLean += 17;
            part = Bump(t, 0, 0.18f, 1.3f, 1.6f);
        } else if (doing_ == kEveHypo) {
            // Left forearm held out, palm up; the right hand brings the needle down on it.
            float in = Smooth((t - 0.42f) / 0.14f), out = Smooth((t - 1.2f) / 0.2f), press = Bump(t, 0.6f, 0.9f, 1.05f, 1.2f);
            set(l, body, {30, -5, -17}, {-0.2f, -1, -0.8f}, {0.75f, 0.65f, 0.08f}, {0.5f, -0.6f, 0.35f}, 50);
            set(r, body, Mix(Mix(V{24, 17, 2}, V{22, 2, -9}, in), V{22, 18, -4}, out) + V{0, 0, -press * 1.2f}, {-0.2f, 1, -0.1f}, {0.35f, -0.85f, -0.35f}, {0.25f, 0.4f, 0.9f}, 52);
            a.headLean += 24;
            a.headTurn -= 8;
            a.chestLean += 5;
            part = Bump(t, 0, 0.25f, 1.35f, 1.65f);
        } else if (doing_ == kHeal) {
            // The kit is brought to the chest and pressed there with both hands.
            float in = Smooth((t - 0.35f) / 0.2f), press = std::sin(t * 9) * Bump(t, 0.5f, 0.7f, 1.1f, 1.3f);
            set(r, body, Mix(V{28, 14, -14}, V{17 - press, 5, -17}, in), {-0.3f, 1, -0.5f}, {0.1f, -0.95f, 0.15f}, {0.15f, 0.1f, 1}, 36);
            set(l, body, Mix(V{22, -14, -24}, V{18 - press, -6, -22}, in), {-0.3f, -1, -0.5f}, {0.1f, 0.95f, 0.2f}, {0.1f, 0, 1}, 26);
            a.headLean += 26;
            a.chestLean += 7;
            part = Bump(t, 0, 0.25f, 1.35f, 1.65f);
        }
        p = Mix(p, a, part);
    }

    // ---- helping a friend up: one knee down, the weapon away, both hands at work

    Pose Helping(const Seen&) const
    {
        Pose p;
        float work = std::sin(clock_ * 6.2f), slow = std::sin(clock_ * 2.1f);
        p.hips = {-6, 2, 48 + slow * 0.6f};
        p.lean = 34;
        p.chestLean = 36 + work * 1.6f;
        p.chestTurn = 4 + slow * 2;
        p.headLean = -30;
        Plant(p.leg[0], {24, -12, 0}, 0, -8);
        Plant(p.leg[1], {-46, 11, 0}, 62, 4);
        p.leg[0].knee = {1, -0.25f, 0.2f};
        p.leg[1].knee = {1, 0.15f, -0.3f};
        Arm &l = p.arm[0], &r = p.arm[1];
        l.wrist = {47 + slow, -9, 31 - work * 1.8f};
        l.elbow = {-0.3f, -1, -0.1f};
        l.fingers = {0.85f, 0.3f, -0.5f};
        l.thumb = {0.1f, 0.9f, 0.4f};
        l.curl = 16;
        r.wrist = {49 - slow, 8, 31 + work * 1.8f};
        r.elbow = {-0.3f, 1, -0.1f};
        r.fingers = {0.85f, -0.3f, -0.5f};
        r.thumb = {0.1f, -0.9f, 0.4f};
        r.curl = 16;
        return p;
    }

    // ---- on the floor

    // On the back, one knee drawn up, a hand on the wound: breathing, and never quite still.
    Pose Lying() const
    {
        float breath = std::sin(clock_ * 2.3f), sway = std::sin(clock_ * 0.8f), slow = std::sin(clock_ * 0.37f + 1);
        float stir = Smooth((std::sin(clock_ * 0.9f) - 0.55f) / 0.4f);  // now and then
        float up = helped_;
        Pose p;
        p.hips = {0, 0, 11.5f};
        p.lean = -86 + up * 22;
        p.side = 5 + sway * 1.5f;
        p.chestLean = 5 + breath * 1.6f + stir * 5 + up * 20;
        p.chestTurn = sway * 2;
        p.headLean = 9 + stir * 10 + up * 14;
        p.headTurn = slow * 26 * (1 - up);
        p.headSide = slow * 6;
        Plant(p.leg[0], {40 - stir * 4, -15, 0}, 0, -12);
        p.leg[0].knee = {0.1f, -0.45f - sway * 0.10f + stir * 0.15f, 1};
        p.leg[1].ankle = {84, 17 + sway, 8.5f};
        p.leg[1].turn = 22;
        p.leg[1].heel = -68;  // toes up
        p.leg[1].knee = {0, 0.5f, 1};
        Arm &l = p.arm[0], &r = p.arm[1];
        V belly = Shoulders(p) + Turn(ChestTurn(p), {14.5f + breath * 0.9f, 3, -26});
        l.wrist = belly;
        l.elbow = {0, -1, 0.25f};
        l.fingers = {0.25f, 0.95f, -0.15f};
        l.thumb = {-0.95f, 0.25f, 0.1f};
        l.curl = 22;
        r.wrist = Mix(V{-30 + sway * 1.5f, 47, 6 + stir * 9}, V{-2, 38, 40}, up);  // reaches up to whoever is helping
        r.elbow = {-0.4f, 0.4f, 0.5f};
        r.fingers = Mix(V{0.7f, 0.7f, -0.08f}, V{0.5f, 0.1f, 0.9f}, up);
        r.thumb = Mix(V{-0.7f, 0.7f, 0.1f}, V{-0.7f, 0, 0.6f}, up);
        r.curl = 34 - stir * 14;
        return p;
    }

    // Knees give way, down on the seat, then over onto the back.
    Pose Falling(float t, const Pose& lying) const
    {
        if (t >= kFall) return lying;
        Pose hit = Mix(before_, lying, 0.12f);
        hit.hips = before_.hips + V{-4, 0, -14};
        hit.lean = 14, hit.side = 4, hit.turn = 0;
        hit.chestLean = 22, hit.chestSide = 0, hit.chestTurn = 0;
        hit.headLean = 14, hit.headSide = 0, hit.headTurn = 0;
        for (int i = 0; i < 2; ++i) Plant(hit.leg[i], {i ? 9.0f : -2.0f, i ? 14.0f : -13.0f, 0}, i ? 0.0f : 18.0f, i ? 10.0f : -10.0f), hit.leg[i].knee = {1, i ? 0.3f : -0.3f, 0};
        V chest = Shoulders(hit);
        hit.arm[0].wrist = chest + Turn(ChestTurn(hit), {17, 3, -28});
        hit.arm[0].elbow = {-0.4f, -1, -0.2f}, hit.arm[0].fingers = {0.1f, 0.95f, 0}, hit.arm[0].thumb = {0, 0, 1}, hit.arm[0].curl = 24;
        hit.arm[1].wrist = chest + V{18, 26, -34};
        hit.arm[1].elbow = {-1, 0.4f, -0.2f}, hit.arm[1].fingers = {0.5f, 0.2f, -0.8f}, hit.arm[1].thumb = {0.8f, 0, 0.4f}, hit.arm[1].curl = 40;

        Pose seat = hit;
        seat.hips = {-12, 2, 17};
        seat.lean = -26, seat.side = 7;
        seat.chestLean = 20, seat.headLean = 12;
        Plant(seat.leg[0], {34, -14, 0}, 0, -12);
        Plant(seat.leg[1], {40, 16, 0}, -14, 14);
        seat.leg[0].knee = {0.4f, -0.35f, 1}, seat.leg[1].knee = {0.4f, 0.4f, 1};
        seat.arm[0].wrist = Shoulders(seat) + Turn(ChestTurn(seat), {16, 3, -28});
        seat.arm[1].wrist = {-38, 30, 7};  // caught by a hand behind
        seat.arm[1].elbow = {-0.4f, 1, 0.2f}, seat.arm[1].fingers = {-0.5f, 0.8f, -0.1f}, seat.arm[1].thumb = {0.7f, 0.5f, 0.2f}, seat.arm[1].curl = 12;

        if (t < 0.17f) return Mix(before_, hit, Smooth(t / 0.17f));
        if (t < 0.50f) { float u = (t - 0.17f) / 0.33f; return Mix(hit, seat, u * u * (1.6f - 0.6f * u)); }
        float u = (t - 0.50f) / (kFall - 0.50f);
        Pose p = Mix(seat, lying, u < 0.7f ? (u / 0.7f) * (u / 0.7f) : 1);
        if (u >= 0.7f) {  // a small bounce
            float b = std::sin((u - 0.7f) / 0.3f * kPi);
            p.chestLean += b * 5, p.headLean += b * 9;
        }
        return p;
    }

    // Sits up on one hand, gets a knee under, and stands.
    Pose GettingUp(float t, const Pose& standing)
    {
        if (t >= kUp) { gettingUp_ = false; return standing; }
        Pose sit = before_;
        sit.hips = {2, 3, 17};
        sit.lean = -12, sit.side = 14, sit.turn = 0;
        sit.chestLean = 24, sit.chestSide = 0, sit.chestTurn = 0;
        sit.headLean = 4, sit.headSide = 0, sit.headTurn = 0;
        Plant(sit.leg[0], {34, -14, 0}, 0, -8);
        Plant(sit.leg[1], {26, 20, 0}, 0, 24);
        sit.leg[0].knee = {0.3f, -0.3f, 1}, sit.leg[1].knee = {0.3f, 0.9f, 0.7f};
        sit.arm[1].wrist = {-26, 33, 7};
        sit.arm[1].elbow = {-0.4f, 1, 0.2f}, sit.arm[1].fingers = {0.1f, 1, -0.1f}, sit.arm[1].thumb = {1, -0.1f, 0.1f}, sit.arm[1].curl = 8;
        sit.arm[0].wrist = {30, -16, 50};
        sit.arm[0].elbow = {-0.4f, -1, 0}, sit.arm[0].fingers = {0.9f, 0.2f, -0.4f}, sit.arm[0].thumb = {0, 0.6f, 0.8f}, sit.arm[0].curl = 24;

        Pose knee = Mix(standing, sit, 0.3f);  // one knee down, a hand on the other
        knee.hips = {6, 3, 50};
        knee.lean = 30, knee.side = 4, knee.turn = 0;
        knee.chestLean = 22, knee.chestSide = 0, knee.chestTurn = 0;
        knee.headLean = -14, knee.headSide = 0, knee.headTurn = 0;
        Plant(knee.leg[0], {30, -13, 0}, 0, -8);
        Plant(knee.leg[1], {-34, 12, 0}, 60, 4);
        knee.leg[0].knee = {1, -0.25f, 0.3f}, knee.leg[1].knee = {1, 0.2f, -0.2f};
        knee.arm[0].wrist = {33, -12, 58};
        knee.arm[0].elbow = {-0.4f, -1, 0.2f}, knee.arm[0].fingers = {0.8f, 0.3f, -0.5f}, knee.arm[0].thumb = {0, 0.8f, 0.5f}, knee.arm[0].curl = 26;
        knee.arm[1].wrist = {18, 30, 50};
        knee.arm[1].elbow = {-1, 0.5f, 0}, knee.arm[1].fingers = {0.6f, 0, -0.8f}, knee.arm[1].thumb = {0.7f, -0.3f, 0.5f}, knee.arm[1].curl = 30;

        if (t < 0.36f) return Mix(before_, sit, Smooth(t / 0.36f));
        if (t < 0.76f) {
            float u = Smooth((t - 0.36f) / 0.40f);
            Pose p = Mix(sit, knee, u);
            p.leg[1].ankle.z += 9 * std::sin(kPi * u);  // the foot goes round under, not through the floor
            p.leg[1].ankle.y += 14 * std::sin(kPi * u);
            return p;
        }
        float u = Smooth((t - 0.76f) / (kUp - 0.76f));
        Pose p = Mix(knee, standing, u);
        p.leg[1].ankle.z += 5 * std::sin(kPi * u);
        return p;
    }

    float clock_ = 0, phase_ = 0, crouch_ = 0, air_ = 0, pitch_ = 0, ahead_ = 0, right_ = 0;
    float moving_ = 0, stepping_ = 0, into_ = 0, feetYaw_ = 0, kick_ = 0, done_ = 0, needle_ = 0;
    float since_ = 0, helped_ = 0, help_ = 0;
    int count_ = -1;
    uint8_t doing_ = 0;
    bool looked_ = false, shuffle_ = false, down_ = false, gettingUp_ = false, first_ = true;
    Pose before_, shown_;
};

}  // namespace rig
