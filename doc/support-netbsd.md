# Booting NetBSD with efiboot

This is the path the bootloader exists for, and it is upstream's, unmodified.
`boot [dev:][file] [args]` loads an ELF kernel with libsa's `loadfile()`,
assembles the boot information the kernel expects, leaves boot services and
enters it. Nothing in this tree changes that: the FreeBSD and Linux loaders
are reached by looking at the file first and falling through to here
([src/exec_hook.c](../src/exec_hook.c)), so with them built a NetBSD kernel
takes one `read()` of a header more than it used to, and nothing else.

See [README.md](../README.md) for the build and its options.

## What the kernel is handed

`sys/stand/efiboot/x86/efibootx86.c` assembles the `BTINFO_*` list the x86
kernel reads out of `bootinfo`: `CONSOLE` (what `consdev` selected),
`ROOTDEVICE` (`root`), `BOOTPATH`, `SYMTAB`, `FRAMEBUFFER` (the mode `gop`
selected), `MODULELIST` (what `load` asked for), `USERCONFCOMMANDS` (what
`userconf` asked for), `BOOTDISK`/`BOOTWEDGE` for the device booted from, and
`EFI`/`EFIMEMMAP` — the system table and the memory map captured with the key
`ExitBootServices()` was called with.

## Where a kernel can come from

| prefix | what it is |
| --- | --- |
| `fs0:`, `fs1:`, ... | the firmware's own file systems, i.e. the ESP |
| `hd0a:`, `hd1a:`, ... | block devices this loader partitions itself: GPT (including FreeBSD UFS and MINIX MFS types), MBR with a NetBSD disklabel, MBR with a FreeBSD slice, CD9660 |
| `net0:` | TFTP, through the firmware's `EFI_PXE_BASE_CODE` (see the networking section of [README.md](../README.md)) |
| `zfs:` | a ZFS pool (see [support-freebsd.md](support-freebsd.md)) |

`boot.cfg` on any of those is read by libsa's `bootcfg.c` exactly as upstream
reads it — `menu=`, `default=`, `timeout=`, `banner=`, `userconf=` — and the
countdown and menu come from `bootmenu.c`. The commands are the vendored
`boot.c` table: `boot`, `consdev`, `dev`, `devpath`, `efivar`, `fs`/`initrd`,
`gop`, `load`/`load_mods`/`unload`/`modules`, `ls`, `mem`, `memmap`, `menu`,
`quit`, `reboot`/`reset`, `rndseed`, `root`, `setup`, `userconf`, `version`,
`help`, plus `minix` and `multiboot2` when those are built
([support-minix.md](support-minix.md)).

## Verified

What was exercised here is the loader, not a NetBSD release: the kernel used
in every ESP and TFTP test in this tree is a 324 KB MINIX kernel from the
netminix tree, loaded through this path (`loadfile()`, ELF entry `0x400000`,
whose first instruction is a `hlt`), which is why the tests look for
`EIP=0x00400001`:

| test | result |
| --- | --- |
| bootx64, `boot fs0:netbsd` from the ESP | kernel handoff, `EIP=0x00400001` |
| bootx64, `boot net0:netbsd` over firmware TFTP | kernel handoff, `EIP=0x00400001` |
| bootx64, `boot hd1a:/netbsd` from a FAT file system in a bare `0xa5` slice | kernel handoff, `EIP=0x00400001` |
| bootia32, `boot fs0:netbsd` from the ESP | kernel handoff, `EIP=0x00400001` |
| bootia32, network | this distro's `OVMF32_CODE_4M.fd` has no network stack at all, so `net0:` fails there whatever the loader does |

So the handoff, the ESP, block and TFTP paths, `boot.cfg` and the menu are
covered; a full NetBSD kernel to multi-user is not, and neither are the
`BTINFO_*` items a running kernel would consume (the FreeBSD side has
[tests/fbsdstub/](../tests/fbsdstub) for exactly that kind of check, and
there is no NetBSD equivalent here). The same file system and partition code
does carry a real system to userland on the MINIX side, through the
`multiboot2` command — see [support-minix.md](support-minix.md).

## Known limits

* No NetBSD kernel was booted to userland in this tree, so `BTINFO_*` is
  taken on trust from upstream — it is the one part of the native path that
  this packaging never re-verified.
* `consdev` sets the kernel's console; the loader itself stays on the EFI
  console, so a serial loader console needs the firmware's own console
  redirection.
