# Licence

What covers what.

Two-clause BSD (`SPDX-License-Identifier: BSD-2-Clause`), in
[LICENCE](../LICENCE), for what was written here: the build
(`Makefile`, `mk/`), the sources in `src/` that are this packaging's own,
`tools/`, `tests/`, `doc/`, `patches/` and the README.

The vendored code keeps the licence it came with, which is why the original
paths and copyright headers are preserved rather than rewritten:

| | what | licence |
| --- | --- | --- |
| `sys/`, `common/` | NetBSD — the bootloader, libsa, libkern, libz glue, libprop/libppath/libutil | two- and three-clause BSD |
| `sys/external/bsd/gnu-efi/dist` | gnu-efi, with its own [LICENSE](../sys/external/bsd/gnu-efi/dist/LICENSE) | BSD-3-Clause (`inc/`, `lib/`), GPL-2.0-or-later OR BSD-3-Clause (`gnuefi/`) |
| `common/dist/zlib` | zlib | zlib licence |
| `sys/external/bsd/libfdt/dist` | libfdt | GPL-2.0-or-later OR BSD-2-Clause |
| `sys/external/bsd/compiler_rt/dist` | the compiler-rt builtins | dual MIT and University of Illinois |
| `freebsd/` | FreeBSD's ZFS reader, and its standalone Lua glue in `freebsd/stand/liblua` | two-clause BSD, except the OpenZFS files listed below, which are **CDDL** |
| `lua/` | Lua 5.4 (`EFIBOOT_LUA=yes` only) | MIT, as stated at the end of `lua/lua.h` |

Six files in `src/` are copies of NetBSD sources carrying local changes —
`conf.c`, `devopen.c`, `efiblock.c`, `efinet_pxe.c`, `ext2fs.c` and
`prompt.c` — and they keep the copyright notices they came with, above a
head comment saying which file each one is a copy of and why it is not
simply the vendored one. `src/exec_linux.c` was written here, but names the
sources it was written against, Limine (BSD-2-Clause) and the Linux boot
protocol documentation. Everything else under `src/` is this tree's own.

The CDDL part is the one worth singling out if you redistribute binaries. It
is the OpenZFS code the reader is made of, which is `freebsd/sys/cddl/boot/zfs`
and five files beside it:

```
freebsd/sys/cddl/boot/zfs/		(all of it)
freebsd/include/sys/list.h
freebsd/include/sys/list_impl.h
freebsd/include/sys/zfs_bootenv.h
freebsd/include/sys/zfs_bootenv_os.h
freebsd/stand/libsa/zfs/list.c
```

All of it is reached only through `EFIBOOT_SRCS.zfs` in
[mk/sources.mk](../mk/sources.mk), so `EFIBOOT_ZFS=yes` links it into the
`.efi` and `EFIBOOT_ZFS=no` leaves it out entirely — a default build has no
object of it at all.

Two vendored files are dual-licensed with the GPL rather than plain BSD:
`sys/sys/videoio.h` (GPL-2.0-or-later OR BSD-3-Clause) and
`sys/arch/amd64/include/xen/hypercalls.h` (GPL-2.0 OR MIT, when distributed
apart from Linux, as it is here). Neither is compiled by any configuration;
they are here because `tools/sync-from-netminix.sh` copies `sys/sys` and the
headers its tree needs rather than naming files one at a time.
