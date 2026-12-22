#!/bin/bash
# STAGE2=stage2.bin install-from-netbsd.sh KERNEL.elf TARGET [write]   puts a kernel on key 3 of the boot menu (the slot of the NetBSD rescue kernel, file "PB1400 Notfall").
#   TARGET = address of the PowerBook (running NetBSD, ssh as root) or a file holding the HFS partition (dry run).
# Without "write" it only checks. The previous kernel and the boot blocks are backed up first. Mac OS and key 2 stay untouched.
set -eo pipefail
K=$1; Z=$2; MODE=${3:-check}; : "${STAGE2:?}"; T=$(mktemp -d); trap 'rm -rf $T' EXIT; BK=$PWD/backup/key3-$(date +%Y%m%d-%H%M%S)
if [ -f "$Z" ]; then G=$(readlink -f "$Z"); S(){ sh -c "$1"; }; else G=/dev/rdk0
 S(){ ssh -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=40 root@$Z "$1"; }; fi
S "dd if=$G bs=512 count=3 2>/dev/null" > $T/head
read CS CN < <(python3 -I -c "import struct,sys; m=open(sys.argv[1],'rb').read()[1024:1536]; al,=struct.unpack('>I',m[20:24]); st,=struct.unpack('>H',m[28:30]); a,n=struct.unpack('>HH',m[0x96:0x9a]); print(st+a*al//512, n*al//512)" $T/head)
S "dd if=$G bs=512 skip=$CS count=$CN 2>/dev/null" > $T/cat_
python3 -I - $T "$K" "$STAGE2" <<'P'
import struct,sys
t=sys.argv[1]; b=bytearray(open(t+'/head','rb').read()); assert len(b)==1536 and b[:2]==b'LK' and b[1024:1026]==b'BD','no HFS boot blocks'
m=b.find(b'PBBN',0x190,1024); n=b.find(b'PBBM',0x190,1024); assert m>0 and n>0,'boot menu without key 3'
ofs,ln=struct.unpack('>II',b[m-8:m]); o2,l2=struct.unpack('>II',b[n-8:n]); assert ofs and ln and ofs%512==0,'key 3 is empty'
al,=struct.unpack('>I',b[1044:1048]); st,=struct.unpack('>H',b[1052:1054]); blk=(ofs//512-st)*512//al; cat_=open(t+'/cat_','rb').read()
found=[]
for name in (b'PB1400 Notfall',):
    i=-1
    while (i:=cat_.find(bytes([len(name)])+name,i+1))>=0:
        d=i+1+len(name); d+=d&1
        for q in (d,d+1):
            if cat_[q:q+2]==b'\2\0' and struct.unpack('>H',cat_[q+74:q+76])[0]==blk: found.append((struct.unpack('>I',cat_[q+30:q+34])[0],struct.unpack('>H',cat_[q+76:q+78])[0]*al))
assert len(set(found))==1,('kernel file not unique in the catalog',found)
room=min(found[0]); s2=open(sys.argv[3],'rb').read(); assert len(s2)==4096 and s2[0x800:0x804]==b'PB14'
new=s2+open(sys.argv[2],'rb').read(); new+=bytes(-len(new)%512); assert new[4096:4100]==b'\x7fELF'
print(f'key 3 now: {ln} bytes at sector {ofs//512}, room for {room} bytes; new {len(new)} bytes'); print(f'key 2 stays: {l2} bytes at sector {o2//512}')
assert len(new)<=room and ln<=room,'does not fit'; assert ofs+room<=o2 or o2+l2<=ofs,'overlaps key 2'
b[m-4:m]=struct.pack('>I',len(new)); open(t+'/new','wb').write(new); open(t+'/bb','wb').write(b[:1024]); open(t+'/w','w').write(f'{ofs//512} {(ln+511)//512} {len(new)//512}\n')
P
read SEC OLD N < $T/w
[ "$MODE" = write ] || { echo "checked only, nothing written"; exit 0; }
mkdir -p $BK; head -c1024 $T/head > $BK/bootblocks.bin; S "dd if=$G bs=512 skip=$SEC count=$OLD 2>/dev/null" > $BK/kernel-sector-$SEC.bin
[ $(stat -c %s $BK/kernel-sector-$SEC.bin) = $((OLD*512)) ] && [ "$(dd if=$BK/kernel-sector-$SEC.bin bs=1 skip=2048 count=4 2>/dev/null)" = PB14 ] || { echo "backup incomplete, nothing written"; exit 1; }
echo "backed up: $BK"
h(){ sha256sum "$1" | cut -d' ' -f1; }; remote(){ S "dd if=$G bs=512 skip=$1 count=$2 2>/dev/null" | sha256sum | cut -d' ' -f1; }
S "cat > /tmp/t3-new; dd if=/tmp/t3-new of=$G bs=512 seek=$SEC conv=notrunc 2>/dev/null; rm /tmp/t3-new; sync" < $T/new
[ "$(remote $SEC $N)" = "$(h $T/new)" ] || { echo "kernel written incorrectly, boot blocks unchanged"; exit 1; }
S "cat > /tmp/t3-bb; dd if=/tmp/t3-bb of=$G bs=512 count=2 conv=notrunc 2>/dev/null; rm /tmp/t3-bb; sync" < $T/bb
[ "$(remote 0 2)" = "$(h $T/bb)" ] && echo "key 3 = $(basename $K), checksums match" || { echo "BOOT BLOCKS WRONG: write back $BK/bootblocks.bin at once"; exit 1; }
