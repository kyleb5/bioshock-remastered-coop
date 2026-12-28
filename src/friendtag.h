#pragma once
// What the other player is doing, and where the sign above their head belongs on
// the screen. No game access here, so all of it can be tested on its own.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

// What is in the hands.
enum Weapon : uint8_t { kNoWeapon, kWrench, kPistol, kMachineGun, kShotgun, kGrenadeLauncher, kCrossbow, kChemThrower,
                        kCamera, kNeedle, kWeapons };  // the needle is the one for Fontaine
inline bool IsGun(uint8_t w) { return w > kWrench && w < kCamera; }

// From the name of the held thing's class, such as "MachineGunAndStandardBullet".
inline Weapon WeaponOf(const std::string& cls)
{
    static const struct { const char* part; Weapon is; } kNames[] = {
        {"Wrench", kWrench}, {"Pistol", kPistol}, {"MachineGun", kMachineGun}, {"Shotgun", kShotgun},
        {"GrenadeLauncher", kGrenadeLauncher}, {"Crossbow", kCrossbow}, {"ChemicalThrower", kChemThrower}, {"Camera", kCamera}};
    for (const auto& n : kNames)
        if (cls.find(n.part) != std::string::npos) return n.is;
    return kNoWeapon;
}

// The plasmid chosen, from the name of its class, such as "ElectricBoltAbility": 0 for none.
static const struct PlasmidName { const char *part, *shown; } kPlasmids[] = {
    {"", ""}, {"ElectricBolt", "ELECTRO BOLT"}, {"Incineration", "INCINERATE!"}, {"Telekinesis", "TELEKINESIS"},
    {"IcicleAssault", "WINTER BLAST"}, {"InsectSwarm", "INSECT SWARM"}, {"BerserkRage", "ENRAGE!"},
    {"DecoyHuman", "TARGET DUMMY"}, {"SecurityBeacon", "SECURITY BULLSEYE"}, {"SpringBoardTrap", "CYCLONE TRAP"},
    {"AirBlast", "SONIC BOOM"}, {"SummonProtector", "HYPNOTIZE BIG DADDY"}};
constexpr uint8_t kPlasmidKinds = sizeof kPlasmids / sizeof *kPlasmids;
inline uint8_t PlasmidOf(const std::string& cls)
{
    for (uint8_t i = 1; i < kPlasmidKinds; ++i)
        if (cls.find(kPlasmids[i].part) != std::string::npos) return i;
    return 0;
}
// What the hands hold, in words, for a friend who is watching.
inline const char* InHand(uint8_t weapon, uint8_t plasmid)
{
    static const char* const guns[kWeapons] = {"", "WRENCH", "PISTOL", "MACHINE GUN", "SHOTGUN", "GRENADE LAUNCHER", "CROSSBOW",
                                               "CHEMICAL THROWER", "RESEARCH CAMERA", "ADAM NEEDLE"};
    if (weapon > kNoWeapon && weapon < kWeapons) return guns[weapon];
    return plasmid < kPlasmidKinds ? kPlasmids[plasmid].shown : "";
}

enum Action : uint8_t { kNoAction, kShoot, kMelee, kPlasmid, kReload, kEveHypo, kHeal, kActions };

// Turns what the player's hands are doing into numbered actions. The number goes
// up each time, so an action is seen once however often it is reported.
struct ActionWatch {
    uint8_t action = kNoAction, count = 0;
    std::string before;
    float health = -1;
    int rounds = -1;
    uint64_t since = 0;

    static Action Of(const std::string& handsState, bool wrench)
    {
        auto is = [&](const char* s) { return handsState == s; };
        if (is("WeaponFiring") || is("WeaponZoomedFiring")) return wrench ? kMelee : kShoot;
        if (is("AbilityFiring")) return kPlasmid;
        if (is("WeaponReloading") || is("ProceduralWeaponReloading")) return kReload;
        if (is("InjectingEve")) return kEveHypo;
        return kNoAction;
    }

    // `share` is health from 0 to 1. `loaded` is the rounds in the gun, -1 when not
    // known; with it, every round that leaves is one shot.
    void Step(const std::string& handsState, bool wrench, float share, uint64_t now, int loaded = -1)
    {
        constexpr uint64_t kAgain = 450;  // how often holding the trigger counts as another shot
        Action a = Of(handsState, wrench);
        bool held = (a == kShoot || a == kMelee || a == kPlasmid) && now - since >= kAgain;
        bool counted = !wrench && loaded >= 0 && rounds >= 0;
        if (counted && loaded < rounds) Start(kShoot, now);
        else if (a != kNoAction && !(counted && a == kShoot) && (handsState != before || held)) Start(a, now);
        rounds = loaded;
        // A first aid kit works at once, with nothing in the hands to see.
        if (health > 0 && share - health >= 0.04f) Start(kHeal, now);
        before = handsState;
        health = share;
    }

private:
    void Start(Action a, uint64_t now) { action = a; ++count; since = now; }
};

struct Camera {
    float at[3];
    int rotation[3];  // pitch, yaw, roll; 65536 units to a full turn
    float fov;        // degrees from the left edge of the screen to the right
};

// Where a point is on the screen, 0..1 from the top left. False when behind.
inline bool OnScreen(const Camera& c, const float point[3], float aspect, float& x, float& y, float& depth)
{
    constexpr float kTurn = 6.2831853f / 65536.0f;
    float pitch = static_cast<int16_t>(c.rotation[0]) * kTurn, yaw = static_cast<int16_t>(c.rotation[1]) * kTurn;
    float cp = std::cos(pitch), sp = std::sin(pitch), cy = std::cos(yaw), sy = std::sin(yaw);
    float d[3] = {point[0] - c.at[0], point[1] - c.at[1], point[2] - c.at[2]};
    depth = d[0] * cp * cy + d[1] * cp * sy + d[2] * sp;
    float right = -d[0] * sy + d[1] * cy;
    float up = -d[0] * sp * cy - d[1] * sp * sy + d[2] * cp;
    if (c.rotation[2]) {  // tilted, as when lying on the floor
        float roll = static_cast<int16_t>(c.rotation[2]) * kTurn, cr = std::cos(roll), sr = std::sin(roll), flat = right;
        right = cr * flat - sr * up;
        up = cr * up + sr * flat;
    }
    if (!(depth > 20.0f) || !(c.fov > 5 && c.fov < 170) || !(aspect > 0.2f)) return false;
    float wide = std::tan(c.fov * 3.14159265f / 360.0f);
    x = 0.5f + 0.5f * right / (depth * wide);
    y = 0.5f - 0.5f * up * aspect / (depth * wide);
    return x > -0.2f && x < 1.2f && y > -0.2f && y < 1.3f;
}

// Which way to turn to see a point that is not on the screen: a direction on the
// screen, to the right and down, of length 1. What is behind is to the side or below.
inline void OffScreen(const Camera& c, const float point[3], float& right, float& down)
{
    constexpr float kTurn = 6.2831853f / 65536.0f;
    const float pitch = static_cast<int16_t>(c.rotation[0]) * kTurn, yaw = static_cast<int16_t>(c.rotation[1]) * kTurn;
    const float cp = std::cos(pitch), sp = std::sin(pitch), cy = std::cos(yaw), sy = std::sin(yaw);
    const float d[3] = {point[0] - c.at[0], point[1] - c.at[1], point[2] - c.at[2]};
    const float depth = d[0] * cp * cy + d[1] * cp * sy + d[2] * sp;
    right = -d[0] * sy + d[1] * cy;
    down = d[0] * sp * cy + d[1] * sp * sy - d[2] * cp;
    if (depth < 0) down = std::fabs(down) - depth * 0.6f;
    const float length = std::sqrt(right * right + down * down);
    if (length < 0.001f) right = 0, down = 1;
    else right /= length, down /= length;
}

constexpr float kUnitsPerMetre = 50.0f;
inline int Metres(const float a[3], const float b[3])
{
    float far2 = 0;
    for (int i = 0; i < 3; ++i) far2 += (a[i] - b[i]) * (a[i] - b[i]);
    return static_cast<int>(std::sqrt(far2) / kUnitsPerMetre + 0.5f);
}

// A bullet's streak, both ends in the level.
struct Streak { float tail[3], head[3]; bool lightning = false; };
constexpr int kMostStreaks = 64;

// Where a bullet's streak is `age` seconds after leaving `from` along `way`. False once it is spent.
inline bool StreakAt(const float from[3], const float way[3], float age, Streak& out)
{
    constexpr float kSpeed = 14000, kLong = 260, kReach = 2000;
    float head = kSpeed * age + 60, tail = head > kLong ? head - kLong : 0;
    if (age < 0 || tail >= kReach) return false;
    for (int i = 0; i < 3; ++i) out.head[i] = from[i] + way[i] * head, out.tail[i] = from[i] + way[i] * tail;
    return true;
}

// A plasmid's bolt `age` seconds after the hand moves, as joined pieces that jump
// about: two strands from the hand to `reach`. Returns how many pieces; 0 before it leaves and once it is gone.
inline int BoltAt(const float from[3], const float way[3], float age, Streak* out, int most, float reach = 900)
{
    constexpr float kLeaves = 0.1f, kLasts = 0.7f;
    constexpr int kStrand = 22, kPieces = 2 * kStrand;
    if (age < kLeaves || age > kLeaves + kLasts || most < kPieces) return 0;
    uint32_t seed = static_cast<uint32_t>(age * 25) * 2654435761u + 12345;
    auto off = [&] { seed = seed * 1664525u + 1013904223u; return (static_cast<int>(seed >> 16) % 201 - 100) * 0.01f; };
    float last[3];
    for (int k = 0; k < kPieces; ++k) {
        if (k % kStrand == 0) for (int i = 0; i < 3; ++i) last[i] = from[i];
        float part = (k % kStrand + 1.0f) / kStrand, along = reach * part * (0.35f + 0.65f * part), wide = 5 + 16 * part;
        Streak& s = out[k];
        for (int i = 0; i < 3; ++i) s.tail[i] = last[i], last[i] = s.head[i] = from[i] + way[i] * along + off() * wide;
        s.lightning = true;
    }
    return kPieces;
}

struct FriendTag {
    Streak shots[kMostStreaks];
    int shotCount = 0;
    std::string name;
    int health = 0, eve = 0;  // percent
    bool paused = false;
    uint8_t life = 0;         // see downed.h
    bool seen = true;         // nothing in the way; while down it shows regardless
    int metres = -1;          // how far away; below 0 is not shown
    bool place = false;       // not the friend but a place to go to, at `head`
    bool elsewhere = false;   // in another part of the city: nothing to point at
    float head[3] = {};
    Camera camera = {};
};
