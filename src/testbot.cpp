#include "menu.h"
#include <cmath>
// Test build only: keeps a copy running while another window is in front, and
// does what lines in bscoop-bot-host.txt / bscoop-bot-guest.txt say.
#include <atomic>
#include "dumper.h"
#include "script.h"
#include "ghost.h"
bool StoryTestStart(uint32_t script);
void WorldTestSave(void* engine, bool bare);
void WorldTestExec(const char* command);
static void* g_engineNow = nullptr;
extern std::atomic<uint32_t> g_testKey;
extern std::atomic<uint64_t> g_testKeyUntil;
extern std::atomic<uint32_t> g_keyAsked[4];
void TestBody(const char* what, const char* arg, int n);
#include "world.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

std::atomic<uint32_t> g_testFrame{0}, g_testRecord{0};

extern bool g_testBodyFault;  // ghost.cpp

namespace {

HWND g_mine = nullptr;
WNDPROC g_before = nullptr;
bool g_unicode = false;
std::vector<std::string> g_lines;
size_t g_next = 0;
uint64_t g_waitUntil = 0;

BOOL CALLBACK Find(HWND w, LPARAM)
{
    DWORD pid = 0;
    char cls[64] = {};
    GetWindowThreadProcessId(w, &pid);
    GetClassNameA(w, cls, sizeof cls);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(w) || GetWindow(w, GW_OWNER)) return TRUE;
    RECT r;
    GetClientRect(w, &r);
    if (r.right < 600) return TRUE;
    g_mine = w;
    return FALSE;
}

HWND WINAPI MyForeground() { return g_mine ? g_mine : GetForegroundWindow(); }
BOOL WINAPI NoClip(const RECT*) { return TRUE; }
BOOL WINAPI NoMove(int, int) { return TRUE; }
HWND WINAPI NoCapture(HWND) { return nullptr; }
BOOL WINAPI NoFront(HWND) { return TRUE; }
BOOL WINAPI StillCursor(POINT* p) { p->x = p->y = 0; return TRUE; }

void Swap(uint8_t* base, uint32_t va, void* to)
{
    void** slot = reinterpret_cast<void**>(base + (va - 0x10900000));
    DWORD old;
    if (!VirtualProtect(slot, 4, PAGE_READWRITE, &old)) return;
    *slot = to;
    VirtualProtect(slot, 4, old, &old);
}

LRESULT CALLBACK Proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_KILLFOCUS || (m == WM_ACTIVATEAPP && !wp) || (m == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE)) return 0;
    if (m == WM_NCACTIVATE && !wp) return TRUE;
    if (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) return 0;
    if (m == WM_INPUT) return DefWindowProcW(w, m, wp, lp);
    return g_unicode ? CallWindowProcW(g_before, w, m, wp, lp) : CallWindowProcA(g_before, w, m, wp, lp);
}

Field g_f[] = {{"Actor", "Level", 0}, {"LevelInfo", "PawnList", 0}, {"Pawn", "Health", 0}, {"Actor", "Location", 0},
               {"Actor", "Label", 0}, {"Pawn", "Controller", 0}, {"ShockPawn", "MaxHealth", 0}, {"Actor", "Rotation", 0},
               {"Actor", "Physics", 0}, {"ShockAI", "AIState", 0}};

uint32_t Get(uint32_t at) { uint32_t v = 0; Peek(&v, at, 4); return v; }
float GetF(uint32_t at) { float v = 0; Peek(&v, at, 4); return v; }

std::vector<uint32_t> Pawns()
{
    std::vector<uint32_t> out;
    uint32_t me = PlayerObject(), level = me ? Get(me + g_f[0].at) : 0, list[2] = {};
    if (!level || !g_f[1].at || !Peek(list, level + g_f[1].at, 8) || list[1] > 4096) return out;
    for (uint32_t i = 0; i < list[1]; ++i) out.push_back(Get(list[0] + 4 * i));
    return out;
}

uint32_t Ref(const char* s)
{
    if (strcmp(s, "me") == 0) return PlayerObject();
    if (strcmp(s, "pc") == 0) return PlayerController();
    if (strcmp(s, "level") == 0) return Get(PlayerObject() + g_f[0].at);
    if (strncmp(s, "foe:", 4) == 0) { auto p = Pawns(); size_t i = atoi(s + 4); return i < p.size() ? p[i] : 0; }
    if (*s == '#') return ObjectAt(atoi(s + 1));
    if (*s == '*') { std::string t = s + 1; size_t plus = t.find('+'); return Get(Ref(t.substr(0, plus).c_str()) + strtoul(t.c_str() + plus + 1, nullptr, 16)); }
    if (const char* c = strchr(s, ':')) return FindObject(std::string(s, c).c_str(), c + 1);
    return strtoul(s, nullptr, 16);
}

int NameOfText(const char* s) { int n = -1; FindNameNumbers(&s, 1, &n); return n; }

void ListPawns()
{
    auto p = Pawns();
    Log("bot: %u pawns", static_cast<unsigned>(p.size()));
    for (size_t i = 0; i < p.size(); ++i) {
        char path[160], cls[64], label[64] = "";
        PathText(p[i], path, sizeof path);
        NameText(NameNumber(ClassOf(p[i])), cls, sizeof cls);
        NameText(static_cast<int>(Get(p[i] + g_f[4].at)), label, sizeof label);
        uint32_t at = p[i] + g_f[3].at;
        Log("bot: foe:%u #%u %s_%d %s label=%s health %.0f/%.0f at %.0f %.0f %.0f yaw %d phys %u state %u ctl %08X", static_cast<unsigned>(i), ObjectIndex(p[i]),
            strrchr(path, '.') ? strrchr(path, '.') + 1 : path, NameSuffix(p[i]), cls, label, GetF(p[i] + g_f[2].at), GetF(p[i] + g_f[6].at),
            GetF(at), GetF(at + 4), GetF(at + 8), Get(p[i] + g_f[7].at + 4) & 0xFFFF, Get(p[i] + g_f[8].at) & 255, Get(p[i] + g_f[9].at) & 255, Get(p[i] + g_f[5].at));
    }
}

// roam SECS HIT x y x y ...: walks from one spot to the next at full health, and hurts the
// enemy nearest to it by HIT now and then.
struct Roam { uint64_t until = 0, healAt = 0, hitAt = 0, spotAt = 0; float hit = 0; std::vector<float> spots; size_t at = 0; } g_roam;
Field g_speed = {"Actor", "Velocity", 0};
void Roams(uint64_t now)
{
    if (!g_roam.until) return;
    const uint32_t me = PlayerObject();
    if (now > g_roam.until || g_roam.spots.size() < 2) { g_roam.until = 0; Log("bot: roam over"); return; }
    if (!me || !g_f[3].at || (!g_speed.at && (FindFields(&g_speed, 1), !g_speed.at))) return;
    const float health = GetF(me + g_f[2].at), most = GetF(me + g_f[6].at);
    if (now >= g_roam.healAt && health < most) {
        g_roam.healAt = now + 50;
        Code c;
        c.Float(most - health);
        ScriptCall(me, NameOfText("AddHealth"), c);
    }
    const float x = GetF(me + g_f[3].at), y = GetF(me + g_f[3].at + 4);
    float dx = g_roam.spots[g_roam.at] - x, dy = g_roam.spots[g_roam.at + 1] - y;
    const float far_ = std::hypot(dx, dy);
    if (!g_roam.spotAt) g_roam.spotAt = now;
    if (far_ < 80 || now - g_roam.spotAt > 9000) {
        if (far_ >= 80) Log("bot: could not walk to %.0f %.0f, at %.0f %.0f", g_roam.spots[g_roam.at], g_roam.spots[g_roam.at + 1], x, y);
        g_roam.at = (g_roam.at + 2) % g_roam.spots.size(), g_roam.spotAt = now;
        return;
    }
    float* v = reinterpret_cast<float*>(static_cast<uintptr_t>(me + g_speed.at));
    v[0] = dx / far_ * 260, v[1] = dy / far_ * 260;
    uint32_t near_ = 0;
    float best = 1e9f;
    for (uint32_t p : Pawns()) {
        char cls[64] = "";
        if (p == me || GetF(p + g_f[2].at) <= 0 || !NameText(NameNumber(ClassOf(p)), cls, sizeof cls) || strstr(cls, "Scout") || strstr(cls, "Camera") || strstr(cls, "Bot")) continue;
        const float d = std::hypot(GetF(p + g_f[3].at) - x, GetF(p + g_f[3].at + 4) - y);
        if (d < best) best = d, near_ = p;
    }
    if (!near_) return;
    const uint32_t c = PlayerController();
    if (c) reinterpret_cast<int*>(static_cast<uintptr_t>(c + g_f[7].at))[1] = static_cast<int>(std::atan2(GetF(near_ + g_f[3].at + 4) - y, GetF(near_ + g_f[3].at) - x) * 10430.378f);
    if (g_roam.hit > 0 && best < 1200 && now >= g_roam.hitAt) {
        g_roam.hitAt = now + 3000;
        char line[64], *next = nullptr;
        auto all = Pawns();
        for (size_t i = 0; i < all.size(); ++i) if (all[i] == near_) snprintf(line, sizeof line, "call foe:%u TakeSimpleDamage b17 f%.0f f1 ome", static_cast<unsigned>(i), g_roam.hit);
        (void)next;
        g_lines.push_back(line);
    }
}

void Do(char* line)
{
    std::vector<char*> w;
    char* next = nullptr;
    for (char* t = strtok_s(line, " \t\r\n", &next); t; t = strtok_s(nullptr, " \t\r\n", &next)) w.push_back(t);
    if (w.empty()) return;
    std::string what = w[0];
    if (what == "wait") g_waitUntil = GetTickCount64() + atoi(w[1]);
    else if (what == "foes") ListPawns();
    else if (what == "roam" && w.size() >= 5) {
        g_roam = Roam();
        g_roam.until = GetTickCount64() + atoi(w[1]) * 1000ull, g_roam.hit = static_cast<float>(atof(w[2]));
        for (size_t i = 3; i + 1 < w.size(); i += 2) g_roam.spots.push_back(static_cast<float>(atof(w[i]))), g_roam.spots.push_back(static_cast<float>(atof(w[i + 1])));
    }
    else if (what == "body" && w.size() >= 2) TestBody(w[1], w.size() > 2 ? w[2] : "", w.size() > 3 ? atoi(w[3]) : 0);
    else if (what == "look" && w.size() >= 3) {  // look YAW PITCH
        uint32_t c = PlayerController();
        reinterpret_cast<int*>(static_cast<uintptr_t>(c + g_f[7].at))[0] = atoi(w[2]);
        reinterpret_cast<int*>(static_cast<uintptr_t>(c + g_f[7].at))[1] = atoi(w[1]);
    }
    else if (what == "run" && w.size() >= 2) {  // starts Script_N as its own trigger would
        for (uint32_t i = 400000; i--;) {
            uint32_t o = ObjectAt(i);
            char cls[64];
            char label[64] = "";
            static Field in = {"Actor", "XLevel", 0};
            if (!in.at) FindFields(&in, 1);
            if (!o || !NameText(NameNumber(ClassOf(o)), cls, sizeof cls) || strcmp(cls, "Script") || Get(o + in.at) != Get(PlayerObject() + in.at)) continue;
            NameText(static_cast<int>(Get(o + g_f[4].at)), label, sizeof label);  // by number or by label
            if (atoi(w[1]) ? NameSuffix(o) != atoi(w[1]) : _stricmp(label, w[1])) continue;
            Log("bot: run #%u %s", i, StoryTestStart(o) ? "ok" : "not started");
            break;
        }
    }
    else if (what == "state") {  // what should be the same in both games
        FILE* out = nullptr;
        if (fopen_s(&out, w.size() > 1 ? w[1] : "bscoop-bot-state.txt", "w") || !out) return;
        uint32_t world = Get(PlayerObject() + 0xFC);
        for (uint32_t i = 0; i < 400000; ++i) {
            uint32_t o = ObjectAt(i);
            char cls[64], label[64] = "", path[128];
            if (!o || !NameText(NameNumber(ClassOf(o)), cls, sizeof cls)) continue;
            bool script = !strcmp(cls, "Script"), door = strstr(cls, "Door") != nullptr && !strstr(cls, "Property");
            bool quest = !strcmp(cls, "Quest");
            if (!script && !door && !quest) continue;
            if (!quest && Get(o + 0xFC) != world) continue;
            PathText(o, path, sizeof path);
            if (!quest) NameText(static_cast<int>(Get(o + 0x434)), label, sizeof label);
            if (script) fprintf(out, "%s_%d %s enabled=%X\n", path, NameSuffix(o), label, Get(o + 0x464) & 1);
            else if (door) fprintf(out, "%s_%d %s %s lock=%X move=%X\n", path, NameSuffix(o), label, cls, Get(o + 0x4CC) & 3, Get(o + 0x4E4));
            else fprintf(out, "%s_%d quest done=%X\n", path, NameSuffix(o), Get(o + 0x104));
        }
        fclose(out);
        Log("bot: state written");
    }
    else if (what == "use" && w.size() >= 2) {  // use <label>: as if this player had used every thing of that label
        static Field label[] = {{"Actor", "Label", 0}, {"Actor", "XLevel", 0}};
        if (!label[0].at) FindFields(label, 2);
        const char* on = w.size() > 2 ? w[2] : "OnUsed";
        for (uint32_t i = 0; i < 400000; ++i) {
            uint32_t o = ObjectAt(i);
            char text[64] = "", path[128];
            if (!o || !IsKind(o, "Actor") || Get(o + label[1].at) != Get(PlayerObject() + label[1].at)) continue;
            NameText(static_cast<int>(Get(o + label[0].at)), text, sizeof text);
            if (_stricmp(text, w[1]) || !ScriptHas(o, NameOfText(on))) continue;
            PathText(o, path, sizeof path);
            Code c;
            Log("bot: use %s_%d %s", path, NameSuffix(o), ScriptCall(o, NameOfText(on), c.Object(PlayerObject())) ? "ok" : "failed");
        }
    }
    else if (what == "volumes") {
        for (uint32_t i = 0; i < 400000; ++i) {
            uint32_t o = ObjectAt(i);
            char cls[64], label[64] = "", path[128];
            if (!o || !NameText(NameNumber(ClassOf(o)), cls, sizeof cls) || (strcmp(cls, "TriggerVolume") && strcmp(cls, "ShockDoor"))) continue;
            float at[3] = {};
            Peek(at, o + 0x1D8, sizeof at);
            PathText(o, path, sizeof path);
            NameText(static_cast<int>(Get(o + 0x434)), label, sizeof label);
            Log("bot: volume #%u %s_%d label=%s at %.0f %.0f %.0f flags %X door %X %X", i, path, NameSuffix(o), label, at[0], at[1], at[2],
                Get(o + 0x570), Get(o + 0x4CC), Get(o + 0x4E4));
        }
    }
    else if (what == "say") Log("bot: %s", w.size() > 1 ? w[1] : "");
    else if (what == "peek" && w.size() >= 3) {
        uint32_t o = Ref(w[1]), at = o + strtoul(w[2], nullptr, 16);
        for (int i = 0, n = w.size() > 3 ? atoi(w[3]) : 1; i < n; ++i) {
            char name[64] = "";
            uint32_t v = Get(at + 4 * i);
            if (v < 0x100000) NameText(v, name, sizeof name);
            char path[128] = "";
            if (v > 0x100000 && ClassOf(v) > 0x100000) PathText(v, path, sizeof path);
            Log("bot: %s+%X = %08X %d %g %s %s", w[1], at - o + 4 * i, v, v, GetF(at + 4 * i), name, path);
        }
    } else if (what == "poke" && w.size() >= 4) {
        uint32_t at = Ref(w[1]) + strtoul(w[2], nullptr, 16), v = 0;
        float f = static_cast<float>(atof(w[3] + 1));
        if (*w[3] == 'f') memcpy(&v, &f, 4); else v = strtoul(w[3] + 1, nullptr, 0);
        *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(at)) = v;
    } else if (what == "find" && w.size() >= 2) {  // objects whose class name contains this
        int shown = 0;
        for (uint32_t i = 0; i < 400000 && shown < 60; ++i) {
            uint32_t o = ObjectAt(i);
            char cls[64], path[128];
            if (!o || !NameText(NameNumber(ClassOf(o)), cls, sizeof cls) || _stricmp(cls, w[1])) continue;
            PathText(o, path, sizeof path);
            if (w.size() > 2 && !strstr(path, w[2])) continue;  // find Class Bouncer
            Log("bot: #%u %08X %s_%d", i, o, path, NameSuffix(o)), ++shown;
        }
    } else if (what == "near" && w.size() >= 2) {  // near <class or parent class> [how far]: what of that kind stands around
        static Field at[5] = {{"Actor", "Location", 0}, {"ReactiveActor", "Health", 0}, {"ShockDoor", "bIsInOperation", 0}, {"Actor", "XLevel", 0}, {"ShockDoor", "bLocked", 0}};
        if (!at[0].at) FindFields(at, 5);
        PlayerState me = {};
        PlayerNow(me);
        float most = w.size() > 2 ? static_cast<float>(atof(w[2])) : 1e9f;
        bool door = !strcmp(w[1], "ShockDoor");
        for (uint32_t i = 0, shown = 0; i < 400000 && shown < 80; ++i) {
            uint32_t o = ObjectAt(i);
            if (!o || !IsKind(o, w[1]) || Get(o + at[3].at) != Get(PlayerObject() + at[3].at)) continue;
            float x[3] = {};
            Peek(x, o + at[0].at, sizeof x);
            float d = std::sqrt((x[0] - me.location[0]) * (x[0] - me.location[0]) + (x[1] - me.location[1]) * (x[1] - me.location[1]) + (x[2] - me.location[2]) * (x[2] - me.location[2]));
            if (d > most) continue;
            char path[128];
            PathText(o, path, sizeof path);
            Log("bot: near %s_%d @%08X %.0f away at %.0f %.0f %.0f %s %X %X", path, NameSuffix(o), o, d, x[0], x[1], x[2], door ? "bits" : "health",
                door ? Get(o + at[2].at) : static_cast<uint32_t>(GetF(o + at[1].at)), door ? Get(o + at[4].at) : 0), ++shown;
        }
    } else if (what == "scripts") {
        for (uint32_t i = 0; i < 400000; ++i) {
            uint32_t o = ObjectAt(i);
            char cls[64], label[64] = "", msg[64] = "", path[128], line[900] = "";
            if (!o || !NameText(NameNumber(ClassOf(o)), cls, sizeof cls) || strcmp(cls, "Script")) continue;
            PathText(o, path, sizeof path);
            NameText(static_cast<int>(Get(o + g_f[4].at)), label, sizeof label);
            NameText(NameNumber(Get(o + 0x450)), msg, sizeof msg);
            uint32_t list = Get(o + 0x458), n = Get(o + 0x45C);
            for (uint32_t k = 0; k < n && k < 40; ++k) {
                uint32_t a = Get(list + 4 * k);
                char kind[64] = "", one[80];
                NameText(NameNumber(ClassOf(a)), kind, sizeof kind);
                sprintf_s(one, " %s%s", kind, Get(a + 0x6C) & 1 ? "!" : Get(a + 0x6C) & 2 ? "+" : "");
                if (strlen(line) + strlen(one) < sizeof line) strcat_s(line, one);
            }
            Log("bot: script %s_%d label=%s on=%s flags=%X n=%u:%s", path, NameSuffix(o), label, msg, Get(o + 0x464), n, line);
        }
    } else if (what == "call" && w.size() >= 3) {
        Code c;
        for (size_t i = 3; i < w.size(); ++i) {
            char* a = w[i] + 1;
            float v[3] = {};
            int r[3] = {};
            switch (w[i][0]) {
                case 'i': c.Int(atoi(a)); break;
                case 'f': c.Float(static_cast<float>(atof(a))); break;
                case 'b': c.Byte(static_cast<uint8_t>(atoi(a))); break;
                case 't': c.Bool(true); break;
                case 'F': c.Bool(false); break;
                case 'o': c.Object(Ref(a)); break;
                case 'n': c.Name(NameOfText(a)); break;
                case 's': for (char* p = a; *p; ++p) if (*p == '_') *p = ' '; c.Text(a); break;
                case 'v': sscanf_s(a, "%f,%f,%f", v, v + 1, v + 2); c.Vector(v); break;
                case 'r': sscanf_s(a, "%d,%d,%d", r, r + 1, r + 2); c.Rotator(r); break;
                default: c.Op(kNothing);
            }
        }
        uint32_t result[64] = {}, o = Ref(w[1]);
        bool ok = ScriptCall(o, NameOfText(w[2]), c, result);
        float f;
        memcpy(&f, result, 4);
        char named[64] = "";
        if (result[0] < 0x100000) NameText(result[0], named, sizeof named);
        Log("bot: %s.%s %s -> %08X %g (%08X %08X %08X) %s", w[1], w[2], ok ? "called" : "NOT FOUND", result[0], f, result[1], result[2], result[3], named);
    } else if (what == "tp" && w.size() >= 4) {
        float v[3] = {static_cast<float>(atof(w[1])), static_cast<float>(atof(w[2])), static_cast<float>(atof(w[3]))};
        Code c;
        c.Vector(v).Bool(true);
        ScriptCall(PlayerObject(), NameOfText("SetLocation"), c);
    } else if (what == "key" && w.size() >= 3) {  // key <scan code> <ms>
        g_testKey = atoi(w[1]);
        g_testKeyUntil = GetTickCount64() + atoi(w[2]);
        g_waitUntil = GetTickCount64() + atoi(w[2]) + 60;
    } else if (what == "keys") {
        Log("bot: keys asked: keyboard %u %u, others %u %u", g_keyAsked[0].load(), g_keyAsked[1].load(), g_keyAsked[2].load(), g_keyAsked[3].load());
    } else if (what == "menu" && w.size() >= 2) {  // menu fresh1: a new game, as if chosen there
        MenuGo(w[1]);
    } else if (what == "save") {
        WorldTestSave(g_engineNow, w.size() > 1);
    } else if (what == "exec" && w.size() >= 2) {  // exec LOADGAME name
        std::string all;
        for (size_t i = 1; i < w.size(); ++i) all += (i > 1 ? " " : "") + std::string(w[i]);
        WorldTestExec(all.c_str());
    } else if (!strcmp(w[0], "bodyfault")) {
        g_testBodyFault = true;
    } else if (!strcmp(w[0], "load")) {
        WorldTestLoad();
    } else Log("bot: unknown line %s", w[0]);
}

void Safely(char* line)
{
    __try {
        Do(line);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("bot: FAULT 0x%08lX", GetExceptionCode());
    }
}

}  // namespace

void TestBotStart()
{
    auto base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    for (uint32_t va : {0x117d2628u, 0x117d26bcu, 0x117d27ecu}) Swap(base, va, reinterpret_cast<void*>(&MyForeground));
    Swap(base, 0x117d28b4, reinterpret_cast<void*>(&NoClip));
    Swap(base, 0x117d26d4, reinterpret_cast<void*>(&NoMove));
    Swap(base, 0x117d2854, reinterpret_cast<void*>(&NoCapture));
    Swap(base, 0x117d2624, reinterpret_cast<void*>(&NoFront));
    Swap(base, 0x117d28a4, reinterpret_cast<void*>(&StillCursor));
    Log("bot: %s", ScriptLoad(base) ? "ready" : "script calls not where expected");
}

void TestBot(void* engine)
{
    g_engineNow = engine;
    if (!g_mine) {
        EnumWindows(Find, 0);
        if (g_mine) {
            g_unicode = IsWindowUnicode(g_mine) != 0;
            auto proc = reinterpret_cast<LONG_PTR>(&Proc);
            g_before = reinterpret_cast<WNDPROC>(g_unicode ? SetWindowLongPtrW(g_mine, GWLP_WNDPROC, proc) : SetWindowLongPtrA(g_mine, GWLP_WNDPROC, proc));
            Log("bot: keeps running in the background");
        }
    }
    {   // how even the frames are, and how long the friend's body is missing
        static LARGE_INTEGER rate = {}, before = {};
        static uint64_t since = 0, gone = 0;
        static int frames = 0;
        static double worst = 0;
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        if (!rate.QuadPart) QueryPerformanceFrequency(&rate);
        double ms = before.QuadPart ? (t.QuadPart - before.QuadPart) * 1000.0 / rate.QuadPart : 0;
        before = t, ++frames, worst = ms > worst ? ms : worst;
        uint64_t n = GetTickCount64();
        if (ms > 60 && ms < 5000) Log("bot: slow frame, %.0f ms", ms);
        if (n - since >= 1000) {
            Log("bot: %d frames, longest %.0f ms, body %s", frames, worst, GhostShown() ? "there" : "MISSING");
            since = n, frames = 0, worst = 0;
        }
        if (!GhostShown() && !gone) gone = n;
        if (GhostShown() && gone) Log("bot: body was missing for %u ms", static_cast<unsigned>(n - gone)), gone = 0;
    }
    uint64_t now = GetTickCount64();
    static uint64_t lookedAt = 0;
    if (g_next >= g_lines.size() && now - lookedAt > 200) {
        lookedAt = now;
        g_lines.clear();
        g_next = 0;
        char role[16] = {};
        GetEnvironmentVariableA("BSCOOP_LOCAL", role, sizeof role);
        std::string name = std::string("bscoop-bot-") + role + ".txt", taken = name + ".run";
        if (MoveFileExA(name.c_str(), taken.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            if (FILE* f = _fsopen(taken.c_str(), "r", _SH_DENYNO)) {
                char line[512];
                while (fgets(line, sizeof line, f)) g_lines.push_back(line);
                fclose(f);
            }
            DeleteFileA(taken.c_str());
            if (!g_f[1].at || !g_f[9].at) FindFields(g_f, sizeof g_f / sizeof g_f[0]);
        }
    }
    Roams(now);
    while (g_next < g_lines.size() && now >= g_waitUntil) {
        char line[512];
        strcpy_s(line, g_lines[g_next++].c_str());
        Safely(line);
    }
}
