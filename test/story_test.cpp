// Two games running the same scripts, without a game.
#include "../src/story.h"
#include "../src/travel.h"
#include <cstdio>

static int failures = 0;
static void Check(bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; }

struct Side { StoryBook book; std::map<uint64_t, int> runs; };
static Cause g_cause = Cause::kPlace;
static void Set(Side& s, uint64_t id, uint64_t now) { if (s.book.Starts(id, now, g_cause)) ++s.runs[id], s.book.Tell(id); }
static void Pass(Side& from, Side& to, uint64_t now)
{
    for (const Start& n : from.book.TakeNews(100)) if (to.book.Heard(n.id, now, g_cause)) ++to.runs[n.id];
}

int main()
{
    Throttle hives;
    int started = 0;
    for (uint64_t t = 1000; t < 7000; t += 5) started += hives.May(1, t);
    Check(started == 24 && hives.May(2, 6999) && Throttle::Wild("DamagedHive_13") && Throttle::Wild("damagedhive") && !Throttle::Wild("gotEnzyme"),
          "hives that burn for six seconds start their script 24 times, not 1200");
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
    Check(again.size() == 3 && again[0].id == 8 && again[2].id == 10, "what could not be sent goes again, in order");

    // The Little Sister dies in both games; what follows takes ten seconds and the
    // friend's word waits for it. She is called again at once.
    {
        Side d, e;
        const bool one = d.book.Starts(1, 1000, Cause::kEvent), two = e.book.Starts(1, 1040, Cause::kEvent);
        Check(one && two && d.book.Crossed(1, 1050) && e.book.Crossed(1, 1060), "a death both games saw is one death, however long its script takes");
        Check(!d.book.Crossed(1, 1070) && !d.book.Crossed(99, 1070), "and is counted off once");
        Check(d.book.Starts(1, 20000, Cause::kEvent) && !e.book.Crossed(1, 20050) && e.book.Heard(1, 20050, Cause::kEvent), "the next death runs for both");
    }

    // A lift button, used in turn. It used to swallow the other player's next press.
    g_cause = Cause::kAct;
    Side p, q;
    Set(p, 1, 1000); Pass(p, q, 1050);
    Set(q, 1, 6000); Pass(q, p, 6050);
    Set(q, 1, 12000); Pass(q, p, 12050);
    Check(p.runs[1] == 3 && q.runs[1] == 3, "a button works every time, whoever presses it");
    Set(p, 2, 1000); Pass(p, q, 1050); Set(q, 2, 1100); Pass(q, p, 1150);
    Check(p.runs[2] == 1 && q.runs[2] == 1, "glass broken by one, and so in both, counts once");
    Set(p, 3, 1000); Set(q, 3, 1100); Pass(p, q, 1150); Pass(q, p, 1150);
    Check(p.runs[3] == 1 && q.runs[3] == 1, "also when the other game broke it first");
    // Two enemies fall at once; a siege counts them.
    g_cause = Cause::kEvent;
    Set(p, 4, 1000); Set(p, 4, 1010); Set(q, 4, 1020); Set(q, 4, 1030); Pass(p, q, 1050); Pass(q, p, 1050);
    Check(p.runs[4] == 2 && q.runs[4] == 2, "two at once are two in both games");
    Set(p, 5, 1000); Set(p, 5, 1010); Pass(p, q, 1050); Set(q, 5, 1200); Set(q, 5, 1210); Pass(q, p, 1250);
    Check(p.runs[5] == 2 && q.runs[5] == 2, "also when one game is behind");

    std::vector<uint8_t> note(1, 'S');
    Pack(note, {7, "RA=ButtonLift02\nReason=Used\n"}); Pack(note, {8, ""});
    size_t at = 1; Start one, two, three;
    Check(Unpack(note, at, one) && Unpack(note, at, two) && !Unpack(note, at, three) && one.id == 7 && two.id == 8, "starts arrive as sent");
    Check(Answer(one.why, "RA") == "ButtonLift02" && Answer(one.why, "reason") == "Used" && Answer(one.why, "R").empty() && Answer(two.why, "RA").empty(), "with what set them off");
    note.resize(14); at = 1;
    Check(!Unpack(note, at, three), "half a note is not read");

    Dice x, y;
    x.Mine(11); y.Mine(22); x.Theirs(22); y.Theirs(11);
    bool same = true, spread = false; float sum = 0;
    for (int i = 0; i < 1000; ++i) { float v = x.Roll(5); same &= v == y.Roll(5) && v >= 0 && v < 1; sum += v; spread |= v > 0.9f; }
    Check(same && spread && sum > 450 && sum < 550, "dice fall the same in both games, and are still dice");
    Check(x.Roll(5) != x.Roll(6), "each die on its own");

    Pockets pockets;
    const int key = StoryItemOf("SteinmanQuarantineKey"), wire = StoryItemOf("R-_34");
    Check(pockets.Both(key, 0, 1) == 0 && StoryItemOf("Pistol_Bullet") < 0, "nobody has the key");
    pockets.Theirs(key, 1, 1000);
    Check(pockets.Both(key, 0, 1001) == 1 && pockets.Both(key, 1, 1001) == 1, "the friend's key counts, and two are one");
    pockets.Theirs(key, 0, 5000);
    Check(pockets.Both(key, 0, 5100) == 1 && pockets.Both(key, 0, 16000) == 0, "handed over: counts a moment longer");
    pockets.Theirs(wire, 3, 1000);
    Check(pockets.Both(wire, 1, 1001) == 3, "wire: whoever has more");
    Check(TravelMap("2-Fisheries#FromSubBayPS?quiet?TRAVEL") == "2-Fisheries" && TravelMap("1-medical") == "1-medical", "a way to another level is understood");
    Check(TravelMap("").empty() && TravelMap("?Restart").empty() && TravelMap("127.0.0.1/x").empty() && TravelMap("9-Else").empty() &&
          TravelMap("2-Fish eries").empty() && TravelMap("..\\1-Medical").empty() && TravelMap("1-Medical#" + std::string(200, 'a')).empty(), "anything else is not");
    Check(TravelIsIn("1-Medical", "1-medical.ShockPlayer") && !TravelIsIn("1-Medical", "1-MedicalTwo.X") && !TravelIsIn("", "x") && !TravelIsIn("2-Fisheries", ""), "whether that is where somebody is");
    Check(!strcmp(TravelPlace("4-recreation"), "Fort Frolic") && !strcmp(TravelPlace("7-BossFight"), "the next level"), "its name for the player");
    // Fontaine's level on December 27: 104 s until the copy was there, then loading, then the key screen.
    auto left = [](uint64_t copy, uint64_t loads, uint64_t menu, bool stuck) {
        ArrivalWait w;
        for (uint64_t t = 1000; ; t += 100) {
            const uint64_t in = t - 1000;
            const bool here = in >= copy + loads;
            const int step = stuck ? 5 : in < copy ? static_cast<int>(in * 100 / copy) : here ? 300 : 200;
            if (w.Over(t, 1000, here, step)) return in;
            if (in >= copy + loads + menu) return static_cast<uint64_t>(0);   // both play
        }
    };
    Check(!left(104000, 9000, 25000, false) && !left(300000, 60000, 25000, false), "the first one in waits as long as the other's level is still coming");
    Check(left(104000, 9000, 1000000, false) == 143100, "and half a minute more for somebody who sits in a menu there");
    Check(left(1000000, 0, 0, true) == 90100 && left(4000000, 0, 0, false) == 600100, "but not for somebody who is stuck, and never for good");
    printf("%d failures\n", failures);
    return failures != 0;
}
