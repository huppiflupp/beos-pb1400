#!/usr/bin/env python3
"""Turns the original BeOS R5 PPC kernel into an ELF for the PB1400 (boot menu, or MAME -quik).
   mkkernel.py PPC_DIR OUT.elf [--mem MB]      Takes the place of Be's "Bootstrap for Macintosh". See docs/PORTING.md"""
import sys,struct,argparse
from pefdis import Pef
ap=argparse.ArgumentParser(); ap.add_argument('ppc'); ap.add_argument('out'); ap.add_argument('--debug',type=int,default=0); ap.add_argument('--trace',default='',help='fn[:s],… log calls (s = 1st argument is text)'); ap.add_argument('--errors',action='store_true'); ap.add_argument('--cf',type=int,default=None,metavar='SECTOR',help='boot disk is the CF card, BFS starts at this sector'); ap.add_argument('--depth',type=int,default=0,help='16 = switch the emulator screen to 16 bits (test)'); ap.add_argument('--mem',type=int,default=48)
A=ap.parse_args(); S=A.ppc+'/beos/system/'; MEM=A.mem<<20; IO=0x50F00000
W=lambda *v: b''.join(struct.pack('>I',x&0xffffffff) for x in v)
KC,KD,KL,FC,FD,FL,INFO,BRK=0x100000,0x190000,0x1f0000,0x200000,0x230000,0x240000,0x250000,0x300000
k=Pef(S+'kernel_mac',S+'kernel_mac.xMAP',KC,KD); ex=k.exports()
f=Pef(S+'add-ons/kernel/file_systems/bfs',None,FC,FD,resolve=lambda n: ex[n])
def codepatch(name,*w,off=0):
    a=k.byname['.'+name]-KC+off; k.code[a:a+4*len(w)]=W(*w)
def rw(name,*w):
    a=k.rw[name]-KD; k.data[a:a+4*len(w)]=W(*w)
BLR=0x4e800020; LI=lambda v: 0x38600000|(v&0xffff)
# --- PB1400 platform patches ---
rw('mac_io',IO); rw('mac_io_physical',IO)
assert k.code[0x5e8dc:0x5e8e0]==W(0x38040010); k.code[0x5e8dc:0x5e8e0]=W(0x38040004)   # SCC: data = control+4
codepatch('init_mac_interrupts',BLR)                 # there is no Grand Central
codepatch('clear_io_interrupt',LI(0),BLR)
codepatch('is_mp_capable',LI(0),BLR)     # otherwise start_other_cpus reads 0xf8000000 (Hammerhead of the PCI Macs): bus error on the real machine before the first output
codepatch('calculate_bus_clock',BLR); rw('bus_clock',33333333)
t=k.rw['init_tbl$38']-KD; assert k.data[t+18:t+20]==b'\x0c\x04'; k.data[t+19]=10   # 9600 baud instead of 19200
# also reserve and map page 0x3000 (low memory, TOC pointer 0x3020), otherwise endless DSIs once the MMU is on
for a in(0x545bc,): assert k.code[a:a+4]==W(0x38801000); k.code[a:a+4]=W(0x38802000)
assert k.code[0x55000:0x55004]==W(0x38a01000); k.code[0x55000:0x55004]=W(0x38a02000)
# our own code: at the end of the code section, its state at the end of the data section
import os
kb=os.path.join(os.environ.get('PB_BUILD',os.path.join(os.path.dirname(os.path.abspath(__file__)),'../build')),'pbcons.bin')
if os.path.exists(kb):
    k.code+=bytes(0x84000-len(k.code)); k.code+=open(kb,'rb').read(); assert KC+len(k.code)<=KD
    k.data+=bytes(0x4a000-len(k.data)+0x1000)
    assert len(k.data)==0x4b000; dat=open(kb.replace('pbcons','pbdata'),'rb').read(); k.data+=dat+bytes(-len(dat)%16)    # our drivers: data from 0x1db000, the driver list first
    old=struct.unpack_from('>I',k.data,k.toc-0x7ffc-KD)[0]; entries=[]
    for q in (old,KD+0x4b000):
        while (x:=struct.unpack_from('>I',k.data,q-KD)[0]): entries.append(x); q+=4
    k.data[k.toc-0x7ffc-KD:k.toc-0x7ff8-KD]=W(KD+len(k.data)); k.data+=W(*entries,0)
    a=k.byname['.scc_out_hw_dependent']-KC; assert k.code[a:a+4]==W(0x7c0802a6)
    k.code[a:a+4]=W(0x48000000|((0x84000-a)&0x3fffffc))
    for i,n in((1,'io_int_dispatch'),(2,'enable_irq'),(3,'disable_irq')):
        a=k.byname['.'+n]-KC; codepatch(n,0x48000000|((0x84000+4*i-a)&0x3fffffc))
    # PMU instead of CUDA: keyboard, mouse (packets arrive through pb_irq), clock, power off, restart
    spr=lambda a,i,l=0: 0x48000000|l|((0x84000+4*i-a)&0x3fffffc)
    a=0x590ec; assert k.byname['.cudaprobe']==KC+0x57a48; k.code[a:a+4]=W(spr(a,6,1)); k.code[0x590f4:0x590f8]=W(0x60000000)   # cudaprobe, adbprobe
    codepatch('swim3_init',LI(-1),BLR); k.code[0x5fd30:0x5fd38]=W(LI(-1),BLR)     # floppy driver: without a SWIM3 it would write 0x80 through a random pointer, which hit the root node of /dev. The second patch makes opening the floppy fail cleanly
    codepatch('adb_send',LI(-1),BLR); codepatch('mouse_get_buttons',LI(2),BLR)
    for i,n in((7,'adb_time'),(8,'adb_set_time'),(9,'adb_shutdown_system'),(10,'adb_restart_system')): codepatch(n,spr(k.byname['.'+n]-KC,i))
    if 1:            # timer: watchdogs; with --debug enters the kernel debugger after n seconds (time base 8.33 MHz)
        a=k.byname['.timer_interrupt']-KC; assert k.code[a:a+4]==W(0x7c0802a6); k.code[a:a+4]=W(0x48000000|((0x84000+16-a)&0x3fffffc))
        k.code[0x84000+20:0x84000+24]=W(A.debug*8333333)
# built-in driver "IDE MAC": Baboon has register spacing 4 instead of 16, auxiliary register 0x38 instead of 0x160, no DMA
def patch(a,old,new): assert k.code[a:a+4]==W(old),(hex(a),k.code[a:a+4].hex()); k.code[a:a+4]=W(new)
patch(0x742bc,0x54002036,0x5400103a); patch(0x74344,0x54002036,0x5400103a)
patch(0x74390,0x3be30160,0x3be30038); patch(0x743dc,0x38030160,0x38030038)
patch(0x74590,0x88630070,0x8863001c)
for a,old,new in((0x53334,0x7c7d42a6,0x7c6d42e6),(0x53338,0x7c9c42a6,0x7c8c42e6),(0x5333c,0x7cbd42a6,0x7cad42e6)): patch(a,old,new)   # get_time_base: mftb instead of mfspr 284/285 (those numbers are write-only), otherwise thread times are wrong (Pulse, ps)
codepatch('create_dma_table_area',LI(-1),BLR)
patch(0x60d88,0x38c00005,0x38c00004)   # frame buffer through pages instead of a BAT (otherwise every driver tried uses up a BAT)
# swap file: with 48 MB RAM the kernel asks for ~104 MB; at most 32 MB here (pairs RAM/swap in MB)
a=k.toc-0x78c-KD; assert struct.unpack_from('>4I',k.data,a)==(0,16,16,48)
for i in range(7): k.data[a+8*i+4:a+8*i+8]=W(16 if i<2 else 32)
patch(0x33f70,struct.unpack('>I',k.code[0x33f70:0x33f74])[0],0x60000000)   # message about missing optional symbols
patch(0x32808,struct.unpack('>I',k.code[0x32808:0x3280c])[0],0x60000000)   # message about opening match files
def isa_io():      # the stub accelerant wants an area "isa_io" (normally only present on PCI Macs): create it once before the frame buffer, pointing at the ROM
    cag=k.byname['.create_area_gen']; k.data+=bytes(-len(k.data)%4); v=KD+len(k.data); k.data+=bytes(4)+b'isa_io\0\0'
    k.code+=bytes(-len(k.code)%4); z=KC+len(k.code)
    st=lambda r,d:0x90010000|r<<21|d; ld=lambda r,d:0x80010000|r<<21|d; li=lambda r,x:0x38000000|r<<21|x
    load=lambda r,x:[0x3c000000|r<<21|x>>16,0x60000000|r<<21|r<<16|x&0xffff]
    body=load(3,v+4)+[li(4,1),li(6,4),0x3ce00001,li(8,0xa0),li(9,0xf)]+load(10,0x40800000)
    c=[0x7c0802a6,st(0,8),0x9421ff80]+[st(r,64+4*(r-3)) for r in range(3,11)]+load(5,v)+[0x80050000,0x2c000000,0x40820000|4*(len(body)+2)]+body
    c+=[0x48000001|((cag-(z+4*len(c)))&0x3fffffc)]
    c+=[ld(r,64+4*(r-3)) for r in range(3,11)]+[0x38210080,ld(0,8),0x7c0803a6]
    c+=[0x48000000|((cag-(z+4*len(c)))&0x3fffffc)]
    k.code+=W(*c); a=0x60dc8; old=struct.unpack('>I',k.code[a:a+4])[0]; assert old==0x48000001|((cag-KC-a)&0x3fffffc),hex(old)
    k.code[a:a+4]=W(0x48000001|((z-KC-a)&0x3fffffc))
isa_io()
def marks():      # progress blocks before the first text output: one row per function, one block per call in it
    names=sorted(set(k.byname.values()))
    for z,fn in enumerate(('sysinit0','setup_cpu','platform_init','pci_init')):
        a=k.byname['.'+fn]-KC; e=min(x for x in names if x>a+KC)-KC; num=0
        for p in range(a,e,4):
            w,=struct.unpack_from('>I',k.code,p)
            if w>>26!=18 or not w&1: continue
            o=w&0x3fffffc; target=KC+p+o-((o&0x2000000)<<1); t=len(k.code)
            k.code+=W(0x39600000|z<<8|num,0x3d800000|target>>16,0x618c0000|target&0xffff,0x48000000|((0x84000+48-(t+12))&0x3fffffc))
            k.code[p:p+4]=W(0x48000001|((t-p)&0x3fffffc)); num+=1
marks()
def trace(entries):
    dp=k.byname['.dprintf']; gate=0
    if ':g' in entries: k.data+=bytes(-len(k.data)%4); gate=KD+len(k.data); k.data+=bytes(4)     # chain g: like t, opens the gate; all others only report after that
    for t in filter(None,entries.split(',')):
        n,_,chain=t.partition(':'); a=k.byname['.'+n]; first=struct.unpack('>I',k.code[a-KC:a-KC+4])[0]
        raw=chain=='w'
        assert first>>26!=18 and first>>26!=16,n
        k.data+=b'TR %s %s %s %%x lr %%x\n\0'%(n.encode(),b'%s' if chain=='s' else b'%x',b'%s' if chain in('t','g') else b'%x'); k.data[-10:]=b'%s lr %x\n\0' if chain=='u' else k.data[-10:]; f0=k.data.rindex(b'TR '+n.encode()+b' ')+KD
        if raw: k.data+=b'%.*s\0'; f0=KD+len(k.data)-5
        k.code+=bytes(-len(k.code)%4); z=KC+len(k.code)
        st=lambda r,d:0x90010000|r<<21|d; ld=lambda r,d:0x80010000|r<<21|d
        c=[0x7c0802a6,st(0,8),0x9421ff70]+[st(r,64+4*(r-3)) for r in range(3,13)]+[*([0x7c852378,0x7c641b78,0x80810048,0x80a10044] if raw else [0x7ca62b78,0x7c852378,0x7c641b78,0x7c070378]),0x3c600000|f0>>16,0x60630000|f0&0xffff,0x4cc63182]
        if gate and chain=='g': c+=[0x3c000000|11<<21|gate>>16,0x60000000|11<<21|11<<16|gate&0xffff,0x916b0000]
        if gate and chain!='g': c+=[0x3c000000|11<<21|gate>>16,0x60000000|11<<21|11<<16|gate&0xffff,0x816b0000,0x2c0b0000,0x41820008]
        c+=[0x48000001|((dp-(z+4*len(c)))&0x3fffffc)]+[ld(r,64+4*(r-3)) for r in range(3,13)]+[0x38210090,ld(0,8),0x7c0803a6,first]
        c+=[0x48000000|((a+4-(z+4*len(c)))&0x3fffffc)]
        k.code+=W(*c); k.code[a-KC:a-KC+4]=W(0x48000000|((z-a)&0x3fffffc))
    assert KC+len(k.code)<=KD and KD+len(k.data)<=KL
trace(A.trace)
if A.errors:      # behind the system call (0x521d8): print negative results in r3
    a=0x521d8; k.data+=b'TR   -> error %x\n\0'; f0=k.data.rindex(b'TR   -> error')+KD; k.code+=bytes(-len(k.code)%4); z=KC+len(k.code)
    c=[0x2c030000,0x4080003c,0x9421ffa0,0x90610040,0x90810044,0x7c641b78,0x3c600000|f0>>16,0x60630000|f0&0xffff,0x4cc63182]
    c+=[0x48000001|((k.byname['.dprintf']-(z+4*len(c)))&0x3fffffc),0x80610040,0x80810044,0x38210060,0x60000000,0x60000000,0x60000000]
    c+=[struct.unpack('>I',k.code[a:a+4])[0]]; c+=[0x48000000|((KC+a+4-(z+4*len(c)))&0x3fffffc)]
    k.code+=W(*c); k.code[a:a+4]=W(0x48000000|((z-KC-a)&0x3fffffc))
# --- memory image ---
seg=[]
def place(a,b): seg.append((a,bytes(b)))
for p,c,d,l in((k,KC,KD,KL),(f,FC,FD,FL)): place(c,p.code); place(d,p.data); place(l,p.L)
cur=INFO; blob=bytearray()
def put(b,al=16):
    while len(blob)%al: blob.append(0)
    a=INFO+len(blob); blob.extend(b); return a
def ldinfo(p,c,d,l,deps=0):
    n=struct.unpack_from('>H',p.d,32)[0]; b=bytearray(p.d[:40])
    for i in range(n):
        h=bytearray(p.d[40+28*i:68+28*i]); a,x=[(c,p.code),(d,p.data),(l,p.L)][i]
        h[4:20]=W(a,len(x),len(x),len(x)); b+=h
    return put(bytes(b)+W(*[0]*max(1,deps)))
items=[]
def item(n,data):
    items.append((n,data))
item('kernel_ld_info',W(ldinfo(k,KC,KD,KL))); item('fs_ld_info',W(ldinfo(f,FC,FD,FL,1)))
item('debug_output',b'\1\1\1\1'); item('memsize',W(MEM))
item('boot_kernel_name_2',b'kernel_mac\0'); item('boot_kernel_fs',b'bfs\0'); item('boot_kernel_name',b'system/kernel\0')
dev=b'/dev/disk/ide/ata/0/master/0/raw\0'
if A.cf is not None: dev=b'/dev/disk/pbcf/0/raw\0'
item('boot_kernel_dev_3',dev); item('boot_kernel_dev_2',dev); item('boot_kernel_dev',dev)
item('boot_kernel_off',W(0,(A.cf or 0)*512)); item('boot_kernel_size',W(0,131072*2048)); item('boot_kernel_logical_block_size',W(512))
item('boot_kernel_session_id',W(0)); item('boot_kernel_partition_id',W(0))
# {base, width, height, bytes/row, refresh rate (float), bits/pixel, flag}: for the app_server driver "stub"
item('boot_screen_v2',W(0x60000000,800,600,800)+struct.pack('>fIB3x',60.0,8,1))
# device tree: +4 size, root at 0xc; node {sibling,child,parent,props}, property {next,name,value,length}
T=bytearray(28)
def tadd(b):
    while len(T)%4: T.append(0)
    o=len(T); T.extend(b); return o
def props(P):
    nx=0
    for n,v in reversed(P): nm=tadd(n.encode()+b'\0'); va=tadd(v); nx=tadd(W(nx,nm,va,len(v)))
    return nx
def node(name,adr,irq,sib,extra=[]):
    p=props(extra+[('name',name.encode()+b'\0'),('AAPL,address',W(*adr)),('AAPL,interrupts',W(*irq))]); return tadd(W(sib,0,0xc,p))
chain=node('ch-a',(IO+0x4002,0,0),(4,4,4),0)
chain=node('via-cuda',(IO,0,0),(18,18,18),chain)
chain=node('ata',(IO+0x1a000,0),(13,0),chain,[('reg',W(0x1a000,0x100,0x8b00,0x100))])
T[12:28]=W(0,chain,0,props([('name',b'device-tree\0'),('compatible',b'AAPL,PowerBook1400\0')])); T[4:8]=W(len(T)+0x20)
item('device_tree',bytes(T)+bytes(0x20))
item('pci_busses',bytes(16)[:12]+b'\0\0\0\0')
pci=bytearray(0x78); pci[0:4]=struct.pack('>HH',0x106b,2); pci[0x3c:0x40]=W(IO); pci[0x54:0x58]=W(0x40000)
item('pci_table_v5',bytes(pci))
head=0
for n,d in items:                                    # list element {next,name,size,data}
    da=put(d,8); screen=da if n=='boot_screen_v2' else globals().get('screen'); na=put(n.encode()+b'\0',4); head=put(W(head,na,len(d),da))
assert INFO+len(blob)<BRK; place(INFO,blob)
lm=bytearray(0x40)
for o,v in((0x10,MEM),(0x18,KD+k.main[1]),(0x1c,head),(0x24,0),(0x2c,BRK)): lm[o:o+4]=W(v)
place(0x3000,lm)
hi=lambda r,v:(0x3c000000|r<<21|(v>>16),0x60000000|r<<21|r<<16|(v&0xffff))
# The kernel expects the data cache off at startup (vm_init_pd turns it on without flushing; before that there is I/O without the MMU). The boot menu hands it over enabled:
# read 64 KB (evicts everything modified), HID0 ICFI+DCFI (setup_cpu writes new vectors without icbi, the instruction cache would still hold those of Mac OS), DCE off, ICE stays on; then a mark: white bar at the bottom (rows 580..587, full width at 16 bits)
CACHE_OFF=[0x7c0004ac,0x3c600010,0x38800800,0x7c8903a6,0x80a30000,0x38630020,0x4200fff8,0x7c0004ac,
  0x7cb0faa6,0x38e00000,0x60e7cc00,0x7ca63b78,0x38e04c00,0x7cc53878,0x7c0004ac,0x4c00012c,0x7cd0fba6,0x7cb0fba6,0x7c0004ac,0x4c00012c,
  *hi(3,0x60000000+580*1600-4),0x38800c80,0x7c8903a6,0x38a0ffff,0x94a30004,0x4200fffc,0x7c0004ac]
STUB=0x4000
place(STUB,W(*hi(1,MEM-0x2010),*hi(2,k.toc),*hi(5,screen),0x38c00000|A.depth,0x48000001|((KC+0x84000+44-(STUB+28))&0x3fffffc),*CACHE_OFF,*hi(3,0x3000),0x7c600124,0x4c00012c,*hi(3,k.entry),0x7c6903a6,0x4e800420))
o=52+32*len(seg); ph=b'';body=b''
for a,b in seg: ph+=W(1,o+len(body),a,a,len(b),len(b),7,4); body+=b+bytes(-len(b)%4)
open(A.out,'wb').write(b'\x7fELF\1\2\1'+bytes(9)+struct.pack('>HHIIIIIHHHHHH',2,20,1,STUB,52,0,0,52,32,len(seg),0,0,0)+ph+body)
print('%s: entry %#x TOC %#x, %d boot items, SCC table %s'%(A.out,k.entry,k.toc,len(items),k.data[k.rw['init_tbl$38']-KD:][:32].hex(' ',2)))
