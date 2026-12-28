// Two players going down and getting up, without a game.
#include "../src/downed.h"
#include "../src/lie.h"
#include <algorithm>
#include <vector>
#include <cstdio>

static int failures = 0;
static void Check(bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; }
using L = LifeBook;

static L::Event Go(L& me, float seconds, bool present, uint8_t kin, bool beside, bool chamber = true)
{
    for (float t = 0; t < seconds; t += 0.05f)
        if (L::Event e = me.Step(0.05f, present, kin, beside, chamber)) return e;
    return L::None;
}

// Rooms made of walls, each a line on the floor. Somebody falls in one of them.
struct Wall { float a[2], b[2]; };
static float Open(const std::vector<Wall>& walls, float x, float y, float angle, float most)
{
    const float dx = std::cos(angle), dy = std::sin(angle);
    for (const Wall& w : walls) {
        const float ex = w.b[0] - w.a[0], ey = w.b[1] - w.a[1], cross = dx * ey - dy * ex;
        if (std::fabs(cross) < 1e-6f) continue;
        const float t = ((w.a[0] - x) * ey - (w.a[1] - y) * ex) / cross, u = ((w.a[0] - x) * dy - (w.a[1] - y) * dx) / cross;
        if (t >= 0 && u >= 0 && u <= 1) most = (std::min)(most, t);
    }
    return most;
}
static Lay Falls(const std::vector<Wall>& walls, float yaw)
{
    return LayOut([&](float angle, float ahead, float right) {
        return Open(walls, ahead * std::cos(yaw) - right * std::sin(yaw), ahead * std::sin(yaw) + right * std::cos(yaw), yaw + angle, 130);
    });
}
// How far any part of the body is through a wall, seen from where it fell.
static float Through(const std::vector<Wall>& walls, float yaw, const Lay& l)
{
    const float way = yaw + l.turn, c = std::cos(way), s = std::sin(way), mx = l.ahead * c - l.right * s, my = l.ahead * s + l.right * c;
    float worst = 0;
    for (float along : {96.0f, 50.0f, 0.0f, -49.0f}) for (float side : {-58.0f, 0.0f, 58.0f}) {
        const float px = mx + along * c - side * s, py = my + along * s + side * c, off = std::hypot(px, py);
        worst = (std::max)(worst, off - Open(walls, 0, 0, std::atan2(py, px), off));
    }
    return worst;
}

int main()
{
    {   // in the open, against a wall, in a corner, in a passage, whichever way they face
        const std::vector<Wall> rooms[] = {{{{40, -900}, {40, 900}}}, {{{40, -900}, {40, 900}}, {{-900, 45}, {900, 45}}}, {{{-900, -70}, {900, -70}}, {{-900, 70}, {900, 70}}}};
        int moved = 0;
        float before = 0, worst = 0;
        for (int i = 0; i < 64; ++i) {
            const float yaw = i * 6.2831853f / 64;
            const Lay l = Falls({}, yaw);
            moved += l.turn != 0 || l.ahead != 0 || l.right != 0;
            for (const auto& w : rooms) before = (std::max)(before, Through(w, yaw, Lay())), worst = (std::max)(worst, Through(w, yaw, Falls(w, yaw)));
        }
        printf("      through a wall: %.0f before, %.0f now\n", before, worst);
        Check(!moved, "a friend lying in the open stays as they fell");
        Check(before > 40 && worst < 4, "by a wall, in a corner or a passage they lie clear of it");
    }
    { L a; Check(a.Fall() && a.state == L::Down && LifeDown(a.Told()), "out of health: down, not dead");
      Check(!a.Fall(), "hits while down do nothing more");
      Check(Go(a, 8, true, 0, true) == L::HelpedUp && a.state == L::Up, "a friend holding the key gets them up");
      Check(!a.Fall(), "not down again at once");
      Go(a, 5, true, 0, false); Check(a.Fall(), "but later, yes"); }
    { L a; a.Fall(); Go(a, 3.8f, true, kLifeHelping, true); uint8_t helped = a.Told(); Go(a, 0.1f, true, 0, false);
      Check(helped > 150 && a.Told() <= 100 && a.state == L::Down, "letting go loses the help at once"); }
    { L a; a.Fall(); Check(Go(a, 41, true, 0, false) == L::StartsWatching && a.Told() == kLifeWatching, "nobody came: watching");
      Check(Go(a, 3600, true, 0, false) == L::None && a.state == L::Watching, "and still watching an hour later: nobody comes back by themselves");
      Check(Go(a, 4, true, kLifeHelping, true) == L::None && Go(a, 1, true, 0, false) == L::None && a.help == 0, "the key let go at the Vita-Chamber: from the start again");
      Check(Go(a, 6, true, kLifeHelping, true) == L::AtChamber && a.state == L::Up && a.safe > 0, "the friend holds it at a Vita-Chamber: back there"); }
    { L a; a.Fall(); Check(Go(a, 3600, true, 0, false, false) == L::None && a.state == L::Down, "no Vita-Chamber in the level: they lie there until helped");
      Check(Go(a, 6, true, kLifeHelping, true, false) == L::HelpedUp, "and can be");
      Go(a, 5, true, 0, false); a.Fall(); Check(Go(a, 6, true, 30, false, false) == L::BothOut, "both out without one: nobody is stuck"); }
    { L a; a.Fall(); Check(Go(a, 10, true, kLifeInside, false) == L::None && a.state == L::Down, "a friend still inside a Vita-Chamber is not out");
      Check(!LifeOut(kLifeInside) && !LifeOut(kLifeHelping) && !LifeOut(0) && LifeOut(kLifeWatching) && LifeOut(1) && LifeOut(200), "who counts as out"); }
    { float eye[3] = {100, 200, 300}, at[3];
      OverShoulder(eye, 0, 0, 1, at); Check(at[0] < 60 && at[1] > 230 && at[2] > 300, "watching: behind the friend, to the right");
      OverShoulder(eye, 0, 16384, 1, at); Check(at[1] < 160 && at[0] < 70, "and so whichever way they face");
      OverShoulder(eye, 65536 - 8000, 0, 1, at); Check(at[2] > 340, "higher when they look down");
      OverShoulder(eye, 3000, 9000, 0, at); Check(at[0] == 100 && at[1] == 200 && at[2] == 300, "in their eyes when there is no room"); }
    { L a; a.Fall(); Go(a, 39, true, 0, false); Check(Go(a, 8, true, 0, true) == L::HelpedUp, "no bleeding while being helped"); }
    { L a, b; a.Fall(); Go(a, 5, true, 0, false); b.Fall();
      L::Event ea = L::None, eb = L::None;
      for (float t = 0; t < 8 && !(ea && eb); t += 0.05f) {
          uint8_t ta = a.Told(), tb = b.Told();
          if (!ea) ea = a.Step(0.05f, true, tb, false);
          if (!eb) eb = b.Step(0.05f, true, ta, false);
      }
      Check(ea == L::BothOut && eb == L::BothOut, "both down: both come back, even if one is a moment earlier"); }
    { L a; a.Fall(); Check(Go(a, 1, false, 0, false) == L::Alone && a.state == L::Up, "the friend is gone: not left lying there"); }
    { L a; a.Fall(); Go(a, 41, true, 0, false); Check(Go(a, 5, true, 20, false) == L::BothOut, "the watched friend falls: both come back"); }
    { L a; Check(Go(a, 100, true, 30, true) == L::None && a.Told() == 0, "nothing happens to someone on their feet"); }
    { L a; a.Fall(); Go(a, 5, true, 0, false); Check(Go(a, 6, true, kLifeHelping, false) == L::None && a.state == L::Down && !LifeDown(kLifeHelping),
          "a friend who is helping does not count as down"); }
    { float me[3] = {0, 0, 0}, ahead[3] = {120, 0, 0}, far_[3] = {260, 0, 0}, above[3] = {60, 0, 150}, under[3] = {10, -10, 0};
      Check(WithinReach(me, 0, -4000, ahead) && WithinReach(me, 65536 + 3000, 65536 - 9000, ahead), "a friend in front can be helped");
      Check(!WithinReach(me, 32768, 0, ahead) && !WithinReach(me, 12000, 0, ahead), "not with the back or side turned");
      Check(!WithinReach(me, 0, 0, far_) && !WithinReach(me, 0, 0, above), "nor from afar or another floor");
      Check(!WithinReach(me, 0, 9000, ahead), "nor while looking up"); Check(WithinReach(me, 32768, 0, under), "standing over them counts"); }
    { // What the one on the floor sees.
      struct Eyes { LifeBook b; FloorView v; float most = 0, jump = 0;
          void Go(float seconds, bool helped = false, bool present = true) {
              for (float t = 0; t < seconds; t += 0.02f) {
                  float low = v.low;
                  if (b.state != LifeBook::Up) b.Step(0.02f, present, 0, helped);
                  v.Step(0.02f, b);
                  most = v.low > most ? v.low : most;
                  jump = std::fabs(v.low - low) > jump ? std::fabs(v.low - low) : jump;
              } } };
      { Eyes e; e.Go(1); Check(e.v.low == 0 && e.v.haze == 0, "standing: nothing in the way of the view");
        e.b.Fall(); e.Go(0.2f); float early = e.v.low; e.Go(1); Check(early > 0 && early < 0.3f && e.v.low == 1 && e.most <= 1, "falls, and stays on the floor");
        float first = e.v.haze; e.Go(18); float later = e.v.haze; e.Go(18); Check(first > 0.2f && first < 0.4f && later > first + 0.2f && e.v.haze > later + 0.2f && e.v.haze <= 1, "the haze thickens as time runs out");
        float thick = e.v.haze; e.Go(4, true); Check(e.b.state == LifeBook::Down && e.v.haze < thick * 0.6f, "it eases off while being helped");
        e.Go(1.5f, true); Check(e.b.state == LifeBook::Up && e.v.low > 0 && e.v.low < 1, "gets up over a moment");
        e.Go(3); Check(e.v.low == 0 && e.v.haze == 0 && e.jump < 0.08f, "then nothing is left, and the view never jumped"); }
      { Eyes e; e.b.Fall(); e.Go(0.3f); e.Go(0.02f, false, false); float at = e.v.low; e.Go(0.1f); Check(e.v.low <= at && at > 0 && e.jump < 0.08f, "up again in the middle of falling: no jump");
        e.b.safe = 0; e.b.Fall(); e.Go(2); Check(e.v.low == 1 && e.jump < 0.08f, "and down again from there"); }
      { Eyes e; e.b.Fall(); e.Go(41); Check(e.b.state == LifeBook::Watching && e.v.low == 0 && e.v.haze == 0, "watching the friend: a clear, level view"); } }
    {   // the score of a photo
        PhotoLook p;
        int asked = 0;
        for (uint64_t t = 1000; t < 2200; t += 16) asked += p.Enough(true, t);
        Check(!asked, "the score of a photo can be read");
        for (uint64_t t = 2200; t < 2500; t += 16) asked += p.Enough(true, t);
        Check(asked == 1, "and is then put away, asked for once");
        p.Enough(false, 2516);
        Check(!p.Enough(true, 2532) && !p.Enough(true, 3500) && p.Enough(true, 3900), "the next photo has its own time");
    }
    {   // a screen is open while the friend plays on
        Shelter a;
        a.Frame(false, 80, 1000);
        Check(a.After(30, 1001) == 30, "no screen: a hit counts");
        Check(a.Frame(true, 80, 1016) && !a.Frame(true, 80, 1032), "a screen opens, once");
        Check(a.After(30, 1040) == 79 && a.After(-500, 1040) == 79 && a.Whole() == 80, "nothing hurts then, however hard");
        a.Frame(true, 150, 1048);
        Check(a.After(20, 1050) == 149, "healing in the menu counts");
        a.Frame(false, 150, 1064);
        Check(a.After(20, 2500) == 149 && a.After(20, 2600) == 20, "and a moment longer, then hits count again");
        a.Frame(true, 1, 3000);
        Check(a.After(-9, 3001) == 1, "also with hardly any health left");
        a.Forget();
        Check(a.After(5, 3002) == 5, "not in another level");
    }
    printf("%d failures\n", failures);
    return failures != 0;
}
