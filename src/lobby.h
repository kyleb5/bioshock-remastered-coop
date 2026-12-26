#pragma once
// One-shot check: can the mod create a Steam lobby from inside the game?
// The lobby is private (nobody can find it) and is left immediately.
void LobbyTestStart();
void LobbyTestPoll();  // call regularly until the result is logged
