// What one player finds or hacks is the other's as well: diaries, plasmids and
// tonics lying about, machines, safes, photos for research. Ammunition, money and the like are not here:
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

enum { kTaken, kUsed, kPlay, kHackMachine, kHackSafe, kKeypad, kResearch, kWatched };
const char* const kWatch[kWatched] = {"ShockGame.ShockPlayer.OnPickedUpInventoryItem", "ShockGame.Pickup.OnUsed", "ShockGame.ShockPlayer.PlayLogEntry",
                                      "ShockGame.ShockMachine.OnHackSucceeded", "ShockGame.SecurityCrate.OnHackSucceeded", "ShockGame.KeypadContainer.KeypadUsed",
                                      "ShockGame.ShockPlayer.ResearchPhotoGroup"};
uint32_t g_watch[kWatched];

enum { kLogType, kLogName, kJournal, kManager, kTracks, kSlots, kInSlots, kLifeSpan, kNoScreen, kStudies, kAwards, kFields };
Field g_f[kFields] = {{"ShockPlayer", "CurrentlyPlayingLogType", 0}, {"ShockPlayer", "CurrentlyPlayingLogName", 0}, {"ShockPlayer", "JournalEntries", 0},
                      {"ShockPlayer", "PlasmidManager", 0}, {"PlasmidManager", "Tracks", 0}, {"PlasmidTrack", "UnlockedSlots", 0},
                      {"PlasmidTrack", "Plasmids", 0}, {"Actor", "LifeSpan", 0}, {"ShockPlayer", "disableInventoryWarnings", 0},
                      {"ShockPlayer", "ResearchTracks", 0}, {"ShockPlayer", "AwardAchievementsManager", 0}};
struct Bit { const char* path; Field field; uint32_t mask; };
enum { kMachineHacked, kSafeHacked, kSafeOpen, kKeypadOpen, kShown, kBoxOpen, kBits };
Bit g_bit[kBits] = {{"ShockGame.ShockMachine.bIsHacked", {"ShockMachine", "bIsHacked", 0}, 0}, {"ShockGame.SecurityCrate.bIsHacked", {"SecurityCrate", "bIsHacked", 0}, 0},
                    {"ShockGame.SecurityCrate.bIsUnlocked", {"SecurityCrate", "bIsUnlocked", 0}, 0}, {"ShockGame.KeypadContainer.IsUnlocked", {"KeypadContainer", "IsUnlocked", 0}, 0},
                    {"VengeanceShared.ReactiveActor.bShowHudElements", {"ReactiveActor", "bShowHudElements", 0}, 0},
                    {"ShockGame.AnimatedContainer.bIsOpened", {"AnimatedContainer", "bIsOpened", 0}, 0}};
enum { cGive, cUsed, cPlayAt, cHas, cAdd, cEquip, cTrackOf, cOpen, cKeypad, cEffect, cGood, cIsBroken, cSmash, cStudy, cLevelOf, cStudied, kCalls };
const char* const kCallNames[kCalls] = {"GiveItemClass", "OnUsed", "PlayLogEntryAtIndex", "IsPlasmidAvailable", "AddAvailablePlasmid", "EquipPlasmid",
                                        "GetTrackForPlasmid", "Open", "KeypadUsed", "TriggerEffectEvent", "HackSucceeded", "IsBroken", "TakeScriptedDamage", "testAddResearchPoints",
                                        "GetResearchLevelForTrack", "ResearchedTrack"};
// The game's list of what can be photographed, and what it hands to ResearchPhotoGroup.
constexpr uint32_t kStudySize = 0x28, kStudyShown = 8, kStudyResistance = 0x14, kStudyScore = 0x1C, kPhotoResistance = 8, kPhotoPoints = 0x10, kPhotoBonus = 0x14;
int g_call[kCalls];

std::mutex g_lock;
std::vector<std::string> g_tell, g_do;  // what happened here, for the friend; what happened there
bool g_ready = false, g_together = false;
uint64_t g_togetherAt = 0;
// Only the game's thread:
bool g_byFriend = false;                // what goes on now is the friend's doing
uint32_t g_pickup = 0, g_playing = 0;   // being picked up in this frame; the diary asked for last
std::map<uint32_t, uint64_t> g_smashed; // health stations the friend broke, and when
struct Station { uint32_t object, cls; int suffix; char kind; uint64_t id; bool known, on; int heard; };  // whatever is hacked, opened or smashed for good
std::vector<Station> g_found, g_stations;  // the first is handed over under the lock
bool g_foundNew = false;
struct State { char kind; uint64_t id; };
std::vector<State> g_states, g_there;      // as it is here, and as the friend tells
size_t g_statesNext = 0;
uint64_t g_statesAt = 0;
bool g_host = false;
bool g_studying = false;                   // research goes on in this frame; what it hands out is for both
uint32_t g_reward = 0;                     // what the friend's photo just brought here
uint64_t g_studiedAt = 0;                  // the friend's last photo that counted here
struct Behind { uint32_t score; int heard; };
std::map<uint32_t, Behind> g_behind;       // where the host's research is further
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
    // What is found while the friend is loading or gone for a moment is kept for them.
    if (g_byFriend || what.size() > 400 || g_tell.size() >= 200 || (!g_together && what[0] == 'P')) return;
    for (const std::string& t : g_tell) if (t == what) return;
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

uint32_t Short(const std::string& s)
{
    uint32_t h = 2166136261u;
    for (char c : s) h = (h ^ static_cast<uint8_t>(c >= 'A' && c <= 'Z' ? c + 32 : c)) * 16777619u;
    return h;
}

std::vector<uint32_t> Studies(uint32_t player)
{
    uint32_t list[2] = {};
    std::vector<uint32_t> out;
    if (Peek(list, player + g_f[kStudies].at, sizeof list) && list[0] && list[1] <= 40)
        for (uint32_t i = 0; i < list[1]; ++i) out.push_back(list[0] + kStudySize * i);
    return out;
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
    BagFound(Word(name).c_str());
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

// Into a free slot if there is one. The game's own screen for that stays away.
bool IntoSlot(uint32_t player, int name)
{
    uint32_t track = 0;
    ScriptCall(player, g_call[cTrackOf], Code().Name(name), &track);
    const uint32_t manager = Get(player + g_f[kManager].at), slots = manager && (track &= 255) < 8 ? Get(manager + g_f[kTracks].at + 4 * track) : 0;
    const uint32_t open = slots ? Get(slots + g_f[kSlots].at) : 0;
    for (uint32_t i = 0; i < open && i < 6; ++i)
        if (Get(slots + g_f[kInSlots].at + 8 * i) == static_cast<uint32_t>(name)) return true;
    for (uint32_t i = 0; i < open && i < 6; ++i)
        if (!Get(slots + g_f[kInSlots].at + 8 * i)) return ScriptCall(player, g_call[cEquip], Code().Name(name).Int(static_cast<int>(i)));
    return false;
}

// The friend's photo as if it had been taken here: points, levels, what a level brings, the achievement.
bool Study(uint32_t player, uint32_t study, int points, int resistance, bool say)
{
    const int name = static_cast<int>(Get(study));
    uint32_t before = 0, after = 0;
    ScriptCall(player, g_call[cLevelOf], Code().Name(name), &before);
    uint32_t& quiet = *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(player + g_f[kNoScreen].at));
    const uint32_t loud = quiet & 1, had = Get(study + kStudyResistance);
    quiet |= 1;
    g_studying = true, g_reward = 0;
    ScriptCall(player, g_call[cStudy], Code().Name(name).Int(points));
    const uint32_t reward = g_reward;
    const bool in = reward && IntoSlot(player, NameNumber(reward));
    g_studying = false, g_reward = 0;
    quiet = (quiet & ~1u) | loud;
    // That way in leaves the resistance empty.
    if (!Get(study + kStudyResistance)) *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(study + kStudyResistance)) = resistance > 0 ? resistance : had;
#ifndef BSCOOP_VIEWTEST  // a test must not count for the achievements of whoever runs it
    if (const uint32_t awards = Get(player + g_f[kAwards].at)) ScriptCall(awards, g_call[cStudied], Code().Name(name));
#endif
    ScriptCall(player, g_call[cLevelOf], Code().Name(name), &after);
    Log("finds: %d points of research on %s from your friend, level %u to %u%s%s", points, Word(name).c_str(), before, after, reward ? ", with " : "", reward ? Word(NameNumber(reward)).c_str() : "");
    if (after <= before) return false;
    wchar_t wide[64] = L"";
    char shown[200] = "";
    if (const uint32_t text = Get(study + kStudyShown)) Peek(wide, text, sizeof wide - 2);
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, shown, sizeof shown, nullptr, nullptr);
    if (say) OverlayNotice((std::string("Your friend's photo: ") + (*shown ? shown : "research") + " is now at level " + std::to_string(after) +
                            (!reward ? "." : in ? ". It gave you a new tonic." : ". It gave you a new tonic: equip it at a Gene Bank.")).c_str());
    return true;
}

void Do(uint32_t player, const std::string& what)
{
    const char kind = what[0];
    const size_t bar = what.find('|');
    const std::string first = what.substr(1, bar == std::string::npos ? bar : bar - 1), second = bar == std::string::npos ? "" : what.substr(bar + 1);
    if (kind == 'R') {  // Rtrack|points|resistance|count
        const size_t next = second.find('|'), last = second.rfind('|');
        const int points = atoi(second.c_str());
        if (next == std::string::npos || last <= next || points <= 0 || points > 5000) return;
        const std::string resistance = second.substr(next + 1, last - next - 1);
        const char* text = resistance.c_str();
        int number = 0;
        if (!resistance.empty()) FindNameNumbers(&text, 1, &number);
        g_studiedAt = GetTickCount64();
        for (uint32_t s : Studies(player)) if (Word(static_cast<int>(Get(s))) == first) { Study(player, s, points, number, true); return; }
        return;
    }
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
    } else if (kind == 'B' && IsKind(o, "HealthStation")) {  // each takes their own hypos out of it
        uint32_t broken = 0;
        ScriptCall(o, g_call[cIsBroken], Code(), &broken);
        if (broken & 1) return;
        g_smashed[o] = GetTickCount64();
        ScriptCall(o, g_call[cSmash], Code().Byte(18).Float(100000.0f).Float(1.0f).Object(0));
        return Log("finds: health station smashed by your friend, %s", first.c_str());
    } else if (kind == 'C' && IsKind(o, "AnimatedContainer")) {
        if (!Is(o, kBoxOpen)) ScriptCall(o, g_call[cOpen], Code());
        return;
    } else return;
    Log("finds: opened or hacked by your friend, %s", first.c_str());
}

}  // namespace

bool FindsCall(uint32_t function, uint32_t self, uint32_t locals)
{
    int which = 0;
    while (which < kWatched && g_watch[which] != function) ++which;
    if (which == kWatched || !g_ready) return false;
    if (which == kTaken && g_studying && IsClass(Get(locals), "Plasmid")) {
        BagFound(Word(NameNumber(Get(locals))).c_str());
        if (g_byFriend) g_reward = Get(locals);
    }
    if (g_byFriend) return false;
    if (which == kResearch) {
        static int count = 0;
        const int points = static_cast<int>(Get(locals + kPhotoPoints)) + static_cast<int>(Get(locals + kPhotoBonus)), resistance = static_cast<int>(Get(locals + kPhotoResistance));
        g_studying = true;
        if (points > 0) Tell("R" + Word(static_cast<int>(Get(locals))) + "|" + std::to_string(points) + "|" + (resistance ? Word(resistance) : "") + "|" + std::to_string(++count));
        return false;
    }
    if (which == kUsed) {
        g_pickup = self;
    } else if (which == kPlay) {
        g_playing = Get(locals);
    } else if (which == kTaken) {
        const uint32_t cls = Get(locals);
        const bool diary = IsClass(cls, "QuestLog") && !IsClass(cls, "CraftingFormula");
        // What a script hands out it hands out in both games, and what is bought is one's own.
        if (IsClass(cls, "Plasmid") && (g_pickup || !PauseWanted())) BagFound(Word(NameNumber(cls)).c_str());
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

void FindsPrepare(bool together, bool host)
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
        std::vector<Station> found;
        Field level = {"Actor", "XLevel", 0};
        FindFields(&level, 1);
        for (uint32_t i = 0; level.at && i < 400000; ++i) {
            const uint32_t o = ObjectAt(i);
            if (!o || !ClassOf(o)) continue;
            std::string kinds;
            if (IsKind(o, "ShockMachine")) kinds = IsKind(o, "SecurityStation") ? "" : IsKind(o, "HealthStation") ? "HB" : "H";
            else if (IsKind(o, "KeypadContainer")) kinds = "K";
            else if (IsKind(o, "AnimatedContainer") && !IsKind(o, "DeadBodyContainer")) kinds = IsKind(o, "SecurityCrate") ? "S" : "C";
            if (kinds.empty() || Get(o + level.at) != Get(player + level.at)) continue;
            uint64_t id = 14695981039346656037ull;
            for (char c : Which(o)) id = (id ^ static_cast<uint8_t>(c >= 'A' && c <= 'Z' ? c + 32 : c)) * 1099511628211ull;
            for (char k : kinds) found.push_back({o, ClassOf(o), NameSuffix(o), k, id, false, false, 0});
        }
        Log("finds: %u things here that can be hacked, opened or smashed", static_cast<unsigned>(found.size()));
        std::lock_guard<std::mutex> hold(g_lock);
        g_found.swap(found), g_foundNew = true;
        g_states.clear(), g_there.clear();
        // The rest was in the level before; a diary, a plasmid or a photo is still news.
        for (size_t i = g_tell.size(); i--;) if (g_tell[i][0] != 'I' && g_tell[i][0] != 'R') g_tell.erase(g_tell.begin() + i);
        g_ready = all;
    }
    std::lock_guard<std::mutex> hold(g_lock);
    if (together) g_togetherAt = GetTickCount64();
    else if (GetTickCount64() - g_togetherAt > 60000) g_do.clear();
    g_together = together, g_host = host;
}

void FindsFrame()
{
    g_pickup = 0, g_studying = false;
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
        if (g_foundNew) g_stations.swap(g_found), g_found.clear(), g_smashed.clear(), g_behind.clear(), g_foundNew = false;
        if (!g_do.empty() && !DownedLife()) todo.swap(g_do);
    }
    static uint64_t looked = 0;
    if (GetTickCount64() - looked > 500 && g_call[cIsBroken] > 0) {
        looked = GetTickCount64();
        const bool settled = ThingsSettled();
        std::vector<State> on, there;
        {
            std::lock_guard<std::mutex> hold(g_lock);
            there.swap(g_there);
        }
        for (Station& s : g_stations) {
            if (ClassOf(s.object) != s.cls || NameSuffix(s.object) != s.suffix) continue;
            bool now_ = false;
            if (s.kind == 'B') {
                uint32_t broken = 0;
                ScriptCall(s.object, g_call[cIsBroken], Code(), &broken);
                now_ = (broken & 1) != 0;
                if (s.known && now_ && !s.on && !g_smashed.count(s.object)) Tell("B" + Which(s.object));
            } else if (s.kind == 'C') {
                now_ = Is(s.object, kBoxOpen);
                if (s.known && now_ && !s.on) Tell("C" + Which(s.object));
            } else {
                now_ = s.kind == 'H' ? Is(s.object, kMachineHacked) : s.kind == 'S' ? Is(s.object, kSafeHacked) || Is(s.object, kSafeOpen) : Is(s.object, kKeypadOpen);
            }
            s.known = true, s.on = now_;
            if (now_) { s.heard = 0, on.push_back({s.kind, s.id}); continue; }
            if (!settled) { s.heard = 0; continue; }
            for (const State& t : there)
                if (t.kind == s.kind && t.id == s.id && ++s.heard >= 2 && s.heard < 6) {  // twice: the first word may just be on its way
                    todo.push_back(s.kind + Which(s.object));
                    if (s.kind != 'C') Log("drift: %s is so for your friend, not here", todo.back().c_str());
                }
        }
        // The host's photos from before count as well. Twice the same: one just taken comes by itself.
        const std::vector<uint32_t> studies = Studies(player);
        for (const State& t : there) {
            if (t.kind != 't') continue;
            Behind& b = g_behind[static_cast<uint32_t>(t.id >> 32)];
            const uint32_t score = static_cast<uint32_t>(t.id);
            b = {score, b.score == score ? b.heard + 1 : 1};
        }
        if (g_host)
            for (uint32_t s : studies)
                if (const uint32_t score = Get(s + kStudyScore)) on.push_back({'t', static_cast<uint64_t>(Short(Word(static_cast<int>(Get(s))))) << 32 | score});
        std::lock_guard<std::mutex> hold(g_lock);
        g_states.swap(on);
    }
    Meanwhile<bool> theirs(g_byFriend, true);
    for (const std::string& s : todo) Do(player, s);
    if (g_behind.empty() || g_host || DownedLife() || GetTickCount64() - g_studiedAt < 12000 || !ThingsSettled()) return;
    bool more = false;
    for (uint32_t s : Studies(player)) {
        auto b = g_behind.find(Short(Word(static_cast<int>(Get(s)))));
        if (b == g_behind.end() || b->second.heard < 2 || b->second.score > 20000) continue;
        const int points = static_cast<int>(b->second.score) - static_cast<int>(Get(s + kStudyScore));
        g_behind.erase(b);
        if (points > 0) more |= Study(player, s, points, 0, false);
    }
    if (more) OverlayNotice("The photos your friend took before now count for you too.");
}

void FindsMark(bool arriving)
{
    std::lock_guard<std::mutex> hold(g_lock);
    for (size_t i = g_tell.size(); i--;) if (!arriving || (g_tell[i][0] != 'I' && g_tell[i][0] != 'R')) g_tell.erase(g_tell.begin() + i);
    if (!arriving || g_tell.empty()) return;
    Log("finds: %u found while the host was loading, still told of", static_cast<unsigned>(g_tell.size()));
    for (const std::string& t : g_tell) if (t[0] == 'I' && g_do.size() < 50) g_do.push_back(t);
}

void FindsTalk(const NoteSender& send)
{
    const bool settled = ThingsSettled();
    std::lock_guard<std::mutex> hold(g_lock);
    if (!g_together) return;
    if (settled && !g_states.empty() && GetTickCount64() - g_statesAt > 5000) {
        g_statesAt = GetTickCount64();
        std::vector<uint8_t> note(1, 'U');
        for (size_t i = 0; i < 100 && i < g_states.size(); ++i) {
            const State& s = g_states[g_statesNext++ % g_states.size()];
            note.push_back(static_cast<uint8_t>(s.kind));
            note.insert(note.end(), reinterpret_cast<const uint8_t*>(&s.id), reinterpret_cast<const uint8_t*>(&s.id) + 8);
        }
        send(note, false);
    }
    while (!g_tell.empty()) {
        std::vector<uint8_t> note(1, 'G');
        note.insert(note.end(), g_tell.front().begin(), g_tell.front().end());
        if (!send(note, true)) break;
        g_tell.erase(g_tell.begin());
    }
}

bool FindsHear(const std::vector<uint8_t>& note)
{
    if (!note.empty() && note[0] == 'U') {
        const bool settled = ThingsSettled();
        std::lock_guard<std::mutex> hold(g_lock);
        for (size_t at = 1; settled && at + 9 <= note.size() && g_there.size() < 300; at += 9) {
            State s = {static_cast<char>(note[at]), 0};
            memcpy(&s.id, &note[at + 1], 8);
            g_there.push_back(s);
        }
        return true;
    }
    if (note.empty() || note[0] != 'G') return false;
    if (note.size() < 3 || note.size() > 420) return true;
    std::string what(note.begin() + 1, note.end());
    for (char c : what) if (c < 32 || c > 126) return true;
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_do.size() < 50) g_do.push_back(what);
    return true;
}
