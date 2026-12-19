// Dumps, per .pdata function of a PE32+ image: its range, a hash of its code with addresses masked, and every
// reference it makes (call/jmp rel32 out of the function, rip-relative memory operands).
#include "../../src/insnlen.h"
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <vector>
#include <algorithm>
using namespace std;
static vector<uint8_t> f, mem; static uint32_t imgsz;
template<class T> T rd(size_t o){T v{};memcpy(&v,f.data()+o,sizeof v);return v;}
static bool modrm1(uint8_t op){ if(op<0x40) return (op&7)<4; return op==0x63||op==0x69||op==0x6B||(op>=0x80&&op<=0x8F)||op==0xC0||op==0xC1||op==0xC6||op==0xC7||(op>=0xD0&&op<=0xD3)||op==0xF6||op==0xF7||op==0xFE||op==0xFF; }
static bool nomodrm2(uint8_t op){ return (op>=0x80&&op<=0x8F)||(op>=0xC8&&op<=0xCF)||op==5||op==6||op==7||op==8||op==9||op==0xB||(op>=0x30&&op<=0x37)||op==0x77||op==0xA0||op==0xA1||op==0xA2||op==0xA8||op==0xA9||op==0xAA; }
int main(int c,char**v){
  if(c<2) return 2; FILE*fp=fopen(v[1],"rb"); if(!fp) return 1; fseek(fp,0,SEEK_END); f.resize(ftell(fp)); fseek(fp,0,0); if(fread(f.data(),1,f.size(),fp)!=f.size()) return 1; fclose(fp);
  uint32_t pe=rd<uint32_t>(0x3c); uint16_t ns=rd<uint16_t>(pe+6), opt=rd<uint16_t>(pe+20);
  uint64_t base=rd<uint64_t>(pe+24+24); imgsz=rd<uint32_t>(pe+24+56);
  uint32_t exc=rd<uint32_t>(pe+24+112+3*8), excs=rd<uint32_t>(pe+24+112+3*8+4);
  mem.assign(imgsz,0); size_t sh=pe+24+opt;
  for(int i=0;i<ns;i++){size_t s=sh+i*40; uint32_t vs=rd<uint32_t>(s+8),va=rd<uint32_t>(s+12),rs=rd<uint32_t>(s+16),ro=rd<uint32_t>(s+20),ch=rd<uint32_t>(s+36);
    char nm[9]={0};memcpy(nm,f.data()+s,8); size_t n=min<size_t>(rs,vs?vs:rs); if(ro+n>f.size()) n=f.size()-ro; memcpy(mem.data()+va,f.data()+ro,n);
    printf("S %s %x %x %x\n",nm,va,max(vs,rs),ch);}
  printf("B %llx\n",(unsigned long long)base);
  vector<pair<uint32_t,uint32_t>> fn;
  for(uint32_t e=exc;e+12<=exc+excs;e+=12){uint32_t b,en;memcpy(&b,&mem[e],4);memcpy(&en,&mem[e+4],4); if(b&&en>b&&en<=imgsz) fn.push_back({b,en});}
  sort(fn.begin(),fn.end());
  for(auto [b,e]:fn){
    uint64_t h=1469598103934665603ull; vector<uint8_t> nb; int nref=0; bool bad=false;
    printf("F %x %x\n",b,e);
    for(uint32_t p=b;p<e;){ size_t L=bridge::insn_length(&mem[p],e-p); if(!L){bad=true;break;}
      const uint8_t*q=&mem[p],*end=q+L; uint8_t pre[8];int np=0; bool w=false;
      while(q<end&&(*q==0x66||*q==0x67||*q==0xF2||*q==0xF3||*q==0xF0||*q==0x2E||*q==0x3E||*q==0x26||*q==0x36||*q==0x64||*q==0x65)){ if(np<8)pre[np++]=*q; q++;}
      uint8_t rex=0; if(q<end&&(*q&0xF0)==0x40) rex=*q++;
      uint8_t buf[16]; memcpy(buf,&mem[p],L); int maskAt=-1;
      char key[32]; key[0]=0; char kind=0; uint32_t tgt=0;
      if(q<end){ uint8_t op=*q++; uint32_t nx=p+L;
        if((op==0xE8||op==0xE9)&&q+4<=end){ int32_t r;memcpy(&r,q,4); tgt=nx+r; maskAt=q-&mem[p];
          if(op==0xE8||tgt<b||tgt>=e){kind=op==0xE8?'C':'J'; snprintf(key,32,"%02x",op);} }
        else if(op==0xC4||op==0xC5||op==0x62){}
        else { int map=0; uint8_t op2=0; bool hasm=false;
          if(op==0x0F&&q<end){op2=*q++; if(op2==0x38||op2==0x3A){map=2;q++;hasm=true;} else {map=1;hasm=!nomodrm2(op2);} if(op2>=0x80&&op2<=0x8F){ /*jcc rel32*/ int32_t r;memcpy(&r,q,4); maskAt=q-&mem[p]; } }
          else hasm=modrm1(op);
          if(hasm&&q<end){uint8_t m=*q; if((m>>6)==0&&(m&7)==5&&q+5<=end){int32_t d;memcpy(&d,q+1,4); tgt=nx+d; maskAt=q+1-&mem[p]; kind='M';
              snprintf(key,32,"%02x%02x%s%x%c",map?0x0F:op,map?op2:0,"r",(m>>3)&7,w?'w':'d');}}
        }
      }
      if(maskAt>=0&&maskAt+4<=(int)L) memset(buf+maskAt,0,4);
      for(size_t i=0;i<L;i++){h^=buf[i];h*=1099511628211ull;}
      if(kind){ printf("R %x %c %s %x\n",p,kind,key,tgt); nref++; }
      p+=L; }
    printf("H %x %llx %d %d %d\n",b,(unsigned long long)h,nref,(int)(e-b),bad?1:0);
  }
}
