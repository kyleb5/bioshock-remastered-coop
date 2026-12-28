// Locates an Unreal-style name table and object array without knowing their
// addresses or exact struct layout; every offset is discovered and cross-checked.
#include "dumper.h"
#include "world.h"
#include "friendtag.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <intrin.h>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

bool SafeCopy(void* dst, uintptr_t src, size_t n)
{
    __try {
        memcpy(dst, reinterpret_cast<const void*>(src), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint32_t Read32(uintptr_t a)
{
    uint32_t v = 0;
    return SafeCopy(&v, a, 4) ? v : 0;
}

struct Region { uintptr_t base; size_t size; };

std::vector<Region> ReadableRegions()
{
    std::vector<Region> out;
    MEMORY_BASIC_INFORMATION m;
    uintptr_t a = 0x10000;
    while (VirtualQuery(reinterpret_cast<void*>(a), &m, sizeof m) == sizeof m) {
        const DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                               PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        if (m.State == MEM_COMMIT && (m.Protect & readable) && !(m.Protect & PAGE_GUARD))
            out.push_back({reinterpret_cast<uintptr_t>(m.BaseAddress), m.RegionSize});
        uintptr_t next = reinterpret_cast<uintptr_t>(m.BaseAddress) + m.RegionSize;
        if (next <= a) break;
        a = next;
    }
    return out;
}

// Calls fn(address, bytes, length) over all readable memory in chunks.
template <class F>
void ForEachChunk(const std::vector<Region>& regions, F fn)
{
    std::vector<uint8_t> buf(1 << 20);
    for (const Region& r : regions) {
        for (size_t off = 0; off < r.size; off += buf.size() - 64) {
            size_t n = std::min(buf.size(), r.size - off);
            if (r.base + off == reinterpret_cast<uintptr_t>(buf.data())) continue;
            if (SafeCopy(buf.data(), r.base + off, n)) fn(r.base + off, buf.data(), n);
        }
    }
}

// ---- names ----------------------------------------------------------------

struct Names {
    uintptr_t header = 0; // the engine's {data, num, max} global, when known
    uintptr_t data = 0;   // array of entry pointers
    uint32_t text = 0;    // offset of the string inside an entry
    bool wide = false;

    std::string Get(uint32_t i) const
    {
        if (i >= 0x100000) return {};
        // The table moves as it grows, so its address is read afresh if possible.
        uintptr_t entry = Read32((header ? Read32(header) : data) + i * 4);
        if (!entry) return {};
        std::string s;
        for (int k = 0; k < 128; ++k) {
            uint16_t c = 0;
            if (!SafeCopy(&c, entry + text + k * (wide ? 2 : 1), wide ? 2 : 1)) return {};
            if (!c) return s;
            if (c < 0x20 || c > 0x7E) return {};
            s += static_cast<char>(c);
        }
        return {};
    }
};

// Copies of the program's own writable data: where the engine keeps its globals.
struct Static { uintptr_t at; std::vector<uint32_t> words; };

std::vector<Static> Statics()
{
    std::vector<Static> out;
    auto base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);
    for (unsigned s = 0; s < nt->FileHeader.NumberOfSections; ++s, ++sec) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_WRITE)) continue;
        Static part{reinterpret_cast<uintptr_t>(base) + sec->VirtualAddress, {}};
        part.words.resize(sec->Misc.VirtualSize / 4);
        for (size_t i = 0; i < part.words.size(); i += 1024)
            SafeCopy(&part.words[i], part.at + i * 4, std::min<size_t>(1024, part.words.size() - i) * 4);
        out.push_back(std::move(part));
    }
    return out;
}

// The quick way: the engine's own pointer to its name table. Never picks up an
// old copy that the table left behind when it grew.
bool FindNameGlobal(Names& names)
{
    for (const Static& part : Statics()) {
        for (size_t i = 0; i + 2 < part.words.size(); ++i) {
            uint32_t data = part.words[i], num = part.words[i + 1], max = part.words[i + 2];
            if (data < 0x10000 || (data & 3) || num < 1000 || num > max || max > 0x400000) continue;
            uint32_t entry[2] = {};
            if (!SafeCopy(entry, data, sizeof entry) || !entry[0] || !entry[1]) continue;
            for (bool wide : {true, false}) {
                for (uint32_t k = 0; k <= 0x30; k += 2) {
                    Names t{part.at + i * 4, data, k, wide};
                    if (t.Get(0) == "None" && t.Get(1) == "ByteProperty" && t.Get(2) == "IntProperty") {
                        names = t;
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

bool FindNames(Names& names)
{
    if (FindNameGlobal(names)) return true;
    // The game always has that pointer once its engine is up; until then there is
    // nothing to find. The slow search below is for other programs.
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (wcsstr(exe, L"BioshockHD.exe")) return false;
    std::vector<Region> regions = ReadableRegions();
    for (bool wide : {true, false}) {
        std::string pat;
        for (const char* p = "ByteProperty"; ; ++p) {
            pat += *p;
            if (wide) pat += '\0';
            if (!*p) break;
        }
        std::vector<uintptr_t> strings;
        ForEachChunk(regions, [&](uintptr_t at, const uint8_t* b, size_t n) {
            for (size_t i = 0; i + pat.size() <= n && strings.size() < 4000; i += 2)
                if (b[i] == 'B' && memcmp(b + i, pat.data(), pat.size()) == 0)
                    strings.push_back(at + i);
        });
        Log("%s \"ByteProperty\" strings: %zu", wide ? "wide" : "narrow", strings.size());
        if (strings.empty()) continue;

        // Every address an entry holding one of those strings could start at.
        std::vector<std::pair<uint32_t, uint32_t>> starts;
        for (uintptr_t s : strings)
            for (uint32_t k = 0; k <= 0x30; k += 2)
                if (((s - k) & 3) == 0) starts.push_back({static_cast<uint32_t>(s - k), k});
        std::sort(starts.begin(), starts.end());

        bool found = false;
        ForEachChunk(regions, [&](uintptr_t at, const uint8_t* b, size_t n) {
            for (size_t i = 0; !found && i + 4 <= n; i += 4) {
                uint32_t v;
                memcpy(&v, b + i, 4);
                if (v < starts.front().first || v > starts.back().first) continue;
                auto it = std::lower_bound(starts.begin(), starts.end(), std::make_pair(v, 0u));
                for (; it != starts.end() && it->first == v; ++it) {
                    Names t{0, at + i - 4, it->second, wide};
                    if (t.Get(0) == "None" && t.Get(1) == "ByteProperty" && t.Get(2) == "IntProperty") {
                        names = t;
                        found = true;
                        break;
                    }
                }
            }
        });
        if (found) return true;
    }
    return false;
}

// ---- objects --------------------------------------------------------------

struct Objects {
    uintptr_t header = 0;   // the engine's {data, num, max} global
    uintptr_t data = 0;
    uint32_t num = 0;
    uint32_t cls = 0, name = 0, outer = 0;  // offsets inside an object
};

// Finds the Class and Name offsets using the one object that is its own class.
bool FindLayout(const std::vector<uint32_t>& objs, const Names& names, Objects& o)
{
    for (uint32_t c = 4; c <= 0x80; c += 4) {
        for (uint32_t obj : objs) {
            if (!obj || Read32(obj + c) != obj) continue;
            for (uint32_t n = 4; n <= 0x80; n += 4) {
                if (n != c && names.Get(Read32(obj + n)) == "Class") {
                    for (uint32_t u = 4; u <= 0x80; u += 4) {
                        uint32_t parent = Read32(obj + u);
                        if (u != c && parent && names.Get(Read32(parent + n)) == "Core") {
                            o.cls = c; o.name = n; o.outer = u;
                            return true;
                        }
                    }
                }
            }
        }
    }
    return false;
}

bool FindObjects(const Names& names, Objects& best)
{
    uintptr_t nameData = names.header ? Read32(names.header) : names.data;
    for (const Static& part : Statics()) {
        for (size_t w = 0; w + 2 < part.words.size(); ++w) {
            uintptr_t a = part.at + w * 4;
            uint32_t data = part.words[w], num = part.words[w + 1], max = part.words[w + 2];
            if (data < 0x10000 || (data & 3) || num < 1000 || num > max || max > 0x400000) continue;
            if (num <= best.num || data == nameData) continue;

            uint32_t used = 0, good = 0;
            for (uint32_t i = 0; i < 400; ++i) {
                uint32_t p = Read32(data + i * 4), head = 0;
                if (!p) continue;
                ++used;
                if (!(p & 3) && SafeCopy(&head, p, 4) && head > 0x10000) ++good;
            }
            if (used < 100 || good * 10 < used * 9) continue;

            std::vector<uint32_t> objs(num);
            if (!SafeCopy(objs.data(), data, num * 4)) continue;
            Objects o;
            if (FindLayout(objs, names, o)) {
                o.header = a;
                o.data = data;
                o.num = num;
                best = o;
            }
        }
    }
    return best.num != 0;
}

std::string NameOf(const Names& names, const Objects& o, uint32_t obj)
{
    return obj ? names.Get(Read32(obj + o.name)) : std::string();
}

std::string PathOf(const Names& names, const Objects& o, uint32_t obj)
{
    std::string path = NameOf(names, o, obj);
    for (int depth = 0; depth < 12; ++depth) {
        obj = Read32(obj + o.outer);
        if (!obj) break;
        path = NameOf(names, o, obj) + "." + path;
    }
    return path;
}

// Core.Object.Vector's X, Y and Z sit at 0, 4 and 8. The field of a property
// object that reads 0/4/8 for those three is where property offsets are kept.
uint32_t FindPropertyOffsetField(const Names& names, const Objects& o, const std::vector<uint32_t>& objs)
{
    uint32_t xyz[3] = {};
    for (uint32_t obj : objs) {
        if (!obj) continue;
        std::string n = NameOf(names, o, obj);
        if (n != "X" && n != "Y" && n != "Z") continue;
        if (NameOf(names, o, Read32(obj + o.outer)) == "Vector" &&
            NameOf(names, o, Read32(obj + o.cls)) == "FloatProperty")
            xyz[n[0] - 'X'] = obj;
    }
    if (!xyz[0] || !xyz[1] || !xyz[2]) return 0;
    for (uint32_t f = 4; f <= 0xC0; f += 4)
        if (Read32(xyz[0] + f) == 0 && Read32(xyz[1] + f) == 4 && Read32(xyz[2] + f) == 8)
            return f;
    return 0;
}

}  // namespace

#ifdef BSCOOP_VIEWTEST
bool DumpObjects(const wchar_t* outPath)
{
    Names names;
    if (!FindNames(names)) {
        Log("name table not found");
        return false;
    }
    Log("names at %p, string at entry+0x%X, %s", reinterpret_cast<void*>(names.header ? Read32(names.header) : names.data), names.text,
        names.wide ? "wide" : "narrow");

    Objects o;
    if (!FindObjects(names, o)) {
        Log("object array not found");
        return false;
    }
    Log("objects at %p, %u slots; class+0x%X name+0x%X outer+0x%X",
        reinterpret_cast<void*>(o.data), o.num, o.cls, o.name, o.outer);

    std::vector<uint32_t> objs(o.num);
    if (!SafeCopy(objs.data(), o.data, o.num * 4)) return false;
    uint32_t field = FindPropertyOffsetField(names, o, objs);
    Log("property offset field: 0x%X%s", field, field ? "" : " (not found)");

    FILE* f = nullptr;
    if (_wfopen_s(&f, outPath, L"w") || !f) {
        Log("cannot write the dump file");
        return false;
    }
    unsigned written = 0;
    for (uint32_t i = 0; i < o.num; ++i) {
        uint32_t obj = objs[i];
        if (!obj) continue;
        std::string cls = NameOf(names, o, Read32(obj + o.cls));
        fprintf(f, "%u %08X %s %s", i, obj, cls.c_str(), PathOf(names, o, obj).c_str());
        if (field && cls.size() > 8 && cls.compare(cls.size() - 8, 8, "Property") == 0)
            fprintf(f, " @0x%X", Read32(obj + field));
        fputc('\n', f);
        ++written;
    }
    fclose(f);
    Log("wrote %u objects", written);
    return true;
}
#endif

// ---- live player ----------------------------------------------------------

namespace {

struct Tracker {
    std::atomic<uint32_t> lastPlayer{0}, lastController{0}, lastIndex{0};
    bool ready = false;
    Names names;
    Objects objects;
    uint32_t controllerClass = 0, playerClass = 0;
    uint32_t pawn = 0, location = 0, rotation = 0;  // property offsets
    bool Resolved() const { return controllerClass && playerClass && pawn && location && rotation; }
} g_track;

// Other things read from the player, found by name along with the offsets above.
enum { kHealthF, kMaxHealthF, kEveF, kMaxEveF, kHandsF, kHoldableF, kLevelF, kPauserF, kTimeF, kFovF,
       kViewportF, kNoSaveF, kRoundsF, kPlasmidF, kFields };
Field g_fields[kFields] = {
    {"Pawn", "Health", 0}, {"ShockPawn", "MaxHealth", 0}, {"ShockPlayer", "BioAmmo", 0},
    {"ShockPlayer", "MaxBioAmmo", 0}, {"ShockPawn", "Hands", 0}, {"Hands", "CurrentHoldable", 0},
    {"Actor", "Level", 0}, {"LevelInfo", "Pauser", 0}, {"LevelInfo", "TimeSeconds", 0},
    {"Controller", "FovAngle", 0}, {"PlayerController", "Player", 0},
    {"ShockPlayerController", "SaveGameOptionDisabled", 0}, {"Weapon", "RoundsRemaining", 0},
    {"ShockPlayer", "ActiveAbility", 0},
};
uint32_t g_stateClass = 0;

// The array moves as levels load, so it is re-read from the global every time.
std::vector<uint32_t> CurrentObjects()
{
    uint32_t data = Read32(g_track.objects.header), num = Read32(g_track.objects.header + 4);
    if (!data || !num || num > 0x400000) return {};
    std::vector<uint32_t> objs(num);
    if (!SafeCopy(objs.data(), data, num * 4)) return {};
    return objs;
}

// Looks up the two classes and the three property offsets by name.
void Resolve(const std::vector<uint32_t>& objs)
{
    Tracker& t = g_track;
    uint32_t field = FindPropertyOffsetField(t.names, t.objects, objs);
    for (uint32_t obj : objs) {
        if (!obj) continue;
        std::string name = NameOf(t.names, t.objects, obj);
        if (name == "State" && NameOf(t.names, t.objects, Read32(obj + t.objects.cls)) == "Class") g_stateClass = obj;
        for (Field& f : g_fields) {
            if (!field || name != f.name || NameOf(t.names, t.objects, Read32(obj + t.objects.outer)) != f.owner) continue;
            std::string kind = NameOf(t.names, t.objects, Read32(obj + t.objects.cls));
            if (kind.size() > 8 && kind.compare(kind.size() - 8, 8, "Property") == 0) f.at = Read32(obj + field);
        }
        if (name != "ShockPlayer" && name != "ShockPlayerController" && name != "Pawn" &&
            name != "Location" && name != "Rotation")
            continue;
        std::string cls = NameOf(t.names, t.objects, Read32(obj + t.objects.cls));
        std::string outer = NameOf(t.names, t.objects, Read32(obj + t.objects.outer));
        if (cls == "Class") {
            if (name == "ShockPlayer") t.playerClass = obj;
            if (name == "ShockPlayerController") t.controllerClass = obj;
        } else if (field && cls == "StructProperty" && outer == "Actor") {
            if (name == "Location") t.location = Read32(obj + field);
            if (name == "Rotation") t.rotation = Read32(obj + field);
        } else if (field && cls == "ObjectProperty" && outer == "Controller" && name == "Pawn") {
            t.pawn = Read32(obj + field);
        }
    }
}

}  // namespace

static float ReadFloat(uint32_t object, int field)
{
    float v = 0;
    return object && g_fields[field].at && SafeCopy(&v, object + g_fields[field].at, 4) && v == v ? v : 0;
}

static uint32_t ReadObject(uint32_t object, int field)
{
    return object && g_fields[field].at ? Read32(object + g_fields[field].at) : 0;
}

// The script state an object is in. The engine keeps it in a small record the
// object points to; where, is worked out once by looking for a State there.
static std::string ScriptState(uint32_t object)
{
    static uint32_t record = 0, node = 0;
    if (!object || !g_stateClass) return {};
    auto state = [&](uint32_t r, uint32_t n) {
        uint32_t p = Read32(object + r), s = p ? Read32(p + n) : 0;
        return s && !(s & 3) && Read32(s + g_track.objects.cls) == g_stateClass ? s : 0;
    };
    if (!record) {
        for (uint32_t r = 4; r <= 0x60 && !record; r += 4)
            for (uint32_t n = 4; n <= 0x60; n += 4)
                if (state(r, n)) record = r, node = n;  // the last one is the state itself
        if (!record) return {};
        Log("player's hands: state record at +0x%X, state at +0x%X", record, node);
    }
    return NameOf(g_track.names, g_track.objects, state(record, node));
}

static uint8_t Percent(float value, float most)
{
    if (!(value > 0) || !(most > 0)) return 0;
    float p = std::ceil(value * 100 / most);
    return static_cast<uint8_t>(p > 100 ? 100 : p);
}

static int OwnPitch();
static std::atomic<bool> g_levelRuns{false};
bool LevelRuns() { return g_levelRuns; }

static void ReadCondition(PlayerState& out, uint32_t player)
{
    static ActionWatch watch;
    static uint32_t watched = 0;
    static float time = 0;
    static uint64_t movedAt = 0;
    uint64_t now = GetTickCount64();
    if (watched != player) {
        uint8_t count = watch.count;  // keep counting, or a new level would replay an action
        watch = ActionWatch();
        watch.count = count;
        watched = player;
        movedAt = now;
    }
    float health = ReadFloat(player, kHealthF), most = ReadFloat(player, kMaxHealthF);
    out.health = Percent(health, most);
    out.eve = Percent(ReadFloat(player, kEveF), ReadFloat(player, kMaxEveF));

    uint32_t hands = ReadObject(player, kHandsF), held = ReadObject(hands, kHoldableF);
    static uint32_t inHand = 0;
    static uint8_t weapon = kNoWeapon;
    bool swapped = held != inHand;
    if (swapped) {
        std::string cls = held ? NameOf(g_track.names, g_track.objects, Read32(held + g_track.objects.cls)) : "";
        inHand = held;
        weapon = WeaponOf(cls);
        Log("you: holding %s (weapon %d)", cls.empty() ? "nothing" : cls.c_str(), weapon);
    }
    out.weapon = weapon;
    static uint32_t chosen = 0;
    static uint8_t plasmid = 0;
    uint32_t ability = held ? 0 : ReadObject(player, kPlasmidF);  // a class, not an object of one
    if (ability != chosen) chosen = ability, plasmid = ability ? PlasmidOf(NameOf(g_track.names, g_track.objects, ability)) : 0;
    out.plasmid = plasmid;
    bool wrench = weapon == kWrench;
    int rounds = !swapped && IsGun(weapon) && g_fields[kRoundsF].at ? static_cast<int>(Read32(held + g_fields[kRoundsF].at)) : -1;
    std::string state = ScriptState(hands);
    uint8_t before = watch.count;
    watch.Step(state, wrench, most > 0 ? health / most : 0, now, rounds);
    static int logged = 0;
    if (watch.count != before && logged < 40) {
        ++logged;
        Log("you: action %d (%s)", watch.action, state.c_str());
    }
    // The body only turns; where the player looks up or down is the camera's.
    Camera eye;
    if (CameraNow(eye)) out.rotation[0] = OwnPitch();
    out.action = watch.action;
    out.actionCount = watch.count;

    // Paused by the game, or stopped because it is not on screen.
    uint32_t level = ReadObject(player, kLevelF);
    float t = ReadFloat(level, kTimeF);
    // Still on the loading screen ("press a key") until the clock starts to run.
    static uint32_t ranIn = 0;
    if (player != ranIn) ranIn = player, g_levelRuns = false;
    if (t < time || t > time + 5) g_levelRuns = false;  // another save was loaded
    else if (t > time && time > 0) g_levelRuns = true;
    if (t != time) time = t, movedAt = now;
#ifdef BSCOOP_VIEWTEST
    static uint64_t told = 0;
    if (now - told > 500) told = now, Log("test: level clock %.2f, menu %d, wanted %d, asked %d, held %d", t, ReadObject(level, kPauserF) != 0, PauseWanted(), PauseAsked(), PauseHeld());
#endif
    out.paused = !g_fields[kTimeF].at ? 0 : PauseWanted() || ReadObject(level, kPauserF) != 0 ? kInMenu
               : now - movedAt <= 700 || PauseHeld() ? kPlaying : PauseAsked() ? kKeyScreen : kLoading;
}

bool PlayerAlive() { return g_track.lastPlayer && ReadFloat(g_track.lastPlayer, kHealthF) > 0; }

bool SaveAllowed()
{
    uint32_t controller = g_track.lastController;
    return PlayerAlive() && controller && g_fields[kNoSaveF].at && Read32(controller + g_fields[kNoSaveF].at) == 0;
}

bool SceneOn()
{
    static Field at[2] = {{"ShockPlayer", "HudElementsDisabled", 0}, {"Actor", "Physics", 0}};
    static uint32_t mask = 0;
    static bool looked = false;
    uint32_t player = g_track.lastPlayer;
    if (!player) return false;
    if (!looked) {
        looked = true;
        FindFields(at, 2);
        uint32_t flag = FindObject("BoolProperty", "ShockGame.ShockPlayer.HudElementsDisabled");
        if (flag) mask = Read32(flag + 0x9C);
    }
    if (!mask || !at[0].at || !at[1].at || !(Read32(player + at[0].at) & mask)) return false;
    uint32_t physics = Read32(player + at[1].at) & 255;
    return physics != 2 && physics != 4 && physics != 5;  // walking, falling, swimming: the player is free
}

bool RideOn()
{
    static Field at[3] = {{"Pawn", "bCannotFall", 0}, {"Pawn", "bCanJump", 0}, {"Pawn", "bCanCrouch", 0}};
    static const char* const paths[] = {"Engine.Pawn.bCannotFall", "Engine.Pawn.bCanJump", "Engine.Pawn.bCanCrouch"};
    static uint32_t mask[3] = {};
    static bool looked = false;
    const uint32_t player = g_track.lastPlayer;
    if (!player) return false;
    if (!looked) {
        looked = true;
        FindFields(at, 3);
        for (int i = 0; i < 3; ++i) {
            const uint32_t flag = FindObject("BoolProperty", paths[i]);
            if (flag) mask[i] = Read32(flag + 0x9C);
            if (!mask[i] || !at[i].at) Log("scene: %s not found", paths[i]), mask[i] = 0;
        }
    }
    auto is = [&](int i) { return (Read32(player + at[i].at) & mask[i]) != 0; };
    return (mask[0] && is(0)) || (mask[1] && mask[2] && !is(1) && !is(2));
}

// The game asks its scripts for the camera while drawing each frame, just before
// it draws. The copy it keeps on the player controller is often long out of date.
constexpr uint32_t kCalcView = 0x10AC37D0 - 0x10900000, kDrawAsked = 0x10DDAFD2 - 0x10900000;
using CalcView = void(__thiscall*)(void*, void**, float*, int*);
CalcView g_calcView = nullptr;
uintptr_t g_drawAsked = 0;
std::mutex g_viewLock;
float g_viewAt[3];
int g_viewTurn[3];
int g_viewPitch = 0;  // where the player really looks, lying down or not
uint32_t g_viewOf = 0;

bool g_borrowed = false;
float g_borrowAt[3];
int g_borrowTurn[3];

bool g_from = false;       // the view starts from here, not from where the body is
float g_fromAt[3];
float g_liePart = 0, g_lieHeight = 0;
int g_liePitch = 0, g_lieRoll = 0;
uint64_t g_lieAt = 0;

void __fastcall MyCalcView(void* self, void*, void** actor, float* at, int* turn)
{
    bool drawing = reinterpret_cast<uintptr_t>(_ReturnAddress()) == g_drawAsked;
    g_calcView(self, actor, at, turn);
    if (!drawing) return;
    int pitch = turn[0];
    float body[3];
    if (g_from && g_track.lastPlayer && SafeCopy(body, g_track.lastPlayer + g_track.location, sizeof body))
        for (int i = 0; i < 3; ++i) at[i] += g_fromAt[i] - body[i];
    if (g_borrowed) {
        memcpy(at, g_borrowAt, sizeof g_borrowAt), memcpy(turn, g_borrowTurn, sizeof g_borrowTurn);
        pitch = turn[0];
    } else if (g_liePart > 0 && GetTickCount64() - g_lieAt < 1000) {
        if (g_lieHeight < at[2]) at[2] += (g_lieHeight - at[2]) * g_liePart;
        int up = static_cast<int16_t>(turn[0]) + static_cast<int>(g_liePitch * g_liePart);
        turn[0] = (up > 16000 ? 16000 : up) & 0xFFFF;
        turn[2] = (turn[2] + static_cast<int>(g_lieRoll * g_liePart)) & 0xFFFF;
    }
    std::lock_guard<std::mutex> hold(g_viewLock);
    g_viewPitch = pitch;
    memcpy(g_viewAt, at, sizeof g_viewAt);
    memcpy(g_viewTurn, turn, sizeof g_viewTurn);
    g_viewOf = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self));
}

bool CameraHook(uint8_t* base)
{
    static const uint8_t start[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8};
    if (g_calcView) return true;
    g_drawAsked = reinterpret_cast<uintptr_t>(base + kDrawAsked);
    g_calcView = reinterpret_cast<CalcView>(Detour(base + kCalcView, start, sizeof start, reinterpret_cast<void*>(&MyCalcView)));
    return g_calcView != nullptr;
}

void CameraBorrow(const float* at, const int* turn)
{
    g_borrowed = at != nullptr;
    if (at) memcpy(g_borrowAt, at, sizeof g_borrowAt), memcpy(g_borrowTurn, turn, sizeof g_borrowTurn);
}

static int OwnPitch()
{
    std::lock_guard<std::mutex> hold(g_viewLock);
    return g_viewPitch;
}

void CameraFrom(const float* at)
{
    g_from = at != nullptr;
    if (at) memcpy(g_fromAt, at, sizeof g_fromAt);
}

void CameraLie(float part, float height, int pitch, int roll)
{
    g_liePart = part;
    g_lieHeight = height;
    g_liePitch = pitch;
    g_lieRoll = roll;
    g_lieAt = GetTickCount64();
}

bool CameraNow(Camera& out)
{
    const Tracker& t = g_track;
    uint32_t controller = t.lastController;
    if (!t.lastPlayer || !controller) return false;
    {
        std::lock_guard<std::mutex> hold(g_viewLock);
        if (g_viewOf != controller) return false;
        memcpy(out.at, g_viewAt, sizeof out.at);
        memcpy(out.rotation, g_viewTurn, sizeof out.rotation);
    }
    out.fov = ReadFloat(controller, kFovF);
    // The game widens its view by the field-of-view setting, 75 being normal.
    uint32_t viewport = ReadObject(controller, kViewportF), client = viewport ? Read32(viewport + 0xA8) : 0;
    auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    int setting = client ? static_cast<int>(Read32(client + 0x74)) : 0;
    if (!Read32(base + (0x12188610 - 0x10900000)) && setting >= 40 && setting <= 150) out.fov *= setting / 75.0f;
    if (out.fov > 150) out.fov = 150;
    return true;
}

#ifdef BSCOOP_VIEWTEST
// Test build: turns the player by this much from where they first looked.
void TestTurn(int yaw)
{
    uint32_t c = g_track.lastController;
    if (!c) return;
    int* at = reinterpret_cast<int*>(static_cast<uintptr_t>(c + g_track.rotation + 4));
    *at = yaw & 0xFFFF;
    at[-1] = 0;  // level
}
int TestYaw() { uint32_t c = g_track.lastController; return c ? static_cast<int>(Read32(c + g_track.rotation + 4)) : 0; }
#endif

constexpr uint32_t kPhysics = 0x90, kCollisionHeight = 0x300;  // in Engine.Actor

static void StandUp(PlayerState& s, uint32_t player)
{
    float half = 0;  // from the middle to the feet; less when crouching
    uint8_t physics = 0;
    s.stance = SafeCopy(&physics, player + kPhysics, 1) && physics == 4 ? kInAir : kUpright;  // 2 on the floor, 4 in a jump (watched in the game)
    if (SafeCopy(&half, player + kCollisionHeight, sizeof half) && half > 10 && half < kStandingHeight) {
        s.location[2] += kStandingHeight - half;
        if (half < kStandingHeight - 8) s.stance = kCrouched;
    }
}

// The suit goes on in parts, each a lasting bonus or mark on the player that the
// game keeps in its saves. The body part (and all of it together) is a bonus:
// ShockPawn.ModManager has a map of them at +0x50, 16 bytes each, name at +4.
static uint8_t SuitOn(uint32_t player)
{
    static uint32_t of = 0;
    static uint64_t next = 0;
    static uint8_t on = 0;
    uint64_t now = GetTickCount64();
    if (player == of && now < next) return on;
    of = player, next = now + 500, on = 0;
    static Field mods = {"ShockPawn", "ModManager", 0};
    static int tries = 0;
    if (!mods.at && tries < 5) ++tries, FindFields(&mods, 1);
    uint32_t manager = mods.at ? Read32(player + mods.at) : 0, map[2] = {};
    if (!manager || !SafeCopy(map, manager + 0x50, sizeof map) || !map[0] || map[1] > 4000) return 0;
    for (uint32_t i = 0; i < map[1] && !on; ++i) {
        uint32_t pair[3];
        char name[96];
        if (!SafeCopy(pair, map[0] + 16 * i, sizeof pair)) break;
        if (NameText(static_cast<int>(pair[1]), name, sizeof name))
            on = strstr(name, "_BigDaddyArmor_spec") || strstr(name, "_PlayerIsAProtector_spec");
    }
    return on;
}

bool PlayerOnGround()
{
    constexpr uint8_t kWalking = 1;  // PHYS_Walking
    uint8_t physics = 0;
    if (!g_track.lastPlayer || !SafeCopy(&physics, g_track.lastPlayer + kPhysics, 1)) return false;
    static int logged = 0, before = -1;
    if (physics != before && logged < 20) {
        ++logged;
        Log("player movement type %d", physics);
    }
    before = physics;
    return physics == kWalking;
}

bool ReadPlayer(PlayerState& out)
{
    static std::recursive_mutex lock;
    std::lock_guard<std::recursive_mutex> hold(lock);
    Tracker& t = g_track;
    // Start over if the name table has moved since it was found.
    if (t.ready && (t.names.Get(0) != "None" || t.names.Get(1) != "ByteProperty")) t.ready = false;
    if (!t.ready) {
        if (!FindNames(t.names) || !FindObjects(t.names, t.objects)) return false;
        t.ready = true;
        Log("player tracker ready (%s)", t.names.header ? "engine tables" : "searched");
    }
    std::vector<uint32_t> objs = CurrentObjects();
    if (t.Resolved() && (NameOf(t.names, t.objects, t.controllerClass) != "ShockPlayerController" ||
                         NameOf(t.names, t.objects, t.playerClass) != "ShockPlayer"))
        t.controllerClass = t.playerClass = 0;  // loaded again somewhere else
    if (!t.Resolved()) {
        Resolve(objs);
        if (!t.Resolved()) return false;
        Log("Pawn at +0x%X, Location at +0x%X, Rotation at +0x%X", t.pawn, t.location, t.rotation);
    }
    // The player is whatever a live player controller is driving, so a body
    // left over from an earlier level is never picked.
    for (size_t i = objs.size(); i-- > 0;) {
        uint32_t controller = objs[i];
        if (!controller || Read32(controller + t.objects.cls) != t.controllerClass) continue;
        uint32_t player = Read32(controller + t.pawn);
        if (!player || Read32(player + t.objects.cls) != t.playerClass) continue;
        if (!SafeCopy(out.location, player + t.location, sizeof out.location) ||
            !SafeCopy(out.rotation, player + t.rotation, sizeof out.rotation))
            continue;
        StandUp(out, player);
        out.suit = SuitOn(player);
        ReadCondition(out, player);
        strncpy_s(out.path, PathOf(t.names, t.objects, player).c_str(), _TRUNCATE);
        t.lastController = controller;
        t.lastIndex = static_cast<uint32_t>(i);
        t.lastPlayer = player;
        return true;
    }
    t.lastPlayer = 0;
    return false;
}

uint32_t PlayerObject() { return g_track.lastPlayer; }

bool PlayerNow(PlayerState& out)
{
    const Tracker& t = g_track;
    uint32_t player = t.lastPlayer, controller = t.lastController;
    return player && controller && ObjectAt(t.lastIndex) == controller &&
           ClassOf(controller) == t.controllerClass && Read32(controller + t.pawn) == player &&
           ClassOf(player) == t.playerClass &&
           SafeCopy(out.location, player + t.location, sizeof out.location) &&
           SafeCopy(out.rotation, player + t.rotation, sizeof out.rotation);
}

uint32_t ObjectAt(uint32_t index)
{
    uint32_t data = Read32(g_track.objects.header), num = Read32(g_track.objects.header + 4);
    return data && index < num ? Read32(data + index * 4) : 0;
}

uint32_t ObjectIndex(uint32_t object)
{
    std::vector<uint32_t> objs = CurrentObjects();
    for (size_t i = 0; i < objs.size(); ++i)
        if (objs[i] == object) return static_cast<uint32_t>(i);
    return 0xFFFFFFFF;
}

uint32_t ClassOf(uint32_t object) { return object ? Read32(object + g_track.objects.cls) : 0; }

bool Peek(void* out, uint32_t at, uint32_t size) { return at && SafeCopy(out, at, size); }
uint32_t PlayerController() { return g_track.lastController; }
int NameNumber(uint32_t object) { return object ? static_cast<int>(Read32(object + g_track.objects.name)) : 0; }
int NameSuffix(uint32_t object) { return object ? static_cast<int>(Read32(object + g_track.objects.name + 4)) : 0; }

int NameCount()
{
    const uint32_t n = g_track.ready && g_track.names.header ? Read32(g_track.names.header + 4) : 0;
    return n < 0x100000 ? static_cast<int>(n) : 0;
}

bool NameText(int number, char* out, int size)
{
    std::string s = number >= 0 ? g_track.names.Get(static_cast<uint32_t>(number)) : std::string();
    strncpy_s(out, size, s.c_str(), _TRUNCATE);
    return !s.empty();
}

void PathText(uint32_t object, char* out, int size)
{
    strncpy_s(out, size, object ? PathOf(g_track.names, g_track.objects, object).c_str() : "", _TRUNCATE);
}

void FindFields(Field* fields, int count)
{
    if (!g_track.ready) return;
    std::vector<uint32_t> objs = CurrentObjects();
    uint32_t field = FindPropertyOffsetField(g_track.names, g_track.objects, objs);
    if (!field) return;
    for (uint32_t obj : objs) {
        if (!obj) continue;
        std::string name = NameOf(g_track.names, g_track.objects, obj);
        for (int i = 0; i < count; ++i) {
            if (_stricmp(name.c_str(), fields[i].name) || _stricmp(NameOf(g_track.names, g_track.objects, Read32(obj + g_track.objects.outer)).c_str(), fields[i].owner)) continue;
            std::string kind = NameOf(g_track.names, g_track.objects, ClassOf(obj));
            if (kind.size() > 8 && kind.compare(kind.size() - 8, 8, "Property") == 0) fields[i].at = Read32(obj + field);
        }
    }
}

// Every name the game has, by its text in lower case. Read once and then only
// added to: going through all of them for each question made the game stutter.
struct NameIndex {
    std::unordered_map<std::string, int> by;
    std::vector<uint32_t> empty;  // places with no name in them yet
    uint32_t read = 0;
    std::mutex lock;

    static std::string Lower(std::string s)
    {
        for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32;
        return s;
    }
    bool Add(uint32_t n)
    {
        std::string s = g_track.names.Get(n);
        if (s.empty()) return false;
        by.emplace(Lower(std::move(s)), static_cast<int>(n));
        return true;
    }
    int Find(const char* text)
    {
        std::lock_guard<std::mutex> hold(lock);
        if (!*text || !g_track.ready || !g_track.names.header) return -1;
        std::string want = Lower(text);
        auto it = by.find(want);
        if (it != by.end() && _stricmp(g_track.names.Get(it->second).c_str(), text) == 0) return it->second;
        if (it != by.end()) by.clear(), empty.clear(), read = 0;  // the game has moved its names
        empty.erase(std::remove_if(empty.begin(), empty.end(), [&](uint32_t n) { return Add(n); }), empty.end());
        for (uint32_t total = Read32(g_track.names.header + 4); read < total && read < 0x400000; ++read)
            if (!Add(read)) empty.push_back(read);
        it = by.find(want);
        return it == by.end() ? -1 : it->second;
    }
} g_nameIndex;

bool IsKind(uint32_t object, const char* cls) { return IsClass(ClassOf(object), cls); }

bool IsClass(uint32_t c, const char* cls)
{
    static std::mutex lock;
    // By name as well: after a load another class can be where this one was.
    static std::map<std::pair<uint64_t, std::string>, bool> known;
    static uint32_t parentAt = 0;
    if (!c) return false;
    std::lock_guard<std::mutex> hold(lock);
    if (!parentAt) {  // where a class says what it was made from: seen on two that are known
        uint32_t player = FindObject("Class", "ShockGame.ShockPlayer"), pawn = FindObject("Class", "ShockGame.ShockPawn");
        uint32_t body = FindObject("Class", "ShockGame.DeadBodyContainer"), box = FindObject("Class", "ShockGame.AnimatedContainer");
        for (uint32_t at = 0x20; player && pawn && body && box && at < 0xA0 && !parentAt; at += 4)
            if (Read32(player + at) == pawn && Read32(body + at) == box) parentAt = at;
        if (!parentAt) return false;
    }
    std::pair<uint64_t, std::string> key(static_cast<uint64_t>(NameNumber(c)) << 32 | c, cls);
    auto it = known.find(key);
    if (it != known.end()) return it->second;
    bool yes = false;
    for (int up = 0; c && up < 20 && !yes; ++up, c = Read32(c + parentAt)) yes = _stricmp(NameOf(g_track.names, g_track.objects, c).c_str(), cls) == 0;
    if (known.size() > 5000) known.clear();
    return known[key] = yes;
}

void FindNameNumbers(const char* const* texts, int count, int* out)
{
    for (int i = 0; i < count; ++i) out[i] = g_nameIndex.Find(texts[i]);
}

uint32_t FindObject(const char* className, const char* path)
{
    if (!g_track.ready) return 0;
    const char* dot = strrchr(path, '.');
    int leaf = g_nameIndex.Find(dot ? dot + 1 : path), cls = g_nameIndex.Find(className);
    if (leaf < 0 || cls < 0) return 0;  // nothing can be called that
    for (uint32_t obj : CurrentObjects())
        if (obj && NameNumber(obj) == leaf && NameNumber(ClassOf(obj)) == cls &&
            _stricmp(PathOf(g_track.names, g_track.objects, obj).c_str(), path) == 0)
            return obj;
    return 0;
}
