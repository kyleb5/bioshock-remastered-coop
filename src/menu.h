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
void MenuHookTick();         // installs the listener once the game has set its own
bool MenuPageWorks();        // true once the CO-OP page has been open
bool MenuPageShowing();      // true while it is open
