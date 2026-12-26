#pragma once
// Glue between the mod, the Steam connection and the two-player session.
// All calls come from the mod thread unless noted.
#include <windows.h>
#include <string>

void CoopWatch(const wchar_t* iniPath);  // once the game is running its own code; before CoopInit
void CoopInit();                         // once the game has started Steam
void CoopCommand(const char* what);  // "host", "join", "invite", "leave"
void CoopTick();

