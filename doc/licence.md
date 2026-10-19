# Licence

What covers what.

Two-clause BSD, in [LICENCE](../LICENCE), for what was written here: the build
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
| `freebsd/` | FreeBSD's ZFS reader, and its standalone Lua glue in `freebsd/stand/liblua` | two-clause BSD, except `freebsd/sys/cddl`, which is **CDDL** |
| `lua/` | Lua 5.4 (`EFIBOOT_LUA=yes` only) | MIT, as stated at the end of `lua/lua.h` |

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
