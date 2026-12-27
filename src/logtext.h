#pragma once
// People post the log when they report a bug, so it says "friend" for a friend's name and
// leaves out the name of the Windows account.
#include <cctype>
#include <cstring>
#include <string>
#include <vector>

class LogNames {
public:
    void Friend(const std::string& name)
    {
        if (name.empty()) return;
        for (auto& f : friends_) if (f == name) return;
        friends_.push_back(name);
    }
    void Home(const std::string& folder) { home_ = folder; }  // C:\Users\somebody

    std::string Clean(std::string line) const
    {
        if (home_.size() > 3) Swap(line, home_, "%USERPROFILE%", false);
        for (auto& f : friends_) Swap(line, f, "friend", true);
        return line;
    }

private:
    static bool InWord(char c) { return static_cast<unsigned char>(c) > 127 || isalnum(static_cast<unsigned char>(c)); }
    static void Swap(std::string& line, const std::string& what, const char* with, bool exact)
    {
        for (size_t at = 0; at + what.size() <= line.size();) {
            const char* here = line.c_str() + at;
            const size_t end = at + what.size();
            // Only the whole word: somebody may be called "a".
            if ((exact ? strncmp(here, what.c_str(), what.size()) : _strnicmp(here, what.c_str(), what.size())) == 0 &&
                (!at || !InWord(line[at - 1]) || !InWord(what.front())) && (end == line.size() || !InWord(line[end]) || !InWord(what.back()))) {
                line.replace(at, what.size(), with);
                at += strlen(with);
            } else ++at;
        }
    }
    std::vector<std::string> friends_;
    std::string home_;
};
