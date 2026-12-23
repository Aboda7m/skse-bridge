"""Hook-site map between two game executables: for every function that has the same Address Library ID in both and whose
code differs, where each `call rel32` of the old function is in the new one.

Why: a plugin built for the old runtime hooks "ID + offset". The ID is translated; the offset is not, so in a changed
function the hook misses. With this map the bridge can tell an unchanged function from a changed one, and move a call hook
to the same call in the new function.

Method (deterministic): disassemble both versions of the function (Capstone), reduce each instruction to a key in which
addresses are replaced by what they point at (the Address Library ID of the target, so the key is the same in both
executables), align the two key sequences (difflib), and keep a call only when
  - it sits in a run of identical instructions at least MIN_RUN long, or
  - it is in a shorter identical run and is the n-th call to that target in both functions, which call it equally often;
  - its target has an ID that names the same thing in both libraries (same ID, or a verified / matched remap).
Output is IDs and in-function offsets only: no Address Library offsets, no game code.

The table is for one pair of builds only (OLD_VERSION -> NEW_VERSION below); the DLL uses it for no other pair.

Usage: sites.py <old exe> <new exe> <old lib> <new lib> <matched_ids.csv> <out .inc> <stats .json> [<dir of compare_address_library.py>]
Needs: pip install pefile capstone
"""
import sys, os, re, csv, bisect, collections, difflib, struct, json
import pefile, capstone
sys.path.insert(0, sys.argv[8] if len(sys.argv) > 8 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from compare_address_library import load

MIN_RUN = 5
OLD_VERSION = (1, 6, 1170, 0)
NEW_VERSION = (1, 7, 104, 0)
VERIFIED = {47286: 523983, 82331: 524270, 77235: 524254, 13358: 523463, 107551: 527785, 19275: 523540}

def image(path):
    pe = pefile.PE(path, fast_load=True)
    base = pe.OPTIONAL_HEADER.ImageBase
    img = bytearray(pe.OPTIONAL_HEADER.SizeOfImage)
    text = None; pdata = None
    for s in pe.sections:
        d = s.get_data()
        img[s.VirtualAddress:s.VirtualAddress + len(d)] = d
        n = s.Name.rstrip(b'\0').decode()
        if n == '.text' and text is None: text = (s.VirtualAddress, s.VirtualAddress + s.Misc_VirtualSize)
        if n == '.pdata': pdata = (s.VirtualAddress, s.Misc_VirtualSize)
    starts = []
    for k in range(pdata[0], pdata[0] + pdata[1] - 11, 12):
        b, e, u = struct.unpack_from('<III', img, k)
        if b: starts.append((b, e))
    return bytes(img), base, text, sorted(starts)

old_img, old_base, old_text, old_fn = image(sys.argv[1])
new_img, new_base, new_text, new_fn = image(sys.argv[2])
A = load(sys.argv[3])[2]; B = load(sys.argv[4])[2]
remap = dict(VERIFIED)
for r in csv.DictReader(open(sys.argv[5])):
    if r['verdict'] == 'high' and r['used_by_dll'] == '1': remap.setdefault(int(r['old_id']), int(r['new_id']))

old_at = collections.defaultdict(list); new_at = collections.defaultdict(list)
for i, o in A.items(): old_at[o].append(i)
for i, o in B.items(): new_at[o].append(i)
def canon_old(rva):
    c = [i if i in B else remap.get(i) for i in old_at.get(rva, ())]
    c = [x for x in c if x is not None]
    return min(c) if c else None
inv = {n: o for o, n in remap.items()}
def canon_new(rva):
    c = [i for i in new_at.get(rva, ()) if i in A or i in inv]
    return min(c) if c else None

md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
HEX = re.compile(r'^0x[0-9a-f]+$'); RIP = re.compile(r'rip ([+-]) (0x[0-9a-f]+|\d+)')

def region(fn_starts, ids_at, start, text):
    """[start, end): the function's unwind chunks up to the next chunk that begins at an address with an ID."""
    k = bisect.bisect_left(fn_starts, (start, 0))
    if k >= len(fn_starts) or fn_starts[k][0] != start: return None
    end = fn_starts[k][1]; k += 1
    while k < len(fn_starts) and fn_starts[k][0] not in ids_at and fn_starts[k][0] - end < 64 and end - start < 0x10000:
        end = fn_starts[k][1]; k += 1
    return start, min(end, text[1])

def decode(img, base, lo, hi, canon):
    """[(offset, length, key, is_call_rel32, target identity or None)]"""
    out = []
    for addr, size, mnem, ops in md.disasm_lite(img[lo:hi], lo):
        ident = None; call = False
        if HEX.match(ops) and (mnem == 'call' or mnem[0] == 'j' or mnem.startswith('loop')):
            t = int(ops, 16)
            if lo <= t < hi: tok = 'L'
            else:
                ident = canon(t); tok = 'i%d' % ident if ident is not None else 'X'
            call = size == 5 and ((mnem == 'call' and img[addr] == 0xE8) or (mnem == 'jmp' and img[addr] == 0xE9 and tok != 'L'))
            key = mnem + ' ' + tok
        else:
            m = RIP.search(ops)
            if m:
                d = int(m.group(2), 0); t = addr + size + (d if m.group(1) == '+' else -d)
                c = canon(t)
                key = mnem + ' ' + RIP.sub('rip:' + ('i%d' % c if c is not None else ('L' if lo <= t < hi else 'M')), ops)
            else:
                key = mnem + ' ' + ops
        out.append((addr - lo, size, key, call, ident))
    return out

stats = collections.Counter(); sizes = {}; sites = []; changed_ids = []; same_ids = 0
for fid in sorted(set(A) & set(B)):
    ro = region(old_fn, old_at, A[fid], old_text); rn = region(new_fn, new_at, B[fid], new_text)
    if not ro or not rn: continue
    stats['functions'] += 1
    if old_img[ro[0]:ro[1]] == new_img[rn[0]:rn[1]]:
        stats['identical bytes'] += 1; same_ids += 1; continue
    do = decode(old_img, old_base, ro[0], ro[1], canon_old); dn = decode(new_img, new_base, rn[0], rn[1], canon_new)
    ko = [x[2] for x in do]; kn = [x[2] for x in dn]
    if ko == kn and [x[0] for x in do] == [x[0] for x in dn]:
        stats['same code (addresses differ)'] += 1; same_ids += 1; continue
    stats['changed'] += 1; changed_ids.append(fid)
    co = collections.Counter(x[4] for x in do if x[3]); cn = collections.Counter(x[4] for x in dn if x[3])
    def ordinals(d):
        seen = collections.Counter(); o = {}
        for idx, x in enumerate(d):
            if x[3]: o[idx] = seen[x[4]]; seen[x[4]] += 1
        return o
    oo, on = ordinals(do), ordinals(dn)
    mapped = set()
    for tag, a0, a1, b0, b1 in difflib.SequenceMatcher(None, ko, kn, autojunk=False).get_opcodes():
        if tag != 'equal': continue
        for k in range(a1 - a0):
            x = do[a0 + k]; y = dn[b0 + k]
            if not x[3]: continue
            if x[4] is None: stats['call: target has no shared ID'] += 1; mapped.add(a0 + k); continue
            strong = (a1 - a0) >= MIN_RUN
            ordinal = co[x[4]] == cn[x[4]] and oo[a0 + k] == on[b0 + k] and (a1 - a0) >= 2
            if not (strong or ordinal): stats['call: weak context'] += 1; mapped.add(a0 + k); continue
            if old_img[ro[0] + x[0]] != new_img[rn[0] + y[0]]: stats['call: weak context'] += 1; mapped.add(a0 + k); continue
            sites.append((fid, x[0], y[0])); mapped.add(a0 + k); sizes[fid] = (ro[1] - ro[0], rn[1] - rn[0])
            stats['call: mapped, same offset' if x[0] == y[0] else 'call: mapped, moved'] += 1
    stats['call: no counterpart'] += sum(1 for idx, x in enumerate(do) if x[3] and idx not in mapped)


def varint(n):
    b = bytearray()
    while True:
        if n < 0x80: b.append(n); return b
        b.append(0x80 | (n & 0x7F)); n >>= 7
def zigzag(n): return (n << 1) ^ (n >> 63)

by = collections.defaultdict(list)
for f, a, b in sites: by[f].append((a, b))
data = bytearray(); prev_id = 0
for f in sorted(by):
    v = sorted(by[f])
    data += varint(f - prev_id) + varint(sizes[f][0]) + varint(sizes[f][1]) + varint(len(v)); prev_id = f
    po = 0; ps = 0
    for a, b in v:
        data += varint(a - po) + varint(zigzag((b - a) - ps)); po = a; ps = b - a
moved = sum(1 for _, a, b in sites if a != b)
with open(sys.argv[6], 'w', newline='\n') as f:
    f.write('// GENERATED by tools/idmatch/sites.py - do not edit. Where each call/jmp rel32 of a function that changed between\n'
            '// %s and %s is in the newer build (docs/research/1.7-transition/HOOK-SITES.md).\n'
            '// IDs and in-function offsets only. %d functions, %d sites (%d moved). Format: src/sitemap.cpp.\n'
            % ('.'.join(map(str, OLD_VERSION[:3])), '.'.join(map(str, NEW_VERSION[:3])), len(by), len(sites), moved))
    f.write('#define SKB_SITEMAP_OLD %d, %d, %d, %d\n#define SKB_SITEMAP_NEW %d, %d, %d, %d\n' % (OLD_VERSION + NEW_VERSION))
    f.write('#define SKB_SITEMAP_FUNCTIONS %d\n#define SKB_SITEMAP_SITES %d\n#define SKB_SITEMAP_MOVED %d\n' % (len(by), len(sites), moved))
    for k in range(0, len(data), 40):
        f.write(','.join(map(str, data[k:k + 40])) + ',\n')
stats.update({'functions in table': len(by), 'sites': len(sites), 'moved': moved, 'table bytes': len(data)})
json.dump(dict(stats), open(sys.argv[7], 'w'), indent=1, sort_keys=True)
for k, v in sorted(stats.items(), key=lambda x: -x[1]): print('%8d  %s' % (v, k))
