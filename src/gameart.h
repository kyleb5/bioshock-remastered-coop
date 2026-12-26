#pragma once
// The game's own menu pictures and lettering, read from the player's copy of the
// game (ContentBaked/pc/FlashMovies). Nothing of the game's is shipped with the mod.
#include <cstdint>
#include <string>
#include <vector>

struct ArtPicture {
    int w = 0, h = 0;
    bool alpha = true;            // BC3; otherwise BC1
    std::vector<uint8_t> blocks;  // empty: not found
};
enum ArtId { kArtLoading, kArtPhoto, kArtFrame, kArtGlow, kArtButton, kArtButtonLit, kArtTubes, kArtCase, kArtCount };
enum ArtFont { kTitleFont, kButtonFont, kTextFont, kArtFontCount };

void ArtLoad(const wchar_t* folder);  // on a thread of its own; once
bool ArtReady();                      // everything above was found
const ArtPicture& ArtGet(ArtId id);   // only once ready

struct Letters { int w = 0, h = 0; std::vector<uint8_t> cover; };
// Text in one of the game's fonts, wrapped at `most` pixels (0: one line) and centred.
Letters ArtText(ArtFont font, const std::wstring& text, float size, int most = 0);

// Fills closed outlines (even-odd) into `out`, smoothly. x0,y0,x1,y1 for each edge.
struct Edge { float x0, y0, x1, y1; };
void FillEdges(const std::vector<Edge>& edges, int w, int h, std::vector<uint8_t>& out);
