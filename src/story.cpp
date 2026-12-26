// Watches the level's scripts start, and starts the friend's here.
#include "shared.h"
#include "dumper.h"
#include "script.h"
#include "story.h"
#include "world.h"

#include <atomic>
#include <cmath>
#include <deque>
#include <mutex>

namespace {

enum { kLabel, kFlags, kLevel, kOn, kFields };
Field g_f[kFields] = {{"Actor", "Label", 0}, {"Script", "enabled", 0}, {"Actor", "XLevel", 0}, {"Script", "scriptMessageClass", 0}};
constexpr uint32_t kEnabled = 1, kExecuting = 4;

struct Part { uint64_t id; bool personal, scene; uint8_t item; };
struct Waiting { uint64_t id, until; };

std::mutex g_lock;
StoryBook g_book;
std::map<uint32_t, Part> g_scripts;       // by object
std::map<uint64_t, uint32_t> g_byId;
std::deque<Waiting> g_in;
uint32_t g_forPlayer = 0;
int g_startName = 0;
bool g_together = false, g_ours = false;  // g_ours: this start is one we asked for
uint64_t g_togetherAt = 0;

uint32_t Get(uint32_t at) { uint32_t v = 0; Peek(&v, at, 4); return v; }

// What the friend's own copy of a thing would have given this player.
struct Item { const char* label; const char* cls; const char* path; uint32_t object; };
Item g_items[] = {{"", "", "", 0},
                  {"GotWrenchNew", "Class", "ShockDesignerClasses.WrenchPickupItem", 0},
                  {"GotPistol", "Class", "ShockDesignerClasses.PistolAndStandardBullet", 0},
                  {"GotElectricBolt", "Class", "ShockGame.ElectricBolt", 0}};
int g_itemCall[2];                        // GetNumberOfItems, GiveItemClass
int g_moveCall[2];                        // SetLocation, SetRotation
float g_kinAt[3];
int g_kinYaw = 0;
bool g_kinSeen = false;
std::atomic<bool> g_brought{false};

// Scripts that take the player's hands or legs, or are part of a scene that does.
// Some walk the player to a spot and wait until they are there, however far.
std::map<uint32_t, std::vector<uint32_t>> g_byLabel;  // while the level is looked through
bool TakesControl(uint32_t script, int depth)
{
    uint32_t list[2] = {};
    if (depth > 4 || !Peek(list, script + 0x458, sizeof list) || list[1] > 300) return false;
    for (uint32_t i = 0; i < list[1]; ++i) {
        uint32_t action = Get(list[0] + 4 * i);
        char kind[64] = "";
        NameText(NameNumber(ClassOf(action)), kind, sizeof kind);
        if (!strcmp(kind, "ActionForcePlayerMove") || !strcmp(kind, "ActionDisablePlayerMovement") ||
            !strcmp(kind, "ActionPlayScriptedHandAnimation") || !strcmp(kind, "ActionChangeLevel") ||
            !strcmp(kind, "ActionLockDoor")) return true;  // a locked door would keep the two apart
        if (strstr(kind, "ExecuteScript")) {
            auto it = g_byLabel.find(Get(action + 0x7C));
            if (it != g_byLabel.end()) for (uint32_t child : it->second) if (child != script && TakesControl(child, depth + 1)) return true;
        }
    }
    return false;
}

// Not shared: what is about one player's own body, ammunition or map.
bool Personal(const char* on, const char* label)
{
    static const char* const kOwn[] = {"MessageLevelStarted", "MessageSavegameRestored", "MessagePlayerResurrected",
                                       "MessagePlayerChangedMapUIRegion", "MessagePlayerFiredWeapon", "MessagePlayerUsedAbility",
                                       "MessagePlayerSavedGatherer", "MessagePlayerPacifiedGatherer", "MessagePlayerCollectedGatherer",
                                       "MessagePlayerStartedSavingGatherer", "MessagePlayerStartedPacifyingGatherer"};
    for (const char* o : kOwn) if (!_stricmp(on, o)) return true;
    return !_stricmp(label, "BloodAlcoholLevel");
}

void Describe(uint32_t script, char* out, int size)
{
    char label[64] = "";
    NameText(static_cast<int>(Get(script + g_f[kLabel].at)), label, sizeof label);
    sprintf_s(out, size, "%s_%d", label, NameSuffix(script));
}

// ---- the game's own start of a script ----

// Everything written in the game's script language runs through one function.
using Interpret = void(__thiscall*)(void* self, void* frame, void* result);
Interpret g_interpret = nullptr;
uint32_t g_execute = 0, g_child = 0;      // the script's own start, and its start by another script
int g_inChild = 0;

bool MayStart(uint32_t script)
{
    std::lock_guard<std::mutex> hold(g_lock);
    auto it = g_scripts.find(script);
    if (g_ours || g_inChild || it == g_scripts.end() || it->second.personal || PlayerObject() != g_forPlayer) return true;
    bool yes = g_book.Starts(it->second.id, GetTickCount64());
    char what[96];
    Describe(script, what, sizeof what);
    Log(yes ? "story: %s starts" : "story: %s has already run for your friend, not again", what);
    return yes;
}

bool IsScene(uint32_t script)
{
    std::lock_guard<std::mutex> hold(g_lock);
    auto it = g_scripts.find(script);
    return it != g_scripts.end() && it->second.scene;
}

// A hacked keypad opens its door without a script, so it is passed on by name.
// (The right code does start one, and is shared like any other.)
uint32_t g_keypadHacked = 0;
int g_keypadUsed = 0;
std::vector<std::string> g_unlocked;      // to tell the friend; under g_lock
std::vector<uint32_t> g_unlock;           // to open here; under g_lock

uint32_t FindNumbered(const char* cls, const char* path, int suffix)
{
    for (uint32_t i = 0; i < 400000; ++i) {
        uint32_t o = ObjectAt(i);
        char text[128] = "";
        if (!o || NameSuffix(o) != suffix || !NameText(NameNumber(ClassOf(o)), text, sizeof text) || _stricmp(text, cls)) continue;
        PathText(o, text, sizeof text);
        if (!_stricmp(text, path)) return o;
    }
    return 0;
}

void KeypadHacked(uint32_t keypad)
{
    char kind[64] = "", path[128] = "";
    NameText(NameNumber(ClassOf(keypad)), kind, sizeof kind);
    PathText(keypad, path, sizeof path);
    char full[220];
    sprintf_s(full, "%s %d %s", kind, NameSuffix(keypad), path);
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_together && g_unlocked.size() < 50) g_unlocked.push_back(full);
    Log("story: keypad hacked, %s_%d", path, NameSuffix(keypad));
}

void __fastcall OnInterpret(void* self, void*, void* frame, void* result)
{
    uint32_t function = static_cast<uint32_t*>(frame)[1];
    if (function == g_execute) {
        uint32_t script = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self));
        if (!MayStart(script)) return;
        if (DownedLife() && IsScene(script)) DownedGetUp();
    }
    DownedMove(function, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self)));
    if (DownedUse(function)) return;
    if (function && function == g_keypadHacked) KeypadHacked(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self)));
    if (function == g_child) {
        ++g_inChild;
        g_interpret(self, frame, result);
        --g_inChild;
        return;
    }
    g_interpret(self, frame, result);
}

// A scene that walks the player somewhere waits until they are there. If
// something is in the way it would wait for ever, so after a while put them there.
void FinishWalk(uint64_t now)
{
    static uint32_t of = 0;
    static float to[3], at[3];
    static bool walking = false;
    static uint64_t still = 0;
    uint32_t player = PlayerObject();
    float target[3];
    PlayerState me = {};
    if (!player || !PlayerNow(me) || !Peek(target, Get(player + 0x450) + 0x9E4, sizeof target)) return;
    if (player != of || memcmp(target, to, sizeof to)) {
        walking = player == of && (target[0] || target[1]);
        of = player;
        memcpy(to, target, sizeof to);
        still = now;
    }
    auto apart = [](const float* a, const float* b) { return std::hypot(a[0] - b[0], a[1] - b[1]); };
    if (!walking) return;
    if (apart(me.location, to) < 40) {
        walking = false;
        return;
    }
    if (apart(me.location, at) > 3) memcpy(at, me.location, sizeof at), still = now;
    if (!(Get(Get(player + 0x450) + 0x9E0) & 1) || now - still < 6000) return;  // the first is set while it goes on
    walking = false;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        bool scene = false;
        if (player == g_forPlayer)
            for (auto& p : g_scripts) scene |= p.second.scene && (Get(p.first + g_f[kFlags].at) & kExecuting);
        if (!scene) return;
    }
    Code c;
    ScriptCall(player, g_moveCall[0], c.Vector(to).Bool(true));
    Log("story: could not walk to the scene's place; put there");
}

}  // namespace

void StoryPrepare(bool together, const float kinAt[3], int kinYaw)
{
    uint32_t player = PlayerObject();
    if (player && !g_f[kOn].at) FindFields(g_f, kFields);
    static uint64_t nextLook = 0;
    static int looks = 0;
    uint64_t now = GetTickCount64();
    bool fresh = player != g_forPlayer;
    if (fresh) looks = 0;
    if (player && g_f[kOn].at && (fresh || (looks < 6 && now >= nextLook))) {  // the game clears an old level away late
        nextLook = now + 5000 * ++looks;
        const char* names[] = {"executeFromExec"};
        FindNameNumbers(names, 1, &g_startName);
        uint32_t execute = FindObject("Function", "Scripting.Script.execute");
        uint32_t child = FindObject("Function", "Scripting.Script.executeScriptFromScriptAction");
        g_keypadHacked = FindObject("Function", "ShockGame.DoorKeypadControl.OnHackSucceeded");
        const char* used[] = {"KeypadUsed"};
        FindNameNumbers(used, 1, &g_keypadUsed);
        if (!g_keypadHacked || g_keypadUsed <= 0) Log("story: keypads not found, a hacked one opens for one player only");
        std::map<uint32_t, Part> scripts;
        std::map<uint64_t, uint32_t> byId;
        g_byLabel.clear();
        int kind = 0;
        const char* script[] = {"Script"};
        FindNameNumbers(script, 1, &kind);
        for (uint32_t i = 0; i < 400000; ++i) {
            uint32_t o = ObjectAt(i);
            if (!o || NameNumber(ClassOf(o)) != kind) continue;
            if (Get(o + g_f[kLevel].at) != Get(player + g_f[kLevel].at)) continue;  // left over from an earlier load
            char path[128] = "", label[64] = "", on[64] = "";
            PathText(o, path, sizeof path);
            NameText(static_cast<int>(Get(o + g_f[kLabel].at)), label, sizeof label);
            NameText(NameNumber(Get(o + g_f[kOn].at)), on, sizeof on);
            uint64_t id = 14695981039346656037ull;
            for (const char* c = path; *c; ++c) id = (id ^ static_cast<uint8_t>(*c >= 'A' && *c <= 'Z' ? *c + 32 : *c)) * 1099511628211ull;
            id += static_cast<uint64_t>(NameSuffix(o)) * 0x9E3779B97F4A7C15ull;
            uint8_t item = 0;
            for (uint8_t k = 1; k < 4; ++k) if (!_stricmp(label, g_items[k].label)) item = k;
            scripts[o] = {id, Personal(on, label), false, item};
            g_byLabel[Get(o + g_f[kLabel].at)].push_back(o);
            byId[id] = o;
        }
        int scenes = 0;
        for (auto& p : scripts) {
            char label[64] = "";
            NameText(static_cast<int>(Get(p.first + g_f[kLabel].at)), label, sizeof label);
            p.second.scene = TakesControl(p.first, 0) || !_stricmp(label, "ElevatorUp") || !_stricmp(label, "ElevatorDown");
            scenes += p.second.scene;
        }
        const char* calls[] = {"GetNumberOfItems", "GiveItemClass"};
        const char* moves[] = {"SetLocation", "SetRotation"};
        std::lock_guard<std::mutex> hold(g_lock);
        FindNameNumbers(calls, 2, g_itemCall);
        FindNameNumbers(moves, 2, g_moveCall);
        for (Item& k : g_items) k.object = *k.path ? FindObject(k.cls, k.path) : 0;
        g_scripts.swap(scripts);
        g_byId.swap(byId);
        if (fresh) g_book.Forget(), g_in.clear();
        g_execute = execute;
        g_child = child;
        g_forPlayer = player;
        static size_t said = 0;
        if (fresh || said != g_scripts.size()) Log("story: %u scripts in this level, %d of them scenes", static_cast<unsigned>(g_scripts.size()), scenes);
        said = g_scripts.size();
    }
    std::lock_guard<std::mutex> hold(g_lock);
    g_together = together;
    g_togetherAt = now;
    g_kinSeen = kinAt != nullptr;
    if (kinAt) memcpy(g_kinAt, kinAt, sizeof g_kinAt), g_kinYaw = kinYaw;
}

bool StoryBrought() { return g_brought.exchange(false); }

void StoryMark()
{
    std::lock_guard<std::mutex> hold(g_lock);
    g_book.Forget();
}

void StoryFrame()
{
    static bool tried = false;
    if (!tried) {
        tried = true;
        static const uint8_t start[] = {0x55, 0x8B, 0xEC, 0x81, 0xEC, 0x00, 0x04, 0x00, 0x00};
        g_interpret = reinterpret_cast<Interpret>(Detour(reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr)) + 0x725930, start,
                                                         sizeof start, reinterpret_cast<void*>(&OnInterpret)));
        if (!g_interpret) Log("story: this game build is not the one the mod knows; the story is not shared");
    }
    uint64_t now = GetTickCount64();
    FinishWalk(now);
    std::vector<uint32_t> start;
    bool scene = false, far_ = false;
    std::vector<uint32_t> items;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        PlayerState me = {};
        if (!g_interpret || !g_together || now - g_togetherAt > 2000 || PlayerObject() != g_forPlayer || !PlayerNow(me)) return;
        for (size_t n = g_in.size(); n--;) {
            Waiting w = g_in.front();
            g_in.pop_front();
            auto it = g_byId.find(w.id);
            if (it == g_byId.end()) continue;
            uint32_t flags = Get(it->second + g_f[kFlags].at);
            char what[96];
            Describe(it->second, what, sizeof what);
            if (!(flags & kEnabled) || (flags & kExecuting)) {  // perhaps something before it is still to come
                if (now < w.until) g_in.push_back(w);
                else Log("story: %s started for your friend; here it is %s", what, flags & kExecuting ? "still running" : "switched off");
                continue;
            }
            if (!g_book.Heard(w.id, now)) continue;
            Log("story: %s starts, set off by your friend", what);
            start.push_back(it->second);
            const Part& part = g_scripts[it->second];
            scene |= part.scene;
            if (part.item) items.push_back(g_items[part.item].object);
        }
    }
    uint32_t player = PlayerObject();
    if (scene) DownedGetUp();
    if (scene && g_kinSeen) {
        PlayerState me = {};
        if (PlayerNow(me)) {
            float dx = me.location[0] - g_kinAt[0], dy = me.location[1] - g_kinAt[1], dz = me.location[2] - g_kinAt[2];
            far_ = dx * dx + dy * dy + dz * dz > 350.0f * 350.0f;
        }
        if (far_) {
            Code c;
            ScriptCall(player, g_moveCall[0], c.Vector(g_kinAt).Bool(true));
            Log("story: brought to your friend for the scene");
            g_brought = true;
        }
    }
    for (uint32_t item : items) {
        // Taken by the friend in their game; this player's own is given with it.
        if (!item || !ScriptHas(player, g_itemCall[1])) continue;
        Code c;
        ScriptCall(player, g_itemCall[1], c.Int(1).Object(item));
        Log("story: given what your friend found");
    }
    std::vector<uint32_t> doors;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        doors.swap(g_unlock);
    }
    for (uint32_t keypad : doors) {
        Code c;
        if (ScriptCall(keypad, g_keypadUsed, c.Bool(true))) Log("story: your friend hacked a keypad, open here too");
    }
    for (uint32_t s : start) {
        g_ours = true;
        ScriptCall(s, g_startName, Code());
        g_ours = false;
    }
}

// Messages: 'S' and the scripts that started.
void StoryTalk(const NoteSender& send)
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_together) return;
    while (!g_unlocked.empty()) {
        std::vector<uint8_t> m(1, 'K');
        m.insert(m.end(), g_unlocked.front().begin(), g_unlocked.front().end());
        if (!send(m, true)) break;
        g_unlocked.erase(g_unlocked.begin());
    }
    for (;;) {
        std::vector<uint64_t> news = g_book.TakeNews(100);
        if (news.empty()) return;
        std::vector<uint8_t> m(1, 'S');
        m.insert(m.end(), reinterpret_cast<uint8_t*>(news.data()), reinterpret_cast<uint8_t*>(news.data() + news.size()));
        if (!send(m, true)) {
            g_book.Unsent(news);  // must not be lost: the friend could be stuck behind a door
            return;
        }
    }
}

bool StoryHear(uint64_t now, const std::vector<uint8_t>& note)
{
    if (!note.empty() && note[0] == 'K') {
        std::string all(note.begin() + 1, note.end());
        size_t gap = all.find(' '), next = gap == std::string::npos ? gap : all.find(' ', gap + 1);
        if (next == std::string::npos || all.size() > 210 || all.find("Keypad") == std::string::npos) return true;
        uint32_t keypad = FindNumbered(all.substr(0, gap).c_str(), all.substr(next + 1).c_str(), atoi(all.c_str() + gap + 1));
        std::lock_guard<std::mutex> hold(g_lock);
        if (keypad && g_together && g_unlock.size() < 50) g_unlock.push_back(keypad);
        else Log("story: your friend hacked a keypad that is not here, %s", all.c_str());
        return true;
    }
    if (note.empty() || note[0] != 'S') return false;
    std::lock_guard<std::mutex> hold(g_lock);
    for (size_t at = 1; at + 8 <= note.size() && g_in.size() < 1000; at += 8) {
        Waiting w;
        memcpy(&w.id, &note[at], 8);
        w.until = now + 8000;
        g_in.push_back(w);
    }
    return true;
}

#ifdef BSCOOP_VIEWTEST
bool StoryTestStart(uint32_t script)  // as if something in this game had set it off
{
    if (!MayStart(script)) return false;
    if (DownedLife() && IsScene(script)) DownedGetUp();
    g_ours = true;
    bool ok = ScriptCall(script, g_startName, Code());
    g_ours = false;
    return ok;
}
#endif
