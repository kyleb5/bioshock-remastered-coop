// Runs the game's real argument-reading code for each function the body uses.
// The game program is mapped, not started: its byte-code readers are put into
// its opcode table, and the calls that would touch the world are replaced by
// stand-ins that record what they were given.
#include "../src/lie.h"
#include "../src/ghost.h"
#include "../src/friendtag.h"
#include "../src/motion.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

bool PauseWanted() { return false; }  // no menus here
bool PauseAsked() { return true; }

static bool said;

void Log(const char* fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    vprintf(fmt, a);
    va_end(a);
    putchar('\n');
    if (strstr(fmt, "frame step")) said = true;
}
// ghost.cpp's view of the game; the body logic itself is not exercised here.
bool PlayerNow(PlayerState&) { return false; }
uint32_t PlayerObject() { return 0; }
uint32_t FindObject(const char*, const char*) { return 0; }
void FindNameNumbers(const char* const*, int, int*) {}
uint32_t ObjectAt(uint32_t) { return 0; }
uint32_t ObjectIndex(uint32_t) { return 0; }
int NameSuffix(uint32_t) { return 0; }
void PathText(uint32_t, char* out, int) { *out = 0; }
uint32_t ClassOf(uint32_t) { return 0; }

static uint8_t* image;
static uint32_t got[16];
static float gotA[3], gotB[3];
static int calls;
constexpr uint32_t kBody = 0x0BADB0D1;

static uint32_t __fastcall SpawnStub(void* self, void*, uint32_t cls, uint32_t a2, const float* a3, const int* a4,
                                     uint32_t a5, uint32_t a6, uint32_t a7, uint32_t a8, uint32_t a9)
{
    ++calls;
    uint32_t all[] = {reinterpret_cast<uint32_t>(self), cls, a2, a5, a6, a7, a8, a9};
    memcpy(got, all, sizeof all);
    memcpy(gotA, a3, 12);
    memcpy(gotB, a4, 12);
    return kBody;
}
static void __fastcall ThreeStub(void* self, void*, uint32_t a, uint32_t b, uint32_t c)
{
    ++calls;
    uint32_t all[] = {reinterpret_cast<uint32_t>(self), a, b, c};
    memcpy(got, all, sizeof all);
}
static uint32_t mesh, drawType;
static void __fastcall LinkStub(void*, void*, uint32_t value) { ++calls; mesh = value; }
static void __fastcall DrawStub(void*, void*, uint32_t value) { ++calls; drawType = value & 0xFF; }
static void __fastcall Quiet(void*, void*) {}
static void __fastcall PhysicsStub(void*, void*, uint32_t mode, uint32_t, float, float, float)
{
    ++calls;
    got[0] = mode & 0xFF;
}
static bool untested;
static int __fastcall MoveStub(void*, void*, uint32_t actor, float x, float y, float z, int, int noTest, int, int)
{
    ++calls;
    untested = noTest != 0;
    got[0] = actor;
    gotA[0] = x, gotA[1] = y, gotA[2] = z;
    return 1;
}
static int __fastcall TurnStub(void*, void*, uint32_t actor, int, int, int, int pitch, int yaw, int roll, void*, int, int,
                               int, int, int, int)
{
    ++calls;
    got[0] = actor, got[1] = pitch, got[2] = yaw, got[3] = roll;
    return 1;
}
static void __fastcall DestroyStub(void*, void*, uint32_t actor, int, int)
{
    ++calls;
    got[0] = actor;
}

static int played[5];
static float eased;
static int __fastcall PlayStub(void*, void*, int channel, const int* name, int count, int flags)
{
    ++calls;
    int all[] = {channel, name[0], name[1], count, flags};
    memcpy(played, all, sizeof all);
    return 77;
}
static int __fastcall EaseStub(void*, void*, int channel, const int* name, int count, float ease, int flags)
{
    eased = ease;
    return PlayStub(nullptr, nullptr, channel, name, count, flags);
}
static uint32_t __fastcall KnownStub(void*, void*, const int* name) { return name[0] == 4321 && name[1] == 0; }

static void* tickedEngine;
static float tickedSeconds;
static void __fastcall TickStub(void* self, void*, float seconds) { tickedEngine = self, tickedSeconds = seconds; }
static void Poke(uint32_t va, const void* bytes, size_t n)
{
    uint8_t* at = image + (va - 0x10900000);
    DWORD old = 0;
    VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at, bytes, n);
    FlushInstructionCache(GetCurrentProcess(), at, n);
}
static void Redirect(uint32_t va, void* to)  // jmp
{
    uint8_t jump[5] = {0xE9};
    int32_t distance = static_cast<int32_t>(reinterpret_cast<uint8_t*>(to) - (image + (va - 0x10900000) + 5));
    memcpy(jump + 1, &distance, 4);
    Poke(va, jump, 5);
}

// ---- how the body moves, on a made-up skeleton with the names the game uses

struct Dummy {
    std::vector<const char*> names;
    std::vector<int16_t> parents;
    std::vector<rig::Bone> rest, model;
    int Add(const char* name, int parent, rig::V at, rig::V x, rig::V y)
    {
        rig::Bone m, l;
        m.at = at, m.turn = rig::Facing(x, y);
        l = m;
        if (parent >= 0) {
            const rig::Bone& up = model[parent];
            l.at = rig::Turn(rig::Back(up.turn), at - up.at), l.turn = rig::Back(up.turn) * m.turn;
        }
        names.push_back(name), parents.push_back(static_cast<int16_t>(parent)), model.push_back(m), rest.push_back(l);
        return static_cast<int>(names.size()) - 1;
    }
    // Or the diving suit: broad, long arms, tall boots, no head of its own.
    explicit Dummy(bool suit = false)
    {
        rig::V up = {0, 0, 1}, down = {0, 0, -1}, back = {-1, 0, 0}, ahead = {1, 0, 0};
        int root = Add("Bip01", -1, {0, 0, 95}, ahead, {0, 1, 0}), hips = Add("Bip01_Pelvis", root, {0, 0, 95}, up, back);
        int s = Add("Bip01_Spine", hips, {0, 0, 101}, up, back);
        s = Add("Bip01_Spine1", s, {0, 0, 110}, up, back), s = Add("Bip01_Spine2", s, {0, 0, 129}, up, back);
        int neck = Add("Bip01_Neck", s, {-4, 0, 140}, up, back);
        if (!suit) Add("Bip01_Head", neck, {-2, 0, 145}, up, back);
        static const char* const kArm[2][4] = {{"Bip01_L_Clavicle", "Bip01_L_UpperArm", "Bip01_L_Forearm", "Bip01_L_Hand"},
                                               {"Bip01_R_Clavicle", "Bip01_R_UpperArm", "Bip01_R_Forearm", "Bip01_R_Hand"}};
        static const char* const kLeg[2][4] = {{"Bip01_L_Thigh", "Bip01_L_Calf", "Bip01_L_Foot", "Bip01_L_Toe0"},
                                               {"Bip01_R_Thigh", "Bip01_R_Calf", "Bip01_R_Foot", "Bip01_R_Toe0"}};
        static const char* const kFingers[2][5] = {{"Bip01_L_Finger0", "Bip01_L_Finger1", "Bip01_L_Finger2", "Bip01_L_Finger3", "Bip01_L_Finger4"},
                                                   {"Bip01_R_Finger0", "Bip01_R_Finger1", "Bip01_R_Finger2", "Bip01_R_Finger3", "Bip01_R_Finger4"}};
        for (int i = 0; i < 2; ++i) {
            float o = i ? 1.0f : -1.0f;
            rig::V out = {0, o, 0};
            int a = Add(kArm[i][0], neck, {-4, o * (suit ? 11 : 4), 140}, out, ahead);
            a = Add(kArm[i][1], a, {-4, o * (suit ? 26 : 15), 137}, out, ahead), a = Add(kArm[i][2], a, {-4, o * (suit ? 68 : 40), 137}, out, ahead);
            a = Add(kArm[i][3], a, {-4, o * (suit ? 108 : 62), 137}, out, up);
            for (int k = 0; k < 5; ++k) Add(kFingers[i][k], a, {k ? -6.0f + 2 * k : 1.0f, o * (suit ? 122 : 72), 137}, out, up);
            rig::V hip = {0, o * (suit ? 23 : 10), 95}, knee = {0, o * (suit ? 30 : 13), suit ? 57.0f : 50.0f}, ankle = {suit ? -14.0f : -6.0f, o * (suit ? 37 : 15), suit ? 17.0f : 8.8f};  // each bone runs along its x
            int l = Add(kLeg[i][0], hips, hip, knee - hip, back);
            l = Add(kLeg[i][1], l, knee, ankle - knee, back), l = Add(kLeg[i][2], l, ankle, down, back);
            Add(kLeg[i][3], l, {suit ? 9.0f : 8.0f, o * (suit ? 37 : 15), 0.5f}, ahead, down);
        }
        for (int i = 0; names.size() < 45; ++i) Add("Extra", hips, {-10, 0, 90}, up, back);
    }
};

template <class Check> void MotionTests(Check check, bool suit = false)
{
    using namespace rig;
    Dummy d(suit);
    const float ankle = suit ? 17.0f : 8.8f;
    rig::Skeleton s;
    auto name = [&](int i) { return d.names[i]; };
    const int n = static_cast<int>(d.names.size());
    check(s.Bind(n, d.parents.data(), d.rest.data(), name) && s.count == n, "the body's bones are found by name");
    rig::Skeleton none;
    check(!none.Bind(n, d.parents.data(), d.rest.data(), [](int) { return "Bone"; }) && !none.count, "another kind of model is left alone");

    struct Run { float lowest = 1e9f, highestSole = 0, slide = 0, jump = 0, stretch = 0, off = 0, head = 0; Bone end[rig::Skeleton::kMost]; int prop = 0; };
    // Plays something for a while and measures it at every frame.
    auto play = [&](float seconds, auto fill, Motion* keep = nullptr) {
        Motion fresh;
        Motion& m = keep ? *keep : fresh;
        Run r;
        static Bone out[rig::Skeleton::kMost], at[rig::Skeleton::kMost], was[rig::Skeleton::kMost];
        const float dt = 1 / 60.0f;
        bool had = false;
        int planted = 0, slid = 0;
        for (float t = keep ? 0 : -1.0f; t < seconds; t += dt) {
            Seen q;
            fill(t, q);
            Pose p = m.Step(dt, q);
            s.Solve(p, out, at);
            r.prop = m.prop;
            if (t < 0) continue;
            float sole = 1e9f;
            for (int i = 0; i < n; ++i) {
                r.lowest = std::fmin(r.lowest, at[i].at.z);
                if (strstr(d.names[i], "Toe") || strstr(d.names[i], "Foot")) sole = std::fmin(sole, at[i].at.z - (strstr(d.names[i], "Foot") ? ankle : 0.5f));
                if (d.parents[i] >= 0) r.stretch = std::fmax(r.stretch, std::fabs(Length(at[i].at - at[d.parents[i]].at) - Length(d.model[i].at - d.model[d.parents[i]].at)));
                r.off = std::fmax(r.off, std::fabs(out[i].turn.x * out[i].turn.x + out[i].turn.y * out[i].turn.y + out[i].turn.z * out[i].turn.z + out[i].turn.w * out[i].turn.w - 1));
                if (had) {
                    V step = at[i].at - was[i].at;
                    r.jump = std::fmax(r.jump, Length(step));
                    // a toe that stays on the floor has to go back as fast as the body goes ahead
                    // (as it leaves or lands it is already on its way)
                    if (strstr(d.names[i], "Toe") && at[i].at.z < 1 && was[i].at.z < 1)
                        ++planted, slid += Length(V{step.x / dt + q.ahead, step.y / dt + q.right, 0}) > 25;
                }
            }
            r.highestSole = std::fmax(r.highestSole, sole);
            r.head = at[s.Find("head")].at.z;
            memcpy(was, at, sizeof was);
            had = true;
        }
        r.slide = planted ? 100.0f * slid / planted : 100;
        memcpy(r.end, at, sizeof at);
        return r;
    };
    auto sound = [&](const char* what, const Run& r, float jump, float lift, float slide) {
        printf("      %-10s lowest %.1f, soles up to %.1f, sliding %.0f%%, fastest joint %.1f a frame, stretch %.2f\n", what, r.lowest, r.highestSole, r.slide, r.jump, r.stretch);
        return r.lowest > -2.5f && r.highestSole < lift && r.jump < jump && r.stretch < 0.6f && r.off < 1e-3f && r.slide < slide;
    };
    if (suit) {
        check(s.InSuit(), "the diving suit is known by its bones");
        Run still = play(4, [](float, Seen& q) { q.weapon = kPistol; });
        check(sound("standing", still, 1, 1.5f, 1) && still.head > 130, "the suit stands, feet on the floor");
        V l = still.end[s.Find("lhand")].at, r = still.end[s.Find("rhand")].at;
        check(r.x > 35 && r.z > 105 && Length(l - r) < 24, "holds a pistol out in both hands");
        check(sound("walking", play(4, [](float, Seen& q) { q.ahead = 120; }), 11, 4, 20), "walks");
        check(sound("running", play(4, [](float, Seen& q) { q.ahead = 330; q.weapon = kMachineGun; }), 24, 24, 30), "runs");
        Run low = play(3, [](float, Seen& q) { q.crouched = true; q.weapon = kPistol; });
        check(sound("crouched", low, 1, 1.5f, 1) && low.head < still.head - 20, "crouches");
        Motion life;
        play(1, [](float, Seen& q) { q.weapon = kPistol; }, &life);
        Run down = play(3, [](float, Seen& q) { q.life = 40; }, &life);
        check(sound("falling", down, 18, 70, 1e9f) && down.head < 48, "goes down");
        Run up = play(2, [](float, Seen& q) { q.weapon = kPistol; }, &life);
        check(sound("getting up", up, 18, 70, 1e9f) && up.head > 130, "gets up");
        Run help = play(2, [](float, Seen& q) { q.life = kLifeHelping; }, &life);
        check(sound("helping", help, 18, 70, 1e9f) && help.end[s.Find("rhand")].at.z < 45 && help.prop == Motion::Nothing, "kneels and reaches down");
        printf("      head %.0f lying, %.0f standing; helping hand %.0f\n", down.head, up.head, help.end[s.Find("rhand")].at.z);
        return;
    }
    Run still = play(6, [](float, Seen& q) { q.weapon = kPistol; });
    check(sound("standing", still, 1, 1, 1) && still.head > 138, "standing: upright, feet still and on the floor");
    check(sound("walking", play(4, [](float, Seen& q) { q.ahead = 120; }), 9, 2, 15), "walking: feet on the floor and not sliding");
    check(sound("running", play(4, [](float, Seen& q) { q.ahead = 330; q.weapon = kMachineGun; }), 20, 20, 25), "running");
    check(sound("backwards", play(4, [](float, Seen& q) { q.ahead = -200; q.weapon = kPistol; }), 14, 8, 25), "backwards");
    check(sound("sideways", play(4, [](float, Seen& q) { q.right = 250; q.weapon = kPistol; }), 18, 14, 25), "sideways");
    Run low = play(3, [](float, Seen& q) { q.crouched = true; q.weapon = kPistol; });
    check(sound("crouched", low, 1, 1, 1) && low.head < still.head - 25 && low.head > 85, "crouching: much lower, feet still on the floor");
    check(sound("sneaking", play(3, [](float, Seen& q) { q.crouched = true; q.ahead = 120; }), 9, 2, 15), "and walks like that");

    Motion life;
    play(1, [](float, Seen& q) { q.weapon = kPistol; }, &life);
    check(life.prop == Motion::TheWeapon, "the weapon is in the hand");
    Run fall = play(2, [](float, Seen& q) { q.weapon = kPistol; q.life = 40; }, &life);
    check(sound("falling", fall, 13, 60, 1e9f) && fall.head < 30 && fall.prop == Motion::Nothing, "falling: ends on the floor, with nothing in the hand");
    Run lying = play(12, [](float, Seen& q) { q.life = 30; }, &life);
    check(sound("lying", lying, 1.5f, 60, 1e9f) && lying.jump > 0.05f, "lying: stirs, gently");
    float ahead = 0, behind = 0, aside = 0;
    for (int i = 0; i < s.count; ++i) ahead = (std::max)(ahead, lying.end[i].at.x), behind = (std::max)(behind, -lying.end[i].at.x), aside = (std::max)(aside, std::fabs(lying.end[i].at.y));
    printf("      lying: %.0f ahead, %.0f behind, %.0f aside\n", ahead, behind, aside);
    check(ahead <= kLiesAhead && behind <= kLiesBehind && aside <= kLiesAside, "the room kept for a lying body is enough for it");
    Run up = play(2, [](float, Seen& q) { q.weapon = kPistol; }, &life);
    check(sound("getting up", up, 13, 60, 1e9f) && up.head > 138 && up.prop == Motion::TheWeapon, "getting up: ends standing with the weapon");
    Run help = play(2, [](float, Seen& q) { q.weapon = kPistol; q.life = kLifeHelping; }, &life);
    check(sound("helping", help, 13, 60, 1e9f) && help.head < 105 && help.end[s.Find("rhand")].at.z < 40 && help.prop == Motion::Nothing,
          "helping: kneels, puts the weapon away and reaches down");
    printf("      head %.0f, hand %.0f\n", help.head, help.end[s.Find("rhand")].at.z);
    Run after = play(1.5f, [](float, Seen& q) { q.weapon = kPistol; }, &life);
    check(after.head > 138 && after.prop == Motion::TheWeapon, "and stands up again");
    Motion late;
    check(play(0.1f, [](float, Seen& q) { q.life = 30; }, &late).head < 30, "someone already down when first seen does not fall again");

    // Being helped up gives health back, which looks like a first aid kit.
    Motion back;
    play(1, [](float, Seen& q) { q.weapon = kPistol; }, &back);
    play(2, [](float, Seen& q) { q.life = 30; }, &back);
    bool kit = false;
    for (int i = 0; i < 20; ++i) play(0.1f, [](float, Seen& q) { q.weapon = kPistol; q.action = kHeal; q.count = 1; }, &back), kit |= back.prop == Motion::FirstAid;
    check(!kit && back.prop == Motion::TheWeapon, "being helped up is not a first aid kit");

    Motion hurt;
    play(1, [](float, Seen& q) { q.weapon = kPistol; }, &hurt);
    check(sound("first aid", play(0.8f, [](float, Seen& q) { q.weapon = kPistol; q.action = kHeal; q.count = 1; }, &hurt), 13, 1, 1) && hurt.prop == Motion::FirstAid,
          "healing: the kit is in the hand");
    play(1.5f, [](float, Seen& q) { q.weapon = kPistol; q.action = kHeal; q.count = 1; }, &hurt);
    check(hurt.prop == Motion::TheWeapon, "then the weapon again, once");
    Run hypo = play(0.8f, [](float, Seen& q) { q.weapon = kPistol; q.action = kEveHypo; q.count = 2; }, &hurt);
    check(hypo.prop == Motion::EveHypo && Length(hypo.end[s.Find("rhand")].at - hypo.end[s.Find("lhand")].at) < 24, "an EVE hypo goes to the other arm");
    Run needle = play(1.5f, [](float, Seen& q) { q.weapon = kNeedle; });
    const V stab = needle.end[s.Find("rhand")].at;
    check(sound("needle", needle, 13, 1, 1) && needle.prop == Motion::TheWeapon && stab.x > 25 && stab.z > 90 && stab.z < 140, "the needle is driven in ahead, at the height of the chest");
}

int wmain(int argc, wchar_t** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    int failures = 0;
    auto check = [&](bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; };

    const wchar_t* path = argc > 1 ? argv[1]
        : L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\BioShock Remastered\\Build\\Final\\BioshockHD.exe";
    image = reinterpret_cast<uint8_t*>(LoadLibraryExW(path, nullptr, DONT_RESOLVE_DLL_REFERENCES));
    if (!image) { printf("FAIL  cannot map the game program\n"); return 1; }

    GhostEngine e = {};
    check(e.Load(image), "the game's functions are where expected");
    if (failures) return 1;

    const struct { uint8_t op; uint32_t va; } readers[] = {
        {0x0B, 0x110182A0}, {0x20, 0x11019610}, {0x22, 0x1101CD10}, {0x23, 0x1101CD50},
        {0x24, 0x11019660}, {0x1D, 0x11019530}, {0x1E, 0x11019550}, {0x21, 0x11019630}, {0x27, 0x110196A0}, {0x28, 0x110196B0}};
    for (auto& r : readers) {
        uint32_t entry[2] = {reinterpret_cast<uint32_t>(image + (r.va - 0x10900000)), 0};
        Poke(0x12188F30 + 8 * r.op, entry, sizeof entry);
    }
    Redirect(0x10E5A920, &SpawnStub);
    Redirect(0x10C807F0, &ThreeStub);
    Redirect(0x10E53430, &LinkStub);
    Redirect(0x10C80E20, &DrawStub);

    // a stand-in actor and level, with only the entries these functions use
    static void* actorTable[256];
    static void* levelTable[256];
    static struct { void** table; uint8_t rest[0x600]; } actor = {actorTable, {}};
    static struct { void** table; } level = {levelTable};
    for (auto& slot : actorTable) slot = &Quiet;
    actorTable[0x1EC / 4] = &PhysicsStub;
    levelTable[0x128 / 4] = &TurnStub;
    levelTable[0x12C / 4] = &MoveStub;
    levelTable[0x134 / 4] = &DestroyStub;
    void* levelPointer = &level;
    memcpy(reinterpret_cast<uint8_t*>(&actor) + 0xFC, &levelPointer, 4);
    uint32_t self = reinterpret_cast<uint32_t>(&actor);

    float at[3] = {-9490.5f, 4006.25f, 2051.0f};
    int rot[3] = {0, 6746, 0};
    uint32_t body = GhostSpawn(e, self, 0x12345678, at, rot);
    check(calls == 1 && body == kBody, "Spawn reaches the engine and returns the new actor");
    check(got[0] == self && got[1] == 0x12345678, "Spawn gets the class");
    check(got[3] == 1, "Spawn is told not to fail when it touches something");
    check(!memcmp(gotA, at, 12) && !memcmp(gotB, rot, 12), "Spawn gets the position and facing");

    calls = 0;
    memset(got, 0xFF, sizeof got);
    GhostDress(e, self, 0x0C0FFEE0);
    check(calls == 4, "collision, physics, model and draw type are all set");
    check(mesh == 0x0C0FFEE0 && drawType == 2, "the model and \"draw as a model\" arrive");
    calls = 0;
    memset(got, 0xFF, sizeof got);

    float to[3] = {100.0f, -200.0f, 300.0f};
    int turn[3] = {0, 32000, 0};
    GhostMove(e, self, to, turn);
    check(calls == 2 && !memcmp(gotA, to, 12), "SetLocation gets the new position");
    check(untested, "SetLocation is told not to test for walls");
    check(got[0] == self && got[2] == 32000, "SetRotation gets the new facing");

    // animations: the actor's player is at 0x408, the model's list at 0x29C
    static void* playerTable[8] = {&Quiet, &Quiet, &PlayStub, &EaseStub, &Quiet, &Quiet, &KnownStub, &Quiet};
    static void* listTable[8] = {&Quiet, &Quiet, &Quiet, &Quiet, &Quiet, &KnownStub, &Quiet, &Quiet};
    static struct { void** table; } player = {playerTable}, list = {listTable};
    static uint8_t model[0x300];
    void *playerAt = &player, *listAt = &list, *modelAt = model;
    check(!GhostPlay(e, self, 4321, 0), "with no animation player it says so");
    memcpy(reinterpret_cast<uint8_t*>(&actor) + 0x408, &playerAt, 4);
    memcpy(reinterpret_cast<uint8_t*>(&actor) + 0x128, &modelAt, 4);
    memcpy(model + 0x29C, &listAt, 4);
    check(GhostHasAnimation(e, self, 4321) && !GhostHasAnimation(e, self, 99), "it can ask which animations are loaded");
    calls = 0;
    check(GhostPlay(e, self, 4321, 0) && calls == 1 && played[0] == 0 && played[1] == 4321 && played[2] == 0 &&
          played[4] == 8, "an animation is started, looping");
    check(GhostPlay(e, self, 4321, 0.25f) && calls == 2 && eased == 0.25f && played[1] == 4321 && played[4] == 8,
          "or blended into, looping");
    check(GhostPlay(e, self, 4321, 0.1f, 2, 1) && played[0] == 2 && played[4] == 1,
          "a shot goes on the weapon channel and plays once");

    calls = 0;
    GhostDestroy(e, self);
    check(calls == 1 && got[0] == self, "Destroy is aimed at the body");

    // the frame step: the original still runs, with what it was given
    Redirect(0x10DDDCE0, &TickStub);
    check(GhostHookTick(image), "the frame step is where expected and is wrapped");
    void** slot = reinterpret_cast<void**>(image + (0x11A87000 - 0x10900000));
    check(*slot != image + (0x10DDDCE0 - 0x10900000), "the engine's table now points at the mod");
    reinterpret_cast<void(__thiscall*)(void*, float)>(*slot)(&level, 0.25f);
    check(tickedEngine == &level && tickedSeconds == 0.25f && said, "the game's step still runs, then the body's");
    calls = 0;
    GhostStepOut();
    reinterpret_cast<void(__thiscall*)(void*, float)>(*slot)(&level, 0.25f);
    check(calls == 0, "a save with no body in the level does nothing");

    // the solo test's pretend friend
    static Trail trail;
    PlayerState me = {};
    strcpy_s(me.path, "1-Welcome.ShockPlayer");
    uint64_t t = 1000;
    me.location[2] = 500;
    PlayerState f = trail.Step(me, t, true);
    check(!trail.ready, "it waits until you have walked a little");
    float highest = 0;
    for (int i = 0; i < 30; ++i) {
        me.location[0] += 10;
        bool jump = i >= 10 && i < 20;
        float in = (i - 10) * 0.05f + 0.2f;
        me.location[2] = jump ? 500 + 420 * in - 475 * in * in : 500.0f;
        f = trail.Step(me, t += 50, !jump);
    }
    check(trail.ready && f.location[0] < 60 && (std::abs(f.rotation[1]) < 10), "it appears where you were, facing you");
    static Trail other;  // the game never says "on the ground"
    PlayerState you = {};
    strcpy_s(you.path, "1-Welcome.ShockPlayer");
    you.location[2] = 500;
    float top = 0;
    uint64_t u = 1000;
    for (int i = 0; i < 400; ++i) {
        float s = (i % 60) * 0.05f;  // a jump every 3 s: 420 up, pulled down at 950
        float up = 420 * s - 475 * s * s;
        you.location[0] += 10;
        you.location[2] = 500 + (up > 0 ? up : 0);
        PlayerState o = other.Step(you, u += 50, false);
        if (other.ready) top = std::fmax(top, o.location[2]);
    }
    check(other.ready && top < 502, "jumps are left out even if the game never reports the floor");
    float nearest = 1e9f, furthest = 0, fastest = 0, was = f.location[0];
    int turns = 0, lastSign = 0;
    bool backwards = false;
    for (int i = 0; i < 1200; ++i) {  // a minute of you standing still
        f = trail.Step(me, t += 50, true);
        float step = f.location[0] - was;
        was = f.location[0];
        highest = std::fmax(highest, f.location[2]);
        int sign = step > 0.1f ? 1 : step < -0.1f ? -1 : 0;
        if (sign && sign != lastSign) lastSign = sign, ++turns;
        if (sign < 0 && std::abs(f.rotation[1] - 32768) > 10) backwards = true;
        nearest = std::fmin(nearest, 300 - was), furthest = std::fmax(furthest, 300 - was), fastest = std::fmax(fastest, std::fabs(step));
    }
    check(turns >= 6 && nearest > 120 && nearest < 140 && furthest < 301 && furthest > 250, "it walks to and fro while you stand still");
    check(highest == 500, "and stays on the floor where you jumped");
    check(fastest < 20 && !backwards, "without jumping or walking backwards");
    float gap = 0;
    for (int i = 0; i < 400; ++i) {
        me.location[1] += 20.0f;
        f = trail.Step(me, t += 50, true);
    }
    gap = std::hypot(me.location[0] - f.location[0], me.location[1] - f.location[1]);
    printf("      gap after 20 s of running: %.0f\n", gap);
    check(gap < 800, "it keeps up when you run");
    for (int i = 0; i < 1200; ++i) f = trail.Step(me, t += 50, true);
    gap = std::hypot(me.location[0] - f.location[0], me.location[1] - f.location[1]);
    check(gap < 520, "and catches up with you along your own path");

    MotionTests(check);
    MotionTests(check, true);

    // what the friend is doing
    ActionWatch w;
    uint64_t n = 1000;
    w.Step("WeaponIdling", false, 0.5f, n);
    check(w.count == 0, "standing about is not an action");
    w.Step("WeaponFiring", false, 0.5f, n += 50);
    w.Step("WeaponFiring", false, 0.5f, n += 50);
    check(w.count == 1 && w.action == kShoot, "one shot is one action");
    for (int i = 0; i < 20; ++i) w.Step("WeaponFiring", false, 0.5f, n += 50);
    check(w.count == 3, "holding the trigger keeps firing");
    w.Step("WeaponIdling", false, 0.5f, n += 50);
    w.Step("WeaponFiring", true, 0.5f, n += 50);
    check(w.count == 4 && w.action == kMelee, "the wrench swings");
    w.Step("AbilityFiring", false, 0.5f, n += 50);
    check(w.action == kPlasmid, "plasmids");
    w.Step("InjectingEve", false, 0.5f, n += 50);
    check(w.action == kEveHypo, "an EVE hypo");
    uint8_t had = w.count;
    w.Step("WeaponIdling", false, 0.505f, n += 50);
    check(w.count == had, "a trickle of health is not a first aid kit");
    w.Step("WeaponIdling", false, 0.9f, n += 50);
    check(w.count == had + 1 && w.action == kHeal, "a first aid kit");
    w.Step("WeaponIdling", false, 0.3f, n += 50);
    check(w.count == had + 1, "being hurt is not healing");

    // rounds leaving the gun are the shots
    ActionWatch m;
    m.Step("WeaponFiring", false, 1, n, 30);
    uint8_t first = m.count;
    for (int i = 0; i < 10; ++i) m.Step("WeaponFiring", false, 1, n += 50, 30 - i / 2);
    check(static_cast<uint8_t>(m.count - first) == 4 && m.action == kShoot, "every round fired is one shot");
    m.Step("WeaponReloading", false, 1, n += 50, 26);
    m.Step("WeaponIdling", false, 1, n += 50, 30);
    check(static_cast<uint8_t>(m.count - first) == 5 && m.action == kReload, "reloading is not shooting");
    m.Step("WeaponIdling", false, 1, n += 50, -1);
    m.Step("WeaponIdling", false, 1, n += 50, 6);
    check(static_cast<uint8_t>(m.count - first) == 5, "nor is changing weapons");
    check(!strcmp(InHand(kNoWeapon, PlasmidOf("ElectricBoltAbility")), "ELECTRO BOLT") && !strcmp(InHand(kPistol, 1), "PISTOL") &&
          !*InHand(kNoWeapon, 0) && !*InHand(200, 200), "what is in the hands is named");
    check(WeaponOf("Pistol") == kPistol && WeaponOf("MachineGunAndStandardBullet") == kMachineGun &&
          WeaponOf("GrenadeLauncherAndFragGrenades") == kGrenadeLauncher && WeaponOf("ElectroBoltAbility") == kNoWeapon,
          "weapons are told apart by name");

    // bullets
    float gun[3] = {10, 0, 0}, way[3] = {1, 0, 0};
    Streak k;
    check(StreakAt(gun, way, 0, k) && k.tail[0] == 10 && k.head[0] > 10, "a bullet starts at the muzzle");
    check(StreakAt(gun, way, .05f, k) && k.tail[0] > 400 && k.head[0] - k.tail[0] < 261, "flies on");
    check(!StreakAt(gun, way, .5f, k), "and is gone");
    Streak bolt[kMostStreaks];
    int pieces = BoltAt(gun, way, .3f, bolt, kMostStreaks);
    bool joined = pieces > 4 && bolt[0].tail[0] == gun[0];
    for (int i = 1; i < pieces; ++i) joined &= memcmp(bolt[i].tail, i == pieces / 2 ? gun : bolt[i - 1].head, 12) == 0;
    check(joined && bolt[pieces - 1].head[0] > 800, "a plasmid's bolt goes from the hand to far away in one piece");
    check(!BoltAt(gun, way, 1, bolt, kMostStreaks) && !BoltAt(gun, way, .3f, bolt, 3), "it ends, and never overfills");

    // where the sign goes
    Camera cam = {{0, 0, 0}, {0, 0, 0}, 75};
    float sx, sy, deep, ahead[3] = {500, 0, 0}, right[3] = {500, 200, 0}, above[3] = {500, 0, 200}, back[3] = {-500, 0, 0};
    check(OnScreen(cam, ahead, 16 / 9.f, sx, sy, deep) && std::fabs(sx - .5f) < .001f && std::fabs(sy - .5f) < .001f,
          "straight ahead is the middle of the screen");
    check(OnScreen(cam, right, 16 / 9.f, sx, sy, deep) && sx > .55f && std::fabs(sy - .5f) < .001f, "right is right");
    float wide = sx;
    check(OnScreen(cam, right, 4 / 3.f, sx, sy, deep) && std::fabs(sx - wide) < .001f &&
          std::fabs(sx - (.5f + .5f * .4f / std::tan(75 * 3.14159265f / 360))) < .001f, "the setting is the angle from side to side");
    check(OnScreen(cam, above, 4 / 3.f, sx, sy, deep), "above, on an old screen");
    float tall = .5f - sy;
    check(OnScreen(cam, above, 16 / 9.f, sx, sy, deep) && std::fabs((.5f - sy) / tall - 4 / 3.f) < .001f,
          "a wider screen shows less above and below");
    check(OnScreen(cam, above, 16 / 9.f, sx, sy, deep) && sy < .4f, "up is up");
    check(!OnScreen(cam, back, 16 / 9.f, sx, sy, deep), "behind is nowhere");
    {
        float r, d;
        OffScreen(cam, back, r, d);
        check(d > .9f, "the arrow to what is behind points down");
        OffScreen(cam, right, r, d);
        check(r > .9f, "and to the right for what is there");
    }
    cam.rotation[2] = 16384;  // lying on the right side
    check(OnScreen(cam, above, 4 / 3.f, sx, sy, deep) && sx < .4f && std::fabs(sy - .5f) < .001f, "a tilted view: what is above is off to the left");
    cam.rotation[2] = 0;
    cam.rotation[1] = 16384;  // a quarter turn, to face +Y
    float side[3] = {0, 500, 0};
    check(OnScreen(cam, side, 16 / 9.f, sx, sy, deep) && std::fabs(sx - .5f) < .001f, "it follows the camera's turn");
    cam.rotation[1] = 0;
    cam.rotation[0] = 8192;   // looking up
    float high[3] = {500, 0, 500};
    check(OnScreen(cam, high, 16 / 9.f, sx, sy, deep) && std::fabs(sy - .5f) < .001f, "and looking up");

    printf("%d failure(s)\n", failures);
    return failures;
}
