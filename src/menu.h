#pragma once
// The mod's side of the CO-OP page that tools/add_menu.py builds into the
// game's menu. The page sends "FSCommand:BsCoop"; the game passes every
// FSCommand through one function pointer, which the mod wraps. Text goes back
// through the menu library's own set_variable.
#include <windows.h>
#include <string>

// Finds the handler pointer in a loaded game image. Null if the code differs.
void** FindMenuSlot(const unsigned char* image, size_t size);
// Finds set_variable(path, text) in the image. Null if the code differs.
void* FindSetVariable(const unsigned char* image, size_t size);

struct MenuPage {
    void (*choose)(const char* what);                             // "host", "join", "password", ...
    void (*text)(int page, std::string& password, std::string& status);  // page 2 hosting, 3 joining
};
void MenuSetPage(const MenuPage& page);
void MenuSetSetter(void* setVariable);  // for the test program
bool MenuHooked();  // the game has set up its menus, and so its drawing
void MenuHookTick();        // installs the listener once the game has set its own
void MenuSetGuest(bool guest);
void MenuSetMate(bool mate);  // a friend is in the game: INVITE FRIEND becomes GO TO FRIEND
bool MenuSaysMate();          // what the pause menu that is up was told, whatever happened since
// Has the start screen do something: "continue", "new" and "load" choose its own
// entries; "fresh0" to "fresh3" start a new game at once on that difficulty.
void MenuGo(const char* what);
void MenuFresh(int level);  // the same new game, but also with the start screen covered by a box of the game's own
void MenuOnFrame();         // from the game's own thread
bool MenuStartScreen();  // it is up
int MenuNewGame();       // once, when the player starts a new game: its difficulty; otherwise -1
bool MenuOnMain();          // the main menu is up, not a loading screen
bool MenuPageWorks();        // true once the CO-OP page has been open
bool MenuPageShowing();      // true while it is open
