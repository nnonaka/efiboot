# This loader and FreeBSD's loader.efi

Both are UEFI applications that find a kernel on a disk and start it, and
this tree borrows a good deal from FreeBSD — the ZFS reader, the FreeBSD
boot protocol, `gptboot`'s rule for the GPT boot attributes, the trick that
makes Lua build without floating point. So it is worth writing down what
they actually do differently.

Checked on 2026-10-19 against `/home/nao/work/freebsd/freebsd-src` at
`3720eae2ba39` (2026-10-03), which calls itself FreeBSD 15.1-STABLE, and
against this tree at revision 1.6. Both move; a line here that matters to
you is worth re-checking in the source named beside it.

## What loader.efi has and this does not

| | | where it lives in FreeBSD |
| --- | --- | --- |
| An environment of the loader's own | `currdev`, `interpret`, hooks, `include` — variables the loader itself runs on, beyond the kernel environment this tree also keeps ([support-freebsd.md](support-freebsd.md#the-kernel-environment)) | `stand/common/interp.c`, `stand/libsa/environment.c` |
| Bus enumeration for PNP | `pnpscan` over BIOS PnP, ISA and PCI — i386 only; `stand/efi/` defines no handlers, so neither loader can enumerate a bus on UEFI. `pnpautoload`/`pnpmatch` over devicetree buses are here ([support-freebsd.md](support-freebsd.md#pnpautoload)) | `stand/i386/libi386/`, `stand/common/pnp.c` |
| GELI | encrypted disks, with the passphrase prompt | `stand/libsa/geli/` |
| An IP stack of its own | NFS root, its own TFTP and PXE client, `netserver` | `stand/libsa/{net,nfs,tftp,udp,arp}.c` |
| Forth | ficl, the original loader language, still the default on older branches | `stand/ficl/`, `stand/common/interp_forth.c` |
| A much larger Lua | `config.lua`, `password.lua`, hooks, boot-environment menus, the brand and logo drawers | `stand/lua/` |
| Graphics | PNG logo through pnglite, teken terminal emulation, `loadfont`, `vbe`/`uga` modes | `stand/common/gfx_fb.c`, `stand/efi/loader/framebuffer.c` |
| The `nvstore` commands, and BE menus in Lua | the pool's whole bootenv nvlist as an editable store. Boot environments themselves — listing, `bootfs`, taking a `bootonce` and writing the label back, `reloadbe` — are here ([support-freebsd.md](support-freebsd.md#bootonce-means-once)) | `stand/common/nvstore.c`, `stand/lua/` |
| Chainloading | `chain` — load and start another `.efi` | `stand/efi/loader/main.c` |
| More commands | `nvstore`, `lsefi`, `map-vdisk`, `install`, `more`, `read`, `sysinfo` | `stand/common/`, `stand/efi/loader/` |
| Xen | multiboot2 for dom0 | `stand/efi/loader/arch/amd64/multiboot2.c` |
| Signature checking | veriexec, when built with `LOADER_VERIEXEC` | `stand/libsa/verify_file.c` |
| Six architectures | amd64, i386, arm, arm64, riscv, powerpc | `stand/efi/loader/arch/` |

The environment is the one that shapes everything else: FreeBSD's loader is
a program for assembling a kernel environment and then jumping to a kernel,
and its Lua exists largely to set variables in it. This tree now keeps a
FreeBSD kernel environment of its own, with `set`/`unset`/`show`, but it is
exactly that — tunables for a FreeBSD kernel, not a store the loader itself
runs on, and nothing else in here reads it. That is why this tree's Lua has
`loader.command()` and no `loader.getenv()` — see
[support-lua.md](support-lua.md).

## What this has and loader.efi does not

| | |
| --- | --- |
| NetBSD and MINIX | the reason it exists. MINIX through multiboot2 |
| Linux | `bzImage` and an initrd. FreeBSD's `stand/` has no Linux boot protocol at all — `stand/kboot` is the opposite arrangement, FreeBSD started *by* Linux through kexec |
| ext4 with extents | `stand/libsa/ext2fs.c` has no extent code (grep for "extent": nothing), and `stand/efi/loader/Makefile` has `LOADER_EXT2FS_SUPPORT?=no`, so their EFI loader does not read ext2 at all unless asked. Here ext2/ext3/ext4 are always built and extents are read — see [support-linux.md](support-linux.md) |
| MINIX MFS, NetBSD disklabels, RAIDframe volumes | — |
| `lspart` and `ps-menu` | a menu built by probing what is installed on each partition, rather than a list of configured entries — see [support-netbsd.md](support-netbsd.md#lspart) |
| The GPT boot attributes, in the loader | below |
| Two configuration files | `efiboot.cfg` for the loader, `boot.cfg` for NetBSD, read only when that is what the machine boots — see [commands.md](commands.md#two-configuration-files) |

## The boot attributes are in a different program

FreeBSD's `bootme`/`bootonce`/`bootfailed` protocol lives in
`stand/libsa/gpt.c`, and exactly two programs link it: `stand/i386/gptboot`
for BIOS and `stand/efi/gptboot` for UEFI. The second is a separate,
small ESP program — its manual page calls it "GPT bootcode for UFS on UEFI
computers" — which picks a partition by those bits and then loads *that*
partition's `loader.efi`. `loader.efi` itself never reads them.

So on FreeBSD the chain is

```
firmware -> gptboot.efi -> picks a partition -> loader.efi -> kernel
```

and here the same rule, write-back included, is inside the one loader, and
feeds a menu rather than a silent choice:

```
firmware -> bootx64.efi -> menu, default by the same rule -> kernel
```

Both halves of the protocol are implemented — see
[the write-back](support-freebsd.md#the-write-back-which-is-what-makes-bootonce-mean-once).
The difference in shape follows from the difference in job: `gptboot.efi`
has one partition to choose and no user, this has several systems to offer
and a prompt.

## What is shared

ZFS reading is FreeBSD's code, vendored (`freebsd/`); so is the standalone
Lua configuration that makes an interpreter fit in a bootloader
(`freebsd/stand/liblua`). The FreeBSD boot protocol itself — the staging
area, the module metadata, the trampoline for a kernel that is not
relocatable — is a reimplementation of what `loader.efi` does, written
against its source ([support-freebsd.md](support-freebsd.md)). UFS/FFS,
FAT, ISO9660, GPT and MBR are read by both, as are ACPI and SMBIOS on the
way to the kernel.

## Size

| | |
| --- | --- |
| FreeBSD 12.1's `BOOTX64.EFI` | 393,216 bytes, read out of the memstick image's ESP directory |
| this tree, default | 360,271 |
| this tree, `EFIBOOT_LUA=yes` | 548,184 |

Close enough to call it a wash: the 12.1 image ships a Forth interpreter,
this one ships a partition prober and three more kernel formats.
