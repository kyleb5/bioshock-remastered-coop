// The one file a player runs: adds the co-op mod to their own copy of BioShock
// Remastered, or takes it out again. Carries no game files: the menu is changed
// by applying steps to the player's own pausePC.swf.
//   setup.exe [--game <folder>] [--quiet] [--remove]
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <cstdint>
#include <string>
#include <vector>
#include "../src/menupatch.h"

namespace {
using namespace menupatch;
const wchar_t kTitle[] = L"BioShock Co-op";
bool g_quiet = false;

int Say(const std::wstring& text, UINT kind)
{
    if (g_quiet) return kind & MB_YESNOCANCEL ? IDYES : IDOK;
    return MessageBoxW(nullptr, text.c_str(), kTitle, kind | MB_SETFOREGROUND);
}

std::wstring FromRegistry(HKEY root, const wchar_t* key, const wchar_t* name)
{
    wchar_t text[MAX_PATH] = {};
    DWORD size = sizeof text - sizeof(wchar_t);
    return RegGetValueW(root, key, name, RRF_RT_REG_SZ, nullptr, text, &size) ? L"" : text;
}

bool IsGame(const std::wstring& folder) { return Exists(folder + L"\\Build\\Final\\BioshockHD.exe"); }

std::wstring FindGame()
{
    for (std::wstring steam : {FromRegistry(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"),
                               FromRegistry(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath"),
                               std::wstring(L"C:\\Program Files (x86)\\Steam")}) {
        if (steam.empty()) continue;
        const std::wstring tail = L"\\steamapps\\common\\BioShock Remastered";
        if (IsGame(steam + tail)) return steam + tail;
        Bytes list;
        if (!Read(steam + L"\\steamapps\\libraryfolders.vdf", list) || list.empty()) continue;
        int n = MultiByteToWideChar(CP_UTF8, 0, reinterpret_cast<char*>(list.data()), static_cast<int>(list.size()), nullptr, 0);
        std::wstring text(n, 0);
        MultiByteToWideChar(CP_UTF8, 0, reinterpret_cast<char*>(list.data()), static_cast<int>(list.size()), &text[0], n);
        for (size_t at = 0; (at = text.find(L"\"path\"", at)) != std::wstring::npos;) {
            size_t open = text.find(L'"', at + 6), close = open == std::wstring::npos ? open : text.find(L'"', open + 1);
            if (close == std::wstring::npos) break;
            std::wstring path;
            for (size_t i = open + 1; i < close; ++i) {
                if (text[i] == L'\\' && text[i + 1] == L'\\') ++i;
                path += text[i];
            }
            if (IsGame(path + tail)) return path + tail;
            at = close;
        }
    }
    return L"";
}

bool Running()
{
    HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W p = {sizeof p};
    bool found = false;
    for (BOOL more = Process32FirstW(all, &p); more && !found; more = Process32NextW(all, &p))
        found = _wcsicmp(p.szExeFile, L"BioshockHD.exe") == 0;
    CloseHandle(all);
    return found;
}

bool Ours(const Bytes& dll)
{
    static const char mark[] = "bscoop.log";
    static const wchar_t wide[] = L"bscoop.log";
    auto has = [&](const void* what, size_t n) {
        for (size_t i = 0; i + n <= dll.size(); ++i) if (memcmp(&dll[i], what, n) == 0) return true;
        return false;
    };
    return has(mark, sizeof mark - 1) || has(wide, sizeof wide - 2);
}
}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    std::wstring game;
    bool remove = false;
    int count = 0;
    wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count);
    for (int i = 1; i < count; ++i) {
        std::wstring a = args[i];
        if (a == L"--quiet") g_quiet = true;
        else if (a == L"--remove") remove = true;
        else if (a == L"--game" && i + 1 < count) game = args[++i];
    }
    Part mod = Inside(nullptr, 101);
    Patch menu;
    if (!mod.data || !menu.Open(Inside(nullptr, 102))) return Say(L"This file is damaged. Please download it again.", MB_ICONERROR), 2;
    if (game.empty()) game = FindGame();
    if (!IsGame(game))
        return Say(L"BioShock Remastered was not found.\n\nInstall it from Steam first, then run this again.", MB_ICONERROR), 3;
    if (Running()) return Say(L"BioShock is running.\n\nClose the game, then run this again.", MB_ICONWARNING), 4;

    const std::wstring bin = game + L"\\Build\\Final\\", dll = bin + L"dinput8.dll", ini = bin + L"bscoop.ini";
    const std::wstring swf = game + L"\\ContentBaked\\pc\\FlashMovies\\pausePC.swf", kept = swf + L".bscoop-original";
    const std::wstring other = dll + L".before-bscoop";
    const std::wstring denied = L"Windows did not allow the change.\n\nClose the game and Steam, then right-click this file and "
                                L"choose \"Run as administrator\".";
    Bytes now, original, made, old;
    bool haveDll = Read(dll, old), ourDll = haveDll && Ours(old);
    if (ourDll && !remove && !g_quiet) {
        int pick = Say(L"The co-op mod is already installed.\n\nYes = update it\nNo = remove it", MB_YESNOCANCEL | MB_ICONQUESTION);
        if (pick == IDCANCEL) return 1;
        remove = pick == IDNO;
    }

    if (remove) {
        bool ok = true;
        if (Read(kept, original) && IsHash(original, menu.hashBefore)) {
            ok = MoveFileExW(kept.c_str(), swf.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
        }
        if (ourDll) ok = DeleteFileW(dll.c_str()) && ok;
        if (ourDll && Exists(other)) ok = MoveFileExW(other.c_str(), dll.c_str(), 0) && ok;
        DeleteFileW(ini.c_str());
        if (!ok) return Say(denied, MB_ICONERROR), 5;
        return Say(L"The co-op mod is removed. Your game is back to normal and your saves were not touched.", MB_ICONINFORMATION), 0;
    }

    // The menu: always made from the untouched file.
    if (!Read(swf, now)) return Say(L"A game file is missing.\n\nIn Steam: right-click BioShock Remastered > Properties > Installed Files > "
                                    L"Verify, then run this again.", MB_ICONERROR), 6;
    bool done = IsHash(now, menu.hashAfter);
    if (!done) {
        bool fresh = IsHash(now, menu.hashBefore);
        if (fresh) original = now;
        else if (!Read(kept, original) || !IsHash(original, menu.hashBefore))
            return Say(L"Your game's menu file is not the version this mod knows, so nothing was changed.\n\nIn Steam: right-click BioShock "
                       L"Remastered > Properties > Installed Files > Verify, then run this again.", MB_ICONERROR), 7;
        if (!menu.Apply(original, made)) return Say(L"The menu could not be prepared, so nothing was changed.", MB_ICONERROR), 8;
        if (fresh && !Write(kept, original.data(), original.size())) return Say(denied, MB_ICONERROR), 5;
    }
    if (haveDll && !ourDll && !MoveFileExW(dll.c_str(), other.c_str(), MOVEFILE_REPLACE_EXISTING)) return Say(denied, MB_ICONERROR), 5;
    if (!Write(dll, mod.data, mod.size)) return Say(denied, MB_ICONERROR), 5;
    if (!done && !Write(swf, made.data(), made.size())) {
        DeleteFileW(dll.c_str());
        return Say(denied, MB_ICONERROR), 5;
    }
    if (!Exists(ini)) {
        const char text[] = "[menu]\r\npage=1\r\n";
        Write(ini, reinterpret_cast<const uint8_t*>(text), sizeof text - 1);
    }
    return Say(L"Done! The co-op mod is installed.\n\nStart BioShock from Steam and pick CO-OP on the main menu.\n\nTo remove it, run this "
               L"file again.", MB_ICONINFORMATION), 0;
}
