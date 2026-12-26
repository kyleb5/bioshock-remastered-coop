// The one file a player runs: adds the co-op mod to their own copy of BioShock
// Remastered, or takes it out again. Carries no game files: the menu is changed
// by applying steps to the player's own pausePC.swf.
//   setup.exe [--game <folder>] [--quiet] [--remove]
#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <cstdint>
#include <string>
#include <vector>

namespace {
using Bytes = std::vector<uint8_t>;
const wchar_t kTitle[] = L"BioShock Co-op";
bool g_quiet = false;

int Say(const std::wstring& text, UINT kind)
{
    if (g_quiet) return kind & MB_YESNOCANCEL ? IDYES : IDOK;
    return MessageBoxW(nullptr, text.c_str(), kTitle, kind | MB_SETFOREGROUND);
}

bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

bool Read(const std::wstring& path, Bytes& out)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size = {};
    DWORD got = 0;
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart < 200 << 20;
    if (ok) {
        out.resize(static_cast<size_t>(size.QuadPart));
        ok = out.empty() || (ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &got, nullptr) && got == out.size());
    }
    CloseHandle(f);
    return ok;
}

// Written beside the target first, so a full disk or a crash never leaves half a file.
bool Write(const std::wstring& path, const uint8_t* data, size_t size)
{
    std::wstring temp = path + L".bscoop-new";
    HANDLE f = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = WriteFile(f, data, static_cast<DWORD>(size), &wrote, nullptr) && wrote == size;
    ok = CloseHandle(f) && ok;
    if (ok) ok = MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileW(temp.c_str());
    return ok;
}

bool IsHash(const Bytes& data, const uint8_t want[32])
{
    BCRYPT_ALG_HANDLE alg = nullptr;
    uint8_t got[32] = {};
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) return false;
    BCRYPT_HASH_HANDLE h = nullptr;
    bool ok = !BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) &&
              !BCryptHashData(h, const_cast<uint8_t*>(data.data()), static_cast<ULONG>(data.size()), 0) &&
              !BCryptFinishHash(h, got, 32, 0);
    if (h) BCryptDestroyHash(h);
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok && memcmp(got, want, 32) == 0;
}

struct Part { const uint8_t* data = nullptr; size_t size = 0; };
Part Inside(int id)
{
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    HGLOBAL g = r ? LoadResource(nullptr, r) : nullptr;
    return g ? Part{static_cast<const uint8_t*>(LockResource(g)), SizeofResource(nullptr, r)} : Part{};
}

struct Patch {
    uint32_t before = 0, after = 0, steps = 0;
    const uint8_t *hashBefore = nullptr, *hashAfter = nullptr, *at = nullptr, *end = nullptr;
    bool Open(Part p)
    {
        if (p.size < 80 || memcmp(p.data, "BSCP", 4)) return false;
        memcpy(&before, p.data + 4, 12);
        hashBefore = p.data + 16;
        hashAfter = p.data + 48;
        at = p.data + 80;
        end = p.data + p.size;
        return true;
    }
    bool Apply(const Bytes& from, Bytes& to) const
    {
        const uint8_t* p = at;
        auto number = [&](uint32_t& v) { if (end - p < 4) return false; memcpy(&v, p, 4); p += 4; return true; };
        to.clear();
        to.reserve(after);
        for (uint32_t i = 0; i < steps; ++i) {
            if (p >= end) return false;
            uint32_t a = 0, n = 0;
            if (*p++ == 0) {
                if (!number(a) || !number(n) || a > from.size() || n > from.size() - a) return false;
                to.insert(to.end(), from.begin() + a, from.begin() + a + n);
            } else {
                if (!number(n) || n > static_cast<size_t>(end - p)) return false;
                to.insert(to.end(), p, p + n);
                p += n;
            }
        }
        return to.size() == after && IsHash(to, hashAfter);
    }
};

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
    Part mod = Inside(101);
    Patch menu;
    if (!mod.data || !menu.Open(Inside(102))) return Say(L"This file is damaged. Please download it again.", MB_ICONERROR), 2;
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
