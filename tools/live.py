"""Read-only look at the running game, for finding out why the mod missed something."""
import ctypes as C, ctypes.wintypes as W, struct, subprocess, array
import pe
k = C.WinDLL('kernel32', use_last_error=True)
k.OpenProcess.restype = W.HANDLE
k.ReadProcessMemory.argtypes = [W.HANDLE, C.c_void_p, C.c_void_p, C.c_size_t, C.POINTER(C.c_size_t)]
def pid():
    out = subprocess.run(['tasklist', '/fi', 'imagename eq BioshockHD.exe', '/fo', 'csv', '/nh'], capture_output=True, text=True).stdout
    return int(out.split('","')[1]) if 'BioshockHD' in out else None
class Game:
    def __init__(self):
        self.pid = pid()
        self.h = k.OpenProcess(0x0410, False, self.pid)      # query + read only
        ps = C.WinDLL('psapi'); ps.EnumProcessModulesEx.argtypes = [W.HANDLE, C.c_void_p, W.DWORD, C.c_void_p, W.DWORD]
        mods = (C.c_void_p * 4)(); need = W.DWORD()
        ps.EnumProcessModulesEx(self.h, mods, C.sizeof(mods), C.byref(need), 1)
        self.base = mods[0]
    def read(self, a, n):
        b = C.create_string_buffer(n); got = C.c_size_t()
        return b.raw if k.ReadProcessMemory(self.h, a, b, n, C.byref(got)) else None
    def u32(self, a):
        b = self.read(a, 4); return struct.unpack('<I', b)[0] if b else 0
    def wide(self, a, n=64):
        b = self.read(a, n * 2)
        return b.decode('utf-16le', 'replace').split('\0')[0] if b else ''
    def statics(self):
        """Every 4-byte value in the image's writable sections, with its address."""
        first = pe._first; cnt = struct.unpack_from('<H', pe.data, pe._pe + 6)[0]
        for i in range(cnt):
            vs, va = struct.unpack_from('<II', pe.data, first + 40 * i + 8)
            ch = struct.unpack_from('<I', pe.data, first + 40 * i + 36)[0]
            if ch & 0x80000000:
                b = bytearray()
                for o in range(0, vs, 4096): b += self.read(self.base + va + o, min(4096, vs - o)) or bytes(min(4096, vs - o))
                yield self.base + va, array.array('I', bytes(b[:len(b) & ~3]))
