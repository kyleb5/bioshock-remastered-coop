// Stands in for the game: starts the mod beside it and opens the menu the way the game does.
#include <windows.h>
#include <cstdio>

static long long Size(HANDLE f)
{
    LARGE_INTEGER n = {};
    if (f == INVALID_HANDLE_VALUE) return -1;
    GetFileSizeEx(f, &n);
    CloseHandle(f);
    return n.QuadPart;
}

int main()
{
    HMODULE dll = LoadLibraryW(L"dinput8.dll");
    if (!dll) return printf("no dll\n"), 1;
    using Fn = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
    static const GUID iid = {0xBF798031, 0x483A, 0x4DA2, {0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00}};
    void* di = nullptr;
    reinterpret_cast<Fn>(GetProcAddress(dll, "DirectInput8Create"))(GetModuleHandleW(nullptr), 0x0800, iid, &di, nullptr);
    long long w = Size(CreateFileW(L"..\\..\\ContentBaked\\pc\\FlashMovies\\pausePC.swf", GENERIC_READ, 1, nullptr, OPEN_EXISTING, 0, nullptr));
    long long a = Size(CreateFileA("../../ContentBaked/pc/FlashMovies/PausePC.swf", GENERIC_READ, 1, nullptr, OPEN_EXISTING, 0, nullptr));
    long long other = Size(CreateFileA("..\\..\\ContentBaked\\pc\\FlashMovies\\notpausePC.swf", GENERIC_READ, 1, nullptr, OPEN_EXISTING, 0, nullptr));
    WIN32_FILE_ATTRIBUTE_DATA d = {};
    GetFileAttributesExW(L"..\\..\\ContentBaked\\pc\\FlashMovies\\pausePC.swf", GetFileExInfoStandard, &d);
    printf("%lld %lld %lld %lu\n", w, a, other, d.nFileSizeLow);
    fflush(stdout);
    Sleep(200);
    TerminateProcess(GetCurrentProcess(), 0);
}
