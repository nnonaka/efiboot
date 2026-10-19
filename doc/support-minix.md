# Booting MINIX with efiboot

MINIX comes from the same tree this bootloader does (netminix), and there are
two ways in, for two kinds of kernel. A MINIX live image boots to a login
prompt — see Verified below.

See [build.md](build.md) for the build and its options.

## Reading a MINIX disk

Two things had to be added for a MINIX disk to be usable at all, both of them
one-liners that upstream's efiboot leaves out:

* `file_system[]` in [src/conf.c](../src/conf.c) now lists `minixfs3`.
  libsa builds `minixfs3.c` either way — `sys/lib/libsa/Makefile` has it
  unconditionally — but netminix's `conf.c` never registers it, so a MINIX
  file system could not be opened. (The MINIX tree's own `conf.c` registers
  it under `SUPPORT_MINIXFS3`; here the source is always compiled, so it is
  always registered. `ext2fs` was in the same position — see
  [support-linux.md](support-linux.md), which is where registering it led.)
* The MINIX MFS GPT type (`GPT_ENT_TYPE_MINIX_MFS`, defined in
  `sys/sys/disklabel_gpt.h` and referenced by nothing in netminix) is now in
  the type table in [src/efiblock.c](../src/efiblock.c). Without it the
  partitions of a MINIX disk are skipped entirely.

With both, a live image enumerates:

```
> dev
hd1 (2048 MB): PciRoot(0)/Pci(0x1F,0x2)/Sata(0x0,0xFFFF,0x0)
  hd1a "EFI system" (63 MB): MSDOS
  hd1b "Minix-root" (127 MB): MINIX FSv3
  hd1c "Minix-usr" (1535 MB): MINIX FSv3
  hd1d "Minix-home" (127 MB): MINIX FSv3
```

## x86: multiboot2 kernels

`EFIBOOT_MULTIBOOT2=yes` (the default) builds
`sys/stand/efiboot/exec_multiboot2.c` and adds the `multiboot2` command:

```
multiboot2 [dev:][filename] [<args>]
```

The x86 MINIX kernels are multiboot2 kernels, so this is the path they take.
It builds the multiboot2 information list — `CMDLINE`,
`BOOT_LOADER_NAME`, `BASIC_MEMINFO`, `MMAP`, `BOOTDEV`, `FRAMEBUFFER`,
`ELF_SECTIONS`, `APM`, `VBE`, `SMBIOS`, `ACPI_OLD`/`ACPI_NEW`, `NETWORK`,
`EFI32`/`EFI64` and their image handles, `EFI_MMAP`, `EFI_BS`,
`LOAD_BASE_ADDR`, `MODULE` — and loads boot modules from the `load` command
list, opening names that carry a path or device prefix as given (the MINIX
`mod01_ds...` convention) and bare names from the NetBSD module path. Module
addresses are 32 bits in multiboot2, so modules are always placed below 4GB.

## Devicetree platforms: the `minix` command

`EFIBOOT_MINIX=yes` (off by default, and the build requires
`EFIBOOT_FDT=yes` with it) builds `sys/stand/efiboot/exec_minix.c` and adds:

```
minix [dev:][filename] [<args>]
```

That is for MINIX kernels which are *not* multiboot2 ones: a non-relocatable
ELF image that runs in a direct map of physical memory, loaded at exactly its
link addresses and entered the way a NetBSD kernel is on such a platform —
MMU and caches off, devicetree pointer in `x0`. The tree is the firmware's,
or the one named with `dtb`, or the synthetic `netbsd,generic-acpi` tree
`efi_fdt_create_acpifdt()` builds when the firmware describes the machine
with ACPI instead.

That is an aarch64/arm path, and this packaging has no such target yet (see
Known limits in [packaging.md](packaging.md)), so on bootx64 or bootia32 the
file compiles and links but the machine it is for cannot be built here.

## Verified

MINIX 3.4.0 boots to a login prompt, from the live image that
`distrib/amd64/liveimage` builds
(`Minix-3.4.0-x86_64-live.img`, GPT, MFS partitions), with that image's own
`boot.cfg` entry — twelve `load` commands and a `multiboot2` command — run
from this loader:

```
multiboot2: loading hd1b:/boot/minix_default/mod01_ds done.
... mod02_rs ... mod12_init done.
Start @ 0x400000 [4194304=0x661068-0x670b20]...
MINIX booting
cstart
...
ACPI: All ACPI Tables successfully acquired
IRQ 16 handler registered by ahci / 65555
Root device name is /dev/c0d0p1
/dev/c0d0p1 is mounted on /
Multiuser startup in progress ...
Starting services: random e1000 pty lwip uds ipc log printer.
...
Minix/amd64 (minix) (console)
login:
```

So the `multiboot2` command, the module list, the MFS reader and the MINIX
GPT type are all covered, through to userland. To repeat it, point QEMU at
the image and give this loader the image's own menu entry with `hd0b:`
rewritten to wherever the image lands (`dev` says; it is `hd1b` when the
loader's own ESP is enumerated first):

```
modules on; load hd1b:/boot/minix_default/mod01_ds; ... ;
multiboot2 hd1b:/boot/minix_default/kernel rootdevname=c0d0p1 acpi=yes ahci=yes cttyline=0 no_smp=0 no_apic=0
```

Two things to know when doing that:

* Use the image's **default** entry, not its serial one. The serial entry
  adds `console=tty00 consdev=com0`, and with `cttyline=0` the kernel already
  owns that line (`TTY: not initializing rs232 line 0 (in use by kernel)`),
  so userland's console points at a line it cannot have: the kernel boots,
  mounts nothing visible and idles. The default entry puts everything on the
  kernel's console, which `cttyline=0` has already made the serial line.
* `rootdevname=c0d0p1` is MINIX's own name for the root partition, so the
  image has to be the first disk MINIX's `ahci` driver finds. Keep the
  loader's ESP off that controller — on `virtio-blk`, which MINIX does not
  claim — or the numbering shifts under it.

The `minix` command is still not exercised: it is for devicetree platforms,
which this packaging cannot build (see Known limits in
[packaging.md](packaging.md)). It is vendored unmodified.

Also verified: `EFIBOOT_FDT=yes EFIBOOT_MINIX=yes` builds clean on both
targets, as does `EFIBOOT_ACPI=no EFIBOOT_MULTIBOOT2=no`.
