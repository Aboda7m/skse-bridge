import os
OUT = os.environ.get('SKB_OUT', 'evidence')
import sys, pickle, collections, csv, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pe import load
U = os.environ.get("SKB_ROOT", ".") + "/"
LB = {"1170": U + "Address Library/SKSE/Plugins/versionlib-1-6-1170-0.bin", "7104": U + "Address Library/SKSE/Plugins/versionlib-1-7-104-0.bin"}
R, F = pickle.load(open(os.path.join(OUT, 'rtti.pkl'), 'rb'))
L = {k: load(v) for k, v in LB.items()}
inv = {k: collections.defaultdict(list) for k in L}
for k in L:
    for i, o in L[k].items():
        inv[k][o].append(i)
def sid(k, rva):
    ids = inv[k].get(rva)
    return min(ids) if ids else None
def demangle(n):
    n = n[4:] if n.startswith('.?A') else n
    return n
a, b = R["1170"], R["7104"]
only_old = sorted(set(a) - set(b)); only_new = sorted(set(b) - set(a))
with open(os.path.join(OUT, 'rtti_classes_added_removed.txt'), 'w') as f:
    f.write(f"# RTTI type names with a CompleteObjectLocator, SkyrimSE.exe 1.6.1170 vs 1.7.104\n# only in 1.6.1170: {len(only_old)}\n")
    for n in only_old: f.write(f"- {n}\n")
    f.write(f"# only in 1.7.104: {len(only_new)}\n")
    for n in only_new: f.write(f"+ {n}\n")
print("only old", len(only_old), "only new", len(only_new))
# base displacement changes
rows = []
for n in sorted(set(a) & set(b)):
    ba = {(x[0], x[2], x[3]): x[1] for x in (a[n]['bases'] or [])}
    bb = {(x[0], x[2], x[3]): x[1] for x in (b[n]['bases'] or [])}
    la = [x[0] for x in a[n]['bases'] or []]; lb = [x[0] for x in b[n]['bases'] or []]
    changed = [(k[0], ba[k], bb[k]) for k in ba if k in bb and ba[k] != bb[k]]
    added = [x for x in lb if x not in la]; removed = [x for x in la if x not in lb]
    if changed or added or removed:
        rows.append((n, len(la), len(lb), changed, added, removed))
with open(os.path.join(OUT, 'base_offset_changes.csv'), 'w', newline='') as f:
    w = csv.writer(f); w.writerow(['class', 'bases_1170', 'bases_7104', 'moved_bases(name:old->new)', 'bases_added', 'bases_removed'])
    for n, x, y, ch, ad, rm in rows:
        w.writerow([n, x, y, '; '.join(f"{c}:0x{o:X}->0x{p:X}" for c, o, p in ch), '; '.join(ad), '; '.join(rm)])
print("classes with base list/offset changes", len(rows))
# vtable changes
vrows = []; cnt = collections.Counter()
for n in sorted(set(a) & set(b)):
    for off in sorted(set(a[n]['vtables']) | set(b[n]['vtables'])):
        va = a[n]['vtables'].get(off); vb = b[n]['vtables'].get(off)
        if not va or not vb:
            cnt['vtable only in one version'] += 1
            vrows.append((n, off, len(va[1]) if va else '', len(vb[1]) if vb else '', 'subobject vtable present in one version only', '')); continue
        sa = [sid("1170", x) for x in va[1]]; sb = [sid("7104", x) for x in vb[1]]
        cnt['vtables compared'] += 1
        if len(sa) == len(sb):
            diff = [i for i, (p, q) in enumerate(zip(sa, sb)) if p is not None and q is not None and p != q]
            if diff:
                cnt['same count, slot IDs differ'] += 1
                vrows.append((n, off, len(sa), len(sb), 'same count; differing slots ' + ','.join(map(str, diff[:12])), ''))
            continue
        k = len(sb) - len(sa)
        cnt['slot count changed'] += 1
        # first divergence
        i = next((j for j in range(min(len(sa), len(sb))) if sa[j] is not None and sb[j] is not None and sa[j] != sb[j]), min(len(sa), len(sb)))
        tail_ok = None
        if k > 0:
            ta, tb = sa[i:], sb[i + k:]
            tail_ok = all(p is None or q is None or p == q for p, q in zip(ta, tb)) and len(ta) == len(tb)
            desc = f"+{k} slot(s); first difference at index {i}; old slots from {i} reappear shifted by {k}: {tail_ok}"
        else:
            ta, tb = sa[i - k:], sb[i:]
            tail_ok = all(p is None or q is None or p == q for p, q in zip(ta, tb)) and len(ta) == len(tb)
            desc = f"{k} slot(s); first difference at index {i}; remaining slots match after removal: {tail_ok}"
        vrows.append((n, off, len(sa), len(sb), desc, i))
with open(os.path.join(OUT, 'vtable_changes.csv'), 'w', newline='') as f:
    w = csv.writer(f); w.writerow(['class', 'subobject_offset', 'slots_1170', 'slots_7104', 'change', 'first_diff_index'])
    for r in vrows: w.writerow([r[0], f"0x{r[1]:X}"] + list(r[2:]))
print(cnt)
# group slot-count changes by root interface: for each changed vtable, print class
ch = [r for r in vrows if isinstance(r[2], int) and isinstance(r[3], int) and r[2] != r[3]]
print("vtables with count change:", len(ch))
roots = collections.Counter((r[3]-r[2], r[5]) for r in ch)
print(roots.most_common(20))
