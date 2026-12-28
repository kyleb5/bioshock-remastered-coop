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
#include <set>

namespace {

enum { kLabel, kFlags, kLevel, kOn, kFields };
Field g_f[kFields] = {{"Actor", "Label", 0}, {"Script", "enabled", 0}, {"Actor", "XLevel", 0}, {"Script", "scriptMessageClass", 0}};
constexpr uint32_t kEnabled = 1, kExecuting = 4;

struct Part { uint64_t id; bool personal, scene; uint8_t item; Cause cause; int pool; uint32_t give; std::string message; bool together, wild; };
struct Waiting { uint64_t id, until; std::string why; };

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
float GetF(uint32_t at) { float v = 0; Peek(&v, at, 4); return v == v ? v : 0; }

// What the scripts ask about, so that both games hear the same.
enum { kMessage, kQueue, kFilter, kActual, kParent, kValue, kLeast, kMost, kAsked, kGetClass, kItemClass, kAskFields };
Field g_ask[kAskFields] = {{"Script", "currentMessage", 0}, {"Script", "messageQueue", 0}, {"Script", "messageFilter", 0},
                           {"MessageSomethingDoneToItem", "ActualClass", 0}, {"Action", "parentScript", 0}, {"VariableFloat", "value", 0},
                           {"ActionRandomNumber", "minimum", 0}, {"ActionRandomNumber", "maximum", 0}, {"ActionGetMessageValue", "property", 0},
                           {"ActionGetNumItemsInPlayersInventory", "ItemClass", 0}, {"ActionShockInventory", "ItemClass", 0}};
uint32_t g_askValue = 0, g_askItems = 0, g_askDice = 0, g_takeItems = 0;  // the functions
uint32_t g_floatClass = 0, g_nameClass = 0, g_boolClass = 0;
int g_askCall[2];                         // GetPropertyTextByName, newTemporaryVariable
std::map<uint32_t, std::string> g_whys;   // scripts started for the friend, and what set them off there; under g_lock
Dice g_dice;                              // under g_lock
Pockets g_pockets;                        // under g_lock
uint32_t g_poolClass[kStoryItemCount];
int g_poolMine[kStoryItemCount];
bool g_poolNews = false;
const char* const kAsks[] = {"RA", "Keycode", "ObjectClass", "ObjectLabel", "PhotoScore", "PatrolName", "PawnLabel", "PawnHealth", "Instigator",
                             "Trigger", "AIName", "SuccessfulHack", "ContainerLabel", "Amount"};
std::map<std::string, int> g_askNames;    // under g_lock

// With its number: "R-_34" is "R-" and 34 to the game.
void FullName(uint32_t object, char* out, int size)
{
    char text[64] = "";
    NameText(NameNumber(object), text, sizeof text);
    const int n = NameSuffix(object);
    if (n > 0) sprintf_s(out, size, "%s_%d", text, n - 1);
    else strcpy_s(out, size, text);
}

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
Field g_moves[3] = {{"ActionTeleportPawnToLocation", "PawnLabel", 0}, {"ActionSetOrUnsetInputContext", "Context", 0}, {"ActionSetOrUnsetInputContext", "Unset", 0}};
bool TakesControl(uint32_t script, int depth)
{
    uint32_t list[2] = {};
    if (depth > 4 || !Peek(list, script + 0x458, sizeof list) || list[1] > 300) return false;
    for (uint32_t i = 0; i < list[1]; ++i) {
        uint32_t action = Get(list[0] + 4 * i);
        char kind[64] = "";
        NameText(NameNumber(ClassOf(action)), kind, sizeof kind);
        if (!strcmp(kind, "ActionForcePlayerMove") || !strcmp(kind, "ActionDisablePlayerMovement") ||
            !strcmp(kind, "ActionPlayScriptedHandAnimation") || !strcmp(kind, "ActionChangeLevel") || !strcmp(kind, "ActionStartScriptedHandAnimationSequence")) return true;
        // The same by other means: put somewhere, or the keys taken away altogether.
        char word[64] = "";
        if (!strcmp(kind, "ActionTeleportPawnToLocation") && g_moves[0].at) {
            NameText(static_cast<int>(Get(action + g_moves[0].at)), word, sizeof word);
            if (!_stricmp(word, "Player")) return true;
        }
        if (!strcmp(kind, "ActionSetOrUnsetInputContext") && g_moves[1].at && g_moves[2].at && !(Get(action + g_moves[2].at) & 1)) {
            NameText(static_cast<int>(Get(action + g_moves[1].at)), word, sizeof word);
            if (!_stricmp(word, "NullInput") || !_stricmp(word, "MovementOnly")) return true;
        }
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
                                       "MessagePlayerStartedSavingGatherer", "MessagePlayerStartedPacifyingGatherer",
                                       "MessageAtlasAdamDrainStarted", "MessageAtlasTeleports", "MessageAtlasHasKnockedPlayerBack"};  // Fontaine: boss.cpp brings him to the same point
    for (const char* o : kOwn) if (!_stricmp(on, o)) return true;
    return !_stricmp(label, "BloodAlcoholLevel") || !_strnicmp(label, "SlotMachine", 11) ||  // each plays with their own money
           !_strnicmp(label, "Present_", 8) ||  // and has their own gift from Tenenbaum
           !_stricmp(label, "PlayerGotCrossbowScript") ||  // Cohen's too: this takes the present away
           (!_strnicmp(label, "Supply", 6) && strstr(label, "pickup")) ||  // the last fight: each picks up their own
           // A sister called from a vent, made ready as she comes out. Run for the friend it is
           // too early: she is not here yet, and then she is knocked out instead of dying.
           !_stricmp(label, "GathererWasSpawned") ||
           !_stricmp(label, "CGPScript") || !_stricmp(label, "Event_CallGathererSavePrompt") ||  // "there are Little Sisters left", for whoever is at the way out
           !_stricmp(label, "AtlasHitsPlayerOffChairScript") ||  // only who stands before him is thrown back
           !_stricmp(label, "KillPawn");  // Hephaestus: whoever fell in, and nobody else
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

// ---- ways that shut behind a player ----

// Many scripts shut the way behind the player who set them off: a door is closed and
// locked, or something invisible is put in it. When that was the friend, this player
// may still be on the wrong side. So here the way stays open until this player sets
// off the same script, which means that they have come through as well.
enum { kLock, kClose, kBlock, kUnlock, kOpen, kWays };
struct Way { const char* function; Field label; uint32_t at; } g_way[kWays] = {
    {"ShockGame.ActionLockDoor.execute", {"ActionLockDoor", "DoorLabel", 0}, 0}, {"ShockGame.ActionCloseDoor.execute", {"ActionCloseDoor", "DoorLabel", 0}, 0},
    {"Scripting.ActionChangeCollision.execute", {"ActionChangeCollision", "Target", 0}, 0}, {"ShockGame.ActionUnlockDoor.execute", {"ActionUnlockDoor", "DoorLabel", 0}, 0},
    {"ShockGame.ActionOpenDoor.execute", {"ActionOpenDoor", "DoorLabel", 0}, 0}};
Field g_blocks = {"ActionChangeCollision", "BlockPlayers", 0};
int g_wayCall = 0;                        // "execute"
struct Shut { uint32_t action, root, label; };
std::vector<Shut> g_shut;                 // what waits; game thread, like the next two
std::map<uint32_t, uint32_t> g_rootOf;    // a script run for the friend, and the one they set off
std::set<uint32_t> g_through;             // of those: this player has been there too
uint32_t g_shutFor = 0;
std::set<uint32_t> g_volumes;             // labels of the invisible walls; under g_lock

void ForFriend(uint32_t script) { g_rootOf[script] = script, g_through.erase(script); }

// This player has set off what the friend did before.
void CameThrough(uint32_t script)
{
    if (!g_rootOf.count(script)) return;
    g_through.insert(script);
    std::vector<Shut> now;
    for (size_t i = 0; i < g_shut.size();)
        if (g_shut[i].root == script) now.push_back(g_shut[i]), g_shut.erase(g_shut.begin() + i);
        else ++i;
    for (const Shut& s : now) {
        uint32_t result[64] = {};
        ScriptCall(s.action, g_wayCall, Code(), result);
    }
    if (!now.empty()) Log("story: this player is through as well; the way shuts behind them");
}

// The sister at the end of the Proving Grounds has given her needle to the friend. Here
// she does what she does after that, and there is nothing more to take from her.
void PutAway(uint32_t script)
{
    static Field on[] = {{"ActionPlayAnimation", "TargetActors", 0}, {"ReactiveActor", "bShowHudElements", 0}, {"Actor", "Attached", 0}};
    static int hide[2] = {};
    static uint32_t offered = 0;
    if (!on[0].at || !on[1].at || !on[2].at) FindFields(on, 3);
    const char* names[] = {"SetHidden", "UnTriggerEffectEvent"};
    if (hide[0] <= 0) FindNameNumbers(names, 2, hide);
    if (!offered) {
        const uint32_t flag = FindObject("BoolProperty", "VengeanceShared.ReactiveActor.bShowHudElements");
        if (!flag || !Peek(&offered, flag + 0x9C, 4)) offered = 0;
    }
    uint32_t list[2] = {};
    if (!on[0].at || !on[1].at || !offered || g_wayCall <= 0 || !Peek(list, script + 0x458, sizeof list) || list[1] > 300) return;
    for (uint32_t i = 0; i < list[1]; ++i) {
        const uint32_t action = Get(list[0] + 4 * i);
        char kind[64] = "";
        NameText(NameNumber(ClassOf(action)), kind, sizeof kind);
        if (strcmp(kind, "ActionPlayAnimation")) continue;
        uint32_t result[64] = {}, whom[2] = {};
        if (!ScriptCall(action, g_wayCall, Code(), result) || !Peek(whom, action + on[0].at, sizeof whom) || !whom[1] || whom[1] > 8) return;
        const uint32_t she = Get(whom[0]);
        if (!she || !IsKind(she, "ReactiveActor")) return;
        *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(she + on[1].at)) &= ~offered;
        uint32_t held[2] = {};
        int gone = 0;
        if (on[2].at && Peek(held, she + on[2].at, sizeof held) && held[1] <= 32)
            for (uint32_t k = 0; k < held[1]; ++k) {
                const uint32_t it = Get(held[0] + 4 * k);
                char label[64] = "";
                if (it) NameText(static_cast<int>(Get(it + g_f[kLabel].at)), label, sizeof label);
                if (_stricmp(label, "QuestGun")) continue;
                const char* light[] = {"QuestLightOn"};
                int lit = 0;
                FindNameNumbers(light, 1, &lit);
                if (lit > 0 && hide[1] > 0) ScriptCall(it, hide[1], Code().Name(lit));
                gone += hide[0] > 0 && ScriptCall(it, hide[0], Code().Bool(true));
            }
        Log("story: she has no needle left to give here, %d taken out of her hands, %u there", gone, held[1]);
        return;
    }
}

// True: not now.
bool LeaveOpen(uint32_t function, uint32_t action)
{
    int way = 0;
    while (way < kWays && g_way[way].at != function) ++way;
    if (way == kWays || !g_way[way].label.at || g_wayCall <= 0) return false;
    const uint32_t label = Get(action + g_way[way].label.at);
    const uint32_t blocks = way == kBlock ? Get(action + g_blocks.at) & 255 : 0;  // 0 blocks, 1 lets through, 2 leaves as it is
    if (way == kUnlock || way == kOpen || blocks == 1) {
        for (size_t i = g_shut.size(); i--;) if (g_shut[i].label == label) g_shut.erase(g_shut.begin() + i);
        return false;
    }
    auto it = g_rootOf.find(Get(action + g_ask[kParent].at));
    if (blocks || it == g_rootOf.end() || g_through.count(it->second)) return false;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        if (!g_together || (way == kBlock && !g_volumes.count(label))) return false;
    }
    if (g_shut.size() < 200) g_shut.push_back({action, it->second, label});
    char text[64] = "";
    NameText(static_cast<int>(label), text, sizeof text);
    Log("story: %s stays open here until this player is through", text);
    return true;
}

Throttle g_throttle;  // under g_lock
bool MayStart(uint32_t script, bool& tell)
{
    std::lock_guard<std::mutex> hold(g_lock);
    auto it = g_scripts.find(script);
    tell = false;
    if (g_ours || g_inChild || it == g_scripts.end() || it->second.personal || PlayerObject() != g_forPlayer) return true;
    if (it->second.wild && !g_throttle.May(it->second.id, GetTickCount64())) return false;
    bool yes = g_book.Starts(it->second.id, GetTickCount64(), it->second.cause);
    tell = yes;
    if (yes) g_whys.erase(script);
    char what[96];
    Describe(script, what, sizeof what);
    Log(yes ? "story: %s starts" : "story: %s has already run for your friend, not again", what);
    return yes;
}

// The parts of a message that the levels' scripts ask for.
const char* const* AskedOf(const std::string& message)
{
    static const char* const kRa[] = {"RA", nullptr}, * const kCode[] = {"Keycode", nullptr}, * const kPhoto[] = {"ObjectClass", "ObjectLabel", "PhotoScore", nullptr},
        * const kDied[] = {"PatrolName", "PawnLabel", nullptr}, * const kHurt[] = {"PawnHealth", "PawnLabel", nullptr}, * const kEnter[] = {"Instigator", "Trigger", nullptr},
        * const kWho[] = {"Instigator", nullptr}, * const kAi[] = {"AIName", nullptr}, * const kHack[] = {"SuccessfulHack", nullptr}, * const kBox[] = {"ContainerLabel", nullptr},
        * const kUsed[] = {"ObjectLabel", nullptr}, * const kGot[] = {"Amount", nullptr}, * const kNone[] = {nullptr};
    static const struct { const char* message; const char* const* asked; } kAll[] = {
        {"MessageRAReacted", kRa}, {"MessageDoorKeypadUsed", kCode}, {"MessageKeypadContainerUsed", kCode}, {"MessageObjectPhotographed", kPhoto},
        {"MessagePawnDied", kDied}, {"MessagePawnShattered", kDied + 1}, {"MessagePawnTookDamage", kHurt}, {"MessageTriggerEnter", kEnter},
        {"MessageTriggerVolumeEnter", kWho}, {"MessageTriggerVolumeExit", kWho}, {"MessageAISpawned", kAi}, {"MessagePlayerFinishedHacking", kHack},
        {"MessagePlayerOpenedContainer", kBox}, {"MessagePlayerUsedObject", kUsed}, {"MessageReceivedInventory", kGot}};
    for (auto& a : kAll) if (message == a.message) return a.asked;
    return kNone;
}

uint32_t QueueLength(uint32_t script) { return Get(script + g_ask[kQueue].at + 4); }

// What set off the script that has just started (or, still busy, will start again).
std::string WhyOf(uint32_t script, const std::string& message, uint32_t queuedBefore)
{
    std::string why;
    if (!g_ask[kMessage].at || !g_ask[kQueue].at || g_askCall[0] <= 0) return why;
    uint32_t n = QueueLength(script);
    uint32_t m = n > queuedBefore && n < 1000 ? Get(Get(script + g_ask[kQueue].at) + 4 * (n - 1)) : Get(script + g_ask[kMessage].at);
    if (!m) return why;
    for (const char* const* a = AskedOf(message); *a; ++a) {
        uint32_t text[64] = {};
        Code c;
        int name = -1;
        {
            std::lock_guard<std::mutex> hold(g_lock);
            auto it = g_askNames.find(*a);
            if (it != g_askNames.end()) name = it->second;
        }
        if (name <= 0) continue;
        if (!ScriptCall(m, g_askCall[0], c.Name(name), text) || text[1] < 2 || text[1] > 80) continue;
        wchar_t wide[80] = {};
        if (!Peek(wide, text[0], 2 * text[1])) continue;
        why += *a;
        why += '=';
        for (const wchar_t* w = wide; *w; ++w) why += *w >= 32 && *w < 127 ? static_cast<char>(*w) : '?';
        why += '\n';
    }
    return why;
}

uint64_t IdOf(uint32_t object)
{
    char path[128] = "";
    PathText(object, path, sizeof path);
    uint64_t id = 14695981039346656037ull;
    for (const char* c = path; *c; ++c) id = (id ^ static_cast<uint8_t>(*c >= 'A' && *c <= 'Z' ? *c + 32 : *c)) * 1099511628211ull;
    return id + static_cast<uint64_t>(NameSuffix(object)) * 0x9E3779B97F4A7C15ull;
}

// A script has just asked something; `result` holds the game's own answer.
void AnswerLikeFriend(uint32_t function, uint32_t action, uint32_t* result)
{
    if (function == g_askDice) {
        const float least = GetF(action + g_ask[kLeast].at), most = GetF(action + g_ask[kMost].at);
        const uint64_t die = IdOf(action);
        std::lock_guard<std::mutex> hold(g_lock);
        if (!g_together || !g_dice.Ready() || !*result) return;
        const float v = least + (most - least) * g_dice.Roll(die);
        *reinterpret_cast<float*>(static_cast<uintptr_t>(*result + g_ask[kValue].at)) = v;
        Log("story: a roll between %g and %g gives %g for both", least, most, v);
    } else if (function == g_askItems) {
        char cls[64] = "";
        FullName(Get(action + g_ask[kGetClass].at), cls, sizeof cls);
        const int item = StoryItemOf(cls);
        std::lock_guard<std::mutex> hold(g_lock);
        if (item < 0 || !g_together || !*result) return;
        const float mine = GetF(*result + g_ask[kValue].at);
        const int both = g_pockets.Both(item, static_cast<int>(mine), GetTickCount64());
        *reinterpret_cast<float*>(static_cast<uintptr_t>(*result + g_ask[kValue].at)) = static_cast<float>(both);
        Log("story: %s: %d here, %d for both", cls, static_cast<int>(mine), both);
    } else if (function == g_askValue && !*result) {
        const uint32_t script = Get(action + g_ask[kParent].at);
        char what[64] = "";
        NameText(static_cast<int>(Get(action + g_ask[kAsked].at)), what, sizeof what);
        std::string v;
        {
            std::lock_guard<std::mutex> hold(g_lock);
            auto it = g_whys.find(script);
            if (it != g_whys.end()) v = Answer(it->second, what);
        }
        if (v.empty() || v.size() > 100) return;
        char* end = nullptr;
        strtod(v.c_str(), &end);
        const bool yesNo = !_stricmp(v.c_str(), "True") || !_stricmp(v.c_str(), "False");
        Code c;
        uint32_t made[64] = {};
        ScriptCall(script, g_askCall[1], c.Object(yesNo ? g_boolClass : !*end ? g_floatClass : g_nameClass).Text(v.c_str()).Op(kNothing), made);
        *result = made[0];
        Log("story: %s is %s, as for your friend%s", what, v.c_str(), made[0] ? "" : " (could not be passed on)");
    }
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

}  // namespace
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

namespace {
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

void Told(uint32_t script, uint32_t queuedBefore)
{
    std::string message;
    uint64_t id = 0;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        auto it = g_scripts.find(script);
        if (it == g_scripts.end()) return;
        id = it->second.id, message = it->second.message;
    }
    const std::string why = WhyOf(script, message, queuedBefore);
    std::lock_guard<std::mutex> hold(g_lock);
    g_book.Tell(id, why);
}

// Something the friend paid for is not paid for here as well.
bool FriendPays(uint32_t action)
{
    char cls[64] = "";
    NameText(NameNumber(Get(action + g_ask[kItemClass].at)), cls, sizeof cls);
    if (strcmp(cls, "Credits")) return false;
    std::lock_guard<std::mutex> hold(g_lock);
    return g_together && g_whys.count(Get(action + g_ask[kParent].at)) != 0;
}

void __fastcall OnInterpret(void* self, void*, void* frame, void* result)
{
    uint32_t function = static_cast<uint32_t*>(frame)[1];
    if (function == g_execute) {
        uint32_t script = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self));
        bool tell = false;
        if (!MayStart(script, tell)) {
            CameThrough(script);
            return;
        }
        if (tell) g_rootOf.erase(script);
        if (DownedLife() && IsScene(script)) DownedGetUp();
        if (tell) {
            const uint32_t queued = QueueLength(script);
            g_interpret(self, frame, result);
            Told(script, queued);
            return;
        }
    }
    DownedMove(function, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self)));
    if (DownedUse(function) || BossUse(function, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self)))) return;
    if (function && TravelBegins(function, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self)), static_cast<uint32_t*>(frame)[4])) return;
    if (FoesSkip(function, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self)))) return;
    FoesBegins(function, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self)), static_cast<uint32_t*>(frame)[4]);
    if (function && function == g_keypadHacked) KeypadHacked(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self)));
    if (function && function == g_child) {
        // Whatever a script runs belongs to whoever set that one off.
        const uint32_t script = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self)), locals = static_cast<uint32_t*>(frame)[4];
        // Some scenes start when a voice has finished, which each game times for itself:
        // whoever is there first starts it for both.
        bool together = false, tell = false;
        {
            std::lock_guard<std::mutex> hold(g_lock);
            auto it = g_scripts.find(script);
            together = it != g_scripts.end() && it->second.together;
        }
        if (together && !MayStart(script, tell)) return;
        const uint32_t queued = tell ? QueueLength(script) : 0;
        auto parent = g_rootOf.find(Get(locals + 4));
        if (parent != g_rootOf.end()) { const uint32_t root = parent->second; g_rootOf[script] = root; }
        else g_rootOf.erase(script);
        {
            Meanwhile<int> in(g_inChild, g_inChild + 1);
            g_interpret(self, frame, result);
        }
        if (tell) Told(script, queued);
        return;
    }
    if (function && LeaveOpen(function, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self)))) return;
    if (function && FindsCall(function, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self)), static_cast<uint32_t*>(frame)[4])) return;
    if (function && function == g_takeItems && FriendPays(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self)))) return;
    g_interpret(self, frame, result);
    if (function && result && (function == g_askValue || function == g_askItems || function == g_askDice))
        AnswerLikeFriend(function, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self)), static_cast<uint32_t*>(result));
}

// A scene that walks the player somewhere waits until they are there. If
// something is in the way it would wait for ever, so after a while put them there.
void FinishWalk(uint64_t now)
{
    static uint32_t of = 0;
    static float to[3], at[3];
    static bool walking = false;
    static uint64_t still = 0, since = 0;
    uint32_t player = PlayerObject();
    float target[3];
    PlayerState me = {};
    if (!player || !PlayerNow(me) || !Peek(target, Get(player + 0x450) + 0x9E4, sizeof target)) return;
    if (player != of || memcmp(target, to, sizeof to)) {
        walking = player == of && (target[0] || target[1]);
        of = player;
        memcpy(to, target, sizeof to);
        still = since = now;
    }
    auto apart = [](const float* a, const float* b) { return std::hypot(a[0] - b[0], a[1] - b[1]); };
    if (!walking) return;
    if (apart(me.location, to) < 40) {
        walking = false;
        return;
    }
    if (apart(me.location, at) > 3) memcpy(at, me.location, sizeof at), still = now;
    if (!(Get(Get(player + 0x450) + 0x9E0) & 1)) return;  // set while it goes on
    // The other player's game is not waiting: every second spent here, this one is behind.
    if (now - still < 700 && now - since < 2500) return;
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

// Something to stand on there in this game. A lift can be at the other end here.
bool FloorBelow(const float at[3])
{
    static int trace = 0;
    static uint32_t traceFor = 0;
    const uint32_t player = PlayerObject();
    if (!player) return true;
    if (traceFor != player) {
        const char* names[] = {"FastTrace"};
        FindNameNumbers(names, 1, &trace), traceFor = player;
    }
    const float down[3] = {at[0], at[1], at[2] - 600};
    uint32_t open[64] = {};
    return trace <= 0 || !ScriptCall(player, trace, Code().Vector(down).Vector(at), open) || !open[0];
}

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
        if (!g_ask[kValue].at) FindFields(g_ask, kAskFields);
        bool known = true;
        for (const Field& f : g_ask) known &= f.at != 0;
        const uint32_t askValue = FindObject("Function", "Scripting.ActionGetMessageValue.execute"), askDice = FindObject("Function", "Scripting.ActionRandomNumber.execute"),
                       askItems = FindObject("Function", "ShockGame.ActionGetNumItemsInPlayersInventory.execute"), takeItems = FindObject("Function", "ShockGame.ActionRemoveItemsFromPlayer.execute");
        g_floatClass = FindObject("Class", "Scripting.VariableFloat");
        g_nameClass = FindObject("Class", "Scripting.VariableName");
        g_boolClass = FindObject("Class", "Scripting.VariableBool");
        const char* asks[] = {"GetPropertyTextByName", "newTemporaryVariable"};
        FindNameNumbers(asks, 2, g_askCall);
        known &= g_floatClass && g_nameClass && g_boolClass && g_askCall[0] > 0 && g_askCall[1] > 0;
        uint32_t pool[kStoryItemCount] = {};
        std::map<std::string, int> askNames;
        for (const char* a : kAsks) FindNameNumbers(&a, 1, &askNames[a]);
        int classKind = 0;
        const char* classText[] = {"Class"};
        FindNameNumbers(classText, 1, &classKind);
        for (Way& w : g_way) {
            w.at = FindObject("Function", w.function);
            if (!w.label.at) FindFields(&w.label, 1);
            if (!w.at || !w.label.at) Log("story: %s not found", w.function);
        }
        if (!g_blocks.at) FindFields(&g_blocks, 1);
        const char* run[] = {"execute"};
        FindNameNumbers(run, 1, &g_wayCall);
        std::set<uint32_t> volumes;
        std::map<uint32_t, Part> scripts;
        std::map<uint64_t, uint32_t> byId;
        g_byLabel.clear();
        FindFields(g_moves, 3);
        int kind = 0;
        const char* script[] = {"Script"};
        FindNameNumbers(script, 1, &kind);
        for (uint32_t i = 0; i < 400000; ++i) {
            uint32_t o = ObjectAt(i);
            if (!o) continue;
            const int of = NameNumber(ClassOf(o));
            if (of == classKind) {
                char cls[64];
                FullName(o, cls, sizeof cls);
                const int item = StoryItemOf(cls);
                if (item >= 0) pool[item] = o;
            }
            if (of != kind) {
                // Rubble and the like can be put in the way too.
                if ((IsKind(o, "BlockingVolume") || IsKind(o, "StaticMeshActor")) && Get(o + g_f[kLevel].at) == Get(player + g_f[kLevel].at)) volumes.insert(Get(o + g_f[kLabel].at));
                continue;
            }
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
            int own = -1;
            uint32_t give = 0;
            if (known && !strcmp(on, "MessageReceivedInventory")) {
                char cls[64] = "";
                give = Get(Get(o + g_ask[kFilter].at) + g_ask[kActual].at);
                if (give) FullName(give, cls, sizeof cls);
                own = StoryItemOf(cls);
                if (!_stricmp(label, "EnableApiaryRepop")) own = -1;  // gotEnzyme tells of the same one
            }
            scripts[o] = {id, Personal(on, label), false, item, CauseOf(on), own, own < 0 ? 0 : give, on, !_stricmp(label, "TheaterFight_AtlasVO"), Throttle::Wild(label)};
            g_byLabel[Get(o + g_f[kLabel].at)].push_back(o);
            byId[id] = o;
        }
        int scenes = 0;
        for (auto& p : scripts) {
            char label[64] = "";
            NameText(static_cast<int>(Get(p.first + g_f[kLabel].at)), label, sizeof label);
            p.second.scene = TakesControl(p.first, 0) || !_stricmp(label, "ElevatorUp") || !_stricmp(label, "ElevatorDown");
            // Point Prometheus: Fontaine runs off and shuts the glass door. There is nothing to be there for.
            if (!_stricmp(label, "AtlasScene3BackupLookAtScript")) p.second.scene = false;
            scenes += p.second.scene;
        }
        const char* calls[] = {"GetNumberOfItems", "GiveItemClass"};
        const char* moves[] = {"SetLocation", "SetRotation"};
        std::lock_guard<std::mutex> hold(g_lock);
        FindNameNumbers(calls, 2, g_itemCall);
        FindNameNumbers(moves, 2, g_moveCall);
        for (Item& k : g_items) k.object = *k.path ? FindObject(k.cls, k.path) : 0;
        g_scripts.swap(scripts);
        g_volumes.swap(volumes);
        g_byId.swap(byId);
        if (fresh) g_throttle.Forget(), g_book.Forget(), g_in.clear(), g_whys.clear(), g_dice.Again();
        memcpy(g_poolClass, pool, sizeof pool);
        g_askNames.swap(askNames);
        g_askValue = known ? askValue : 0, g_askDice = known ? askDice : 0, g_askItems = known ? askItems : 0, g_takeItems = known ? takeItems : 0;
        if (fresh && !(known && askValue && askDice && askItems && takeItems)) Log("story: what scripts ask about is not known; some things may differ for the two players");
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
    g_dice.Again();
}

// What this player carries that the story asks for.
void CountPockets(uint32_t player, uint64_t now)
{
    static uint64_t next = 0;
    if (now < next || !ScriptHas(player, g_itemCall[0])) return;
    next = now + 250;
    uint32_t classes[kStoryItemCount];
    {
        std::lock_guard<std::mutex> hold(g_lock);
        memcpy(classes, g_poolClass, sizeof classes);
    }
    for (int i = 0; i < kStoryItemCount; ++i) {
        uint32_t n[64] = {};
        Code c;
        if (classes[i]) ScriptCall(player, g_itemCall[0], c.Object(classes[i]), n);
        std::lock_guard<std::mutex> hold(g_lock);
        if (static_cast<int>(n[0]) != g_poolMine[i]) g_poolMine[i] = static_cast<int>(n[0]), g_poolNews = true;
    }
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
    if (g_shutFor != PlayerObject()) g_shutFor = PlayerObject(), g_shut.clear(), g_rootOf.clear(), g_through.clear();
    std::vector<uint32_t> start;
    uint32_t away = 0;  // the script of the needle the friend was given
    bool scene = false, far_ = false;
    struct Given { uint32_t cls; int count; uint64_t again; };
    std::vector<Given> items;
    static std::vector<uint32_t> late;  // starts that wait until the player has arrived
    static uint64_t lateAt = 0;
    static uint32_t lateFor = 0;
    if (lateFor != PlayerObject()) late.clear(), lateFor = PlayerObject();
    if (!late.empty() && now >= lateAt) start.swap(late);
    {
        std::lock_guard<std::mutex> hold(g_lock);
        PlayerState me = {};
        if (!g_interpret || !g_together || now - g_togetherAt > 2000 || PlayerObject() != g_forPlayer || !PlayerNow(me)) return;
        for (size_t n = g_in.size(); n--;) {
            Waiting w = g_in.front();
            g_in.pop_front();
            auto it = g_byId.find(w.id);
            if (it == g_byId.end()) continue;
            if (g_book.Crossed(w.id, now)) continue;
            uint32_t flags = Get(it->second + g_f[kFlags].at);
            char what[96];
            Describe(it->second, what, sizeof what);
            if (!(flags & kEnabled) || (flags & kExecuting)) {  // perhaps something before it is still to come
                // The friend's game keeps a start for when the script is done; so does this one.
                if (now < w.until + (flags & kExecuting ? 120000 : 0)) g_in.push_back(w);
                else Log("story: %s started for your friend; here it is %s", what, flags & kExecuting ? "still running" : "switched off");
                continue;
            }
            const Part& part = g_scripts[it->second];
            if (!g_book.Heard(w.id, now, part.cause)) continue;
            // The lift in Fort Frolic roots its rider to the spot: not one who is elsewhere.
            char map[64] = "";
            PathText(it->second, map, sizeof map);
            if (!_strnicmp(what, "LiftButtonFreeze", 16) && g_kinSeen && !strstr(map, "Gauntlet") &&
                std::hypot(std::hypot(me.location[0] - g_kinAt[0], me.location[1] - g_kinAt[1]), me.location[2] - g_kinAt[2]) > 300) {
                Log("story: %s is for the one on the lift", what);
                continue;
            }
            g_whys[it->second] = w.why;
            Log("story: %s starts, set off by your friend", what);
            char label[64] = "";
            NameText(static_cast<int>(Get(it->second + g_f[kLabel].at)), label, sizeof label);
            if (!_stricmp(label, "BackingUp")) {
                // The end of the Proving Grounds: the sister hands her needle to whoever stands
                // before her. The other one only gets on with the story, wherever they are.
                uint32_t rest = 0;
                for (const auto& l : g_byLabel) {
                    NameText(static_cast<int>(l.first), label, sizeof label);
                    if (!_stricmp(label, "GotTool") && !l.second.empty()) { rest = l.second[0]; break; }
                }
                if (rest) {
                    Log("story: the needle was handed to your friend, the way on is open here too");
                    start.push_back(rest);
                    away = it->second;
                    continue;
                }
            }
            start.push_back(it->second);
            scene |= part.scene;
            if (part.item) items.push_back({g_items[part.item].object, 1, 0});
            if (part.give) {
                const int many = atoi(Answer(w.why, "Amount").c_str());
                items.push_back({part.give, many > 0 && many < 20 ? many : 1, kStoryItems[part.pool].one ? w.id : 0});
            }
        }
    }
    uint32_t player = PlayerObject();
    if (scene) DownedGetUp();
    // Waiting for a floor to stand on where the friend is.
    static std::vector<uint32_t> held;
    static uint64_t heldAt = 0;
    static uint32_t heldFor = 0;
    if (heldFor != player) heldFor = player, held.clear();
    if (!held.empty()) scene = true, start.insert(start.begin(), held.begin(), held.end());
    else heldAt = now;
    held.clear();
    if (scene && g_kinSeen) {
        PlayerState me = {};
        if (PlayerNow(me)) {
            float dx = me.location[0] - g_kinAt[0], dy = me.location[1] - g_kinAt[1], dz = me.location[2] - g_kinAt[2];
            far_ = dx * dx + dy * dy + dz * dz > 350.0f * 350.0f;
        }
        if (far_ && !FloorBelow(g_kinAt)) {
            // On a lift that is still at the other end in this game: a fall of ninety metres.
            far_ = false;
            if (now - heldAt < 30000) held.swap(start);
            static uint64_t said = 0;
            if (now - said > 5000) said = now, Log("story: no floor here where your friend is, %s", held.empty() ? "staying put" : "waiting for it");
        }
        if (far_) {
            Code c;
            ScriptCall(player, g_moveCall[0], c.Vector(g_kinAt).Bool(true));
            Log("story: brought to your friend for the scene");
            g_brought = true;
            late.insert(late.end(), start.begin(), start.end());  // some ask where the player is
            start.clear();
            lateAt = now + 500;
        }
    }
    CountPockets(player, now);
    for (const Given& item : items) {
        // Taken by the friend in their game; this player's own is given with it.
        if (!item.cls || !ScriptHas(player, g_itemCall[1])) continue;
        Code c;
        ScriptCall(player, g_itemCall[1], c.Int(item.count).Object(item.cls));
        if (item.again) {
            std::lock_guard<std::mutex> hold(g_lock);
            g_book.Owe(item.again);
        }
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
    if (away) PutAway(away);
    for (uint32_t s : start) {
        ForFriend(s);
        Meanwhile<bool> ours(g_ours, true);
        ScriptCall(s, g_startName, Code());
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
    static uint64_t again = 0;
    const uint64_t now = GetTickCount64();
    if (g_poolNews || now >= again) {
        if (!g_dice.Mine()) g_dice.Mine((now << 20 ^ GetCurrentProcessId() * 0x9E3779B97F4A7C15ull) | 1);
        std::vector<uint8_t> m(1, 'P');
        uint64_t seed = g_dice.Mine();
        m.insert(m.end(), reinterpret_cast<uint8_t*>(&seed), reinterpret_cast<uint8_t*>(&seed) + 8);
        for (int n : g_poolMine) m.push_back(static_cast<uint8_t>(n < 0 ? 0 : n > 250 ? 250 : n));
        if (send(m, true)) g_poolNews = false, again = now + 3000;
    }
    for (;;) {
        std::vector<Start> news = g_book.TakeNews(4);
        if (news.empty()) return;
        std::vector<uint8_t> m(1, 'S');
        for (const Start& s : news) Pack(m, s);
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
    if (note.size() == 9 + kStoryItemCount && note[0] == 'P') {
        uint64_t seed;
        memcpy(&seed, &note[1], 8);
        std::lock_guard<std::mutex> hold(g_lock);
        g_dice.Theirs(seed);
        for (int i = 0; i < kStoryItemCount; ++i) g_pockets.Theirs(i, note[9 + i], now);
        return true;
    }
    if (note.empty() || note[0] != 'S') return false;
    std::lock_guard<std::mutex> hold(g_lock);
    Start s;
    for (size_t at = 1; g_in.size() < 1000 && Unpack(note, at, s);) g_in.push_back({s.id, now + 8000, s.why});
    return true;
}

#ifdef BSCOOP_VIEWTEST
bool StoryTestStart(uint32_t script)  // as if something in this game had set it off
{
    bool tell = false;
    if (!MayStart(script, tell)) {
        CameThrough(script);
        return false;
    }
    if (tell) g_rootOf.erase(script);
    if (DownedLife() && IsScene(script)) DownedGetUp();
    bool ok;
    {
        Meanwhile<bool> ours(g_ours, true);
        ok = ScriptCall(script, g_startName, Code());
    }
    if (tell) Told(script, QueueLength(script));
    return ok;
}
#endif
