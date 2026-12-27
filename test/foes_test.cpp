// Two games sharing enemies over a lossy line, without a game.
#include "../src/foes.h"
#include "../src/carry.h"
#include "../src/things.h"
#include <cstdio>
#include <cstdlib>

static int failures = 0;
static void Check(bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; }

struct Side {
    FoeBook book;
    std::vector<Foe> foes;
    float me[3];
    int kills = 0, angers = 0, hacks = 0, states = 0, turns = 0;
    bool listens = true;
    explicit Side(bool host, float x) : book(host), me{x, 0, 0} {}
    void Frame(const float* kin, uint64_t now)
    {
        for (Foe& f : foes) {
            FoeOrder o = book.Step(f, me, kin, now, 0.016f);
            if (o.kill) f.health = 0, ++kills;
            else if (o.health >= 0) f.health = o.health;
            if (o.hack) { ++hacks; if (listens) f.hacked = true, f.off = false; }
            if (o.turn) f.off = !f.off, ++turns;
            if (o.anger) f.angry = true, ++angers;
            if (o.states) f.states |= o.states, ++states;
            if (o.move) memcpy(f.at, o.to, sizeof f.at), f.yaw = o.yaw;
        }
    }
};

static Foe Make(uint64_t id, float x, float health, bool angry = true, bool fixed = false)
{
    Foe f;
    f.id = id; f.at[0] = x; f.health = health; f.angry = angry; f.fixed = fixed;
    return f;
}

int main()
{
    Side h(true, 0), g(false, 5000);
    h.foes = {Make(1, 1000, 100), Make(2, 4500, 100), Make(3, 2400, 300, true, true), Make(4, 100, 50, false)};
    h.foes[3].acting = true;
    g.foes = h.foes;
    uint64_t now = 1000;
    bool lossy = false, cut = false;
    auto run = [&](int frames) {
        for (int i = 0; i < frames; ++i, now += 16) {
            h.Frame(g.me, now);
            g.Frame(h.me, now);
            if (i % 6 || cut) continue;
            auto lost = [&] { return lossy && rand() % 2; };
            for (auto& r : h.book.Reports(h.foes)) if (!lost()) g.book.Take(r, now);
            for (auto& r : g.book.Reports(g.foes)) if (!lost()) h.book.Take(r, now);
            for (auto& u : g.book.Hurts()) if (!lost()) h.book.TakeHurt(u);
            if (!lost()) g.book.HurtsArrived(h.book.HurtsTaken());
        }
    };
    run(60);
    Check(h.book.PlacedByFriend(2) && !h.book.PlacedByFriend(1), "the nearer player's game places an enemy");
    Check(!g.book.PlacedByFriend(2) && g.book.PlacedByFriend(1), "and both games agree whose it is");
    g.foes[1].at[1] = 300;
    run(120);
    Check(std::fabs(h.foes[1].at[1] - 300) < 60, "the other game follows it");
    h.foes[0].at[1] = 200;
    run(120);
    Check(std::fabs(g.foes[0].at[1] - 200) < 60 && g.foes[1].at[1] == 300, "both ways, without pulling its own");
    g.foes[2].at[1] = 500;
    run(60);
    Check(h.foes[2].at[1] == 0, "turrets stay where they are bolted");
    h.foes[3].at[1] = 400;
    run(60);
    Check(g.foes[3].at[1] == 0, "an enemy in a scene is left to the scene");

    lossy = true;
    g.foes[1].health -= 30;
    run(200);
    Check(h.foes[1].health == 70 && g.foes[1].health == 70, "the friend's damage counts once, even on a bad line");
    h.foes[1].health -= 20;
    run(200);
    Check(g.foes[1].health == 50, "and the host's shows for the friend");
    h.foes[1].health -= 5; g.foes[1].health -= 5;
    run(200);
    Check(h.foes[1].health == 40 && g.foes[1].health == 40, "both at once add up");
    h.foes[1].health += 25;
    run(200);
    Check(g.foes[1].health == 65, "healing shows too");
    h.foes[0].health -= 10;  // host attacks one
    g.foes[0].health -= 10;
    run(10);
    run(120);
    Check(h.book.PlacedByFriend(0) == false, "an unknown enemy belongs to the host");
    g.foes[1].health = 0;
    run(200);
    Check(h.foes[1].health == 0 && h.kills == 1, "the friend's kill counts for the host, once");
    h.foes[0].health = 0;
    h.foes.erase(h.foes.begin());  // the game drops its dead from the list
    run(5);
    Check(g.foes[0].health > 0, "a vanished enemy alone is not a death");
    Side h2(true, 0), k(false, 300);
    h2.foes = {Make(9, 100, 80), Make(8, 100, 0), Make(7, 90, 60)};
    k.foes = {Make(9, 100, 80), Make(8, 100, 0), Make(7, 90, 60)};
    auto pump = [&](int frames) {
        for (int i = 0; i < frames; ++i, now += 16) {
            h2.Frame(k.me, now); k.Frame(h2.me, now);
            for (auto& r : h2.book.Reports(h2.foes)) k.book.Take(r, now);
            for (auto& r : k.book.Reports(k.foes)) h2.book.Take(r, now);
            for (auto& u : k.book.Hurts()) h2.book.TakeHurt(u);
            k.book.HurtsArrived(h2.book.HurtsTaken());
        }
    };
    pump(20);
    h2.foes[0].health = 0;
    h2.Frame(k.me, now);
    h2.foes.erase(h2.foes.begin());
    pump(20);
    Check(k.foes[0].health == 0 && k.kills == 1, "the host's kill reaches the friend after the body is gone");
    Check(k.kills == 1 && h2.kills == 0, "enemies that were dead already stay out of it");
    k.foes[2].health -= 15;
    pump(1);
    pump(120);
    Check(h2.book.PlacedByFriend(7), "whoever hurts it has its attention");
    FoeReport bad = {7, {NAN, 0, 0}, 0, 10, 0};
    h2.book.Take(bad, now);
    h2.book.TakeHurt({99, 7, 5, 0});
    pump(3);
    Check(h2.foes[1].health == 45 && h2.foes[1].at[0] == 90, "nonsense from the line is ignored");
    {   // calm ones: a scene is left alone, a stray is brought back
        Side a(true, 0), b(false, 5000);
        a.foes = {Make(9, 100, 100, false), Make(10, 200, 100, false), Make(11, 100, 100, false), Make(12, 100, 100, false)};
        b.foes = {Make(9, 250, 100, false), Make(10, 900, 100, false), Make(11, 250, 100, false), Make(12, 100, 100, false)};
        for (Side* s : {&a, &b}) for (int n : {0, 1, 3}) s->foes[n].acting = true;
        a.foes[3].health = 0;  // dies in the scene there
        b.book.Step(b.foes[3], b.me, a.me, 1, 0);
        uint64_t t = 1000;
        float early = 0;
        for (int i = 0; i < 60 * 8; ++i, t += 16) {
            a.Frame(b.me, t), b.Frame(a.me, t);
            for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
            if (i == 120) early = b.foes[1].at[0];
        }
        Check(b.foes[0].at[0] == 250, "a calm one close by is left to its scene");
        Check(early == 900, "one that is apart is given time");
        Check(b.foes[1].at[0] < 300, "one that stays apart is brought back");
        Check(b.foes[2].at[0] < 140, "a calm one in no scene is kept in the same place");
        Check(b.foes[3].health > 0, "one who dies in a scene is left to die in this game's scene");
        for (int i = 0; i < 60 * 16; ++i, t += 16) {
            a.Frame(b.me, t), b.Frame(a.me, t);
            for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
        }
        Check(b.foes[3].health == 0, "but not for ever");
    }
    {   // the same enemy under another number, and one that is not here at all
        const uint64_t thug = 0x1234567890ABCDEFull, other = 0xFEDCBA0987654321ull;
        Check(SameKindOfFoe(thug + 7 * kFoeStep, thug + 19 * kFoeStep) && SameKindOfFoe(thug, thug + 300 * kFoeStep), "numbers apart, the same kind");
        Check(!SameKindOfFoe(thug + 7 * kFoeStep, other + 7 * kFoeStep), "another kind");
        Side a(true, 0), b(false, 100);
        a.foes = {Make(1, 100, 100, false), Make(thug + 7 * kFoeStep, 500, 100, false)};
        b.foes = {Make(1, 100, 100, false), Make(thug + 9 * kFoeStep, 800, 100, false)};
        uint64_t t = 1000;
        for (int i = 0; i < 200; ++i, t += 16) {
            a.Frame(b.me, t), b.Frame(a.me, t);
            for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
        }
        auto gone = b.book.Missing(t, 700);
        Check(gone.size() == 1 && gone[0].id == thug + 7 * kFoeStep && b.book.OnlyHere(b.foes[1], t, 700) && !b.book.OnlyHere(b.foes[0], t, 700),
              "both sides of a wrong pair are found");
        b.book.Forget(b.foes[1].id), b.foes[1].id = gone[0].id;
        for (int i = 0; i < 400; ++i, t += 16) {
            a.Frame(b.me, t), b.Frame(a.me, t);
            for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
        }
        Check(b.book.Missing(t, 700).empty() && b.foes[1].at[0] < 540, "and once matched it stands where it should");
    }
    {   // a friend's shock on an enemy the host's game places
        Side a(true, 0), b(false, 5000);
        a.foes = b.foes = {Make(45, 100, 100)};
        uint64_t t = 1000;
        auto go = [&](int n) { for (int i = 0; i < n; ++i, t += 16) { a.Frame(b.me, t), b.Frame(a.me, t);
            if (i % 6) continue;
            for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
            for (auto& r : b.book.Reports(b.foes)) a.book.Take(r, t); } };
        go(60);
        b.foes[0].states = 8;
        go(20);
        Check(a.foes[0].states == 8 && a.states == 1, "the friend shocks an enemy the host's game places");
        a.foes[0].states = b.foes[0].states = 0;
        go(120);
        b.foes[0].states = 8;
        go(20);
        Check(a.foes[0].states == 8 && a.states == 2, "and again later");
    }
    {   // a Big Daddy made to follow
        Side a(true, 0), b(false, 5000);
        a.foes = b.foes = {Make(46, 100, 100)};
        uint64_t t = 1000;
        auto go = [&](int n) { for (int i = 0; i < n; ++i, t += 16) { a.Frame(b.me, t), b.Frame(a.me, t);
            for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
            for (auto& r : b.book.Reports(b.foes)) a.book.Take(r, t); } };
        go(60);
        b.foes[0].hacked = true;
        go(60);
        Check(a.foes[0].hacked && a.book.StillTheirs(a.foes[0], t) && !b.book.StillTheirs(b.foes[0], t), "he follows in both games while he does in the friend's");
        b.foes[0].hacked = false;
        go(60);
        Check(!a.book.StillTheirs(a.foes[0], t), "and it runs out here when it is over there");
    }
    {   // switched off and on
        Side a(true, 0), b(false, 300);
        a.foes = b.foes = {Make(50, 100, 100)};
        a.foes[0].off = b.foes[0].off = true;
        uint64_t t = 1000;
        auto go = [&](int n) { for (int i = 0; i < n; ++i, t += 16) { a.Frame(b.me, t), b.Frame(a.me, t);
            if (i % 6) continue;
            auto ra = a.book.Reports(a.foes), rb = b.book.Reports(b.foes);
            for (auto& r : ra) b.book.Take(r, t);
            for (auto& r : rb) a.book.Take(r, t); } };
        go(60);
        a.foes[0].hacked = true, a.foes[0].off = false;
        go(300);
        Check(b.foes[0].hacked && !b.foes[0].off && !a.foes[0].off && !a.turns && !b.turns, "a hacked bot starts switched on in both games");
        b.foes[0].off = true;
        go(120);
        Check(a.foes[0].off && b.foes[0].off && a.turns == 1 && !b.turns, "the friend switches the host's bot off, in both games");
        a.foes[0].off = false;
        go(120);
        Check(!b.foes[0].off && !a.foes[0].off && b.turns == 1 && a.turns == 1, "and the host switches it on again");
        a.foes[0].off = true;
        go(120);
        b.foes[0].off = false;
        go(120);
        b.foes[0].at[1] = 400;
        go(120);
        Check(!a.foes[0].off && std::fabs(a.foes[0].at[1] - 400) < 20, "switched on by the friend, it flies with the friend");
        Check(b.book.ShotsCount(b.foes[0], b.me, a.me) && !a.book.ShotsCount(a.foes[0], a.me, b.me), "and its shots count in the friend's game only");
        Foe turret = Make(51, 200, 100, true, true);
        turret.hacked = true;
        Check(b.book.ShotsCount(turret, b.me, a.me) && !a.book.ShotsCount(turret, a.me, b.me) && a.book.ShotsCount(turret, a.me, nullptr),
              "a turret's where the nearer player is, and always for one who is alone");
        a.foes[0].off = b.foes[0].off = true;
        go(200);
        Check(a.foes[0].off && b.foes[0].off, "switched off by both at once, it stays off");
        for (int i = 0; i < 6; ++i) { (i % 2 ? a : b).foes[0].off = !a.foes[0].off; go(120); }
        Check(a.foes[0].off == b.foes[0].off && a.foes[0].off, "switched over and over by turns, both agree");
    }
    {   // loose things
        Resting a, b;
        float at[3] = {}, there[3] = {300, 0, 0}, other[3] = {0, 300, 0};
        uint64_t t = 1000;
        a.Step(at, t), b.Step(at, t);
        int told = 0;
        for (int i = 1; i <= 30; ++i) { at[0] = 10.0f * i; t += 100; told += a.Step(at, t); }
        Check(!told, "nothing is said while it still flies");
        for (int i = 0; i < 20; ++i) t += 100, told += a.Step(at, t);
        Check(told == 1, "where it comes to rest is said once");
        Check(b.Take(at, t, false), "and it is put there in the other game");
        told = 0;
        for (int i = 0; i < 20; ++i) t += 100, told += b.Step(there, t);
        Check(!told, "which does not say it back");
        Check(!a.Take(other, t - 1500, true) && b.Take(other, t, false), "moved in both games, the host's place counts");
        Resting c;
        for (int i = 0; i < 100; ++i) at[0] = 300.0f + i % 2, t += 100, told += c.Step(at, t);
        Check(!told, "one that only trembles stays quiet");
    }
    {   // conditions
        Side a(true, 0), b(false, 5000);
        a.foes = b.foes = {Make(40, 100, 100), Make(41, 4900, 100)};
        uint64_t t = 1000;
        auto go = [&](int n) { for (int i = 0; i < n; ++i, t += 16) { a.Frame(b.me, t), b.Frame(a.me, t);
            for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
            for (auto& r : b.book.Reports(b.foes)) a.book.Take(r, t); } };
        go(20);
        a.foes[0].states = 2;
        b.foes[1].states = 8;
        go(20);
        Check(b.foes[0].states == 2 && a.foes[1].states == 8 && a.states == 1 && b.states == 1, "frozen or shocked in one game, so in the other, whoever did it");
        a.foes[0].states = 0;
        go(20);
        Check(a.foes[0].states == 0 && a.states == 1, "passed in one game first, it does not come back");
        b.foes[0].states = 0;
        go(20);
        a.foes[0].states = 2;
        go(20);
        Check(b.foes[0].states == 2 && b.states == 2, "frozen again, it counts again");
    }
    {   // hacking
        Side a(true, 0), b(false, 5000);
        a.foes = {Make(9, 100, 100, true, true), Make(10, 200, 100), Make(11, 300, 100, true, true)};
        b.foes = a.foes;
        uint64_t t = 1000;
        auto go = [&](int n) { for (int i = 0; i < n; ++i, t += 16) { a.Frame(b.me, t), b.Frame(a.me, t);
            for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
            for (auto& r : b.book.Reports(b.foes)) a.book.Take(r, t); } };
        go(30);
        b.foes[0].hacked = true;  // placed by the host, hacked by the friend
        a.foes[1].hacked = true;
        go(60);
        Check(a.foes[0].hacked && b.foes[1].hacked && a.hacks == 1 && b.hacks == 1, "a hack counts for both, whoever did it");
        Check(!a.foes[2].hacked && !b.foes[2].hacked, "and only for that machine");
        b.foes[1].at[1] = 900;
        go(600);
        Check(std::fabs(b.foes[1].at[1]) < 1 && a.foes[1].at[1] == 0, "a bot is where the one who hacked it has it");
        a.foes[1].at[1] = 500;
        go(60);
        Check(std::fabs(b.foes[1].at[1] - 500) < 5 && a.foes[1].at[1] == 500, "and goes along when it moves");
        Check(b.book.FriendsBot(b.foes[1]) && !a.book.FriendsBot(a.foes[1]) && !b.book.FriendsBot(b.foes[0]), "it is the friend's in the other game");
        {
            Side c(true, 0), d(false, 5000);
            c.foes = {Make(20, 100, 100), Make(21, 200, 100)};
            c.foes[1].hacked = true;  // before the friend came
            d.foes = c.foes;
            uint64_t u = 1000;
            auto on = [&](int n) { for (int i = 0; i < n; ++i, u += 16) { c.Frame(d.me, u), d.Frame(c.me, u);
                for (auto& r : c.book.Reports(c.foes)) d.book.Take(r, u);
                for (auto& r : d.book.Reports(d.foes)) c.book.Take(r, u); } };
            on(30);
            d.foes[0].hacked = true;  // the friend's
            on(30);
            d.foes[0].at[1] = 300, d.foes[1].at[1] = 700;
            on(90);
            Check(std::fabs(c.foes[0].at[1] - 300) < 5 && d.foes[0].at[1] == 300, "a friend's bot flies with the friend in the host's game");
            Check(std::fabs(d.foes[1].at[1]) < 5 && c.foes[1].at[1] == 0, "one from before the visit stays the host's");
            Side e(true, 0), kin(false, 5000);
            e.foes = kin.foes = {Make(30, 100, 100)};
            for (int i = 0; i < 200; ++i, u += 16) {
                if (i == 20) e.foes[0].hacked = kin.foes[0].hacked = true, kin.foes[0].at[1] = 400;
                e.Frame(kin.me, u), kin.Frame(e.me, u);
                for (auto& r : e.book.Reports(e.foes)) kin.book.Take(r, u);
                for (auto& r : kin.book.Reports(kin.foes)) e.book.Take(r, u);
            }
            Check(std::fabs(e.foes[0].at[1] - kin.foes[0].at[1]) < 5, "hacked by both at once, it is still one bot");
        }
        a.foes[0].hacked = false;
        go(300);
        Check(!a.foes[0].hacked && a.hacks == 1, "a script that undoes a hack is not fought");
        b.foes[0].hacked = false;
        go(200);
        b.foes[0].hacked = true;
        go(100);
        Check(a.foes[0].hacked, "undone in both and hacked again, it counts again");
        b.listens = false; a.foes[2].hacked = true;
        go(1200);
        Check(b.hacks == 6, "one that does not listen is asked a few times only");
    }
    {
        AlarmBook a, b;
        a.Step(false, 0), b.Step(false, 0);
        a.Step(true, 60);
        AlarmBook::Do n = a.TakeNews();
        Check(n == AlarmBook::kStart && b.Heard(n) == AlarmBook::kStart && a.TakeNews() == AlarmBook::kNothingToDo, "an alarm is told to the friend once");
        b.Step(true, 60);
        Check(b.TakeNews() == AlarmBook::kNothingToDo && b.Heard(AlarmBook::kStart) == AlarmBook::kNothingToDo, "and not told back, nor started twice");
        b.Step(true, 30), b.Step(false, 0);
        n = b.TakeNews();
        Check(n == AlarmBook::kStop && a.Heard(n) == AlarmBook::kStop, "switched off by the friend, it ends for both");
        a.Step(false, 0);
        Check(a.TakeNews() == AlarmBook::kNothingToDo, "which is not told back either");
        a.Step(true, 5), a.TakeNews(), a.Step(true, 1), a.Step(false, 0);
        Check(a.TakeNews() == AlarmBook::kNothingToDo, "one that ran out ends in each game by itself");
        a.Step(true, 60);
        Check(a.TakeNews() == AlarmBook::kStart, "the next one counts again");
    }
    {   // calm ones, wandering by themselves far from both
        Side a(true, 0), b(false, 300);
        a.foes = {Make(1, 20000, 100, false), Make(2, 9000, 100, false)};
        b.foes = a.foes;
        uint64_t t = 1000;
        auto go = [&](int frames) {
            for (int i = 0; i < frames; ++i, t += 16) {
                a.Frame(b.me, t), b.Frame(a.me, t);
                if (i % 6) continue;
                for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
                for (auto& r : b.book.Reports(b.foes)) a.book.Take(r, t);
            }
        };
        b.me[0] = 15000; go(100);
        Check(a.book.PlacedByFriend(1), "one near the friend is the friend's");
        b.me[0] = 300; go(100);
        b.foes[0].at[0] = 21000; go(400);
        Check(std::fabs(a.foes[0].at[0] - b.foes[0].at[0]) < 260, "and still brought together when both are far from it");
        b.foes[1].angry = true; go(200);
        Check(a.foes[1].angry && a.book.PlacedByFriend(2), "one that is after the friend is after them in both games");
        a.foes[1].angry = b.foes[1].angry = false; go(100);
        a.foes[1].angry = true; go(200);
        Check(b.foes[1].angry && !a.book.PlacedByFriend(2), "and one that is after the host as well");
    }
    {   // fire: told as it begins, once, and not sent back
        Alight a, b, old;
        Check(!old.Step(1) && !old.Step(1), "a fire that was there already is no news");
        a.Step(0), b.Step(0);
        const uint8_t news = a.Step(1);
        Check(news == 1 && !a.Step(1), "a fire is told of as it begins, once");
        Check(b.Take(news) == 1 && !b.Step(1) && !b.Take(news), "it starts in the other game, and is not sent back");
        b.Step(0);
        Check(b.Step(1) == 1, "after it is out, the next one counts again");
        Check(a.Take(1 | 2) == 2, "only what is not there yet is brought about");
    }
    {   // held with Telekinesis
        const float at[3] = {1, 2, 3}, way[3] = {4, 5, 6}, other[3] = {4, 5, 7};
        Check(BombTag(9, at, way) == BombTag(9, at, way) && BombTag(9, at, way) != BombTag(9, at, other) && BombTag(9, at, way) != BombTag(8, at, way), "a bomb has one name in both games");
        CarryHand hand;
        uint64_t t = 1000;
        Check(!hand.Step(0, false, false, t), "an empty hand says nothing");
        Check(hand.Step(5, false, true, t) == Carried::kHeld && hand.Id() == 5, "a catch is told at once");
        int told = 0;
        for (int i = 0; i < 60; ++i, t += 16) told += hand.Step(5, true, true, t) == Carried::kHeld;
        Check(told > 10 && told < 18, "then where it is, some fifteen times a second");
        int loose = 0, more = 0;
        for (int i = 0; i < 60; ++i, t += 16) { const uint8_t s = hand.Step(0, true, true, t); loose += s == Carried::kLoose, more += s && s != Carried::kLoose; }
        Check(loose == 1 && !more, "a throw is told once");
        Check(hand.Step(0, false, true, t) == Carried::kGone && hand.Id() == 5 && !hand.Step(0, false, true, t + 16), "and where it went off, once");
        hand.Step(6, true, false, t), hand.Step(0, true, false, t += 16), hand.Step(0, true, false, t += 16);
        for (int i = 0; i < 5; ++i) hand.Step(0, true, false, t += 16);
        Check(!hand.Step(0, false, false, t), "a thing that breaks later is not a bomb");
        hand.Step(7, true, true, t);
        Check(hand.Step(8, true, true, t += 16) == Carried::kLoose && hand.Id() == 7 && hand.Step(8, true, true, t += 16) == Carried::kHeld && hand.Id() == 8, "from one to the next, the first is let go");
        Carried c = {5, Carried::kLoose, {1, 2, 3}, {4, 5, 6}, 1, 1, 2, 3, 4};
        Check(Sound(c), "a sensible word is taken");
        c.way[1] = NAN;
        Check(!Sound(c), "one without sense is not");
        c.way[1] = 0, c.state = 9;
        Check(!Sound(c), "nor one of a kind not known");
    }
    {   // bombs: what the placing game throws is what flies
        ThrowBook t;
        const FoeThrow a = {5, {1, 2, 3}, {400, 0, 200}, {}}, c = {6, {9, 9, 9}, {100, 0, 0}, {}};
        t.Mine(77, 5, 1000);
        Check(t.Step(1100).empty(), "a bomb waits for word of a throw");
        t.Heard(c, 1150);
        Check(t.Step(1160).empty(), "another thrower's does not count");
        t.Heard(a, 1200);
        auto go = t.Step(1210);
        Check(go.size() == 1 && go[0].fly && go[0].bomb == 77 && go[0].as.at[1] == 2 && go[0].as.way[0] == 400, "then flies like that one");
        go = t.Step(1500);
        Check(go.size() == 1 && !go[0].bomb && go[0].fly && go[0].as.foe == 6, "nobody throws that one here: it is made");
        t.Heard(a, 2000);
        t.Mine(78, 5, 2100);
        go = t.Step(2101);
        Check(go.size() == 1 && go[0].fly && go[0].bomb == 78, "also when the word came first");
        t.Mine(79, 5, 3000);
        Check(t.Step(4000).empty() && t.Step(4600).size() == 1, "one never told of goes unused");
        t.Heard(a, 5000);
        Check(t.Step(5300).size() == 1, "made");
        t.Mine(81, 5, 5400);
        go = t.Step(5401);
        Check(go.size() == 1 && go[0].bomb == 81 && !go[0].fly, "thrown here after all: only one of them flies");
        FoeThrow wild = a; wild.way[0] = NAN;
        t.Heard(wild, 6000);
        t.Mine(80, 5, 6000);
        Check(t.Step(6010).empty(), "a nonsense throw is ignored");
    }
    {   // a Little Sister: the first choice is both players'
        const SisterChoice rescue = {5, {100, 0, 0}, 0}, harvest = {5, {100, 0, 0}, 1};
        const std::vector<Sister> one = {{900, 5, {120, 0, 0}, true, true}}, other = {{901, 6, {150, 0, 0}, true, true}}, away = {{902, 6, {5000, 0, 0}, true, true}};
        const SisterBook::Now free = {false, true, {0, 0, 0}}, busy = {false, false, {0, 0, 0}}, menu = {true, true, {0, 0, 0}}, far_ = {false, true, {9000, 0, 0}};
        SisterBook a;
        Check(a.Heard(harvest, 1000), "a choice is heard");
        auto go = a.Step(one, free, 1010);
        Check(go.what == SisterBook::kPlay && go.object == 900 && go.harvest, "and plays here the same way");
        Check(!a.Waiting() && a.Step(one, free, 1020).what == SisterBook::kNothing && !a.Heard(rescue, 1030), "once");
        SisterBook b;
        b.Mine(5, rescue.at, 1000);
        Check(!b.Heard(harvest, 1100), "a choice made here first stays");
        SisterBook both;
        both.Mine(6, rescue.at, 1000);
        Check(!both.Heard(harvest, 1100), "also when the games number her differently");
        SisterBook d;
        d.Heard(rescue, 1000);
        Check(d.Step(other, free, 1010).object == 901, "the one in the same place is taken for her");
        SisterBook e;
        e.Heard(rescue, 1000);
        Check(e.Step(away, free, 3000).what == SisterBook::kNothing && e.Step(away, free, 22000).what == SisterBook::kNothing && !e.Waiting(), "never one somewhere else");
        SisterBook f;
        f.Heard(rescue, 1000);
        Check(f.Step(one, busy, 2000).what == SisterBook::kNothing && f.Step(one, free, 3000).what == SisterBook::kPlay, "it waits for free hands");
        SisterBook late;
        late.Heard(rescue, 1000);
        Check(late.Step(one, busy, 2000).what == SisterBook::kNothing && late.Step(one, busy, 14000).what == SisterBook::kSettle, "but not for ever");
        SisterBook held;
        held.Heard(rescue, 1000);
        bool quiet = true;
        for (uint64_t t = 1000; t < 60000; t += 100) quiet &= held.Step(one, menu, t).what == SisterBook::kNothing;
        Check(quiet && held.Step(one, free, 60000).what == SisterBook::kPlay, "a menu holds it up");
        SisterBook i;
        i.Heard(harvest, 1000);
        go = i.Step(one, far_, 1010);
        Check(go.what == SisterBook::kSettle && go.harvest, "a player far away is not taken from what they do");
        SisterBook j;
        std::vector<Sister> notYet = {{900, 5, {120, 0, 0}, false, true}}, gone = {{900, 5, {120, 0, 0}, false, false}};
        j.Heard(rescue, 1000);
        Check(j.Step(notYet, free, 2000).what == SisterBook::kNothing && j.Step(notYet, free, 9500).what == SisterBook::kPlay, "one not ready yet gets a moment");
        SisterBook settled;
        settled.Heard(rescue, 1000);
        Check(settled.Step(gone, free, 9500).what == SisterBook::kNothing, "one already settled is left alone");
        SisterChoice wild = rescue; wild.at[1] = NAN;
        Check(!SisterBook().Heard(wild, 1000), "a nonsense choice is ignored");
    }
    {   // a thrower faces the same way in both games, and does not have to move for it
        Side a(true, 0), b(false, 5000);
        a.foes = {Make(1, 100, 100)}, b.foes = a.foes;
        a.foes[0].throws = b.foes[0].throws = true;
        a.foes[0].yaw = 9000;
        FoeOrder o;
        for (uint64_t t = 1000; t < 2500; t += 16) {
            a.Frame(b.me, t);
            for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
            o = b.book.Step(b.foes[0], b.me, a.me, t, 0.016f);
        }
        Check(o.turned && o.yaw == 9000 && !o.move, "a thrower faces the same way in both games");
    }
    printf("%d failure(s)\n", failures);
    return failures;
}
