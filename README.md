# BeOS R5 on the PowerBook 1400

Loader, binary patches and drivers that make BeOS R5 for PowerPC run on an Apple PowerBook 1400, a machine it
never supported. The PowerBook 1400 (PowerPC 603e, 1996) has no Open Firmware, no PCI bus and none of the I/O
chips the BeOS kernel expects.

On 22 December 2026 it booted to the desktop on a real PowerBook 1400cs/133 with 48 MB RAM, from a CompactFlash
card, with network and sound.

<p>
<img src="photos/powerbook-1400-beos-about.jpg" width="330" alt="PowerBook 1400cs/133 running BeOS R5.0.3 with the About BeOS window open">
<img src="photos/powerbook-1400-beos-glteapot.jpg" width="430" alt="GLTeapot at 4.5 frames per second next to Pulse on the PowerBook 1400">
</p>

The line of numbers at the bottom of the screen is a debug display of an early kernel; it is off by default.

**There is no BeOS in this repository.** It contains only our own code and instructions. You need your own copy of
BeOS R5 Pro for PowerPC; the build script patches that copy on your computer. Please don't ask for BeOS files or
prebuilt kernels: a built kernel contains Be's code and may not be passed on.

**Status: experimental.** This writes to boot blocks and disks. Have a backup.

## What works

| Part | On the real machine |
|---|---|
| Boot to the desktop (Tracker, Deskbar), 800×600, 16 bpp | works |
| Keyboard, trackpad (Ctrl+click = right button), clock | works |
| CompactFlash card as boot disk (`pbcf`, polled PIO) | works |
| Network with a 3Com 3C574-TX PC Card (`pbnet`) | works: ping, telnet, FTP, web browsing |
| Restart | works |
| Sound playback, 22 kHz (`pbsound`) | works, including MP3, but a 44.1 kHz MP3 uses close to 90 % of the CPU |
| Shut down | implemented through the PMU; not confirmed that the machine always powers itself off |
| CD-ROM, internal IDE disk, NE2000 PC Card | work in the emulator, not verified in BeOS on the real machine |
| Sound input, sleep, SCSI, floppy, card hot-plugging | not supported |

**Known problem:** three of five kernels that played sound during startup froze at the startup chime; the cause is
unknown. The driver therefore stays silent at first and turns sound on 45 seconds after the first audio buffer. These
settings ran well when set by hand on the real machine; as built-in defaults they have so far only been tested in the
emulator.

## How it works

It is neither an emulation layer nor a rewritten kernel. The original kernel runs natively and is almost unchanged.

1. **A replacement loader.** On supported Macs, Be's own bootstrap hands the kernel a description of the machine.
   [`tools/mkkernel.py`](tools/mkkernel.py) takes its place: it links the kernel with the file system module and adds
   a hand-made device tree and boot data for the PowerBook 1400.
2. **Small binary patches**, mostly one or two instructions each: other register addresses, missing chips stubbed out,
   and jumps into our code.
3. **About 950 lines of new C and assembly** in [`kernel/`](kernel/), hooked into the kernel: interrupt dispatch, PMU
   (keyboard, trackpad, clock, power), CF card, network, sound and a text console.

Programs such as Tracker, NetPositive and MediaPlayer run unmodified. The details, including the traps we fell into,
are in [docs/PORTING.md](docs/PORTING.md).

## Building

You need Linux, Python 3.8+, a PowerPC cross compiler (tested with NetBSD's `powerpc--netbsd-gcc`), an 8×16 PSF console
font (from the `kbd` package) and `hformat` from hfsutils.

The offsets fit exactly one kernel: `kernel_mac` from BeOS 5 Pro, dated 26 May 2000. `build.sh` checks its MD5 sum and
stops if yours is different.

**1. Get the files out of your BeOS CD.** You need the big-endian BFS volume "BeOS 5 Pro Edition", in an image with
2048-byte sectors. In our image it starts at byte `0x19554000`; yours may differ.

```sh
OFF=0x19554000
mkdir ppc
python3 tools/bfs-extract.py beos.iso $OFF x ppc
dd if=beos.iso of=original.hd bs=2048 skip=$((OFF/2048)) count=120832
```

**2. Build the kernel.**

```sh
CROSS=powerpc--netbsd- ./build.sh ppc      # writes build/beos-cf.elf
```

**3. Prepare the disk and the card image.**

```sh
python3 tools/patch-disk.py ppc original.hd disk.hd
tools/make-card.sh card.img disk.hd
```

Write `card.img` to a CompactFlash card of 512 MB or so. This erases the card, so check the device name twice.

## Installing

The Mac ROM cannot boot from a PC Card. The kernel is started from the internal disk by the boot menu of
[netbsd-pb1400](https://github.com/huppiflupp/netbsd-pb1400); BeOS then uses the CF card as its disk. Mac OS stays
installed.

1. Install the boot menu, including the rescue kernel on key 3, as described there. Our kernel **replaces that rescue
   kernel**; the script backs it up first.
2. With NetBSD running on the PowerBook, check first and then write:

   ```sh
   export STAGE2=/path/to/netbsd-pb1400/boot/build/stage2.bin
   tools/install-from-netbsd.sh build/beos-cf.elf <address>
   tools/install-from-netbsd.sh build/beos-cf.elf <address> write
   ```

3. Put the CF card in one socket and the network card in the other, restart and press **3**.

Later kernels can be installed from within BeOS, with its telnet and FTP servers enabled, using
`tools/install-from-beos.py`. Telnet and FTP are unencrypted: use them only in a network you trust.

For the network, use the entry "NE2000 compatible PCI (1)" with a fixed address in Preferences/Network, even with the
3Com card. The driver presents itself under that name so that the stock add-on accepts it.

## Repository layout

| Path | Contents |
|---|---|
| `build.sh` | builds the kernel from your BeOS files |
| `kernel/` | our drivers and hooks |
| `tools/` | kernel builder, BFS reader, disk patcher, installers, PEF disassembler |
| `emulator/` | a 3C574 model for MAME, on top of the PowerBook 1400 driver in netbsd-pb1400 |
| `docs/PORTING.md` | technical notes |
| `photos/` | the real machine running BeOS |

## The PowerBook 1400 projects

| Repository | What it is |
|---|---|
| [bootmenu-pb1400](https://github.com/huppiflupp/bootmenu-pb1400) | graphical boot menu that starts all of them |
| [netbsd-pb1400](https://github.com/huppiflupp/netbsd-pb1400) | NetBSD, and the MAME driver for the PowerBook 1400 |
| **beos-pb1400** (this one) | BeOS R5 |
| [rhapsody-pb1400](https://github.com/huppiflupp/rhapsody-pb1400) | Apple Rhapsody DR2 |
| [winnt-pb1400](https://github.com/huppiflupp/winnt-pb1400) | Windows NT 4.0 |
| [aros-pb1400](https://github.com/huppiflupp/aros-pb1400) | AROS |
| [os2-pb1400](https://github.com/huppiflupp/os2-pb1400) | OS/2 Warp (PowerPC Edition) |
| [adb-pico](https://github.com/huppiflupp/adb-pico) | Raspberry Pi Pico as an ADB keyboard, for remote control |

## Credits

The code was written by Claude (Anthropic's AI), working with the owner of the PowerBook, who tested it on the real
hardware and pointed the way when it got stuck. Hardware knowledge comes from the NetBSD port to the same machine, the
NetBSD `elink3` driver (3C574 registers), MAME and measurements on the real machine.

## Legal

Our code is under the BSD 2-Clause license, the files in `emulator/` under BSD 3-Clause; see [LICENSE](LICENSE). BeOS is
proprietary software and not covered by it. BeOS, Mac OS, PowerBook and other names are trademarks of their owners. This
project is not affiliated with or endorsed by any of them.
