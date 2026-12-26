// Offline look at face.h: face.exe in.bin out.bin kind, both the head's part of the picture in BC1 blocks.
#include "../src/face.h"
#include <cstdio>
#include <cstdlib>
int main(int, char** a)
{
    std::vector<uint8_t> s[face::kSizes];
    FILE* f = nullptr;
    if (fopen_s(&f, a[1], "rb")) return 1;
    for (int k = 0; k < face::kSizes; ++k) s[k].resize((face::kWide >> k) / 4 * ((face::kHigh >> k) / 4) * 8), fread(s[k].data(), 1, s[k].size(), f);
    fclose(f);
    face::Paint(static_cast<face::Kind>(atoi(a[3])), s, 0, face::kSizes);
    if (fopen_s(&f, a[2], "wb")) return 1;
    for (auto& v : s) fwrite(v.data(), 1, v.size(), f);
    fclose(f);
}
