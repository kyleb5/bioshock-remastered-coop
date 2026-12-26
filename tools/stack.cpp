// stack <pid>: where a 32-bit program's window thread is, as module+offset. Changes nothing.
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <cstdio>
#include <cstdlib>
int main(int c, char** v)
{
    DWORD pid = c > 1 ? atoi(v[1]) : 0, tid = 0; ULONGLONG first = ~0ull;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); THREADENTRY32 t = {sizeof t};
    for (BOOL ok = Thread32First(snap, &t); ok; ok = Thread32Next(snap, &t)) if (t.th32OwnerProcessID == pid) {
        HANDLE h = OpenThread(THREAD_QUERY_INFORMATION, FALSE, t.th32ThreadID); FILETIME a, b, k, u;
        if (h && GetThreadTimes(h, &a, &b, &k, &u)) { ULONGLONG at = (ULONGLONG)a.dwHighDateTime << 32 | a.dwLowDateTime; if (at < first) first = at, tid = t.th32ThreadID; }
        if (h) CloseHandle(h);
    }
    HANDLE p = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid), h = OpenThread(THREAD_ALL_ACCESS, FALSE, tid);
    HMODULE m[300]; DWORD need = 0; EnumProcessModules(p, m, sizeof m, &need); int n = need / sizeof(HMODULE);
    auto show = [&](DWORD a) { for (int i = 0; i < n && i < 300; ++i) { MODULEINFO mi; if (!GetModuleInformation(p, m[i], &mi, sizeof mi)) continue;
        DWORD b = (DWORD)(size_t)mi.lpBaseOfDll; if (a >= b && a < b + mi.SizeOfImage) { char name[100]; GetModuleBaseNameA(p, m[i], name, 100); printf("%s+%X ", name, a - b); return true; } } return false; };
    for (int k = 0; k < 3; ++k) {
        CONTEXT x = {}; x.ContextFlags = CONTEXT_FULL; SuspendThread(h); GetThreadContext(h, &x);
        static DWORD s[3000]; SIZE_T got = 0; ReadProcessMemory(p, (void*)(size_t)x.Esp, s, sizeof s, &got); ResumeThread(h);
        printf("eip "); if (!show(x.Eip)) printf("%lX", x.Eip); printf("\n");
        if (k == 0 || k == 2) { DWORD bp = x.Ebp; printf("frames: "); for (int i = 0; i < 40 && bp >= x.Esp && bp < x.Esp + got - 8; ++i) { DWORD* f = s + (bp - x.Esp) / 4; show(f[1]); if (f[0] <= bp) break; bp = f[0]; }
            printf("\nscan: "); int shown = 0; for (size_t i = 0; i < got / 4 && shown < 60; ++i) shown += show(s[i]); printf("\n"); }
        Sleep(300);
    }
}
