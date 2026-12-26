// Two games running the same scripts, without a game.
#include "../src/story.h"
#include <cstdio>

static int failures = 0;
static void Check(bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; }

struct Side { StoryBook book; std::map<uint64_t, int> runs; };
static void Set(Side& s, uint64_t id, uint64_t now) { if (s.book.Starts(id, now)) ++s.runs[id]; }
static void Pass(Side& from, Side& to, uint64_t now)
{
    for (uint64_t id : from.book.TakeNews(100)) if (to.book.Heard(id, now)) ++to.runs[id];
}

int main()
{
    Side a, b;
    Set(a, 1, 1000); Pass(a, b, 1050); Pass(b, a, 1050);
    Check(a.runs[1] == 1 && b.runs[1] == 1, "one player sets it off, it runs for both");
    Set(b, 1, 90000); Pass(b, a, 90050);
    Check(a.runs[1] == 1 && b.runs[1] == 1, "the other walks there later, it does not run again");
    Set(a, 2, 1000); Set(b, 2, 1020); Pass(a, b, 1050); Pass(b, a, 1050);
    Check(a.runs[2] == 1 && b.runs[2] == 1, "both games start it by themselves");
    Set(a, 2, 60000); Pass(a, b, 60050); Pass(b, a, 60050);
    Check(a.runs[2] == 2 && b.runs[2] == 2, "one that repeats runs again for both");
    Set(b, 3, 1000); Pass(b, a, 1400); Set(a, 3, 1500); Pass(a, b, 1600);
    Check(a.runs[3] == 1 && b.runs[3] == 1, "a slow start here is not a second run");
    Side c;
    Set(a, 4, 1000); Set(a, 5, 1001);
    Pass(a, c, 30000);
    Check(c.runs[4] == 1 && c.runs[5] == 1, "a joining friend catches up");
    Set(a, 6, 1); a.book.Forget(); Pass(a, c, 5);
    Check(c.runs[6] == 0, "nothing from before their copy of the world");
    if (c.book.Heard(7, 1)) c.book.CouldNot(7);
    Set(c, 7, 50);
    Check(c.runs[7] == 1, "one that could not be started here still can be");
    Set(a, 8, 60); Set(a, 9, 61);
    auto lost = a.book.TakeNews(100);
    Set(a, 10, 62);
    a.book.Unsent(lost);
    auto again = a.book.TakeNews(100);
    Check(again.size() == 3 && again[0] == 8 && again[2] == 10, "what could not be sent goes again, in order");
    printf("%d failures\n", failures);
    return failures != 0;
}
