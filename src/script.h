#pragma once
// Calling the game's own functions, native or script, on the game's thread.
#include <windows.h>
#include <cstdint>
#include <cstring>

// Unreal script byte codes, used to hand arguments to a function.
enum : uint8_t {
    kNothing = 0x0B, kEndParms = 0x16, kInt = 0x1D, kFloat = 0x1E, kText = 0x1F, kObject = 0x20, kName = 0x21,
    kRotation = 0x22, kVector = 0x23, kByte = 0x24, kTrue = 0x27, kFalse = 0x28
};

struct Code {
    uint8_t bytes[224];
    int size = 0;
    Code& Op(uint8_t op) { bytes[size++] = op; return *this; }
    Code& Raw(const void* p, int n) { memcpy(bytes + size, p, n); size += n; return *this; }
    Code& Object(uint32_t o) { return Op(kObject).Raw(&o, 4).Raw("\0\0\0\0", 4); }
    Code& Int(int v) { return Op(kInt).Raw(&v, 4); }
    Code& Float(float v) { return Op(kFloat).Raw(&v, 4); }
    Code& Name(int n) { return Op(kName).Raw(&n, 4).Raw("\0\0\0\0", 4); }
    Code& Vector(const float v[3]) { return Op(kVector).Raw(v, 12); }
    Code& Rotator(const int r[3]) { return Op(kRotation).Raw(r, 12); }
    Code& Byte(uint8_t v) { return Op(kByte).Op(v); }
    Code& Bool(bool v) { return Op(v ? kTrue : kFalse); }
    Code& Text(const char* s) { int n = static_cast<int>(strlen(s)) + 1; return n > 128 ? Op(kNothing) : Op(kText).Raw(s, n); }
};

using ScriptExec = void(__thiscall*)(void* object, void* frame, void* result);

// The engine's stack frame, as far as the argument reader looks into it.
void Run(ScriptExec fn, uint32_t object, Code& code, void* result);

// Any function of an object by its name's number, as script code would call it.
// Results of up to 256 bytes are written. False if the object has no such function.
bool ScriptLoad(uint8_t* base);
bool ScriptHas(uint32_t object, int name);
bool ScriptCall(uint32_t object, int name, const Code& args, void* result = nullptr);
// The call going on, for the log when one goes wrong; 0 when there is none.
extern uint32_t g_callingOn;
extern int g_calling;

// Sets something for as long as it lives, also when a fault ends it early.
template <class T> struct Meanwhile {
    T& what;
    T before;
    Meanwhile(T& w, T now) : what(w), before(w) { w = now; }
    ~Meanwhile() { what = before; }
    Meanwhile(const Meanwhile&) = delete;
    Meanwhile& operator=(const Meanwhile&) = delete;
};
