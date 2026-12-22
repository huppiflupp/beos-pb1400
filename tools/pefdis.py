#!/usr/bin/env python3
"""pefdis.py PEF XMAP|- FUNCTION|0xFROM[-0xTO] ...  : PPC disassembler with symbols, TOC and strings (needs capstone); also the PEF loader for the build"""
import sys,struct,re,bisect
def u32(b,o): return struct.unpack_from('>I',b,o)[0]
class Pef:
    CB=0; DB=0x1000000
    def __init__(s,p,xmap=None,cb=0,db=0x1000000,resolve=None):
        s.CB,s.DB,s.resolve=cb,db,resolve; s.rw={}
        d=s.d=open(p,'rb').read(); n=struct.unpack_from('>H',d,32)[0]
        S=[struct.unpack_from('>iIIIIIBBBB',d,40+28*i) for i in range(n)]
        s.sec=[]
        for h in S:
            _,_,tot,unp,pk,off,kind=h[:7]; r=d[off:off+pk]
            if kind==2: r=s.pidata(r)
            s.sec.append([bytearray(r.ljust(tot,b'\0')) if kind!=4 else r,kind])
        s.code=s.sec[0][0]; s.data=s.sec[1][0]
        L=next(x[0] for x in s.sec if x[1]==4); s.L=L
        s.main=struct.unpack_from('>iI',L,0)
        nlib,nsym,nrs,rio,sto=struct.unpack_from('>IIIII',L,24)
        s.imp=[]
        so=56+24*nlib
        s.libs=[L[sto+u32(L,56+24*k):].split(b'\0')[0].decode() for k in range(nlib)]
        for k in range(nsym):
            v=u32(L,so+4*k)&0xffffff; s.imp.append(L[sto+v:L.index(b'\0',sto+v)].decode('latin1'))
        s.ext={}
        rh=so+4*nsym
        for k in range(nrs):
            si,_,cnt,fo=struct.unpack_from('>HHII',L,rh+12*k); s.reloc(si,L[rio+fo:rio+fo+2*cnt])
        s.names={}; s.byname={}
        if xmap and xmap!='-':
            sect=None
            for l in open(xmap,errors='replace'):
                m=re.match(r'^([0-9A-F]{6,8})\s+(\w\w)\s+(\S+)',l)
                if m:
                    a=int(m[1],16); k=m[2]
                    a+=s.CB if k in('PR','GL') else s.DB
                    s.names.setdefault(a,m[3]); s.byname.setdefault(m[3],a)
                    if k=='RW': s.rw.setdefault(m[3],a)
        tv=s.main[1]; s.toc=u32(s.data,tv+4) if s.main[0]==1 else None
        s.entry=u32(s.data,tv) if s.main[0]==1 else None
        s.keys=sorted(a for a in s.names if a<s.DB)
    def pidata(s,r):
        o=bytearray(); i=0
        def arg():
            nonlocal i
            v=0
            while True:
                b=r[i]; i+=1; v=(v<<7)|(b&127)
                if not b&128: return v
        while i<len(r):
            b=r[i]; i+=1; op=b>>5; c=b&31
            if c==0: c=arg()
            if op==0: o+=bytes(c)
            elif op==1: o+=r[i:i+c]; i+=c
            elif op==2: n=arg()+1; o+=r[i:i+c]*n; i+=c
            elif op in(3,4):
                cu=arg(); n=arg()
                if op==3: com=r[i:i+c]; i+=c
                else: com=bytes(c)
                for _ in range(n): o+=com+r[i:i+cu]; i+=cu
                o+=com
            else: raise ValueError(op)
        return o
    def reloc(s,si,R):
        B=s.sec[si][0]; base=[s.CB,s.DB]; w=[struct.unpack_from('>H',R,2*i)[0] for i in range(len(R)//2)]
        a=0; sc,sd=base; im=0; rep={}
        def add(v):
            nonlocal a
            struct.pack_into('>I',B,a,(u32(B,a)+v)&0xffffffff); a+=4
        def imp(k):
            nonlocal a
            s.ext[(si,a)]=s.imp[k]
            if s.resolve: add(s.resolve(s.imp[k]))
            else: a+=4
        i=0
        while i<len(w):
            x=w[i]; i+=1
            if x>>14==0:
                a+=4*((x>>6)&255)
                for _ in range(x&63): add(sd)
            elif x>>13==2:
                f=(x>>9)&15; n=(x&511)+1
                for _ in range(n):
                    if f==0: add(sc)
                    elif f==1: add(sd)
                    elif f==2: add(sc);add(sd);a+=4
                    elif f==3: add(sc);add(sd)
                    elif f==4: add(sd);a+=4
                    elif f==5: imp(im);im+=1
                    else: raise ValueError('run')
            elif x>>13==3:
                f=(x>>9)&15; k=x&511
                if f==0: imp(k); im=k+1
                elif f==1: sc=base[k]
                elif f==2: sd=base[k]
                elif f==3: add(base[k])
            elif x>>12==8: a+=(x&0xfff)+1
            elif x>>12==9:
                blk=((x>>8)&15)+1; n=(x&255)+1; j=i-1
                rep.setdefault(j,n)
                if rep[j]>0: rep[j]-=1; i=j-blk
                else: del rep[j]
            elif x>>10==0x28: a=((x&1023)<<16)|w[i]; i+=1
            elif x>>10==0x29: k=((x&1023)<<16)|w[i]; i+=1; imp(k); im=k+1
            elif x>>10==0x2c:
                blk=((x>>6)&15)+1; n=((x&63)<<16)|w[i]; j=i-1; i+=1
                rep.setdefault(j,n)
                if rep[j]>0: rep[j]-=1; i=j-blk
                else: del rep[j]
            elif x>>10==0x2d:
                f=(x>>6)&15; k=((x&63)<<16)|w[i]; i+=1
                if f==0: add(base[k])
                elif f==1: sc=base[k]
                elif f==2: sd=base[k]
            else: raise ValueError('reloc %04x'%x)
    def exports(s):
        L=s.L; ho=u32(L,44); p=u32(L,48); n=u32(L,52); sto=u32(L,40); o=ho+4*(1<<p); r={}
        for i in range(n):
            ln=u32(L,o+4*i)>>16; e=o+4*n+10*i; cn,v,si=struct.unpack_from('>IIh',L,e)
            q=sto+(cn&0xffffff); r[L[q:q+ln].decode('latin1')]=v+([s.CB,s.DB][si] if si>=0 else 0)
        return r
    def mem(s,a):
        if a>=s.DB and a-s.DB+4<=len(s.data): return u32(s.data,a-s.DB)
        if 0<=a<len(s.code)-3: return u32(s.code,a)
    def sym(s,a):
        if a in s.names: return s.names[a]
        if 0<=a<len(s.code) and s.keys:
            k=s.keys[max(0,bisect.bisect_right(s.keys,a)-1)]; return '%s+%#x'%(s.names[k],a-k)
        return '%#x'%a
    def text(s,a):
        b=s.data if a>=s.DB else s.code; o=a-s.DB if a>=s.DB else a
        if not 0<=o<len(b): return ''
        z=bytes(b[o:o+90]).split(b'\0')[0]
        return ' "%s"'%z.decode('latin1') if len(z)>2 and all(31<c<127 or c in(9,10,13) for c in z) else ''
    def dis(s,a,e,out=print):
        import capstone
        md=capstone.Cs(capstone.CS_ARCH_PPC,capstone.CS_MODE_32|capstone.CS_MODE_BIG_ENDIAN); md.skipdata=True
        reg={}
        for i in md.disasm(bytes(s.code[a:e]),a):
            if i.address in s.names and i.address!=a: out('%s:'%s.names[i.address])
            c=''; m=re.match(r'^(r\d+), (-?(?:0x)?[0-9a-f]+)\((r2|rtoc)\)$',i.op_str)
            if m and s.toc is not None:
                ad=s.toc+int(m[2],0)
                if i.mnemonic=='lwz':
                    x=s.ext.get((1,ad-s.DB)); v=s.mem(ad)
                    c='= import '+x if x else ('= '+s.sym(v)+s.text(v) if v is not None else '')
                    if v is not None: reg[m[1]]=v
                else: c='toc '+s.sym(ad)
            elif i.mnemonic in('bl','b') or i.mnemonic.startswith('b') and '0x' in i.op_str:
                t=re.search(r'0x[0-9a-f]+$',i.op_str)
                if t and i.mnemonic in('bl','b'): c='-> '+s.sym(int(t[0],16))
            elif i.mnemonic=='addi':
                m=re.match(r'^(r\d+), (r\d+), (-?(?:0x)?[0-9a-f]+)$',i.op_str)
                if m and m[2]=='r2' and s.toc is not None: v=s.toc+int(m[3],0); reg[m[1]]=v; c='= '+s.sym(v)+s.text(v)
                elif m and m[2] in reg: v=reg[m[2]]+int(m[3],0); c='= '+s.sym(v)+s.text(v)
            out('%06x  %-8s %-28s %s'%(i.address,i.mnemonic,i.op_str,c))
if __name__=='__main__':
    p=Pef(sys.argv[1],sys.argv[2])
    print('# entry %s toc %#x data %#x libs %s'%(p.sym(p.entry) if p.entry is not None else p.main,(p.toc or 0),len(p.data),p.libs))
    for w in sys.argv[3:]:
        if w[0].isdigit(): r=w.split('-'); a=int(r[0],16); e=int(r[1],16) if len(r)>1 else a+0x200
        else:
            a=p.byname.get('.'+w,p.byname.get(w)); 
            if a is None: print('?',w); continue
            n=bisect.bisect_right(p.keys,a); e=p.keys[n] if n<len(p.keys) else len(p.code)
        print('\n== %s [%#x-%#x]'%(p.sym(a),a,e)); p.dis(a,e)
