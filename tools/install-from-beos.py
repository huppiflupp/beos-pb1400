#!/usr/bin/env python3
"""install-from-beos.py KERNEL.elf [write]: put a kernel on key 3 of the boot menu while BeOS is running (telnet + FTP). Same checks as install-from-netbsd.sh.
Without "write" it only checks. Backs up the boot blocks and the previous kernel to backup/ first. Key 2 and Mac OS stay untouched.
Env: HOST, LOGIN, PASSWORD, STAGE2 (stage2.bin from netbsd-pb1400/boot)"""
import sys,os,struct,subprocess,ftplib,io,hashlib,time
H=os.path.dirname(os.path.abspath(__file__)); Z=os.environ['HOST']; R='/dev/disk/ide/ata/0/master/0/raw'; T='/boot/var/tmp'
def be(*b):
    r=subprocess.run([sys.executable,H+'/beos-telnet.py',*b],capture_output=True,text=True,env={**os.environ,'TIMEOUT':'90'})
    if r.returncode: sys.exit('Telnet: '+r.stdout+r.stderr)
    return r.stdout
def ftp():
    f=ftplib.FTP(Z,timeout=30); f.login(os.environ['LOGIN'],os.environ['PASSWORD']); f.voidcmd('TYPE I'); return f
def fetch(sec,n):
    be(f'dd if={R} of={T}/t3 bs=512 skip={sec} count={n} 2>/dev/null'); b=io.BytesIO(); f=ftp(); f.retrbinary(f'RETR {T}/t3',b.write); f.quit(); d=b.getvalue()
    if len(d)!=n*512: sys.exit(f'incomplete read: {len(d)} instead of {n*512}')
    return d
def crc(d): return subprocess.run(['cksum'],input=d,capture_output=True).stdout.decode().split()[:2]      # md5sum in BeOS PPC gives wrong results, cksum is right
def store(sec,d,name):
    f=ftp(); f.storbinary(f'STOR {T}/{name}',io.BytesIO(d)); f.quit()
    if be(f'cksum < {T}/{name}').split('\n')[1].split()[:2]!=crc(d): sys.exit('transfer corrupted, nothing written')
    be(f'dd if={T}/{name} of={R} bs=512 seek={sec} conv=notrunc 2>/dev/null; sync; rm {T}/{name}'); r=fetch(sec,len(d)//512); be(f'rm {T}/t3'); return r==d
pm=fetch(0,16); P=[struct.unpack('>II',pm[i*512+8:i*512+16]) for i in range(1,16) if pm[i*512:i*512+2]==b'PM' and pm[i*512+48:i*512+57]==b'Apple_HFS']
assert len(P)==1,P; G,GN=P[0]
b=bytearray(fetch(G,3)); assert b[:2]==b'LK' and b[1024:1026]==b'BD','no HFS boot blocks'
m=b.find(b'PBBN',0x190,1024); n=b.find(b'PBBM',0x190,1024); assert m>0 and n>0,'boot menu without key 3'
ofs,ln=struct.unpack('>II',b[m-8:m]); o2,l2=struct.unpack('>II',b[n-8:n]); assert ofs and ln and ofs%512==0,'key 3 is empty'
al,=struct.unpack('>I',b[1044:1048]); st,=struct.unpack('>H',b[1052:1054]); a,k=struct.unpack('>HH',b[1024+0x96:1024+0x9a]); blk=(ofs//512-st)*512//al
print(f'partition at {G}, catalog {k*al//1024} KB'); cat=fetch(G+st+a*al//512,k*al//512); py=set(); i=-1; name=b'PB1400 Notfall'   # file name used by netbsd-pb1400/boot/notfall.py
while (i:=cat.find(bytes([len(name)])+name,i+1))>=0:
    d=i+1+len(name); d+=d&1
    for q in (d,d+1):
        if cat[q:q+2]==b'\2\0' and struct.unpack('>H',cat[q+74:q+76])[0]==blk: py.add((struct.unpack('>I',cat[q+30:q+34])[0],struct.unpack('>H',cat[q+76:q+78])[0]*al))
assert len(py)==1,('kernel file not unique in the catalog',py); room=min(py.pop())
s2=open(os.environ['STAGE2'],'rb').read(); assert len(s2)==4096 and s2[0x800:0x804]==b'PB14'
new=s2+open(sys.argv[1],'rb').read(); new+=bytes(-len(new)%512); assert new[4096:4100]==b'\x7fELF'
print(f'key 3 now: {ln} bytes at sector {ofs//512}, room for {room} bytes; new {len(new)} bytes'); print(f'key 2 stays: {l2} bytes at sector {o2//512}')
assert len(new)<=room and ln<=room,'does not fit'; assert ofs+room<=o2 or o2+l2<=ofs,'overlaps key 2'; assert ofs+room<=GN*512
old=fetch(G+ofs//512,(ln+511)//512); assert old[2048:2052]==b'PB14'; print('previous kernel md5',hashlib.md5(old[4096:]).hexdigest(),len(old))
if sys.argv[2:]!=['write']: be(f'rm {T}/t3'); print('checked only, nothing written'); sys.exit()
S=f'{os.getcwd()}/backup/key3-{time.strftime("%Y%m%d-%H%M%S")}'; os.makedirs(S); open(S+'/bootblocks.bin','wb').write(b[:1024]); open(f'{S}/kernel-sector-{ofs//512}.bin','wb').write(old); print('backed up:',S)
be(f'rm {T}/t3')
if not store(G+ofs//512,new,'t3new'): sys.exit('kernel written incorrectly, boot blocks unchanged')
b[m-4:m]=struct.pack('>I',len(new))
print('key 3 written, read back and identical' if store(G,bytes(b[:1024]),'t3bb') else f'BOOT BLOCKS WRONG: write back {S}/bootblocks.bin')
