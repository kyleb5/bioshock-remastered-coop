// Keeps what a friend carries in someone else's game, and hands it back when they return.
#include "bag.h"
#include "shared.h"
#include "dumper.h"
#include "script.h"
#include "world.h"

#include <atomic>
#include <cmath>
#include <mutex>

namespace {

enum { kStacks, kCredits, kAdam, kEve, kMaxEve, kBonusEve, kManager, kList, kBonusHealth, kTrackList, kUnlocked, kInSlots, kResearched, kMods,
       kStats, kStatName, kPoints, kAltPart, kOtherPart, kAltStat, kSecondPart, kGiven, kQuietParts, kQuietItems, kInHand, kFields };
Field g_f[kFields] = {{"ShockPlayer", "InventoryManager", 0}, {"ShockPlayer", "Credits", 0}, {"ShockPlayer", "ADAM", 0},
                      {"ShockPlayer", "BioAmmo", 0}, {"ShockPlayer", "MaxBioAmmo", 0}, {"ShockPlayer", "UpgradedBioAmmoBonus", 0},
                      {"ShockPlayer", "PlasmidManager", 0}, {"PlasmidManager", "AvailablePlasmids", 0},
                      {"ShockPawn", "UpgradedHealthBonus", 0}, {"PlasmidManager", "Tracks", 0}, {"PlasmidTrack", "UnlockedSlots", 0},
                      {"PlasmidTrack", "Plasmids", 0}, {"ShockPlayer", "ResearchTracks", 0}, {"ShockPawn", "ModManager", 0},
                      {"Weapon", "UpgradeStats", 0}, {"UpgradeableWeaponStat", "StatName", 0}, {"UpgradeableWeaponStat", "PointsAllocated", 0},
                      {"PlayerWeapon", "AltFireModAttachment", 0}, {"PlayerWeapon", "StrictlySuperiorModAttachment", 0},
                      {"Weapon", "AltFireModStatName", 0}, {"Pistol", "StrictlySuperiorModAttachmentTwo", 0}, {"WeaponModAttachment", "bGiven", 0},
                      {"ShockPlayer", "DontRetriggerWeaponModEffectEvents", 0}, {"ShockPlayer", "disableInventoryWarnings", 0},
                      {"ShockPlayer", "ActiveAbility", 0}};
constexpr uint32_t kHealth = 0x57C, kMaxHealth = 0x774;
// Where the game's own list writer (0x10AF23E0 and 0x10B8AE50) finds things. The
// game's "TempSavePlayerInventory" gives the same list but takes the guns away.
constexpr uint32_t kWeapons = 0x764, kInventory = 0x44, kSlot = 0x44, kSlotCount = 0x224, kStackOf = 0x50, kStackSize = 0x54;
// One research track is 0x28 bytes (0x10AE044E), the bonuses are a map of
// 16-byte pairs: next, name, bonus (0x10B9F100).
constexpr uint32_t kTrackSize = 0x28, kTrackResistance = 0x14, kTrackScore = 0x1C, kModMap = 0x50, kModPair = 16;
// Gives a player what a ModEffectSpecification describes. The game gets here from
// the events for a finished research level and a bought upgrade; coming straight
// here leaves out the sounds, messages and achievements that go with those.
constexpr uint32_t kApply = 0x10BCE5D0 - 0x10900000;
using ApplyBonus = void(__thiscall*)(void* bonus, void* player, void* details);
enum { cGive, cUse, cAddCredits, cRemoveCredits, cAddHealth, cRemoveHealth, cAddEve, cRemoveEve, cUnlock, cPlasmid, cWeapon,
       cDropPlasmid, cEquip, cUnEquip, cDropBonus, cAltPart, cOtherPart, cHide, cChoose, kCalls };
const char* const kCallNames[kCalls] = {"GiveItemClass", "UseUpItem", "AddCredits", "RemoveCredits", "AddHealth",
                                        "RemoveHealth", "AddBioAmmo", "RemoveBioAmmo", "UnlockTrackSlot",
                                        "AddAvailablePlasmid", "GiveWeapon", "RemoveAvailablePlasmid", "EquipPlasmid", "UnEquipPlasmid",
                                        "RemoveMod", "GiveAltFireMod", "GiveStrictlySuperiorMod", "SetHidden", "SetActiveAbilityClass"};

struct Give { uint32_t cls; int by; };
struct Studied { int track, score, resistance; };           // names as numbers
struct Upgrade { uint32_t weapon; int stat; };              // class, name number
struct Bonus { std::string name; uint32_t object; };        // the object is 0 if this level does not have it
struct Orders {
    std::vector<std::string> weapons;
    std::vector<Give> things;
    std::vector<int> plasmids, others;  // name numbers: to have, and other versions of those, to lose first
    Bag want;
    std::vector<Studied> research;
    std::vector<Upgrade> upgrades;
    std::vector<Bonus> bonuses;
    int equip[kTracks][kTrackSlots] = {};
    uint32_t inHand = 0;
};

std::mutex g_lock;             // everything between the two threads
int g_calls[kCalls];
uint32_t g_forPlayer = 0;
bool g_look = false, g_seen = false, g_do = false;
std::vector<uint32_t> g_weapons;  // classes
std::vector<Give> g_things;       // classes and how many
std::vector<int> g_plasmids;   // name numbers
std::vector<Studied> g_research;
std::vector<Upgrade> g_upgrades;
std::vector<int> g_bonuses;    // names of all there are, not only ours
int g_equipped[kTracks][kTrackSlots];
uint32_t g_inHand = 0;
Bag g_now;                     // the rest
Orders g_orders;
int g_tries = 0;
uint64_t g_again = 0;
ApplyBonus g_apply = nullptr;  // set once, before anything is asked for
uint32_t g_statClass = 0, g_pistol = 0;  // classes

std::wstring g_folder;         // the mod's own thread from here on
Bag g_kept;
std::mutex g_sharedLock;       // its own: handing things over holds the other one, and may set off a find
std::set<std::string, AnyCase> g_shared;  // plasmids and tonics found together, under g_sharedLock; bought ones are not in here
Absent g_missing;  // things, guns and plasmids this level does not know
std::vector<std::string> g_absent;  // bonuses this level cannot give; they stay in the file for the next one
std::string g_written;
bool g_arrived = false, g_newGame = false, g_sameTrip = false;
std::atomic<bool> g_soon{false};

template <class T> T& At(uint32_t object, uint32_t at) { return *reinterpret_cast<T*>(static_cast<uintptr_t>(object + at)); }

// One file for each host and level, so an older save or a new playthrough of
// the host's does not cost the friend what they have further on.
std::wstring File(uint64_t host, const std::string& map)
{
    wchar_t name[80];
    swprintf_s(name, L"\\%016llX %.40hs.txt", static_cast<unsigned long long>(host), map.c_str());
    return g_folder + name;
}

bool Read(const std::wstring& path, std::string& text)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    char part[4096];
    DWORD got = 0;
    text.clear();
    while (ReadFile(f, part, sizeof part, &got, nullptr) && got && text.size() < 200000) text.append(part, got);
    CloseHandle(f);
    return true;
}

// An empty file whose date says when the friend last started a new game with this host.
std::wstring Mark(uint64_t host)
{
    wchar_t name[40];
    swprintf_s(name, L"\\%016llX.newgame", static_cast<unsigned long long>(host));
    return g_folder + name;
}

void MarkNewGame(uint64_t host)
{
    CreateDirectoryW(g_folder.c_str(), nullptr);
    DeleteFileW(Mark(host).c_str());  // the mod's own; made again so that its date is now
    HANDLE f = CreateFileW(Mark(host).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    SetFileTime(f, nullptr, nullptr, &now);
    CloseHandle(f);
}

uint64_t Number(const FILETIME& t) { return static_cast<uint64_t>(t.dwHighDateTime) << 32 | t.dwLowDateTime; }

// The furthest that is not beyond where the host is now.
bool Load(uint64_t host, const Bag& now, Bag& best)
{
    WIN32_FIND_DATAW f;
    HANDLE all = FindFirstFileW(File(host, "*").c_str(), &f);
    if (all == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    BagFile chosen = {};
    WIN32_FILE_ATTRIBUTE_DATA mark = {};
    const bool marked = GetFileAttributesExW(Mark(host).c_str(), GetFileExInfoStandard, &mark) != FALSE;
    do {
        std::string text;
        Bag b;
        if (!Read(g_folder + L"\\" + f.cFileName, text)) continue;
        if (!ReadBag(text, b)) {
            Log("bag: %ls cannot be read", f.cFileName);
            continue;
        }
        if (!SameStory(b, now)) continue;
        const uint64_t written = Number(f.ftLastWriteTime);
        BagFile file = {marked && written >= Number(mark.ftLastWriteTime), Reach(b), written};
        if (found && !BetterFile(file, chosen)) continue;
        best = b, chosen = file, found = true;
    } while (FindNextFileW(all, &f));
    FindClose(all);
    return found;
}

// Written beside and swapped in, so a crash never leaves half a file.
bool Store(uint64_t host, const std::string& map, const std::string& text)
{
    CreateDirectoryW(g_folder.c_str(), nullptr);
    std::wstring to = File(host, map), beside = to + L".new";
    HANDLE f = CreateFileW(beside.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = WriteFile(f, text.data(), static_cast<DWORD>(text.size()), &wrote, nullptr) && wrote == text.size() && FlushFileBuffers(f);
    CloseHandle(f);
    return ok && MoveFileExW(beside.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

struct List { uint32_t at; int count, room; };

uint32_t TrackOf(uint32_t player, int track)  // from 0; the game counts from 1
{
    uint32_t manager = At<uint32_t>(player, g_f[kManager].at);
    return manager ? At<uint32_t>(manager, g_f[kTrackList].at + 4 * (track + 1)) : 0;
}

int SlotsNow(uint32_t player, int track)
{
    uint32_t t = TrackOf(player, track);
    int n = t ? At<int>(t, g_f[kUnlocked].at) : 0;
    return n >= 0 && n <= kTrackSlots ? n : 0;
}

void EquippedNow(uint32_t player, int track, int out[kTrackSlots])
{
    uint32_t t = TrackOf(player, track);
    for (int i = 0; i < kTrackSlots; ++i) out[i] = t ? At<int>(t, g_f[kInSlots].at + 8 * i) : 0;
}

std::vector<uint32_t> Guns(uint32_t player)
{
    std::vector<uint32_t> out;
    List guns = At<List>(player, kWeapons);
    for (int i = 0; guns.at && i < guns.count && i < 60; ++i)
        if (uint32_t gun = At<uint32_t>(guns.at, 4 * i)) out.push_back(gun);
    return out;
}

// The things about a gun that can be upgraded.
std::vector<uint32_t> Stats(uint32_t gun)
{
    std::vector<uint32_t> out;
    List stats = {};
    if (!Peek(&stats, gun + g_f[kStats].at, sizeof stats) || stats.count < 0 || stats.count > 16) return out;
    for (int i = 0; i < stats.count; ++i) {
        uint32_t stat = 0;
        if (Peek(&stat, stats.at + 4 * i, 4) && stat && ClassOf(stat) == g_statClass) out.push_back(stat);
    }
    return out;
}

struct Name { int number, suffix; };

std::string TextOf(int name)
{
    char text[128] = "";
    return name > 0 && NameText(name, text, sizeof text) ? text : "";
}

std::vector<Name> BonusesNow(uint32_t player)
{
    std::vector<Name> out;
    uint32_t mods = At<uint32_t>(player, g_f[kMods].at);
    if (!mods) return out;
    List pairs = At<List>(mods, kModMap);
    for (int i = 0; pairs.at && i < pairs.count && i < 2000; ++i) out.push_back(At<Name>(pairs.at, kModPair * i + 4));
    return out;
}

List& Tracks(uint32_t player) { return At<List>(player, g_f[kResearched].at); }

void Look(uint32_t player)
{
    g_weapons.clear();
    g_things.clear();
    g_upgrades.clear();
    for (uint32_t gun : Guns(player)) {
        g_weapons.push_back(ClassOf(gun));
        for (uint32_t stat : Stats(gun))
            if (At<int>(stat, g_f[kPoints].at) > 0) g_upgrades.push_back({ClassOf(gun), At<int>(stat, g_f[kStatName].at)});
    }
    g_research.clear();
    List tracks = Tracks(player);
    for (int i = 0; tracks.at && i < tracks.count && i < 40; ++i) {
        uint32_t t = tracks.at + kTrackSize * i;
        g_research.push_back({At<int>(t, 0), At<int>(t, kTrackScore), At<int>(t, kTrackResistance)});
    }
    g_bonuses.clear();
    for (Name n : BonusesNow(player)) g_bonuses.push_back(n.number);
    for (int t = 0; t < kTracks; ++t) EquippedNow(player, t, g_equipped[t]);
    g_inHand = At<uint32_t>(player, g_f[kInHand].at);
    uint32_t stacks = At<uint32_t>(player, g_f[kStacks].at);
    if (stacks) stacks = At<uint32_t>(stacks, kInventory);
    for (int i = 0; stacks && i < At<int>(stacks, kSlotCount) && i < 120; ++i) {
        uint32_t stack = At<uint32_t>(stacks, kSlot + 4 * i);
        if (!stack) continue;
        uint32_t cls = At<uint32_t>(stack, kStackOf);
        int count = At<int>(stack, kStackSize);
        if (cls && count > 0) g_things.push_back({cls, count});
    }
    g_plasmids.clear();
    uint32_t manager = At<uint32_t>(player, g_f[kManager].at);
    if (manager) {
        List list = At<List>(manager, g_f[kList].at);
        for (int i = 0; list.at && i < list.count && i < 100; ++i)
            if (int name = At<int>(list.at, 8 * i)) g_plasmids.push_back(name);
    }
    g_now.health = At<float>(player, kHealth);
    g_now.maxHealth = At<float>(player, kMaxHealth);
    g_now.eve = At<float>(player, g_f[kEve].at);
    g_now.maxEve = At<float>(player, g_f[kMaxEve].at);
    g_now.credits = At<int>(player, g_f[kCredits].at);
    g_now.adam = At<int>(player, g_f[kAdam].at);
    g_now.slots[0] = 0;
    for (int t = 0; t < kTracks; ++t) {
        int n = SlotsNow(player, t);
        g_now.slots[0] += n;
        (t < kTracks - 1 ? g_now.slots[t + 1] : g_now.combatSlots) = n;
    }
}

// False if something wanted has no slot to go into.
bool Equip(uint32_t player, const Orders& o, bool put)
{
    bool all = true;
    for (int t = 0; t < kTracks; ++t) {
        int have[kTrackSlots];
        EquippedNow(player, t, have);
        for (const EquipStep& s : EquipSteps(o.equip[t], have)) {
            // The game's own function spoils the slot count if asked to take out what is not in.
            if (!s.on) ScriptCall(player, g_calls[cUnEquip], Code().Name(s.plasmid));
            else if (put && s.slot < SlotsNow(player, t)) ScriptCall(player, g_calls[cEquip], Code().Name(s.plasmid).Int(s.slot));
            else all = false;
        }
    }
    return all;
}

// Exactly these bonuses from research and upgrades, each once however often this runs.
void SetBonuses(uint32_t player, const std::vector<Bonus>& want)
{
    std::set<std::string, AnyCase> have;
    for (Name n : BonusesNow(player)) {
        std::string name = BonusName(TextOf(n.number));
        if (!IsProgressBonus(name.c_str())) continue;
        if (std::any_of(want.begin(), want.end(), [&](const Bonus& b) { return !_stricmp(b.name.c_str(), name.c_str()); })) have.insert(name);
        else ScriptCall(player, g_calls[cDropBonus], Code().Op(kName).Raw(&n, sizeof n));
    }
    for (const Bonus& b : want)
        if (b.object && have.insert(b.name).second)
            g_apply(reinterpret_cast<void*>(static_cast<uintptr_t>(b.object)), reinterpret_cast<void*>(static_cast<uintptr_t>(player)), nullptr);
}

void SetResearch(uint32_t player, const std::vector<Studied>& want)
{
    List tracks = Tracks(player);
    for (int i = 0; tracks.at && i < tracks.count && i < 40; ++i) {
        uint32_t t = tracks.at + kTrackSize * i;
        auto mine = std::find_if(want.begin(), want.end(), [&](const Studied& s) { return s.track == At<int>(t, 0); });
        At<int>(t, kTrackScore) = mine == want.end() ? 0 : mine->score;
        if (mine != want.end()) At<Name>(t, kTrackResistance) = {mine->resistance, 0};
    }
}

// What each gun says about itself, and the part that shows on it. False while a gun is missing.
bool SetUpgrades(uint32_t player, const std::vector<Upgrade>& want)
{
    size_t found = 0;
    for (uint32_t gun : Guns(player)) {
        for (uint32_t stat : Stats(gun)) {
            int name = At<int>(stat, g_f[kStatName].at);
            bool on = std::any_of(want.begin(), want.end(), [&](const Upgrade& u) { return u.weapon == ClassOf(gun) && u.stat == name; });
            int& points = At<int>(stat, g_f[kPoints].at);
            points = on ? (std::max)(points, 1) : 0;
            found += on;
            bool alt = name == At<int>(gun, g_f[kAltStat].at);
            uint32_t part = At<uint32_t>(gun, g_f[alt ? kAltPart : kOtherPart].at);
            if (!part) continue;
            uint32_t& given = At<uint32_t>(part, g_f[kGiven].at);
            if (on && !(given & 1)) {
                ScriptCall(gun, g_calls[alt ? cAltPart : cOtherPart], Code());
            } else if (!on && (given & 1)) {
                uint32_t second = !alt && ClassOf(gun) == g_pistol ? At<uint32_t>(gun, g_f[kSecondPart].at) : 0;  // only the pistol has one
                for (uint32_t p : {part, second}) {
                    if (!p) continue;
                    At<uint32_t>(p, g_f[kGiven].at) &= ~1u;
                    ScriptCall(p, g_calls[cHide], Code().Bool(true));
                }
            }
        }
    }
    return found >= want.size();
}

// The game's own switches for doing things to the player without a fuss.
struct Quiet {
    uint32_t &parts, &items, before[2];
    explicit Quiet(uint32_t player) : parts(At<uint32_t>(player, g_f[kQuietParts].at)), items(At<uint32_t>(player, g_f[kQuietItems].at)), before{parts & 1, items & 1}
    {
        parts |= 1, items |= 1;
    }
    ~Quiet() { parts = (parts & ~1u) | before[0], items = (items & ~1u) | before[1]; }
    Quiet(const Quiet&) = delete;
    Quiet& operator=(const Quiet&) = delete;
};

// False if a gun with upgrades is not there yet.
bool Hand(uint32_t player, const Orders& o)
{
    Quiet quiet(player);
    if (o.want.progress) {  // what is the host's goes first
        Equip(player, o, false);
        for (int p : o.others) ScriptCall(player, g_calls[cDropPlasmid], Code().Name(p));
        SetBonuses(player, o.bonuses);
    }
    for (auto& w : o.weapons) ScriptCall(player, g_calls[cWeapon], Code().Text(w.c_str()));
    for (const Give& g : o.things) {
        if (g.by > 0) ScriptCall(player, g_calls[cGive], Code().Int(g.by).Object(g.cls));
        else ScriptCall(player, g_calls[cUse], Code().Object(g.cls).Int(-g.by));
    }
    for (int p : o.plasmids) ScriptCall(player, g_calls[cPlasmid], Code().Name(p));
    for (int t = 0; t < kTracks; ++t)
        for (int n = SlotsNow(player, t); TrackOf(player, t) && n < o.want.SlotsOf(t) && n < kTrackSlots; ++n)
            ScriptCall(player, g_calls[cUnlock], Code().Byte(static_cast<uint8_t>(t + 1)));
    // More slots than their own were bought by the host. Only empty ones go.
    for (int t = 0; o.want.progress && t < kTracks; ++t) {
        const uint32_t track = TrackOf(player, t);
        const int own = o.want.SlotsOf(t);
        if (!track || own < 1 || (t == kTracks - 1 && o.want.combatSlots < 0)) continue;
        int in[kTrackSlots], now = SlotsNow(player, t);
        EquippedNow(player, t, in);
        while (now > own && !in[now - 1]) --now;
        if (now < SlotsNow(player, t)) At<int>(track, g_f[kUnlocked].at) = now, Log("bag: %d slots of kind %d, as they were", now, t);
    }
    bool complete = true;
    if (o.want.progress) {
        bool equipped = Equip(player, o, true);
        SetResearch(player, o.research);
        complete = SetUpgrades(player, o.upgrades);
        if (o.inHand && equipped) ScriptCall(player, g_calls[cChoose], Code().Object(o.inHand).Bool(false));
    }
    int money = o.want.credits - At<int>(player, g_f[kCredits].at);
    if (money) ScriptCall(player, g_calls[money > 0 ? cAddCredits : cRemoveCredits], Code().Int(std::abs(money)));
    At<int>(player, g_f[kAdam].at) = o.want.adam;
    float& mostHealth = At<float>(player, kMaxHealth);
    float& mostEve = At<float>(player, g_f[kMaxEve].at);
    if (o.want.maxHealth > mostHealth && o.want.maxHealth < 5000)
        At<float>(player, g_f[kBonusHealth].at) += o.want.maxHealth - mostHealth, mostHealth = o.want.maxHealth;
    if (o.want.maxEve > mostEve && o.want.maxEve < 5000) At<float>(player, g_f[kBonusEve].at) += o.want.maxEve - mostEve, mostEve = o.want.maxEve;
    if (o.want.progress) {
        const float life = TooMuch(mostHealth, o.want.maxHealth, At<float>(player, g_f[kBonusHealth].at)), eves = TooMuch(mostEve, o.want.maxEve, At<float>(player, g_f[kBonusEve].at));
        if (life > 0) At<float>(player, g_f[kBonusHealth].at) -= life, mostHealth -= life;
        if (eves > 0) At<float>(player, g_f[kBonusEve].at) -= eves, mostEve -= eves;
        if (life > 0 || eves > 0) Log("bag: %.0f health and %.0f EVE the host bought are not yours", life, eves);
    }
    float health = (std::max)(o.want.health, mostHealth * 0.25f) - At<float>(player, kHealth);
    if (health > 1) ScriptCall(player, g_calls[cAddHealth], Code().Float(health).Bool(false));
    else if (health < -1) ScriptCall(player, g_calls[cRemoveHealth], Code().Float(-health));
    float eve = o.want.eve - At<float>(player, g_f[kEve].at);
    if (eve > 0.5f) ScriptCall(player, g_calls[cAddEve], Code().Float(eve));
    else if (eve < -0.5f) ScriptCall(player, g_calls[cRemoveEve], Code().Float(-eve));
    return complete;
}

bool FindApply()
{
    static const uint8_t start[] = {0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68}, more[] = {0x53, 0x8B, 0x5D, 0x08, 0x89, 0x4D, 0xE8, 0x56, 0x57, 0x85, 0xDB, 0x0F, 0x84};
    uint32_t at = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))) + kApply;
    uint8_t code[0x1B + sizeof more];
    if (!Peek(code, at, sizeof code) || memcmp(code, start, sizeof start) || memcmp(code + 0x1B, more, sizeof more)) return false;
    g_apply = reinterpret_cast<ApplyBonus>(static_cast<uintptr_t>(at));
    return true;
}

// Turns what was kept into this game's numbers and objects. Slow: the mod's own thread.
void OrderProgress(const Bag& kept, const Bag& now, const std::vector<std::string>& bought, Orders& o)
{
    std::map<std::string, int, AnyCase> number;
    number["ModEffectSpecification"];
    for (auto& r : kept.research) number[r.first], number[r.second.resistance];
    for (auto& u : kept.upgrades) number[u.substr(u.find(' ') + 1)];
    for (auto& b : kept.bonuses) number[b];
    for (auto& track : kept.equipped) for (auto& p : track) number[p];
    for (auto& p : now.plasmids) number[p];
    number.erase("");
    std::vector<const char*> names;
    for (auto& n : number) names.push_back(n.first.c_str());
    std::vector<int> found(names.size());
    FindNameNumbers(names.data(), static_cast<int>(names.size()), found.data());
    size_t at = 0;
    for (auto& n : number) n.second = (std::max)(found[at++], 0);
    auto of = [&](const std::string& s) { auto it = number.find(s); return it == number.end() ? 0 : it->second; };

    for (auto& r : kept.research) if (int track = of(r.first)) o.research.push_back({track, r.second.score, of(r.second.resistance)});
    for (auto& u : kept.upgrades) {
        std::string weapon = u.substr(0, u.find(' '));
        uint32_t cls = kept.Has(weapon) ? FindObject("Class", weapon.c_str()) : 0;
        if (cls && of(u.substr(u.find(' ') + 1))) o.upgrades.push_back({cls, of(u.substr(u.find(' ') + 1))});
    }
    for (int t = 0; t < kTracks; ++t) for (int i = 0; i < kTrackSlots; ++i) o.equip[t][i] = of(kept.equipped[t][i]);
    if (!kept.inHand.empty()) o.inHand = FindObject("Class", kept.inHand.c_str());
    auto has = [](const Bag& b, const std::string& p) { return std::any_of(b.plasmids.begin(), b.plasmids.end(), [&](const std::string& q) { return !_stricmp(p.c_str(), q.c_str()); }); };
    for (auto& p : now.plasmids)
        if (of(p) && !has(kept, p) && (Among(bought, p) || std::any_of(kept.plasmids.begin(), kept.plasmids.end(), [&](const std::string& k) { return OlderPlasmid(p, k) || OlderPlasmid(k, p); })))
            o.others.push_back(of(p));

    std::map<int, uint32_t> objects;
    for (auto& b : kept.bonuses) {
        if (!IsProgressBonus(b.c_str())) continue;
        if (of(b)) objects[of(b)] = 0;
        else g_absent.push_back(b);
    }
    int kind = of("ModEffectSpecification");
    for (uint32_t i = 0; !objects.empty() && i < 400000; ++i) {
        uint32_t object = ObjectAt(i);
        auto it = object ? objects.find(NameNumber(object)) : objects.end();
        if (it != objects.end() && NameSuffix(object) == 0 && NameNumber(ClassOf(object)) == kind) it->second = object;
    }
    for (auto& b : objects) {
        o.bonuses.push_back({TextOf(b.first), b.second});
        if (!b.second) g_absent.push_back(TextOf(b.first));
    }
    for (auto& b : g_absent) Log("bag: no bonus called %s in this level", b.c_str());
}

}  // namespace

void BagFolder(const wchar_t* folder) { g_folder = folder; }
void BagArrived(bool fresh, bool sameTrip) { g_newGame = fresh, g_sameTrip = sameTrip, g_arrived = true; }
void BagSoon() { g_soon = true; }
void BagFound(const char* plasmid)
{
    std::lock_guard<std::mutex> hold(g_sharedLock);
    g_shared.insert(plasmid);
}

// Lot 192. The level takes a dose away as it is picked up, but by a script that runs once
// for the two players: the second one keeps theirs, and as nobody can carry two, neither
// can take the next dose. So one that is still there after a while goes.
std::atomic<uint32_t> g_dose{0}, g_doseFor{0};
Field g_doseStacks = {"ShockPlayer", g_f[kStacks].name, 0};
int g_doseUse = -1;
constexpr uint64_t kDoseStays = 4000;

void DosePrepare(uint64_t now, uint32_t player, const char* level)
{
    static uint32_t seen = 0;
    static uint64_t at = 0;
    if (player != seen) seen = player, at = now + 3000, g_dose = 0;
    if (!player || !at || now < at) return;
    at = 0;
    if (strncmp(level, "6-", 2)) return;
    if (!g_doseStacks.at) FindFields(&g_doseStacks, 1);
    const char* use[] = {"UseUpItem"};
    FindNameNumbers(use, 1, &g_doseUse);
    g_doseFor = player;
    if (g_doseStacks.at && g_doseUse > 0) g_dose = FindObject("Class", kLot192);
}

void DoseFrame()
{
    static uint64_t since = 0, looked = 0;
    const uint64_t now = GetTickCount64();
    const uint32_t dose = g_dose, player = PlayerObject();
    if (!dose || !player || player != g_doseFor) { since = 0; return; }
    if (now - looked < 500) return;
    looked = now;
    uint32_t stacks = At<uint32_t>(player, g_doseStacks.at);
    if (stacks) stacks = At<uint32_t>(stacks, kInventory);
    int count = 0;
    for (int i = 0; stacks && i < At<int>(stacks, kSlotCount) && i < 120; ++i) {
        const uint32_t stack = At<uint32_t>(stacks, kSlot + 4 * i);
        if (stack && At<uint32_t>(stack, kStackOf) == dose) count += At<int>(stack, kStackSize);
    }
    if (count <= 0) { since = 0; return; }
    if (!since) since = now;
    if (now - since < kDoseStays) return;
    since = 0;
    ScriptCall(player, g_doseUse, Code().Object(dose).Int(count));
    Log("bag: a dose of Lot 192 was left over, taken away so that the next one can be picked up");
}

const char* BagPrepare(uint64_t now, bool inside, uint64_t host, const char* level)
{
    DosePrepare(now, PlayerObject(), level);
    static uint64_t next = 0;
    static uint32_t looked = 0;
    static bool ready = false;
    static int reads = 0, readsSeen = 0;
    uint32_t player = PlayerObject();
    if (!inside || !player || !host || g_folder.empty()) return nullptr;
    if (player != looked || readsSeen != WorldJoinReads()) {
        looked = player;
        readsSeen = WorldJoinReads();
        next = now + 1500;  // the level settles first
        if (!g_f[kStacks].at) FindFields(g_f, kFields);
        int calls[kCalls];
        FindNameNumbers(kCallNames, kCalls, calls);
        WorldGuardPlus();
        ready = true;
        for (const Field& f : g_f) ready &= f.at != 0;
        for (int c : calls) ready &= c >= 0;
        if (!g_statClass) g_statClass = FindObject("Class", "ShockGame.UpgradeableWeaponStat");
        if (!g_pistol) g_pistol = FindObject("Class", "ShockGame.Pistol");
        ready &= g_statClass && g_pistol && (g_apply || FindApply());
        if (!ready) Log("bag: this game build is not the one the mod knows; the friend's things are not kept");
        std::lock_guard<std::mutex> hold(g_lock);
        memcpy(g_calls, calls, sizeof g_calls);
        g_forPlayer = player;
        g_look = g_seen = g_do = false;
        g_soon = false;
    }
    if (!ready) return nullptr;
    Bag bag;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        if (g_do) return nullptr;  // being handed over
        if (!g_seen) {
            if (!g_look && (now >= next || g_soon.exchange(false))) g_look = true;
            return nullptr;
        }
        g_seen = false;
        next = now + 2000;
        bag = g_now;
        char path[128];
        for (uint32_t c : g_weapons) if (PathText(c, path, sizeof path), !bag.Has(path)) bag.weapons.push_back(path);
        for (const Give& g : g_things) PathText(g.cls, path, sizeof path), bag.items[path] += g.by;
        for (int p : g_plasmids) {
            char name[64] = "";
            if (NameText(p, name, sizeof name) && *name) bag.plasmids.push_back(name);
        }
        bag.progress = true;
        for (auto& r : g_research) bag.research[TextOf(r.track)] = {r.score, TextOf(r.resistance)};
        bag.research.erase("");
        for (auto& u : g_upgrades) PathText(u.weapon, path, sizeof path), bag.upgrades.insert(std::string(path) + " " + TextOf(u.stat));
        for (int b : g_bonuses) {
            std::string name = BonusName(TextOf(b));
            if (IsProgressBonus(name.c_str())) bag.bonuses.insert(name);
        }
        for (int t = 0; t < kTracks; ++t) for (int i = 0; i < kTrackSlots; ++i) bag.equipped[t][i] = TextOf(g_equipped[t][i]);
        if (g_inHand) PathText(g_inHand, path, sizeof path), bag.inHand = path;
    }
    bag.map.assign(level, strcspn(level, "."));
    bag.own = true;
    // A host's level was read and nobody has said so yet: what is carried now is the
    // host's, and must not be written down as this player's.
    if (!g_arrived && reads != WorldJoinReads()) {
        static int said = 0;
        if (said != WorldJoinReads()) said = WorldJoinReads(), Log("bag: a level of the host's, not unpacked yet; nothing is written down");
        return nullptr;
    }
    if (g_arrived) {
        reads = WorldJoinReads();
        g_arrived = false;
        Bag kept;
        // Straight from another level of the same game: what was carried a moment ago, also
        // when that level is further on in the story than this one.
        const Bag live = g_sameTrip && !g_newGame ? g_kept : Bag();
        g_kept = Bag();
        const std::vector<std::string> hosts = bag.weapons;  // the world is the host's, and so far this is, too
        g_absent.clear();
        g_missing = Absent();
        g_written.clear();
        if (g_newGame) MarkNewGame(host);
        const bool trip = !live.map.empty();
        const bool known = !g_newGame && (trip ? (kept = live, true) : Load(host, bag, kept));
        LootArrived(kept.emptied);
        if (!known) {
            Log("bag: nothing kept for this part of this friend's game; starting with what they carry");
            g_kept.hostWeapons = hosts;
            const std::wstring old = File(host, bag.map);  // of another playthrough, it seems: set aside, not lost
            if (CopyFileW(old.c_str(), (old + L".before").c_str(), FALSE)) Log("bag: what was kept in this level before is set aside");
        } else {
            const std::vector<std::string> given = trip ? std::vector<std::string>() : NeverPaidFor(kept, bag);
            if (!given.empty()) {  // the file as it was stays next to it
                std::wstring old = File(host, kept.map);
                CopyFileW(old.c_str(), (old + L".before-0.30").c_str(), TRUE);
                kept.plasmids.erase(std::remove_if(kept.plasmids.begin(), kept.plasmids.end(), [&](const std::string& p) { return Among(given, p); }), kept.plasmids.end());
            }
            std::vector<std::string> bought;
            {
                std::lock_guard<std::mutex> hold(g_sharedLock);
                bought = HostBought(kept, bag, trip, g_shared);
            }
            for (auto& p : bought) Log("bag: %s was bought by the host%s", p.c_str(), Among(given, p) ? " and kept from an older version; taken back" : "");
            kept.own = true;
            Orders o;
            o.want = kept;
            g_kept = kept;
            g_kept.hostWeapons = hosts;
            for (auto& w : kept.weapons) {
                if (bag.Has(w) || w.size() >= 100) continue;
                o.weapons.push_back(w);
                if (!FindObject("Class", w.c_str())) g_missing.weapons.push_back(w);
            }
            for (auto& c : BagChanges(kept, bag)) {
                if (uint32_t cls = FindObject("Class", c.item.c_str())) o.things.push_back({cls, c.by});
                else {
                    auto had = kept.items.find(c.item);
                    if (had != kept.items.end() && had->second > 0) g_missing.items[c.item] = had->second;
                    Log("bag: %s does not exist in this level; kept for the next one", c.item.c_str());
                }
            }
            for (auto& p : kept.plasmids) {
                if (std::find(bag.plasmids.begin(), bag.plasmids.end(), p) != bag.plasmids.end()) continue;
                const char* name = p.c_str();
                int number = -1;
                FindNameNumbers(&name, 1, &number);
                if (number > 0) o.plasmids.push_back(number);
                else g_missing.plasmids.push_back(p);
            }
            if (kept.progress) OrderProgress(kept, bag, bought, o);
            Log("bag: giving back what was carried last time: %u changes, $%d, health %.0f, EVE %.0f", static_cast<unsigned>(o.weapons.size() + o.things.size() + o.plasmids.size()),
                kept.credits, kept.health, kept.eve);
            if (kept.progress) Log("bag: and %u upgrades, %u bonuses, %u research tracks", static_cast<unsigned>(o.upgrades.size()), static_cast<unsigned>(o.bonuses.size()), static_cast<unsigned>(o.research.size()));
            else Log("bag: kept by an older version, without upgrades, research or what was equipped; those stay as they are");
            std::lock_guard<std::mutex> hold(g_lock);
            if (player != g_forPlayer) return nullptr;
            g_orders = o;
            g_do = true;
            g_tries = 0;
            next = now + 3000;
            return trip ? nullptr : given.empty() ? "You have your own things from last time."
                                 : "You have your own things. What your friend's ADAM had paid for was taken back.";
        }
    }
    LootEmptied(bag.emptied);
    Remember(g_kept, bag);
    CarryOn(g_missing, bag);
    bag.bonuses.insert(g_absent.begin(), g_absent.end());
    g_kept = bag;
    std::string text = WriteBag(bag);
    if (text != g_written) {
        if (Store(host, bag.map, text)) g_written = text;
        static bool said = false;
        if (!said) said = true, Log(g_written == text ? "bag: keeping what you carry" : "bag: could not write what you carry (error %lu)", GetLastError());
    }
    return nullptr;
}

void BagFrame()
{
    DoseFrame();
    if (!DownedLife()) LootFrame();
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_look && !g_do) return;
    PlayerState me = {};
    uint32_t player = PlayerObject();
    if (!player || player != g_forPlayer || !PlayerNow(me) || DownedLife()) return;
    if (g_do) {
        if (g_tries && GetTickCount64() < g_again) return;
        bool complete = g_tries ? (Quiet(player), SetUpgrades(player, g_orders.upgrades)) : Hand(player, g_orders);
        g_again = GetTickCount64() + 200;
        if (!complete && ++g_tries < 25) return;  // nothing is written down before this is over
        g_do = false;
        Log(complete ? "bag: done" : "bag: done, but a gun with upgrades is missing");
        return;
    }
    g_look = false;
    Look(player);
    g_seen = true;
}
