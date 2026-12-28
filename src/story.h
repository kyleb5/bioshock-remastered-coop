#pragma once
// Which of the level's scripts to start here because they started in the
// friend's game. Both games run the same level from the same save, so most
// scripts start in both by themselves (an enemy dies, a level begins). The ones
// that do not are those one player sets off alone, by walking somewhere or
// using something. Each script should run once for both.
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <vector>

// How a script is set off, which decides what counts as the same start.
enum class Cause : uint8_t {
    kPlace,  // a player gets somewhere: the other gets there too, perhaps much later
    kAct,    // a player uses something: using it again later is another start
    kEvent   // something happens in both games by itself, any number of times
};
inline Cause CauseOf(const char* message)
{
    static const char* const kActs[] = {"MessageRAReacted", "MessageDoorKeypadUsed", "MessageKeypadContainerUsed", "MessagePlayerUsedObject",
                                        "MessagePlayerFinishedUsingObject", "MessagePlayerFinishedHacking", "MessageObjectPhotographed",
                                        "MessagePlayerCraftedItem", "MessagePlayerStartedUsingMachine", "MessagePlayerFinishedUsingMachine",
                                        "MessagePlayerOpenedContainer", "MessagePlayerClosedContainer", "MessagePlayerRemovedItemFromContainer",
                                        "MessageTelekinesisStartedPullingActor", "MessagePlayerHitGathererVent"};
    static const char* const kEvents[] = {"MessagePawnDied", "MessagePawnShattered", "MessagePawnTookDamage", "MessageAISpawned",
                                          "MessagePawnAquiredState", "MessageReactiveActorAcquiredState", "MessageGathererExitedVent"};
    for (const char* m : kActs) if (!strcmp(message, m)) return Cause::kAct;
    for (const char* m : kEvents) if (!strcmp(message, m)) return Cause::kEvent;
    return Cause::kPlace;
}

// One start, and what set it off: "RA=ButtonLift02\n".
struct Start { uint64_t id; std::string why; };

// A burning beehive says it is damaged on every frame, and every hive for itself: a script
// that answers each time was started 200 times a second, and the game crashed. Often enough
// for one swarm after another, and no more.
class Throttle {
public:
    static bool Wild(const char* label) { return !_strnicmp(label, "DamagedHive", 11); }
    bool May(uint64_t script, uint64_t now)
    {
        uint64_t& at = at_[script];
        if (at && now - at < 250) return false;
        at = now;
        return true;
    }
    void Forget() { at_.clear(); }

private:
    std::map<uint64_t, uint64_t> at_;
};

class StoryBook {
public:
    // A script is starting here by itself. False: it has already run here for
    // the friend, so it must not run again.
    bool Starts(uint64_t id, uint64_t now, Cause cause = Cause::kPlace)
    {
        Item& s = items_[id];
        if (Take(s.owed, now)) return false;
        if (s.alone.size() < 50) s.alone.push_back(now + (cause == Cause::kAct ? kSameAct : kCrossing));
        return true;
    }
    // To be told to the friend, once it is known what set it off.
    void Tell(uint64_t id, const std::string& why = "") { if (out_.size() < 400) out_.push_back({id, why}); }
    // It started in the friend's game, and here by itself at about the same time.
    // To be asked as soon as the word is here: a script that takes long would let the
    // time run out, and then run once more. The Little Sister's death did, ten seconds
    // late, and struck the next one off.
    bool Crossed(uint64_t id, uint64_t now)
    {
        auto it = items_.find(id);
        return it != items_.end() && Take(it->second.alone, now);
    }
    // It started in the friend's game. True: start it here too.
    bool Heard(uint64_t id, uint64_t now, Cause cause = Cause::kPlace)
    {
        Item& s = items_[id];
        if (Take(s.alone, now)) return false;  // both set it off at about the same time
        if (cause == Cause::kPlace) s.owed.clear();
        if (s.owed.size() < 50) s.owed.push_back(cause == Cause::kPlace ? UINT64_MAX : now + (cause == Cause::kAct ? kSameAct : kLate));
        return true;
    }
    void Owe(uint64_t id) { items_[id].owed.assign(1, UINT64_MAX); }  // the player's own is still to come, and is not to count
    void CouldNot(uint64_t id) { items_[id].owed.clear(); }
    // What the friend's game has not been told. Kept while there is no friend:
    // whoever joins gets what happened after their copy of the world was made.
    std::vector<Start> TakeNews(size_t most)
    {
        size_t n = out_.size() < most ? out_.size() : most;
        std::vector<Start> news(out_.begin(), out_.begin() + n);
        out_.erase(out_.begin(), out_.begin() + n);
        return news;
    }
    void Unsent(const std::vector<Start>& news) { out_.insert(out_.begin(), news.begin(), news.end()); }  // to go first next time
    void Forget() { items_.clear(); out_.clear(); }

private:
    static constexpr uint64_t kCrossing = 10000, kSameAct = 2000, kLate = 30000;
    struct Item { std::deque<uint64_t> owed, alone; };  // each until when
    static bool Take(std::deque<uint64_t>& from, uint64_t now)
    {
        while (!from.empty() && from.front() <= now) from.pop_front();
        if (from.empty()) return false;
        from.pop_front();
        return true;
    }
    std::map<uint64_t, Item> items_;
    std::vector<Start> out_;
};

inline void Pack(std::vector<uint8_t>& note, const Start& s)
{
    const uint8_t n = static_cast<uint8_t>(s.why.size() > 250 ? 0 : s.why.size());
    note.insert(note.end(), reinterpret_cast<const uint8_t*>(&s.id), reinterpret_cast<const uint8_t*>(&s.id) + 8);
    note.push_back(n);
    note.insert(note.end(), s.why.begin(), s.why.begin() + n);
}
inline bool Unpack(const std::vector<uint8_t>& note, size_t& at, Start& s)
{
    if (at + 9 > note.size() || at + 9 + note[at + 8] > note.size()) return false;
    memcpy(&s.id, &note[at], 8);
    s.why.assign(note.begin() + at + 9, note.begin() + at + 9 + note[at + 8]);
    at += 9 + note[at + 8];
    return true;
}
// What a start says about one thing, or null-like empty.
inline std::string Answer(const std::string& why, const std::string& what)
{
    for (size_t at = 0; at < why.size();) {
        size_t end = why.find('\n', at);
        if (end == std::string::npos) end = why.size();
        if (end - at > what.size() && why[at + what.size()] == '=' && !_strnicmp(why.c_str() + at, what.c_str(), what.size()))
            return why.substr(at + what.size() + 1, end - at - what.size() - 1);
        at = end + 1;
    }
    return "";
}

// Dice that fall the same in both games: the same roll of the same die.
class Dice {
public:
    void Mine(uint64_t seed) { mine_ = seed; }
    uint64_t Mine() const { return mine_; }
    void Theirs(uint64_t seed) { if (theirs_ != seed) theirs_ = seed, Again(); }
    void Again() { rolls_.clear(); }
    bool Ready() const { return mine_ && theirs_; }
    float Roll(uint64_t die)  // 0 up to 1
    {
        uint64_t x = (mine_ ^ theirs_) + die + 0x9E3779B97F4A7C15ull * ++rolls_[die];
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        return static_cast<float>((x ^ (x >> 31)) >> 40) / 16777216.0f;
    }
private:
    uint64_t mine_ = 0, theirs_ = 0;
    std::map<uint64_t, uint32_t> rolls_;
};

// Things the story asks for. Whatever one player has, counts for both.
struct StoryItem { const char* cls; bool one; };  // one: there is only one of it, and the level asks for exactly that
static const StoryItem kStoryItems[] = {
    {"SteinmanQuarantineKey", true}, {"LangfordRose", true}, {"MiraclePlantRestorative", true}, {"EMPBomb", true},
    {"ChlorophyllSolutionComponent", false}, {"EnzymeSampleComponent", false}, {"DistilledWaterComponent", false},
    {"R-_34", false}, {"Nitroglycerin", false}, {"IonicGelCan", false}, {"GathererPheremoneSample", false}};
constexpr int kStoryItemCount = sizeof kStoryItems / sizeof *kStoryItems;
inline int StoryItemOf(const char* cls)
{
    for (int i = 0; i < kStoryItemCount; ++i) if (!_stricmp(cls, kStoryItems[i].cls)) return i;
    return -1;
}

class Pockets {
public:
    // The friend's count goes down a little late: they hand something over in
    // the same moment the level asks whether anyone has it.
    void Theirs(int item, int count, uint64_t now)
    {
        Item& s = items_[item];
        if (count < s.now) s.before = s.now > s.before || now >= s.until ? s.now : s.before, s.until = now + 10000;
        s.now = count;
    }
    int Both(int item, int mine, uint64_t now) const
    {
        const Item& s = items_[item];
        int theirs = now < s.until && s.before > s.now ? s.before : s.now, n = mine > theirs ? mine : theirs;
        return kStoryItems[item].one && n > 1 ? 1 : n;
    }
    void Forget() { for (Item& s : items_) s = Item(); }
private:
    struct Item { int now = 0, before = 0; uint64_t until = 0; };
    Item items_[kStoryItemCount];
};
