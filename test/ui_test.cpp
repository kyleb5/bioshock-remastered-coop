// Drives the panel in a window that is never shown, and saves pictures of it.
#include "../src/friendtag.h"
#include <windows.h>
#include "../src/overlay.h"
#include <d3d11.h>
#include <cstdio>
#include <vector>

static ID3D11Device* device;
static ID3D11DeviceContext* context;
static IDXGISwapChain* chain;
static HWND window;
static int failures;

static void Check(bool ok, const char* what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; }

// Draws a flat frame, lets the mod add to it, and returns the pixels.
static std::vector<unsigned> Frame(const char* bmp = nullptr)
{
    ID3D11Texture2D* back = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    chain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back));
    device->CreateRenderTargetView(back, nullptr, &rtv);
    float grey[4] = {0.25f, 0.25f, 0.25f, 1};
    context->ClearRenderTargetView(rtv, grey);
    D3D11_TEXTURE2D_DESC d;
    back->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* copy = nullptr;
    device->CreateTexture2D(&d, nullptr, &copy);
    chain->Present(0, 0);  // the hook draws first; the default swap effect keeps buffer 0
    context->CopyResource(copy, back);
    std::vector<unsigned> px(d.Width * d.Height);
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(context->Map(copy, 0, D3D11_MAP_READ, 0, &m))) {
        for (unsigned y = 0; y < d.Height; ++y)
            memcpy(&px[y * d.Width], static_cast<char*>(m.pData) + y * m.RowPitch, d.Width * 4);
        context->Unmap(copy, 0);
    }
    if (bmp) {
        BITMAPFILEHEADER f = {0x4D42, static_cast<DWORD>(54 + px.size() * 4), 0, 0, 54};
        BITMAPINFOHEADER i = {40, static_cast<LONG>(d.Width), -static_cast<LONG>(d.Height), 1, 32, 0, 0, 0, 0, 0, 0};
        FILE* out = nullptr;
        fopen_s(&out, bmp, "wb");
        if (out) {
            fwrite(&f, sizeof f, 1, out);
            fwrite(&i, sizeof i, 1, out);
            for (unsigned p : px) {
                unsigned bgr = (p & 0xFF00FF00u) | ((p & 0xFF) << 16) | ((p >> 16) & 0xFF);
                fwrite(&bgr, 4, 1, out);
            }
            fclose(out);
        }
    }
    copy->Release();
    rtv->Release();
    back->Release();
    return px;
}

int main(int argc, char** argv)
{
    bool plainLook = argc > 1 && !strcmp(argv[1], "plain");
    DeleteFileW(L".\\ui_test.ini");
    window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 1280, 720, nullptr, nullptr, nullptr, nullptr);
    DXGI_SWAP_CHAIN_DESC d = {};
    d.BufferCount = 1;
    d.BufferDesc = {1280, 720, {0, 0}, DXGI_FORMAT_R8G8B8A8_UNORM};
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.OutputWindow = window;
    d.SampleDesc.Count = 1;
    d.Windowed = TRUE;
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                                             D3D11_SDK_VERSION, &d, &chain, &device, nullptr, &context))) {
        printf("no D3D11 device\n");
        return 1;
    }
    SetEnvironmentVariableW(L"BSCOOP_DRAW_TEST", L"1");
    // With the game's own pictures where it is installed; "plain" shows the screens without them.
    const wchar_t* art = L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\BioShock Remastered\\ContentBaked\\pc\\FlashMovies";
    SetEnvironmentVariableW(L"BSCOOP_ART", plainLook ? L"nowhere" : art);
    HMODULE dll = LoadLibraryW(L".\\dinput8.dll");
    auto start = reinterpret_cast<BOOL (*)(const wchar_t*)>(GetProcAddress(dll, "BsOverlayStart"));
    auto show = reinterpret_cast<void (*)(BOOL)>(GetProcAddress(dll, "BsOverlayShow"));
    auto point = reinterpret_cast<BOOL (*)(const char*, int*, int*)>(GetProcAddress(dll, "BsOverlayPoint"));
    wchar_t ini[MAX_PATH];
    GetFullPathNameW(L"ui_test.ini", MAX_PATH, ini, nullptr);
    Check(start(ini) != FALSE, "hooks the frame");

    auto click = [&](const char* id) {
        int x = 0, y = 0;
        point(id, &x, &y);
        SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
        SendMessageW(window, WM_LBUTTONUP, 0, MAKELPARAM(x, y));
        Frame();
    };
    auto pixel = [&](const std::vector<unsigned>& px, const char* id) {
        int x = 0, y = 0;
        point(id, &x, &y);
        return px[y * 1280 + x + 40] & 0xFFFFFF;
    };

    std::vector<unsigned> plain = Frame();
    const unsigned grey = plain[0] & 0xFFFFFF;
    auto versionSign = reinterpret_cast<void (*)(BOOL)>(GetProcAddress(dll, "BsOverlayVersion"));
    Check(versionSign != nullptr, "the version sign can be shown");
    if (versionSign) {
        versionSign(TRUE);
        Frame();
        Check(Frame("version.bmp") != plain, "the version is on the main menu");
        versionSign(FALSE);
        Check(Frame() == plain, "and nowhere else");
    }
    show(TRUE);
    std::vector<unsigned> button = Frame("button.bmp");
    button = Frame("button.bmp");
    Check(pixel(button, "open") != grey, "button is drawn on the menu");
    click("open");
    std::vector<unsigned> panel = Frame();
    Check(panel[360 * 1280 + 640] != plain[360 * 1280 + 640], "clicking it opens the panel");

    BYTE noKeys[256] = {};
    SetKeyboardState(noKeys);  // Caps Lock may be on
    click("password");
    for (char c : {'F', 'I', 'S', 'H', '4', '2'}) SendMessageW(window, WM_KEYDOWN, c, 0x00000001);
    SendMessageW(window, WM_KEYDOWN, VK_BACK, 1);
    click("reveal");
    Frame("panel.bmp");
    click("host");
    wchar_t saved[65] = {};
    GetPrivateProfileStringW(L"coop", L"password", L"", saved, 65, ini);
    Check(wcscmp(saved, L"fish4") == 0, "typed password is saved when Host is clicked");

    click("close");
    std::vector<unsigned> closed = Frame();
    Check(closed[360 * 1280 + 640] == plain[360 * 1280 + 640], "Close removes the panel");
    show(FALSE);
    std::vector<unsigned> level = Frame();
    Check(pixel(level, "open") == grey, "nothing is drawn in a level");

    static FriendTag sign;
    static bool signOn = true;
    sign.name = "TEST FRIEND";
    sign.health = 60;
    sign.eve = 85;
    sign.paused = true;
    sign.head[0] = 400;  // straight ahead, a little above the eyes
    sign.head[2] = 40;
    sign.camera.fov = 75;
    auto tag = reinterpret_cast<void (*)(bool (*)(FriendTag&))>(GetProcAddress(dll, "BsOverlayTag"));
    tag([](FriendTag& t) { t = sign; return signOn; });
    Frame();
    std::vector<unsigned> named = Frame("tag.bmp");
    auto count = [&](const std::vector<unsigned>& px, auto want) {
        int n = 0;
        for (int y = 150; y < 420; ++y)
            for (int x = 440; x < 840; ++x) {
                unsigned p = px[y * 1280 + x];
                n += want(static_cast<int>(p & 0xFF), static_cast<int>(p >> 8 & 0xFF), static_cast<int>(p >> 16 & 0xFF));
            }
        return n;
    };
    auto red = [](int r, int g, int b) { return r > 100 && g < r / 2 && b < r / 2; };
    auto blue = [](int r, int g, int b) { return b > 100 && r < b * 2 / 3 && g < b * 3 / 4; };
    auto widest = [&](auto want) {
        int most = 0;
        for (int y = 150; y < 420; ++y) {
            int n = 0;
            for (int x = 440; x < 840; ++x) {
                unsigned p = named[y * 1280 + x];
                n += want(static_cast<int>(p & 0xFF), static_cast<int>(p >> 8 & 0xFF), static_cast<int>(p >> 16 & 0xFF));
            }
            most = n > most ? n : most;
        }
        return most;
    };
    int reds = widest(red), blues = widest(blue);  // 60 and 85 percent of bars of one length
    Check(reds > 35 && abs(reds * 85 - blues * 60) < 85 * 3, "the friend's name has a health bar and an EVE bar, filled to match");
    signOn = false;
    std::vector<unsigned> unnamed = Frame();
    Check(count(unnamed, red) == 0 && count(unnamed, blue) == 0, "and they go away with the friend");
    signOn = true;
    sign.seen = false;
    Frame();
    Sleep(250);
    sign.metres = 17;
    Frame();
    Check(count(Frame("wall.bmp"), red) == 0, "no bars are drawn for a friend behind a wall");
    sign.life = 30;
    Frame();
    Sleep(250);
    Check(count(Frame(), red) != 0, "but a friend who is down can be found");
    Frame("tagdown.bmp");
    sign.life = 160;
    Frame("taghelp.bmp");
    sign.life = 0;
    sign.seen = true;
    sign.paused = false;
    sign.name = "A Much Longer Steam Name 2007";
    Sleep(250);
    Frame();
    Frame("taglong.bmp");
    sign.name = "TEST FRIEND";
    sign.paused = true;
    sign.camera.rotation[1] = 32768;
    std::vector<unsigned> behind = Frame();
    Check(count(behind, red) == 0, "no sign is drawn for a friend behind you");
    if (!plainLook) {
        Check(Frame("arrowback.bmp") != unnamed, "but an arrow is");
        sign.camera.rotation[1] = 16384;
        Frame(), Frame("arrowleft.bmp");
        sign.camera.rotation[1] = -12000;
        Frame(), Frame("arrowright.bmp");
        sign.elsewhere = true;
        Frame(), Frame("elsewhere.bmp");
        sign.elsewhere = false;
        sign.camera.rotation[1] = 0;
        Frame(), Frame("tagmetres.bmp");
    }
    // Reviving, both ways round.
    if (auto help = reinterpret_cast<void (*)(const HelpSign*)>(GetProcAddress(dll, "BsOverlayHelp"))) {
        signOn = false;
        std::vector<unsigned> empty = Frame();
        for (int kind : {HelpSign::Revive, HelpSign::Down, HelpSign::Helped, HelpSign::Watching}) {
            HelpSign h;
            h.kind = kind, h.name = "Test Friend", h.key = "E", h.percent = 60;
            help(&h);
            Frame();
            char file[16];
            sprintf_s(file, "help%d.bmp", kind);
            Check(Frame(file) != empty, "reviving is shown");
        }
        HelpSign none;
        help(&none);
        Sleep(6100);  // the plain words have gone, too
        Check(Frame() == empty, "and goes away");
        signOn = true;
    } else {
        Check(false, "the reviving sign can be tested");
    }
    // Bullets, flying every way across the view, below the sign.
    sign.camera.rotation[1] = 0;
    auto lit = [&](float x0, float y0, float x1, float y1) {
        sign.shots[0] = {{400, x0, y0}, {400, x1, y1}};
        sign.shotCount = 0;
        std::vector<unsigned> before = Frame();
        sign.shotCount = 1;
        std::vector<unsigned> after = Frame(x1 > x0 && y1 > y0 ? "shot.bmp" : nullptr);
        int n = 0;
        for (size_t i = 0; i < after.size(); ++i) n += after[i] != before[i];
        return n;
    };
    int across = lit(-100, -60, 100, -60), back = lit(100, -60, -100, -60), down = lit(0, -20, 0, -120), slant = lit(-100, -120, 60, -30);
    printf("      bullet pixels: %d %d %d %d\n", across, back, down, slant);
    {   // the friend's lightning, from the side and going away
        const std::vector<unsigned> before = (sign.shotCount = 0, Frame());
        const float hand[3] = {500, -200, -20}, off[3] = {0.5f, 0.86f, 0};
        sign.shotCount = BoltAt(hand, off, 0.3f, sign.shots, kMostStreaks, 1500);
        const std::vector<unsigned> after = Frame("bolt.bmp");
        int n = 0;
        for (size_t i = 0; i < after.size(); ++i) n += after[i] != before[i];
        printf("      lightning pixels: %d\n", n);
        Check(sign.shotCount > 20 && n > 3000, "the friend's lightning is easy to see");
        sign.shotCount = 0;
    }
    Check(across > 200 && back > 200 && down > 80 && slant > 150 && across < 6000, "a bullet's streak is drawn whichever way it flies");
    sign.camera.rotation[1] = 32768;
    Check(lit(-100, -60, 100, -60) == 0, "and not when it is behind you");
    sign.shotCount = 0;
    signOn = false;

    auto join = reinterpret_cast<void (*)(const JoinScreen*)>(GetProcAddress(dll, "BsOverlayJoin"));
    auto taken = reinterpret_cast<const char* (*)()>(GetProcAddress(dll, "BsOverlayCommand"));
    while (taken()) {}
    Sleep(1500);  // the pictures are read alongside
    const int middle = 360 * 1280 + 420;
    JoinScreen j;
    j.show = true;
    j.title = "JOINING FRIEND";
    j.line = "Downloading Hosty's level...  40%";
    j.percent = 40;
    j.button = "CANCEL";
    join(&j);
    Frame();
    Sleep(300);  // fades in
    std::vector<unsigned> joining = Frame("joining.bmp");
    Check(joining[middle] != plain[middle], "the joining screen is drawn");
    click("joinbutton");
    const char* said = taken();
    Check(said && !strcmp(said, "cancel"), "CANCEL cancels");
    j.error = true;
    j.title = "Failed to connect";
    j.line = "Your friend's game did not answer. Both of you: check your internet.";
    j.note = "Error BC-09   (details are in bscoop.log)";
    j.percent = -1;
    j.button = "OK";
    join(&j);
    Frame();
    Sleep(300);
    Frame("failed.bmp");
    SendMessageW(window, WM_KEYDOWN, VK_RETURN, 1);
    said = taken();
    Check(said && !strcmp(said, "dismiss"), "Enter closes an error");
    j.error = false;
    join(new JoinScreen());
    auto lobby = reinterpret_cast<void (*)(const LobbyScreen*)>(GetProcAddress(dll, "BsOverlayLobby"));
    auto friends = reinterpret_cast<void (*)(const FriendsScreen*)>(GetProcAddress(dll, "BsOverlayFriends"));
    auto picture = reinterpret_cast<void (*)(uint64_t, int, int, const unsigned*)>(GetProcAddress(dll, "BsOverlayPicture"));
    if (!plainLook) {
        std::vector<unsigned> face(64 * 64);
        for (unsigned i = 0; i < face.size(); ++i) face[i] = 0xFF000000 | (i % 64 * 4) | (i / 64 * 4) << 8 | 0x500000;
        picture(1, 64, 64, face.data());
        picture(103, 64, 64, face.data());
        LobbyScreen l;
        l.show = l.host = l.saved = true;
        l.me = "Hosty", l.meId = 1, l.password = "little-fish", l.line = "Invite a friend, or tell them the password.";
        lobby(&l);
        Frame();
        Check(Frame("lobby.bmp") != plain, "the lobby is drawn");
        auto pressed = [&](const char* id, const char* want) {
            while (taken()) {}
            click(id);
            const char* got = taken();
            Check(got && !strcmp(got, want), want);
        };
        pressed("newgame", "newgame");
        pressed("continue", "continue");
        pressed("loadgame", "loadgame");
        pressed("leavelobby", "leavelobby");
        SendMessageW(window, WM_KEYDOWN, VK_ESCAPE, 1);
        Check(!taken(), "Escape does not leave the lobby by itself");
        auto key = [&](WPARAM k) { SendMessageW(window, WM_KEYDOWN, k, 1 | static_cast<LPARAM>(MapVirtualKeyW(static_cast<UINT>(k), 0)) << 16); };
        key(VK_DOWN);
        key(VK_RETURN);
        Check(!taken(), "choosing the password row only starts typing");
        for (char c : {'F', 'I', 'S', 'H', '7', '8'}) key(c);
        key(VK_BACK);
        Frame();
        Frame("lobby_typing.bmp");
        key(VK_ESCAPE);
        Check(!taken(), "Escape keeps the old password");
        key(VK_RETURN);
        key(VK_RETURN);
        Check(!taken(), "an empty one is not taken");
        click("password");
        for (char c : {'F', 'I', 'S', 'H', '7'}) key(c);
        key(VK_RETURN);
        const char* word = taken();
        Check(word && !_stricmp(word, "password:fish7"), "a new password goes to the mod");
        key(VK_DOWN);
        key(VK_RETURN);
        const char* first = taken();
        Check(first && !strcmp(first, "invite"), "the arrow keys go round");
        l.friendIn = true, l.friendName = "Guesty McGuestface the Third", l.friendId = 2, l.line = "Pick how to start. You go in together.";
        lobby(&l);
        Frame();
        Frame("lobby2.bmp");
        l.host = false, l.line = "Waiting for Hosty to start the game...";
        lobby(&l);
        Frame();
        Frame("lobby3.bmp");
        FriendsScreen f;
        f.show = true;
        const char* names[] = {"Atlas", "Brigid", "Dr. Steinman", "Sander C.", "Peach W", "A Very Long Steam Name That Does Not Fit In One Row At All", "\xE3\x82\xA2\xE3\x83\x88", "Andrew", "Bill", "Julie", "Diane"};
        for (int i = 0; i < 11; ++i) f.rows.push_back({100ull + i, names[i], i < 2 ? 4 : i < 4 ? 3 : i < 7 ? 2 : i < 8 ? 1 : 0, i == 1});
        friends(&f);
        Frame();
        Check(Frame("friends.bmp") != plain, "the friend list is drawn over it");
        pressed("row2", "invite:102");
        pressed("steam", "steam");
        SendMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-120)), 0);
        pressed("row0", "invite:102");
        for (char c : {'D', 'I', 'A'}) SendMessageW(window, WM_KEYDOWN, c, 1);
        Frame("friends2.bmp");
        pressed("row0", "invite:110");
        SendMessageW(window, WM_KEYDOWN, VK_ESCAPE, 1);
        const char* closes = taken();
        Check(closes && !strcmp(closes, "closefriends"), "Escape closes the list");
        friends(new FriendsScreen());
        lobby(new LobbyScreen());
        Check(Frame()[middle] == plain[middle], "both go away");
    }
    j.blocking = false;
    join(&j);
    Frame();
    std::vector<unsigned> strip = Frame("strip.bmp");
    Check(strip[middle] == plain[middle] && strip[640 * 1280 + 400] != plain[640 * 1280 + 400],
          "while the level loads there is only a strip at the bottom");
    SendMessageW(window, WM_KEYDOWN, VK_ESCAPE, 1);
    Check(!taken(), "and keys go to the game");
    join(new JoinScreen());
    Check(Frame()[640 * 1280 + 400] == plain[640 * 1280 + 400], "then it goes away");

    auto open = reinterpret_cast<void (*)()>(GetProcAddress(dll, "BsOverlayOpen"));
    open();  // what the game's CO-OP entry does, with the floating button gone
    Frame();
    std::vector<unsigned> fromMenu = Frame();
    Check(fromMenu[360 * 1280 + 640] != plain[360 * 1280 + 640], "the menu entry opens the panel");

    printf("%d failure(s)\n", failures);
    return failures;
}
