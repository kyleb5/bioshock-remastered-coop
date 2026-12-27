// The lobby and the friend list, drawn in the game's own look. Only for
// overlay.cpp, whose drawing it uses. Sizes are for a screen 1080 lines high,
// counted from the middle of the screen across and from its top down.
std::mutex g_roomLock;
LobbyScreen g_lobby;                      // these, under g_roomLock
FriendsScreen g_friends;
struct NewPicture { int w, h; std::vector<uint32_t> px; };
std::map<uint64_t, NewPicture> g_newFaces;
std::deque<std::string> g_asked;          // what was pressed, for the mod's thread
std::atomic<bool> g_lobbyShown{false}, g_friendsShown{false};
std::map<uint64_t, Image> g_faces;        // the drawing thread's

// The window's thread and the drawing are one and the same, so no lock for these.
std::wstring g_search;
int g_friendAt = 0, g_scroll = 0;     // the lit row; the first row shown
std::string g_picked;                 // the lit button
std::atomic<bool> g_pickAgain{false}; // the lobby has just opened
std::wstring g_newWord;               // the password being typed
bool g_wording = false;

bool Rooms() { return g_lobbyShown || g_friendsShown; }

struct Spot { std::string id; std::wstring label; float x, y, w, h; };
constexpr int kRows = 7;
constexpr float kRowTop = 330, kRowStep = 72, kRowW = 860;

RECT On(const Spot& s)
{
    float mid = g_width / 2.0f;
    return {static_cast<LONG>(mid + s.x * g_unit), static_cast<LONG>(s.y * g_unit), static_cast<LONG>(mid + (s.x + s.w) * g_unit),
            static_cast<LONG>((s.y + s.h) * g_unit)};
}

std::vector<Spot> LobbySpots(const LobbyScreen& l)
{
    std::vector<Spot> out;
    float y = 640;
    auto add = [&](const char* id, const wchar_t* label) { out.push_back({id, label, -235, y, 470, 51}), y += 60; };
    if (l.host) {
        if (!l.friendIn) out.push_back({"password", L"", -300, 582, 600, 44}), add("invite", L"INVITE A FRIEND");
        add("newgame", L"NEW GAME");
        if (l.saved) add("continue", L"CONTINUE");
        if (l.saved) add("loadgame", L"LOAD GAME FROM SAVE");
    }
    add("leavelobby", L"LEAVE");
    return out;
}

// Which button is lit. By name, for the list changes when the friend comes in.
int Lit(const std::vector<Spot>& spots)
{
    if (g_pickAgain.exchange(false)) g_picked.clear(), g_wording = false;
    for (size_t i = 0; i < spots.size(); ++i) if (spots[i].id == g_picked) return static_cast<int>(i);
    return spots.size() > 1 && spots[0].id == "password" ? 1 : 0;
}

// The letter a key gives, or 0.
wchar_t Typed(WPARAM key, LPARAM info)
{
    BYTE keys[256] = {};
    wchar_t out[4] = {};
    GetKeyboardState(keys);
    return ToUnicode(static_cast<UINT>(key), (info >> 16) & 0xFF, keys, out, 4, 0) == 1 && out[0] >= L' ' ? out[0] : 0;
}

std::wstring Lower(std::wstring s)
{
    if (!s.empty()) CharLowerBuffW(&s[0], static_cast<DWORD>(s.size()));
    return s;
}

std::vector<FriendRow> Matching(const FriendsScreen& f)
{
    std::vector<FriendRow> out;
    std::wstring want = Lower(g_search);
    for (const FriendRow& r : f.rows)
        if (want.empty() || Lower(Wide(r.name)).find(want) != std::wstring::npos) out.push_back(r);
    return out;
}

void KeepInList(int count)
{
    g_friendAt = (std::max)(0, (std::min)(g_friendAt, count - 1));
    g_scroll = (std::max)(0, (std::min)(g_scroll, count - kRows));
}

Spot RowSpot(int i) { return {"", L"", -kRowW / 2, kRowTop + kRowStep * i, kRowW, kRowStep - 8}; }
std::vector<Spot> FriendsSpots()
{
    return {{"steam", L"OPEN STEAM", -390, 872, 380, 51}, {"closefriends", L"BACK", 10, 872, 380, 51}};
}

void AskFor(const std::string& what)
{
    std::lock_guard<std::mutex> hold(g_roomLock);
    if (g_asked.size() < 20) g_asked.push_back(what);
}

// Mouse and keys while one of the two is up. All of them end here.
void RoomInput(UINT m, WPARAM wp, LPARAM lp)
{
    LobbyScreen l;
    FriendsScreen f;
    {
        std::lock_guard<std::mutex> hold(g_roomLock);
        l = g_lobby;
        f = g_friends;
    }
    const bool list = g_friendsShown;
    std::vector<Spot> spots = list ? FriendsSpots() : LobbySpots(l);
    std::vector<FriendRow> rows;
    if (list) rows = Matching(f), KeepInList(static_cast<int>(rows.size()));
    const int count = static_cast<int>(rows.size());
    auto inside = [&](const Spot& s) { RECT r = On(s); return PtInRect(&r, g_mouse) != FALSE; };
    if (g_wording && (list || !l.host || l.friendIn)) g_wording = false;
    if (g_wording && m == WM_KEYDOWN) {
        const wchar_t c = Typed(wp, lp);
        if (wp == VK_ESCAPE) g_wording = false;
        else if (wp == VK_RETURN) {
            if (lp & (1 << 30)) return;  // still held from choosing the row
            std::string word = "password:";
            for (wchar_t letter : g_newWord) word += static_cast<char>(letter);  // printable ASCII only
            if (!g_newWord.empty()) AskFor(word);
            g_wording = false;
        } else if (wp == VK_BACK) {
            if (!g_newWord.empty()) g_newWord.pop_back();
        } else if (c > 0x20 && c < 0x7F && g_newWord.size() < 24) g_newWord += c;
        return;
    }
    auto choose = [&](const std::string& id) {
        g_wording = id == "password" && !list;
        if (g_wording) g_newWord.clear();
        else AskFor(id);
    };
    if (m == WM_MOUSEWHEEL && list) {
        g_scroll -= GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 2 : -2;
        KeepInList(count);
    } else if (m == WM_MOUSEMOVE) {
        for (size_t i = 0; i < spots.size(); ++i) if (inside(spots[i])) g_picked = spots[i].id;
        for (int i = 0; i < kRows && g_scroll + i < count; ++i) if (inside(RowSpot(i))) g_friendAt = g_scroll + i;
    } else if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) {
        for (const Spot& s : spots) if (inside(s)) return choose(s.id);
        g_wording = false;
        for (int i = 0; i < kRows && g_scroll + i < count; ++i)
            if (inside(RowSpot(i))) return AskFor("invite:" + std::to_string(rows[g_scroll + i].id));
    } else if (m == WM_KEYDOWN) {
        const bool fresh = !(lp & (1 << 30));
        const int step = wp == VK_DOWN ? 1 : wp == VK_UP ? -1 : 0;
        if (list) {
            if (step) {
                g_friendAt += step;
                KeepInList(count);
                if (g_friendAt < g_scroll) g_scroll = g_friendAt;
                if (g_friendAt >= g_scroll + kRows) g_scroll = g_friendAt - kRows + 1;
            } else if (wp == VK_ESCAPE) {
                if (fresh) AskFor("closefriends");
            } else if (wp == VK_RETURN) {
                if (fresh && count) AskFor("invite:" + std::to_string(rows[g_friendAt].id));
            } else if (wp == VK_BACK) {
                if (!g_search.empty()) g_search.pop_back();
                g_scroll = g_friendAt = 0;
            } else {
                const wchar_t c = Typed(wp, lp);
                if (c && g_search.size() < 24) g_search += c, g_scroll = g_friendAt = 0;
            }
        } else if (!spots.empty()) {
            const int n = static_cast<int>(spots.size());
            int lit = ((Lit(spots) + step) % n + n) % n;
            if (wp == VK_ESCAPE) lit = n - 1;  // only lit: one key must not throw the friend out
            g_picked = spots[lit].id;
            if (wp == VK_RETURN && fresh) choose(g_picked);
        }
    }
}

// ---- drawing ----

// The text, cut short to fit.
std::wstring Short(ArtFont font, std::wstring text, float size, float most)
{
    static std::map<std::wstring, std::wstring> shortened;
    if (shortened.size() > 2000) shortened.clear();
    std::wstring key = std::to_wstring(static_cast<int>(most)) + L"|" + std::to_wstring(static_cast<int>(size)) + text;
    auto known = shortened.find(key);
    if (known != shortened.end()) text = known->second;
    else if (most > 0) {
        std::wstring cut = text;
        while (cut.size() > 1 && ArtText(font, cut + (cut.size() < text.size() ? L"..." : L""), size).w > most) cut.pop_back();
        if (cut.size() < text.size()) cut += L"...";
        text = shortened[key] = cut;
    }
    return text;
}

// Text with its left side at x.
void SayFrom(Line& l, ArtFont font, std::wstring text, float x, float y, float size, Colour colour, float most = 0)
{
    if (most > 0) text = Short(font, text, size, most);
    if (l.text != text || l.size != size || !l.image.view) {
        float fade = g_fade;
        g_fade = 0;
        Say(l, font, text, 0, 0, size, colour);  // to have it measured
        g_fade = fade;
    }
    Say(l, font, text, x + l.image.w / 2.0f, y, size, colour);
}

void Face(uint64_t id, const std::wstring& name, float x, float y, float size, bool empty, Line& letter)
{
    float t = (std::max)(1.0f, std::floor(2 * g_unit));
    Fill(x - t, y - t, size + 2 * t, size + 2 * t, empty ? Colour{0.42f, 0.33f, 0.18f} : kGold);
    Fill(x, y, size, size, {0.10f, 0.07f, 0.05f});
    auto it = g_faces.find(id);
    if (!empty && it != g_faces.end() && it->second.view) return Put(it->second, x, y, size, size);
    std::wstring first = empty ? L"?" : name.empty() ? L"" : name.substr(0, 1);
    if (!first.empty()) CharUpperW(&first[0]), Say(letter, kTitleFont, first, x + size / 2, y + size * 0.16f, size * 0.62f, empty ? kPale : kGold);
}

void Brackets(float l, float top, float r, float low)
{
    float t = (std::max)(1.0f, std::floor(3 * g_unit)), arm = 22 * g_unit;
    for (float x : {l, r - t}) Fill(x, top, t, low - top, kGold);
    for (float y : {top, low - t}) Fill(l, y, arm, t, kGold), Fill(r - arm, y, arm, t, kGold);
}

void DrawSpots(const std::vector<Spot>& spots, int lit, Line* labels)
{
    for (size_t i = 0; i < spots.size(); ++i) {
        RECT r = On(spots[i]);
        float x = static_cast<float>(r.left), y = static_cast<float>(r.top), w = static_cast<float>(r.right - r.left), h = static_cast<float>(r.bottom - r.top);
        Plate(g_art[static_cast<int>(i) == lit ? kArtButtonLit : kArtButton], x, y, w, h);
        Say(labels[i], kButtonFont, spots[i].label, x + w / 2, y + h / 2 - 17 * g_unit, 27 * g_unit, {0.98f, 0.87f, 0.62f});
    }
}

void DrawLobby(const LobbyScreen& l)
{
    static Line title, line, names[2], words[2], letters[2], secret, change, labels[6];
    const float u = g_unit, mid = g_width / 2.0f;
    Put(g_art[kArtLoading], 0, 0, static_cast<float>(g_width), static_cast<float>(g_height));
    Fill(mid - 520 * u, 96 * u, 1040 * u, 888 * u, {0.05f, 0.03f, 0.03f, 0.93f});
    Brackets(mid - 520 * u, 96 * u, mid + 520 * u, 984 * u);
    Say(title, kTitleFont, L"CO-OP LOBBY", mid, 118 * u, 60 * u, kGold);
    Fill(mid - 260 * u, 196 * u, 520 * u, 3 * u, kGold);
    for (int i = 0; i < 2; ++i) {
        const bool here = i == 0 || l.friendIn;
        float x = mid + (i ? 30 : -450) * u, y = 250 * u, w = 420 * u, h = 270 * u, face = 128 * u;
        Fill(x, y, w, h, {0.14f, 0.10f, 0.07f, 0.85f});
        Brackets(x, y, x + w, y + h);
        std::wstring name = here ? Wide(i ? l.friendName : l.me) : L"";
        Face(i ? l.friendId : l.meId, name, x + (w - face) / 2, y + 26 * u, face, !here, letters[i]);
        Say(names[i], kButtonFont, here ? Short(kButtonFont, name, 32 * u, w - 40 * u) : L"EMPTY", x + w / 2, y + 168 * u, 32 * u, here ? kPaper : kPale);
        const bool hosting = (i == 0) == l.host;
        Say(words[i], kTextFont, !here ? L"Waiting for a friend..." : hosting ? L"Host" : L"Ready", x + w / 2, y + 216 * u, 24 * u,
            here ? kGold : kPale);
    }
    std::vector<Spot> spots = LobbySpots(l);
    int lit = Lit(spots);
    const bool field = spots[0].id == "password", typing = field && g_wording;
    Say(line, kTextFont, typing ? L"Type a new password, then press Enter. Esc keeps the old one." : Wide(l.line), mid, 534 * u, 28 * u, kPaper,
        static_cast<int>(900 * u));
    if (field) {
        RECT r = On(spots[0]);
        const float x = static_cast<float>(r.left), y = static_cast<float>(r.top), w = static_cast<float>(r.right - r.left),
                    h = static_cast<float>(r.bottom - r.top), rim = (std::max)(1.0f, std::floor(2 * u));
        const bool on = lit == 0 || typing;
        Fill(x, y, w, h, on ? kGold : Colour{0.42f, 0.33f, 0.18f});
        Fill(x + rim, y + rim, w - 2 * rim, h - 2 * rim, on ? Colour{0.24f, 0.16f, 0.07f} : Colour{0.10f, 0.07f, 0.05f});
        const bool blink = GetTickCount64() / 500 % 2 != 0;
        SayFrom(secret, kTextFont, L"Password:  " + (typing ? g_newWord + (blink ? L"_" : L"") : Wide(l.password)), x + 16 * u, y + 8 * u, 24 * u,
                kPaper, 440 * u);
        if (!typing) Say(change, kButtonFont, L"CHANGE", x + w - 64 * u, y + 8 * u, 22 * u, on ? kPaper : kGold);
        spots.erase(spots.begin());
        --lit;
    }
    DrawSpots(spots, lit, labels);
}

const wchar_t* StateWord(int state)
{
    static const wchar_t* const words[] = {L"Offline", L"Away", L"Online", L"In another game", L"Playing BioShock"};
    return words[state < 0 || state > 4 ? 0 : state];
}

void DrawFriends(const FriendsScreen& f)
{
    static Line title, line, search, names[kRows], words[kRows], letters[kRows], asks[kRows], labels[2];
    const float u = g_unit, mid = g_width / 2.0f;
    Fill(0, 0, static_cast<float>(g_width), static_cast<float>(g_height), {0, 0, 0, 0.80f});
    Fill(mid - 480 * u, 96 * u, 960 * u, 850 * u, {0.07f, 0.05f, 0.04f, 0.94f});
    Brackets(mid - 480 * u, 96 * u, mid + 480 * u, 946 * u);
    Say(title, kTitleFont, L"INVITE A FRIEND", mid, 118 * u, 54 * u, kGold);
    std::vector<FriendRow> rows = Matching(f);
    const int count = static_cast<int>(rows.size());
    KeepInList(count);

    float x = mid - kRowW / 2 * u, y = 232 * u, w = kRowW * u, h = 54 * u, rim = (std::max)(1.0f, std::floor(2 * u));
    Fill(x, y, w, h, kGold);
    Fill(x + rim, y + rim, w - 2 * rim, h - 2 * rim, {0.10f, 0.07f, 0.05f});
    const bool blink = GetTickCount64() / 500 % 2 != 0;
    SayFrom(search, kTextFont, g_search.empty() ? L"Type a name to search" : g_search + (blink ? L"_" : L""), x + 20 * u, y + 11 * u, 26 * u,
            g_search.empty() ? kPale : kPaper);

    if (!count) Say(line, kTextFont, !f.note.empty() ? Wide(f.note) : f.rows.empty() ? L"No Steam friends found." : L"Nobody by that name.", mid, 520 * u, 28 * u, kPale, static_cast<int>(800 * u));
    for (int i = 0; i < kRows && g_scroll + i < count; ++i) {
        const FriendRow& r = rows[g_scroll + i];
        RECT at = On(RowSpot(i));
        float rx = static_cast<float>(at.left), ry = static_cast<float>(at.top), rw = static_cast<float>(at.right - at.left), rh = static_cast<float>(at.bottom - at.top);
        const bool lit = g_scroll + i == g_friendAt;
        Fill(rx, ry, rw, rh, lit ? Colour{0.36f, 0.24f, 0.10f, 0.95f} : Colour{0.14f, 0.10f, 0.07f, 0.85f});
        if (lit) Fill(rx, ry, 4 * u, rh, kGold);
        std::wstring name = Wide(r.name);
        const float face = 52 * u, pale = r.state ? 1.0f : 0.6f;
        Face(r.id, name, rx + 16 * u, ry + (rh - face) / 2, face, false, letters[i]);
        SayFrom(names[i], kTextFont, name, rx + 88 * u, ry + 4 * u, 27 * u, {kPaper.r * pale, kPaper.g * pale, kPaper.b * pale}, 520 * u);
        SayFrom(words[i], kTextFont, StateWord(r.state), rx + 88 * u, ry + 35 * u, 20 * u,
                r.state == 4 ? kGold : r.state >= 2 ? Colour{0.62f, 0.78f, 0.55f} : kPale);
        Say(asks[i], kButtonFont, r.invited ? L"INVITED" : L"INVITE", rx + rw - 90 * u, ry + rh / 2 - 15 * u, 24 * u, r.invited ? kPale : lit ? kPaper : kGold);
    }
    if (count > kRows) {
        float tall = (kRowStep * kRows - 8) * u, part = tall * kRows / count, top = kRowTop * u + (tall - part) * g_scroll / (count - kRows);
        Fill(mid + (kRowW / 2 + 10) * u, kRowTop * u, 8 * u, tall, {0.20f, 0.15f, 0.09f});
        Fill(mid + (kRowW / 2 + 10) * u, top, 8 * u, part, kGold);
    }
    std::vector<Spot> spots = FriendsSpots();
    int over = -1;
    for (int i = 0; i < 2; ++i) {
        RECT r = On(spots[i]);
        if (PtInRect(&r, g_mouse)) over = i;
    }
    DrawSpots(spots, over, labels);
}

void DrawRooms()
{
    std::map<uint64_t, NewPicture> fresh;
    LobbyScreen l;
    FriendsScreen f;
    {
        std::lock_guard<std::mutex> hold(g_roomLock);
        fresh.swap(g_newFaces);
        l = g_lobby;
        f = g_friends;
    }
    for (auto& p : fresh) Upload(g_faces[p.first], p.second.w, p.second.h, p.second.px.data());
    if (g_friendsShown) DrawFriends(f);
    else if (g_lobbyShown) DrawLobby(l);
}
