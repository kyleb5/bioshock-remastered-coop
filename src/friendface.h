#pragma once
// While the friend's body is in the level: gives its model a living face (see
// face.h) in the graphics card's copy only. No file of the game is touched.
struct ID3D11Device;
struct ID3D11DeviceContext;
void FriendFaceWatch(ID3D11Device* any);  // once, before the game makes its pictures
void FriendFaceFrame(ID3D11Device* device, ID3D11DeviceContext* context);  // before each frame is shown; null until the overlay draws
