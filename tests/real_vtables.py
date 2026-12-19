"""Vtable-change check (V1, V2) against the real executables (read in place, nothing copied).

Reads the RTTI of SkyrimSE.exe 1.6.1170 and 1.7.104. For every vtable present in both, the ground truth is whether
its slot count grew. Each 1.7.104 vtable is passed to the C++ rule (tests/build/vtchange_test --stdin), which must
flag exactly the vtables that grew. Also counts what the whole-class rule used up to 0.7.4 flagged.

Second check (vtable adaptation, vtadapt.cpp): for every vtable of a changed subobject, slot s of 1.6.1170 must be
the same function as slot map(s) of 1.7.104: same Address Library ID, or the same code up to its first ret (default
stubs that 1.7 renumbered). Needs the two Address Library files as well; skipped without them.

Usage: python tests/real_vtables.py <vtchange_test binary> [exe_1170 exe_7104]
Skips (exit 0) when the executables are not present: they are not part of the repository.
"""
import os, subprocess, sys

sys.dont_write_bytecode = True
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from refpaths import ref  # noqa: E402
sys.path.insert(0, os.path.join(ROOT, 'docs', 'research', '1.7-transition', 'scripts'))
import rtti  # noqa: E402

DEFAULT = [
    ref('1.6.1170', 'Skyrim Special Edition', 'SkyrimSE.exe'),
    ref('skyrim', 'SkyrimSE.exe'),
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


LIBS = [
    os.path.join(ROOT, 'Address Library', 'SKSE', 'Plugins', 'versionlib-1-6-1170-0.bin'),
    os.path.join(ROOT, 'Address Library', 'SKSE', 'Plugins', 'versionlib-1-7-104-0.bin'),
]
# Exact insertion points (vtchange.cpp, CommonLibSSE-NG 9955ae3).
# Checked by hand: same function, members moved (AttackBlockHandler is on CommonLib's 1.7.99 member-change list).
# 1.6.1170 ID 42451 (88 51 10 84 D2 75 06 66 C7 41 42 ..) and 1.7.104 ID 523972 (88 51 10 84 D2 75 11 33 C0 66 C7 81 BA ..).
KNOWN_RECOMPILED = {('AttackBlockHandler@@', 0, 6)}
EXACT = {'MenuEventHandler@@': (2, 2), 'PlayerInputHandler@@': (2, 2), 'BSSystemUtility@@': (2, 1), 'BSSaveDataSystemUtility@@': (5, 6)}


def slot_mapping(old_path, new_path):
    if not all(os.path.exists(p) for p in LIBS):
        print('real_vtables: Address Library files not found, slot mapping check skipped')
        return 0
    sys.path.insert(0, os.path.join(ROOT, 'tools'))
    from compare_address_library import load  # noqa: E402
    img = {'old': rtti.Image(old_path), 'new': rtti.Image(new_path)}
    cl = {k: rtti.read_rtti(v) for k, v in img.items()}
    lib = {'old': load(LIBS[0])[2], 'new': load(LIBS[1])[2]}
    inv = {k: {} for k in lib}
    for k in lib:
        for i, o in lib[k].items():
            inv[k].setdefault(o, i)

    def code(k, rva):
        o = img[k].off(rva)
        b = img[k].d[o:o + 64]
        e = b.find(b'\xc3')
        return b[:e + 1] if e >= 0 else b

    n = same = stub = similar = fails = 0
    for name, c in cl['new'].items():
        if name not in cl['old']:
            continue
        for off, (_, slots) in c['vtables'].items():
            ch = [EXACT[b[0][4:]] for b in c['bases'] if b[0] and b[0][4:] in EXACT and b[1] == off]
            if not ch or off not in cl['old'][name]['vtables']:
                continue
            ins, add = ch[0]
            for s, f in enumerate(cl['old'][name]['vtables'][off][1]):
                g = s if s < ins else s + add
                n += 1
                if g >= len(slots):
                    fails += 1
                    print('FAIL  %s +0x%X slot %d -> %d past the 1.7 vtable' % (name[4:], off, s, g))
                elif inv['old'].get(f) is not None and inv['old'].get(f) == inv['new'].get(slots[g]):
                    same += 1
                elif code('old', f) == code('new', slots[g]):
                    stub += 1
                elif img['old'].d[img['old'].off(f):img['old'].off(f) + 8] == img['new'].d[img['new'].off(slots[g]):img['new'].off(slots[g]) + 8]:
                    similar += 1  # same prologue, recompiled: members of these menus/handlers moved in 1.7.99 (CommonLib notes)
                elif (name[4:], off, s) in KNOWN_RECOMPILED:
                    similar += 1
                else:
                    fails += 1
                    print('FAIL  %s +0x%X slot %d -> %d: different function' % (name[4:], off, s, g))
    print('real_vtables: slot mapping on %d slots: %d same ID, %d same code under a new ID, %d same prologue (recompiled)' % (n, same, stub, similar))
    return fails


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
    mapfail = slot_mapping(old_path, new_path)
    print('real_vtables: %s' % ('passed' if not (fp or fn or mapfail) else 'FAILED'))
    return 1 if fp or fn or mapfail else 0


if __name__ == '__main__':
    sys.exit(main())
