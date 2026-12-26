// Acts out each movement with the real skeleton (from tools/bones.py) and writes the joints for tools/preview.py.
#include "../src/motion.h"
#include <cstdio>
#include <string>
#include <vector>
using namespace rig;
int main(int, char** argv)
{
    FILE* f = nullptr; fopen_s(&f, argv[1], "r");
    std::vector<int16_t> par; std::vector<Bone> rest; std::vector<std::string> names;
    int p; char n[64]; float v[8];
    while (fscanf_s(f, "%d %s %f %f %f %f %f %f %f %f", &p, n, 64, v, v+1, v+2, v+3, v+4, v+5, v+6, v+7) == 10) {
        Bone b; b.at = {v[0], v[1], v[2]}; b.turn = {v[4], v[5], v[6], v[7]}; par.push_back((int16_t)p); rest.push_back(b); names.push_back(n);
    }
    fclose(f);
    Skeleton s; bool ok = s.Bind((int)par.size(), par.data(), rest.data(), [&](int i) { return names[i].c_str(); });
    fprintf(stderr, "bind %d\n", ok);
    fopen_s(&f, argv[2], "w");
    fprintf(f, "%d", s.count); for (int i = 0; i < s.count; ++i) fprintf(f, " %d", par[i]); fprintf(f, "\n");
    auto play = [&](const char* name, float secs, int shots, auto fill, float warm = 1.5f) {
        Motion m; Seen q; float t = -warm; const float dt = 1 / 60.f; int next = 0;
        for (; t < secs; t += dt) {
            q = Seen(); fill(t, q);
            Pose pose = m.Step(dt, q);
            if (t < next * secs / shots) continue;
            ++next;
            Bone out[128], where[128]; s.Solve(pose, out, where);
            fprintf(f, "%s %.2f %d", name, t, m.prop);
            for (int i = 0; i < s.count; ++i) fprintf(f, " %.1f %.1f %.1f", where[i].at.x, where[i].at.y, where[i].at.z);
            V hx = Turn(where[s.Find("rhand")].turn, {1,0,0}), hz = Turn(where[s.Find("rhand")].turn, {0,0,1});
            fprintf(f, " %.2f %.2f %.2f %.2f %.2f %.2f\n", hx.x, hx.y, hx.z, hz.x, hz.y, hz.z);
        }
    };
    auto gun = [](uint8_t w) { return [=](float, Seen& q) { q.weapon = w; }; };
    play("rest", .1f, 1, [](float, Seen&) {});
    play("pistol", .1f, 1, gun(kPistol)); play("tommy", .1f, 1, gun(kMachineGun)); play("wrench", .1f, 1, gun(kWrench)); play("chem", .1f, 1, gun(kChemThrower));
    play("lookup", .1f, 1, [](float, Seen& q) { q.weapon = kPistol; q.pitch = 50; }); play("lookdown", .1f, 1, [](float, Seen& q) { q.weapon = kMachineGun; q.pitch = -50; });
    play("crouch", .1f, 1, [](float, Seen& q) { q.weapon = kPistol; q.crouched = true; });
    play("air", .1f, 1, [](float, Seen& q) { q.weapon = kPistol; q.inAir = true; });
    play("walk", 1.05f, 8, [](float, Seen& q) { q.ahead = 120; });
    play("run", .72f, 8, [](float, Seen& q) { q.ahead = 330; });
    play("rungun", .72f, 8, [](float, Seen& q) { q.ahead = 330; q.weapon = kMachineGun; });
    play("back", .8f, 8, [](float, Seen& q) { q.ahead = -200; q.weapon = kPistol; });
    play("strafe", .8f, 8, [](float, Seen& q) { q.right = 250; q.weapon = kPistol; });
    play("sneak", 1.f, 8, [](float, Seen& q) { q.ahead = 120; q.crouched = true; q.weapon = kPistol; });
    play("melee", .56f, 8, [](float t, Seen& q) { q.weapon = kWrench; q.action = kMelee; q.count = t >= 0; });
    play("plasmid", .72f, 8, [](float t, Seen& q) { q.weapon = kPistol; q.action = kPlasmid; q.count = t >= 0; });
    play("reload", 1.6f, 8, [](float t, Seen& q) { q.weapon = kPistol; q.action = kReload; q.count = t >= 0; });
    play("hypo", 1.6f, 8, [](float t, Seen& q) { q.weapon = kPistol; q.action = kEveHypo; q.count = t >= 0; });
    play("heal", 1.6f, 8, [](float t, Seen& q) { q.weapon = kPistol; q.action = kHeal; q.count = t >= 0; });
    play("fall", 1.1f, 11, [](float t, Seen& q) { q.weapon = kPistol; q.life = t >= 0 ? 40 : 0; });
    play("lie", 8, 8, [](float, Seen& q) { q.weapon = kPistol; q.life = 40; });
    play("helped", 2.4f, 4, [](float t, Seen& q) { q.weapon = kPistol; q.life = t < 0 ? 40 : (uint8_t)(101 + t * 39); });
    play("getup", 1.4f, 11, [](float t, Seen& q) { q.weapon = kPistol; q.life = t < 0 ? 190 : 0; });
    play("help", 2.4f, 8, [](float t, Seen& q) { q.weapon = kPistol; q.life = t < 0 || t > 1.8f ? 0 : kLifeHelping; });
    play("turn", 1.6f, 8, [](float t, Seen& q) { q.weapon = kPistol; q.yaw = t < 0 ? 0 : 120 * Smooth(t / .4f); });
    fclose(f);
}
