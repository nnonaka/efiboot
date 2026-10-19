# Booting FreeBSD with efiboot

Kernels from 12 onwards, their modules, and the UFS slices and ZFS pools they
live on. Both knobs are bootx64 only — the build refuses `yes` on bootia32 —
and [build.md](build.md) has the build itself.

## Booting FreeBSD

With `EFIBOOT_FREEBSD=yes` (the default for bootx64) a FreeBSD/amd64 kernel
boots with the ordinary `boot` command — no separate command, no special
syntax, and `boot.cfg` and the menu work as usual:

```
boot fs0:/boot/kernel/kernel -s vfs.root.mountfrom=ufs:/dev/ada0p2
```

[src/exec_freebsd.c](../src/exec_freebsd.c) reimplements what FreeBSD's own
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
* [src/freebsd_tramp.S](../src/freebsd_tramp.S) switches `%cr3` and "returns"
  into the kernel with `modulep` in the upper half of the first stack
  quadword and `kernend` in the second, which is what `locore.S` reads out
  of `4(%rbp)` and `8(%rbp)`.

Addressing follows FreeBSD: the kernel is told "loader space" addresses, for
which `KERNBASE + addr` is a valid kernel virtual address.

Which physical address the kernel runs at depends on its age, the way
`loader.efi`'s `copy_staging` switch does:

* **FreeBSD 13 and newer** export a `kernphys` symbol, meaning the kernel can
  run wherever it was put. It is loaded at an address the firmware was willing
  to give out, and the top 2GB mapping points there. It is the symbol that
  decides, not the version: a 13.0-CURRENT from before that work landed in
  2020 takes the other path, which is why the message says "not relocatable"
  rather than naming a release.
* **FreeBSD 12 and older** compute physical addresses as virtual minus
  `KERNBASE`, so the image has to be at physical 2MiB — an address the
  firmware will not hand out while boot services are up, since it is using it.
  Such a kernel is loaded into the same staging area, and
  [src/freebsd_tramp.S](../src/freebsd_tramp.S) copies the whole thing (image,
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
boot: kernel is not relocatable, moving it to physical 0x200000 at handoff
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
is a relocatable ELF object: [src/fbsd_module.c](../src/fbsd_module.c) lays its
allocatable, symbol, string and relocation sections out in memory and hands
the kernel the section header table as `MODINFOMD_SHDR` (plus
`MODINFOMD_ELFHDR`); `link_elf_obj` in the kernel does the relocation.
Dependencies are not resolved — name them in order if you need more than one.

### Modules, and what they depend on

A module is named by loader.conf (`zfs_load="YES"`), by a `module=` boot
argument, or implicitly for a ZFS root. Whichever way, what it depends on
comes with it:

```
> boot hd1a:/boot/kernel/kernel module=zfs
boot: module hd1a:/boot/kernel/zfs.ko at 0x2649000 (3702328 bytes)
boot: module hd1a:/boot/kernel/opensolaris.ko at 0x29d1000 (39256 bytes)
boot: module hd1a:/boot/kernel/krpc.ko at 0x29db000 (150528 bytes)
boot: module hd1a:/boot/kernel/acl_nfs4.ko at 0x2a00000 (10248 bytes)
```

Without that, a FreeBSD 12 kernel says `KLD file zfs.ko is missing
dependencies` and carries on without it, which on a ZFS root means it cannot
mount one.

It works the way FreeBSD's loader does it
([src/fbsd_moddep.c](../src/fbsd_moddep.c)): a module declares what it
provides and what it needs in a linker set, `set_modmetadata_set`, and
`/boot/kernel/linker.hints` — kldxref(8)'s index — says which file provides
a given module name. `module=zfs` is a module name, not a file; a `module=`
with a `/` in it is still a path.

The awkward part is that a `.ko` is a relocatable object: the pointers in
that set, and inside each `struct mod_metadata`, are zero in the file, and
what they point at is in the `RELA` sections. Nothing is relocated at this
stage — the kernel's `link_elf_obj` does that later — so the pointers are
resolved one at a time against the relocation entries and the symbol table,
as `obj_reloc_ptr()` does in `stand/common/load_elf_obj.c`.

A dependency on `kernel` is skipped, since that is not a file; anything
already loaded is skipped; and the search stops at eight levels deep. A
dependency that cannot be found is reported and the boot goes on; a
`module=` that cannot be found stops it, since that one was asked for.

#### Where modules are looked for

`module_path`, the same semicolon-separated list FreeBSD's loader keeps,
read from the kernel environment — so `loader.conf`, `kenv.module_path=` in
`efiboot.cfg`, or `set` at the prompt:

```
> set module_path=/boot/modules;/boot/kernel
> show module_path
module_path="/boot/modules;/boot/kernel"	(set)
```

Each directory is tried in turn, through its own `linker.hints`, and the
first that has the module wins. With nothing set the list is the directory
the kernel came from, then `/boot/modules` beside it — FreeBSD's default is
`/boot/kernel;/boot/modules`, which is the same two places for an ordinary
installation.

An entry with a device of its own (`hd1a:/boot/kernel`) is taken as it
stands; one without (`/boot/modules`) is taken on the device the kernel came
from. That is what lets a path list written for a FreeBSD root be used
unchanged, without naming `hd1a:` in every entry.

#### pnpautoload

A module says which devices it drives in its `MDT_PNP_INFO` metadata, which
kldxref(8) copies into `linker.hints`; a devicetree says what the machine
has, in each node's `compatible` property. Matching one against the other
is what FreeBSD calls `pnpautoload`:

```
> dtb hd0b:/boot/dtb/board.dtb
> pnpautoload -v
pnp: simplebus compat=test,board: no match
pnp: simplebus compat=vendor,widget -> if_widget.ko
pnpautoload: 1 module will be loaded at the next boot
> pnpmatch simplebus compat=vendor,widget
if_widget.ko
```

The four buses are the ones FreeBSD's `pnp_buses[]` lists — `simplebus`,
`ofwbus`, `iicbus`, `spibus` — and a node with `status = "disabled"` is
skipped, as their walker skips it. The table format is theirs too: `I` and
`J` for integers that must be equal, `G` and `L` for bounds, `M` for a mask
over the fields after it, `Z` for a string, `D` for a description, `T` for a
key that must be present.

**This is a devicetree feature, and only that.** On FreeBSD, `pnp_buses[]`
is empty unless the loader was built with `LOADER_FDT_SUPPORT`, and their
EFI loader defines no bus enumeration at all — so `pnpautoload` on an amd64
`loader.efi` does nothing whatever. The same holds here: it needs
`EFIBOOT_FDT=yes` and a devicetree, which an x86 machine does not have
unless one is loaded with `dtb`. Neither loader scans PCI.

One difference from FreeBSD's: the loading waits for the boot.  A module
goes into the kernel's staging area, which does not exist until there is a
kernel, where their loader keeps a preload list it can add to at any time.
So `pnpautoload` decides what to load and says so, and the next `boot`
loads it — through the same path a `module=` takes, dependencies and all.

#### nvstore

The bootenv nvlist in a pool's labels has a nested list of its own, and
that is FreeBSD's `nvstore`: key/value pairs that survive a reboot, beside
the `bootonce` rather than in it. Their loader's commands are here, with
the same options:

```
> nvstore -l
stores:
	zroot
> nvstore zroot console comconsole		set one
> nvstore zroot -l
console=comconsole
> nvstore zroot -g console
console=comconsole
> nvstore zroot -d console			forget one
```

A store is a pool, named as the pool is. Everything stored here is a
string — their `-t <type>` exists for the types their loader can write from
other sources, and a value typed at a prompt is a string in both. Setting
or deleting writes the labels, so `zfs-writeback off` stops it, exactly as
it stops a `bootonce` being taken.

### The kernel environment

A FreeBSD kernel takes its tunables from an environment the loader hands
over, and `/boot/loader.conf` is mostly that environment written down. This
loader keeps a store of it ([src/kenv.c](../src/kenv.c)), so it can be
looked at and changed before the boot:

```
> show
kern.geom.label.disk_ident.enable="0"	(loader.conf)
> set vfs.root.mountfrom=ufs:/dev/ada0p2
> show vfs.root.mountfrom
vfs.root.mountfrom="ufs:/dev/ada0p2"	(set)
> unset vfs.root.mountfrom
```

Three sources go into what the kernel gets, in this order — and the kernel
keeps the **first** of a repeated name (`kern/kern_environment.c`), so
earlier in this list wins:

| | | |
| --- | --- | --- |
| 1 | `name=value` words on the `boot` command line | `boot /boot/kernel/kernel -s vfs.root.mountfrom=ufs:/dev/ada0p2` |
| 2 | the store | `/boot/loader.conf`, `kenv.<name>=` lines in `efiboot.cfg`, and `set` |
| 3 | what this loader adds if nothing above did | the ZFS root, `acpi.rsdp`, a port for the serial console under `-h` |

Within the store a later write replaces an earlier one, so `set` overrides
`loader.conf` — the same thing FreeBSD's loader does with the same lines.
`show` names the origin of each variable, which is the question being asked
on a machine that will not boot.

This is FreeBSD's mechanism and only a FreeBSD boot reads it: NetBSD takes
its boot information through `BTINFO_*` records, Linux through its command
line, MINIX through multiboot2. The commands are there whatever is being
booted, since something set before the menu should still be set after it.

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

#### The boot attributes, as gptboot reads them

`ent_attr` of a GPT entry carries three bits FreeBSD defined for its own
loaders, which `sys/sys/disklabel_gpt.h` in the NetBSD tree carries too
(`GPT_ENT_ATTR_BOOTME`, bit 59; `BOOTONCE`, 58; `BOOTFAILED`, 57).
`lspart` shows them:

```
> lspart
device label            type            ostype   attrs
hd1a   "FB-bootme"      freebsd-ufs     -        bootme
hd1b   "FB-once"        freebsd-ufs     -        bootme bootonce
hd1c   "FB-failed"      freebsd-ufs     -        bootfailed
hd1d   "NB-plain"       netbsd-ffs      -        -
```

They are set from the running system with

```
gpart set -a bootme -i 2 vtbd0		# FreeBSD
gpt set -a bootme -i 2 wd0		# NetBSD
```

What FreeBSD's `gptboot` does with them (`stand/libsa/gpt.c`, `gptread()`):
of the partitions of the type it wants, it takes the first with both
`bootme` and `bootonce`, failing that the first with `bootme` alone, and
failing that — on the first pass only — simply the first one. It also
writes the bits back as it goes: `bootme` is cleared before a `bootonce`
partition is tried, and a `bootonce` still set from a previous boot becomes
`bootfailed`, so an installation that did not come up is not retried for
ever. That is how a FreeBSD system says "boot this one next time", and it is
`gptboot`, not the kernel, that acts on it.

`ps-menu` picks its default entry by the same three-step rule — see
[which entry is the default](support-netbsd.md#which-entry-is-the-default) —
so a disk that asked for a particular partition gets it, and `lspart` shows
the bits so it is clear why.

#### The write-back, which is what makes bootonce mean once

(FreeBSD keeps both halves of this in `gptboot.efi`, a separate ESP program,
rather than in `loader.efi` —
[compare-freebsd-loader.md](compare-freebsd-loader.md#the-boot-attributes-are-in-a-different-program).)

Reading the bits is half of `gptboot`; the other half is writing them, and
without it `bootonce` would mean "boot this until someone clears it". All
three of `gptboot`'s writes are in [src/gptwrite.c](../src/gptwrite.c):

| | when | what it writes |
| --- | --- | --- |
| 1 | about to boot an entry that has `bootonce` | clears its `bootme`, so a boot that never comes back leaves `bootonce` standing alone |
| 2 | a boot is starting | a partition with `bootonce` and neither `bootme` nor `bootfailed` was tried and did not come back: clear `bootonce`, set `bootfailed` (`gptbootconv()`) |
| 3 | the kernel could not be loaded | `bootfailed` set, `bootonce` cleared, there and then (`gptbootfailed()`) |

After a boot that did come up, exactly one partition has `bootonce` and not
`bootme` — which is how FreeBSD's `/etc/rc.d/gptboot` knows which partition
it was booted from. It clears the bits, and complains if it finds
`bootfailed`:

```
ps-menu: hd1f: bootonce, clearing bootme
ps-menu: boot hd1f:/boot/kernel/kernel
```

This is the only thing in this loader that writes to a disk, so it is
careful about it:

* only the blocks that have to change are written — the one block of the
  entry array holding the entry and the header block whose two CRCs cover
  it — in both GPTs, primary and backup;
* the GPT is verified first, the way `gptboot` verifies it: signature,
  revision, `hdr_lba_self`, entry size, the header CRC and the entry array
  CRC. One that does not already check out is left alone, as is a read-only
  or absent medium. If the entry blocks are written and the header then
  fails, it says so — the other GPT is still good and `gpart recover`
  repairs the one that is not;
* the entry is found by its own GUID, with its type GUID checked too, so a
  table that changed under this loader cannot have the wrong entry
  rewritten;
* `gpt-writeback off` turns it all off, as a command or an `efiboot.cfg` line.
  The attributes are still read and shown, nothing is written, and
  `bootonce` keeps its old meaning.

One difference from `gptboot`: step 2 runs when a boot is actually starting,
not when the table is read. `gptboot` reads the table only in order to boot,
so for it these are the same moment; here, looking at the menu and walking
away to the prompt writes nothing. Only the disk being booted from is
touched.

Clearing the bits by hand, from the running system:

```
gpart unset -a bootonce -i 6 vtbd0
gpart unset -a bootfailed -i 6 vtbd0
```

This is the one place where a vendored file had to be replaced rather than
extended: partition discovery and the device list are `static` in
`sys/stand/efiboot/efiblock.c`, so [src/efiblock.c](../src/efiblock.c) is a copy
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
`boot.c`, so instead [src/exec_hook.c](../src/exec_hook.c) provides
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
[tests/fbsdstub/](../tests/fbsdstub) — a small ELF64 kernel linked at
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
boot: kernel is not relocatable, moving it to physical 0x200000 at handoff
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
A FreeBSD 12.0-RELEASE-p7 *installation* boots the same way, off a
`freebsd-ufs` GPT partition of a multi-boot disk that also carries two other
FreeBSD installations and an Ubuntu — `boot hd1e:/boot/kernel/kernel -h`,
same staging copy, same handoff.

The 12.1 kernel is read off the image's own `0xa5` slice (`hd1a`, with the
image attached as a second disk), including its `/boot/loader.conf`; the same boot
from a copy of the kernel on the ESP works too. The no-label case is checked
separately, with a disk whose `0xa5` slice holds a FAT file system written
straight into it: the slice shows up as `hd1a`, the probes settle on `dosfs`,
and a kernel read from it boots.

For poking at such an image from the host,
[tests/ufs2get.py](../tests/ufs2get.py) reads a single file out of a UFS2
filesystem without mounting it:

```bash
python3 tests/ufs2get.py FreeBSD-12.1-RELEASE-amd64-memstick.img     827904 /boot/kernel/kernel kernel     # 827904 = (1601 + 16) * 512,
                                          # MBR slice 2 + BSD label part a
```

Regression checked in the same round: a MINIX/multiboot2 kernel still boots
through the hook (`EIP=0x00400001` at its entry point), FreeBSD 15.1 still
boots to multi-user off ZFS (i.e. a real kernel is still recognised as
relocatable), Linux still boots, and bootia32, `WERROR=yes` on both targets,
`EFIBOOT_FREEBSD=no` and `EFIBOOT_FDT=yes EFIBOOT_MINIX=yes` all build
clean.

## ZFS

With `EFIBOOT_ZFS=yes` (the default for bootx64) the loader can read ZFS
pools, so a kernel can live on one:

```
boot zfs:zroot/ROOT/default:/boot/kernel/kernel
boot zfs:zroot:/boot/kernel/kernel     # the pool's bootfs, or its root dataset
boot zfs:/boot/kernel/kernel           # ... and with one pool, no name needed
```

The pool reader is FreeBSD's, vendored unmodified under
[freebsd/](../freebsd) (`make update-freebsd-zfs`, version recorded in
`freebsd/VERSION`): `stand/libsa/zfs/zfsimpl.c` with the on-disk format,
checksums and decompression from `sys/cddl/boot/zfs/`, plus `nvlist.c`,
`list.c` and lz4. [src/zfs/efizfs.c](../src/zfs/efizfs.c) is the part that is
ours — about 500 lines:

* every Block I/O handle the firmware has is offered to `vdev_probe()`, so
  partitions, whole disks and multi-vdev pools all work without this loader
  knowing anything about partition tables. Reads go through the Disk I/O
  protocol when the firmware offers it (arbitrary offsets), otherwise Block
  I/O with a bounce buffer;
* a `zfs` device switch entry and a libsa file system on top of
  `zfs_lookup()`/`dnode_read()`, with `ls` for small (microzap) directories;
* [src/devopen.c](../src/devopen.c) replaces the vendored one to route `zfs:`
  paths, which is also why the vendored `devopen.c` leaves the build;
* pools are probed on first use, and the pools found are listed
  (`zfs:zroot (boots zroot/ROOT/default)`).

The reader needs a 16MiB dnode cache, more than efiboot's 8MiB libsa heap, so
everything it allocates comes from the firmware's pool allocator instead
([src/zfs/efizfs_compat.h](../src/zfs/efizfs_compat.h), which is also where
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

### Boot environments

A boot environment is a dataset under `<pool>/ROOT` holding a whole system,
which is how FreeBSD does upgrades and rollbacks. The pool's `bootfs`
property names the one to boot, and a `bootonce` in the pool's bootenv
names one to try next. Both are read:

```
> lszfs
zroot
> lszfs zroot
$MOS
$FREE
$ORIGIN
ROOT
home
tmp
usr
var
> lszfs zroot/ROOT
default
> bootenv
   zroot/ROOT/default                        <- bootfs
> bootenv 13.2-RELEASE
bootenv: boot zfs:zroot/ROOT/13.2-RELEASE:/boot/kernel/kernel
```

`lszfs` lists the pools, or what is under one of them, exactly as FreeBSD's
command does — the `$MOS`/`$FREE`/`$ORIGIN` entries are ZFS's own objects,
and their loader prints them too. `bootenv` lists the environments with the
`bootfs` and `bootonce` ones marked, and `bootenv <name>` boots one; a bare
name is taken in the pool this loader came from, or in the only pool there
is. `reloadbe` forgets what was read from the pool, so the next question
goes to the disk.

A pool also appears in `ps-menu`, which otherwise could not see it —
nothing opens `hd0p4:/boot/kernel/kernel` on a `freebsd-zfs` partition, so
before this a machine that boots ZFS had nothing in the menu at all:

```
ps-menu: zfs (FreeBSD)
ps-menu: boot zfs:zroot/ROOT/default:/boot/kernel/kernel
```

The entry is the environment the pool would boot: `bootonce` if there is
one, else `bootfs` — the order FreeBSD takes them in.

#### bootonce means once

A `bootonce` is taken when the environment it names is booted — read and
removed in one write to the pool's label, which is what makes it happen
once:

```
> bootenv -o zroot/ROOT/13.2-RELEASE	set it, as zfsbootcfg(8) does
bootenv: zroot/ROOT/13.2-RELEASE will be booted once
> bootenv
   zroot/ROOT/default                     <- bootfs
   zroot/ROOT/13.2-RELEASE                <- bootonce
```

and on the next boot of that environment:

```
bootenv: zroot/ROOT/13.2-RELEASE: bootonce taken
```

after which the pool names only its `bootfs` again, so a boot environment
that does not come up is not tried for ever.

The write is the vendored reader's own: `vdev_write_bootenv()` through
`vdev_label_write()`, which writes the label's boot-environment block and
nothing else — not data, not metadata, not a transaction group. What this
tree adds is the device write underneath it, which used to return `EROFS`.
`zfs-writeback off` (a command, or an `efiboot.cfg` line) puts it back:
then `bootenv -o` refuses and a `bootonce` is read without being taken.

Two differences from FreeBSD, both deliberate:

* their loader takes the bootonce at startup, while probing the pool. This
  one waits until the environment is actually being booted, so that looking
  at a menu and walking away changes nothing — the same rule the GPT
  write-back follows;
* `bootenv -o` has no equivalent in their loader, which expects
  zfsbootcfg(8) to have set it from the running system. It is here because
  the loader can already write that nvlist, and because it is the only way
  to try the mechanism without a running FreeBSD.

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

With module preloading (see above) the same image boots all the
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


## Known limits

* amd64 only, and module dependencies are not resolved.
* A pre-13 kernel has to run at physical 2MiB, so booting one means
  overwriting whatever the firmware left in `[2MiB, kernend)`. Expendable
  firmware memory there is overwritten (with a warning) exactly as
  `loader.efi` does; memory the kernel would miss is refused instead.
* [src/efiblock.c](../src/efiblock.c) is a copy of a vendored file, so a
  `make sync` that changes `sys/stand/efiboot/efiblock.c` needs the FreeBSD
  slice changes re-applied by hand. It is the only such copy in the tree.
