# Porting notes

How the BeOS R5 PPC kernel (`kernel_mac`, 26 May 2000) was made to run on a PowerBook 1400. Addresses are those of that
kernel with its code at 0x100000 and its data at 0x190000. The kernel comes with a full symbol map (`kernel_mac.xMAP`),
which made this possible. `tools/pefdis.py` disassembles functions by name.

## Boot contract

`mkkernel.py` loads `kernel_mac` and the `bfs` module (both PEF), resolves imports, applies the patches and writes an ELF
whose segments go to fixed physical addresses. The entry stub runs with the MMU off.

- Registers at kernel entry: r1 = stack, r2 = kernel TOC, r3 = 0x3000.
- Low memory: 0x3010 memory size, 0x3018 kernel transition vector, 0x301c list of boot items `{next, name, size, data}`,
  0x3020 TOC (set by the kernel), 0x302c end of the loaded data.
- Boot items: `kernel_ld_info`, `fs_ld_info` (PEF header plus section headers with the real load addresses), `memsize`,
  `device_tree`, `boot_kernel_dev*` (must end in `/raw`), `boot_screen_v2`, `pci_busses`, `pci_table_v5` and a few more.
- The device tree is made up: `AAPL,PowerBook1400` with nodes for the serial port, `via-cuda` and `ata`. There is no CUDA
  in this machine; the node only satisfies the kernel.
- The kernel expects the data cache to be **off**: `vm_init_pd` turns it on without flushing. The entry stub flushes and
  disables it, and invalidates the instruction cache.

## Differences and solutions

| Problem | Solution |
|---|---|
| No Grand Central interrupt controller | `init_mac_interrupts` disabled, dispatch in `kernel/pbirq.c` |
| Endless DSIs once the MMU is on | reserve and map page 0x3000 (TOC pointer at 0x3020) |
| Bus error at 0xF8000000 before any output | `is_mp_capable` returns 0; otherwise `start_other_cpus` reads the Hammerhead of the PCI Macs |
| Serial port | data register at control + 4, 9600 baud |
| IDE | register spacing 4, auxiliary register 0x38, status 0x1c, no DMA |
| Frame buffer | mapped through pages instead of a BAT |
| `app_server` dies in `GetBaseMode` | the stub accelerant wants an area `isa_io`, which only exists with PCI: created before the frame buffer |
| No CUDA | `kernel/pbpmu.c` speaks the PMU protocol and passes ADB packets to `mouse_adbhandler` and `keyboard_adbhandler` |
| Mouse moves but does not click | the ADB scan is skipped, so the button count was 0 and all buttons were masked: set to 2 |
| `/dev` corrupted, `/dev/null` cannot be opened | `swim3_init` writes through a random pointer when there is no floppy chip: disabled |
| Swap file too large | limited to 32 MB |
| Wrong thread times (Pulse, `ps`) | `get_time_base` uses `mftb` |
| 16-bit colour | the Mac frame buffer is 5-5-5, which BeOS calls 15 bits; three entries of the stub driver's mode table change |

Our drivers are appended to the kernel table `built_in_drivers`. `kn()` in `start.S` bridges between the SysV ABI of our C
code and the PEF ABI of the kernel.

## Interrupts

TREX (PC Cards) and Baboon (IDE) share one edge-triggered line. If one source keeps the line active, the other is never
heard. `pbirq.c` therefore serves all sources by level until the line is free, and the timer checks it every 16 ms. TREX
must be acknowledged for both sockets, from the first register access on. At startup, 0x80 has to be written to the
Whitney ICR, or the mask level stays up and no interrupt arrives.

The PMU also reports an event with a single edge. A watchdog in the timer picks up lost ones.

If nobody serves a source, it interrupts forever and the timer never runs. `storm_check()` detects this (more than 2000
interrupts and 0.24 s without a timer tick), records the state and turns the sound off.

## CF card

`/dev/disk/pbcf/0/raw`, PC Card ATA in I/O mode, polled. The first 28 MB of the card are an HFS volume, because Mac OS
otherwise offers to erase the card. BFS starts at sector 57344.

## Network

`pbnet.c` supports the 3Com 3C574-TX and NE2000 cards and appears as `net/etherpci/0`, so the stock `net_server` add-on
works. On the 3C574, "packet available" cannot be acknowledged: the interrupt stays masked until the buffer is empty.
The PHY at address 0 starts isolated; writing 0x1200 to its control register fixes that.

If a network entry shows as "Not present" in Preferences/Network, use "NE2000 compatible PCI (1)".

## Sound

Measured on the real machine; its Singer chip (version bb) differs from the one MAME models (b0):

- It **always plays at 22050 Hz**, with or without the sample rate converter: 1024 samples take 46.4 ms. The driver averages
  two frames each.
- **Status bit 0x02 at 0x804 is always set**, so it does not mean "full". The driver writes 512 samples per interrupt without
  checking.
- The sample clock reported to BeOS must be real time. Computed from the amount delivered, it falls behind after every
  gap, and BeOS then delivers too little.
- The BeOS audio threads run at priority 120. If they cannot keep up, the mouse and network stall. After 0.2 s the driver
  sleeps for 60 ms; after 1.5 s the running thread is demoted.

The driver can be tuned while it runs, with `D=/dev/audio/old/sound`:

| Command | Effect |
|---|---|
| `cat $D` | show measurements |
| `echo "k NO VALUE" > $D` | change a setting (see `tune` in `pbsound.c`); `k 6 1` turns sound on, `k 6 0` off |
| `echo "r 14800 10" > $D`, then `cat $D` | read registers, hexadecimal, relative to 0x50F00000 |
| `echo "w ADDR VALUE" > $D` | write a register: this can hang the machine |
| `echo "t 1 1100" > $D`, then `cat $D` | measure the FIFO |

## Emulator

The MAME driver for the PowerBook 1400 is in [netbsd-pb1400](https://github.com/huppiflupp/netbsd-pb1400). Copy
`emulator/el574.h` to `src/mame/apple/` and apply `emulator/pb_trex-3c574.diff` for the 3Com card. `build/beos-cf16.elf` is
meant for `-quik`. You need your own Mac ROM.

MAME does not model caches, bus errors, the interrupt timing or this version of the sound chip exactly. Most of the bugs
found on the real machine did not show up there. Its "unmapped program memory read" messages (`-oslog`) did find the bus
error above.

## Build options

Set as environment variables for `build.sh`:

| Variable | Meaning |
|---|---|
| `SOUNDMODE` | 0 mute, 1 on, 2 (default) on after `AUTOTIME` seconds |
| `AUTOTIME` | default 45 |
| `CLOCKMODE` | sample clock, 0 (default) = real time |
| `STORMGUARD`, `NO_RESCUE`, `NO_BRAKE` | turn the protections described above on or off |
| `PMUDIAG=1`, `DIAG=1` | diagnostic lines on the screen, packet log. `PMUDIAG=1` hangs in the emulator without a network card |
| `TEST_NOIRQ`, `TEST_LOAD` | simulate lost interrupts or CPU load (tests only) |

## Other traps

- `md5sum` gives wrong results in BeOS PPC; `cksum` is right.
- The first line of the Bootscript must be plain ASCII, or the shell refuses it as a binary file.
- The build must not keep an old output file when it fails, or you test the previous kernel.
