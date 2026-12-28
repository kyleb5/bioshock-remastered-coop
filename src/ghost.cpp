#include "ghost.h"
#include "world.h"
#include "friendtag.h"
#include "script.h"
#include "downed.h"
#include "lie.h"
#include "motion.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>

#ifdef BSCOOP_VIEWTEST
#include <cstdio>
std::atomic<int> g_testMesh{0};
extern uint32_t g_testDress;
extern bool g_testHold;
extern int g_testSet[7];  // weapon, action, stance, life, yaw, pitch, suit to show instead; -1 for the friend's own
extern uint8_t g_testCount;
#endif

namespace {

// Where each function sits in the image, and its first bytes.
struct Entry { uint32_t rva; unsigned char head[8]; };
const Entry kEntries[] = {
    {0x55AA10, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x83, 0xEC}},  // Spawn
    {0x55ABE0, {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x8B, 0xD1}},  // Destroy
    {0x5592D0, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C, 0x56, 0x8B}},  // SetLocation
    {0x5593D0, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x83, 0xEC}},  // SetRotation
    {0x557EC0, {0x55, 0x8B, 0xEC, 0x51, 0x56, 0x8B, 0x75, 0x08}},  // SetDrawType
    {0x5534D0, {0x55, 0x8B, 0xEC, 0x51, 0x56, 0x8B, 0x75, 0x08}},  // LinkMesh
    {0x557A40, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0x56, 0x8B}},  // SetCollision
    {0x52E4A0, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x56, 0x8B}},  // SetPhysics
    {0x5570E0, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x56, 0x8B}},  // PlayAnimationOnChannel
    {0x5572F0, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x56, 0x8B}},  // PlayAnimationOnChannelFlatEaseIn
    {0x554710, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C, 0x53, 0x56}},  // IsAnimationValid
    {0x37D490, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0x56, 0x8B}},  // RecreateActorAnimationMembers
    {0x553EC0, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x83, 0xEC}},  // AttachToBone
    {0x557DC0, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0x56, 0x8B}},  // SetStaticMesh
    {0x557900, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x83, 0xEC}},  // GetBoneCoords
};

}  // namespace

bool GhostEngine::Load(uint8_t* base)
{
    Exec* out[] = {&spawn, &destroy, &setLocation, &setRotation, &setDrawType, &linkMesh, &setCollision, &setPhysics,
                   &play, &playEased, &hasAnimation, &remakeAnimator,
                   &attach, &setStaticMesh, &boneCoords};
    for (size_t i = 0; i < sizeof kEntries / sizeof kEntries[0]; ++i) {
        uint8_t* at = base + kEntries[i].rva;
        __try {
            if (memcmp(at, kEntries[i].head, sizeof kEntries[i].head) != 0) return false;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
        *out[i] = reinterpret_cast<Exec>(at);
    }
    return true;
}

// Spawn(class, owner, tag, location, rotation, no-collision-fail, label). The
// body is as low as the floor, so touching something must not refuse it.
uint32_t GhostSpawn(const GhostEngine& e, uint32_t context, uint32_t cls, const float at[3], const int rot[3])
{
    Code c;
    c.Object(cls).Op(kNothing).Op(kNothing).Vector(at).Rotator(rot).Op(kTrue).Op(kNothing);
    uint32_t body = 0;
    Run(e.spawn, context, c, &body);
    return body;
}

void GhostDress(const GhostEngine& e, uint32_t body, uint32_t mesh)
{
    uint32_t result[4] = {};
    Code solid;  // nothing should bump into it or be stopped by it
    solid.Op(kFalse).Op(kFalse).Op(kFalse);
    Run(e.setCollision, body, solid, result);
    Code still;
    still.Op(kByte).Op(0);  // PHYS_None
    Run(e.setPhysics, body, still, result);
    Code link;
    link.Object(mesh);
    Run(e.linkMesh, body, link, result);
    Code draw;
    draw.Op(kByte).Op(2);  // DT_Mesh
    Run(e.setDrawType, body, draw, result);
}

void GhostMove(const GhostEngine& e, uint32_t body, const float at[3], const int rot[3])
{
    uint32_t result[4] = {};
    Code place;
    place.Vector(at).Op(kTrue);  // straight there, without testing for walls
    Run(e.setLocation, body, place, result);
    Code turn;
    turn.Rotator(rot);
    Run(e.setRotation, body, turn, result);
}

bool GhostHasAnimation(const GhostEngine& e, uint32_t body, int name)
{
    uint32_t result[4] = {};
    Code c;
    c.Name(name);
    Run(e.hasAnimation, body, c, result);
    return result[0] != 0;
}

bool GhostPlay(const GhostEngine& e, uint32_t body, int name, float ease, int channel, int flags)
{
    uint32_t handle[4] = {};
    Code c;
    c.Int(channel).Name(name);
    if (ease > 0) c.Float(ease);
    c.Int(flags);
    Run(ease > 0 ? e.playEased : e.play, body, c, handle);
    return handle[0] != 0;
}

void GhostDestroy(const GhostEngine& e, uint32_t body)
{
    uint32_t result[4] = {};
    Code none;
    Run(e.destroy, body, none, result);
}

// A weapon in the body's hand. The game's own thugs carry theirs as a still model.
bool GhostArm(const GhostEngine& e, uint32_t body, uint32_t weapon, const GhostModel& m, int bone)
{
    uint32_t result[4] = {};
    if (m.still) {
        Code solid, still, shape, draw;
        solid.Op(kFalse).Op(kFalse).Op(kFalse);
        Run(e.setCollision, weapon, solid, result);
        still.Op(kByte).Op(0);
        Run(e.setPhysics, weapon, still, result);
        shape.Object(m.object);
        Run(e.setStaticMesh, weapon, shape, result);
        draw.Op(kByte).Op(8);  // DT_StaticMesh
        Run(e.setDrawType, weapon, draw, result);
    } else {
        GhostDress(e, weapon, m.object);
    }
    Code c;
    c.Object(weapon).Name(bone);
    result[0] = 0;
    Run(e.attach, body, c, result);
    return result[0] != 0;
}

bool GhostBone(const GhostEngine& e, uint32_t body, int bone, float at[3])
{
    float coords[16] = {};
    Code c;
    c.Name(bone).Op(kFalse);
    Run(e.boneCoords, body, c, coords);
    memcpy(at, coords, 12);
    return coords[0] != 0 || coords[1] != 0 || coords[2] != 0;
}

// ---- the bones -------------------------------------------------------------

namespace {

// The engine's pose object (actor + 0x3FC) samples the playing animations into a
// list of bones, each relative to its parent, and then makes the final pose from
// it. The friend's body gets its own copy of that object's function table, so the
// list can be changed in between and nobody else's body is touched.
constexpr uint32_t kPoseAt = 0x3FC, kPoseTable = 0x11A926E0 - 0x10900000, kSample = 0x10EAA1B0 - 0x10900000;
constexpr int kTableSize = 0xE0 / 4, kSampleSlot = 0xA8 / 4;
using SampleBones = uint8_t(__thiscall*)(void* pose, void* out);
SampleBones g_sample = nullptr;
void* g_table[kTableSize + 1];

struct Skeleton { uint32_t v[11]; };  // +0C parents, +18 bones (name first), +1C how many, +24 rest pose

const Skeleton* SkeletonOf(const void* pose)
{
    uint32_t a = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(pose) + 0x10);
    return a ? *reinterpret_cast<const Skeleton* const*>(a + 0x1C) : nullptr;
}

uint8_t __fastcall SampleThenPose(void* pose, void*, void* out);

// False if the body has no pose object of the kind expected (yet).
bool TakeBones(uint32_t body)
{
    uint8_t* pose = *reinterpret_cast<uint8_t**>(body + kPoseAt);
    if (!pose) return false;
    void**& table = *reinterpret_cast<void***>(pose);
    if (table == g_table + 1) return true;
    auto base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    if (reinterpret_cast<uint8_t*>(table) != base + kPoseTable || table[kSampleSlot] != base + kSample) return false;
    memcpy(g_table, table - 1, sizeof g_table);  // with the type information in front
    g_sample = reinterpret_cast<SampleBones>(table[kSampleSlot]);
    g_table[1 + kSampleSlot] = reinterpret_cast<void*>(&SampleThenPose);
    table = g_table + 1;
    return true;
}

#ifdef BSCOOP_VIEWTEST
FILE* g_boneFile = nullptr;
int g_boneFrames = 0;

void BonesOut(const Skeleton* s, const float* bones)
{
    if (!g_boneFile) return;
    int n = static_cast<int>(s->v[7]);
    fprintf(g_boneFile, "F %llu", GetTickCount64());
    for (int i = 0; i < n * 12; ++i) if (i % 12 < 8 && i % 12 != 3) fprintf(g_boneFile, " %.5g", bones[i]);
    fprintf(g_boneFile, "\n");
    if (--g_boneFrames <= 0) fclose(g_boneFile), g_boneFile = nullptr, Log("bot: bones written");
}
#endif

std::mutex g_poseLock;    // the game may draw from another thread
rig::Skeleton g_skeleton;
rig::Pose g_pose;
bool g_posed = false;     // g_pose is what the body should be doing

// Learns the bones of the body's model. The offsets and names are the game's own.
bool Learn(const Skeleton* s)
{
    auto names = reinterpret_cast<const uint32_t*>(s->v[6]);
    return g_skeleton.Bind(static_cast<int>(s->v[7]), reinterpret_cast<const int16_t*>(s->v[3]), reinterpret_cast<const rig::Bone*>(s->v[9]),
                           [&](int i) { return reinterpret_cast<const char*>(names[i * 2] & ~1u); });
}

uint8_t __fastcall SampleThenPose(void* pose, void*, void* out)
{
    uint8_t ok = g_sample(pose, out);
    float* bones = *static_cast<float**>(out);
    const Skeleton* s = SkeletonOf(pose);
    if (!ok || !bones || !s) return ok;
#ifdef BSCOOP_VIEWTEST
    BonesOut(s, bones);
    if (g_testHold) return ok;
#endif
    std::lock_guard<std::mutex> hold(g_poseLock);
    if (g_posed && g_skeleton.count == static_cast<int>(s->v[7])) g_skeleton.Solve(g_pose, reinterpret_cast<rig::Bone*>(bones));
    return ok;
}

}  // namespace

// ---- the body itself ------------------------------------------------------

namespace {

// The engine only works out a body's bones while something plays on it. This is a
// still picture every level has; what is seen comes from motion.h.
const char* const kStill[] = {"DeathPoses", "GetHealthLoop", "MG_ShockedLOOP"};  // the last for the suit
constexpr int kStills = sizeof kStill / sizeof kStill[0];

// What each weapon looks like, best first. The game's third-person ones are still
// models; the rest are those from the player's own view.
const struct { uint8_t weapon; bool still; const char* model; } kModels[] = {
    {kWrench, true, "WP_AI_Wrench.WP_AI_Wrench"}, {kWrench, true, "WP_Wrench.WP_WrenchMesh"},
    {kPistol, false, "WP_Pistol.WP_PistolMesh"},  // WP_AI_Pistol points back along the arm from this bone
    {kMachineGun, true, "WP_AI_TommyGun.WP_AI_TommyGun"}, {kMachineGun, false, "WP_TommyGun.TommyGunMESH"},
    {kShotgun, false, "WP_Shotgun.WP_ShotgunMesh"}, {kGrenadeLauncher, false, "WP_GrenadeLauncher.WP_GrenadeLauncherMesh"},
    {kCrossbow, false, "WP_Crossbow.WP_CrossbowMesh"}, {kChemThrower, false, "WP_ChemicalThrower.WP_ChemicalThrowerMesh"},
    {kNeedle, false, "WP_GathererGun.PlayerGathererGunMesh"},  // only in the last level
};
// Where a splicer holds it, best first.
constexpr int kGrips = 3;
const char* const kGripNames[kGrips] = {"Rgrip", "Dummy_GunParent", "Bip01_R_Hand"};

// What the body holds up while using one, best first.
const char* const kHypoModels[] = {"PU_Hypo.Med"};
const char* const kKitModels[] = {"PU_Hypo.Medpack", "PU_Hypo.Med"};

struct Request {
    int stills[kStills] = {-1, -1, -1};
    int grips[kGrips] = {-1, -1, -1};
    GhostModel model = {}, hypo = {}, kit = {};
    uint32_t flash = 0, cast[2] = {};  // the muzzle flash; at the hand and at the target of the plasmid held
    bool want = false, inside = false;
    PlayerState at = {};
    uint32_t player = 0, cls = 0, mesh = 0;
    int scale = -1, trace = -1;  // the names SetDrawScale and FastTrace
};

std::mutex g_lock;
Request g_request;

// game thread only
uint32_t g_body = 0, g_bodyIndex = 0, g_bodyClass = 0, g_player = 0;
ULONGLONG g_playerSince = 0, g_retryAt = 0;
bool g_broken = false, g_unseen = false;
uint32_t g_unseenArm = 0;
DWORD g_gameThread = 0;
float g_at[3], g_yaw = 0, g_speed[2];  // where the body is drawn, eased towards the latest report
rig::Motion g_motion;
rig::Bone g_bones[rig::Skeleton::kMost];  // where each one is, in the body's own space
int g_actionSeen = -1;
std::mutex g_headLock;
float g_head[3], g_middle[3];
bool g_headShown = false;

// The first of these the loaded level has is what the friend looks like.
const char* const kMeshes[] = {
    "AggressorBabyJane.CorpseMale",  // an ordinary man, and every level has him
    "AggressorBabyJane.Agg_Toasty_Mesh",
};
// The Big Daddy suit the player wears late in the game: the one whose hands are
// free. Both levels where it is worn have it.
const char* const kSuitMesh = "ProtectorRosie.ProtectorRosie";
// The model hangs from its middle, 82 above its feet (the height the game gives
// splicers); the player's position is 68 above the floor.
constexpr float kMiddle = 82.0f, kRaise = kMiddle - kStandingHeight;

// The weapon in the hand, and what comes out of it.
uint32_t g_arm = 0, g_armIndex = 0, g_armClass = 0, g_armModel = 0;
int g_grip = -1;
struct Spark { uint32_t object, index, cls; uint64_t until; float at[3], step[3]; };
Spark g_sparks[20];

void PutAway(const GhostEngine& e)
{
    if (g_arm && ObjectAt(g_armIndex) == g_arm && ClassOf(g_arm) == g_armClass) GhostDestroy(e, g_arm);
    g_arm = g_armModel = 0;
}

void Drop(const GhostEngine& e, Spark& s)
{
    if (s.object && ObjectAt(s.index) == s.object && ClassOf(s.object) == s.cls) GhostDestroy(e, s.object);
    s = Spark();
}

void Launch(const GhostEngine& e, uint32_t cls, uint32_t player, const float at[3], const int rot[3], float speed, uint64_t lasts)
{
    if (!cls) return;
    for (Spark& s : g_sparks) {
        if (s.object) continue;
        uint32_t o = GhostSpawn(e, player, cls, at, rot);
        if (!o) return;
        constexpr float kTurn = 6.2831853f / 65536.0f;
        float pitch = static_cast<int16_t>(rot[0]) * kTurn, yaw = static_cast<int16_t>(rot[1]) * kTurn;
        s = {o, ObjectIndex(o), ClassOf(o), GetTickCount64() + lasts, {at[0], at[1], at[2]},
             {std::cos(pitch) * std::cos(yaw) * speed, std::cos(pitch) * std::sin(yaw) * speed, std::sin(pitch) * speed}};
        return;
    }
}

void MoveSparks(const GhostEngine& e, float seconds, uint64_t now)
{
    for (Spark& s : g_sparks) {
        if (!s.object) continue;
        if (now >= s.until || ObjectAt(s.index) != s.object || ClassOf(s.object) != s.cls) {
            Drop(e, s);
            continue;
        }
        if (s.step[0] == 0 && s.step[1] == 0 && s.step[2] == 0) continue;
        for (int i = 0; i < 3; ++i) s.at[i] += s.step[i] * seconds;
        uint32_t result[4] = {};
        Code place;
        place.Vector(s.at).Op(kTrue);
        Run(e.setLocation, s.object, place, result);
    }
}

// Bullets in the air. The game's own tracer effects show nothing when spawned
// on their own, so the overlay draws these.
struct Shot { float from[3], way[3]; LONGLONG at; float reach; };
Shot g_shots[8];
int g_nextShot = 0;
Shot g_bolt;  // the last plasmid
std::mutex g_shotLock;

LONGLONG Ticks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }

// How far each barrel reaches beyond the hand.
float Barrel(uint8_t weapon)
{
    switch (weapon) {
        case kMachineGun: return 50;
        case kShotgun: return 75;
        case kGrenadeLauncher: return 52;
        case kCrossbow: return 45;
        default: return 30;
    }
}

// A shot: the flash at the muzzle and a streak along where the friend looks.
void Fire(const GhostEngine& e, const Request& r)
{
    float hand[3];
    if (g_grip < 0 || !GhostBone(e, g_body, g_grip, hand)) return;
    constexpr float kTurn = 6.2831853f / 65536.0f;
    const float kMuzzle = Barrel(r.at.weapon);
    int aim[3] = {r.at.rotation[0], r.at.rotation[1], 0};
    float pitch = static_cast<int16_t>(aim[0]) * kTurn, yaw = static_cast<int16_t>(aim[1]) * kTurn;
    float muzzle[3] = {hand[0] + std::cos(pitch) * std::cos(yaw) * kMuzzle, hand[1] + std::cos(pitch) * std::sin(yaw) * kMuzzle,
                       hand[2] + std::sin(pitch) * kMuzzle + 6};
    if (r.at.weapon != kCrossbow && r.at.weapon != kChemThrower) Launch(e, r.flash, r.player, muzzle, aim, 0, 120);
    if (r.at.weapon == kChemThrower || r.at.weapon == kGrenadeLauncher) return;
    std::lock_guard<std::mutex> hold(g_shotLock);
    Shot& s = g_shots[g_nextShot++ % 8];
    memcpy(s.from, muzzle, sizeof s.from);
    s.way[0] = std::cos(pitch) * std::cos(yaw), s.way[1] = std::cos(pitch) * std::sin(yaw), s.way[2] = std::sin(pitch);
    s.at = Ticks();
}

// From the body's own space to the level's.
void InLevel(rig::V p, float out[3])
{
    float yaw = g_yaw * 6.2831853f / 65536.0f, c = std::cos(yaw), s = std::sin(yaw);
    out[0] = g_at[0] + p.x * c - p.y * s;
    out[1] = g_at[1] + p.x * s + p.y * c;
    out[2] = g_at[2] - kMiddle + p.z;
}

// The game's own effects for each plasmid, in the order of kPlasmids: in the hand, and where it lands.
const struct { const char *hand, *there; } kCasts[] = {
    {"", ""}, {"ElectricBurst_Smaller", "HitSpang_ElectroBolt"}, {"IncinerateSnap", "IncinerateStart"}, {"TK_Burst", ""},
    {"CryoShardMuzzleFX", "CryoShardImpact_Gen"}, {"InsectSpawn", ""}, {"EnrageImpact", "EnrageImpact"}, {"DecoyForm", "DecoyForm"},
    {"BeaconImpact", "BeaconImpact"}, {"SpringBoard_Set", "SpringBoard_Set"}, {"AirBlastParticle", "AirBlastHit"}, {"FriendImpact", "FriendImpact"}};
static_assert(sizeof kCasts / sizeof *kCasts == kPlasmidKinds, "one for each plasmid");

// How far it is open along a look, up to `most`: the nearest wall, floor or door.
float Reach(uint32_t body, int trace, const float from[3], const float way[3], float most)
{
    float open = 0, shut = most;
    for (int i = 0; i < 9; ++i) {
        const float away = i ? (open + shut) / 2 : most;
        float to[3];
        for (int k = 0; k < 3; ++k) to[k] = from[k] + way[k] * away;
        uint32_t clear[64] = {};
        if (trace < 0 || (ScriptCall(body, trace, Code().Vector(to).Vector(from), clear) && clear[0])) open = away;
        else shut = away;
        if (open == most) break;
    }
    return open;
}

// What leaves the left hand, where the body's throw ends.
void Cast(const GhostEngine& e, const Request& r)
{
    float from[3], way[3];
    {
    constexpr float kTurn = 6.2831853f / 65536.0f;
    float pitch = static_cast<int16_t>(r.at.rotation[0]) * kTurn, yaw = static_cast<int16_t>(r.at.rotation[1]) * kTurn;
    std::lock_guard<std::mutex> hold(g_shotLock);
    Shot& s = g_bolt;
    s.way[0] = std::cos(pitch) * std::cos(yaw), s.way[1] = std::cos(pitch) * std::sin(yaw), s.way[2] = std::sin(pitch);
    InLevel(rig::Shoulders(g_pose), s.from);  // where the arm will be once it is out
    s.from[0] += s.way[0] * 55 + std::sin(yaw) * 10;
    s.from[1] += s.way[1] * 55 - std::cos(yaw) * 10;
    s.from[2] += s.way[2] * 55 + 4;
    s.at = 0;
    memcpy(from, s.from, sizeof from), memcpy(way, s.way, sizeof way);
    }
    if (r.at.plasmid == 1) {  // only one of them is lightning; it goes as far as the way is open
        const float reach = (std::max)(60.0f, Reach(g_body, r.trace, from, way, 3000));
        std::lock_guard<std::mutex> hold(g_shotLock);
        g_bolt.reach = reach, g_bolt.at = Ticks();
    }
    const int aim[3] = {r.at.rotation[0], r.at.rotation[1], 0};
    Launch(e, r.cast[0], r.player, from, aim, 0, 900);
    if (r.cast[1]) {
        const float away = Reach(g_body, r.trace, from, way, 3000);
        const float there[3] = {from[0] + way[0] * (away - 12), from[1] + way[1] * (away - 12), from[2] + way[2] * (away - 12)};
        const int back[3] = {-aim[0], aim[1] + 32768, 0};
        if (away > 40 && away < 2999) Launch(e, r.cast[1], r.player, there, back, 0, 1500);
    }
    Log("body: plasmid %d cast, effects %s and %s", r.at.plasmid, r.cast[0] ? "shown" : "not here", r.cast[1] ? "shown" : "none");
}

// Puts what the friend holds into the body's hand.
void Hold(const GhostEngine& e, const Request& r)
{
    if (g_arm && (ObjectAt(g_armIndex) != g_arm || ClassOf(g_arm) != g_armClass)) g_arm = g_armModel = 0;
    const GhostModel want = g_motion.prop == rig::Motion::TheWeapon ? r.model : g_motion.prop == rig::Motion::EveHypo ? r.hypo
                          : g_motion.prop == rig::Motion::FirstAid ? r.kit : GhostModel{};
    if (want.object == g_armModel) return;
    PutAway(e);
    g_armModel = want.object;  // also when it fails: not again until it changes
    if (!g_armModel) return;
    int rot[3] = {0, static_cast<int>(g_yaw) & 0xFFFF, 0};
    uint32_t arm = GhostSpawn(e, r.player, r.cls, g_at, rot);
    if (!arm) return;
    g_arm = arm;
    g_armIndex = ObjectIndex(arm);
    g_armClass = ClassOf(arm);
    bool held = false;
    for (int i = 0; i < kGrips && !held; ++i) {
        float at[3];
        if (r.grips[i] < 0 || !GhostBone(e, g_body, r.grips[i], at)) continue;
        held = GhostArm(e, g_body, arm, want, r.grips[i]);
        if (held) g_grip = r.grips[i], Log("body: weapon %d held at %s (%.0f from its middle)", r.at.weapon, kGripNames[i],
                                          std::hypot(std::hypot(at[0] - g_at[0], at[1] - g_at[1]), at[2] - g_at[2]));
    }
    if (held && want.object == r.kit.object && r.scale >= 0) {  // the game shows these at a fifth of the model's size
        Code fifth;
        fifth.Float(0.2f);
        ScriptCall(arm, r.scale, fifth);
    }
    if (!held) {
        Log("body: could not hold weapon %d", r.at.weapon);
        PutAway(e);
        g_armModel = want.object;
    }
}

bool Alive() { return g_body && ObjectAt(g_bodyIndex) == g_body && ClassOf(g_body) == g_bodyClass; }

// What leaves the friend's hands: shots and plasmids.
void ShowAction(const GhostEngine& e, const Request& r)
{
    const PlayerState& s = r.at;
    if (g_actionSeen < 0) g_actionSeen = s.actionCount;  // done before the body was here
    if (g_actionSeen == s.actionCount) return;
    g_actionSeen = s.actionCount;
    if (s.action == kShoot) Fire(e, r);
    if (s.action == kPlasmid) Cast(e, r);
}

// A body that has just been dressed: something has to play on it.
void StartAnimating(const GhostEngine& e, const Request& r)
{
    g_motion.Forget();
    g_speed[0] = g_speed[1] = 0;
    g_actionSeen = -1;
    {
        std::lock_guard<std::mutex> hold(g_poseLock);
        g_posed = false;
        g_skeleton.count = 0;
    }
    for (int pass = 0; pass < 2; ++pass) {
        for (int name : r.stills)
            if (name >= 0 && GhostHasAnimation(e, g_body, name) && GhostPlay(e, g_body, name, 0)) return;
        if (pass) break;
        uint32_t result[4] = {};  // no animation player yet: ask for one
        Code make;
        make.Int(4);  // Engine.Actor.kDAC_AnimationChannelAdapter
        Run(e.remakeAnimator, g_body, make, result);
    }
    Log("body: nothing plays on it here");
}

// Moves the body's limbs on by one frame.
void Animate(const Request& r, float seconds)
{
    if (!TakeBones(g_body)) return;
    if (!g_skeleton.count) {
        const Skeleton* s = SkeletonOf(*reinterpret_cast<void**>(g_body + kPoseAt));
        std::lock_guard<std::mutex> hold(g_poseLock);
        if (!s || !Learn(s)) {
            static bool said = false;
            if (!said) Log("body: its bones are not the ones the mod knows");
            said = true;
            return;
        }
        Log("body: moving its %d bones", g_skeleton.count);
    }
    float yaw = g_yaw * 6.2831853f / 65536.0f, c = std::cos(yaw), s = std::sin(yaw);
    rig::Seen seen;
    seen.ahead = g_speed[0] * c + g_speed[1] * s;
    seen.right = g_speed[1] * c - g_speed[0] * s;
    seen.yaw = g_yaw * 360 / 65536;
    seen.pitch = static_cast<int16_t>(r.at.rotation[0]) * 360.0f / 65536;
    seen.crouched = r.at.stance == kCrouched;
    seen.inAir = r.at.stance == kInAir;
    seen.weapon = r.at.weapon;
    seen.action = r.at.action;
    seen.count = r.at.actionCount;
    seen.life = r.at.life;
    rig::Pose pose = g_motion.Step(seconds, seen);
    static rig::Bone out[rig::Skeleton::kMost];
    g_skeleton.Solve(pose, out, g_bones);
    std::lock_guard<std::mutex> hold(g_poseLock);
    g_pose = pose;
    g_posed = true;
}

// The ground under a body lying down: it is laid along the slope or the stairs, or
// its head or feet would be inside them. Only "is this line clear" is asked.
struct Ground { float raise = 0, pitch = 0, roll = 0; };  // the angles as tangents

Ground GroundUnder(uint32_t body, int trace, const float at[3], float yaw)
{
    const float turn = yaw * 3.14159265f / 32768, c = std::cos(turn), s = std::sin(turn);
    constexpr float kUp = 60, kAlong = 65, kAcross = 26;
    auto clear = [&](const float a[3], const float b[3]) {
        uint32_t open[64] = {};
        return ScriptCall(body, trace, Code().Vector(b).Vector(a), open) && open[0];
    };
    const float over[3] = {at[0], at[1], at[2] + kUp};
    auto height = [&](float ahead, float right, float& z) {  // of the ground there, as seen from here
        float top[3] = {at[0] + ahead * c - right * s, at[1] + ahead * s + right * c, at[2] + kUp}, low[3] = {top[0], top[1], at[2] - kUp};
        if (!clear(over, top) || clear(top, low)) return false;  // a wall or a drop
        float open = 0, shut = 2 * kUp;
        for (int i = 0; i < 8; ++i) {
            low[2] = top[2] - (open + shut) / 2;
            (clear(top, low) ? open : shut) = (open + shut) / 2;
        }
        z = kUp - (open + shut) / 2;
        return true;
    };
    float mid = 0, front = 0, back = 0, left = 0, right = 0;
    if (!height(0, 0, mid)) return {};
    auto slope = [&](bool a, float up, bool b, float down, float apart) {
        float t = a && b ? (up - down) / (2 * apart) : a ? (up - mid) / apart : b ? (mid - down) / apart : 0;
        return rig::Clamp(t, -0.7f, 0.7f);
    };
    const bool f = height(kAlong, 0, front), k = height(-kAlong, 0, back), rt = height(0, kAcross, right), l = height(0, -kAcross, left);
    Ground g;
    g.pitch = slope(f, front, k, back, kAlong);
    g.roll = slope(rt, right, l, left, kAcross);
    if (f && k) g.raise = rig::Clamp((front + back) / 2 - mid, 0, 25);  // in a hollow or across an edge
    return g;
}

// Beside the wall it fell against, not in it. Asked once for each place somebody falls.
Lay LayHere(uint32_t body, int trace, const float at[3], float yaw)
{
    const float way = yaw * 3.14159265f / 32768, c = std::cos(way), s = std::sin(way);
    const float knee = at[2] - kMiddle + 50;  // over steps, under tables' tops
    return LayOut([&](float angle, float ahead, float right) {
        const float from[3] = {at[0] + ahead * c - right * s, at[1] + ahead * s + right * c, knee}, to[3] = {std::cos(way + angle), std::sin(way + angle), 0};
        return Reach(body, trace, from, to, 130);
    });
}

void Draw(const GhostEngine& e, uint32_t actor, int how)
{
    uint32_t result[4] = {};
    Code draw;
    draw.Op(kByte).Op(static_cast<uint8_t>(how));
    Run(e.setDrawType, actor, draw, result);
}

// The weapon and the effects are apart from the body: when the game stumbles over one
// of those, it rests a little and the body walks on.
bool g_sweepAgain = false;  // something may have been left standing; see Sweep
enum Extra { kInHand, kFromHand, kSparks, kExtras };
ULONGLONG g_restUntil[kExtras];
int ExtraFault(EXCEPTION_POINTERS* p, Extra which)
{
    static const char* const kWhat[] = {"the weapon in the hand", "a shot or plasmid", "an effect in the air"};
    static int faults[kExtras];
    const int n = ++faults[which];
    const uint32_t at = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p->ExceptionRecord->ExceptionAddress)),
                   game = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    if (n <= 40) Log("body: the game faulted (0x%08lX) at %08X, or game+%X, over %s; the body goes on", p->ExceptionRecord->ExceptionCode, at, at - game, kWhat[which]);
    g_restUntil[which] = GetTickCount64() + (n < 20 ? 2000 : 60000);
    if (which == kInHand) g_arm = g_armModel = 0, g_grip = -1, g_sweepAgain = true;
    if (which != kInHand) for (Spark& k : g_sparks) k = Spark();
    return EXCEPTION_EXECUTE_HANDLER;
}
void Apart(Extra which, const GhostEngine& e, const Request& r, float seconds, ULONGLONG now)
{
    if (now < g_restUntil[which]) return;
    __try {
        if (which == kInHand) Hold(e, r);
        else if (which == kFromHand) ShowAction(e, r);
        else MoveSparks(e, seconds, now);
    } __except (ExtraFault(GetExceptionInformation(), which)) {
    }
}

void Act(const Request& r, float seconds)
{
    static GhostEngine engine;
    static int loaded = -1;
    if (loaded < 0) {
        loaded = engine.Load(reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr)));
        if (!loaded) Log("body: this game build is not the one the mod knows");
    }
    if (!loaded) return;

    ULONGLONG now = GetTickCount64();
    if (r.player != g_player) {  // another level or a reload: the old body went with it
        g_player = r.player;
        g_playerSince = now;
        g_body = g_arm = g_armModel = 0;
        for (Spark& s : g_sparks) s = Spark();
    }
    if (g_body && !Alive()) g_body = 0;
    static uint32_t dressed = 0;
    if (g_body && r.want && r.mesh && r.mesh != dressed) {  // the suit goes on or comes off
        // A new body at once: the game keeps drawing the old model on this one.
        PutAway(engine);
        GhostDestroy(engine, g_body);
        g_body = 0;
        g_retryAt = 0;
        Log("body: now %s", r.at.suit ? "in the suit" : "without the suit");
    }
    Apart(kSparks, engine, r, seconds, now);
    if (!g_body && g_armModel) PutAway(engine);
    if (!r.want) {
        if (g_body) {
            PutAway(engine);
            for (Spark& s : g_sparks) Drop(engine, s);
            GhostDestroy(engine, g_body);
            g_body = 0;
            Log("body: removed");
        }
        return;
    }
    if (!r.player || !r.cls || !r.mesh || now - g_playerSince < 3000) return;  // let the level settle

    float at[3] = {r.at.location[0], r.at.location[1], r.at.location[2] + kRaise};
    int rot[3] = {0, r.at.rotation[1], 0};
    static bool placed = false;
    static float fellAt[3];
    static int fellYaw = 0;
    static Lay lay_;
    if (g_body && LifeDown(r.at.life) && r.trace >= 0) {
        if (!placed || std::hypot(std::hypot(at[0] - fellAt[0], at[1] - fellAt[1]), at[2] - fellAt[2]) > 12) {
            if (!placed) fellYaw = rot[1];
            memcpy(fellAt, at, sizeof fellAt), placed = true;
            lay_ = LayHere(g_body, r.trace, fellAt, static_cast<float>(fellYaw));
            if (lay_.turn || lay_.ahead || lay_.right)
                Log("body: lies clear of a wall, turned %.0f degrees, %.0f ahead, %.0f aside", lay_.turn * 57.3f, lay_.ahead, lay_.right);
        }
        const float way = fellYaw * 3.14159265f / 32768 + lay_.turn;
        at[0] += lay_.ahead * std::cos(way) - lay_.right * std::sin(way), at[1] += lay_.ahead * std::sin(way) + lay_.right * std::cos(way);
        rot[1] = static_cast<int>(way * 10430.378f);
    } else placed = false;
    if (g_body) {
        // Reports come 20 times a second or less; glide between them.
        float d[3] = {at[0] - g_at[0], at[1] - g_at[1], at[2] - g_at[2]};
        float part = 1.0f - std::exp(-10.0f * seconds);
        bool jump = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 400.0f * 400.0f;  // a door, a lift, a respawn
        if (jump) part = 1.0f;
        // Gliding stays a tenth of a second behind: on a lift the feet would be in its floor.
        static float rise = 0;
        const bool stands = r.at.stance != kInAir && !LifeDown(r.at.life);
        if (stands && !jump) d[2] += std::fmax(-15.0f, std::fmin(15.0f, rise * 0.1f));
        if (seconds > 0.0001f) rise += ((jump || !stands ? 0 : d[2] * part / seconds) - rise) * (1.0f - std::exp(-3.0f * seconds));
        for (int i = 0; i < 3; ++i) g_at[i] += d[i] * part;
        g_yaw += static_cast<int16_t>(rot[1] - static_cast<int>(g_yaw)) * part;
        if (seconds > 0.0001f) {
            for (int i = 0; i < 2; ++i) g_speed[i] += ((jump ? 0 : d[i] * part / seconds) - g_speed[i]) * (1.0f - std::exp(-12.0f * seconds));
        }
        static Ground under, laid;
        static float askedAt[3], askedYaw = 0;
        static bool lay = false;
        const bool lies = LifeDown(r.at.life);
        if (lies && r.trace >= 0 && (!lay || std::hypot(std::hypot(g_at[0] - askedAt[0], g_at[1] - askedAt[1]), g_at[2] - askedAt[2]) > 8 ||
                                   std::abs(static_cast<int16_t>(static_cast<int>(g_yaw - askedYaw))) > 1500)) {
            const float floor[3] = {g_at[0], g_at[1], g_at[2] - kMiddle};
            under = GroundUnder(g_body, r.trace, floor, g_yaw);
            memcpy(askedAt, g_at, sizeof askedAt);
            askedYaw = g_yaw;
        }
        lay = lies;
        const float ease = 1.0f - std::exp(-(lies ? 6.0f : 4.0f) * seconds);
        laid.raise += ((lies ? under.raise : 0) - laid.raise) * ease;
        laid.pitch += ((lies ? under.pitch : 0) - laid.pitch) * ease;
        laid.roll += ((lies ? under.roll : 0) - laid.roll) * ease;
        constexpr float kTurns = 32768 / 3.14159265f;
        const float pitch = std::atan(laid.pitch), roll = -std::atan(laid.roll), way = g_yaw / kTurns;
        int turn[3] = {static_cast<int>(pitch * kTurns) & 0xFFFF, static_cast<int>(g_yaw) & 0xFFFF, static_cast<int>(roll * kTurns) & 0xFFFF};
        // It turns around its middle, but it is the place on the floor that has to stay.
        const float ahead = -std::cos(roll) * std::sin(pitch), side = std::sin(roll), up = std::cos(roll) * std::cos(pitch);
        const float there[3] = {g_at[0] + kMiddle * (ahead * std::cos(way) - side * std::sin(way)), g_at[1] + kMiddle * (ahead * std::sin(way) + side * std::cos(way)),
                                g_at[2] + kMiddle * (up - 1) + laid.raise};
        GhostMove(engine, g_body, there, turn);
        Animate(r, seconds);
        Apart(kInHand, engine, r, seconds, now);
        if (r.inside != g_unseen || (g_unseen && g_arm != g_unseenArm)) {
            g_unseen = r.inside, g_unseenArm = g_arm;
            Draw(engine, g_body, g_unseen ? 0 : 2);  // DT_None, DT_Mesh
            if (g_arm) Draw(engine, g_arm, g_unseen ? 0 : r.model.still ? 8 : 2);  // DT_StaticMesh
        }
        Apart(kFromHand, engine, r, seconds, now);
        return;
    }
    if (now < g_retryAt) return;
    g_retryAt = now + 5000;
    Log("body: spawning at %.0f %.0f %.0f", at[0], at[1], at[2]);
    uint32_t body = GhostSpawn(engine, r.player, r.cls, at, rot);
    if (!body) {
        Log("body: the game did not spawn it");
        return;
    }
    g_unseen = false;
    g_bodyIndex = ObjectIndex(body);
    g_bodyClass = ClassOf(body);
    g_body = body;
    memcpy(g_at, at, sizeof g_at);
    g_retryAt = now + 300;  // it was made; if it has to go for a moment it may come straight back
    g_yaw = static_cast<float>(rot[1] & 0xFFFF);
    GhostDress(engine, body, r.mesh);
    dressed = r.mesh;
    StartAnimating(engine, r);
    Log("body: spawned (object %u)", g_bodyIndex);
}

Request Latest()
{
    std::lock_guard<std::mutex> hold(g_lock);
    return g_request;
}

void PlaceHead()
{
    std::lock_guard<std::mutex> hold(g_headLock);
    g_headShown = g_body != 0;
    rig::V top = g_skeleton.count ? g_bones[g_skeleton.Find("head")].at : rig::V{0, 0, 145};
    memcpy(g_middle, g_at, sizeof g_middle);
    // Steady over the middle while on their feet; over the face when lying down.
    float low = rig::Clamp((110 - top.z) / 60, 0, 1);
    InLevel({top.x * low, top.y * low, top.z + (g_skeleton.InSuit() ? 52 : 37) - 6 * low}, g_head);
}

// Something went wrong in the game while the body was being moved. It is made anew a
// little later, and Sweep takes the one left standing; only given up when that goes on.
int g_faults = 0;
int Fault(EXCEPTION_POINTERS* p, const char* when)
{
    const uintptr_t at = reinterpret_cast<uintptr_t>(p->ExceptionRecord->ExceptionAddress), game = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    g_broken = ++g_faults >= 25;
    Log("body: the game faulted (0x%08lX) at %08X, or game+%X, %s, holding %d at %d, after action %d; %s", p->ExceptionRecord->ExceptionCode, static_cast<uint32_t>(at),
        static_cast<uint32_t>(at - game), when, g_motion.prop, g_grip, g_actionSeen, g_broken ? "turned off until restart" : "made anew");
    g_body = g_arm = g_armModel = 0;
    for (Spark& s : g_sparks) s = Spark();
    g_retryAt = GetTickCount64() + 2000;
    g_sweepAgain = true;
    return EXCEPTION_EXECUTE_HANDLER;
}

// Older versions of the mod could leave a friend's body or weapon behind in a level
// the game had stored. Only three levels have such an object of their own.
void Sweep()
{
    static uint32_t sweptFor = 0, seen = 0;
    static ULONGLONG since = 0;
    PlayerState me = {};
    const uint32_t player = PlayerObject();
    if (!player || (player == sweptFor && !g_sweepAgain) || !PlayerNow(me)) return;
    const ULONGLONG now = GetTickCount64();
    if (player != seen) seen = player, since = now;
    if (now - since < 700) return;
    sweptFor = player;
    g_sweepAgain = false;
    static GhostEngine engine;
    static const bool known = engine.Load(reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr)));
    const uint32_t cls = FindObject("Class", "Engine.SkeletalDecoration");
    char mine[128] = "";
    PathText(player, mine, sizeof mine);
    const char* dot = strchr(mine, '.');
    if (!known || !cls || !dot) return;
    const size_t map = dot - mine + 1;
    for (uint32_t i = 0; i < 400000; ++i) {
        const uint32_t o = ObjectAt(i);
        if (!o || ClassOf(o) != cls || (Alive() && (o == g_body || o == g_arm))) continue;
        char path[128] = "", name[160];
        PathText(o, path, sizeof path);
        if (_strnicmp(path, mine, map) != 0) continue;
        snprintf(name, sizeof name, "%s_%d", path, NameSuffix(o));
        bool own = false;
        for (const char* k : {"1-Medical.SkeletalDecoration_3", "3-Arcadia.SkeletalDecoration_2", "7-Science.SkeletalDecoration_3"}) own |= !_stricmp(name, k);
        Log("body: %s %s", name, own ? "belongs to the level" : "was left behind earlier; removed");
        if (!own) GhostDestroy(engine, o);
    }
}

#ifdef BSCOOP_VIEWTEST
}  // namespace
bool g_testBodyFault = false;  // the test bot asks for a fault, to see the body come back
namespace {
#endif

// Runs on the thread that ticks the game, between two of its frame steps.
void CarryOut(float seconds)
{
    if (g_broken) return;

    Request r = Latest();
    PlayerState me = {};
    if (!r.want && !g_body) {
        g_headShown = false;
        return;
    }
    // the level may have changed since the request was made
    if (r.want && (!PlayerNow(me) || PlayerObject() != r.player)) return;
    __try {
#ifdef BSCOOP_VIEWTEST
        if (g_testBodyFault && g_body) g_testBodyFault = false, RaiseException(EXCEPTION_ACCESS_VIOLATION, 0, 0, nullptr);
#endif
        Act(r, seconds > 0 && seconds < 0.25f ? seconds : 0.0f);
        PlaceHead();
    } __except (Fault(GetExceptionInformation(), "moving")) {
        g_headShown = false;
    }
}

// UGameEngine::Tick(float), slot 58 of the engine's table.
constexpr uint32_t kTickSlot = 0x11A87000 - 0x10900000, kTick = 0x10DDDCE0 - 0x10900000;
using Tick = void(__thiscall*)(void* engine, float seconds);
Tick g_tick = nullptr;
void (*g_afterFrame)(void* engine) = nullptr;

void __fastcall TickThenBody(void* engine, void*, float seconds)
{
    g_tick(engine, seconds);
    static bool said = false;
    if (!said) Log("body: running after the game's frame step");
    said = true;
    g_gameThread = GetCurrentThreadId();
    if (!g_broken || g_sweepAgain) {
        __try {
            Sweep();
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            Log("body: could not look for bodies left behind (0x%08lX)", GetExceptionCode());
        }
    }
    CarryOut(seconds);
    if (g_afterFrame) g_afterFrame(engine);
}

}  // namespace

bool GhostHookTick(uint8_t* base)
{
    if (g_tick) return true;
    void** slot = reinterpret_cast<void**>(base + kTickSlot);
    DWORD old = 0;
    __try {
        if (*slot != base + kTick || !VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) return false;
        g_tick = reinterpret_cast<Tick>(*slot);
        InterlockedExchangePointer(slot, reinterpret_cast<void*>(&TickThenBody));
        VirtualProtect(slot, sizeof *slot, old, &old);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

void GhostStepOut()
{
    if (g_broken || !Alive()) return;
    if (GetCurrentThreadId() != g_gameThread) {
        Log("body: a save from another thread; the friend's body may be in it");
        return;
    }
    Request gone;
    gone.player = g_player;
    __try {
        Act(gone, 0);
    } __except (Fault(GetExceptionInformation(), "before a save")) {
    }
}
bool GhostShown() { return Alive(); }
void GhostAfterFrame(void (*fn)(void* engine)) { g_afterFrame = fn; }

int GhostShots(Streak* out, int most)
{
    static LONGLONG rate = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f.QuadPart; }();
    std::lock_guard<std::mutex> hold(g_shotLock);
    int n = 0;
    for (const Shot& s : g_shots)
        if (s.at && n < most && StreakAt(s.from, s.way, static_cast<float>(Ticks() - s.at) / rate, out[n])) ++n;
    if (g_bolt.at) n += BoltAt(g_bolt.from, g_bolt.way, static_cast<float>(Ticks() - g_bolt.at) / rate, out + n, most - n, g_bolt.reach);
    return n;
}

bool GhostMiddle(float out[3])
{
    std::lock_guard<std::mutex> hold(g_headLock);
    if (g_headShown) memcpy(out, g_middle, sizeof g_middle);
    return g_headShown;
}

bool GhostHead(float out[3])
{
    std::lock_guard<std::mutex> hold(g_headLock);
    if (g_headShown) memcpy(out, g_head, sizeof g_head);
    return g_headShown;
}

void GhostRequest(bool want, const PlayerState* at, bool inside)
{
    Request r;
    r.player = PlayerObject();
    if (want && at) {
        static uint32_t forPlayer = 0, cls = 0, mesh = 0, suit = 0, flash = 0;
        static int scale = -1, trace = -1;
        static GhostModel hypo, kit;
        static uint8_t holding = kNoWeapon;
        static GhostModel model;
        static int stills[kStills], grips[kGrips];
        static ULONGLONG lookedAt = 0;
        ULONGLONG now = GetTickCount64();
        if (r.player != forPlayer || ((!cls || !mesh) && now - lookedAt > 5000)) {
            forPlayer = r.player;
            lookedAt = now;
            cls = FindObject("Class", "Engine.SkeletalDecoration");
            mesh = 0;
            suit = FindObject("SkeletalMesh", kSuitMesh);
            static const char* const kCalls[] = {"SetDrawScale", "FastTrace"};
            int calls[2] = {-1, -1};
            FindNameNumbers(kCalls, 2, calls);
            scale = calls[0], trace = calls[1];
            FindNameNumbers(kStill, kStills, stills);
            FindNameNumbers(kGripNames, kGrips, grips);
            flash = FindObject("Class", "FXClass.AI_MuzzleFlash");
            if (!flash) Log("body: shots will show without a flash");
            holding = kNoWeapon;
            model = {};
            hypo = kit = {};
            for (const char* name : kHypoModels) if (!hypo.object) hypo = {FindObject("StaticMesh", name), true};
            for (const char* name : kKitModels) if (!kit.object) kit = {FindObject("StaticMesh", name), true};
            for (const char* name : kMeshes)
                if ((mesh = FindObject("SkeletalMesh", name)) != 0) break;
            if (!cls || !mesh) Log("body: nothing to build it from here (class %08X, mesh %08X)", cls, mesh);
        }
        PlayerState now_ = *at;
#ifdef BSCOOP_VIEWTEST
        if (g_testSet[0] >= 0) now_.weapon = static_cast<uint8_t>(g_testSet[0]);
        if (g_testSet[1] >= 0) now_.action = static_cast<uint8_t>(g_testSet[1]), now_.actionCount = g_testCount;
        if (g_testSet[2] >= 0) now_.stance = static_cast<uint8_t>(g_testSet[2]);
        if (g_testSet[3] >= 0) now_.life = static_cast<uint8_t>(g_testSet[3]);
        if (g_testSet[4] >= 0) now_.rotation[1] = g_testSet[4];
        if (g_testSet[5] >= 0) now_.rotation[0] = g_testSet[5];
        if (g_testSet[6] >= 0) now_.suit = static_cast<uint8_t>(g_testSet[6]);
#endif
        at = &now_;
        if (at->weapon != holding) {
            holding = at->weapon;
            model = {};
            for (const auto& m : kModels)
                if (!model.object && m.weapon == holding) model = {FindObject(m.still ? "StaticMesh" : "SkeletalMesh", m.model), m.still};
            if (holding && !model.object) Log("body: this level has no model for weapon %d", holding);
        }
        r.want = true;
        r.inside = inside;
        r.model = model;
        r.flash = flash;
        static uint32_t cast[2] = {}, castFor = 0;
        static int castOf = -1;
        if (at->plasmid != castOf || castFor != r.player) {
            castOf = at->plasmid, castFor = r.player;
            const char* const names[] = {castOf < kPlasmidKinds ? kCasts[castOf].hand : "", castOf < kPlasmidKinds ? kCasts[castOf].there : ""};
            for (int i = 0; i < 2; ++i) cast[i] = *names[i] ? FindObject("Class", (std::string("FXClass.") + names[i]).c_str()) : 0;
        }
        memcpy(r.cast, cast, sizeof cast);
        memcpy(r.grips, grips, sizeof grips);
        r.at = *at;
        r.cls = cls;
        r.mesh = at->suit && suit ? suit : mesh;
        r.scale = scale;
        r.trace = trace;
#ifdef BSCOOP_VIEWTEST
        static uint32_t other = 0;
        if (g_testMesh && !other) other = FindObject("SkeletalMesh", "AggressorBabyJane.CorpseMale");
        if (g_testMesh && other) r.mesh = other;
        if (g_testDress) r.mesh = g_testDress;
#endif
        memcpy(r.stills, stills, sizeof stills);
        r.hypo = hypo;
        r.kit = kit;
    }
    std::lock_guard<std::mutex> hold(g_lock);
    g_request = r;
}

#ifdef BSCOOP_VIEWTEST
uint32_t g_testDress = 0;
bool g_testHold = false;  // keep the animation that was asked for
int g_testSet[7] = {-1, -1, -1, -1, -1, -1, -1};
uint8_t g_testCount = 100;

// Test build: body mesh|anim|bones|free, from testbot.cpp.
void TestBody(const char* what, const char* arg, int n)
{
    static GhostEngine e;
    if (!e.play) e.Load(reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr)));
    if (!strcmp(what, "mesh")) { g_testDress = FindObject("SkeletalMesh", arg); Log("bot: mesh %08X", g_testDress); return; }
    static const char* const kSet[] = {"weapon", "action", "stance", "life", "yaw", "pitch", "suit"};
    for (int i = 0; i < 7; ++i) if (!strcmp(what, kSet[i])) { g_testSet[i] = atoi(arg); if (i == 1) ++g_testCount; return; }
    if (!strcmp(what, "own")) { for (int& v : g_testSet) v = -1; return; }
    if (!Alive()) { Log("bot: no body"); return; }
    uint8_t* pose = *reinterpret_cast<uint8_t**>(g_body + kPoseAt);
    if (!strcmp(what, "anim")) {
        int name = -1;
        FindNameNumbers(&arg, 1, &name);
        bool has = name >= 0 && GhostHasAnimation(e, g_body, name);
        g_testHold = true;
        Log("bot: anim %s %s %s", arg, has ? "is here" : "is NOT here", has && GhostPlay(e, g_body, name, 0.1f, 0, n) ? "playing" : "");
    } else if (!strcmp(what, "slopes")) {  // body slopes TRACE-NAME FAR: where the floor slopes, around the body
        int trace = -1;
        FindNameNumbers(&arg, 1, &trace);
        auto clear = [&](float x, float y, float a, float b) {
            uint32_t open[64] = {};
            const float from[3] = {x, y, a}, to[3] = {x, y, b};
            return ScriptCall(g_body, trace, Code().Vector(to).Vector(from), open) && open[0];
        };
        auto floor = [&](float x, float y) {
            float open = g_at[2] + 60, shut = g_at[2] - 700;
            if (!clear(x, y, open, open - 60) || clear(x, y, open, shut)) return -1e6f;
            for (int i = 0; i < 10; ++i) { float m = (open + shut) / 2; (clear(x, y, g_at[2] + 60, m) ? open : shut) = m; }
            return open;
        };
        int shown = 0;
        for (float dx = -n * 1.0f; dx <= n && shown < 25; dx += 70) for (float dy = -n * 1.0f; dy <= n && shown < 25; dy += 70) {
            float x = g_at[0] + dx, y = g_at[1] + dy, z = floor(x, y);
            if (z < -9e5f) continue;
            float a = (floor(x + 60, y) - floor(x - 60, y)) / 120, b = (floor(x, y + 60) - floor(x, y - 60)) / 120;
            float m = std::fabs((floor(x + 30, y) + floor(x - 30, y)) / 2 - z) + std::fabs((floor(x, y + 30) + floor(x, y - 30)) / 2 - z), t = std::hypot(a, b);
            if (t > 0.22f && t < 0.75f && m < 12) Log("bot: slope at %.0f %.0f %.0f  %.2f %.2f", x, y, z, a, b), ++shown;
        }
        Log("bot: %d slopes", shown);
    } else if (!strcmp(what, "free")) {
        g_testHold = false;
    } else if (!strcmp(what, "bones")) {
        Log("bot: pose %p table %08X hook %d", pose, pose ? *reinterpret_cast<uint32_t*>(pose) : 0, TakeBones(g_body));
        const Skeleton* s = pose ? SkeletonOf(pose) : nullptr;
        if (!s) return;
        FILE* f = nullptr;
        if (fopen_s(&f, arg, "w") || !f) return;
        for (int i = 0; i < 11; ++i) fprintf(f, "# %02X %08X\n", i * 4, s->v[i]);
        auto* parents = reinterpret_cast<const int16_t*>(s->v[3]);
        auto* names = reinterpret_cast<const uint32_t*>(s->v[6]);
        auto* rest = reinterpret_cast<const float*>(s->v[9]);
        for (uint32_t i = 0; i < s->v[7]; ++i) {
            fprintf(f, "B %u %d %s", i, parents[i], reinterpret_cast<const char*>(names[i * 2] & ~1u));
            for (int k = 0; k < 12; ++k) fprintf(f, " %.6g", rest[i * 12 + k]);
            fprintf(f, "\n");
        }
        g_boneFrames = n > 0 ? n : 1;
        g_boneFile = f;
    }
}
#endif

const PlayerState& Trail::Step(const PlayerState& me, uint64_t now, bool onGround)
{
    constexpr float kStart = 260.0f, kNear = 130.0f, kFar = 500.0f, kWalkSpeed = 130.0f, kRunSpeed = 330.0f, kCatchUp = 520.0f;
    auto add = [&](const float at[3]) {
        Point p = {{at[0], at[1], at[2]}, 0};
        if (!way.empty()) {
            const Point& b = way.back();
            float dx = at[0] - b.at[0], dy = at[1] - b.at[1], dz = at[2] - b.at[2];
            float step = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (step < 20) return;
            p.along = b.along + step;
        }
        way.push_back(p);
    };
    bool jumped = false;
    if (!way.empty()) {
        float dx = me.location[0] - way.back().at[0], dy = me.location[1] - way.back().at[1];
        jumped = dx * dx + dy * dy > 1000.0f * 1000.0f;  // a reload in the same level
    }
    if (way.empty() || jumped || strcmp(shown.path, me.path) != 0) {
        way.clear();
        shown = me;
        ready = false;
        along = 0;
        returning = false;
        last = now;
    }
    // Only where the feet were on the floor, so no jump is copied. A height that
    // holds for a moment is a floor whatever the game calls the movement; the top
    // of a jump does not last that long.
    if (std::fabs(me.location[2] - level) > 1.0f) level = me.location[2], levelSince = now;
    if (onGround || now - levelSince >= 200) add(me.location);
    if (way.empty()) return shown;
    if (way.size() > 512) way.erase(way.begin(), way.begin() + 256);

    float seconds = (now - last > 100 ? 100 : now - last) / 1000.0f;
    last = now;
    float end = way.back().along, first = way.front().along;
    if (along < first) along = first;
    float gap = end - along;
    if (!ready) {
        if (gap < kStart) return shown;
        ready = true;  // appears where the player was, looking after them
        memcpy(shown.location, way.front().at, sizeof shown.location);
        float dx = me.location[0] - shown.location[0], dy = me.location[1] - shown.location[1];
        shown.rotation[1] = static_cast<int>(std::atan2(dy, dx) * 65536.0f / 6.2831853f) & 0xFFFF;
        restUntil = now + 2000;
    }
    if (gap > kFar + 150) returning = false, restUntil = 0;  // left behind: catch up
    if (now >= restUntil) {
        float step = (gap > kFar + 50 ? kCatchUp : returning ? kRunSpeed : kWalkSpeed) * seconds;
        bool there = returning ? gap >= kFar || along <= first : gap <= kNear;
        if (there) {
            returning = !returning;
            restUntil = now + 3000;
        } else {
            along += returning ? -step : step;
            if (along < first) along = first;
        }
    }
    for (size_t i = 1; i < way.size(); ++i) {
        const Point &a = way[i - 1], &b = way[i];
        if (b.along < along) continue;
        float t = b.along > a.along ? (along - a.along) / (b.along - a.along) : 0;
        for (int k = 0; k < 3; ++k) shown.location[k] = a.at[k] + (b.at[k] - a.at[k]) * t;
        if (now >= restUntil) {
            float sign = returning ? -1.0f : 1.0f;
            float yaw = std::atan2((b.at[1] - a.at[1]) * sign, (b.at[0] - a.at[0]) * sign);
            shown.rotation[1] = static_cast<int>(yaw * 65536.0f / 6.2831853f) & 0xFFFF;
        }
        break;
    }
    return shown;
}
