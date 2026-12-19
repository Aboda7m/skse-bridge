"""ID 40445 regression against the real files (read in place, nothing copied).

Reads SkyrimSE.exe 1.6.1170 and 1.7.104 and their Address Library files, takes the game's own bytes from the
function start to the patch site, and asks the C++ site check (tests/build/patchguard_test --site) for a verdict.
Also evaluates the rule the guard used up to 0.7.4, to show the case it approved.

Usage: python tests/real_40445.py <patchguard_test binary> [exe_1170 exe_7104 lib_1170 lib_7104]
Skips (exit 0) when the files are not present: they are not part of the repository.
"""
import bisect, os, struct, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from refpaths import ref  # noqa: E402
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from compare_address_library import load  # noqa: E402

DEFAULT = [
    ref('1.6.1170', 'Skyrim Special Edition', 'SkyrimSE.exe'),
    ref('skyrim', 'SkyrimSE.exe'),
    os.path.join(ROOT, 'Address Library', 'SKSE', 'Plugins', 'versionlib-1-6-1170-0.bin'),
    os.path.join(ROOT, 'Address Library', 'SKSE', 'Plugins', 'versionlib-1-7-104-0.bin'),
]
ID, OLD_SITE, NEW_SITE = 40445, 0x282, 0x268


class Exe:
    def __init__(self, path):
        d = self.d = open(path, 'rb').read()
        e = struct.unpack_from('<I', d, 0x3C)[0]
        nsec = struct.unpack_from('<H', d, e + 6)[0]
        opt = struct.unpack_from('<H', d, e + 20)[0]
        self.secs = [struct.unpack_from('<8sIIII', d, e + 24 + opt + 40 * i) for i in range(nsec)]
        rva, size = struct.unpack_from('<II', d, e + 24 + 112 + 3 * 8)  # exception directory (.pdata)
        raw = self.read(rva, size)
        self.funcs = sorted(struct.unpack_from('<II', raw, 12 * i) for i in range(size // 12))
        self.starts = [f[0] for f in self.funcs]

    def read(self, rva, n):
        for _, vsize, va, rsize, roff in self.secs:
            if va <= rva < va + max(vsize, rsize):
                return self.d[roff + rva - va: roff + rva - va + n]
        raise ValueError('rva outside sections')

    def region(self, rva):
        """(begin, region size) of the .pdata function containing rva, as verify.cpp exe_func_region."""
        i = bisect.bisect_right(self.starts, rva) - 1
        begin, end = self.funcs[i]
        assert begin <= rva < end
        nxt = self.starts[i + 1] if i + 1 < len(self.starts) else end
        return begin, nxt - begin


def span(lib_a, lib_b, id_):
    """Distance to the next ID present in both libraries, in lib_a (patchaudit.cpp span_of)."""
    offs = sorted(o for i, o in lib_a.items() if i in lib_b)
    return offs[bisect.bisect_right(offs, lib_a[id_])] - lib_a[id_]


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    paths = sys.argv[2:6] if len(sys.argv) >= 6 else DEFAULT
    if not all(os.path.isfile(p) for p in paths):
        print('SKIP real-file ID 40445 test: executables / Address Library files not found')
        return 0
    old_exe, new_exe = Exe(paths[0]), Exe(paths[1])
    old_lib, new_lib = load(paths[2])[2], load(paths[3])[2]
    then, now = span(old_lib, new_lib, ID), span(new_lib, old_lib, ID)
    print(f'ID {ID}: span 0x{then:X} in 1.6.1170, 0x{now:X} in 1.7.104 ({"unchanged" if then == now else "changed"})')
    same = '1' if then == now else '0'

    fails = 0
    cases = [
        ('1.7.104 at the 1.6.1170 offset +0x282 (the defect)', new_exe, new_lib, OLD_SITE, 'midInstruction', 'block'),
        ('1.7.104 at +0x268 (where the call is now)', new_exe, new_lib, NEW_SITE, 'hook', 'ok'),
        ('1.6.1170 at +0x282 (valid on its own runtime)', old_exe, old_lib, OLD_SITE, 'hook', 'ok'),
        ('1.6.1170 at the 1.7.104 offset +0x268 (reverse direction)', old_exe, old_lib, NEW_SITE, 'midInstruction', 'block'),
    ]
    for name, exe, lib, site, shape, verdict in cases:
        rva = lib[ID] + site
        begin, region = exe.region(rva)
        code = exe.read(begin, region + 16)
        here = exe.read(rva, 5)
        r = subprocess.run([sys.argv[1], '--site', code.hex(), str(rva - begin), '5', str(region), same, shape, verdict],
                           capture_output=True, text=True)
        print(f'{name}: bytes {here.hex(" ").upper()} -> {r.stdout.strip()}')
        fails += r.returncode != 0
        if site == OLD_SITE and exe is new_exe:
            # The rule up to 0.7.4: delta != 0 and equal spans -> ok, without looking at the bytes.
            old_rule = 'ok' if then == now else ('warn' if here[0] in (0xE8, 0xE9) else 'block')
            print(f'    rule up to 0.7.4 on the same input: {old_rule}' + ('  <- approved a write into the middle of an instruction'
                                                                        if old_rule == 'ok' else ''))
    print('real-file ID 40445 test:', 'FAILED' if fails else 'passed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
