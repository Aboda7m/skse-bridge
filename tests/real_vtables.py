"""Vtable-change check (V1, V2) against the real executables (read in place, nothing copied).

Reads the RTTI of SkyrimSE.exe 1.6.1170 and 1.7.104. For every vtable present in both, the ground truth is whether
its slot count grew. Each 1.7.104 vtable is passed to the C++ rule (tests/build/vtchange_test --stdin), which must
flag exactly the vtables that grew. Also counts what the whole-class rule used up to 0.7.4 flagged.

Usage: python tests/real_vtables.py <vtchange_test binary> [exe_1170 exe_7104]
Skips (exit 0) when the executables are not present: they are not part of the repository.
"""
import os, subprocess, sys

sys.dont_write_bytecode = True
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'docs', 'research', '1.7-transition', 'scripts'))
import rtti  # noqa: E402

DEFAULT = [
    os.path.join(ROOT, 'example-sources', '1.6.1170', 'Skyrim Special Edition', 'SkyrimSE.exe'),
    os.path.join(ROOT, 'example-sources', 'skyrim', 'SkyrimSE.exe'),
]
# Slot count differs for a reason that is not an inserted interface slot (REPORT 18: the 1.7.104 vtable runs
# into the next one without a locator).
PARSER_ARTEFACTS = {('BSScaleformMovieLoadTask@@', 0)}
CHANGED_ROOTS = {'MenuEventHandler@@', 'PlayerInputHandler@@', 'BSSystemUtility@@', 'BSSaveDataSystemUtility@@',
                 'BSGamerProfile@@', 'MarketplaceContent@@', 'BSUserContentSearcherAgent@BSPlatform@@',
                 'download@BSBNETFile@BSPlatform@@'}


def classes(path):
    out = {}
    for n, c in rtti.read_rtti(rtti.Image(path)).items():
        out[n[4:]] = ([(b[0][4:] if b[0] else '?', b[1], b[2]) for b in c['bases']], {o: len(v[1]) for o, v in c['vtables'].items()})
    return out


def main():
    binary = sys.argv[1]
    old_path, new_path = sys.argv[2:4] if len(sys.argv) >= 4 else DEFAULT
    if not (os.path.exists(old_path) and os.path.exists(new_path)):
        print('real_vtables: executables not found, skipped')
        return 0
    old, new = classes(old_path), classes(new_path)
    cases = []
    for n, (bases, vts) in new.items():
        if n not in old:
            continue
        for off, cnt in vts.items():
            if off in old[n][1]:
                cases.append((n, off, bases, cnt > old[n][1][off]))
    lines = ''.join('%d %s\n' % (off, ' '.join('%s:%d:%d' % b for b in bases)) for _, off, bases, _ in cases)
    got = subprocess.run([binary, '--stdin'], input=lines, capture_output=True, text=True, check=True).stdout.split()
    assert len(got) == len(cases)
    fp, fn, hit = [], [], 0
    old_fp = 0
    for (n, off, bases, grew), g in zip(cases, got):
        flagged = g == '1'
        if any(b[0] in CHANGED_ROOTS for b in bases) and not grew:
            old_fp += 1
        if (n, off) in PARSER_ARTEFACTS:
            continue
        if flagged and not grew:
            fp.append((n, off))
        elif grew and not flagged:
            fn.append((n, off))
        elif grew:
            hit += 1
    print('real_vtables: %d vtables in both executables, %d grew and are flagged' % (len(cases), hit))
    print('real_vtables: whole-class rule (<= 0.7.4) flagged %d vtables that did not change' % old_fp)
    for n, off in fp:
        print('FAIL  flagged but unchanged: %s +0x%X' % (n, off))
    for n, off in fn:
        print('FAIL  grew but not flagged: %s +0x%X' % (n, off))
    print('real_vtables: %s' % ('passed' if not (fp or fn) else 'FAILED'))
    return 1 if fp or fn else 0


if __name__ == '__main__':
    sys.exit(main())
