#include "script.h"

namespace {

using FindFunction = uint32_t(__thiscall*)(void* object, int global, int name, int number);
FindFunction g_find = nullptr;
ScriptExec g_virtual = nullptr;

void __fastcall NoOutput(void*, void*, const void*, int) {}

}  // namespace

void Run(ScriptExec fn, uint32_t object, Code& code, void* result)
{
    static void* quiet[8] = {&NoOutput, &NoOutput, &NoOutput, &NoOutput, &NoOutput, &NoOutput, &NoOutput, &NoOutput};
    struct { void* table; uint32_t node, object; uint8_t* code; uint8_t* locals; uint32_t spare[8]; } frame = {};
    static uint8_t locals[64];
    frame.table = quiet;
    frame.object = object;
    frame.code = code.bytes;
    frame.locals = locals;
    code.Op(kEndParms);
    fn(reinterpret_cast<void*>(object), &frame, result);
}

bool ScriptLoad(uint8_t* base)
{
    // UObject::FindFunction, and the byte code that calls a function by name.
    static const uint8_t find[] = {0x55, 0x8B, 0xEC, 0x8B, 0x55, 0x10, 0x56, 0x57, 0x8B, 0xF9};
    static const uint8_t call[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x56, 0x57, 0x8B, 0x7D};
    __try {
        if (memcmp(base + 0x6E5770, find, sizeof find) || memcmp(base + 0x7190A0, call, sizeof call)) return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    g_find = reinterpret_cast<FindFunction>(base + 0x6E5770);
    g_virtual = reinterpret_cast<ScriptExec>(base + 0x7190A0);
    return true;
}

bool ScriptHas(uint32_t object, int name)
{
    return g_find && object && name > 0 && g_find(reinterpret_cast<void*>(object), 0, name, 0) != 0;
}

uint32_t g_callingOn = 0;
int g_calling = 0;
bool ScriptCall(uint32_t object, int name, const Code& args, void* result)
{
    if (!ScriptHas(object, name)) return false;
    static uint8_t spare[256];
    if (!result) memset(spare, 0, sizeof spare), result = spare;
    Code c;
    c.Raw(&name, 4).Raw("\0\0\0\0", 4).Raw(args.bytes, args.size);
    const uint32_t outerOn = g_callingOn;  // a call can lead to another one
    const int outer = g_calling;
    g_callingOn = object, g_calling = name;
    Run(g_virtual, object, c, result);
    g_callingOn = outerOn, g_calling = outer;
    return true;
}
