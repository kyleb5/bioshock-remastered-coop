// The CO-OP entry without changing the game's files: the mod keeps its own copy of the menu
// beside it, and the game is given that one when it opens its own.
#pragma once
#include <windows.h>

// Makes the copy, once. False: this menu is not one the mod knows, and stays as it is.
bool OwnMenuPrepare(HMODULE self, const wchar_t* gamesMenu, const wchar_t* copy);
// From the first moment, as the game reads its menu early. Loads and waits for nothing, so it may be
// called while the DLL is being loaded. "ask" is called once, by the game's thread, when it opens its menu.
void OwnMenuServe(void (*ask)());
