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

## Supported systems

| system | knobs | what it boots | details |
| --- | --- | --- | --- |
| NetBSD | always built | ELF kernels through libsa's `loadfile()` — the path this bootloader is; 10.1 boots to a login prompt | [doc/support-netbsd.md](doc/support-netbsd.md) |
| MINIX | `EFIBOOT_MULTIBOOT2`, `EFIBOOT_MINIX` | multiboot2 kernels (what the x86 ones are) off MFS partitions, and the devicetree `minix` path | [doc/support-minix.md](doc/support-minix.md) |
| FreeBSD | `EFIBOOT_FREEBSD`, `EFIBOOT_ZFS` | amd64 kernels, 12 and newer, with modules, UFS slices and ZFS pools | [doc/support-freebsd.md](doc/support-freebsd.md) |
| Linux | `EFIBOOT_LINUX` | x86-64 `bzImage` with an initrd, from the ESP or an ext2/ext4 `/boot` | [doc/support-linux.md](doc/support-linux.md) |

A FreeBSD or Linux kernel boots with the ordinary `boot` command:
[src/exec_hook.c](src/exec_hook.c) looks at the file and picks the loader, so
`boot.cfg`, the menu and the countdown work the same whatever is being booted.
MINIX's multiboot2 kernels have their own command, as upstream has it.

## Options

| Variable | Default | Meaning |
| --- | --- | --- |
| `TARGET` | `bootx64` | `bootx64` or `bootia32` (see `mk/<target>.mk`) |
| `O` | `build/$(TARGET)` | object/output directory |
| `EFIBOOT_ACPI` | `yes` | ACPI boot support |
| `EFIBOOT_MULTIBOOT2` | `yes` | multiboot2 kernels (`exec_multiboot2.c`) |
| `EFIBOOT_FDT` | `no` | devicetree support (`efifdt.c`, `overlay.c`, libfdt) |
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

## Where boot.cfg comes from

Upstream works out one path and parses that: the root of the file system this
`.efi` was loaded from (`fs0:boot.cfg`), or `<default device>:boot.cfg` when
the firmware will not say which file system that was — a CD, a PXE boot, or
firmware that answers nothing useful. [src/bootcfg.c](src/bootcfg.c) keeps
that and looks in two more places, taking the first file that opens:

| | where | why |
| --- | --- | --- |
| 1 | next to the loader, e.g. `fs0:\EFI\BOOT\boot.cfg` | where an ESP carrying several loaders wants its configuration |
| 2 | the root of that file system, `fs0:boot.cfg` | what upstream looks at |
| 3 | `<default device>:boot.cfg` | the device the kernel is expected on — the first FFS, ISO9660 or RAID partition of the disk this `.efi` came from, which is where an ordinary installation keeps it, next to the kernel |

(1) is skipped when upstream's own fallback was taken, so a CD or PXE boot
behaves exactly as before — the `fs<N>:` mapping is the one thing (1) relies
on and the one thing that is unreliable there. Only one file is ever parsed;
a second would bring a second set of menu entries and its own timeout. When
the file came from somewhere other than upstream's path, the loader says so:

```
boot: config hd0a:boot.cfg
```

`version` still prints upstream's computed path as `Config path`, which is
the candidate, not necessarily the file that was read.

When there is no menu to show — no `boot.cfg` in any of them, or one with no
`menu=` entries — `ps-menu` runs instead of counting down to `netbsd` on a
device that may not have one. See below.

Besides upstream's keys, `boot.cfg` here understands `show-ps-menu={on|off}`
and `gpt-writeback={on|off}`.

## Commands this build adds

Four of its own, plus more in upstream's `version`. `boot.c`'s command table
is a vendored array that cannot be extended from outside, so
[src/prompt.c](src/prompt.c) is a copy of the vendored prompt with a second
table consulted first; `doc/support-netbsd.md` has the detail. An entry there
with a name upstream also has shadows it, which is how `version` is extended
rather than replaced.

| | what it does |
| --- | --- |
| `lspart` | the partitions this loader can boot from, one line each: device name, label, partition type, what was found installed there, and the GPT boot attributes (`bootme`, `bootonce`, `bootfailed` — the bits FreeBSD's `gptboot` selects on; see [support-freebsd.md](doc/support-freebsd.md#the-boot-attributes-as-gptboot-reads-them)). The device column is what `boot` takes, so a line is something that can be typed. ESPs are left out. |
| `ps-menu [seconds]` | the same partitions as a numbered menu, less the ones nothing here can boot. `RETURN` or the timeout (default 10 s) takes the entry marked `->` — chosen by the GPT boot attributes, by `gptboot`'s rule — a digit takes that one, any other key returns to the prompt. With exactly one candidate there is nothing to choose, so it is booted without a list. |
| `show-ps-menu [{on\|off}]` | whether `ps-menu` runs by itself when there is no menu to show. Default `on`; `off` restores upstream's countdown through `netbsd`, `netbsd.gz`, `onetbsd` and the rest. With no argument it says which it is. Also a `boot.cfg` key. |
| `gpt-writeback [{on\|off}]` | whether booting a `bootonce` partition writes the GPT back the way `gptboot` does. Default `on`; `off` leaves every disk untouched. The only thing here that writes to a disk — see [the write-back](doc/support-freebsd.md#the-write-back-which-is-what-makes-bootonce-mean-once). Also a `boot.cfg` key. |
| `version` (and `ver`) | upstream's output, then what this binary was built from and with — see below. |

What the five added lines of `version` say ([src/buildinfo.c](src/buildinfo.c)):

```
Base            : NetBSD efiboot 2.16
Options         : acpi multiboot2 freebsd linux zfs, timeout 5
File systems    : ffsv1 ffsv2 msdos cd9660 ext2 minixfs3 zfs
Compiler        : gcc 13.3.0
GPT write-back  : on
```

`Base` is upstream's own version number, read out of the vendored
`sys/stand/efiboot/version` at build time, which this tree's `Revision 1.0`
would otherwise hide. `Options` is the `EFIBOOT_*` knobs that are compiled in
(`none` when none of them are) with the built-in boot timeout; since every
one of them is a compile-time choice, two `bootx64.efi` files can differ in
which systems they boot with nothing else to tell them apart. `File systems`
mirrors `file_system[]` in [src/conf.c](src/conf.c) — `struct fs_ops` has no
name in it, so that list cannot be read off at run time and a file system
added there has to be added to `src/buildinfo.c` too. `GPT write-back` is
the odd one out, state rather than a build fact: it says whether this loader
will write to a disk, which `boot.cfg` or the prompt may have turned off
since it started.

The automatic run is silent when there is nothing to offer, so a netboot or a
machine with nothing recognisable on its disks behaves exactly as before, and
it returns if the menu is escaped, so the usual auto-boot still follows. What
each entry boots, and the arguments it cannot know — Linux normally wants a
`root=`, MINIX a `rootdevname=` — are in
[ps-menu](doc/support-netbsd.md#ps-menu).

## The one thing here that writes to a disk

`ps-menu` takes its default from the GPT boot attributes by FreeBSD
`gptboot`'s rule, and, like `gptboot`, it writes them back — which is the
only disk write anywhere in this tree. Without the write-back, `bootonce`
would mean "boot this until someone clears it":

| | when | what it writes |
| --- | --- | --- |
| 1 | about to boot an entry that has `bootonce` | clears its `bootme`, so a boot that never comes back leaves `bootonce` standing alone |
| 2 | a boot is starting | a partition with `bootonce` and neither `bootme` nor `bootfailed` was tried and did not come back: clear `bootonce`, set `bootfailed` |
| 3 | the kernel could not be loaded | `bootfailed` set, `bootonce` cleared, there and then |

After a boot that came up, exactly one partition has `bootonce` and not
`bootme` — which is how FreeBSD's `/etc/rc.d/gptboot` knows which one it was
booted from. A disk with none of these bits set, which is every ordinary
installation, is never written to at all.

```
> gpt-writeback off		# or gpt-writeback=off in boot.cfg
> gpt-writeback
gpt-writeback is off
```

turns it off: the attributes are still read and shown, nothing is written,
and `bootonce` keeps its old meaning.

[src/gptwrite.c](src/gptwrite.c) is deliberately narrow about it — only the
two blocks that have to change, in both GPTs; the table verified the way
`gptboot` verifies it (signature, revision, `hdr_lba_self`, entry size, both
CRCs) and left alone if it does not already check out, as is a read-only or
absent medium; the entry found by its own GUID rather than by index, with
its type GUID checked too. [The write-back](doc/support-freebsd.md#the-write-back-which-is-what-makes-bootonce-mean-once)
has the rest, including what happens if a write fails half way.

## Layout

```
LICENCE                  two-clause BSD, for what was written here
Makefile                 the build
mk/sources.mk            source lists (mirrors Makefile.efiboot and the libsa/
                         libkern/libz/libgnuefi object lists)
mk/bootx64.mk            per target config (mirrors bootx64/Makefile)
mk/bootia32.mk           per target config (mirrors bootia32/Makefile)
src/                     local sources that replace vendored ones
                         (networking: conf.c, efinet_pxe.c;
                          always: efiblock.c, ext2fs.c (fixed copies of
                          vendored files, see their head comments);
                          EFIBOOT_FREEBSD: exec_freebsd.c, ...;
                          EFIBOOT_LINUX: exec_linux.c, linux_tramp.S;
                          either: exec_hook.c, which picks the loader)
src/version              this build's version (1.0), which vers.c is made
                         from; see "How this differs" below
src/buildinfo.c          "version" with the build options added to it
src/gptwrite.c           writing the GPT boot attributes back (gptboot's
                         bootonce; the only disk writes in this tree)
src/bootcfg.c            where boot.cfg is looked for (see above)
src/lspart.c             the "lspart" and "ps-menu" commands (src/psmenu.c),
                         with src/prompt.c to reach them
src/include/             headers that shadow vendored ones (lib/libsa/net.h)
doc/                     what each bootable system needs (support-*.md)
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
`sys/conf/newvers_stand.sh`, from [src/version](src/version) rather than the
vendored `sys/stand/efiboot/version`: this build has its own number, starting
at 1.0, and records the upstream one it came from (2.16) in that file. So the
banner reads

```
>> NetBSD/amd64 EFI Boot (x64)
>> Revision 1.0 (<build date>)
```

and `sys/stand/efiboot/version` stays untouched as the record of what
upstream's number was at each re-vendor. The `machine`, `x86`, `amd64`, ... include links
that `bsd.klinks.mk` would create live in `build/<target>/include`.

Two deliberate differences:

* `-D__NetBSD__` is added. The NetBSD cross compiler predefines it, and the
  vendored sources use it to pick `<sys/stdint.h>` and `<sys/exec_elf.h>` over
  the host's `<stdint.h>`/`<elf.h>`. With it, `-nostdinc` is enough: every
  header comes from this tree, so no sysroot or host libc headers are involved.
* `-Werror` is off by default (see `WERROR` above).

Verified when this tree was packaged, in what was then the exact upstream
configuration — gnu-efi 3.0.14 and libsa's own IP stack, both since dropped:
same 308 objects as the netminix build, same six PE sections and (to within
gcc 12 vs 13 codegen) the same section sizes and the same 414 dynamic symbols,
and both `bootx64.efi` and `bootia32.efi` booting under OVMF in QEMU to the
`>` boot prompt. That comparison cannot be repeated as it stands now; the
object count and section list moved with the gnu-efi 4.0.4 update and with
networking going to the firmware. See those sections for what each one
verified.

## Networking: the firmware's job

The bootloader does not speak IP itself. DHCP and TFTP are left to the
firmware's `EFI_PXE_BASE_CODE` protocol, and libsa's IP stack is not built at
all: 14 libsa sources (`arp.c`, `bootp.c`, `ip.c`, `udp.c`, `net.c`,
`netif.c`, `nfs.c`, `rpc.c`, `tftp.c`, ...) and efiboot's `efinet.c`,
`dev_net.c` and `efipxe.c` are replaced by
[src/efinet_pxe.c](src/efinet_pxe.c) and [src/conf.c](src/conf.c), and
`-DSUPPORT_BOOTP -DSUPPORT_DHCP -DSUPPORT_TFTP` are gone with them.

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

Gone with it: NFS root (`nfs_mount`, bootparam, RPC), RARP, the libsa `netif`
layer, and — since nothing reachable needed them any more — the
`sys/{net,netinet,netinet6,altq}` headers themselves (see Re-syncing below). DHCP deliberately never sets `rootpath`, so `devopen()` always
lands on TFTP. `net0:` is still the device name and `boot.cfg` is unaffected.
There is no switch back — an image with libsa's stack means the vendored
`conf.c`, `dev_net.c`, `efinet.c` and `efipxe.c`, plus `LIBSA_SRCS.net` and
`-DSUPPORT_BOOTP -DSUPPORT_DHCP -DSUPPORT_TFTP`; the netminix tree builds that
configuration if you need it.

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
exercises `read`/`resid`. While both backends were still buildable, a libsa
image booted the same way behaved identically, which is how the two were
compared.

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

## Verified

All of bootx64, bootia32, `WERROR=yes` (both targets),
`EFIBOOT_FDT=yes EFIBOOT_MINIX=yes`, `EFIBOOT_ACPI=no EFIBOOT_MULTIBOOT2=no`
and each of `EFIBOOT_FREEBSD`/`EFIBOOT_ZFS`/`EFIBOOT_LINUX` turned off build
with one warning — the same `memmap set but not used` in `efiboot.c` that the
netminix build has. Under OVMF in QEMU:

| test | result |
| --- | --- |
| bootx64, `boot fs0:netbsd` from the ESP | kernel handoff, `EIP=0x00400001` |
| bootx64, `boot net0:netbsd` over firmware TFTP | kernel handoff, `EIP=0x00400001` |
| bootia32, `boot fs0:netbsd` from the ESP | kernel handoff, `EIP=0x00400001` |
| bootia32, network | this distro's `OVMF32_CODE_4M.fd` has no network stack at all, so `net0:` fails there whatever the loader does |
| bootx64, NetBSD 10.1_STABLE from its live image | FFS root off an MBR disklabel partition, to `login:` |
| bootx64, MINIX 3.4.0 from its live image | `multiboot2` with 12 modules off an MFS partition, to `login:` |
| bootx64, FreeBSD 12.1 and 15.1, the stub in all three variants, ZFS, Linux | see the per-system documents |

The per-system boots — NetBSD 10.1 and MINIX 3.4.0 to a login prompt, the
three `fbsdstub` variants, FreeBSD 12.1 off its own `0xa5` slice, 15.1 to multi-user off ZFS,
and Linux to an initramfs shell —
are described in [doc/](doc), and are re-run together after any change to the
shared handoff code.

## Re-syncing from netminix

```bash
make sync                                  # uses ../netminix/src
make sync NETMINIX_SRC=/path/to/src        # or NETMINIX_SRC / argv
```

`tools/sync-from-netminix.sh` copies the vendored subset again, preserving
paths. It copies whole library trees (libsa, libkern, libz, libgnuefi, gnu-efi,
libfdt) and whole header trees (`sys/sys`, `sys/ufs`, `sys/fs/{cd9660,msdosfs}`,
the x86 `sys/arch/{amd64,i386,x86}/include`, `common/include`), so flipping the
`EFIBOOT_*`/`SUPPORT_*` knobs does not need another trip to the full tree. If a
sync adds or removes source files, update `mk/sources.mk` to match.

`sys/stand/efiboot/version` comes along with it, so `git log -p` on that file
says which upstream versions this has been built from. When it moves, note
the new number in the `original version` line of [src/version](src/version)
and append an entry there for whatever the sync brought with it; the build's
own revision is the last entry of that file, not upstream's.

`sys/arch/xen/include` is not among them: its headers are reachable only from
kernel sources built with `XENPV`, nothing here is, and removing all 41 of
them leaves every object byte-identical. The `xen` entry is gone from the
`machine`-style include links the build makes, too.

`sys/{net,netinet,netinet6,altq}` are not copied at all. They used to be,
because `sys/stand/efiboot/efiboot.h` includes `<net.h>` and the vendored
`libsa/net.h` pulls in `<net/if_ether.h>`, `<netinet/in.h>`,
`<netinet/in_systm.h>` and `<lib/libsa/iodesc.h>` behind it — so every source
in the bootloader depended on four header trees for, as it turned out, six
names. [src/include/lib/libsa/net.h](src/include/lib/libsa/net.h) shadows that
header (`src/include` comes first in the include path) with just those names,
[src/globals.c](src/globals.c) replaces `libsa/globals.c`, which defined them
with `<netinet/in.h>` types, and `inet_addr.c` left the build with the IP
stack that called it. A port that brings libsa's networking back needs the 18
headers again; the list is in the sync script's history.

## Licence

Two-clause BSD, in [LICENCE](LICENCE), for what was written here: the build
(`Makefile`, `mk/`), the sources in `src/` that are this packaging's own,
`tools/`, `tests/`, `doc/`, `patches/` and this file.

The vendored code keeps the licence it came with, which is why the original
paths and copyright headers are preserved rather than rewritten:

| | what | licence |
| --- | --- | --- |
| `sys/`, `common/` | NetBSD — the bootloader, libsa, libkern, libz glue, libprop/libppath/libutil | two- and three-clause BSD |
| `sys/external/bsd/gnu-efi/dist` | gnu-efi, with its own [LICENSE](sys/external/bsd/gnu-efi/dist/LICENSE) | BSD-3-Clause (`inc/`, `lib/`), GPL-2.0-or-later OR BSD-3-Clause (`gnuefi/`) |
| `common/dist/zlib` | zlib | zlib licence |
| `sys/external/bsd/libfdt/dist` | libfdt | GPL-2.0-or-later OR BSD-2-Clause |
| `sys/external/bsd/compiler_rt/dist` | the compiler-rt builtins | dual MIT and University of Illinois |
| `freebsd/` | FreeBSD's ZFS reader | two-clause BSD, except `freebsd/sys/cddl`, which is **CDDL** |

Six files in `src/` are copies of NetBSD sources carrying local changes —
`conf.c`, `devopen.c`, `efiblock.c`, `efinet_pxe.c`, `ext2fs.c` and
`prompt.c` — and they keep the copyright notices they came with, above a
head comment saying which file each one is a copy of and why it is not
simply the vendored one. `src/exec_linux.c` was written here, but names the
sources it was written against, Limine (BSD-2-Clause) and the Linux boot
protocol documentation. Everything else under `src/` is this tree's own.

The CDDL part is the one worth singling out if you redistribute binaries:
building with `EFIBOOT_ZFS=yes` links `freebsd/sys/cddl/boot/zfs` into the
`.efi`, and `EFIBOOT_ZFS=no` leaves it out entirely.

## Known limits

* What each system does and does not support is in its own document under
  [doc/](doc) — FreeBSD is amd64 only, Linux x86-64 only, a pre-13 FreeBSD
  kernel overwrites low memory, and `src/efiblock.c` is a copy of a vendored
  file that a `make sync` can orphan.
* x86 only. The `bootaa64`, `bootarm` and `bootriscv64` sources are vendored,
  but there is no `mk/<target>.mk` for them and the aarch64/arm/riscv headers
  are not vendored — adding an arch means extending
  `tools/sync-from-netminix.sh` and writing one `mk/` fragment.
* The GPT write-back is the only code here that writes to a disk, and
  nothing else in this tree or in upstream's loader does. If that is not
  wanted at all, `gpt-writeback=off` in `boot.cfg` settles it for a given
  machine; there is no build-time knob for it.
* `sys/` and `common/` are a snapshot, not a submodule. Local fixes made here
  need to go back into netminix (and will be overwritten by `make sync`).
  Divergence lives in `src/` instead, with the Makefile leaving the vendored
  file out of the build: that is how the firmware networking replaces
  `conf.c`, `efinet.c`, `dev_net.c` and `efipxe.c` without touching `sys/`.
