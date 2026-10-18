# efiboot — standalone build of the NetBSD/MINIX EFI bootloader

This is `sys/stand/efiboot` from the netminix tree, packaged as a self contained
application: a plain GNU `make` build with a host toolchain. No `build.sh`, no
`nbmake`, no `TOOLDIR`, no `DESTDIR`, no `bsd.*.mk`.

Everything the bootloader needs is vendored here — libsa, libkern, libz,
libgnuefi, gnu-efi, libfdt, compiler-rt builtins and the headers they include —
with the original NetBSD paths preserved (`sys/...`, `common/...`), which is
what lets the vendored code keep using its own `#include` paths unmodified.

Sources:

* the bootloader and the NetBSD libraries come from
  `/home/nao/work/netminix/src`, synced 2026-10-18 (efiboot revision 2.16),
  byte-identical to netminix. Nothing under `sys/` or `common/` is edited;
  re-sync with `make sync`.
* **gnu-efi comes from upstream ([ncroxon/gnu-efi]) at 4.0.4**, not from
  netminix (which still carries 3.0.14). Update it with
  `make update-gnu-efi`; the pinned version is recorded in
  [sys/external/bsd/gnu-efi/VERSION](sys/external/bsd/gnu-efi/VERSION) and the
  local changes live in [patches/gnu-efi/](patches/gnu-efi).

[ncroxon/gnu-efi]: https://github.com/ncroxon/gnu-efi

## Build

```bash
make
```

→ `build/bootx64/bootx64.efi` (amd64 UEFI).

```bash
make TARGET=bootia32
```

→ `build/bootia32/bootia32.efi` (i386 UEFI; built with `-m32`, so a multilib
gcc is enough — on Debian/Ubuntu `gcc-multilib`).

Requirements: gcc (or clang) and binutils for x86, GNU make. Optionally QEMU and
OVMF for `make qemu`.

## Run it

```bash
make qemu
```

Builds the target, lays it out as an ESP in `build/<target>/esp` and boots it
under OVMF. QEMU serves the ESP straight out of that directory, so dropping a
kernel into `build/<target>/esp` makes it visible to the bootloader as `hd0`.
Quit QEMU with `C-a x`.

To install onto a real EFI system partition:

```bash
make esp ESP=/mnt/esp        # writes $ESP/EFI/BOOT/BOOTX64.EFI
```

To exercise network boot, point QEMU's built-in TFTP server at a directory:

```bash
make qemu TFTPDIR=/path/to/tftproot
```

then `boot net0:netbsd` at the prompt (or put that in `boot.cfg` on the ESP).

## Options

| Variable | Default | Meaning |
| --- | --- | --- |
| `TARGET` | `bootx64` | `bootx64` or `bootia32` (see `mk/<target>.mk`) |
| `O` | `build/$(TARGET)` | object/output directory |
| `EFIBOOT_ACPI` | `yes` | ACPI boot support |
| `EFIBOOT_MULTIBOOT2` | `yes` | multiboot2 kernels (`exec_multiboot2.c`) |
| `EFIBOOT_FDT` | `no` | devicetree support (`efifdt.c`, `overlay.c`, libfdt) |
| `EFIBOOT_NET` | `uefi` | `uefi`: DHCP and TFTP done by the firmware; `libsa`: upstream's own IP stack over SNP |
| `EFIBOOT_FREEBSD` | `yes` (bootx64) | boot FreeBSD/amd64 kernels as well; `no` on bootia32 |
| `EFIBOOT_ZFS` | `yes` (bootx64) | read ZFS pools (`zfs:pool/dataset:/path`); `no` on bootia32 |
| `EFIBOOT_LINUX` | `yes` (bootx64) | boot Linux/x86-64 kernels as well; `no` on bootia32 |
| `EFIBOOT_MINIX` | `no` | MINIX kernels (`exec_minix.c`); requires `EFIBOOT_FDT=yes` |
| `EFIBOOT_TIMEOUT` | `5` | boot menu countdown |
| `EFIBOOT_DEBUG` | `no` | `-DEFIBOOT_DEBUG` |
| `WERROR` | `no` | `-Werror` (the NetBSD build has it on; off here so a newer host compiler's new warnings don't break the build) |
| `V` | — | `V=1` echoes command lines |
| `CC`/`LD`/`AR`/`OBJCOPY`/`OBJDUMP`, `CROSS_COMPILE` | host tools | toolchain |
| `GNU_EFI_REPO` | GitHub URL | where `make update-gnu-efi` fetches from |

`make help` prints the current configuration. The defaults for `bootx64` are the
same ones `sys/stand/efiboot/bootx64/Makefile` uses in the netminix build:
ACPI + multiboot2, no FDT.

## Layout

```
Makefile                 the build
mk/sources.mk            source lists (mirrors Makefile.efiboot and the libsa/
                         libkern/libz/libgnuefi object lists)
mk/bootx64.mk            per target config (mirrors bootx64/Makefile)
mk/bootia32.mk           per target config (mirrors bootia32/Makefile)
src/                     local sources that replace vendored ones
                         (EFIBOOT_NET=uefi: conf.c, efinet_pxe.c;
                          EFIBOOT_FREEBSD: exec_freebsd.c, efiblock.c, ...;
                          EFIBOOT_LINUX: exec_linux.c, linux_tramp.S;
                          either: exec_hook.c, which picks the loader)
tests/fbsdstub/          a FreeBSD-like kernel that checks the handoff
tests/ufs2get.py         reads one file out of a UFS2 image, to get a kernel
                         out of a FreeBSD memstick without mounting it
tools/sync-from-netminix.sh   re-vendor from a netminix/NetBSD source tree
tools/update-gnu-efi.sh  re-vendor gnu-efi from upstream + apply patches/
tools/update-freebsd-zfs.sh   re-vendor FreeBSD's ZFS reader
freebsd/                 that reader, vendored unmodified
src/zfs/                 the glue: disk reads, a device and a file system
patches/gnu-efi/         the local changes to gnu-efi
compat/                  the three sysroot headers gnu-efi expects
                         (stdint.h, stddef.h, stdarg.h)
sys/stand/efiboot/       the bootloader (all arches, including the upstream
                         Makefiles, kept for reference — they are not used)
sys/{lib,external,arch,sys,...}, common/   the vendored dependencies
build/<target>/          objects, archives, vers.c, the .efi, the ESP
```

## How this differs from the in-tree NetBSD build

The compiler and linker flags are copied from the real build (captured from a
reference `nbmake` run), including the per-file warning and `-D` tweaks that
`libkern/Makefile.compiler-rt` and the gnu-efi Makefiles apply. The link is the
same: objects plus `libgnuefi.a libsa.a libz.a libkern.a libsa.a`, through
`elf_<arch>_efi.lds`, then `objcopy` to a PE image, with the same
undefined-symbol check. `vers.c` is still generated by
`sys/conf/newvers_stand.sh`. The `machine`, `x86`, `amd64`, ... include links
that `bsd.klinks.mk` would create live in `build/<target>/include`.

Two deliberate differences:

* `-D__NetBSD__` is added. The NetBSD cross compiler predefines it, and the
  vendored sources use it to pick `<sys/stdint.h>` and `<sys/exec_elf.h>` over
  the host's `<stdint.h>`/`<elf.h>`. With it, `-nostdinc` is enough: every
  header comes from this tree, so no sysroot or host libc headers are involved.
* `-Werror` is off by default (see `WERROR` above).

Verified when this tree was packaged, with `EFIBOOT_NET=libsa` and gnu-efi
3.0.14 — i.e. the exact upstream configuration: same 308 objects as the
netminix build, same six PE sections and (to within gcc 12 vs 13 codegen) the
same section sizes and the same 414 dynamic symbols, and both `bootx64.efi`
and `bootia32.efi` booting under OVMF in QEMU to the `>` boot prompt. The
object count and section list have since moved with the gnu-efi 4.0.4 update
and the network backend; see those sections for what each one verified.

## Networking: firmware instead of libsa (EFIBOOT_NET)

By default (`EFIBOOT_NET=uefi`) the bootloader does not speak IP itself. DHCP
and TFTP are left to the firmware's `EFI_PXE_BASE_CODE` protocol, and libsa's
IP stack is not linked in at all: 14 libsa sources (`arp.c`, `bootp.c`, `ip.c`,
`udp.c`, `net.c`, `netif.c`, `nfs.c`, `rpc.c`, `tftp.c`, ...) and efiboot's
`efinet.c`, `dev_net.c` and `efipxe.c` are replaced by
[src/efinet_pxe.c](src/efinet_pxe.c) and [src/conf.c](src/conf.c) — 299 objects
instead of 315, and `-DSUPPORT_BOOTP -DSUPPORT_DHCP -DSUPPORT_TFTP` are gone.

What the backend does:

* `efi_pxe_probe()` enumerates the handles that carry `EFI_PXE_BASE_CODE`, one
  entry per MAC address, and notes which one this image was loaded from (the
  same device path matching upstream's `efinet.c` uses).
* opening `net<N>:<file>` calls `Start()` and, unless the firmware already has
  a lease (we were PXE booted), `Dhcp()`. The client address, next-server
  address and DHCP boot file name are published in libsa's `myip`, `rootip` and
  `bootfile`, so `boot.c` and `devopen.c` behave as before.
* the TFTP file system is `EFI_PXE_BASE_CODE.Mtftp()`: `TFTP_GET_FILE_SIZE`
  then `TFTP_READ_FILE` into pages from `AllocatePages()`, with `read`, `seek`
  and `stat` served out of that buffer. `Mtftp()` has no notion of a file
  offset, so a file is always fetched whole.
* the `efi_net_*` entry points keep their upstream signatures, so nothing under
  `sys/` had to change: `efiboot.c` still probes, `boot.c`'s `dev` command
  still lists the interfaces (now with a `dhcp` flag), and `efifdt.c` still
  gets the booted MAC address.

Gone with `EFIBOOT_NET=uefi`: NFS root (`nfs_mount`, bootparam, RPC), RARP, and
the libsa `netif` layer. DHCP deliberately never sets `rootpath`, so
`devopen()` always lands on TFTP. `net0:` is still the device name and
`boot.cfg` is unaffected. Build with `EFIBOOT_NET=libsa` if you need NFS or an
unmodified upstream image.

Three practical notes. The firmware has to actually provide
`EFI_PXE_BASE_CODE` — the 64-bit OVMF build does; the 32-bit `OVMF32_*` build
shipped on this machine has no network stack at all, and `net0:` then fails.
The firmware's DHCP is PXE flavoured, so against a plain DHCP server that
offers no boot file (QEMU's user network without `tftp=`/`bootfile=`) its
`Dhcp()` retries for a while where libsa's `bootp()` would have returned
immediately. And `exec.c` opens the kernel twice (`COUNT_KERNEL`, then
`LOAD_KERNEL`), so a boot transfers it twice; upstream's libsa TFTP does the
same, only in more and smaller transfers.

### Verified in QEMU + OVMF

With `make qemu TFTPDIR=<dir>` and a 324 KB MINIX kernel in that directory,
`boot net0:netbsd` prints:

```
>>Start PXE over IPv4
  Station IP address is 10.0.2.15
boot: client ip: 10.0.2.15
boot: server ip: 10.0.2.2
boot: file name: netbsd
```

The first two lines are OVMF's own PXE code, i.e. the firmware is doing the
DHCP. A packet capture of that boot shows the two `Mtftp()` calls on the wire:
an `RRQ ... tsize 0` answered with `OACK tsize 324728` and then aborted (the
size query), followed by a second `RRQ` that transfers 635 data blocks (the
read). After the handoff the guest's `EIP` is `0x00400001` — one instruction
into the kernel's ELF entry point, 32-bit protected mode, `ESI` pointing at the
entry address — so the kernel really was fetched over the firmware's TFTP and
started. A missing file reports an error and returns to the menu; a file that
is not a kernel is fetched and then rejected (`read header short`), which
exercises `read`/`resid`. An `EFIBOOT_NET=libsa` image booted the same way
behaves identically, which is how the two backends were compared.

## Booting FreeBSD

With `EFIBOOT_FREEBSD=yes` (the default for bootx64) a FreeBSD/amd64 kernel
boots with the ordinary `boot` command — no separate command, no special
syntax, and `boot.cfg` and the menu work as usual:

```
boot fs0:/boot/kernel/kernel -s vfs.root.mountfrom=ufs:/dev/ada0p2
```

[src/exec_freebsd.c](src/exec_freebsd.c) reimplements what FreeBSD's own
`loader.efi` does, following `stand/efi/loader/arch/amd64/elf64_freebsd.c`
(page tables, handoff), `amd64_tramp.S` (trampoline),
`stand/efi/loader/bootinfo.c` (`bi_load`, EFI map),
`stand/common/modinfo.c` (metadata encoding) and `stand/common/load_elf.c`
(symbol blob), checked against the consumer side in
`sys/amd64/amd64/locore.S` and `machdep.c`:

* the PT_LOAD segments go to a 2MiB aligned physical allocation, then the
  `.symtab`/`.strtab` blob, the environment and the module metadata;
* the metadata blob carries `MODINFO_NAME`/`TYPE`/`ARGS`/`ADDR`/`SIZE` plus
  `MODINFOMD_HOWTO`, `ENVP`, `SSYM`/`ESYM`, `KERNEND`, `MODULEP`,
  `FW_HANDLE` (the EFI system table), `EFI_ARCH` and `EFI_MAP` — the memory
  map is captured with the key `ExitBootServices()` is called with, and the
  blob is written out afterwards;
* page tables are built the way a relocatable kernel expects them: the low
  4GB 1:1, the top 2GB covering physical 0 for the first 2MiB and the kernel
  after that;
* [src/freebsd_tramp.S](src/freebsd_tramp.S) switches `%cr3` and "returns"
  into the kernel with `modulep` in the upper half of the first stack
  quadword and `kernend` in the second, which is what `locore.S` reads out
  of `4(%rbp)` and `8(%rbp)`.

Addressing follows FreeBSD: the kernel is told "loader space" addresses, for
which `KERNBASE + addr` is a valid kernel virtual address.

Which physical address the kernel runs at depends on its age, the way
`loader.efi`'s `copy_staging` switch does:

* **FreeBSD 13 and newer** export a `kernphys` symbol, meaning the kernel can
  run wherever it was put. It is loaded at an address the firmware was willing
  to give out, and the top 2GB mapping points there.
* **FreeBSD 12 and older** compute physical addresses as virtual minus
  `KERNBASE`, so the image has to be at physical 2MiB — an address the
  firmware will not hand out while boot services are up, since it is using it.
  Such a kernel is loaded into the same staging area, and
  [src/freebsd_tramp.S](src/freebsd_tramp.S) copies the whole thing (image,
  symbols, environment, metadata) down to 2MiB after `ExitBootServices()`
  before switching page tables, which is what 12.x's own
  `amd64_tramp_inline` does. `kernphys` is then 2MiB, which makes the page
  tables an identity map for the kernel.

The copy destination is the one allocation that cannot be negotiated with the
firmware, so it is checked against the memory map first. `loader.efi` does
not check at all — `efi_copy_finish()` moves its whole 64MB staging area to
2MiB whatever is there, and on firmware that keeps an ACPI lockbox or S3 data
low (this OVMF build has ~1MB of ACPI NVS at 8MiB) that is exactly what
boots. So the same thing is done, with the overwritten ranges named:

```
boot: pre-13 kernel, staged here and moved to physical 0x200000 at handoff
boot: overwriting 32 KB of firmware memory at 0x800000 (EFI type 10), as loader.efi does
boot: overwriting 960 KB of firmware memory at 0x810000 (EFI type 10), as loader.efi does
```

What is refused rather than overwritten: runtime services code and data (the
kernel is about to call into them), memory mapped I/O and PAL code (not
memory), persistent memory, memory the firmware marked unusable, an address
range the memory map does not describe at all, and — the one piece of that
otherwise expendable firmware memory the kernel does need — the ACPI tables,
if the RSDP itself is inside the destination. The trampoline, its stack and
the page tables are checked to be outside it too, since they are used after
the copy.

Detection has one subtlety worth knowing: a pre-13 kernel *also* has a
`kernphys` symbol — `kernphys = 0x200000` from its linker script, which is
how `machdep.c` and `pmap.c` refer to the load address. It is an absolute
`NOTYPE` symbol, while 13's is a real variable, so the lookup has to insist
on `STT_OBJECT` (upstream's `is_kernphys_relocatable()` does, and so does
this).

Modules are preloaded the way `loader.efi` does it: `/boot/loader.conf` next
to the kernel is read, every `<name>_load="YES"` line loads
`/boot/kernel/<name>.ko`, and the rest of the file becomes kernel
environment. `module=/path/to/foo.ko` arguments load modules too, and a ZFS
root pulls in `zfs.ko` even without a `loader.conf` asking for it. A module
is a relocatable ELF object: [src/fbsd_module.c](src/fbsd_module.c) lays its
allocatable, symbol, string and relocation sections out in memory and hands
the kernel the section header table as `MODINFOMD_SHDR` (plus
`MODINFOMD_ELFHDR`); `link_elf_obj` in the kernel does the relocation.
Dependencies are not resolved — name them in order if you need more than one.

### Reading a FreeBSD disk

A FreeBSD disk is partitioned either the old way — an MBR slice of type
`0xa5` with a BSD disklabel inside — or with GPT. Both are enumerated, so a
kernel can be read from the disk it belongs to rather than from the ESP:

```
> dev
hd0 (504 MB): PciRoot(0)/Pci(0x1F,0x2)/Sata(0x5,0xFFFF,0x0)
hd1 (948 MB): PciRoot(0)/Pci(0x3,0x0)
  hd1a (948 MB): 4.2BSD
> boot hd1a:/boot/kernel/kernel -h vfs.root.mountfrom=ufs:/dev/ufs/FreeBSD_Install
```

The disklabel in a FreeBSD slice has the same on-disk format NetBSD uses, so
the existing parser reads it, with one difference that matters: FreeBSD's
partition offsets are relative to the slice, NetBSD's are absolute on the
disk. A slice with no readable label — a file system written straight into
it — becomes one partition covering the whole slice, and the file system
probes decide what is in there. On the GPT side, `freebsd-ufs` partitions are
recognised; `freebsd-zfs` needs nothing, since the ZFS reader probes every
block device itself.

This is the one place where a vendored file had to be replaced rather than
extended: partition discovery and the device list are `static` in
`sys/stand/efiboot/efiblock.c`, so [src/efiblock.c](src/efiblock.c) is a copy
of it, built instead of the original when `EFIBOOT_FREEBSD=yes`. The changes
are marked `FreeBSD slice`; after a `make sync`, `diff -u
sys/stand/efiboot/efiblock.c src/efiblock.c` shows what to re-apply.

Boot flags come from the arguments (`-s`, `-v`, `-d`, `-h`, ... become
`MODINFOMD_HOWTO`), and any `name=value` argument becomes a kernel
environment variable — efiboot has no variable store of its own, so that is
how `vfs.root.mountfrom` and friends get in. `acpi.rsdp` is added
automatically from the EFI configuration table: an EFI-booted kernel has no
BIOS area to scan, and without it the kernel panics in the APIC probe
(`running without device atpic requires a local APIC`).

`-h` also names a serial port, because on its own it would not get you a
serial console: `RB_SERIAL` only raises the uart console's priority to
`CN_REMOTE` (`dev/uart/uart_tty.c:uart_cnprobe`), and the port still has to be
found — from `hw.uart.console`, from the ACPI SPCR table, or from the
`/boot/device.hints` that this loader does not load. So `-h` adds
`hw.uart.console=io:0x3f8`, the way `loader.efi`'s `bi_load()` does when its
own console turns out to be an 8250 behind the EFI console; `comconsole_port`
and `comconsole_speed`, from the command line or `loader.conf`, are used for
the port and baud rate if set, and an explicit `hw.uart.console` is never
overridden. Going the other way, `console=comconsole` implies `-h`, as
`bi_load()` reads it too. So

```
boot zfs:/boot/kernel/kernel -h
```

is enough for a kernel console on COM1, and

```
boot fs0:/boot/kernel/kernel -h comconsole_port=0x2f8 comconsole_speed=115200
```

puts it on COM2 at 115200 (`hw.uart.console=io:0x2f8,br:115200`).

`MODINFOMD_EFI_FB` describes the firmware's framebuffer so that `vt(4)` has a
console (`VT(efifb): resolution 1280x800`), and the runtime regions are given
an identity virtual map with `SetVirtualAddressMap()` after
`ExitBootServices()`, which is what `efirtc0` needs.

Dispatch avoids touching any vendored file: the command table lives in
`boot.c`, so instead [src/exec_hook.c](src/exec_hook.c) provides
`exec_netbsd()` and the vendored `exec.c` is compiled with
`-Dexec_netbsd=exec_netbsd_efiboot`. The hook sniffs the ELF (FreeBSD OS/ABI
or a FreeBSD ABI note), and calls either that path, the Linux one, or the
vendored loader.

Not implemented: module dependency resolution, `/boot/defaults/loader.conf`
and loader.conf's shell syntax beyond plain `name="value"` lines,
`/boot/device.hints` (hence the `-h` handling above), the `boot_*` loader.conf
flags that `boot_env_to_howto()` turns into boot flags, and the splash/font
metadata. i386 FreeBSD kernels are not supported, hence
`EFIBOOT_FREEBSD=no` for bootia32 (the build refuses `yes` there).

### Verified with a real kernel

FreeBSD 15.1-RELEASE's GENERIC kernel (`kernel.txz` from
download.freebsd.org, 29MB unpacked) boots under OVMF in QEMU:

```
Loading fs0:kernel at 0xffffffff80200000 (phys 0x76a00000)
Starting FreeBSD at 0xffffffff80389000 (modulep 0x2553000, kernend 0x2555000)
---<<BOOT>>---
APIC: Using the MADT enumerator.
FreeBSD 15.1-RELEASE releng/15.1-n283562-96841ea08dcf GENERIC amd64
VT(efifb): resolution 1280x800
Preloaded elf kernel "fs0:kernel" at 0xffffffff82553000.
CPU: QEMU Virtual CPU version 2.5+ (3494.47-MHz K8-class CPU)
real memory  = 2146385920 (2046 MB)
avail memory = 2042540032 (1947 MB)
MADT: Found CPU APIC ID 0 ACPI ID 0: enabled
...
efirtc0: <EFI Realtime Clock>
efirtc0: registered as a time-of-day clock, resolution 1.000000s
...
ada0: <QEMU HARDDISK 2.5+> ATA-7 device
mountroot>
```

It gets through ACPI, the APIC and MADT, PCI, AHCI and disk probing and stops
at `mountroot>` — which is as far as a loader can take it when there is no
FreeBSD root file system on the disk. Everything that depends on the handoff
works: the metadata blob (`Preloaded elf kernel ... at 0xffffffff82553000`),
the EFI memory map (`real memory 2046 MB`, matching the firmware's map), the
ACPI RSDP, the framebuffer, the EFI runtime, and the kernel environment.

Two things only a real kernel could show up, both now fixed: without
`acpi.rsdp` in the environment the kernel panicked in the APIC probe, and
without `SetVirtualAddressMap()` it reported "EFI runtime services table has
an invalid pointer" and lost `efirtc`.

### Verified with a stub

The metadata itself is also checked by
[tests/fbsdstub/](tests/fbsdstub) — a small ELF64 kernel linked at
`KERNBASE+2MiB`, marked with the FreeBSD OS/ABI and a FreeBSD note, entered
exactly the way `locore.S` is. It walks the metadata blob, prints it to COM1
and checks the invariants the real kernel depends on:

```
make -C tests/fbsdstub                     # three variants, see below
make esp && cp tests/fbsdstub/kernel.stub build/bootx64/esp/fbsd
make qemu                                  # then: boot fs0:fbsd
```

It is built three ways, to cover both layouts:

| variant | stands in for | the extra check |
| --- | --- | --- |
| `kernel.stub` | a pre-13 kernel (no `kernphys` symbol) | the image is at physical 2MiB, i.e. the staging copy happened and landed right |
| `kernel.stub.reloc` | FreeBSD 13+ (exports `kernphys`) | reports where it was loaded; no copy is expected |
| `kernel.stub.big` | a pre-13 kernel with 4MiB of `.data` | markers at both ends and in the middle of those 4MiB survived the copy |

The physical address is checked from inside the stub by comparing the bytes
at `KERNBASE+2MiB` with the ones at virtual `2MiB`: both layouts map the low
4GB 1:1, so the two agreeing means the image really is at 2MiB.

Booting it under OVMF prints

```
Loading fs0:fbsd at 0xffffffff80200000 (phys 0x36a00000)
Starting FreeBSD at 0xffffffff80200170 (modulep 0x208000, kernend 0x20a000)

STUB: FreeBSD-like kernel entered
  modulep 0x208000  kernend 0x20a000
  name     "fs0:fbsd"
  type     "elf kernel"
  args     "-s vfs.root.mountfrom=ufs:/dev/ada0p2"
  addr     0x200000
  size     28708
  md howto	0x2
  md envp	0x207000
  md ssym	0x206008
  md esym	0x2061a8
  md kernend	0x20a000
  md modulep	0x208000
  md fw_handle	0x3f5ec018
  md efi_arch	"amd64"
  md efi_map	size 6512, descriptors 135, version 1
  env     [vfs.root.mountfrom=ufs:/dev/ada0p2]
...
STUB: ALL CHECKS PASSED
```

i.e. the kernel ran at its virtual address off our page tables, found
`modulep`/`kernend` where `locore.S` looks for them, and the blob parsed with
`howto` = `RB_SINGLE` from `-s`, the environment from the `name=value`
argument, symbols present, the firmware handle non-zero and a 135 entry EFI
memory map. The same stub also boots over the firmware's TFTP
(`boot net0:fbsd`), and detection by ELF note alone (OS/ABI left as System V)
works too.

All three variants pass every check under OVMF.

### Verified with FreeBSD 12.1

`FreeBSD-12.1-RELEASE-amd64-memstick.img` — a real pre-13 release — boots
with this loader, kernel and userland:

```
Loading fs0:kernel at 0xffffffff80200000 (phys 0x76a00000)
boot: pre-13 kernel, staged here and moved to physical 0x200000 at handoff
boot: overwriting 32 KB of firmware memory at 0x800000 (EFI type 10), as loader.efi does
boot: overwriting 4 KB of firmware memory at 0x80b000 (EFI type 10), as loader.efi does
boot: overwriting 960 KB of firmware memory at 0x810000 (EFI type 10), as loader.efi does
Starting FreeBSD at 0xffffffff8036b000 (modulep 0x264a000, kernend 0x264c000)
---<<BOOT>>---
FreeBSD 12.1-RELEASE r354233 GENERIC amd64
real memory  = 2146385920 (2046 MB)
...
Trying to mount root from ufs:/dev/ufs/FreeBSD_Install []...
Starting file system checks:
Mounting local filesystems:.
Starting devd.
...
Welcome to FreeBSD!
Console type [vt100]:
```

i.e. a 31MB kernel staged at 0x76a00000, moved to 2MiB at handoff, entered at
the same address FreeBSD's own loader uses for it (`Start @
0xffffffff8036b000`), mounting the image's UFS root and running the installer.
The kernel is read off the image's own `0xa5` slice (`hd1a`, with the image
attached as a second disk), including its `/boot/loader.conf`; the same boot
from a copy of the kernel on the ESP works too. The no-label case is checked
separately, with a disk whose `0xa5` slice holds a FAT file system written
straight into it: the slice shows up as `hd1a`, the probes settle on `dosfs`,
and a kernel read from it boots.

For poking at such an image from the host,
[tests/ufs2get.py](tests/ufs2get.py) reads a single file out of a UFS2
filesystem without mounting it:

```bash
python3 tests/ufs2get.py FreeBSD-12.1-RELEASE-amd64-memstick.img     827904 /boot/kernel/kernel kernel     # 827904 = (1601 + 16) * 512,
                                          # MBR slice 2 + BSD label part a
```

Regression checked in the same round: a MINIX/multiboot2 kernel still boots
through the hook (`EIP=0x00400001` at its entry point), FreeBSD 15.1 still
boots to multi-user off ZFS (i.e. a real kernel is still recognised as
relocatable), Linux still boots, and bootia32, `EFIBOOT_NET=libsa`,
`WERROR=yes` on both targets, `EFIBOOT_FREEBSD=no` and `EFIBOOT_FDT=yes
EFIBOOT_MINIX=yes` all build clean.

## ZFS

With `EFIBOOT_ZFS=yes` (the default for bootx64) the loader can read ZFS
pools, so a kernel can live on one:

```
boot zfs:zroot/ROOT/default:/boot/kernel/kernel
boot zfs:zroot:/boot/kernel/kernel     # the pool's bootfs, or its root dataset
boot zfs:/boot/kernel/kernel           # ... and with one pool, no name needed
```

The pool reader is FreeBSD's, vendored unmodified under
[freebsd/](freebsd) (`make update-freebsd-zfs`, version recorded in
`freebsd/VERSION`): `stand/libsa/zfs/zfsimpl.c` with the on-disk format,
checksums and decompression from `sys/cddl/boot/zfs/`, plus `nvlist.c`,
`list.c` and lz4. [src/zfs/efizfs.c](src/zfs/efizfs.c) is the part that is
ours — about 500 lines:

* every Block I/O handle the firmware has is offered to `vdev_probe()`, so
  partitions, whole disks and multi-vdev pools all work without this loader
  knowing anything about partition tables. Reads go through the Disk I/O
  protocol when the firmware offers it (arbitrary offsets), otherwise Block
  I/O with a bounce buffer;
* a `zfs` device switch entry and a libsa file system on top of
  `zfs_lookup()`/`dnode_read()`, with `ls` for small (microzap) directories;
* [src/devopen.c](src/devopen.c) replaces the vendored one to route `zfs:`
  paths, which is also why the vendored `devopen.c` leaves the build;
* pools are probed on first use, and the pools found are listed
  (`zfs:zroot (boots zroot/ROOT/default)`).

The reader needs a 16MiB dnode cache, more than efiboot's 8MiB libsa heap, so
everything it allocates comes from the firmware's pool allocator instead
([src/zfs/efizfs_compat.h](src/zfs/efizfs_compat.h), which is also where
FreeBSD's `malloc`/`free`/`bcmp`/... are mapped onto libsa). The vendored
code's other environment needs — `<stdbool.h>`, `<errno.h>`,
`<machine/_inttypes.h>`, the ASSERT macros, zlib's path — are shims in
`src/zfs/compat/`, on the include path for the ZFS objects only.

For FreeBSD, booting a kernel off ZFS also sets `vfs.root.mountfrom` to the
dataset it came from.

Not supported: writing, `checksum=skein`, `checksum=blake3` and
`compression=zstd` (those pools are refused rather than misread — skein and
blake3 would have meant vendoring two more crypto implementations, zstd a
dozen more files), fat-ZAP directory listings, and boot environments.

### Verified

Against FreeBSD 15.1-RELEASE's own ZFS VM image
(`FreeBSD-15.1-RELEASE-amd64-zfs.qcow2`, a GPT disk with a real `zroot` pool,
lz4 compressed, `bootfs=zroot/ROOT/default`), attached to QEMU alongside the
ESP:

```
zfs:zroot (boots zroot/ROOT/default)
Loading zfs:zroot/ROOT/default:/boot/kernel/kernel at 0xffffffff80200000 (phys 0x77200000)
boot: root on zfs:zroot/ROOT/default (the kernel needs zfs.ko to mount it)
Starting FreeBSD at 0xffffffff80389000 (modulep 0x2553000, kernend 0x2555000)
---<<BOOT>>---
FreeBSD 15.1-RELEASE releng/15.1-n283562-96841ea08dcf GENERIC amd64
...
mountroot>
```

i.e. the 29MB kernel was found and read out of the pool — label and
uberblock, MOS, the DSL to resolve `zroot/ROOT/default`, then the file's
dnode and its lz4 compressed blocks — and booted. Both the explicit dataset
and the bootfs forms work; a disk with no pool on it is reported as
`Device not configured` rather than crashing the probe.

With module preloading (see the FreeBSD section) the same image boots all the
way to a login prompt:

```
zfs:zroot (boots zroot/ROOT/default)
Loading zfs:/boot/kernel/kernel at 0xffffffff80200000 (phys 0x77200000)
boot: reading zfs:/boot/loader.conf
boot: module zfs:/boot/kernel/zfs.ko at 0x2552000 (6456144 bytes)
boot: root on zfs:zroot/ROOT/default
...
Trying to mount root from zfs:zroot/ROOT/default []...
Starting syslogd.
...
FreeBSD/amd64 (freebsd) (ttyu0)

login:
```

`loader.conf` matters for more than `zfs_load`: the image names its file
systems by GPT label, and without the `kern.geom.label.*` tunables from that
file `/dev/gpt/*` does not appear and `/etc/rc` aborts into single user.

## Booting Linux

With `EFIBOOT_LINUX=yes` (the default for bootx64) a Linux/x86-64 `bzImage`
boots with the ordinary `boot` command, like everything else. The initrd is
named with an `initrd=` argument, which is consumed by the loader and taken
out of the command line the kernel sees; the rest is passed through:

```
boot fs0:vmlinuz-virt root=/dev/vda2 console=ttyS0 initrd=fs0:initramfs-virt
boot net0:vmlinuz initrd=net0:initrd.img        # any path this loader can open
```

A file is recognised as a Linux kernel by `"HdrS"` at offset `0x202`
([src/exec_hook.c](src/exec_hook.c) probes FreeBSD first, then Linux, then
falls through to efiboot's own loader), so no new syntax and no new command:
`boot.cfg` entries, the menu and the countdown work as they do for a NetBSD
kernel.

[src/exec_linux.c](src/exec_linux.c) implements the 64-bit boot protocol the
way a BIOS-era loader does, with the EFI fields filled in — the kernel's own
EFI stub is not involved, and neither is the EFI handover protocol. It was
written against Limine's implementation (`common/protos/linux_x86.c` and
`common/protos/linux_64.asm_uefi_x86_64`, Copyright (C) 2019-2026 Mintsuki
and contributors, BSD-2-Clause) and against
`Documentation/arch/x86/boot.rst`:

* the setup header at `0x1f1` is read and checked (`version >= 2.12`,
  `XLF_KERNEL_64`, `LOADED_HIGH`), then the protected mode image that follows
  the `setup_sects` real mode part is read into an `init_size` allocation
  below 4GiB, aligned to `kernel_alignment`. A kernel with
  `relocatable_kernel == 0` is loaded at `pref_address` instead, or the load
  fails;
* the zero page (`struct boot_params`, 4KiB) gets that setup header back with
  `type_of_loader = 0xff`, `QUIET` cleared, `vid_mode = 0xffff` and
  `code32_start` pointing at the image, plus the command line, the ACPI RSDP
  address, `screen_info` from the Graphics Output Protocol
  (`VIDEO_TYPE_EFI`, the mode's real pixel masks), and the initrd in
  `ramdisk_image`/`ramdisk_size` — 32-bit fields, so the initrd goes below
  4GiB and below `initrd_addr_max`;
* the field offsets inside the zero page are pinned with `__CTASSERT`, since
  this is a structure shared with the kernel by offset, not by header;
* after `ExitBootServices()`, `efi_info` is filled in with the `"EL64"`
  signature, the system table and the memory map that the call was made
  with, and the e820 table is derived from that same map (EFI types mapped to
  `E820_RAM`/`RESERVED`/`ACPI`/`NVS`/`UNUSABLE`/`PMEM`, adjacent entries of
  the same type merged);
* [src/linux_tramp.S](src/linux_tramp.S) loads a flat GDT (the protocol
  requires the loader's own, since the firmware's is about to be unmapped),
  reloads `%cs` with a far return, sets the data segments, and jumps to
  `load address + 0x200` with `%rsi` pointing at the zero page.

Note that libsa inflates gzipped files as it reads them
(`sys/lib/libsa/cread.c`), so a gzip initramfs arrives here already
decompressed and the kernel is handed the plain cpio archive — which it
accepts. An initramfs compressed some other way (zstd, xz) is passed through
untouched for the kernel to unpack.

Not implemented: the 32-bit entry point (a kernel without `XLF_KERNEL_64` is
refused rather than booted the old way), loading above 4GiB, the EFI handover
protocol, `setup_data` — including the e820 extension, so a memory map with
more than 128 entries is truncated — and TPM measurement. There is no Secure
Boot story here either; this loader is not signed and does not chain to shim.

### Verified

Alpine 3.23's netboot kernel and initramfs (Linux 6.18.52, `virt` flavour) on
the ESP, booted from the menu with `console=ttyS0`:

```
Loading fs0:vmlinuz-virt (boot protocol 2.15)
boot: initrd fs0:initramfs-virt at 0x748a8000 (30158408 bytes)
Starting Linux at 0x79000200 (zero page 0x7e64d000, cmdline "console=ttyS0")
[    0.000000] Linux version 6.18.52-0-virt ... #1-Alpine SMP PREEMPT_DYNAMIC
[    0.000000] BIOS-provided physical RAM map:
[    0.000000] BIOS-e820: [mem 0x0000000000000000-0x000000000009ffff] usable
...
[    0.000000] efi: EFI v2.7 by Ubuntu distribution of EDK II
[    0.000000] efi: SMBIOS=0x7f9b7000 SMBIOS 3.0=0x7f9b5000 ACPI=0x7f77e000 ...
[    0.035410] ACPI: RSDP 0x000000007F77E014 000024 (v02 BOCHS )
[    1.168270] Unpacking initramfs...
[    1.573034] Freeing initrd memory: 29452K
[    1.847965] Run /init as init process
...
Launching initramfs emergency recovery shell.
~ #
```

The kernel takes the e820 map, the EFI memory map and system table, the ACPI
RSDP and the initrd from the zero page — all four show up in its own log —
and reaches an initramfs shell. (It stops there because this is a netboot
image with no `nbd`/`alpine_repo` arguments, not because of the handoff.)

## gnu-efi

Vendored from [ncroxon/gnu-efi] at tag **4.0.4** (commit `37cd8f0`), not from
netminix, whose import is still 3.0.14. To move to another release:

```bash
make update-gnu-efi                 # the pinned version in VERSION
make update-gnu-efi GNU_EFI_REF=master
```

[tools/update-gnu-efi.sh](tools/update-gnu-efi.sh) clones upstream, copies
`inc/`, `gnuefi/` and `lib/` (plus the `runtime`, `x86_64` and `ia32`
subdirectories), re-applies `patches/gnu-efi/*.patch` and rewrites
`sys/external/bsd/gnu-efi/VERSION` with the ref and commit it took.

The import is otherwise **verbatim** — NetBSD's own gnu-efi tree carries ~34
locally patched files, and this tree needs only two, because the rest of what
those patches did is now either upstream or expressible as build
configuration:

* `-D__GNU_EFI_NO_GLIBC` makes gnu-efi use its own ELF definitions
  (`inc/subst/elf.h`, new in 4.x) instead of `<elf.h>`.
* `-DGNU_EFI_USE_EXTERNAL_STDARG` makes it take `va_list` from `<stdarg.h>`
  rather than defining the `va_*` macros itself (which would clash with
  `<sys/stdarg.h>`, already included via libsa).
* [compat/](compat) supplies the three headers it then expects, each a
  one-line include of the `<sys/...>` version — exactly what the NetBSD
  sysroot would have provided: `stdint.h`, `stddef.h` and `stdarg.h` (the last
  also defines the `ms_va_*` flavour gnu-efi's x86_64 print entry points use).
* `EFI_ALIGN()` — NetBSD renamed gnu-efi's `ALIGN()` because `<sys/param.h>`
  has one; 4.x renamed it upstream.
* `%f`/`FloatToString` is still in upstream's `print.c`. It compiles and is
  unreachable from efiboot, so it is left alone rather than patched out.

The patches that remain:

| patch | why |
| --- | --- |
| `0001-init-leave-memset-memcpy-to-libkern.patch` | `lib/init.c` defines byte-loop `memset`/`memcpy` for libc-less environments. They are pulled in first and `-Bsymbolic` binds them locally, so they would win over libkern's x86 assembly versions and every kernel load would crawl. NetBSD's import guards them out too. |
| `0002-x86-patchable-boot-parameters.patch` | netminix's crt0 emits the `X86_BOOT_MAGIC_EFI` header and `boot_params` area that `sys/arch/i386/stand/efiboot/*/start.S` also emits. Re-applied, and the magic still lands at file offset `0x604`, same as the netminix build. |
| `0003-sread-align-the-device-path.patch` | `OpenSimpleReadFile()` walks the caller's device path in place and dereferences `PathName`, a `CHAR16` array; a device path from the firmware is byte-packed, so on a strict-alignment target that faults. Walk a `DuplicateDevicePath()` copy instead, as NetBSD's import does. No effect on x86. |

### What changed in the image

gnu-efi 4.x starts at `_entry` (`lib/entry.c`: `InitializeLib`, constructors,
`efi_main`, destructors) instead of calling `efi_main` from `crt0` directly, so
`lib/entry.c`, `lib/ctors.S`, `lib/va_print.c` and the rest of upstream's
`lib/Makefile` list are now built — `mk/sources.mk` carries that list.

Its linker script also gives `.rodata` its own output section instead of
folding it into `.data`. The `objcopy -j` list in Makefile.efiboot predates
that, so it had to grow `-j .rodata` (plus `-j .rel` and `-j .areloc` from
upstream's own `Make.rules`): without it the PE image links and boots but
contains no string literals at all. The section list is now
`.text .data .reloc .dynamic .rela .rodata .dynsym`, versus
`.text .reloc .data .dynamic .rela .dynsym` with 3.0.14.

### Verified

All of bootx64, bootia32, `EFIBOOT_NET=libsa`, `WERROR=yes` (both targets),
`EFIBOOT_FDT=yes EFIBOOT_MINIX=yes`, `EFIBOOT_ACPI=no EFIBOOT_MULTIBOOT2=no`
and each of `EFIBOOT_FREEBSD`/`EFIBOOT_ZFS`/`EFIBOOT_LINUX` turned off build
with one warning — the same `memmap set but not used` in `efiboot.c` that the
netminix build has. Under OVMF in QEMU:

| test | result |
| --- | --- |
| bootx64, `boot fs0:netbsd` from the ESP | kernel handoff, `EIP=0x00400001` |
| bootx64, `boot net0:netbsd` over firmware TFTP | kernel handoff, `EIP=0x00400001` |
| bootx64 `EFIBOOT_NET=libsa`, same TFTP boot | kernel handoff, `EIP=0x00400001` |
| bootia32, `boot fs0:netbsd` from the ESP | kernel handoff, `EIP=0x00400001` |
| bootia32, network | this distro's `OVMF32_CODE_4M.fd` has no network stack at all — the libsa backend fails the same way, so it is the firmware, not the port |
| bootx64, `boot fs0:fbsd` (the stub, all three variants) | all handoff checks pass, both kernel layouts |
| bootx64, `boot zfs:/boot/kernel/kernel` | FreeBSD 15.1 to `login:` off the ZFS pool |
| bootx64, `boot fs0:vmlinuz-virt initrd=...` | Linux 6.18.52 to an initramfs shell |
| bootx64, `boot hd1a:/boot/kernel/kernel` (FreeBSD 12.1) | pre-13 layout, off the image's own `0xa5` slice, to the installer's first prompt |
| bootx64, `boot hd1a:/netbsd` (bare `0xa5` slice, FAT) | kernel handoff, `EIP=0x00400001` |

The last four are what [tests/fbsdstub/](tests/fbsdstub) and the FreeBSD, ZFS
and Linux sections above describe; they are re-run together after any change
to the shared handoff code.

## Re-syncing from netminix

```bash
make sync                                  # uses ../netminix/src
make sync NETMINIX_SRC=/path/to/src        # or NETMINIX_SRC / argv
```

`tools/sync-from-netminix.sh` copies the vendored subset again, preserving
paths. It copies whole library trees (libsa, libkern, libz, libgnuefi, gnu-efi,
libfdt) and whole header trees (`sys/sys`, `sys/ufs`, `sys/fs/{cd9660,msdosfs}`,
the x86 `sys/arch/*/include`, `common/include`), so flipping the
`EFIBOOT_*`/`SUPPORT_*` knobs does not need another trip to the full tree. If a
sync adds or removes source files, update `mk/sources.mk` to match.

The one exception is the networking headers. `sys/{net,netinet,netinet6,altq}`
are large and only 18 files in them are reachable from libsa's net code
(`libsa/net.h` → `<net/if_ether.h>`, and transitively `netinet/in.h` →
`<netinet6/in6.h>`, `net/if.h` → `<altq/if_altq.h>`), so the script names those
18 explicitly instead of copying 186 files. They are genuinely required —
without them the build stops at `libsa/net.h:41` — and with only those 18 the
binary is byte-identical. A knob or port that needs more of those trees has to
add the files to the list in the script.

## Known limits

* FreeBSD support is amd64 only, and module dependencies are not resolved.
* A pre-13 FreeBSD kernel has to run at physical 2MiB, so booting one means
  overwriting whatever the firmware left in `[2MiB, kernend)`. Expendable
  firmware memory there is overwritten (with a warning) exactly as
  `loader.efi` does; memory the kernel would miss is refused instead. See the
  FreeBSD section.
* `src/efiblock.c` is a copy of a vendored file (see the FreeBSD section), so
  a `make sync` that changes `sys/stand/efiboot/efiblock.c` needs the FreeBSD
  slice changes re-applied by hand. It is the only such copy.
* Linux support is x86-64 only and needs a kernel with a 64-bit entry
  point (boot protocol 2.12 or newer); see the Linux section for what is
  left out of the protocol.
* x86 only. The `bootaa64`, `bootarm` and `bootriscv64` sources are vendored,
  but there is no `mk/<target>.mk` for them and the aarch64/arm/riscv headers
  are not vendored — adding an arch means extending
  `tools/sync-from-netminix.sh` and writing one `mk/` fragment.
* `sys/` and `common/` are a snapshot, not a submodule. Local fixes made here
  need to go back into netminix (and will be overwritten by `make sync`).
  Divergence lives in `src/` instead, with the Makefile leaving the vendored
  file out of the build: that is how `EFIBOOT_NET=uefi` replaces `conf.c`,
  `efinet.c`, `dev_net.c` and `efipxe.c` without touching `sys/`.
