// What one player finds or hacks is the other's as well: diaries, plasmids and
// tonics lying about, machines, safes. Ammunition, money and the like are not here:
// everyone picks up their own.
#include "shared.h"
#include "dumper.h"
#include "overlay.h"
#include "friendtag.h"
#include "script.h"
#include "world.h"

#include <map>
#include <mutex>
#include <string>

namespace {

enum { kTaken, kUsed, kPlay, kHackMachine, kHackSafe, kKeypad, kWatched };
const char* const kWatch[kWatched] = {"ShockGame.ShockPlayer.OnPickedUpInventoryItem", "ShockGame.Pickup.OnUsed", "ShockGame.ShockPlayer.PlayLogEntry",
                                      "ShockGame.ShockMachine.OnHackSucceeded", "ShockGame.SecurityCrate.OnHackSucceeded", "ShockGame.KeypadContainer.KeypadUsed"};
uint32_t g_watch[kWatched];

enum { kLogType, kLogName, kJournal, kManager, kTracks, kSlots, kInSlots, kLifeSpan, kNoScreen, kFields };
Field g_f[kFields] = {{"ShockPlayer", "CurrentlyPlayingLogType", 0}, {"ShockPlayer", "CurrentlyPlayingLogName", 0}, {"ShockPlayer", "JournalEntries", 0},
                      {"ShockPlayer", "PlasmidManager", 0}, {"PlasmidManager", "Tracks", 0}, {"PlasmidTrack", "UnlockedSlots", 0},
                      {"PlasmidTrack", "Plasmids", 0}, {"Actor", "LifeSpan", 0}, {"ShockPlayer", "disableInventoryWarnings", 0}};
struct Bit { const char* path; Field field; uint32_t mask; };
enum { kMachineHacked, kSafeHacked, kSafeOpen, kKeypadOpen, kShown, kBits };
Bit g_bit[kBits] = {{"ShockGame.ShockMachine.bIsHacked", {"ShockMachine", "bIsHacked", 0}, 0}, {"ShockGame.SecurityCrate.bIsHacked", {"SecurityCrate", "bIsHacked", 0}, 0},
                    {"ShockGame.SecurityCrate.bIsUnlocked", {"SecurityCrate", "bIsUnlocked", 0}, 0}, {"ShockGame.KeypadContainer.IsUnlocked", {"KeypadContainer", "IsUnlocked", 0}, 0},
                    {"VengeanceShared.ReactiveActor.bShowHudElements", {"ReactiveActor", "bShowHudElements", 0}, 0}};
enum { cGive, cUsed, cPlayAt, cHas, cAdd, cEquip, cTrackOf, cOpen, cKeypad, cEffect, cGood, kCalls };
const char* const kCallNames[kCalls] = {"GiveItemClass", "OnUsed", "PlayLogEntryAtIndex", "IsPlasmidAvailable", "AddAvailablePlasmid", "EquipPlasmid",
                                        "GetTrackForPlasmid", "Open", "KeypadUsed", "TriggerEffectEvent", "HackSucceeded"};
int g_call[kCalls];

std::mutex g_lock;
std::vector<std::string> g_tell, g_do;  // what happened here, for the friend; what happened there
bool g_ready = false, g_together = false;
uint64_t g_togetherAt = 0;
// Only the game's thread:
bool g_byFriend = false;                // what goes on now is the friend's doing
uint32_t g_pickup = 0, g_playing = 0;   // being picked up in this frame; the diary asked for last
std::map<uint32_t, uint64_t> g_heard;   // diaries played for the friend, and when

uint32_t Get(uint32_t at) { uint32_t v = 0; Peek(&v, at, 4); return v; }
bool Is(uint32_t o, int bit) { return (Get(o + g_bit[bit].field.at) & g_bit[bit].mask) != 0; }
void Set(uint32_t o, int bit, bool on)
{
    uint32_t& v = *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(o + g_bit[bit].field.at));
    v = on ? v | g_bit[bit].mask : v & ~g_bit[bit].mask;
}
std::string Path(uint32_t o) { char t[128] = ""; PathText(o, t, sizeof t); return t; }
std::string Word(int name) { char t[96] = ""; NameText(name, t, sizeof t); return t; }

// "kind suffix path": the same in both games for what the level came with.
std::string Which(uint32_t o) { return o ? Word(NameNumber(ClassOf(o))) + " " + std::to_string(NameSuffix(o)) + " " + Path(o) : ""; }
uint32_t Twin(const std::string& which)
{
    const size_t a = which.find(' '), b = a == std::string::npos ? a : which.find(' ', a + 1);
    return b == std::string::npos ? 0 : FindNumbered(which.substr(0, a).c_str(), which.substr(b + 1).c_str(), atoi(which.c_str() + a + 1));
}

void Tell(const std::string& what)
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_together || g_byFriend || what.size() > 400 || g_tell.size() > 50) return;
    g_tell.push_back(what);
    Log("finds: %s", what.c_str());
}

int InJournal(uint32_t player, uint32_t diary)
{
    uint32_t list[2] = {};
    if (!Peek(list, player + g_f[kJournal].at, sizeof list) || list[1] > 500) return -1;
    for (uint32_t i = 0; i < list[1]; ++i) if (Get(list[0] + 8 * i) == diary) return static_cast<int>(i);
    return -1;
}

// The other game's copy fades as if picked up.
void Remove(uint32_t pickup)
{
    if (!pickup || !IsKind(pickup, "Pickup")) return;
    Set(pickup, kShown, false);
    *reinterpret_cast<float*>(static_cast<uintptr_t>(pickup + g_f[kLifeSpan].at)) = 0.2f;
}

void Diary(uint32_t player, uint32_t diary, uint32_t pickup)
{
    if (InJournal(player, diary) >= 0) return Remove(pickup);
    if (pickup && IsKind(pickup, "Pickup") && Is(pickup, kShown)) ScriptCall(pickup, g_call[cUsed], Code().Object(player));
    if (InJournal(player, diary) < 0) ScriptCall(player, g_call[cGive], Code().Int(1).Object(diary)), Remove(pickup);
    Log("finds: a diary from your friend, %s", InJournal(player, diary) >= 0 ? "in the journal" : "but it did not go into the journal");
}

void Plasmid(uint32_t player, uint32_t cls, uint32_t pickup)
{
    const int name = NameNumber(cls);
    uint32_t has = 0;
    ScriptCall(player, g_call[cHas], Code().Name(name), &has);
    Remove(pickup);
    if (has) return;
    // Without the game's own screen: this player may be in the middle of a fight.
    uint32_t& quiet = *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(player + g_f[kNoScreen].at));
    const uint32_t before = quiet & 1;
    quiet |= 1;
    ScriptCall(player, g_call[cAdd], Code().Name(name));
    // Straight into the hand if there is room.
    uint32_t track = 0;
    ScriptCall(player, g_call[cTrackOf], Code().Name(name), &track);
    const uint32_t manager = Get(player + g_f[kManager].at), slots = manager && (track &= 255) < 8 ? Get(manager + g_f[kTracks].at + 4 * track) : 0;
    const uint32_t open = slots ? Get(slots + g_f[kSlots].at) : 0;
    bool in = false;
    for (uint32_t i = 0; i < open && i < 6 && !in; ++i)
        if (!Get(slots + g_f[kInSlots].at + 8 * i)) ScriptCall(player, g_call[cEquip], Code().Name(name).Int(static_cast<int>(i))), in = true;
    quiet = (quiet & ~1u) | before;
    const std::string word = Word(name);
    const uint8_t known = PlasmidOf(word);
    const std::string shown = known ? kPlasmids[known].shown : "a gene tonic";
    OverlayNotice(("Your friend found " + shown + (in ? ". You have it too." : ". You have it too: equip it at a Gene Bank.")).c_str());
    Log("finds: %s from your friend, %s", word.c_str(), in ? "equipped" : "no free slot");
}

void Do(uint32_t player, const std::string& what)
{
    const char kind = what[0];
    const size_t bar = what.find('|');
    const std::string first = what.substr(1, bar == std::string::npos ? bar : bar - 1), second = bar == std::string::npos ? "" : what.substr(bar + 1);
    if (kind == 'I' || kind == 'P') {
        const uint32_t cls = FindObject("Class", first.c_str());
        if (!cls) return Log("finds: %s is not known in this level", first.c_str());
        const bool diary = IsClass(cls, "QuestLog");
        if (!diary && !IsClass(cls, "Plasmid")) return;
        if (kind == 'I') return diary ? Diary(player, cls, Twin(second)) : Plasmid(player, cls, Twin(second));
        if (!diary) return;
        if (InJournal(player, cls) < 0) Diary(player, cls, 0);
        const int at = InJournal(player, cls);
        g_heard[cls] = GetTickCount64();
        if (at >= 0) ScriptCall(player, g_call[cPlayAt], Code().Int(at));
        Log("finds: your friend plays %s", first.c_str());
        return;
    }
    const uint32_t o = Twin(first);
    if (!o) return Log("finds: %s is not here", first.c_str());
    if (kind == 'H' && IsKind(o, "ShockMachine")) {
        if (Is(o, kMachineHacked)) return;
        Set(o, kMachineHacked, true);
        ScriptCall(o, g_call[cEffect], Code().Name(g_call[cGood]));
    } else if (kind == 'S' && IsKind(o, "SecurityCrate")) {
        if (Is(o, kSafeHacked) || Is(o, kSafeOpen)) return;
        Set(o, kSafeHacked, true);
        ScriptCall(o, g_call[cEffect], Code().Name(g_call[cGood]));
        ScriptCall(o, g_call[cOpen], Code());
    } else if (kind == 'K' && IsKind(o, "KeypadContainer")) {
        if (Is(o, kKeypadOpen)) return;
        ScriptCall(o, g_call[cKeypad], Code().Bool(true));
    } else return;
    Log("finds: opened or hacked by your friend, %s", first.c_str());
}

}  // namespace

bool FindsCall(uint32_t function, uint32_t self, uint32_t locals)
{
    int which = 0;
    while (which < kWatched && g_watch[which] != function) ++which;
    if (which == kWatched || !g_ready || g_byFriend) return false;
    if (which == kUsed) {
        g_pickup = self;
    } else if (which == kPlay) {
        g_playing = Get(locals);
    } else if (which == kTaken) {
        const uint32_t cls = Get(locals);
        const bool diary = IsClass(cls, "QuestLog") && !IsClass(cls, "CraftingFormula");
        // What a script hands out it hands out in both games, and what is bought is one's own.
        if ((diary || IsClass(cls, "Plasmid")) && g_pickup) Tell("I" + Path(cls) + "|" + Which(g_pickup));
        else if (IsClass(cls, "ActivePlasmid") && !PauseWanted()) Tell("I" + Path(cls) + "|");
    } else if (which == kHackMachine) {
        if (!IsKind(self, "SecurityStation")) Tell("H" + Which(self));  // that one stops the alarm, shared with the alarm
    } else if (which == kHackSafe) {
        Tell("S" + Which(self));
    } else if (which == kKeypad && (Get(locals) & 1)) {
        Tell("K" + Which(self));
    }
    return false;
}

void FindsPrepare(bool together)
{
    static uint32_t forPlayer = 0;
    const uint32_t player = PlayerObject();
    if (player && player != forPlayer) {
        forPlayer = player;
        FindFields(g_f, kFields);
        bool all = true;
        for (const Field& f : g_f) if (!f.at) all = false, Log("finds: %s not found", f.name);
        for (Bit& b : g_bit) {
            FindFields(&b.field, 1);
            const uint32_t flag = FindObject("BoolProperty", b.path);
            if (!flag || !b.field.at || !Peek(&b.mask, flag + 0x9C, 4) || !b.mask) all = false, Log("finds: %s not found", b.path);
        }
        FindNameNumbers(kCallNames, kCalls, g_call);
        for (int i = 0; i < kWatched; ++i) {
            g_watch[i] = FindObject("Function", kWatch[i]);
            if (!g_watch[i]) Log("finds: %s not found", kWatch[i]);
        }
        g_ready = all;
    }
    std::lock_guard<std::mutex> hold(g_lock);
    if (!together) g_tell.clear();
    if (together) g_togetherAt = GetTickCount64();
    else if (GetTickCount64() - g_togetherAt > 60000) g_do.clear();
    g_together = together;
}

void FindsFrame()
{
    g_pickup = 0;
    const uint32_t player = PlayerObject();
    PlayerState me = {};
    if (!g_ready || !player || !PlayerNow(me)) return;
    static uint32_t before = 0;
    const uint32_t now = Get(player + g_f[kLogName].at);
    if (now != before) {
        before = now;
        const uint64_t at = GetTickCount64();
        auto heard = g_heard.find(g_playing);
        const bool theirs = heard != g_heard.end() && at - heard->second < 5 * 60000;
        if (now && g_playing && !theirs && Word(static_cast<int>(Get(player + g_f[kLogType].at))) == "Log") Tell("P" + Path(g_playing));
        if (theirs && now) g_heard.erase(heard);
        g_playing = 0;
    }
    std::vector<std::string> todo;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        if (!g_do.empty() && !DownedLife()) todo.swap(g_do);
    }
    g_byFriend = true;
    for (const std::string& s : todo) Do(player, s);
    g_byFriend = false;
}

void FindsTalk(const NoteSender& send)
{
    std::lock_guard<std::mutex> hold(g_lock);
    while (!g_tell.empty()) {
        std::vector<uint8_t> note(1, 'G');
        note.insert(note.end(), g_tell.front().begin(), g_tell.front().end());
        if (!send(note, true)) break;
        g_tell.erase(g_tell.begin());
    }
}

bool FindsHear(const std::vector<uint8_t>& note)
{
    if (note.empty() || note[0] != 'G') return false;
    if (note.size() < 3 || note.size() > 420) return true;
    std::string what(note.begin() + 1, note.end());
    for (char c : what) if (c < 32 || c > 126) return true;
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_do.size() < 50) g_do.push_back(what);
    return true;
}
