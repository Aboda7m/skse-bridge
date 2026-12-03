import os
OUT = os.environ.get('SKB_OUT', 'evidence')
import sys,collections,capstone,hashlib,bisect
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from pe import load, PE
U = os.environ.get("SKB_ROOT", ".") + "/"
P={"1170":PE(U+"example-sources/1.6.1170/Skyrim Special Edition/SkyrimSE.exe"),"7104":PE(U+"example-sources/skyrim/SkyrimSE.exe")}
L={"1170":load(U+"Address Library/SKSE/Plugins/versionlib-1-6-1170-0.bin"),"7104":load(U+"Address Library/SKSE/Plugins/versionlib-1-7-104-0.bin")}
a,b=L["1170"],L["7104"]
both=set(a)&set(b); dropped=set(a)-set(b); new=set(b)-set(a)
print("IDs 1.6.1170",len(a),"1.7.104",len(b),"both",len(both),"dropped",len(dropped),"new",len(new),"new min",min(new),"max",max(new))
fs={k:dict(P[k].funcs) for k in P}
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_64); md.detail=True
def fhash(k,off):
    e=fs[k].get(off)
    if not e: return None
    code=P[k].rd(off,e-off); h=hashlib.sha1(); n=0
    for ins in md.disasm(code,off):
        n+=ins.size
        # mask rel/rip displacement: keep mnemonic + operand types
        ops=[]
        for op in ins.operands:
            if op.type==capstone.x86.X86_OP_IMM and ins.group(capstone.CS_GRP_JUMP) or ins.group(capstone.CS_GRP_CALL): ops.append('T')
            elif op.type==capstone.x86.X86_OP_MEM and op.mem.base==capstone.x86.X86_REG_RIP: ops.append('R')
            elif op.type==capstone.x86.X86_OP_IMM: ops.append(str(op.imm))
            elif op.type==capstone.x86.X86_OP_REG: ops.append(ins.reg_name(op.reg))
            else: ops.append(f"m{op.mem.base}:{op.mem.index}:{op.mem.scale}:{op.mem.disp}")
        h.update((ins.mnemonic+' '+','.join(ops)+';').encode())
    if n!=len(code): return None
    return h.hexdigest()+f":{len(code)}"
code_dropped=[i for i in dropped if a[i] in fs["1170"]]
code_new=[i for i in new if b[i] in fs["7104"]]
print("dropped IDs that are .pdata functions in 1.6.1170:",len(code_dropped),"| new IDs that are .pdata functions in 1.7.104:",len(code_new))
hn=collections.defaultdict(list)
for i in code_new:
    h=fhash("7104",b[i])
    if h: hn[h].append(i)
c=collections.Counter(); ex=[]
for i in code_dropped:
    h=fhash("1170",a[i])
    if not h: c["undecodable"]+=1; continue
    m=hn.get(h)
    if not m: c["no identical new function"]+=1
    elif len(m)==1: c["exactly one identical new function (likely renumbered)"]+=1; ex.append((i,m[0],int(h.split(':')[1])))
    else: c["several identical new functions (ambiguous)"]+=1
print(c)
ex.sort(key=lambda x:-x[2])
print("largest examples:",ex[:12])
known={47286:523983,82331:524270,77235:524254,13358:523463}
print("known NG pairs reproduced:",{o:(o,n) in [(x,y) for x,y,_ in ex] for o,n in known.items()})
for t in (42425,51953,51956,441752,33638,33637): print(t,"in 1.7.104:",t in b)
import csv
with open(os.path.join(OUT, 'renumbered_candidates.csv'),'w',newline='') as f:
    w=csv.writer(f); w.writerow(['old_id_1.6.1170','new_id_1.7.104','function_bytes']); [w.writerow(r) for r in sorted(ex)]
