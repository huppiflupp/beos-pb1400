#!/usr/bin/env python3
"""patch-disk.py PPC_DIR ORIGINAL.hd OUT.hd: changes text files inside your BFS image in place (same length, comments are sacrificed).
patch-disk.py --refresh PPC_DIR DISK: brings an already used disk to the same state in place (Bootscript, device name), all other data stays."""
import sys,os
if len(sys.argv)!=4: sys.exit(__doc__)
REFRESH=sys.argv[3] if sys.argv[1]=='--refresh' else ''; B=(sys.argv[2] if REFRESH else sys.argv[1])+'/'; d=bytearray() if REFRESH else bytearray(open(sys.argv[2],'rb').read())
NET=r'''N=/boot/home/config/settings/network
[ -f $N ]||printf 'GLOBAL:\n\tHOSTNAME = pb1400\n\tDNS_ENABLED = 1\n\tDNS_PRIMARY = 10.0.2.2\n\tROUTER = 10.0.2.2\n\tVERSION = V1.00\n\tINTERFACES = interface0\ninterface0:\n\tDEVICECONFIG = etherpci\n\tDEVICELINK = /dev/net/etherpci/0\n\tDEVICETYPE = ETHERNET\n\tPRETTYNAME = PC Card\n\tIPADDRESS = 10.0.2.15\n\tNETMASK = 255.255.255.0\n\tENABLED = 1\n'>$N
(sleep 9;mkdir /CD;mount -ro -t iso9660 /dev/disk/ide/atapi/0/slave/0/raw /CD||rmdir /CD)&
'''
MAC=b'\x29Macintosh\x01\x32IBM PC/AT or clone'; PB=b'\x20\x1c'+b'PowerBook 1400'.ljust(28,b'\0')      # packed PEF block in libbe.so ("About BeOS"), same length
ST=bytes.fromhex('0010028001e000200010032002580040001004000300 0080'.replace(' ','')); SN=ST.replace(b'\0\x10\2',b'\0\x0f\2',1).replace(b'\0\x10\3',b'\0\x0f\3').replace(b'\0\x10\4',b'\0\x0f\4')   # app_server/stub: 16-bit modes as 15 bits (Mac: 5-5-5)
SWAPS=[(MAC,PB,'device name'),(ST,SN,'15-bit modes')]; assert all(len(a)==len(b) and a!=b for a,b,_ in SWAPS)
POS=0x5a1c800      # position of the Bootscript in the image
def edit(path,fn):
    old=open(B+path,'rb').read(); o=[]; i=d.find(old)
    assert i>=0,('not contiguous',path); assert d.find(old,i+1)<0
    new=fn(old.decode('latin1')).encode('latin1'); assert len(new)<=len(old),(path,len(new),len(old))
    d[i:i+len(old)]=new+b'#'*(len(old)-len(new)-1)+(b'\n' if len(new)<len(old) else b''); print(path,hex(i),len(old),'->',len(new))
FONTS='Baskerville* Classical* Commercial* Copperplate* Embassy* Humanist* Monospace821* VAG* Zurich*'
def boot(s):       # move rarely used fonts out of the search path once (faster startup)
    s='# PB1400\n'+'\n'.join(z for z in s[s.index('launch () {'):].split('\n') if not z.lstrip().startswith('#'))
    a='exec >/dev/null 2>&1\n'; assert s.count(a)==1
    if os.environ.get('BOOTLOG') and not REFRESH: s=s.replace(a,'exec >/boot/home/o 2>&1\necho PB1400: Bootscript is alive\nset -x\n')
    if os.environ.get('PLAIN'): return s        # comparison disk without the additions
    b='SAFEMODE=`/bin/safemode`'; assert s.count(b)==1
    return s.replace(b,'S=/boot/home/unused-fonts\n[ -d $S ] || { mkdir $S; cd /boot/beos/etc/fonts/ttfonts; mv '+FONTS+' $S; cd /; }\n'+NET+os.environ.get('EXTRA','')+b)
if REFRESH:
    import mmap
    with open(REFRESH,'r+b') as h:
        m=mmap.mmap(h.fileno(),0); old=open(B+'beos/system/boot/Bootscript','rb').read(); n=len(old)
        if m[POS:POS+9]!=b'# PB1400\n': print('the Bootscript is no longer in its old place, left unchanged')
        else:
            new=boot(old.decode('latin1')).encode('latin1'); assert len(new)<n,(len(new),n); m[POS:POS+n]=new+b'#'*(n-len(new)-1)+b'\n'
        for x,y,what in SWAPS:
            i=-1
            while (i:=m.find(x,i+1))>=0: m[i:i+len(y)]=y; print(what,'patched at',hex(i))
        m.flush()
    sys.exit()
edit('beos/system/boot/Bootscript',boot)
for x,y,what in SWAPS:
    while (i:=d.find(x))>=0: d[i:i+len(y)]=y; print(what,'patched at',hex(i))
# grow the BFS from 120832 to 131072 blocks (as far as the existing block bitmap reaches)
import struct
assert struct.unpack_from('>q',d,48)[0]==120832 and not any(d[2048+120832//8:2048+131072//8])
struct.pack_into('>q',d,48,131072); d+=bytes(131072*2048-len(d))
open(sys.argv[3],'wb').write(d)
