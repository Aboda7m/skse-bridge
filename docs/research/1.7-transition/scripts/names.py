import os
OUT = os.environ.get('SKB_OUT', 'evidence')
import pickle, re, collections
R, F = pickle.load(open(os.path.join(OUT, 'rtti.pkl'), 'rb'))
norm = lambda n: re.sub(r'<lambda_[0-9a-f]+>', '<lambda>', re.sub(r'\?A0x[0-9a-f]{8}@', '?A@', n))
na = collections.Counter(norm(n) for n in R["1170"]); nb = collections.Counter(norm(n) for n in R["7104"])
oo = sorted(set(na) - set(nb)); on = sorted(set(nb) - set(na))
print("after normalising anonymous namespaces: only 1.6.1170", len(oo), "only 1.7.104", len(on))
with open(os.path.join(OUT, 'rtti_classes_added_removed.txt'), 'w') as f:
    f.write("# RTTI type names with a CompleteObjectLocator (i.e. polymorphic classes with a vtable),\n"
            "# SkyrimSE.exe 1.6.1170 vs 1.7.104, anonymous-namespace hashes (?A0x........@) normalised to ?A@.\n"
            f"# only in 1.6.1170: {len(oo)}\n")
    for n in oo: f.write(f"- {n}\n")
    f.write(f"# only in 1.7.104: {len(on)}\n")
    for n in on: f.write(f"+ {n}\n")
for n in oo: print("-", n)
for n in on: print("+", n)
