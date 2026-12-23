"""Hook-site table (src/sitemap_data.inc) against the real executables and Address Library files (read in place).

For every site the table lists (tests/build/sitemap_test --dump): the instruction at the old offset in the 1.6.1170
executable and the one at the new offset in the 1.7.104 executable are both a call/jmp rel32 with the same opcode, both
lie inside their function, and both go to the same thing: the two targets carry the same Address Library ID, or a pair
from the verified list / src/remaps_matched.inc. Sites of one function keep their order.
Raw bytes only, no disassembler: this does not share code with tools/idmatch/sites.py, which made the table.

Usage: python tests/real_sites.py <sitemap_test binary>
Skips (exit 0) when the files are not present: they are not part of the repository.
"""
import collections, os, re, subprocess, sys

sys.dont_write_bytecode = True
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from refpaths import ref  # noqa: E402
sys.path.insert(0, os.path.join(ROOT, 'tools'))

LIB = os.path.join(ROOT, 'Address Library', 'SKSE', 'Plugins', 'versionlib-%s-0.bin')
EXE_OLD = ref('1.6.1170', 'Skyrim Special Edition', 'SkyrimSE.exe')
EXE_NEW = ref('skyrim', 'SkyrimSE.exe')
VERIFIED = {47286: 523983, 82331: 524270, 77235: 524254, 13358: 523463, 107551: 527785, 19275: 523540}


def image(path):
    import pefile
    pe = pefile.PE(path, fast_load=True)
    img = bytearray(pe.OPTIONAL_HEADER.SizeOfImage)
    for s in pe.sections:
        d = s.get_data()
        img[s.VirtualAddress:s.VirtualAddress + len(d)] = d
    return bytes(img)


def target(img, at):
    return at + 5 + int.from_bytes(img[at + 1:at + 5], 'little', signed=True)


def main():
    need = [LIB % '1-6-1170', LIB % '1-7-104', EXE_OLD, EXE_NEW]
    if not all(os.path.exists(p) for p in need):
        print('real_sites: executables or Address Library files not found, skipped')
        return 0
    try:
        import pefile  # noqa: F401
    except ImportError:
        print('real_sites: pefile not installed, skipped')
        return 0
    from compare_address_library import load  # noqa: E402
    a = load(LIB % '1-6-1170')[2]
    b = load(LIB % '1-7-104')[2]
    remap = dict(VERIFIED)
    for o, n in re.findall(r'^\{ (\d+), (\d+) \}', open(os.path.join(ROOT, 'src', 'remaps_matched.inc')).read(), re.M):
        remap.setdefault(int(o), int(n))
    at_a = collections.defaultdict(set)
    at_b = collections.defaultdict(set)
    for i, o in a.items():
        at_a[o].add(remap.get(i, i))
    for i, o in b.items():
        at_b[o].add(i)
    old, new = image(EXE_OLD), image(EXE_NEW)
    out = subprocess.run([sys.argv[1], '--dump'], capture_output=True, text=True, check=True).stdout
    fails = collections.Counter()
    n = moved = 0
    last = (0, -1, -1)
    for ln in out.splitlines():
        p = ln.split()
        fid, oo, no, osz, nsz = int(p[0]), int(p[1], 16), int(p[2], 16), int(p[3], 16), int(p[4], 16)
        n += 1
        moved += oo != no
        if fid not in a or fid not in b:
            fails['function ID not in both libraries'] += 1
            continue
        oa, na = a[fid] + oo, b[fid] + no
        if oo + 5 > osz or no + 5 > nsz:
            fails['site outside its function'] += 1
        elif old[oa] not in (0xE8, 0xE9) or old[oa] != new[na]:
            fails['not the same call/jmp rel32 opcode in both'] += 1
        elif not (at_a.get(target(old, oa), set()) & at_b.get(target(new, na), set())):
            fails['targets do not share an ID'] += 1
        if fid == last[0] and not (oo > last[1] and no > last[2]):
            fails['order of sites differs'] += 1
        last = (fid, oo, no)
    for k, v in fails.items():
        print('FAIL %d site(s): %s' % (v, k))
    print('%s  hook-site table: %d sites (%d moved) are the same call/jmp with the same target in both executables'
          % ('FAIL' if fails else 'ok  ', n, moved))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
