import os
OUT = os.environ.get('SKB_OUT', 'evidence')
import sys, pickle, collections, csv
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pe import load
U = os.environ.get("SKB_ROOT", ".") + "/"
R, F = pickle.load(open(os.path.join(OUT, 'rtti.pkl'), 'rb'))
L = {"1170": load(U + "Address Library/SKSE/Plugins/versionlib-1-6-1170-0.bin"), "7104": load(U + "Address Library/SKSE/Plugins/versionlib-1-7-104-0.bin")}
inv = {k: collections.defaultdict(set) for k in L}
for k in L:
    for i, o in L[k].items(): inv[k][o].add(i)
def same(p, q):  # slot targets equal by Address Library ID
    return bool(inv["1170"].get(p, set()) & inv["7104"].get(q, set()))
def known(p, q):
    return bool(inv["1170"].get(p)) and bool(inv["7104"].get(q))
out = []
for n in sorted(set(R["1170"]) & set(R["7104"])):
    for off in sorted(set(R["1170"][n]['vtables']) & set(R["7104"][n]['vtables'])):
        sa = R["1170"][n]['vtables'][off][1]; sb = R["7104"][n]['vtables'][off][1]
        k = len(sb) - len(sa)
        if k <= 0: continue
        best = None
        for j in range(len(sa) + 1):
            pre = [(sa[i], sb[i]) for i in range(j)]; post = [(sa[i], sb[i + k]) for i in range(j, len(sa))]
            pairs = pre + post
            kn = [same(p, q) for p, q in pairs if known(p, q)]
            score = (sum(kn), -sum(1 for x in kn if not x))
            mism = sum(1 for x in kn if not x)
            cand = (mism, -sum(kn), j)
            if best is None or cand < best: best = cand
        mism, nm, j = best
        out.append((n[4:], off, len(sa), len(sb), k, j, -nm, mism))
with open(os.path.join(OUT, 'vtable_insertions.csv'), 'w', newline='') as f:
    w = csv.writer(f); w.writerow(['class', 'subobject_offset', 'slots_1170', 'slots_7104', 'inserted', 'best_insert_index', 'slots_confirmed_by_id', 'slots_contradicting'])
    for r in out: w.writerow([r[0], f"0x{r[1]:X}"] + list(r[2:]))
for r in out: print(f"{r[0][:55]:55} 0x{r[1]:<4X} {r[2]:>3}->{r[3]:<3} +{r[4]} at {r[5]}  confirmed {r[6]} contradicting {r[7]}")
