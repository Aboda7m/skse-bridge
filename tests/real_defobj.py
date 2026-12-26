"""Default object table (src/defobj.cpp) against the real executables: entry count and every entry's name.

Usage: real_defobj.py <defobj_test binary>. Skipped when the executables are not on this machine.
"""
import os
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from refpaths import ref  # noqa: E402

BASE = 0x140000000
OLD = ref('1.6.1170', 'Skyrim Special Edition', 'SkyrimSE.exe')
NEW = ref('skyrim', 'SkyrimSE.exe')
STRIDE = 24  # { const char* name; form type; u32 editor ID ... }


def names(path):
    d = open(path, 'rb').read()
    pe = struct.unpack_from('<I', d, 0x3C)[0]
    n, opt = struct.unpack_from('<H', d, pe + 6)[0], struct.unpack_from('<H', d, pe + 20)[0]
    secs = [struct.unpack_from('<IIII', d, pe + 24 + opt + 40 * i + 8) for i in range(n)]  # vsize, rva, rawsize, raw

    def text(at):
        rva = struct.unpack_from('<Q', d, at)[0] - BASE
        for _, va, rs, ro in secs:
            if va <= rva < va + rs:
                s = d[ro + rva - va:ro + rva - va + 100].split(b'\0')[0]
                return s.decode() if s and all(32 <= c < 127 for c in s) else None
        return None

    i = d.index(b'Werewolf Spell\0')
    rva = next(va + i - ro for _, va, rs, ro in secs if ro <= i < ro + rs)
    at = d.index(struct.pack('<Q', BASE + rva))
    out = []
    while (s := text(at)) is not None:
        out.append(s)
        at += STRIDE
    cleared = b'\x41\xb8' + struct.pack('<I', 9 * len(out))  # mov r8d, 9 * entries (the constructor's memset)
    return out, cleared in d


def main():
    if not (os.path.exists(OLD) and os.path.exists(NEW)):
        print('real_defobj: executables not found, skipped')
        return 0
    (a, okA), (b, okB) = names(OLD), names(NEW)
    m = [tuple(map(int, l.split())) for l in subprocess.check_output([sys.argv[1], '--map'], text=True).split('\n') if l]
    wrong = [i for i, j in m if i >= len(a) or j >= len(b) or a[i] != b[j]]
    ok = len(a) == 366 and len(b) == 372 and okA and okB and not wrong
    print(f'real_defobj: {len(a)} / {len(b)} entries, sizes in the constructors {"match" if okA and okB else "DO NOT match"}, '
          f'{len(m) - len(wrong)} of {len(m)} names at the mapped index')
    print('real_defobj: passed' if ok else f'real_defobj: FAILED {wrong[:10]}')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
