#pragma once
// The mod's own Co-op button and panel, drawn over the game with Direct3D 11.
#include "friendtag.h"

#include <windows.h>
#include <string>

bool OverlayStart(const wchar_t* iniPath);  // hooks the game's frame; safe to repeat
void OverlayShowButton(bool show);          // true on the main menu, false in a level
void OverlaySetStatus(const char* text);
const char* OverlayTakeCommand();           // "host", "join", "invite", "leave" or null
void OverlayOpen();                          // opens the panel on the next frame
// For the CO-OP page in the game's own menu, which draws nothing of ours.
void OverlayMenuChoose(const char* what);
void OverlayMenuText(int page, std::string& password, std::string& status);
bool OverlayWantsInput();                   // true while the panel is open
void OverlayHookDirectInput(void* directInput);  // lets the panel block game input
bool OverlayPoint(const char* control, int* x, int* y);  // for the test program
// Asked on every frame for the friend's sign; false shows none.
void OverlaySetTagSource(bool (*source)(FriendTag&));
// Reviving, as it is shown to either player.
struct HelpSign {
    enum Kind { None, Revive, Down, Helped, Watching };
    int kind = None;
    std::string name;  // the friend's
    std::string key;   // to hold, for Revive
    int percent = 0;   // done, or for Down: time left
    std::string held;  // in the friend's hands, for Watching
};
void OverlaySetHelp(const HelpSign& s);
// The screen shown while joining a friend, and when that fails.
struct JoinScreen {
    bool show = false, error = false;
    bool blocking = true;  // in the middle, with a button; otherwise a strip at the bottom
    int percent = -1;      // a bar, when 0 or more
    std::string title, line, note, button;
};
void OverlaySetJoin(const JoinScreen& screen);  // its button gives "cancel" or "dismiss"
void OverlayNotice(const char* text);           // a few seconds at the top of the screen
bool OverlaySteamAwake();  // Steam's own overlay can be asked to open; any thread
