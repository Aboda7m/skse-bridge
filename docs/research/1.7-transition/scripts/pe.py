import os
OUT = os.environ.get('SKB_OUT', 'evidence')
import struct,bisect
U = os.environ.get("SKB_ROOT", ".") + "/"
EXE={"1170":U+"example-sources/1.6.1170/Skyrim Special Edition/SkyrimSE.exe","7104":U+"example-sources/skyrim/SkyrimSE.exe"}
LIB={"1170":U+"Address Library/SKSE/Plugins/versionlib-1-6-1170-0.bin","7104":U+"Address Library/SKSE/Plugins/versionlib-1-7-104-0.bin"}
def load(path):
    d=open(path,'rb').read(); p=0
    fmt=struct.unpack_from('<i',d,p)[0]; p+=20
    if fmt==5:
        n=struct.unpack_from('<i',d,92)[0]; arr=struct.unpack_from('<%dI'%n,d,96)
        return {i:o for i,o in enumerate(arr) if o}
    nl=struct.unpack_from('<i',d,p)[0]; p+=4+nl
    ps,cnt=struct.unpack_from('<2i',d,p); p+=8
    out={}; pid=0; poff=0
    for _ in range(cnt):
        t=d[p]; p+=1; lo=t&0xF; hi=t>>4
        def rd(k,prev):
            nonlocal p
            if k==0: v=struct.unpack_from('<Q',d,p)[0]; p+=8
            elif k==1: v=prev+1
            elif k==2: v=prev+d[p]; p+=1
            elif k==3: v=prev-d[p]; p+=1
            elif k==4: v=prev+struct.unpack_from('<H',d,p)[0]; p+=2
            elif k==5: v=prev-struct.unpack_from('<H',d,p)[0]; p+=2
            elif k==6: v=struct.unpack_from('<H',d,p)[0]; p+=2
            elif k==7: v=struct.unpack_from('<I',d,p)[0]; p+=4
            return v
        i=rd(lo,pid); tp=poff//ps if hi&8 else poff; o=rd(hi&7,tp)
        if hi&8:o*=ps
        out[i]=o; pid=i; poff=o
    return out
class PE:
    def __init__(s,path):
        d=s.d=open(path,'rb').read(); e=struct.unpack_from('<I',d,0x3c)[0]; n=struct.unpack_from('<H',d,e+6)[0]; opt=struct.unpack_from('<H',d,e+20)[0]; st=e+24+opt
        s.secs=[struct.unpack_from('<8sIIIIIIHHI',d,st+40*i) for i in range(n)]
        dd=e+24+112; ex_rva,ex_sz=struct.unpack_from('<II',d,dd+3*8)
        raw=s.rd(ex_rva,ex_sz); s.funcs=sorted(struct.unpack_from('<III',raw,12*i)[:2] for i in range(ex_sz//12))
        s.starts=[f[0] for f in s.funcs]
    def rd(s,rva,k):
        for nm,vs,va,rs,ro,*_ in s.secs:
            if va<=rva<va+max(vs,rs): return s.d[ro+rva-va:ro+rva-va+k]
    def is_exec(s,rva):
        for sec in s.secs:
            if sec[2]<=rva<sec[2]+max(sec[1],sec[3]): return bool(sec[9]&0x20000000)
        return False
    def func_of(s,rva):
        i=bisect.bisect_right(s.starts,rva)-1
        if i>=0 and s.funcs[i][0]<=rva<s.funcs[i][1]: return s.funcs[i]
