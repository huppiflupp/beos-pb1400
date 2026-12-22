#!/usr/bin/env python3
"""BFS reader (read-only): bfs-extract.py IMAGE OFFSET ls|x [OUT_DIR]"""
import sys,os,struct,mmap,stat
img,off,cmd=sys.argv[1],int(sys.argv[2],0),sys.argv[3]
out_dir=sys.argv[4] if len(sys.argv)>4 else None
f=open(img,'rb'); m=mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ)
for so in (0,512):
    sb=m[off+so:off+so+200]
    if sb[32:36]==b'BFS1': E='>';break
    if sb[32:36]==b'1SFB': E='<';break
else: sys.exit('not a BFS volume')
bs,_,nb,ub,isz,_,bpag,ags,nag=struct.unpack(E+'IIqqiiiii',sb[40:84])
U=lambda fmt,b,o=0: struct.unpack_from(E+fmt,b,o)
def run(b,o): return U('iHH',b,o)
def addr(r): return off+((r[0]<<ags)+r[1])*bs
root=run(sb,84+4+8+8+8+4)
def inode(p):
    b=m[p:p+isz]
    if U('i',b)[0]!=0x3bbe0ad9: raise ValueError('inode magic @%#x'%(p-off))
    return b
def data(b):
    size=U('q',b,208)[0]; out=[];got=0
    def rd(r):
        nonlocal got
        if r[2]==0 or got>=size: return
        n=r[2]*bs; out.append(m[addr(r):addr(r)+n]); got+=n
    for i in range(12): rd(run(b,72+8*i))
    if got<size:
        r=run(b,176); t=m[addr(r):addr(r)+r[2]*bs]
        for i in range(0,len(t),8): rd(run(t,i))
    if got<size:
        r=run(b,192); t=m[addr(r):addr(r)+r[2]*bs]
        for i in range(0,len(t),8):
            q=run(t,i)
            if q[2]==0: continue
            u=m[addr(q):addr(q)+q[2]*bs]
            for j in range(0,len(u),8): rd(run(u,j))
    d=b''.join(out)[:size]
    if len(d)!=size: raise ValueError('short read %d/%d'%(len(d),size))
    return d
def tree(d):
    ns=U('i',d,4)[0]; n=U('q',d,16)[0]
    while True:
        k,l=U('HH',d,n+24); vo=(n+28+l+7)&~7
        idx=U('%dH'%k,d,vo); 
        if U('q',d,n+16)[0]==-1: break
        n=U('q',d,vo+2*k)[0] if k else U('q',d,n+16)[0]
    while n!=-1:
        k,l=U('HH',d,n+24); vo=(n+28+l+7)&~7
        idx=U('%dH'%k,d,vo); vals=U('%dq'%k,d,vo+2*k); a=0
        for e,v in zip(idx,vals):
            yield d[n+28+a:n+28+e].decode('utf-8','replace'),v; a=e
        n=U('q',d,n+8)[0]
def walk(p,path):
    b=inode(p); mode=U('i',b,20)[0]; fl=U('i',b,24)[0]
    if stat.S_ISDIR(mode):
        if cmd=='ls': print('d %10s %s'%('',path or '/'))
        elif out_dir: os.makedirs(out_dir+path,exist_ok=True)
        for n,v in sorted(tree(data(b))):
            if n in('.','..') or '/' in n: continue
            try: walk(off+v*bs,path+'/'+n)
            except Exception as e: print('ERROR',path+'/'+n,e,file=sys.stderr)
    elif stat.S_ISLNK(mode):
        t=(data(b) if fl&0x40 else b[72:216]).split(b'\0')[0].decode('utf-8','replace')
        print('l %10s %s -> %s'%('',path,t))   # links are only listed, not created
    else:
        if cmd=='ls': print('f %10d %s'%(U('q',b,208)[0],path))
        else: open(out_dir+path,'wb').write(data(b))
print('# %s bs=%d blocks=%d endian=%s'%(sb[:32].split(b'\0')[0].decode(),bs,nb,E),file=sys.stderr)
walk(addr(root),'')
