// A friend finds their own things in bodies and boxes, also in those the host had
// emptied before they came, and not a second time in those they emptied themselves.
// The machines that upgrade a weapon once are the same: once for each player.
#include "shared.h"
#include "dumper.h"
#include "script.h"

#include <mutex>

namespace {

enum { kSlots, kRolled, kTouched, kOwner, kLoot, kXLevel, kLevel, kPawnList, kHealth, kFields };
Field g_f[kFields] = {{"Container", "LootSlots", 0}, {"Container", "NumTimesRolled", 0}, {"Container", "EverInteracted", 0}, {"Container", "Owner", 0},
                      {"LootSlot", "Loot", 0}, {"Actor", "XLevel", 0}, {"Actor", "Level", 0}, {"LevelInfo", "PawnList", 0}, {"Pawn", "Health", 0}};
constexpr int kSlotCount = 3;
constexpr uint32_t kTouchedYet = 1, kSearched = 2;  // the two bits at kTouched; the first by a player or by a script that put something in

struct Box { uint32_t object, index, cls; uint64_t id; bool touched, rolled, empty; };
struct Order { Box box; bool refill, station; };
Field g_uses[2] = {{"ShockMachine", "NumTimesUsed", 0}, {"ShockMachine", "MaxUses", 0}};

std::mutex g_lock;
std::vector<Order> g_orders;  // from the mod's thread to the game's
uint32_t g_forPlayer = 0;
int g_roll = -1, g_wake = -1, g_sleep = -1;

uint32_t Get(uint32_t at) { uint32_t v = 0; Peek(&v, at, 4); return v; }
uint32_t& At(uint32_t object, uint32_t at) { return *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(object + at)); }

bool Ready()
{
    if (!g_f[kSlots].at) FindFields(g_f, kFields);
    for (const Field& f : g_f) if (!f.at) return false;
    return true;
}

uint64_t IdOf(uint32_t object)
{
    char path[160] = "";
    PathText(object, path, sizeof path);
    uint64_t id = 14695981039346656037ull;
    for (const char* c = path; *c; ++c) id = (id ^ static_cast<uint8_t>(*c >= 'A' && *c <= 'Z' ? *c + 32 : *c)) * 1099511628211ull;
    return id + static_cast<uint64_t>(NameSuffix(object)) * 0x9E3779B97F4A7C15ull;
}

// The upgrade machines of this level; "empty" is one that has no use left.
std::vector<Box> Stations(uint32_t player)
{
    std::vector<Box> out;
    if (!g_uses[0].at) FindFields(g_uses, 2);
    const uint32_t level = Get(player + g_f[kXLevel].at);
    for (uint32_t i = 0; g_uses[0].at && g_uses[1].at && i < 400000; ++i) {
        const uint32_t o = ObjectAt(i), cls = o ? ClassOf(o) : 0;
        if (!cls || !IsKind(o, "WeaponUpgradeStation") || Get(o + g_f[kXLevel].at) != level) continue;
        const int used = static_cast<int>(Get(o + g_uses[0].at)), most = static_cast<int>(Get(o + g_uses[1].at));
        if (most > 0) out.push_back({o, i, cls, IdOf(o), used > 0, true, used >= most});
    }
    return out;
}

// All that lie or stand in this level. What the living carry is not looked at.
std::vector<Box> Boxes(uint32_t player)
{
    std::vector<Box> out;
    std::set<uint32_t> pawns;
    uint32_t list[2] = {}, level = Get(player + g_f[kXLevel].at);
    if (Peek(list, Get(player + g_f[kLevel].at) + g_f[kPawnList].at, sizeof list) && list[1] < 2000)
        for (uint32_t i = 0; i < list[1]; ++i) pawns.insert(Get(list[0] + 4 * i));
    int kind = 0;
    const char* name[] = {"Container"};
    FindNameNumbers(name, 1, &kind);
    for (uint32_t i = 0; kind > 0 && i < 400000; ++i) {
        uint32_t o = ObjectAt(i), cls = o ? ClassOf(o) : 0;
        if (!cls || NameNumber(cls) != kind) continue;
        uint32_t owner = Get(o + g_f[kOwner].at);
        if (!owner || owner == player || Get(owner + g_f[kXLevel].at) != level) continue;
        if (pawns.count(owner)) {
            float health = 0;
            Peek(&health, owner + g_f[kHealth].at, 4);
            char what[96] = "";
            NameText(NameNumber(ClassOf(owner)), what, sizeof what);
            if (health > 0 || strstr(what, "Gatherer") || strstr(what, "ShockPlayer")) continue;
        }
        bool empty = true;
        for (int s = 0; s < kSlotCount; ++s)
            if (uint32_t slot = Get(o + g_f[kSlots].at + 4 * s)) empty &= !Get(slot + g_f[kLoot].at);
        out.push_back({o, i, cls, IdOf(owner), (Get(o + g_f[kTouched].at) & kTouchedYet) != 0, Get(o + g_f[kRolled].at) != 0, empty});
    }
    return out;
}

}  // namespace

void LootArrived(const std::set<uint64_t>& emptied)
{
    uint32_t player = PlayerObject();
    if (!player || !Ready()) return;
    const char* name[] = {"RollLoot", "OnFuseReplaced", "OnFuseBlown"};
    int number[3] = {-1, -1, -1};
    FindNameNumbers(name, 3, number);
    std::vector<Order> orders;
    int refill = 0;
    for (const Box& b : Boxes(player)) {
        if (b.touched && !b.empty) continue;  // what is left may have been put in for the story: that stays as it is
        bool mine = emptied.count(b.id) != 0;
        if (mine ? b.rolled && b.empty : !b.rolled) continue;
        orders.push_back({b, !mine, false});
        refill += !mine;
    }
    Log("loot: %d bodies and boxes filled for you, %u you emptied before", refill, static_cast<unsigned>(orders.size()) - refill);
    int fresh = 0, used = 0;
    for (const Box& b : Stations(player)) {
        const bool mine = emptied.count(b.id) != 0;
        if (mine == b.empty && (mine || !b.touched)) continue;
        orders.push_back({b, !mine, true});
        ++(mine ? used : fresh);
    }
    if (fresh || used) Log("loot: %d upgrade machines ready again for you, %d you used before", fresh, used);
    std::lock_guard<std::mutex> hold(g_lock);
    g_orders.swap(orders);
    g_forPlayer = player;
    g_roll = number[0], g_wake = number[1], g_sleep = number[2];
}

void LootEmptied(std::set<uint64_t>& emptied)
{
    uint32_t player = PlayerObject();
    if (!player || !Ready()) return;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        if (g_forPlayer != player || !g_orders.empty()) return;  // still as the host left them
    }
    for (const Box& b : Boxes(player)) if (b.rolled && b.empty) emptied.insert(b.id);
    for (const Box& b : Stations(player)) if (b.empty) emptied.insert(b.id);
}

void LootFrame()
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_orders.empty()) return;
    uint32_t player = PlayerObject();
    if (!player) return;
    if (player != g_forPlayer) return g_orders.clear();
    for (int n = 0; n < 8 && !g_orders.empty(); ++n) {
        Order o = g_orders.back();
        g_orders.pop_back();
        uint32_t box = o.box.object;
        if (ObjectAt(o.box.index) != box || ClassOf(box) != o.box.cls) continue;  // gone meanwhile
        if (o.station) {  // as if its power had come back or gone, which is how the game itself wakes one
            At(box, g_uses[0].at) = o.refill ? 0 : At(box, g_uses[1].at);
            const int call = o.refill ? g_wake : g_sleep;
            if (call > 0) ScriptCall(box, call, Code());
            continue;
        }
        for (int s = 0; s < kSlotCount; ++s)
            if (uint32_t slot = At(box, g_f[kSlots].at + 4 * s)) At(slot, g_f[kLoot].at) = 0;
        if (o.refill) At(box, g_f[kTouched].at) &= ~(kTouchedYet | kSearched);
        else At(box, g_f[kTouched].at) |= kTouchedYet | kSearched;
        At(box, g_f[kRolled].at) = o.refill ? 0 : 1;
        if (o.refill && g_roll > 0) ScriptCall(box, g_roll, Code().Object(At(player, g_f[kLevel].at)));
    }
}
