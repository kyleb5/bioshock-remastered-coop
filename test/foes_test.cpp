// Two games sharing enemies over a lossy line, without a game.
#include "../src/foes.h"
#include "../src/shared.h"
#include "../src/gait.h"
#include <memory>
#include "../src/props.h"
#include "../src/carry.h"
#include "../src/flight.h"
#include "../src/things.h"
#include <cstdio>
#include <cstdlib>

static int failures = 0;
static void Check(bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; }

struct Side {
    FoeBook book;
    std::vector<Foe> foes;
    float me[3];
    float speed[3] = {};
    int pushes = 0;
    int kills = 0, angers = 0, hacks = 0, states = 0, turns = 0;
    int sleeps = 0;
    bool listens = true, takes = true;
    float lasts = 5;
    explicit Side(bool host, float x) : book(host), me{x, 0, 0} {}
    void Frame(const float* kin, uint64_t now)
    {
        for (Foe& f : foes) {
            for (int i = 0; i < 4; ++i) {  // each state runs out by itself
                if (!(f.states & 1 << i)) f.left[i] = 0;
                else if (f.left[i] == 0) f.left[i] = lasts;
                else if ((f.left[i] -= 0.016f) <= 0) f.left[i] = 0, f.states &= ~(1 << i);
            }
            FoeOrder o = book.Step(f, me, kin, now, 0.016f);
            if (o.kill) f.health = 0, ++kills;
            else if (o.health >= 0) f.health = o.health;
            if (o.hack) { ++hacks; if (listens) f.hacked = true, f.off = false; }
            if (o.turn) f.off = !f.off, ++turns;
            if (o.sleep) f.off = true, ++sleeps;
            if (o.anger) f.angry = true, ++angers;
            if (o.states) ++states;
            if (takes) for (int i = 0; i < 4; ++i) if (o.states & 1 << i) f.states |= 1 << i, f.left[i] = o.left[i];
            if (o.move) memcpy(f.at, o.to, sizeof f.at), f.yaw = o.yaw;
            if (f.health <= 0 && f.id == 47) {
                if (o.push) ++pushes, memcpy(speed, o.way, sizeof speed);
                for (int i = 0; i < 3; ++i) f.at[i] += speed[i] * 0.016f, speed[i] *= 0.95f;
            }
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
    Check(Wanderer("Repopulator", "SpawnedCeilingCrawler") && Wanderer("", "X") && Wanderer("SpawnedMeleeThug", "SpawnedMeleeThug") && !Wanderer("BASBAttacker", "SpawnedMeleeThug"), "wanderers and those a script waits for");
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
    {   // one of the two goes down right beside the enemies: they belong to the one still standing
        Side a(true, 0), b(false, 5000);
        a.foes = b.foes = {Make(61, 100, 100), Make(62, 5100, 100)};
        uint64_t t = 1000;
        auto go = [&](int n) { for (int i = 0; i < n; ++i, t += 16) { a.Frame(b.me, t), b.Frame(a.me, t);
            if (i % 6) continue;
            for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
            for (auto& r : b.book.Reports(b.foes)) a.book.Take(r, t);
            for (auto& u : b.book.Hurts()) a.book.TakeHurt(u); } };
        go(200);
        Check(!a.book.PlacedByFriend(61) && a.book.PlacedByFriend(62), "each has the enemies near them");
        a.foes[0].health -= 10;  // struck a moment before
        a.book.Down(true, false), b.book.Down(false, true);
        go(30);
        Check(a.book.PlacedByFriend(61) && a.book.PlacedByFriend(62) && !b.book.PlacedByFriend(61), "host down: the friend has them all, at once");
        a.book.Down(false, true), b.book.Down(true, false);
        go(30);
        Check(!a.book.PlacedByFriend(61) && !a.book.PlacedByFriend(62) && b.book.PlacedByFriend(62), "friend down: the host has them all");
        a.book.Down(false, false), b.book.Down(false, false);
        go(200);
        Check(!a.book.PlacedByFriend(61) && a.book.PlacedByFriend(62), "both up: each the near ones again");
    }
    {   // The same rule must apply with the host or the guest as the target.
        FoeBook hostBook(true), guestBook(false);
        const float here[3] = {}, away[3] = {900, 0, 0};
        Foe enemy = Make(85, 100, 100);
        enemy.copies = true;
        auto pairHits = [&](uint64_t t, bool hostLeads) {
            hostBook.Down(!hostLeads, hostLeads);
            guestBook.Down(hostLeads, !hostLeads);
            hostBook.Step(enemy, here, away, t, 0.016f);
            guestBook.Take(hostBook.Reports({enemy})[0], t);
            const auto guestOrder = guestBook.Step(enemy, away, here, t, 0.016f);
            const auto reports = guestBook.Reports({enemy});
            if (reports.empty()) return false;
            hostBook.Take(reports[0], t);
            const auto hostOrder = hostBook.Step(enemy, here, away, t + 1, 0.016f);
            return PlayerHitHealth(50, 30, hostOrder.followsUntil > t + 1) == (hostLeads ? 30 : 50) &&
                   PlayerHitHealth(50, 30, guestOrder.followsUntil > t) == (hostLeads ? 50 : 30);
        };
        Check(pairHits(1000, true) && pairHits(1100, false), "only the leading copy hurts its player, including a handoff");
        enemy.big = enemy.boss = true;
        Check(pairHits(1200, true) && pairHits(1300, false), "Fontaine's damage follows the standing player in either game");
        Check(!hostBook.Step(enemy, here, away, 2000, 0.016f).followsUntil, "stale enemy reports cannot protect the player");
        Check(PlayerHitHealth(30, -5, true) == 30 && PlayerHitHealth(30, -5, false) == -5 &&
              PlayerHitHealth(30, 40, true) == 40 && PlayerHitHealth(0, -5, true) == -5,
              "a mirrored melee hit cannot down the player, undo a previous hit, reverse healing or revive");
    }
    {   // A Bouncer with an idle leader and a follower repeatedly trying
        // to attack should change hands once, in either direction.
        for (bool guestLeads : {false, true}) {
            FoeBook hostBook(true), guestBook(false);
            const float nearAt[3] = {100, 0, 0}, farAt[3] = {500, 0, 0};
            const float* hostAt = guestLeads ? farAt : nearAt;
            const float* guestAt = guestLeads ? nearAt : farAt;
            Foe hostEnemy = Make(86, 100, 100), guestEnemy = hostEnemy;
            hostEnemy.bouncer = guestEnemy.bouncer = true;
            hostEnemy.copies = guestEnemy.copies = true;
            hostEnemy.big = guestEnemy.big = true;
            int changes = 0;
            auto tick = [&](uint64_t t) {
                const auto order = hostBook.Step(hostEnemy, hostAt, guestAt, t, 0.1f);
                changes += order.idleHandover;
                guestBook.Take(hostBook.Reports({hostEnemy})[0], t);
                guestBook.Step(guestEnemy, guestAt, hostAt, t, 0.1f);
                for (const auto& report : guestBook.Reports({guestEnemy})) hostBook.Take(report, t);
            };
            for (uint64_t t = 1000; t < 4000; t += 100) tick(t);
            Check(hostBook.PlacedByFriend(86) == guestLeads, "Bouncer starts with the nearer player");
            // An active upper body at the leader must prevent an idle handoff.
            (guestLeads ? guestEnemy : hostEnemy).upper = 123;
            (guestLeads ? hostEnemy : guestEnemy).attackIntent = true;
            for (uint64_t t = 4000; t < 6500; t += 100) tick(t);
            Check(changes == 0, "a Bouncer with an active leader keeps ownership");
            (guestLeads ? guestEnemy : hostEnemy).upper = 0;
            for (uint64_t t = 6500; t < 9000; t += 100) tick(t);
            Check(changes == 1 && hostBook.PlacedByFriend(86) != guestLeads,
                  "idle Bouncer hands over to the peer trying to attack");
            (guestLeads ? hostEnemy : guestEnemy).attackIntent = false;
            for (uint64_t t = 9000; t < 18000; t += 100) tick(t);
            Check(changes == 1 && hostBook.PlacedByFriend(86) != guestLeads,
                  "distance election cannot immediately reverse an idle handoff");
        }
    }
    {   // A Big Daddy only the other player has hurt, led by the game where nobody has.
        for (bool guestLeads : {false, true}) {
            FoeBook hostBook(true), guestBook(false);
            const float nearAt[3] = {100, 0, 0}, farAt[3] = {500, 0, 0};
            const float* hostAt = guestLeads ? farAt : nearAt;
            const float* guestAt = guestLeads ? nearAt : farAt;
            Foe hostEnemy = Make(87, 100, 100), guestEnemy = hostEnemy;
            hostEnemy.daddy = guestEnemy.daddy = hostEnemy.copies = guestEnemy.copies = hostEnemy.big = guestEnemy.big = true;
            Foe& lead = guestLeads ? guestEnemy : hostEnemy;
            Foe& other = guestLeads ? hostEnemy : guestEnemy;
            int mine = 0, wrong = 0;
            bool down = false;
            auto tick = [&](uint64_t t) {
                hostBook.Down(down && guestLeads, down && !guestLeads), guestBook.Down(down && !guestLeads, down && guestLeads);
                const auto a = hostBook.Step(hostEnemy, hostAt, guestAt, t, 0.1f);
                guestBook.Take(hostBook.Reports({hostEnemy})[0], t);
                const auto b = guestBook.Step(guestEnemy, guestAt, hostAt, t, 0.1f);
                for (const auto& report : guestBook.Reports({guestEnemy})) hostBook.Take(report, t);
                mine += guestLeads ? b.provoke : a.provoke, wrong += guestLeads ? a.provoke : b.provoke;
            };
            for (uint64_t t = 1000; t < 4000; t += 100) tick(t);
            Check(!mine && !wrong, "a Big Daddy nobody has hurt is left alone");
            other.afterMe = other.afterAny = true, lead.afterAny = true;
            for (uint64_t t = 4000; t < 6000; t += 100) tick(t);
            Check(!mine && !wrong, "nor one who is busy with somebody else");
            lead.afterAny = false;
            for (uint64_t t = 6000; t < 7000; t += 100) tick(t);
            Check(mine == 1 && !wrong, "one the friend has enraged takes on the player he is with, once");
            lead.afterAny = lead.afterMe = true;
            for (uint64_t t = 7000; t < 12000; t += 100) tick(t);
            Check(mine == 1 && !wrong, "and is not pushed again while he fights");
            // The friend goes down, and he has lost interest here.
            down = true, other.afterMe = other.afterAny = false, lead.afterMe = lead.afterAny = false;
            for (uint64_t t = 12000; t < 13500; t += 100) tick(t);
            Check(mine == 2 && !wrong, "with the friend down he goes for the one who stands");
            for (uint64_t t = 40000; t < 45000; t += 100) tick(t);
            Check(mine == 2 && !wrong, "a quarrel long over is not started again");
        }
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
    for (bool host : {true, false}) {   // flying bots nobody has hacked, and one that takes off
        Side a(host, 0), b(!host, 300);
        a.foes = b.foes = {Make(52, 100, 100)};
        a.foes[0].isBot = b.foes[0].isBot = true;
        uint64_t t = 1000;
        auto go = [&](int n) { for (int i = 0; i < n; ++i, t += 16) { a.Frame(b.me, t), b.Frame(a.me, t);
            if (i % 6) continue;
            auto ra = a.book.Reports(a.foes), rb = b.book.Reports(b.foes);
            for (auto& r : ra) b.book.Take(r, t);
            for (auto& r : rb) a.book.Take(r, t); } };
        go(120);
        Check(!a.sleeps && !b.sleeps, "bots that fly in both games are left flying");
        a.foes[0].off = true;
        go(200);
        Check(b.foes[0].off && b.sleeps == 1 && !a.sleeps, "a bot powered down in one game is so in the other");
        a.foes[0].hacked = true, a.foes[0].off = false;
        a.foes[0].at[2] = 100;
        go(60);
        Check(b.foes[0].hacked && !b.foes[0].off && std::fabs(b.foes[0].at[2]) < 1, "hacked by the friend, it takes off by its own engine here");
        go(500);
        Check(std::fabs(b.foes[0].at[2] - 100) < 5 && b.sleeps == 1, "and is where the friend's is once it flies");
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
    {   // one that cannot die at once
        Side a(true, 0), b(false, 5000);
        a.foes = b.foes = {Make(62, 100, 100), Make(63, 300, 100)};
        uint64_t t = 1000;
        bool proof = true, deaf = false;
        auto go = [&](int n) { for (int i = 0; i < n; ++i, t += 16) {
            const float had = a.foes[0].health;
            a.Frame(b.me, t), b.Frame(a.me, t);
            if (proof && had > 0) a.foes[0].health = had;
            b.book.Again(t);
            if (i % 6) continue;
            for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
            for (auto& r : b.book.Reports(b.foes)) a.book.Take(r, t);
            for (auto& u : b.book.Hurts()) if (!deaf) a.book.TakeHurt(u);
            b.book.HurtsArrived(deaf ? 1000 : a.book.HurtsTaken()); } };
        go(60);
        b.foes[0].health = 0;
        go(200);
        Check(a.foes[0].health > 0 && a.kills > 1, "one that cannot die for the host is asked again");
        proof = false;
        go(700);
        Check(a.foes[0].health <= 0, "and dies there too as soon as it can");
        go(3000);
        const int before = a.kills;
        float apart = 0;
        b.foes[1].health = 40;
        for (int i = 0; i < 6; ++i) b.book.Drift(b.foes[1], t, apart);
        Check(a.kills == before && a.foes[1].health > 0, "the others are left alone");
    }
    {   // what the two do not agree on
        FoeBook a(false);
        Foe f = Make(64, 100, 100);
        uint64_t t = 1000;
        const float me[3] = {}, kin[3] = {500, 0, 0};
        int said = 0;
        const char* what = nullptr;
        for (int i = 0; i < 600; ++i, t += 16) {
            if (i % 6 == 0) a.Take({64, {900, 0, 0}, 0, 100, 0, 0, 0, {}}, t);
            a.Step(f, me, kin, t, 0.016f);
            float apart = 0;
            if (const char* d = a.Drift(f, t, apart)) ++said, what = d;
        }
        Check(said == 1 && what && !strcmp(what, "stands elsewhere"), "a difference that lasts is written down, once");
    }
    for (bool host : {false, true}) {   // one that walks there and stands here: it does not glide
        FoeBook a(host);
        Foe f = Make(65, 100, 100, false);
        const float me[3] = {}, kin[3] = {500, 0, 0}, by[3] = {150, 0, 0};
        uint64_t t = 1000;
        float x = 300, own = 0, last = 0, worst = 0;
        int walks = 0, lets = 0;
        FoeOrder o;
        auto go = [&](float there, int n) {
            walks = lets = 0, worst = 0;
            for (int i = 0; i < n; ++i, t += 16) {
                x += there * 0.016f, f.at[0] += own * 0.016f;
                if (i % 6 == 0) a.Take({65, {x, 0, 0}, 9000, 100, static_cast<uint8_t>(host ? kAngry : 0), 0, 0, {}}, t);
                if (host) f.angry = true;
                const float was = f.at[0];
                o = a.Step(f, me, host ? by : kin, t, 0.016f);
                if (o.move) memcpy(f.at, o.to, sizeof f.at);
                walks += o.walk > 0, lets += last > 0 && o.walk <= 0, last = o.walk;
                if (i > n / 2) worst = (std::max)(worst, std::fabs(f.at[0] - was - own * 0.016f));
            }
        };
        go(100, 400);
        Check(walks > 250 && !lets && std::fabs(o.walk - 100) < 25, "one that walks for the friend and stands here has its legs moved, all the way");
        Check(worst < 4 && std::fabs(f.at[0] - x) < 60, "it goes smoothly and stays with it");
        go(0, 200);
        Check(o.walk == 0 && lets == 1, "they stop once it stands");
        own = 100;
        go(100, 300);
        Check(walks < 20, "one that walks by itself is left to it");
        own = 0, f.acting = true;
        go(100, 100);
        Check(!o.walk, "as is one in a scene");
    }
    {   // the escorted sister gets to a stop 220 away by herself, but does not stay behind for good
        FoeBook b(false);
        Foe f = Make(78, 0, 100, false);
        f.at[0] = 220, f.route = true;
        const float me[3] = {}, kin[3] = {900, 0, 0};
        uint64_t t = 1000;
        int pulled = 0;
        auto go = [&](float there, int n) {
            for (int i = pulled = 0; i < n; ++i, t += 16) {
                if (i % 6 == 0) b.Take({78, {there, 0, 0}, 0, 100, static_cast<uint8_t>(f.angry ? kAngry : 0), 0, 0, {}}, t);
                const FoeOrder o = b.Step(f, me, kin, t, 0.016f);
                if (o.move) memcpy(f.at, o.to, sizeof f.at), ++pulled;
            }
        };
        go(0, 600);
        Check(!pulled, "the sister on her route is not held back from her next stop");
        f.angry = true;
        go(0, 600);
        Check(!pulled, "nor when she is under attack");
        // On the same leg of the way the two draw level; past each other they are let be.
        auto walks = [&](float there, float mine, int n) {
            for (int i = pulled = 0; i < n; ++i, t += 16, there += 3.2f) {
                if (i % 6 == 0) b.Take({78, {there, 0, 0}, 0, 100, kAngry, 0, 0, {}}, t);
                const FoeOrder o = b.Step(f, me, kin, t, 0.016f);
                if (o.move) memcpy(f.at, o.to, sizeof f.at), ++pulled;
                f.at[0] += mine;
            }
            return there;
        };
        f.at[0] = 300;
        float there = walks(0, 3.2f, 300);
        Check(pulled > 30 && std::fabs(f.at[0] - there) < 80, "walking the same way the two sisters draw level");
        f.at[0] = there + 200;
        there = walks(there, -3.2f, 40);
        Check(pulled < 25, "one that goes the other way to her stop is let go there");
        f.at[0] = 220, go(0, 200), f.at[0] = 220;
        go(-300, 600);
        Check(pulled && std::fabs(f.at[0] + 300) < 100, "left far behind she is brought along");
        b.Take({78, {-300, 0, 0}, 0, 0, kDead, 0, 0, {}}, t);
        Check(b.Step(f, me, kin, t, 0.016f).kill, "and she dies at once when she does for the friend");
    }
    {   // under fire she is the same in both games: the one that leads shows where she hides
        for (int who = 0; who < 3; ++who) {  // scared in both games, only there, only here
            FoeBook a(true), b(false);
            Foe f = Make(79, 0, 100, true), g = f;
            f.route = g.route = true;
            f.cowers = who != 2, g.cowers = who != 1;
            const float host[3] = {0, 0, 0}, guest[3] = {60, 0, 0};
            uint64_t t = 1000;
            float most = 0;
            int stays = 0;
            for (int i = 0; i < 500; ++i, t += 16) {
                f.at[0] = i * 2.0f;                       // hides over there
                const FoeOrder x = a.Step(f, f.at, guest, t, 0.016f), o = b.Step(g, guest, host, t, 0.016f);
                if (x.move) most = 9999;
                if (o.move) memcpy(g.at, o.to, sizeof g.at);
                if (!o.stay) g.at[0] -= 5;                // here she would run the other way
                stays += o.stay;
                if (i % 6 == 0) { for (auto& r : a.Reports({f})) b.Take(r, t); for (auto& r : b.Reports({g})) a.Take(r, t); }
                if (i > 60) most = (std::max)(most, std::fabs(g.at[0] - f.at[0]));
            }
            Check(most < 60 && stays > 450, "under fire the sister hides in one place, for both");
            f.cowers = g.cowers = false;
            for (int i = 0; i < 60; ++i, t += 16) {
                a.Step(f, f.at, guest, t, 0.016f), stays = b.Step(g, guest, host, t, 0.016f).stay;
                if (i % 6 == 0) for (auto& r : a.Reports({f})) b.Take(r, t);
            }
            Check(!stays, "and is let go on her way after it");
        }
    }
    {   // one that follows on foot is always walked along, the way it goes, whatever its own game does with it
        FoeBook b(false);
        const float me[3] = {}, kin[3] = {900, 0, 0};
        Foe f = Make(77, 100, 100, true);
        f.copies = true;
        uint64_t t = 1000;
        int walked = 0, wrong = 0, stays = 0;
        for (int i = 0; i < 300; ++i, t += 16) {
            if (i % 6 == 0) { FoeReport r = {77, {100 - i * 3.2f, 0, 0}, 0, 100, kAngry, 0, 0, {}}; b.Take(r, t); }
            const FoeOrder o = b.Step(f, me, kin, t, 0.016f);
            if (o.move) memcpy(f.at, o.to, sizeof f.at);
            if (i > 60) stays += o.stay, walked += o.walk > 0, wrong += o.walk > 0 && o.side != kBackward;
        }
        Check(stays == 239 && walked == 239 && !wrong, "one that steps back in the friend's game steps back here");
        // The walk itself carries it: that comes to nothing, and it stands when the other stands.
        int steps = 0;
        float most = 0, jump = 0, was = f.at[0];
        for (int i = 0; i < 400; ++i, t += 16) {
            const float there = i < 200 ? i * 5.0f : 1000.0f;
            if (i % 6 == 0) { FoeReport r = {77, {-860 - there, 0, 0}, 0, 100, kAngry, 0, 0, {}}; b.Take(r, t); }
            const FoeOrder o = b.Step(f, me, kin, t, 0.016f);
            if (o.move) memcpy(f.at, o.to, sizeof f.at);
            if (i > 60) jump = (std::max)(jump, std::fabs(f.at[0] - was));
            was = f.at[0];
            if (i > 260) steps += o.walk > 0, most = (std::max)(most, std::fabs(f.at[0] + 1860));
            if (o.walk > 0) f.at[0] += 9;
        }
        Check(!steps && most < 2 && jump < 9, "it is not carried off by its own steps, nor left stepping on the spot");
    }
    {   // A late or unavailable action must not cost Fontaine his stride.
        FoeBook replica(false);
        const float me[3] = {}, kin[3] = {900, 0, 0};
        Foe f = Make(78, 100, 100, true);
        f.copies = f.big = f.boss = true;
        f.own = false;
        int ready = 0, stopped = 0;
        bool resumed = false;
        for (int i = 0; i < 144; ++i) {
            const uint64_t strideTime = 1000 + i * 16;
            if (i % 6 == 0) {
                FoeReport r = {78, {100 + (std::min)(i, 90) * 2.0f, 0, 0}, 0, 100, kAngry, 0, 0, {}};
                if (i < 60) r.act = 1234;
                replica.Take(r, strideTime);
            }
            const FoeOrder o = replica.Step(f, me, kin, strideTime, 0.016f);
            if (i >= 24 && i < 60 && o.act == 1234 && o.walk > 0 && o.side == kForward) ++ready;
            if (i == 60) resumed = !o.act && o.walk > 0;
            if (i >= 120 && !o.walk) ++stopped;
            if (o.move) memcpy(f.at, o.to, sizeof f.at);
        }
        Check(ready == 36 && resumed && stopped == 24, "Fontaine keeps a fallback stride during action requests and stops at rest");
    }
    {   // Every second frame the local stride overshoots the next network position.
        FoeBook replica(false);
        const float me[3] = {}, kin[3] = {900, 0, 0};
        Foe f = Make(80, 100, 100, true);
        f.copies = true;
        int corrections = 0, wrong = 0, turns = 0;
        for (int i = 0; i < 180; ++i) {
            const uint64_t frameTime = 1000 + i * 16;
            if (i % 6 == 0) replica.Take({80, {100 + (i <= 90 ? i : 180 - i) * 4.0f, 0, 0},
                                            0, 100, kAngry, 0, 0, {}}, frameTime);
            if (i % 2) f.at[0] += 9;
            const auto o = replica.Step(f, me, kin, frameTime, 0.016f);
            if (o.move && o.walk > 0 && i > 24 && i < 90 && o.to[0] < f.at[0]) {
                ++corrections;
                wrong += o.side != kForward;
            }
            if (i > 105 && o.walk > 0 && o.side == kBackward) ++turns;
            if (o.move) memcpy(f.at, o.to, sizeof f.at);
        }
        Check(corrections >= 25 && !wrong && turns > 60, "local pullbacks preserve the stride but a real reversal changes it");
        Check(HoldPose(0.231f, 0.233f, false) && HoldPose(0.282f, 0.233f, false) &&
              !HoldPose(0.02f, 0.233f, false) && !HoldPose(0.24f, 0.233f, true) &&
              !HoldPose(0.24f, 0, false), "hold the last pistol pose across packet age, release on a repeat, never hold loops");
    }
    {   // The walk must use the same facing angle as the position correction.
        FoeBook replica(false);
        const float me[3] = {}, kin[3] = {900, 0, 0};
        Foe f = Make(79, 100, 100, true);
        f.copies = true;
        unsigned moving = 0, wrong = 0;
        for (unsigned i = 0; i < 180; ++i) {
            const uint64_t frameTime = 1000 + i * 16;
            if (i % 6 == 0) {
                const int16_t yaw = i < 90 ? 0 : -32768;
                replica.Take({79, {100 + i * 3.2f, 0, 0}, yaw, 100, kAngry, 0, 0, {}}, frameTime);
            }
            const FoeOrder o = replica.Step(f, me, kin, frameTime, 0.016f);
            if (o.move && o.walk > 0 && o.turned && o.to[0] > f.at[0] + 0.1f && (o.yaw == 0 || o.yaw == -32768)) {
                ++moving;
                wrong += o.side != (o.yaw == 0 ? kForward : kBackward);
            }
            if (o.move) memcpy(f.at, o.to, sizeof f.at);
            if (o.turned) f.yaw = o.yaw;
        }
        Check(moving > 50 && !wrong, "gait direction agrees with the facing applied this frame");
    }
    {   // The upper body can fire while the legs run or a full-body move plays.
        FoeBook leader(true), peer(false);
        Foe gun = Make(79, 100, 100, true);
        const float nearGun[3] = {100, 0, 0}, farAway[3] = {2000, 0, 0};
        gun.copies = true;
        gun.act = 51;
        gun.upper = 72;
        gun.upperAt = 0.2f;
        gun.upperLoops = true;
        leader.Step(gun, nearGun, farAway, 1000, 0.016f);
        peer.Take(leader.Reports({gun})[0], 1000);
        peer.Step(gun, farAway, nearGun, 1000, 0.016f);
        UpperReport packet = {};
        Check(leader.UpperFor(gun, 42, packet) && !peer.UpperFor(gun, 42, packet), "only the leader sends the weapon channel");
        peer.TakeUpper(packet, 1010);
        peer.TakeUpper({79, 41, 99, 0}, 1020);
        auto order = peer.Step(gun, farAway, nearGun, 1050, 0.016f);
        Check(order.acts && order.act == 51 && order.mirrorUpper && order.upper == 72 &&
              order.upperLoops && std::fabs(order.upperAt - 0.24f) < 0.001f, "weapon and body play independently, including packet age and reordering");
        peer.TakeUpper({79, 43, 0, 0}, 1060);
        order = peer.Step(gun, farAway, nearGun, 1070, 0.016f);
        Check(order.mirrorUpper && !order.upper && order.act == 51, "weapon stop leaves the body alone");
        peer.TakeUpper({79, 44, 72, 0}, 1080);
        Check(!peer.Step(gun, farAway, nearGun, 1310, 0.016f).mirrorUpper, "lost weapon packets release the channel");
        peer.TakeUpper({79, 45, 72, 0}, 1320);
        peer.Take({79, {100,0,0}, 0, 100, kAngry | kPlacedByFriend, 0, 0, {}}, 1320);
        Check(!peer.Step(gun, farAway, nearGun, 1320, 0.016f).mirrorUpper, "taking control releases the replicated weapon");
        peer.Take(leader.Reports({gun})[0], 1330);
        Check(!peer.Step(gun, farAway, nearGun, 1330, 0.016f).mirrorUpper, "handoff never reuses an old weapon sample");
        ShotCue shot;
        BurstTimer burst;
        burst.Shot(1000);
        burst.Shot(1140);
        Check(!burst.End(1210, false) && burst.End(1210, true) && burst.End(1350, false),
              "a live SMG burst stops immediately on disconnect and times out after missing updates");
        Check(AttackClip("smg_fire") && AttackClip("PI_Fire_B") && AttackClip("MG_FireGun_Agg_mid") &&
              AttackClip("AT_AttackMeleeBackhand") && AttackClip("AT_AttackMeleePunch") &&
              !AttackClip("AT_WalkBWD_Agg") && !AttackClip("AT_machineidle") && !AttackClip("PI_FireDeath"),
              "recognise follower attacks without cancelling steps, chair poses or death animations");
        Check(CanMirror(0.847f, 0.82f, 0.833f, false, true) && !CanMirror(0.847f, 0.82f, 0.833f, false, false) &&
              !CanMirror(0.207f, 0.08f, 0.167f, false, true),
              "a missing end pose needs a recent end sample, never just packet age");
        Check(shot.Start(11, 0.04f, false, 1000) && !shot.Start(11, 0.04f, false, 1040) &&
              !shot.Start(11, 0.22f, false, 1200) && !shot.Start(11, 0.22f, false, 1400) &&
              shot.Start(11, 0.02f, false, 1440), "one gun cue per shot, including a repeated clip after a held pose");
        Check(!shot.Start(12, 0.02f, false, 1450) && !shot.Start(0, 0, false, 1550) &&
              !shot.Start(12, 0.04f, true, 1600) && !shot.Start(12, 0.08f, false, 1700) &&
              !shot.Start(13, 0.32f, false, 1800), "no double gun cue for a native shot, rapid retry or late pose");
        ActPlay interrupted;
        Check(interrupted.Step(72, 0, false, 0, 1000) == ActPlay::kPlay &&
              interrupted.Step(72, 0.04f, false, 0, 1040) == ActPlay::kLeave &&
              interrupted.Step(72, 0.09f, false, 0, 1090) == ActPlay::kPlay, "interrupted attacks retry without restarting every frame");
    }
    {   // Matching animations can still be out of phase on two peers.
        ActPlay play;
        Check(play.Step(17, 0.8f, false, 17, 1000) == ActPlay::kLeave, "same animation does not restart");
        Check(play.CorrectPhase(0.8f, 0.2f, 2.0f, false, 1000), "same attack with a different start time is corrected");
        Check(!play.CorrectPhase(0.9f, 0.3f, 2.0f, false, 1100), "phase correction is throttled");
        Check(!play.CorrectPhase(2.03f, 1.97f, 2.0f, true, 1300), "loop wrap is not a phase jump");
        Check(play.CorrectPhase(2.4f, 1.6f, 2.0f, true, 1300), "loop drift is corrected");
        Check(!play.CorrectPhase(1.95f, 0.2f, 2.0f, false, 1600), "expired attack is not resurrected");
    }
    {   // which animation is a walk
        const char* const all[] = {"BO_walkFWD_idle", "BO_walkFWD_agg", "BO_runFWD_agg", "BO_runFWD_Burning", "BO_walkBWD_idle", "BO_turnRIGHT90toWalk_idle", "GA_WalkFWD_Tired",
                                   "ME_WalkFWD_DragPipe", "trunk", "BO_walkLEFT_idle"};
        auto best = [&](bool angry, bool fast) { const char* b = ""; int s = 0; for (const char* n : all) if (GaitScore(n, angry, fast) > s) s = GaitScore(n, angry, fast), b = n; return std::string(b); };
        Check(best(false, false) == "BO_walkFWD_idle" && best(true, false) == "BO_walkFWD_agg" && best(true, true) == "BO_runFWD_agg", "the right walk is found by its name");
        const char* const armed[] = {"ME_WalkBWD_A_agg", "ME_WalkRIGHT_A_agg", "ME_runLEFT_A_agg", "PI_WalkBWD_A_agg", "PI_WalkRIGHT_B_Agg", "PI_RunLEFT_agg", "PI_runFWD_agg", "GR_runFWD_A_agg", "GR_walkBWD_A_Agg"};
        auto way = [&](bool fast, Heading side, const char* kind) { const char* b = ""; int s = 0; for (const char* n : armed) { const int k = GaitScore(n, true, fast, side, GaitOf(kind)); if (k > s) s = k, b = n; } return std::string(b); };
        Check(way(false, kBackward, "SpawnedRangedAggressorPistol") == "PI_WalkBWD_A_agg" && way(false, kRightward, "SpawnedRangedAggressorPistol") == "PI_WalkRIGHT_B_Agg" &&
              way(true, kLeftward, "SpawnedRangedAggressorPistol") == "PI_RunLEFT_agg" && way(true, kForward, "SpawnedRangedAggressorPistol") == "PI_runFWD_agg" &&
              way(false, kBackward, "SpawnedMeleeThug") == "ME_WalkBWD_A_agg" && way(false, kBackward, "SpawnedGrenadier") == "GR_walkBWD_A_Agg", "each steps back and aside with its own weapon");
        Check(HeadingOf(0, kForward) == kForward && HeadingOf(-32768, kForward) == kBackward && HeadingOf(16384, kForward) == kRightward && HeadingOf(-16384, kForward) == kLeftward &&
              HeadingOf(9000, kForward) == kForward && HeadingOf(9000, kRightward) == kRightward && HeadingOf(23000, kBackward) == kBackward && HeadingOf(-9000, kRightward) == kLeftward, "the way it goes, seen from the way it faces");
        for (int off = -32768; off < 32768; off += 64) for (int had = 0; had < kHeadings; ++had) {
            const Heading s = HeadingOf(static_cast<int16_t>(off), static_cast<Heading>(had));
            const int off90 = s == kForward ? 0 : s == kBackward ? 32768 : s == kRightward ? 16384 : -16384;
            if (std::abs(static_cast<int16_t>(off - off90)) > 11000) { Check(false, "never more than a little off"); break; }
        }
        Check(!GaitScore("trunk", false, false) && !GaitScore("BO_turnRIGHT90toWalk_idle", false, false) && !GaitScore("BO_runFWD_Burning", true, true), "and the wrong ones are not");
    }
    {   // a Little Sister only one game has
        FoeBook a(false);
        uint64_t t = 1000;
        const float me[3] = {}, kin[3] = {500, 0, 0};
        Foe other = Make(70, 100, 100, false), her = Make(71, 0, 1, false);
        her.sister = true;
        bool stun = false;
        FoeOrder o;
        for (int i = 0; i < 100; ++i, t += 16) a.Take({71, {900, 0, 0}, 0, 1, 0, kIsSister, 0, {}}, t), a.Step(other, me, kin, t, 0.016f);
        Check(a.Missing(t, 700).size() == 1 && (a.Missing(t, 700)[0].states & kIsSister), "one only the friend has is missed here");
        her.at[0] = 900;
        for (int i = 0; i < 200; ++i, t += 16) a.Take({71, {900, 0, 0}, 0, 1, 0, kIsSister, 0, {}}, t), a.Step(her, me, kin, t, 0.016f), stun |= a.ReadyThere(her, t);
        Check(a.Missing(t, 700).empty() && !stun, "and not once she is here");
        her.stance = 2, her.at[0] = 0;
        int moved = 0;
        for (int i = 0; i < 400; ++i, t += 16) a.Take({71, {900, 0, 0}, 0, 1, 0, kIsSister, 0, {}}, t), moved += a.Step(her, me, kin, t, 0.016f).move;
        Check(!moved, "on his back she is left alone");
        for (int i = 0; i < 300; ++i, t += 16) a.Take({71, {900, 0, 0}, 0, 1, 0, kIsSister | kIsReady, 0, {}}, t), a.Step(her, me, kin, t, 0.016f), stun |= a.ReadyThere(her, t);
        Check(stun, "she waits to be chosen for as soon as she does over there");
        const FoeReport r = a.Reports({her}).empty() ? FoeReport{} : a.Reports({her})[0];
        Check(!r.id || ((r.states & kIsSister) && (r.states >> kStanceAt & 3) == 2), "and is told of as what she is");
    }
    {   // chosen for over there, and none here
        SisterBook b;
        SisterChoice which = {};
        const SisterBook::Now free_ = {false, true, {0, 0, 0}};
        b.Heard({5, {100, 0, 0}, 0}, 1000);
        Check(!b.Lacks({}, 2000, which) && b.Lacks({}, 4100, which) && which.sister == 5 && !b.Lacks({}, 5000, which), "one is brought, once, for a choice that has none");
        const std::vector<Sister> made = {{905, 5, {100, 0, 0}, false, true}};
        SisterBook::Go go;
        for (uint64_t t = 5000; t < 12000 && go.what == SisterBook::kNothing; t += 100) go = b.Step(made, free_, t);
        Check(go.what != SisterBook::kNothing && go.object == 905, "and the choice then counts here too");
    }
    for (bool host : {false, true}) {   // Security Bullseye
        FoeBook a(host), b(!host);
        Foe x = Make(72, 100, 100), y = x;
        const float me[3] = {}, kin[3] = {500, 0, 0};
        uint64_t t = 1000;
        int marks = 0;
        x.marked = 20;
        for (int i = 0; i < 700; ++i, t += 16) {
            for (Foe* f : {&x, &y}) f->marked -= 0.016f;
            a.Step(x, me, kin, t, 0.016f);
            const FoeOrder o = b.Step(y, kin, me, t, 0.016f);
            if (o.marked > 0) y.marked = o.marked, ++marks;
            if (i % 6) continue;
            for (auto& r : a.Reports({x})) b.Take(r, t);
            for (auto& r : b.Reports({y})) a.Take(r, t);
        }
        Check(marks == 1 && std::fabs(x.marked - y.marked) < 0.6f, "marked for the bots in both games, once, and as long");
    }
    {   // what a player has put out
        PropBook b;
        const Prop trap = {7, Prop::kTrap, {1, 2, 3}, 0}, decoy = {8, Prop::kDecoy, {9, 2, 3}, 0};
        b.Hear({trap, decoy});
        Check(b.all.size() == 2 && b.over.empty(), "a trap and a decoy of the friend's");
        b.all[7].seen.object = 100, b.all[8].seen.object = 101;
        b.Hear({trap});
        Check(b.all.size() == 1 && b.over.size() == 1 && b.over[0] == 101, "what the friend has no more goes here too");
        b.Used(7), b.Used(7);
        b.Hear({trap});
        Check(b.ended.size() == 1 && b.ended[0] == 7 && b.all[7].seen.used, "a trap that went off here is told of once, and not made again");
        b.Hear({});
        Check(b.all.empty() && b.over.size() == 1, "and forgotten when it is gone there");
        Prop wrong = trap; wrong.at[0] = NAN;
        b.Hear({wrong});
        Check(b.all.empty(), "nonsense is not taken");
    }
    {   // Spider Splicers
        FoeBook a(false);
        Foe f = Make(61, 100, 100);
        const float me[3] = {0, 0, 0}, kin[3] = {500, 0, 0};
        uint64_t t = 1000;
        FoeOrder o;
        int moves = 0, turns = 0;
        float most = 0;
        auto go = [&](uint8_t here, uint8_t there, float x, float z, int n) {
            moves = turns = 0, most = 0;
            f.at[0] = 100, f.at[2] = 0, f.stance = here;
            for (int i = 0; i < n; ++i, t += 16) {
                if (i % 6 == 0) a.Take({61, {x, 0, z}, 9000, 100, kAngry, static_cast<uint8_t>(there << kStanceAt), 0, {}}, t);
                o = a.Step(f, me, kin, t, 0.016f);
                moves += o.move, turns += o.turned;
                if (o.move) most = (std::max)(most, std::fabs(o.to[0] - f.at[0])), memcpy(f.at, o.to, sizeof f.at);
            }
        };
        go(1, 0, 350, -200, 300);
        Check(!moves && !turns, "a Spider Splicer on the ceiling is not pulled to one on the floor");
        go(2, 1, 350, 0, 300);
        Check(!moves && !turns, "nor in the middle of a leap");
        go(1, 1, 400, 10, 200);
        Check(moves > 10 && !turns && most < 20 && f.at[0] > 250, "along the same ceiling it goes gently, and is not set upright");
        go(1, 0, 1500, -200, 300);
        Check(moves == 1 && !turns && f.at[0] == 1500, "one that is lost is brought once");
        go(0, 0, 300, 0, 100);
        Check(moves > 5 && turns > 50 && f.at[0] > 240, "on its feet it is like any other");
    }
    for (bool host : {false, true}) {   // which way it looks while it fights; the host sees those after the friend
        FoeBook a(host);
        Foe f = Make(60, 100, 100);
        const float me[3] = {0, 0, 0}, kin[3] = {500, 0, 0}, near_[3] = {110, 0, 0};
        uint64_t t = 1000;
        FoeReport r = {60, {100, 0, 0}, 32000, 100, kAngry, 0, 0, {}};
        FoeOrder o;
        int least = 40000;
        for (int i = 0; i < 60; ++i, t += 16) {
            r.yaw = static_cast<int16_t>(32000 + i * 30);  // past the end of the numbers
            if (i % 6 == 0) a.Take(r, t);
            o = a.Step(f, me, host ? near_ : kin, t, 0.016f);
            if (i && o.turned) least = (std::min)(least, 40000 - std::abs(static_cast<int16_t>(o.yaw - r.yaw)));
        }
        Check(o.turned && !o.move && least > 39000, host ? "an enemy after the friend looks the same way for the host" : "an enemy in a fight looks the same way in both games");
    }
    {   // rockets in the air
        FlightBook b;
        FlightTeller teller;
        uint64_t t = 1000;
        Flying f = {7, Flying::kThere, Flying::kRocket, {0, 0, 100}, {}, "WP_GrenadeLauncher.WP_RPG_Projectile"};
        int told = 0;
        float furthest = 0;
        Streak glow[4];
        int trails = 0;
        for (int i = 0; i < 60; ++i, t += 16) {
            f.at[0] += 24;  // 1500 a second
            if (teller.Due(f.at, t)) ++told, b.Hear(f, t);
            b.Step(t, 0.016f);
            furthest = (std::max)(furthest, std::fabs(f.at[0] - b.all[7].shown[0]));
            trails = (std::max)(trails, b.Trails(glow, 4));
        }
        Check(told > 15 && told < 25 && furthest < 220 && trails == 1 && glow[0].head[0] > glow[0].tail[0] + 100, "the friend's rocket flies here too, with a glow behind it");
        b.all[7].object = 99;
        Flying end = f;
        end.state = Flying::kBlast;
        b.Hear(end, t), b.Hear(end, t), b.Hear(f, t);
        Check(b.all.empty() && b.blasts.size() == 1 && b.blasts[0].at[0] == f.at[0] && b.away.size() == 1 && b.away[0] == 99, "it goes off once, where it did for the friend, and is gone");
        f.number = 8, f.kind = Flying::kGrenade;
        b.Hear(f, t);
        int still = 0;
        for (int i = 0; i < 500; ++i, t += 16) {
            if (teller.Due(f.at, t)) ++still, b.Hear(f, t);
            b.Step(t, 0.016f);
        }
        Check(still < 18 && b.all.size() == 1 && !b.Trails(glow, 4), "a mine that lies there stays, and is seldom told of");
        for (int i = 0; i < 300; ++i, t += 16) b.Step(t, 0.016f);
        Check(b.all.empty(), "and goes when there is no word of it");
        f.at[1] = NAN;
        b.Hear(f, t);
        memset(f.model, 'x', sizeof f.model), f.at[1] = 0;
        b.Hear(f, t);
        Check(b.all.empty(), "nonsense is not shown");
    }
    for (int killer = 0; killer < 2; ++killer) {   // turrets, which are gone the moment they blow up
        Side a(true, 0), b(false, 5000);
        a.foes = {Make(50, 100, 100, true, true), Make(51, 300, 100, true, true), Make(52, 500, 100)};
        b.foes = a.foes;
        uint64_t t = 1000;
        bool silent = false;
        auto go = [&](int n) { for (int i = 0; i < n; ++i, t += 16) { a.Frame(b.me, t), b.Frame(a.me, t);
            if (i % 6 || silent) continue;
            for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
            for (auto& r : b.book.Reports(b.foes)) a.book.Take(r, t);
            for (auto& u : b.book.Hurts()) a.book.TakeHurt(u);
            b.book.HurtsArrived(a.book.HurtsTaken()); } };
        go(400);
        Side &by = killer ? b : a, &other = killer ? a : b;
        by.foes.erase(by.foes.begin());
        const bool counts = by.book.Vanished(50, true, t);
        go(30);
        Check(counts && other.foes[0].health <= 0 && other.kills == 1, killer ? "a turret the friend blew up is gone for the host at once" : "a turret the host blew up is gone for the friend at once");
        Check(!by.book.Vanished(52, false, t), "a bot that only leaves is not dead");
        if (killer) continue;
        silent = true;
        go(600);
        silent = false;
        go(100);
        Check(b.foes[1].health > 0, "a pause or a bad line kills nothing");
        a.foes.erase(a.foes.begin());  // gone unnoticed
        go(400);
        Check(b.foes[1].health <= 0 && b.foes[2].health > 0, "one the host's game has no more goes here too, the others stay");
    }
    for (int killer = 0; killer < 2; ++killer) {   // where bodies end up
        Side a(true, 0), b(false, 5000);
        a.foes = b.foes = {Make(47, 100, 100), Make(48, 300, 0)};  // the second lay there before
        a.foes[1].at[1] = 900;
        uint64_t t = 1000;
        auto go = [&](int n) { for (int i = 0; i < n; ++i, t += 16) { a.Frame(b.me, t), b.Frame(a.me, t);
            if (i % 6) continue;
            for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
            for (auto& r : b.book.Reports(b.foes)) a.book.Take(r, t);
            for (auto& u : b.book.Hurts()) a.book.TakeHurt(u);
            b.book.HurtsArrived(a.book.HurtsTaken()); } };
        go(60);
        Side &by = killer ? b : a, &other = killer ? a : b;
        by.foes[0].health = 0;
        by.speed[1] = 900;  // thrown back by the blow
        go(400);
        const float flew = by.foes[0].at[1], apart = std::fabs(flew - other.foes[0].at[1]);
        printf("      flew %.0f, apart %.0f, pushed %d and %d times\n", flew, apart, by.pushes, other.pushes);
        Check(other.foes[0].health <= 0 && flew > 200 && apart < 60 && !by.pushes && other.pushes, killer ? "a body lies where it fell for the friend who struck" : "a body lies where it fell for the host who struck");
        Check(a.foes[1].at[1] == 900 && b.foes[1].at[1] == 0, "one that lay there before is left alone");
        go(400);
        const int pushed = other.pushes;
        by.foes[0].at[0] += 500;  // carried off long after
        go(200);
        Check(other.pushes == pushed, "and later on nobody drags it about");
    }
    {   // for as long in both games
        for (int late : {1, 12, 30, 101, 112, 130}) {  // frames a word takes to arrive: up to half a second; from 100 the guest does it
            const bool guest = late > 100;
            late %= 100;
            Side a(!guest, 0), b(guest, 5000);
            a.foes = b.foes = {Make(42, 100, 100)};
            uint64_t t = 1000;
            std::deque<std::pair<uint64_t, FoeReport>> toA, toB;
            auto go = [&](int n) { for (int i = 0; i < n; ++i, t += 16) { a.Frame(b.me, t), b.Frame(a.me, t);
                if (i % 6 == 0) {
                    for (auto& r : a.book.Reports(a.foes)) toB.push_back({t + late * 16, r});
                    for (auto& r : b.book.Reports(b.foes)) toA.push_back({t + late * 16, r});
                }
                while (!toA.empty() && toA.front().first <= t) a.book.Take(toA.front().second, t), toA.pop_front();
                while (!toB.empty() && toB.front().first <= t) b.book.Take(toB.front().second, t), toB.pop_front(); } };
            go(60);
            Foe &x = a.foes[0], &y = b.foes[0];
            x.states = 2, x.left[1] = 5;
            go(150);  // 2.4 s
            Check(x.states == 2 && y.states == 2 && std::fabs(x.left[1] - y.left[1]) < 0.7f, "frozen for as long in both");
            x.left[1] = 5;  // frozen again before it has thawed
            go(230);  // 3.7 s: it would have thawed without the second one
            Check(x.states == 2 && y.states == 2 && std::fabs(x.left[1] - y.left[1]) < 1.1f, "frozen anew while frozen, it stays so in both");
            go(200);
            Check(!x.states && !y.states, "and thaws in both, without going back and forth");
            go(200);
            Check(!x.states && !y.states && a.states == 0 && b.states <= 4, "for good");
            x.states = 2, x.left[1] = 5;
            go(100);
            y.states = 0;  // melted by fire in one game
            const int before = b.states;
            go(150);
            Check(!y.states && b.states == before, "melted early in one, it is not frozen again by the other");
            go(300);
            b.takes = false;
            x.states = 2, x.left[1] = 5;
            const int asked = b.states;
            go(300);
            Check(b.states > asked && b.states <= asked + 4, "one that cannot be frozen is asked a few times only");
        }
        Side a(true, 0), b(false, 5000);
        a.foes = b.foes = {Make(43, 100, 100)};
        uint64_t t = 1000;
        auto go = [&](int n) { for (int i = 0; i < n; ++i, t += 16) { a.Frame(b.me, t), b.Frame(a.me, t);
            for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
            for (auto& r : b.book.Reports(b.foes)) a.book.Take(r, t); } };
        go(20);
        a.foes[0].states = 1, a.foes[0].left[0] = 3;
        go(20);
        a.foes[0].left[0] = 9;
        go(20);
        Check(b.foes[0].states == 1 && b.states == 1, "a fire that burns is not made longer: it would hurt twice");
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
        const float none[3] = {}, five[3] = {15, 0, 0};
        float mine[3] = {15, 0, 0}, theirs[3] = {};
        uint8_t left[3] = {50, 0, 0};
        Check(!old.Step(five, 10, 1000) && !old.Step(five, 10.1f, 1100), "a fire that was there already is no news");
        a.Step(none, 9, 900), b.Step(none, 9, 900);
        Check(a.Step(mine, 10, 1000) == 1 && !a.Step(mine, 10.1f, 1100), "a fire is told of as it begins, once");
        Check(b.Take(1, left, theirs, 10) == 1, "it starts in the other game");
        theirs[0] = 15;
        Check(!b.Step(theirs, 10.1f, 1100) && !b.Step(theirs, 12.5f, 3500), "and is not sent back");
        Check(a.Step(mine, 12.2f, 3200) == 1, "told again while it lasts, as a word can be lost");
        left[0] = 28;
        Check(!b.Take(1, left, theirs, 12.2f), "which changes nothing where it burns already");
        mine[0] = 20;
        Check(a.Step(mine, 13, 4000) == 1, "set on fire anew, it is told of anew");
        left[0] = 70;
        Check(b.Take(1, left, theirs, 13) == 1, "and burns for as long in the other game");
        const uint8_t both[3] = {70, 60, 0};
        theirs[0] = 20;
        Check(b.Take(1 | 2, both, theirs, 13) == 2, "only what is not there yet is brought about");
    }
    {   // a sister who sits ready with the guest alone: the host has to hear of it
        FoeBook host(true), guest(false);
        Foe h = Make(61, 100, 1), g = h;
        h.sister = g.sister = true;
        const float me[3] = {}, kin[3] = {90, 0, 0};
        uint64_t t = 1000;
        bool told = false;
        for (int i = 0; i < 400; ++i, t += 16) {
            host.Step(h, me, kin, t, 0.016f), guest.Step(g, kin, me, t, 0.016f);
            if (i > 100) g.ready = true;
            if (i % 6) continue;
            for (auto& r : host.Reports({h})) guest.Take(r, t);
            for (auto& r : guest.Reports({g})) host.Take(r, t);
            told |= host.ReadyThere(h, t);
        }
        Check(told, "a sister ready for the guest becomes ready for the host");
    }
    {   // the line is down for one of them only: hits go on counting
        auto host = std::make_unique<FoeBook>(true), guest = std::make_unique<FoeBook>(false);
        guest->visit = 1;
        Foe hf = Make(60, 100, 1000), gf = hf;
        const float me[3] = {}, kin[3] = {500, 0, 0};
        uint64_t t = 1000;
        auto go = [&](int n) { for (int i = 0; i < n; ++i, t += 16) {
            FoeOrder o = host->Step(hf, me, kin, t, 0.016f);
            if (o.kill) hf.health = 0; else if (o.health >= 0) hf.health = o.health;
            o = guest->Step(gf, kin, me, t, 0.016f);
            if (o.kill) gf.health = 0; else if (o.health >= 0) gf.health = o.health;
            if (i % 6) continue;
            for (auto& r : host->Reports({hf})) guest->Take(r, t);
            for (auto& r : guest->Reports({gf})) host->Take(r, t);
            const auto hurts = guest->Hurts();
            host->Visit(guest->visit, guest->First());
            for (auto& u : hurts) host->TakeHurt(u);
            if (host->visit == guest->visit) guest->HurtsArrived(host->HurtsTaken()); } };
        go(60);
        for (int i = 0; i < 5; ++i) gf.health -= 10, go(30);
        Check(std::fabs(hf.health - 950) < 1 && std::fabs(gf.health - 950) < 1, "the guest's hits count");
        host = std::make_unique<FoeBook>(true);
        go(60), gf.health -= 10, go(60);
        Check(std::fabs(hf.health - 940) < 1 && std::fabs(gf.health - 940) < 1, "also when the host's game began to count anew");
        guest = std::make_unique<FoeBook>(false), guest->visit = 2;
        go(60), gf.health -= 10, go(60);
        Check(std::fabs(hf.health - 930) < 1 && std::fabs(gf.health - 930) < 1, "or the guest's did");
        gf.health -= 40, gf.byOthers = 40, hf.health -= 40;
        go(1), gf.byOthers = 0, go(60);
        Check(std::fabs(hf.health - 890) < 1 && std::fabs(gf.health - 890) < 1, "what enemies do to each other counts once");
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
        SisterBook walks;
        std::vector<Sister> onFoot = notYet;
        for (Sister& s : onFoot) s.onFoot = true;
        walks.Heard(rescue, 1000);
        Check(walks.Step(onFoot, free, 1100).what == SisterBook::kNothing && walks.Step(onFoot, free, 1500).what == SisterBook::kPlay, "one on foot is rescued along with the friend's, not seconds after");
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
    {   // a second sister with the name of the first, who died and was cleared away
        Side a(true, 0), b(false, 200);
        a.foes = {Make(1, 100, 100), Make(9, 900, 100)}, b.foes = a.foes;
        a.foes[0].route = b.foes[0].route = true;
        const auto play = [&](uint64_t from, uint64_t to) {
            for (uint64_t t = from; t < to; t += 16) {
                a.Frame(b.me, t), b.Frame(a.me, t);
                for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
                for (auto& r : b.book.Reports(b.foes)) a.book.Take(r, t);
            }
        };
        play(1000, 3000);
        a.foes[0].health = 0;
        play(3000, 5000);
        Check(b.foes[0].health <= 0, "she dies in both games");
        Check(!b.book.SomebodyNew(b.foes[0], 5000), "the dead one is nobody new");
        Foe stays = b.foes[0];
        stays.health = 1;
        Check(!b.book.SomebodyNew(stays, 5000), "one who would not die yet is still the same");
        a.foes.erase(a.foes.begin()), b.foes.erase(b.foes.begin());
        play(5000, 30000);
        Foe again = Make(1, 100, 100);
        again.route = true;
        Check(a.book.SomebodyNew(again, 30000) && b.book.SomebodyNew(again, 30000), "the next one with her name is somebody new");
        again.id += 1000 * kFoeStep;
        Check(!b.book.Knows(again.id) && SameKindOfFoe(again.id, 1), "and gets a number of her own, of the same kind");
        a.foes.push_back(again), b.foes.push_back(again);
        const int before = b.kills + a.kills;
        play(30000, 40000);
        Check(a.foes.back().health == 100 && b.foes.back().health == 100 && a.kills + b.kills == before, "she lives on in both games");
    }
    {   // the friend's game is long done with that name, this one never had it
        Side a(true, 0), b(false, 200);
        a.foes = {Make(1, 100, 0), Make(9, 900, 100)}, b.foes = {Make(9, 900, 100)};
        a.foes[0].health = 100;
        uint64_t t = 1000;
        const auto play = [&](uint64_t to) {
            for (; t < to; t += 16) {
                a.Frame(b.me, t), b.Frame(a.me, t);
                for (auto& r : a.book.Reports(a.foes)) b.book.Take(r, t);
            }
        };
        play(2000);
        a.foes[0].health = 0;
        play(10000);
        Check(!b.book.SomebodyNew(Make(1, 100, 100), t), "just come in: a dead one is dead");
        play(30000);
        Check(b.book.SomebodyNew(Make(1, 100, 100), t), "later on it is somebody new");
    }
    for (int scared = 0; scared < 2; ++scared) {  // left behind, she comes after round the corner, never in a jump
        FoeBook book(false);
        const float me[3] = {900, 900, 0}, kin[3] = {900, 900, 0};
        Foe here = Make(1, 0, 100, scared != 0);
        here.route = true, here.cowers = false;
        FoeReport r = {};
        r.id = 1, r.health = 100, r.flags = scared ? kAngry : 0;
        float there[3] = {0, 0, 0}, most = 0, off = 0;
        uint64_t caught = 0;
        for (uint64_t t = 1000; t < 21000; t += 16) {
            // Over there she goes 600 one way and then 600 to the side, and stands.
            if (t > 2000 && there[0] < 600) there[0] += 3;
            else if (t > 2000 && there[1] < 600) there[1] += 3;
            else if (t > 2000 && scared) r.states = kCowers;
            memcpy(r.at, there, sizeof there);
            if (t % 48 < 16) book.Take(r, t);
            const FoeOrder o = book.Step(here, me, kin, t, 0.016f);
            if (o.move) {
                most = (std::max)(most, std::hypot(o.to[0] - here.at[0], o.to[1] - here.at[1]));
                memcpy(here.at, o.to, sizeof here.at);
                off = (std::max)(off, (std::min)(600 - here.at[0], here.at[1]));  // across the corner
            }
            if (!caught && t > 9000 && std::hypot(here.at[0] - there[0], here.at[1] - there[1]) < (scared ? 70 : 310)) caught = t;
        }
        printf("      scared %d: longest step %.1f, off the way %.0f, there at %.1f s\n", scared, most, off, caught * 0.001);
        Check(most > 0 && most < 15, "she is walked after her friend's one, not put there");
        Check(off < 70, "along the same way, round the corner");
        Check(caught && caught < 16000, "and gets there");
    }
    for (int late = 0; late < 2; ++late) {  // one of the two is a stop further along: she waits, the other hurries, nobody goes back
        FoeBook books[2] = {FoeBook(true), FoeBook(false)};
        const float by[3] = {600, 300, 0};
        const auto place = [](float along, float* x) { x[0] = (std::min)(along, 600.0f), x[1] = (std::max)(0.0f, along - 600), x[2] = 0; };
        float along[2] = {0, 0}, step = 0, back = 0, off = 0;
        Foe her[2] = {Make(1, 0, 100), Make(1, 0, 100)};
        bool waits[2] = {};
        uint64_t together = 0;
        for (uint64_t t = 1000; t < 40000; t += 16) {
            for (int i = 0; i < 2; ++i) {
                her[i].route = true, her[i].cowers = false;
                if (!waits[i] && !(i == late && t < 6000)) along[i] += 80 * 0.016f;  // held up for 5 s
                place(along[i], her[i].at);
            }
            if (t % 48 < 16) for (int i = 0; i < 2; ++i) {
                FoeReport r = {};
                r.id = 1, r.health = 100;
                memcpy(r.at, her[1 - i].at, sizeof r.at);
                books[i].Take(r, t);
            }
            for (int i = 0; i < 2; ++i) {
                const FoeOrder o = books[i].Step(her[i], by, by, t, 0.016f);
                waits[i] = o.waits;
                if (!o.move) continue;
                const float was = along[i];
                // Where that is along the way
                along[i] = o.to[1] > 1 ? 600 + o.to[1] : o.to[0];
                float x[3];
                place(along[i], x);
                off = (std::max)(off, std::hypot(o.to[0] - x[0], o.to[1] - x[1]));
                step = (std::max)(step, std::fabs(along[i] - was)), back = (std::max)(back, was - along[i]);
            }
            const bool near_ = std::fabs(along[0] - along[1]) < 130;
            if (t > 7000 && near_ && !together) together = t;
        }
        printf("      late %d: apart %.0f at the end, longest step %.1f, back %.1f, together at %.1f s\n", late, std::fabs(along[0] - along[1]), step, back, together * 0.001);
        Check(back < 3, "nobody is taken back the way she came");
        Check(step < 10 && off < 12, "nor put anywhere in one go");
        Check(together && together < 16000 && std::fabs(along[0] - along[1]) < 300, "and the two are together again");
        Check(along[0] > 2000 && along[1] > 2000, "and go on");
    }
    printf("%d failure(s)\n", failures);
    return failures;
}
