import os
OUT = os.environ.get('SKB_OUT', 'evidence')
import sys, pickle, collections, csv
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rtti import Image, read_rtti
from pe import load
U = os.environ.get("SKB_ROOT", ".") + "/"
X = {"1170": U + "example-sources/1.6.1170/Skyrim Special Edition/SkyrimSE.exe", "7104": U + "example-sources/skyrim/SkyrimSE.exe"}
LB = {"1170": U + "Address Library/SKSE/Plugins/versionlib-1-6-1170-0.bin", "7104": U + "Address Library/SKSE/Plugins/versionlib-1-7-104-0.bin"}
I = {k: Image(v) for k, v in X.items()}
R = {k: read_rtti(I[k]) for k in I}
L = {k: load(v) for k, v in LB.items()}
pickle.dump((R, {k: I[k].funcs for k in I}), open(os.path.join(OUT, 'rtti.pkl'), 'wb'))
for k in R:
    print(k, 'classes', len(R[k]), 'with vtables', sum(1 for c in R[k].values() if c['vtables']))
