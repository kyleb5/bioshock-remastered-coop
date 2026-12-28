// Two games going through Fontaine's fight, each with its own Fontaine, over a slow
// and lossy line. No game needed.
#include "../src/boss.h"
#include <cstdio>
#include <cstdlib>
#include <deque>

static int failures = 0;
static void Check(bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; }

// He, as the game runs him: sits until drained or recovered, rises, fights, goes back.
struct Game {
    enum Where { Sits, Rises, Fights, Leaves } where = Sits;
    BossBook book;
    BossWord word = {};
    float health = 4000;
    int left = 4, phases = 0, scripts = 0, forced = 0;
    bool drained = false, alive = true, using_ = false, draining = false;
    uint64_t since = 0, usedAt = 0;
    struct Mail { uint64_t at; BossWord w; };
    std::deque<Mail> in;

    BossNow Now() const
    {
        BossNow n;
        n.word = word, n.word.flags = static_cast<uint8_t>((draining ? kBossDraining : 0) | (using_ ? kBossUsing : 0) | (alive ? 0 : kBossGone));
        n.seated = where == Sits, n.busy = where == Rises || where == Leaves, n.using_ = using_, n.alive = alive;
        return n;
    }
    void Go(Where w, uint64_t now) { where = w, since = now; }
    void Use(uint64_t now) { if (alive && where == Sits && !using_ && !book.FriendDrains(now)) using_ = true, usedAt = now; }
    void Done() { --left, drained = true, ++word.drains; }
    void Frame(uint64_t now)
    {
        while (!in.empty() && in.front().at <= now) book.Heard(in.front().w, now), in.pop_front();
        const BossDo o = book.Step(Now(), now);
        if (alive) {
            if (o.hold && health > 3600) health = 3600;
            if (o.start) ++word.starts, ++scripts;
            if (o.finish) usedAt = now - 5000;
            if (o.drain) Done();
            if (o.phase) { Done(), drained = false, ++phases; if (!left) alive = false; }
            if (o.sit) health = 0, ++forced;
            if (o.stand) health = 4000;
            if (o.die) alive = false;
        }
        if (!alive) return;
        if (using_ && !draining && now - usedAt >= 1000 && now - usedAt < 5000) draining = true, ++word.starts, ++scripts;
        if (draining && now - usedAt >= 5000 && !drained) Done();
        if (where == Sits) {
            health += 4;
            if (health > 4000) health = 4000;
            const bool first = !word.ups;
            if (drained || (!first && !draining && health >= 4000)) {
                if (drained && !first) ++phases;
                using_ = draining = false;
                if (!left) { alive = false; return; }
                ++word.ups, health = 4000, Go(Rises, now);
            }
        } else if (where == Rises) { if (now - since > 2500) Go(Fights, now);
        } else if (where == Fights) { if (health <= 0) health = 0, ++word.sits, Go(Leaves, now);
        } else if (now - since > 4000) drained = false, Go(Sits, now);
    }
};

struct Pair {
    Game a, b;
    uint64_t now = 100000, told = 0;
    int lag = 60, loss = 0;
    void Run(uint64_t ms)
    {
        for (const uint64_t end = now + ms; now < end; now += 16) {
            a.Frame(now), b.Frame(now);
            if (a.book.Same(a.Now(), now) && b.book.Same(b.Now(), now)) {  // foes.h shares it then
                const float h = a.health < b.health ? a.health : b.health;
                a.health = b.health = h;
            }
            if (now - told < 250) continue;
            told = now;
            if (rand() % 100 >= loss) b.in.push_back({now + lag, a.Now().word});
            if (rand() % 100 >= loss) a.in.push_back({now + lag, b.Now().word});
        }
    }
    bool Alike() const
    {
        return a.word.drains == b.word.drains && a.word.starts == b.word.starts && a.word.sits == b.word.sits && a.word.ups == b.word.ups && a.left == b.left && a.where == b.where && a.alive == b.alive;
    }
};

int main()
{
    {
        Pair p;
        bool alike = true;
        for (int round = 0; round < 4; ++round) {
            Game& who = round & 1 ? p.b : p.a;  // in turns
            who.Use(p.now), p.Run(9000);
            alike &= p.Alike();
            if (round == 3) break;
            who.health = 0, p.Run(6000);
            alike &= p.Alike();
        }
        Check(alike, "in turns: both are at the same point after each step");
        Check(!p.a.alive && !p.b.alive && p.a.word.drains == 4 && p.b.word.drains == 4, "four times drained, he dies in both");
        Check(p.a.scripts == 4 && p.b.scripts == 4 && p.a.phases == p.b.phases, "the level's scripts run once each time in both");
    }
    {
        Pair p;
        p.a.Use(p.now), p.Run(300), p.b.Use(p.now), p.Run(9000);
        Check(p.Alike() && p.a.word.drains == 1, "both put the needle in: it counts once");
    }
    {
        Pair p;
        p.a.Use(p.now), p.Run(5000 - 100), p.b.Use(p.now), p.Run(12000);
        Check(p.Alike() && p.a.word.drains == 1, "one puts it in as the other is done: it counts once");
    }
    {
        Pair p;
        p.a.Use(p.now), p.Run(9000), p.b.health = 0, p.Run(26000);
        Check(p.Alike() && p.a.word.ups == 2 && p.a.word.drains == 1, "nobody drains him: he gets up again in both");
    }
    {
        Pair p;
        p.a.Use(p.now), p.Run(9000), p.b.health = 0, p.Run(6000);
        p.a.health = 3990, p.b.health = 3000, p.b.Use(p.now), p.Run(30000);
        Check(p.a.left == p.b.left && p.a.word.drains == 2 && p.b.word.drains == 2, "he gets up in one game just as the other player drains him: the dose counts in both");
        p.a.health = 0, p.Run(8000);
        Check(p.Alike(), "and they are together again at the next step");
    }
    {
        Pair p;
        p.a.Use(p.now), p.Run(9000), p.a.health = 0, p.Run(6000);
        p.b.health = 3800, p.a.health = 3000, p.a.Use(p.now), p.Run(1800);
        Check(p.b.where == Game::Sits, "he stays in his machine here while the friend drains him");
        p.Run(8000);
        Check(p.Alike() && p.a.word.drains == 2, "and gets up in both when it is done");
    }
    {
        NeedleWatch w;
        BossNow n;
        auto after = [&](int ms) { for (int t = 0; t < ms; t += 16) if (w.Stuck(n, static_cast<uint64_t>(1000 + t))) return t; return -1; };
        n.using_ = n.seated = true;
        Check(after(9000) < 0, "a drain takes its time");
        n = BossNow(), n.using_ = true, w = NeedleWatch();
        Check(after(3000) > 0 && after(500) < 0, "a needle in an empty machine is taken out, once");
        n.busy = true, w = NeedleWatch();
        Check(after(9000) < 0 && after(20000) > 0, "as he gets up the game does it, unless it never does");
    }
    int bad = 0;
    for (int seed = 1; seed <= 300; ++seed) {
        srand(seed);
        Pair p;
        p.lag = 20 + rand() % 400, p.loss = rand() % 40;
        for (int i = 0; i < 400 && (p.a.alive || p.b.alive); ++i) {
            Game& g = rand() & 1 ? p.a : p.b;
            if (g.where == Game::Sits && rand() % 3) g.Use(p.now);
            else if (g.where == Game::Fights) g.health -= 600.0f + rand() % 1500, g.health = g.health < 0 ? 0 : g.health;
            p.Run(200 + rand() % 2500);
        }
        p.Run(8000);
        if (p.a.alive || p.b.alive || p.a.word.drains != 4 || p.b.word.drains != 4 || p.a.word.starts > 5 || p.b.word.starts > 5 || p.a.scripts != p.a.word.starts || p.b.scripts != p.b.word.starts) {
            if (!bad++) printf("      seed %d: drains %d/%d starts %d/%d sits %d/%d ups %d/%d alive %d/%d\n", seed, p.a.word.drains, p.b.word.drains, p.a.word.starts, p.b.word.starts, p.a.word.sits, p.b.word.sits, p.a.word.ups, p.b.word.ups, p.a.alive, p.b.alive);
        }
    }
    printf("      %d of 300 went wrong\n", bad);
    Check(!bad, "300 fights at random over a bad line: each ends in both games after four doses");
    printf(failures ? "\n%d FAILED\n" : "\nALL PASS\n", failures);
    return failures != 0;
}
