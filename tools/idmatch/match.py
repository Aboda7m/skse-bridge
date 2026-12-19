"""Find 1.7.x replacements for the Address Library IDs that 1.6.1170 has and 1.7.104 does not (the IDs meh321's
matcher dropped), from the code of both executables. Deterministic: same inputs, same output.

Routes (each one votes "old address -> new address"):
  xref-C / xref-J / xref-M  calls, tail jumps and rip-relative operands at aligned positions inside functions whose
                            ID survived (difflib alignment of the reference sequences)
  vtable                    slots of vtables whose ID survived (equal length, or aligned by slot content)
  samecode                  the only new function / leaf with the same code (call, jmp and rip displacements masked)
  thunk                     a jump thunk whose target has the same code as the old thunk's target
  stub                      identical code that references nothing, several copies (any copy behaves the same)
Verdict: high = 2+ votes, 2+ routes, samecode or thunk; medium = one vote; conflict = other targets got >= 1/3 of
the votes; no-new-id = the target address has no ID in 1.7.104.

Usage: tools/idmatch/run.sh   (builds dump, runs this). Writes:
  src/remaps_matched.inc                               high-confidence pairs used by the DLL (old ID, new ID)
  docs/research/1.7-transition/evidence/matched_ids.csv  every ID with a verdict (IDs only, no offsets)
  docs/research/1.7-transition/ID-MATCHING.md          coverage report
Needs: python3, pefile, capstone (pip install pefile capstone).
"""
import os, sys, collections, difflib, struct, json
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
sys.path.insert(0, os.path.join(ROOT, 'tests'))
from compare_address_library import load  # noqa: E402
from refpaths import ref  # noqa: E402

def read_dump(p):
    secs, funcs, refs, hashes = [], {}, collections.defaultdict(list), {}
    cur = None
    for line in open(p):
        t = line.split()
        if t[0] == 'S': secs.append((t[1], int(t[2],16), int(t[3],16), int(t[4],16)))
        elif t[0] == 'B': base = int(t[1],16)
        elif t[0] == 'F': cur = int(t[1],16); funcs[cur] = int(t[2],16)
        elif t[0] == 'R': refs[cur].append((t[2]+t[3], int(t[4],16)))
        elif t[0] == 'H': hashes[int(t[1],16)] = (t[2], int(t[3]), int(t[4]), int(t[5]))
    return secs, base, funcs, refs, hashes

LIB = os.path.join(ROOT, 'Address Library', 'SKSE', 'Plugins', 'versionlib-%s-0.bin')
EXE_OLD = os.environ.get('SKB_EXE_OLD') or ref('1.6.1170', 'Skyrim Special Edition', 'SkyrimSE.exe')
EXE_NEW = os.environ.get('SKB_EXE_NEW') or ref('skyrim', 'SkyrimSE.exe')
DUMPS = sys.argv[1]  # folder with old.txt / new.txt from dump (run.sh)
_,_,A = load(LIB % '1-6-1170')
_,_,B = load(LIB % '1-7-104')
_,_,B99 = load(LIB % '1-7-99')
A640 = load(LIB % '1-6-640')[2] if os.path.exists(LIB % '1-6-640') else None
so, bo, fo, ro, ho = read_dump(os.path.join(DUMPS, 'old.txt'))
sn, bn, fn, rn, hn = read_dump(os.path.join(DUMPS, 'new.txt'))
dropped = {i:o for i,o in A.items() if i not in B}
oldAt = collections.defaultdict(list)
for i,o in A.items(): oldAt[o].append(i)
newAt = {}
for i,o in B.items(): newAt.setdefault(o, i)
dropAt = collections.defaultdict(list)
for i,o in dropped.items(): dropAt[o].append(i)
def sec_of(secs, rva):
    for n,va,sz,ch in secs:
        if va <= rva < va+sz: return n, ch
    return '?', 0
votes = collections.defaultdict(lambda: collections.Counter())   # dropped id -> Counter(new rva)
routes = collections.defaultdict(set)
def vote(old_rva, new_rva, route):
    for i in dropAt.get(old_rva, ()):
        votes[i][new_rva] += 1; routes[(i,new_rva)].add(route)

# (1) aligned references in surviving functions
anch = [(A[i], B[i]) for i in A if i in B and A[i] in fo and B[i] in fn]
for oa, na in anch:
    x, y = ro.get(oa, []), rn.get(na, [])
    if not x or not y: continue
    if [k for k,_ in x] == [k for k,_ in y]:
        pairs = list(zip(x, y))
    else:
        sm = difflib.SequenceMatcher(None, [k for k,_ in x], [k for k,_ in y], autojunk=False)
        pairs = [(x[a+k], y[b+k]) for a,b,s in sm.get_matching_blocks() for k in range(s)]
    for (kx, tx), (ky, ty) in pairs:
        if tx in dropAt: vote(tx, ty, 'xref-'+kx[0])

# (2) vtables: surviving IDs in .rdata whose first qword points into .text; compare slot arrays of equal length
def mapper(path, secs):
    import pefile
    pe = pefile.PE(path, fast_load=True); return pe.get_memory_mapped_image(), pe.OPTIONAL_HEADER.ImageBase
imo, bo2 = mapper(EXE_OLD, so)
imn, bn2 = mapper(EXE_NEW, sn)
def text(secs, rva):
    n,ch = sec_of(secs, rva); return bool(ch & 0x20000000)
def slots(img, base, secs, rva, mx=600):
    out=[]
    while len(out) < mx and rva+8 <= len(img):
        p = struct.unpack_from('<Q', img, rva)[0] - base
        if p <= 0 or p >= len(img) or not text(secs, p): break
        out.append(p); rva += 8
    return out
vt=0
def key_old(p):
    ids=[i for i in oldAt.get(p,()) if i in B]
    if ids: return 'id%d'%ids[0]
    return 'h'+ho[p][0] if p in ho else '?%x'%p
def key_new(p):
    i=newAt.get(p)
    if i is not None and i in A: return 'id%d'%i
    return 'h'+hn[p][0] if p in hn else '?n%x'%p
for i in A:
    if i not in B: continue
    if sec_of(so, A[i])[0] != '.rdata': continue
    s1 = slots(imo, bo2, so, A[i])
    if len(s1) < 2: continue
    s2 = slots(imn, bn2, sn, B[i])
    if len(s2) < 2: continue
    vt += 1
    if len(s1) == len(s2):
        for a,b in zip(s1, s2):
            if a in dropAt: vote(a, b, 'vtable')
        continue
    k1=[key_old(p) for p in s1]; k2=[key_new(p) for p in s2]
    sm=difflib.SequenceMatcher(None,k1,k2,autojunk=False)
    for tag,a0,a1,b0,b1 in sm.get_opcodes():
        if tag=='equal':
            for k in range(a1-a0):
                if s1[a0+k] in dropAt: vote(s1[a0+k], s2[b0+k], 'vtable')
        elif tag=='replace' and a1-a0==b1-b0:
            for k in range(a1-a0):
                if s1[a0+k] in dropAt: vote(s1[a0+k], s2[b0+k], 'vtable')

# (3) unique identical code among new functions
byhash = collections.defaultdict(list)
for a,(h,nr,ln,bad) in hn.items():
    if not bad: byhash[(h,ln)].append(a)
for o, ids in dropAt.items():
    if o in ho and not ho[o][3]:
        h,nr,ln,bad = ho[o]; c = byhash.get((h,ln), [])
        if len(c) == 1: vote(o, c[0], 'samecode')
        elif len(c) > 1 and nr == 0: vote(o, min(c), 'stub')  # identical code that references nothing: any copy is the same


# (3b) code without an unwind entry (leaf functions, thunks): decode up to the first ret/jmp, compare with addresses masked
import capstone
md=capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64); md.detail=True
def thunk_target(img, rva):
    if img[rva]==0xE9: return rva+5+struct.unpack_from('<i',img,rva+1)[0]
    return None
def leafhash(img, rva, depth=0):
    t=thunk_target(img, rva)
    if t is not None and depth<2:
        # a jump thunk is identified by what it jumps to
        funcs, hs = (fo, ho) if img is imo else (fn, hn)
        if t in funcs and t in hs and not hs[t][3]: return b'thunk:'+hs[t][0].encode()+b':%d'%hs[t][2], 0
        h,_=leafhash(img, t, depth+1)
        return (b'thunk:'+h, 0) if h else (None, 0)
    out=[]; refs=0
    for ins in md.disasm(img[rva:rva+256], rva):
        b=bytearray(ins.bytes)
        if ins.mnemonic in ('call','jmp') and ins.op_str.startswith('0x') and len(b)>=5: b[-4:]=b'\0\0\0\0'; refs+=1
        elif 'rip' in ins.op_str:
            d=ins.disp_offset
            if d: b[d:d+4]=b'\0\0\0\0'; refs+=1
        out.append(bytes(b))
        if ins.mnemonic in ('ret','jmp','int3'): return b''.join(out), refs
        if len(out)>64: return None, 0
    return None, 0
newleaf=collections.defaultdict(list)
for i,o in B.items():
    if i in A or o in fn or not text(sn,o): continue
    h,r=leafhash(imn,o)
    if h: newleaf[h].append(o)
for o,ids in dropAt.items():
    if o in fo or not text(so,o): continue
    h,r=leafhash(imo,o)
    if not h: continue
    c=newleaf.get(h,[])
    if len(c)==1: vote(o,c[0],'thunk' if h.startswith(b'thunk:') else 'samecode')
    elif len(c)>1 and r==0 and not h.startswith(b'thunk:'): vote(o,min(c),'stub')

# decide
res = {}
for i, cnt in votes.items():
    top, n = cnt.most_common(1)[0]
    total = sum(cnt.values()); conflict = total - n
    rts = routes[(i, top)]
    nid = newAt.get(top)
    if nid is None: verdict = 'no-new-id'
    elif conflict and conflict*3 >= n: verdict = 'conflict'
    elif len(rts) >= 2 or n >= 2 or 'samecode' in rts or 'thunk' in rts: verdict = 'high'
    else: verdict = 'medium'
    res[i] = dict(new=nid, rva=top, votes=n, conflict=conflict, routes=sorted(rts), verdict=verdict, in99=(nid in B99) if nid else False)

def kind(i):
    o = dropped[i]; n,ch = sec_of(so, o)
    if n == '.text': return 'function' if o in fo else 'code (no unwind: leaf/thunk/label)'
    return {'.rdata':'.rdata (constants, tables, vtables)','.data':'.data (globals)'}.get(n, n)
tot = collections.Counter(kind(i) for i in dropped)
got = collections.defaultdict(collections.Counter)
for i in dropped:
    got[kind(i)][res[i]['verdict'] if i in res else 'unmatched'] += 1
print(f'dropped IDs: {len(dropped)}   anchored function pairs: {len(anch)}   vtables compared: {vt}')
cols = ['high','medium','conflict','no-new-id','unmatched']
print(f'{"kind":40} {"total":>7} ' + ' '.join(f'{c:>10}' for c in cols))
for k,t in tot.most_common():
    print(f'{k:40} {t:7d} ' + ' '.join(f'{got[k][c]:10d}' for c in cols))
allc = collections.Counter(); [allc.update(v) for v in got.values()]
print(f'{"ALL":40} {len(dropped):7d} ' + ' '.join(f'{allc[c]:10d}' for c in cols))

# What the DLL uses: high verdicts that are safe in both directions.
newcount = collections.Counter(r['new'] for r in res.values() if r['verdict'] == 'high')
excl = collections.Counter(); use = []
for i in sorted(res):
    r = res[i]
    if r['verdict'] != 'high': continue
    n = r['new']
    if r['routes'] == ['stub']: excl['only the stub route (identical copies, which one is arbitrary)'] += 1
    elif n not in B99: excl['new ID not in the 1.7.99 library'] += 1
    elif n in A: excl['new ID already exists in 1.6.1170 (merged into a surviving item)'] += 1
    elif newcount[n] > 1: excl['two or more old IDs matched the same new ID'] += 1
    else: use.append((i, n, kind(i), r['routes']))
print('pairs written to src/remaps_matched.inc:', len(use), dict(excl))

short = {'function':'function','code (no unwind: leaf/thunk/label)':'leaf','.rdata (constants, tables, vtables)':'rdata','.data (globals)':'data'}
with open(os.path.join(ROOT, 'src', 'remaps_matched.inc'), 'w', newline='\n') as f:
    f.write('// GENERATED by tools/idmatch/match.py - do not edit. 1.6.1170 -> 1.7.99/1.7.104 Address Library ID pairs found\n'
            '// by matching the code of both executables (docs/research/1.7-transition/ID-MATCHING.md). IDs only.\n'
            '// old ID, new ID   // what the old ID names, routes that agreed\n')
    for i, n, k, rts in use:
        f.write('{ %d, %d },  // %s %s\n' % (i, n, short.get(k, k), '+'.join(rts)))
ev = os.path.join(ROOT, 'docs', 'research', '1.7-transition', 'evidence', 'matched_ids.csv')
with open(ev, 'w', newline='\n') as f:
    f.write('old_id,new_id,kind,verdict,votes,other_votes,routes,in_1_7_99,used_by_dll\n')
    used = {i for i, *_ in use}
    for i in sorted(dropped):
        r = res.get(i)
        if not r:
            continue  # unmatched: no row (the counts are in ID-MATCHING.md)
        f.write('%d,%s,%s,%s,%d,%d,%s,%d,%d\n' % (i, r['new'] if r['new'] is not None else '', short.get(kind(i), kind(i)), r['verdict'],
                r['votes'], r['conflict'], '+'.join(r['routes']), 1 if r['in99'] else 0, 1 if i in used else 0))

NOTES = """## How the DLL uses them

`src/remaps.cpp` `matched_remap_pairs()` serves these pairs for the 1.7.99 boundary, in both directions, after the
verified built-in pairs (a verified pair always wins; `tests/remap_test.cpp` checks that the matcher agrees with every
verified pair it covers). `[Translate] matched_remaps=0` turns them off. Medium, conflict and stub-only verdicts are
never used. The log line `remaps: ... matched` counts the pairs applied to a plugin, and `remapped IDs this plugin
appears to use` marks matched ones with `(matched)`.

A matched pair is evidence from code, not a confirmation: an ID that was missing faults with a clear `[fault]` line,
while a wrong match would call the wrong function. The checks against that: every verified pair (src/remaps.cpp) that
the matcher gives a verdict for has the same new ID there, a pair is kept only when no
other old ID claims the same new ID, and the patch guard and `verify_ids` still check every hook and offset at run time.

## Why most dropped IDs stay unmatched

Matching needs something that points at the item: code that calls or reads it, or a vtable slot. Most dropped IDs
have nothing (measured on 1.6.1170):

| Kind | Dropped | Referenced by any code | Referenced by functions whose ID survived |
|---|---:|---:|---:|
| function | 3314 | 929 | 610 |
| leaf / thunk / label | 6093 | 138 | 82 |
| .rdata | 25360 | 286 | 175 |
| .data | 1156 | 1042 | 43 |

Of the 25,360 dropped `.rdata` IDs, about 24,200 are referenced by nothing at all (no code, no 64-bit pointer, no
32-bit RVA in another table): constants and table entries meh321's tool numbered but no plugin can reach through code.

What plugins actually use is a small subset: 5 of the 8,806 1.6.x IDs in CommonLibSSE-NG 3.7 are dropped (two are
verified pairs, two are VariantID vtables without a match, one medium). Of the dropped IDs found in the sample plugins
by the code scan, 16388 (FreeCooking) and 18513 (SlaveTatsNG) are matched, 19275, 82331 are verified pairs, and
507904 (RainExtinguishesFires) and SkyrimCheatMenu's 333213 / 461179-461185 have no match.
"""

def pct(a, b): return '%.1f%%' % (100.0 * a / b) if b else '-'
ucount = collections.Counter(k for _, _, k, _ in use)
md = ['# Dropped Address Library IDs: what the code matcher recovers', '',
      'Generated by `tools/idmatch/match.py` from SkyrimSE.exe 1.6.1170 and 1.7.104 and the Address Library files '
      '(1.6.1170, 1.7.99, 1.7.104). Rerun `tools/idmatch/run.sh` to regenerate. Per-ID verdicts (unmatched IDs not listed): '
      '`evidence/matched_ids.csv` (IDs only, no offsets).', '',
      '%d IDs of 1.6.1170 have no 1.7.104 entry. Anchored function pairs: %d, vtables compared: %d.' % (len(dropped), len(anch), vt), '',
      '| Kind | Dropped | High | Medium | Conflict | No new ID | Unmatched | Used by the DLL |',
      '|---|---:|---:|---:|---:|---:|---:|---:|']
for k, t in tot.most_common():
    g = got[k]
    md.append('| %s | %d | %d (%s) | %d (%s) | %d | %d | %d (%s) | %d (%s) |' % (k, t, g['high'], pct(g['high'], t), g['medium'], pct(g['medium'], t),
              g['conflict'], g['no-new-id'], g['unmatched'], pct(g['unmatched'], t), ucount[k], pct(ucount[k], t)))
md.append('| **All** | **%d** | **%d (%s)** | **%d (%s)** | %d | %d | **%d (%s)** | **%d (%s)** |' % (len(dropped), allc['high'], pct(allc['high'], len(dropped)),
          allc['medium'], pct(allc['medium'], len(dropped)), allc['conflict'], allc['no-new-id'], allc['unmatched'],
          pct(allc['unmatched'], len(dropped)), len(use), pct(len(use), len(dropped))))
rc = collections.Counter(r for v in res.values() if v['verdict'] == 'high' for r in v['routes'])
md += ['', 'Routes behind high verdicts (one ID can have several): ' + ', '.join('%s %d' % kv for kv in rc.most_common()) + '.', '',
       'High verdicts left out of `src/remaps_matched.inc`: ' + ('; '.join('%s: %d' % kv for kv in excl.most_common()) or 'none') + '.', '']
md.append(NOTES.strip())
open(os.path.join(ROOT, 'docs', 'research', '1.7-transition', 'ID-MATCHING.md'), 'w', newline='\n').write('\n'.join(md) + '\n')
