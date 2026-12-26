#pragma once
// Which of the level's scripts to start here because they started in the
// friend's game. Both games run the same level from the same save, so most
// scripts start in both by themselves (an enemy dies, a level begins). The ones
// that do not are those one player sets off alone, by walking somewhere or
// using something. Each script should run once for both.
#include <cstdint>
#include <map>
#include <vector>

class StoryBook {
public:
    // A script is starting here by itself. False: it has already run here for
    // the friend, so it must not run again.
    bool Starts(uint64_t id, uint64_t now)
    {
        Item& s = items_[id];
        if (s.owed) {
            s.owed = false;
            return false;
        }
        s.alone = now + kCrossing;
        if (out_.size() < 400) out_.push_back(id);
        return true;
    }
    // It started in the friend's game. True: start it here too.
    bool Heard(uint64_t id, uint64_t now)
    {
        Item& s = items_[id];
        if (now < s.alone) {     // both set it off at about the same time
            s.alone = 0;
            return false;
        }
        s.owed = true;
        return true;
    }
    void CouldNot(uint64_t id) { items_[id].owed = false; }
    // What the friend's game has not been told. Kept while there is no friend:
    // whoever joins gets what happened after their copy of the world was made.
    std::vector<uint64_t> TakeNews(size_t most)
    {
        size_t n = out_.size() < most ? out_.size() : most;
        std::vector<uint64_t> news(out_.begin(), out_.begin() + n);
        out_.erase(out_.begin(), out_.begin() + n);
        return news;
    }
    void Unsent(const std::vector<uint64_t>& news) { out_.insert(out_.begin(), news.begin(), news.end()); }  // to go first next time
    void Forget() { items_.clear(); out_.clear(); }

private:
    static constexpr uint64_t kCrossing = 10000;
    struct Item { bool owed = false; uint64_t alone = 0; };
    std::map<uint64_t, Item> items_;
    std::vector<uint64_t> out_;
};
