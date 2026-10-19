# Building efiboot

The build, its knobs and where the pieces live. [README.md](../README.md) is
the short version.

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
| `EFIBOOT_FDT` | `no` | devicetree support (`efifdt.c`, `overlay.c`, libfdt); with `EFIBOOT_FREEBSD` it also brings `pnpautoload` |
| `EFIBOOT_FREEBSD` | `yes` (bootx64) | boot FreeBSD/amd64 kernels as well; `no` on bootia32 |
| `EFIBOOT_ZFS` | `yes` (bootx64) | read ZFS pools (`zfs:pool/dataset:/path`); `no` on bootia32 |
| `EFIBOOT_LINUX` | `yes` (bootx64) | boot Linux/x86-64 kernels as well; `no` on bootia32 |
| `EFIBOOT_MINIX` | `no` | MINIX kernels (`exec_minix.c`); requires `EFIBOOT_FDT=yes` |
| `EFIBOOT_LUA` | `no` | a Lua interpreter at the prompt (`lua`), +188 KB — see [support-lua.md](support-lua.md) |
| `EFIBOOT_TIMEOUT` | `5` | boot menu countdown |
| `EFIBOOT_DEBUG` | `no` | `-DEFIBOOT_DEBUG` |
| `WERROR` | `no` | `-Werror` (the NetBSD build has it on; off here so a newer host compiler's new warnings don't break the build) |
| `V` | — | `V=1` echoes command lines |
| `CC`/`LD`/`AR`/`OBJCOPY`/`OBJDUMP`, `CROSS_COMPILE` | host tools | toolchain |
| `GNU_EFI_REPO` | GitHub URL | where `make update-gnu-efi` fetches from |

`make help` prints the current configuration.

### Changing a knob in a directory that was already built

It cleans itself. make cannot see that a `-D` changed, so a second build
with different options in the same directory used to mix objects compiled
both ways — the link would fail on a symbol whose source is no longer in
the list (`EFIBOOT_FDT=yes` and back was the way to see it), or worse,
succeed with a stale object in it. The options are now recorded in
`$(O)/.config` and compared while the makefile is read, before any rule
runs:

```
$ make EFIBOOT_FDT=yes
  CONFIG  options changed, cleaning build/bootx64
          was: TARGET=bootx64 ACPI=yes ... FDT=no ...
          now: TARGET=bootx64 ACPI=yes ... FDT=yes ...
```

With the options unchanged, nothing is cleaned and the build is as
incremental as ever. `make config` prints what is recorded against what is
current, and `make reconfig` does the comparison on its own. Separate `O=`
directories keep their own record, so building several configurations side
by side still works. The defaults for `bootx64` are the
same ones `sys/stand/efiboot/bootx64/Makefile` uses in the netminix build:
ACPI + multiboot2, no FDT.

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
src/include/lua/         shims that let unmodified Lua compile against libsa
src/lua_efiboot.c        the "lua" command and the loader table it offers
doc/                     everything the README does not say: build.md,
                         commands.md, packaging.md, licence.md and one
                         support-<system>.md per bootable system
tests/fbsdstub/          a FreeBSD-like kernel that checks the handoff
tests/ufs2get.py         reads one file out of a UFS2 image, to get a kernel
                         out of a FreeBSD memstick without mounting it
tools/sync-from-netminix.sh   re-vendor from a netminix/NetBSD source tree
tools/update-gnu-efi.sh  re-vendor gnu-efi from upstream + apply patches/
tools/update-freebsd-zfs.sh   re-vendor FreeBSD's ZFS reader
tools/update-lua.sh      re-vendor Lua and FreeBSD's glue for it
lua/                     upstream Lua 5.4, vendored unmodified
                         (EFIBOOT_LUA=yes)
boot/lua/                the menu scripts, loader.lua and menu.lua, which
                         "make esp" installs when Lua is built in
freebsd/                 that reader, vendored unmodified
src/zfs/                 the glue: disk reads, a device and a file system
patches/gnu-efi/         the local changes to gnu-efi
compat/                  the three sysroot headers gnu-efi expects
                         (stdint.h, stddef.h, stdarg.h)
sys/stand/efiboot/       the bootloader (all arches, including the upstream
                         Makefiles, kept for reference — they are not used)
sys/{lib,external,arch,sys,...}, common/   the vendored dependencies
build/<target>/          objects, archives, vers.c, the .efi, the ESP,
                         and .config: the options it was built with,
                         and .config: the options it was built with
```
