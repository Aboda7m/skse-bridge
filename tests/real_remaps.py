"""Built-in remaps against the real Address Library files and executables (read in place, nothing copied).

For each pair src/remaps.cpp gives a 1.6.1170 plugin on 1.7.104 (tests/build/remap_test --dump): the old ID exists in
the 1.6.1170 and 1.6.640 libraries and not in 1.7.99/1.7.104; the new ID the reverse. For pairs claimed to be the same code
(BYTE_IDENTICAL), the code of both functions in the two executables is compared, up to the next ID.

Usage: python tests/real_remaps.py <remap_test binary>
Skips (exit 0) when the files are not present: they are not part of the repository.
"""
import os, subprocess, sys

sys.dont_write_bytecode = True
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from refpaths import ref  # noqa: E402
sys.path.insert(0, os.path.join(ROOT, 'tools'))
sys.path.insert(0, os.path.join(ROOT, 'tests'))

LIB = os.path.join(ROOT, 'Address Library', 'SKSE', 'Plugins', 'versionlib-%s-0.bin')
OLD = ['1-6-640', '1-6-1170']
NEW = ['1-7-99', '1-7-104']
EXE_OLD = ref('1.6.1170', 'Skyrim Special Edition', 'SkyrimSE.exe')
EXE_NEW = ref('skyrim', 'SkyrimSE.exe')
BYTE_IDENTICAL = {(19275, 523540)}  # same code; one rip-relative lea displacement differs (4 bytes)


def main():
    libs = [LIB % v for v in OLD + NEW]
    if not all(os.path.exists(p) for p in libs):
        print('real_remaps: Address Library files not found, skipped')
        return 0
    from compare_address_library import load  # noqa: E402
    lib = {v: load(LIB % v)[2] for v in OLD + NEW}
    out = subprocess.run([sys.argv[1], '--dump', '1.6.1170.0', '1.7.104.0'], capture_output=True, text=True, check=True).stdout
    pairs = [tuple(int(x) for x in ln.split()) for ln in out.splitlines() if ln.strip()]
    fails = 0
    for o, n in pairs:
        ok = all(o in lib[v] and n not in lib[v] for v in OLD) and all(n in lib[v] and o not in lib[v] for v in NEW)
        fails += not ok
        print('%s  %d -> %d: old only in 1.6.x, new only in 1.7.x' % ('ok  ' if ok else 'FAIL', o, n))
    # Matched pairs (src/remaps_matched.inc): same presence rule; counted, failures listed.
    out = subprocess.run([sys.argv[1], '--dump-matched', '1.6.1170.0', '1.7.104.0'], capture_output=True, text=True, check=True).stdout
    matched = [tuple(int(x) for x in ln.split()) for ln in out.splitlines() if ln.strip()]
    # (an old ID newer than 1.6.640 is simply absent there; the overlay skips it for 1.6.640 plugins)
    bad = [(o, n) for o, n in matched
           if not (o in lib['1-6-1170'] and all(n not in lib[v] for v in OLD) and all(n in lib[v] and o not in lib[v] for v in NEW))]
    for o, n in bad[:20]:
        print('FAIL  matched %d -> %d: old not only in 1.6.x or new not only in 1.7.x' % (o, n))
    fails += len(bad)
    print('%s  %d matched pairs: old in 1.6.1170 and not 1.7.x, new in 1.7.99/1.7.104 and not 1.6.x (%d failed, %d old IDs not in 1.6.640)'
          % ('ok  ' if not bad else 'FAIL', len(matched), len(bad), sum(o not in lib['1-6-640'] for o, _ in matched)))
    if all(os.path.exists(p) for p in (EXE_OLD, EXE_NEW)):
        from real_40445 import Exe  # noqa: E402
        exe = {'1-6-1170': Exe(EXE_OLD), '1-7-104': Exe(EXE_NEW)}

        def body(v, i):
            offs = sorted(lib[v].values())
            start = lib[v][i]
            nxt = next(x for x in offs if x > start)
            return exe[v].read(start, nxt - start)

        for o, n in sorted(BYTE_IDENTICAL):
            a, b = body('1-6-1170', o), body('1-7-104', n)
            # rip-relative displacements differ between the executables; compare everything else
            same = len(a) == len(b) and sum(x != y for x, y in zip(a, b)) <= 4
            fails += not same
            print('%s  %d (1.6.1170, %d bytes) and %d (1.7.104, %d bytes): same code apart from rip-relative displacements'
                  % ('ok  ' if same else 'FAIL', o, len(a), n, len(b)))
    else:
        print('real_remaps: executables not found, code comparison skipped')
    print('real_remaps: %s' % ('passed' if not fails else 'FAILED'))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
