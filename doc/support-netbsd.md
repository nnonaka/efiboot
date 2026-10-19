# Booting NetBSD with efiboot

This is the path the bootloader exists for, and it is upstream's, unmodified.
`boot [dev:][file] [args]` loads an ELF kernel with libsa's `loadfile()`,
assembles the boot information the kernel expects, leaves boot services and
enters it. Nothing in this tree changes that: the FreeBSD and Linux loaders
are reached by looking at the file first and falling through to here
([src/exec_hook.c](../src/exec_hook.c)), so with them built a NetBSD kernel
takes one `read()` of a header more than it used to, and nothing else.

See [build.md](build.md) for the build and its options.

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
| `net0:` | TFTP, through the firmware's `EFI_PXE_BASE_CODE` (see [packaging.md](packaging.md#networking-the-firmwares-job)) |
| `zfs:` | a ZFS pool (see [support-freebsd.md](support-freebsd.md)) |

## Configuration: boot.cfg is still yours

A NetBSD or MINIX machine reads `boot.cfg` exactly as it always has. It is
parsed by libsa's `bootcfg.c` just as upstream parses it — `menu=`,
`default=`, `timeout=`, `banner=`, `userconf=`, `load=` — and the countdown
and menu come from `bootmenu.c`. Two things differ.

**It is read second.** `efiboot.cfg` comes first and holds what belongs to
the loader rather than to NetBSD, so that a machine booting FreeBSD or Linux
has somewhere to put its settings:

`efiboot.cfg`:

```
consdev=com0,115200
timeout=10
show-ps-menu=on
gpt-writeback=on
```

`boot.cfg`, unchanged from what NetBSD has always wanted there:

```
menu=NetBSD:boot netbsd
menu=Single user:boot netbsd -s
menu=Drop to prompt:prompt
default=1
timeout=5
```

Both files are optional, and a NetBSD installation that has only `boot.cfg`
behaves as it did before the two were separated: `boot.cfg`'s own `timeout=`
wins over `efiboot.cfg`'s, being the more specific, and its `menu=` entries
are the menu. The loader says which files it read:

```
boot: config fs0:efiboot.cfg
boot: config hd0a:boot.cfg
```

`show-ps-menu`, `gpt-writeback` and `lua` used to be `boot.cfg` keys here. A
`boot.cfg` that still has one keeps working and says where it belongs now.
`consdev` is worth moving: in `boot.cfg` it is inert — upstream only reads
that value in the i386 biosboot — while in `efiboot.cfg` it selects the
console.

**Where either is looked for.** Next to the loader first, then the root of
the loader's file system (upstream's only candidate), then the device the
kernel is expected on, which is where an installation keeps `boot.cfg`. See
[where the configuration comes from](commands.md#where-the-configuration-comes-from).

## The commands

The commands are the vendored
`boot.c` table: `boot`, `consdev`, `dev`, `devpath`, `efivar`, `fs`/`initrd`,
`gop`, `load`/`load_mods`/`unload`/`modules`, `ls`, `mem`, `memmap`, `menu`,
`quit`, `reboot`/`reset`, `rndseed`, `root`, `setup`, `userconf`, `version`,
`help`, plus `minix` and `multiboot2` when those are built
([support-minix.md](support-minix.md)), and `lspart` and `ps-menu`, which
this packaging adds.

## lspart

What can be booted from, and what is on it:

```
> lspart
device label            type            ostype   attrs
hd1b   -                linux-data      -        -
hd1d   "FreeBSD11"      freebsd-ufs     FreeBSD  -
hd1e   "FreeBSD12"      freebsd-ufs     FreeBSD  -
hd1f   "FreeBSD13"      freebsd-ufs     FreeBSD  -
```

That is a real multi-boot disk: one GPT with an ESP, an Ubuntu root, three
FreeBSD installations and two swap partitions. Three things in it are worth
pointing at:

* the ESP is not listed, as described below;
* the swap partitions are not listed either, and for a different reason —
  `efiblock.c` only enumerates GPT types it has a file system for, so they
  never become devices at all. The letters skip accordingly (`hd1c` and
  `hd1g` are missing);
* `hd1b` is an ext4 root that this loader will not read: its superblock has
  the `recover` flag, i.e. a journal that was never replayed, and a read-only
  loader that replayed nothing would be reading stale metadata. `ls hd1b:/`
  says `Unknown error: code 19` (`ENODEV`) and the ostype is honestly `-`.
  The same disk's `hd1d` lists fine, and `boot hd1e:/boot/kernel/kernel -h`
  brings up FreeBSD 12.0-RELEASE-p7.

* **device** — the name `boot` takes, so every line is something that can be
  typed at the prompt.
* **label** — the GPT partition name, or the pack name from a BSD disklabel.
* **type** — what the partitioning says: a short name for the GPT type GUID
  (the GUID itself when it is not one this loader knows), the file system
  type of a disklabel partition, or `ISO9660`.
* **ostype** — what was found on it: `/netbsd`, `/boot/kernel/kernel`,
  `/boot/minix_default/kernel`, `/bsd`, or a Linux kernel or GRUB
  configuration. These are fixed names — a reader
  in libsa can list a directory to the console but cannot hand the names
  back, so a `/boot` with only a versioned `vmlinuz-6.18.52-virt` in it says
  `-`, which is the honest answer.
* **attrs** — the GPT boot attributes `bootme`, `bootonce` and `bootfailed`,
  which is how a FreeBSD installation says which partition to boot and what
  `ps-menu` takes its default from; `-` for a disklabel or CD9660 partition,
  which has nowhere to keep them. See
  [support-freebsd.md](support-freebsd.md#the-boot-attributes-as-gptboot-reads-them).
  None are set on this disk, which is the usual case.

The partitions listed are the ones the loader enumerated, which are exactly
the ones `boot` can reach, less the EFI system partitions: an ESP holds
loaders, not a system to boot, and the one this loader came from is reached
as `fs0:` anyway. A partition whose file system none of the readers
understands still appears, with `-` for its ostype.

## ps-menu

The same list, numbered, as something to choose from:

```
> ps-menu
    1. hd1d   "FreeBSD11"      FreeBSD  -
    2. hd1e   "FreeBSD12"      FreeBSD  bootme
->  3. hd1f   "FreeBSD13"      FreeBSD  bootme bootonce
choose 1-3, RETURN for 3, anything else for the prompt: 10 seconds. 9 seconds. ...
ps-menu: boot hd1f:/boot/kernel/kernel
```

A digit takes that entry, RETURN or the timeout takes the one marked `->`,
and any other key leaves the menu for the prompt. The timeout is 10 seconds,
or `ps-menu <seconds>`. Entries whose ostype is `-` are left out — a menu
entry has to know what to boot — and so is OpenBSD, which `lspart`
recognises but this loader cannot boot. With exactly one entry there is
nothing to choose, so no list is printed and it is booted straight away:

```
> ps-menu
ps-menu: hd1a (NetBSD)
ps-menu: boot hd1a:/netbsd
```

With `EFIBOOT_LUA=yes` and a `/boot/lua/loader.lua` installed, that script
is the menu instead — see
[support-lua.md](support-lua.md#a-menu-the-way-freebsds-loaderlua-is-one).
It offers the same partitions and boots them the same way; what differs is
that it can be edited.

### Which entry is the default

The last column is the GPT boot attributes, and they decide the default by
the rule FreeBSD's `gptboot` uses (`stand/libsa/gpt.c`, `gptread()`):

| | the default is |
| --- | --- |
| 1 | the first entry with both `bootme` and `bootonce` |
| 2 | failing that, the first with `bootme` and not `bootonce` |
| 3 | failing that, the first entry |

so a disk that says nothing behaves as before, and one where a FreeBSD
installation set `bootme` is offered what it asked for.
[doc/support-freebsd.md](support-freebsd.md#the-boot-attributes-as-gptboot-reads-them)
has the bits and the commands that set them.

Booting an entry that has `bootonce` writes the GPT back, as `gptboot` does,
which is what keeps it from being offered for ever —
[the write-back](support-freebsd.md#the-write-back-which-is-what-makes-bootonce-mean-once)
has the three steps, and `gpt-writeback off` turns them off.

Two deliberate differences from `gptboot`, which has to pick one partition
rather than show a list:

* the entries stay in device order and nothing is hidden, so the numbering
  does not move between boots and the other systems on the disk are still
  offered; only the default moves. `bootfailed` by itself neither promotes
  nor demotes an entry — `gptboot`'s own fallback does not look at it
  either;
* the writes happen when a boot is actually starting rather than when the
  table is read, so showing the menu and leaving it for the prompt changes
  nothing on disk.

What each entry boots:

| ostype | what runs |
| --- | --- |
| NetBSD | `/netbsd`, or `/onetbsd` |
| FreeBSD | `/boot/kernel/kernel`, which brings its own `/boot/loader.conf` and modules with it |
| MINIX | `/boot/minix_default/kernel` through `multiboot2`, with the modules beside it loaded first |
| Linux | the newest `/boot/vmlinuz*` (or `/vmlinuz`), with a matching initrd beside it if there is one |

Names with a `*` are resolved with `dir_foreach()`, the sorted,
`fnmatch`-filtered directory scan `load_mods` uses, so a versioned kernel is
found and the newest is taken.

What it cannot know is the arguments a particular installation wants: Linux
normally needs a `root=` and MINIX a `rootdevname=`, which only that system's
own configuration has. ps-menu is for getting going; `boot` with arguments is
for when it needs them.

### With no menu to show, this is what runs

When there is no menu — no `boot.cfg` in any of the three places above, or
one that defines no `menu=` entries — upstream counts down to `netbsd` on the
default device, which on a machine with something else installed is a
countdown to `open netbsd: Invalid argument`. ps-menu runs instead, offering
what is actually on the disks. It is quiet when there is nothing to offer — a
machine that boots off the network, or whose disks hold nothing this loader
recognises, behaves exactly as before — and escaping the menu returns to that
same auto-boot. A `boot.cfg` with `menu=` entries keeps its own menu, as
always.

To turn it off:

```
show-ps-menu=off		in efiboot.cfg
show-ps-menu off		at the prompt
show-ps-menu			says which it is
```

The default is `on`. `off` restores upstream's countdown through `netbsd`,
`netbsd.gz`, `onetbsd` and the rest. It is an `efiboot.cfg` setting because
it is about this loader, not about a NetBSD boot;
[src/bootcfg.c](../src/bootcfg.c) parses that file itself, with a
`key=value` parser of its own rather than `perform_bootcfg()`, which resets
the menu state every time it is called.

The commands live in [src/lspart.c](../src/lspart.c) and
[src/psmenu.c](../src/psmenu.c). `boot.c`'s command
table is a vendored array that cannot be extended from outside, and
`docommand()` calls it from the same file as the prompt, so
[src/prompt.c](../src/prompt.c) is a copy of the vendored prompt with a
second table consulted first; `help` lists both. A local entry whose name
upstream also has shadows the vendored one, which is how
[src/buildinfo.c](../src/buildinfo.c) adds the build options to `version`
instead of replacing the command — see the README.

## Verified

NetBSD 10.1_STABLE boots to a login prompt, from the live image that
`distrib/amd64/liveimage` builds (`NetBSD-10.1_STABLE-amd64-live.img`: an MBR
disk, type `0xa9`, with a NetBSD disklabel and an FFS root). Nothing had to
change for it — this is the path the loader was written for — and it is the
one test that exercises the `BTINFO_*` handover against a kernel that reads
it:

```
> dev
hd0 (504 MB): PciRoot(0)/Pci(0x3,0x0)
hd1 (1907 MB): PciRoot(0)/Pci(0x1F,0x2)/Sata(0x0,0xFFFF,0x0)
  hd1a (1906 MB): 4.2BSD
> consdev com0
kernel console: com0, addr 0x3f8, speed 9600
> boot hd1a:/netbsd
[   1.0000000] NetBSD 10.1_STABLE (GENERIC) #0
[   1.0000000] total memory = 2041 MB
[   1.0000040] efi: systbl at pa 7f5ec018
[   2.6793160] boot device: wd0
[   2.6793160] root on wd0a dumps on wd0b
[   2.6793160] root file system type: ffs
Starting root file system check:
/dev/rwd0a: file system is clean; not checking
...
NetBSD/amd64 (netbsd) (constty)
login:
```

Three of those lines are the handover being read back: `efi: systbl at pa
7f5ec018` is `BTINFO_EFI`, `boot device: wd0` / `root on wd0a` is
`BTINFO_BOOTDISK`/`BOOTWEDGE` naming the MBR partition and disklabel
partition the kernel was loaded from, and the whole log arriving on COM1 is
`BTINFO_CONSOLE` from `consdev com0` (the prompt says `constty`). The image
is attached as the only ATA disk, with the loader's own ESP on `virtio-blk`,
which is why the kernel calls them `wd0` and `ld0`.

The other tests here exercise the loader rather than a release: the kernel
in every ESP and TFTP test in this tree is a 324 KB MINIX kernel from the
netminix tree, loaded through this same path (`loadfile()`, ELF entry
`0x400000`, whose first instruction is a `hlt`), which is why they look for
`EIP=0x00400001`:

| test | result |
| --- | --- |
| bootx64, `boot fs0:netbsd` from the ESP | kernel handoff, `EIP=0x00400001` |
| bootx64, `boot net0:netbsd` over firmware TFTP | kernel handoff, `EIP=0x00400001` |
| bootx64, `boot hd1a:/netbsd` from a FAT file system in a bare `0xa5` slice | kernel handoff, `EIP=0x00400001` |
| bootia32, `boot fs0:netbsd` from the ESP | kernel handoff, `EIP=0x00400001` |
| bootia32, network | this distro's `OVMF32_CODE_4M.fd` has no network stack at all, so `net0:` fails there whatever the loader does |

So the ESP, block and TFTP paths, `boot.cfg` and the menu are covered by
those, and the release boot above covers the rest: a real kernel, its FFS
root off an MBR disklabel partition, and the `BTINFO_*` items a running
kernel consumes. MINIX reaches userland through the same file system and
partition code by the `multiboot2` command — see
[support-minix.md](support-minix.md).

## Known limits

* `consdev` sets the kernel's console; the loader itself stays on the EFI
  console, so a serial loader console needs the firmware's own console
  redirection.
* What the release boot covers is one machine's worth of `BTINFO_*`: a UEFI
  QEMU guest with an ATA disk. `BTINFO_MODULELIST` (the `load` command),
  `BTINFO_USERCONFCOMMANDS` (`userconf`) and `BTINFO_ROOTDEVICE` (`root`)
  were not used by it, so those remain as upstream left them.
