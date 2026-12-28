#pragma once
// What a friend carries, kept on their own PC for each host, so that joining
// again gives them their own things back instead of a copy of the host's.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

// The game's names mean the same in capitals or not, and may be spelt either way next time.
struct AnyCase { bool operator()(const std::string& a, const std::string& b) const { return _stricmp(a.c_str(), b.c_str()) < 0; } };

constexpr int kTracks = 4, kTrackSlots = 6;  // plasmids, then physical, engineering and combat tonics

struct Research { int score = 0; std::string resistance; };  // the second as the game has it, may be empty

struct Bag {
    std::string map;                    // "1-Welcome"
    std::vector<std::string> weapons;   // class paths
    std::map<std::string, int> items;   // class path to how many; 0 once used up
    std::vector<std::string> plasmids;
    int slots[4] = {};                  // all together, then the first three kinds
    int combatSlots = -1;               // -1: a file from before these were written down
    int credits = 0, adam = 0;
    float health = 0, maxHealth = 0, eve = 0, maxEve = 0;
    bool progress = false;              // whether the rest is known; not so in older files
    std::map<std::string, Research, AnyCase> research;
    std::set<std::string, AnyCase> upgrades;  // "ShockGame.Pistol Damage"
    std::set<std::string, AnyCase> bonuses;   // what the player gains from those two; see IsProgressBonus
    std::string equipped[kTracks][kTrackSlots];
    std::string inHand;                       // the plasmid chosen, class path
    std::set<uint64_t> emptied;               // bodies and boxes, see loot.cpp
    std::vector<std::string> hostWeapons;     // what the host had when this friend last came in; none in older files
    bool own = false;                         // no longer holds what a host bought; not so in files from before 0.30
    int reach = -1;                           // the furthest level been to with these things, see StoryOrder

    int SlotsOf(int track) const  // from 0; older files only have the last kind within the sum
    {
        if (track < kTracks - 1) return slots[track + 1];
        return combatSlots >= 0 ? combatSlots : (std::max)(0, slots[0] - slots[1] - slots[2] - slots[3]);
    }
    bool Has(const std::string& weapon) const { return std::find(weapons.begin(), weapons.end(), weapon) != weapons.end(); }
};

inline std::string WriteBag(const Bag& b)
{
    char line[200];
    std::string s = "bag 1\nmap " + b.map + "\n";
    snprintf(line, sizeof line, "body %.1f %.1f %.1f %.1f\nmoney %d %d\nslots %d %d %d %d\n", b.health, b.maxHealth, b.eve, b.maxEve,
             b.credits, b.adam, b.slots[0], b.slots[1], b.slots[2], b.slots[3]);
    s += line;
    for (auto& w : b.weapons) s += "weapon " + w + "\n";
    for (auto& p : b.plasmids) s += "plasmid " + p + "\n";
    for (auto& i : b.items) s += "item " + std::to_string(i.second) + " " + i.first + "\n";
    if (b.combatSlots >= 0) s += "combatslots " + std::to_string(b.combatSlots) + "\n";
    if (b.progress) {
        s += "progress 1\n";
        for (auto& r : b.research) s += "research " + std::to_string(r.second.score) + " " + r.first + (r.second.resistance.empty() ? "" : " " + r.second.resistance) + "\n";
        for (auto& u : b.upgrades) s += "upgrade " + u + "\n";
        for (auto& x : b.bonuses) s += "bonus " + x + "\n";
        for (int t = 0; t < kTracks; ++t)
            for (int i = 0; i < kTrackSlots; ++i)
                if (!b.equipped[t][i].empty()) s += "equip " + std::to_string(t) + " " + std::to_string(i) + " " + b.equipped[t][i] + "\n";
        if (!b.inHand.empty()) s += "inhand " + b.inHand + "\n";
    }
    for (auto& w : b.hostWeapons) s += "hostweapon " + w + "\n";
    if (b.own) s += "own 1\n";
    if (b.reach >= 0) s += "reach " + std::to_string(b.reach) + "\n";
    for (uint64_t e : b.emptied) snprintf(line, sizeof line, "emptied %016llX\n", static_cast<unsigned long long>(e)), s += line;
    return s + "end\n";
}

// False unless the whole file is there and makes sense.
inline bool ReadBag(const std::string& text, Bag& b)
{
    b = Bag();
    bool first = true;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) return false;
        std::string l = text.substr(at, end - at);
        at = end + 1;
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (first) {
            if (l != "bag 1") return false;
            first = false;
            continue;
        }
        if (l == "end") return !b.map.empty();
        size_t gap = l.find(' ');
        if (gap == std::string::npos || gap + 1 >= l.size()) return false;
        std::string what = l.substr(0, gap), rest = l.substr(gap + 1);
        if (what == "map") b.map = rest;
        else if (what == "weapon") b.weapons.push_back(rest);
        else if (what == "plasmid") b.plasmids.push_back(rest);
        else if (what == "body") { if (sscanf_s(rest.c_str(), "%f %f %f %f", &b.health, &b.maxHealth, &b.eve, &b.maxEve) != 4) return false; }
        else if (what == "money") { if (sscanf_s(rest.c_str(), "%d %d", &b.credits, &b.adam) != 2) return false; }
        else if (what == "slots") { if (sscanf_s(rest.c_str(), "%d %d %d %d", &b.slots[0], &b.slots[1], &b.slots[2], &b.slots[3]) != 4) return false; }
        else if (what == "item") {
            size_t name = rest.find(' ');
            int n = atoi(rest.c_str());
            if (name == std::string::npos || n < 0 || n > 100000) return false;
            b.items[rest.substr(name + 1)] = n;
        }
        else if (what == "emptied") b.emptied.insert(strtoull(rest.c_str(), nullptr, 16));
        else if (what == "hostweapon") b.hostWeapons.push_back(rest);
        else if (what == "own") b.own = true;
        else if (what == "reach") b.reach = atoi(rest.c_str());
        else if (what == "combatslots") b.combatSlots = atoi(rest.c_str());
        else if (what == "progress") b.progress = true;
        else if (what == "upgrade") b.upgrades.insert(rest);
        else if (what == "bonus") b.bonuses.insert(rest);
        else if (what == "inhand") b.inHand = rest;
        else if (what == "research") {
            char name[64], resistance[64] = "";
            int n = 0;
            if (sscanf_s(rest.c_str(), "%d %63s %63s", &n, name, 64u, resistance, 64u) < 2 || n < 0) return false;
            b.research[name] = {n, resistance};
        }
        else if (what == "equip") {
            char name[64];
            int t = -1, i = -1;
            if (sscanf_s(rest.c_str(), "%d %d %63s", &t, &i, name, 64u) != 3 || t < 0 || t >= kTracks || i < 0 || i >= kTrackSlots) return false;
            b.equipped[t][i] = name;
        }
    }
    return false;
}

// How far into the story a level is: "1-Welcome" comes before "1-Medical".
inline int StoryOrder(const std::string& map)
{
    if (map.empty() || map[0] < '0' || map[0] > '9') return -1;
    return atoi(map.c_str()) * 10 + (map == "1-Medical" ? 1 : 0);
}

// Things used up stay in the list with 0, so that they do not come back.
inline void Remember(const Bag& before, Bag& now)
{
    for (auto& i : before.items) now.items.emplace(i.first, 0);
    now.emptied.insert(before.emptied.begin(), before.emptied.end());
    now.hostWeapons = before.hostWeapons;
    now.reach = (std::max)(before.reach, StoryOrder(now.map));
    // The upgrades of a gun that is not carried just now come back with it.
    if (now.progress)
        for (auto& u : before.upgrades)
            if (!now.Has(u.substr(0, u.find(' ')))) now.upgrades.insert(u);
}

// What this level does not know and so cannot give back: kept for the next one.
struct Absent { std::map<std::string, int> items; std::vector<std::string> weapons, plasmids; };
inline void CarryOn(const Absent& a, Bag& now)
{
    for (auto& i : a.items) if (now.items[i.first] == 0) now.items[i.first] = i.second;
    for (auto& w : a.weapons) if (!now.Has(w)) now.weapons.push_back(w);
    for (auto& p : a.plasmids) if (std::find(now.plasmids.begin(), now.plasmids.end(), p) == now.plasmids.end()) now.plasmids.push_back(p);
}

// What the Gatherer's Gardens sell, for how much ADAM, and whether it can be found as well.
struct Ware { const char* name; int least, most; bool found; };
inline const Ware* WareOf(const std::string& plasmid)
{
    static const Ware all[] = {
    {"AirBlast", 40, 40, false}, {"AirBlastTwo", 80, 80, false}, {"AlarmExpert", 20, 20, true}, {"ArmoredBody", 20, 20, false},
    {"BerserkRage", 30, 60, true}, {"BioAmmoEfficiency", 20, 20, false}, {"ChargedBursts", 20, 20, true}, {"DecoyHuman", 30, 60, false},
    {"DeepResearcher", 20, 20, true}, {"EfficientCrafter", 50, 50, true}, {"ElectricBody", 20, 20, true}, {"ElectricBodyTwo", 50, 50, true},
    {"ElectricBoltThree", 120, 150, false}, {"ElectricBoltTwo", 20, 120, false}, {"ElectronicsExpert", 20, 20, true},
    {"ElectronicsExpertTwo", 50, 50, true}, {"EyeForDetail", 20, 20, true}, {"FreezingNimbus", 20, 20, true}, {"FreezingNimbusTwo", 50, 50, true},
    {"GeneticHacker", 20, 20, true}, {"HackingExpertTwo", 50, 50, false}, {"HealthyConsumer", 20, 20, false}, {"HealthyConsumerTwo", 40, 40, true},
    {"IcicleAssault", 60, 60, false}, {"IcicleAssaultThree", 120, 150, false}, {"IcicleAssaultTwo", 80, 100, false},
    {"IncinerationThree", 120, 150, false}, {"IncinerationTwo", 20, 80, false}, {"InsectSwarmPlasmid", 5, 60, false},
    {"InsectSwarmPlasmidThree", 120, 120, false}, {"InsectSwarmPlasmidTwo", 40, 80, false}, {"MachineBully", 20, 20, false},
    {"MachineBullyTwo", 50, 50, false}, {"MedHypoOmnisynthesis", 20, 20, false}, {"MedHypoOmnisynthesisTwo", 50, 50, true},
    {"MedicineFriendly", 20, 20, true}, {"MedicineFriendlyThree", 60, 60, true}, {"MedicineFriendlyTwo", 40, 40, true}, {"MeleeMaster", 20, 20, true},
    {"NearSightedCameras", 20, 20, true}, {"NearSightedCamerasTwo", 50, 50, true}, {"SecurityBeacon", 30, 60, true},
    {"SecuritySystemsExpert", 20, 20, true}, {"ShorterAlarm", 20, 20, true}, {"ShorterAlarmTwo", 50, 50, true}, {"SlowFlow", 20, 20, true},
    {"SlowFlowTwo", 50, 50, false}, {"SneakAttack", 20, 20, true}, {"SneakAttackTwo", 50, 50, false}, {"SpringboardTrap", 30, 60, false},
    {"SpringboardTrapTwo", 80, 80, false}, {"Superheated", 20, 20, false}, {"SuperheatedTwo", 50, 50, false}, {"VendingExpert", 20, 20, false},
    {"VendingExpertTwo", 50, 50, false}};
    for (const Ware& w : all) if (!_stricmp(w.name, plasmid.c_str())) return &w;
    return nullptr;
}

inline bool Among(const std::vector<std::string>& list, const std::string& name)
{
    return std::any_of(list.begin(), list.end(), [&](const std::string& s) { return !_stricmp(s.c_str(), name.c_str()); });
}

// "ElectricBoltTwo" takes the place of "ElectricBolt".
inline bool IsNewer(const std::string& p)
{
    auto ends = [&](const char* e) { const size_t n = strlen(e); return p.size() > n && !_stricmp(p.c_str() + p.size() - n, e); };
    return ends("Two") || ends("Three");
}

// The host's level holds what the host bought. What was found is for both: it was shared at
// once if both were there; found while the friend was away, it is theirs now.
inline std::vector<std::string> HostBought(const Bag& kept, const Bag& host, bool together, const std::set<std::string, AnyCase>& shared)
{
    std::vector<std::string> out;
    for (auto& p : host.plasmids) {
        const Ware* w = WareOf(p);
        if (!w || Among(kept.plasmids, p) || shared.count(p) || (!together && w->found)) continue;
        // The story cannot be finished without these two: better a newer one than none.
        const bool needed = IsNewer(p) && (!_strnicmp(p.c_str(), "Incineration", 12) || !_strnicmp(p.c_str(), "ElectricBolt", 12));
        if (needed && std::none_of(kept.plasmids.begin(), kept.plasmids.end(), [&](const std::string& k) { return !_strnicmp(k.c_str(), p.c_str(), 12); })) continue;
        out.push_back(p);
    }
    return out;
}

// Before 0.30 the friend kept what the host bought. Both get the same ADAM, so whoever has
// more to show for it than the host has was given the rest. That much is taken back once: only
// what the host has as well, can only be bought and is not in use. Where a price is not
// certain, or a gift may not have been opened yet, it is counted in the friend's favour.
inline std::vector<std::string> NeverPaidFor(const Bag& kept, const Bag& host)
{
    std::vector<std::string> out;
    if (kept.own || !kept.progress) return out;
    constexpr int kDoubt = 200, kDearestUpgrade = 100;
    int over = kept.adam - host.adam - kDoubt;
    for (auto& p : kept.plasmids) if (const Ware* w = WareOf(p)) if (!w->found && !Among(host.plasmids, p)) over += w->least;
    for (auto& p : host.plasmids) if (const Ware* w = WareOf(p)) if (!Among(kept.plasmids, p)) over -= w->most;
    for (int t = 0; t < kTracks; ++t) over -= kDearestUpgrade * (std::max)(0, host.SlotsOf(t) - kept.SlotsOf(t));
    if (host.maxHealth > kept.maxHealth + 1) over -= kDearestUpgrade * (1 + static_cast<int>((host.maxHealth - kept.maxHealth) / 20));
    if (host.maxEve > kept.maxEve + 1) over -= kDearestUpgrade * (1 + static_cast<int>((host.maxEve - kept.maxEve) / 5));
    auto inUse = [&](const std::string& p) {
        for (auto& track : kept.equipped) for (auto& e : track) if (!_stricmp(e.c_str(), p.c_str())) return true;
        return !_stricmp(kept.inHand.substr(kept.inHand.rfind('.') + 1).c_str(), p.c_str());
    };
    for (auto& p : kept.plasmids) {
        const Ware* w = WareOf(p);
        if (!w || w->found || IsNewer(p) || !Among(host.plasmids, p) || inUse(p) || w->most > over) continue;  // without a newer one they might have none at all
        out.push_back(p);
        over -= w->most;
    }
    return out;
}

// How much of what a host bought to take off again: never more than was bought.
inline float TooMuch(float most, float kept, float bought)
{
    if (!(kept > 0) || !(most > kept + 0.5f) || !(bought > 0)) return 0;
    return (std::min)(most - kept, bought);
}

// The game keeps what research and weapon upgrades do as bonuses on the player,
// each named after the event that gave it. Those of tonics and scenes are not
// ours to touch; the Big Daddy suit is one of the latter and comes with the
// host's world, as the story needs the friend to have the same parts.
// The game names a bonus after its description with one more "_" and a number.
inline std::string BonusName(std::string s)
{
    if (!s.empty() && s.back() == '_') s.pop_back();
    return s;
}

inline bool IsProgressBonus(const char* name)
{
    std::string s = name;
    for (char& c : s) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (s.size() < 5 || s.compare(s.size() - 5, 5, "_spec")) return false;
    for (const char* event : {"shockplayerresearchlevelup_", "shockplayerappliedstrictlysuperiormod_", "shockplayerappliedaltfiremod_"})
        if (s.compare(0, strlen(event), event) == 0) return true;
    return s.find("allocatedweaponstat_") != std::string::npos;
}

// Taking things out of the slots comes before putting others in. 0 is an empty slot.
struct EquipStep { bool on; int slot, plasmid; };
inline std::vector<EquipStep> EquipSteps(const int want[kTrackSlots], const int have[kTrackSlots])
{
    std::vector<EquipStep> out;
    for (int i = 0; i < kTrackSlots; ++i) if (have[i] && have[i] != want[i]) out.push_back({false, i, have[i]});
    for (int i = 0; i < kTrackSlots; ++i) if (want[i] && have[i] != want[i]) out.push_back({true, i, want[i]});
    return out;
}

// "ElectricBolt" is an older version of "ElectricBoltTwo" and "ElectricBoltThree".
// The game shows a message when a newer one replaces it, so it has to go first;
// and a host's newer one must not stay beside the friend's own.
inline bool OlderPlasmid(const std::string& a, const std::string& b)
{
    auto split = [](const std::string& s, int& version) {
        for (int v = 2; v <= 3; ++v) {
            const char* end = v == 2 ? "Two" : "Three";
            size_t n = strlen(end);
            if (s.size() > n && _stricmp(s.c_str() + s.size() - n, end) == 0) return version = v, s.substr(0, s.size() - n);
        }
        return version = 1, s;
    };
    int va = 0, vb = 0;
    std::string na = split(a, va), nb = split(b, vb);
    return va < vb && _stricmp(na.c_str(), nb.c_str()) == 0;
}

inline int Reach(const Bag& b) { return (std::max)(b.reach, StoryOrder(b.map)); }

// Whether what was kept belongs to the playthrough being joined. A host who has
// started again no longer has the weapons they had. What the friend found is no
// sign of anything: they may well have weapons the host never picked up.
inline bool SameStory(const Bag& kept, const Bag& host)
{
    const bool known = !kept.hostWeapons.empty(), back = StoryOrder(host.map) < StoryOrder(kept.map);
    int missing = 0;
    for (auto& w : known ? kept.hostWeapons : kept.weapons) missing += !host.Has(w);
    if (back) return known && !missing && kept.hostWeapons.size() >= 3;  // the host has gone back for something
    return missing <= (known || StoryOrder(host.map) < 20 ? 1 : 3);
}

// Which of two kept files to go by: one from after the last new game started
// together, then the one further on, then the newer one.
struct BagFile { bool since; int order; uint64_t written; };
inline bool BetterFile(const BagFile& a, const BagFile& b)
{
    if (a.since != b.since) return a.since;
    return a.order != b.order ? a.order > b.order : a.written >= b.written;
}

struct BagChange { std::string item; int by; };

// What to give (more than 0) and take (less) to get from one to the other.
// Kinds of things never seen before were found by the host meanwhile: they stay.
// A dose of Lot 192 is never given: the level would take it for one just picked up.
constexpr char kLot192[] = "ShockDesignerClasses.LysergicAcid";
inline std::vector<BagChange> BagChanges(const Bag& kept, const Bag& now)
{
    std::vector<BagChange> out;
    for (auto& i : kept.items) {
        auto it = now.items.find(i.first);
        int have = it == now.items.end() ? 0 : it->second;
        if (i.second > have && !_stricmp(i.first.c_str(), kLot192)) continue;
        if (i.second != have) out.push_back({i.first, i.second - have});
    }
    return out;
}
