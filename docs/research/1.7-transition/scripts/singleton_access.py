import os
OUT = os.environ.get('SKB_OUT', 'evidence')
import sys,collections,capstone
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from pe import load, PE
from capstone import x86
U = os.environ.get("SKB_ROOT", ".") + "/"
X={"1170":U+"example-sources/1.6.1170/Skyrim Special Edition/SkyrimSE.exe","7104":U+"example-sources/skyrim/SkyrimSE.exe"}
LB={"1170":U+"Address Library/SKSE/Plugins/versionlib-1-6-1170-0.bin","7104":U+"Address Library/SKSE/Plugins/versionlib-1-7-104-0.bin"}
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_64); md.detail=True
for k in X:
    P=PE(X[k]); L=load(LB[k]); g=L[int(sys.argv[1])]; c=collections.Counter(); funcs=0
    for a,e in P.funcs:
        code=P.rd(a,e-a)
        if code is None: continue
        # quick filter: any rip-relative reference to g in this function?
        hit=False; held=set()
        for ins in md.disasm(code,a):
            if ins.id==x86.X86_INS_MOV and len(ins.operands)==2 and ins.operands[1].type==x86.X86_OP_MEM and ins.operands[1].mem.base==x86.X86_REG_RIP:
                if ins.address+ins.size+ins.operands[1].mem.disp==g and ins.operands[0].type==x86.X86_OP_REG:
                    held.add(ins.operands[0].reg); hit=True; continue
            for op in ins.operands:
                if op.type==x86.X86_OP_MEM and op.mem.base in held and op.mem.index==0:
                    c[op.mem.disp]+=1
            # registers overwritten drop out
            if len(ins.operands)>=1 and ins.operands[0].type==x86.X86_OP_REG and ins.operands[0].reg in held and ins.id!=x86.X86_INS_CMP and ins.id!=x86.X86_INS_TEST:
                if not (ins.id==x86.X86_INS_MOV and ins.operands[1].type==x86.X86_OP_MEM and ins.operands[1].mem.base==x86.X86_REG_RIP):
                    held.discard(ins.operands[0].reg)
            if ins.id in (x86.X86_INS_RET,x86.X86_INS_CALL): held.clear() if ins.id==x86.X86_INS_RET else held.intersection_update({x86.X86_REG_RBX,x86.X86_REG_RSI,x86.X86_REG_RDI,x86.X86_REG_RBP,x86.X86_REG_R12,x86.X86_REG_R13,x86.X86_REG_R14,x86.X86_REG_R15})
        funcs+=hit
    import pickle; pickle.dump(c,open(os.path.join(OUT, f"disp_{sys.argv[1]}_{k}.pkl"),"wb")); top=sorted(c.items(),key=lambda x:-x[1])[:6]
    print(k,"functions loading the global:",funcs,"| member displacements used (disp:count):",[(hex(d),n) for d,n in top])
