#!/bin/bash
# build.sh PPC_DIR   Build the PowerBook 1400 kernel from YOUR copy of BeOS R5 Pro PPC (PPC_DIR contains beos/system/kernel_mac).
#   CROSS   compiler prefix (default powerpc--netbsd-)      FONT  8x16 PSF console font (default: kbd's default8x16)
#   CFOFF   start sector of the BFS volume on the CF card (default 57344)
# Output: build/beos-cf.elf (real machine, 16 bpp), build/beos-cf16.elf (same, for MAME -quik in 16 bpp)
set -eo pipefail; cd "$(dirname "$0")"
PPC=$(realpath "${1:?usage: build.sh PPC_DIR}"); CROSS=${CROSS:-powerpc--netbsd-}; OUT=$PWD/build; export PB_BUILD=$OUT PYTHONPATH=$PWD/tools PYTHONDONTWRITEBYTECODE=1
FONT=${FONT:-$(ls /usr/share/kbd/consolefonts/default8x16.psfu.gz /usr/lib/kbd/consolefonts/default8x16.psfu.gz 2>/dev/null | head -1 || true)}
md5sum --quiet -c - <<M || { echo "This is not the BeOS R5 Pro PPC build the patch offsets were made for."; exit 1; }
f92d0ed5ebfcb88f0465d1c3fde308ca  $PPC/beos/system/kernel_mac
9e7ca05312d5619dace7d88ae305205a  $PPC/beos/system/add-ons/kernel/file_systems/bfs
M
mkdir -p "$OUT"; rm -f "$OUT"/*
python3 tools/mkheaders.py "$PPC" "$FONT" "$OUT"
read -r M A KD < <(python3 - "$PPC" <<'P'
import sys
from pefdis import Pef
p=sys.argv[1]+'/beos/system/kernel_mac'; k=Pef(p,p+'.xMAP',0x100000,0x190000)
print(hex(k.rw['mac_io']),hex(k.rw['adb_mice']),' '.join('-Wl,--defsym=K_%s=0x%x'%(n,k.byname['.'+n]) for n in 'dprintf create_sem delete_sem set_sem_owner acquire_sem acquire_sem_etc release_sem_etc get_sem_count set_thread_priority malloc lock_memory unlock_memory map_physical_memory snooze system_time'.split()))
P
)
Z=$(printf '0x%x' $((0x100000+0x5e9f0)))
cd kernel
"${CROSS}"gcc -O2 -mcpu=603e -msoft-float -ffreestanding -fno-builtin -fno-pic -msdata=none -fno-stack-protector -fno-tree-loop-distribute-patterns -DCONS_STATE=0x1da000 -DDIAG=${DIAG:-0} -DPMUDIAG=${PMUDIAG:-0} -DTEST_NOIRQ=${TEST_NOIRQ:-0} -DTEST_LOAD=${TEST_LOAD:-0} -DCLOCKMODE=${CLOCKMODE:-0} -DAUTOTIME=${AUTOTIME:-45} -DSTORMGUARD=${STORMGUARD:-1} -DSOUNDMODE=${SOUNDMODE:-2} -DNO_RESCUE=${NO_RESCUE:-0} -DNO_BRAKE=${NO_BRAKE:-0} -Wl,--defsym=CONS_RETURN=$Z -Wl,--defsym=TIMER_RETURN=0x10d2f4 -Wl,--defsym=KDEBUG=0x1536a4 -Wl,--defsym=ADB_MICE=$A -Wl,--defsym=MOUSE_HANDLER=0x1577a4 -Wl,--defsym=KEY_HANDLER=0x158fac -Wl,--defsym=GEN_IRQ=0x101578 -Wl,--defsym=MAC_IO=$M -nostdlib -static $KD -Wl,-Ttext=0x184000 -Wl,--section-start=.head=0x1db000 -Wl,-Tdata=0x1db040 -Wl,--build-id=none -I"$OUT" -o "$OUT/pbcons.elf" start.S pbcons.c pbirq.c pbpmu.c pbsound.c pbnet.c pbcf.c
"${CROSS}"objcopy -O binary -j .text -j '.rodata*' "$OUT/pbcons.elf" "$OUT/pbcons.bin"; "${CROSS}"objcopy -O binary -j .head -j .data -j .sdata -j .sbss -j .bss --set-section-flags .bss=alloc,load,contents --set-section-flags .sbss=alloc,load,contents "$OUT/pbcons.elf" "$OUT/pbdata.bin";
cd ..
python3 tools/mkkernel.py "$PPC" "$OUT/beos-cf.elf" --cf ${CFOFF:-57344}
python3 tools/mkkernel.py "$PPC" "$OUT/beos-cf16.elf" --cf ${CFOFF:-57344} --depth 16
