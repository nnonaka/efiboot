# efiboot — standalone build of the NetBSD/MINIX EFI bootloader

`sys/stand/efiboot` from the netminix tree, packaged as a self contained
application: a plain GNU `make` build with a host toolchain. No `build.sh`,
no `nbmake`, no `TOOLDIR`, no `DESTDIR`, no `bsd.*.mk`.

```bash
make                     # -> build/bootx64/bootx64.efi
make qemu                # boot it under OVMF
make esp ESP=/mnt/esp    # -> $ESP/EFI/BOOT/BOOTX64.EFI
```

## What it can boot

| system | what it boots | |
| --- | --- | --- |
| NetBSD | ELF kernels through libsa's `loadfile()` — upstream's own path | [doc/support-netbsd.md](doc/support-netbsd.md) |
| FreeBSD | amd64 kernels, 12 and newer, with their modules, off UFS slices, GPT partitions or ZFS pools | [doc/support-freebsd.md](doc/support-freebsd.md) |
| Linux | x86-64 `bzImage` with an initrd, off the ESP or an ext2/ext3/ext4 `/boot` | [doc/support-linux.md](doc/support-linux.md) |
| MINIX | multiboot2 kernels off MFS partitions, and the devicetree `minix` path | [doc/support-minix.md](doc/support-minix.md) |

A FreeBSD or Linux kernel boots with the ordinary `boot` command — the file
is looked at and the right loader picked — so `boot.cfg`, the menu and the
countdown work the same whatever is being booted. MINIX's multiboot2 kernels
have their own command, as upstream has it.

It reads FFS v1/v2, ext2/ext3/ext4 (including extents), FAT, ISO9660, MINIX
MFS and ZFS, from GPT partitions, NetBSD disklabels, FreeBSD `0xa5` slices,
CDs, RAID 1 volumes and the firmware's own file systems. DHCP and TFTP are
left to the firmware, so `boot net0:netbsd` works with no IP stack in here.

## What it adds to the prompt

```
> lspart
device label            type            ostype   attrs
hd1d   "FreeBSD11"      freebsd-ufs     FreeBSD  -
hd1e   "FreeBSD12"      freebsd-ufs     FreeBSD  bootme
```

| | |
| --- | --- |
| `lspart` | the partitions this loader can boot from: device name, label, partition type, the system found on it, and the GPT boot attributes |
| `ps-menu [seconds]` | the same as a numbered menu, with the default taken from those attributes by FreeBSD `gptboot`'s rule. It also runs by itself when there is no menu to show, instead of counting down to `netbsd` on a disk that may not have one |
| `show-ps-menu`, `gpt-writeback` | `{on\|off}`, and `efiboot.cfg` keys. The second decides whether booting a `bootonce` partition writes the GPT back — the only disk write in this tree |
| `lszfs`, `bootenv`, `reloadbe`, `nvstore` | ZFS pools and datasets, and the boot environments under `<pool>/ROOT` — `bootfs` is the default, a `bootonce` is taken when it boots, and a pool shows up in `ps-menu` |
| `set`, `unset`, `show` | the FreeBSD kernel environment — what `loader.conf` sets, readable and changeable before the boot |
| `version` | upstream's, plus what this binary was built from and with |
| `lua` | a Lua interpreter, as FreeBSD's loader has one — off by default, `make EFIBOOT_LUA=yes`. With it, a `/boot/lua/loader.lua` draws the menu and a `config.lua` reads `/boot/loader.conf`, the way FreeBSD's do |

Every knob that decides what a `bootx64.efi` can do is a compile-time one,
so `version` says which ones this binary has, under the banner it boots
with:

```
>> NetBSD/amd64 EFI Boot (x64)
>> Revision 2.0 (Mon Oct 19 13:24:55 UTC 2026)

> version
Version         : 2.0 (Mon Oct 19 13:24:55 UTC 2026) (11.0)
EFI             : 2.70
Firmware        : Ubuntu distribution of EDK II (rev 0x10000)
Config path     : fs0:boot.cfg
...
Base            : NetBSD efiboot 2.16
Options         : acpi multiboot2 freebsd linux zfs, timeout 5
File systems    : ffsv1 ffsv2 msdos cd9660 ext2 minixfs3 zfs
Compiler        : gcc 13.3.0
show-ps-menu    : on
gpt-writeback   : on
```

The `...` is upstream's own middle — OS indications, ACPI, SMBIOS, GOP —
which depends on the firmware rather than on this build. `Revision 2.0` is
this build's version, from [src/version](src/version), and `Base` is the
upstream revision it was built from; the two numbers are separate because
what this tree is — the local sources, the systems it boots — has its own
history. The last two lines are state rather than build facts: `boot.cfg` or
the prompt may have turned either off.

## Configuration, in two files

`efiboot.cfg` is this loader's own, and is always read:

```
# efiboot.cfg -- one setting per line, # to end of line is a comment
consdev=com0,115200	# the loader's console
timeout=10		# its countdown
show-ps-menu=on		# offer the disks when there is no menu to show
gpt-writeback=on	# write bootonce back, as FreeBSD's gptboot does
lua=fs0:\boot\lua\loader.lua
```

Comments may follow a value, as above. `lua=` needs `EFIBOOT_LUA=yes`; a
build without it says so rather than calling the line a mistake.

`boot.cfg` is NetBSD's — `menu=`, `default=`, `banner=`, `load=`,
`userconf=` — and is read after it, but only when NetBSD or MINIX is what
the machine boots, since nothing in it is about FreeBSD or Linux:

```
boot: config fs0:efiboot.cfg
boot: FreeBSD on hd0b; boot.cfg is NetBSD's and is not read
```

A machine where nothing recognisable is found, or that netbooted, still
reads `boot.cfg` as it always did. Both files are looked for in three
places rather than upstream's one: next to the loader, at the root of its
file system, and on the device the kernel is expected on.
[doc/commands.md](doc/commands.md) has all of this in full, including what
happens to a `boot.cfg` that still carries one of this loader's own keys.

## Where the details are

| | |
| --- | --- |
| [doc/build.md](doc/build.md) | building it, every `make` knob, and what is in which directory |
| [doc/commands.md](doc/commands.md) | `boot.cfg` lookup, the added commands, the GPT write-back |
| [doc/support-netbsd.md](doc/support-netbsd.md) | NetBSD, and `lspart`/`ps-menu` in detail |
| [doc/support-freebsd.md](doc/support-freebsd.md) | FreeBSD, pre-13 kernels, ZFS, the boot attributes |
| [doc/support-linux.md](doc/support-linux.md) | Linux, initrds, ext4 |
| [doc/support-minix.md](doc/support-minix.md) | MINIX and multiboot2 |
| [doc/support-lua.md](doc/support-lua.md) | the Lua interpreter and what scripts can call |
| [doc/compare-freebsd-loader.md](doc/compare-freebsd-loader.md) | what this does differently from FreeBSD's `loader.efi`, which it borrows a good deal from |
| [doc/packaging.md](doc/packaging.md) | how this differs from the in-tree build, the vendored code, re-syncing, what has been verified, and the limits |
| [doc/licence.md](doc/licence.md) | what covers what |

Requirements: gcc (or clang) and binutils for x86, GNU make; QEMU and OVMF
for `make qemu`. `make help` prints the current configuration.

## Licence

Two-clause BSD (`SPDX-License-Identifier: BSD-2-Clause`) for what was written
here — [LICENCE](LICENCE), which is the licence and nothing else so that it is
recognised as such. The vendored
code keeps the licence it came with, which is why the original paths and
copyright headers are preserved; [doc/licence.md](doc/licence.md) lists
them, including the CDDL part — FreeBSD's ZFS reader, which is `freebsd/sys/cddl`
and a handful of files beside it, linked in only when `EFIBOOT_ZFS=yes`.

## Where it comes from

* the bootloader and the NetBSD libraries come from a netminix source tree,
  synced 2026-10-18 at efiboot revision 2.16 (`version,v 1.33.2.1`),
  byte-identical to it. Nothing under `sys/` or `common/` is edited —
  divergence lives in `src/`, and `make sync` re-vendors from a tree given
  on the command line or in `$NETMINIX_SRC`.
* gnu-efi comes from upstream ([ncroxon/gnu-efi]) at 4.0.4, not from netminix
  (which still carries 3.0.14). `make update-gnu-efi` updates it; the local
  changes are in [patches/gnu-efi/](patches/gnu-efi).

[ncroxon/gnu-efi]: https://github.com/ncroxon/gnu-efi
