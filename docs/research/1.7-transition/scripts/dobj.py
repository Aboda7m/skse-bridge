import os
OUT = os.environ.get('SKB_OUT', 'evidence')
import sys,struct,difflib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from rtti import Image
U = os.environ.get("SKB_ROOT", ".") + "/"; B=0x140000000
def table(p, anchor=b"Keyword - Activator Furniture No Player\0"):
    im=Image(p); d=im.d
    i=d.find(anchor)
    for nm,va,sz,ro,rs,ch in im.secs:
        if ro<=i<ro+rs: r=va+i-ro
    j=d.find(struct.pack('<Q',B+r))
    def strp(o):
        q=struct.unpack_from('<Q',d,o)[0]-B
        if not 0<q<0x6000000: return None
        so=im.off(q)
        if so is None or not (32<=d[so]<127): return None
        return d[so:so+80].split(b'\0')[0].decode(errors='replace')
    best=None
    for stride in (16,24,32,40,48):
        o=j; n=0
        while strp(o): n+=1; o+=stride
        o=j-stride; m=0
        while strp(o): m+=1; o-=stride
        if best is None or n+m>best[0]: best=(n+m,stride,j-m*stride)
    cnt,stride,start=best
    return [strp(start+t*stride) for t in range(cnt)], stride
a,sa=table(U+"example-sources/1.6.1170/Skyrim Special Edition/SkyrimSE.exe"); b,sb=table(U+"example-sources/skyrim/SkyrimSE.exe")
print("1.6.1170 entries",len(a),"stride",sa,"| 1.7.104 entries",len(b),"stride",sb)
for op in difflib.SequenceMatcher(a=a,b=b,autojunk=False).get_opcodes():
    if op[0]!='equal': print(op[0],"old idx",op[1],"new idx",op[3],a[op[1]:op[2]],"->",b[op[3]:op[4]])
with open(os.path.join(OUT, 'default_objects_diff.txt'),'w') as f:
    f.write(f"# BGSDefaultObjectManager name table, SkyrimSE.exe 1.6.1170 ({len(a)} entries) vs 1.7.104 ({len(b)} entries)\n")
    for op in difflib.SequenceMatcher(a=a,b=b,autojunk=False).get_opcodes():
        if op[0]!='equal': f.write(f"{op[0]} at old index {op[1]} / new index {op[3]}: {a[op[1]:op[2]]} -> {b[op[3]:op[4]]}\n")
