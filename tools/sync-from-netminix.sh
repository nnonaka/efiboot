#!/bin/sh
#
# Re-vendor the efiboot sources (and the NetBSD/MINIX pieces it needs) from a
# netminix / NetBSD source tree into this standalone tree.
#
# Usage:
#	tools/sync-from-netminix.sh [/path/to/netminix/src]
#
# The default source tree is $NETMINIX_SRC, else ../netminix/src relative to
# this repository.  Paths are preserved verbatim (sys/..., common/...), which
# is what lets the vendored code keep using its original #include paths.
#
# Only the files the x86 efiboot build actually needs are copied, plus whole
# library trees (libsa, libkern, libz, libgnuefi, libfdt) so that the optional
# knobs in the Makefile (EFIBOOT_FDT, SUPPORT_*, ...) can be flipped without
# going back to the full tree.
#
# gnu-efi is the exception: it comes from upstream, not from netminix.  Use
# tools/update-gnu-efi.sh for it.

set -e

here=$(cd "$(dirname "$0")/.." && pwd)
src=${1:-${NETMINIX_SRC:-$(cd "$here/.." && pwd)/netminix/src}}

if [ ! -d "$src/sys/stand/efiboot" ]; then
	echo "$0: $src does not look like a NetBSD source tree" >&2
	exit 1
fi

echo "syncing from $src -> $here"

# copy_tree <relative dir> <find expression...>
copy_tree() {
	rel=$1
	shift
	[ -d "$src/$rel" ] || { echo "  skip $rel (absent)"; return 0; }
	mkdir -p "$here/$rel"
	(cd "$src/$rel" && find . -type f \( "$@" \) -print0 | tar -cf - --null -T -) |
	    tar -xf - -C "$here/$rel"
	echo "  $rel"
}

# copy_flat <relative dir> <find expression...>  -- top level of the dir only
copy_flat() {
	rel=$1
	shift
	[ -d "$src/$rel" ] || { echo "  skip $rel (absent)"; return 0; }
	mkdir -p "$here/$rel"
	(cd "$src/$rel" && find . -maxdepth 1 -type f \( "$@" \) -print0 | tar -cf - --null -T -) |
	    tar -xf - -C "$here/$rel"
	echo "  $rel (flat)"
}

# copy_files <relative dir> <file...>
copy_files() {
	rel=$1
	shift
	mkdir -p "$here/$rel"
	for f in "$@"; do
		cp -p "$src/$rel/$f" "$here/$rel/$f"
	done
	echo "  $rel ($*)"
}

# sys/arch/xen/include is not copied either: its 41 headers are reachable
# only from kernel sources built with XENPV, and nothing here is.
echo "== headers"
for d in sys/sys sys/ufs sys/fs/cd9660 sys/fs/msdosfs \
    sys/arch/amd64/include sys/arch/i386/include sys/arch/x86/include \
    common/include; do
	copy_tree "$d" -name '*.h'
done

# sys/{net,netinet,netinet6,altq} are deliberately not copied.  They were
# only ever reachable through <lib/libsa/net.h>, which every source pulls in
# via efiboot.h, and src/include/lib/libsa/net.h shadows that header with the
# handful of names the loader still uses -- see its head comment.  A knob or
# port that brings back libsa's IP stack needs them again (18 files; the list
# is in this script's history).

echo "== the bootloader itself"
copy_tree sys/stand/efiboot -name '*.c' -o -name '*.h' -o -name '*.S' \
    -o -name 'Makefile*' -o -name 'version' -o -name 'TODO*'

echo "== version stamping"
copy_files sys/conf newvers_stand.sh osrelease.sh

echo "== libraries"
copy_tree sys/lib/libsa -name '*.c' -o -name '*.h'
copy_tree sys/lib/libz -name '*.c' -o -name '*.h'
copy_tree sys/external/bsd/libfdt/dist -name '*.c' -o -name '*.h'
copy_tree common/lib/libppath -name '*.c' -o -name '*.h'
copy_tree common/lib/libprop -name '*.c' -o -name '*.h'
copy_tree common/lib/libutil -name '*.c' -o -name '*.h'

# zlib: just the library sources, none of the upstream extras.
copy_tree common/dist/zlib -name '*.c' -o -name '*.h'
rm -rf "$here/common/dist/zlib/contrib" "$here/common/dist/zlib/examples" \
    "$here/common/dist/zlib/test" "$here/common/dist/zlib/amiga" \
    "$here/common/dist/zlib/msdos" "$here/common/dist/zlib/nintendods" \
    "$here/common/dist/zlib/old" "$here/common/dist/zlib/os400" \
    "$here/common/dist/zlib/qnx" "$here/common/dist/zlib/watcom" \
    "$here/common/dist/zlib/win32"

# Machine dependent pieces: x86 only (that is what the Makefile builds).
echo "== libkern / libc (x86 only)"
copy_flat sys/lib/libkern -name '*.c' -o -name '*.h'
for a in x86_64 i386; do
	copy_tree "sys/lib/libkern/arch/$a" -name '*.c' -o -name '*.h' -o -name '*.S'
done
copy_tree sys/lib/libgnuefi -name '*.c' -o -name '*.h' -o -name '*.S'

(cd "$src/common/lib/libc" && find . -mindepth 1 -maxdepth 1 -type d ! -name arch -printf '%P\n') |
    while read -r d; do
	copy_tree "common/lib/libc/$d" -name '*.c' -o -name '*.h' -o -name '*.S'
    done
for a in x86_64 i386; do
	copy_tree "common/lib/libc/arch/$a" -name '*.c' -o -name '*.h' -o -name '*.S'
done

# gnu-efi is NOT taken from netminix (which carries 3.0.14): it is vendored
# straight from upstream, see tools/update-gnu-efi.sh and
# sys/external/bsd/gnu-efi/VERSION.
echo "== gnu-efi: skipped, use tools/update-gnu-efi.sh"

echo "== compiler_rt builtins (libkern quad/ti support)"
copy_flat sys/external/bsd/compiler_rt/dist/lib/builtins \
    -name '*.c' -o -name '*.h'
for a in i386 x86_64; do
	copy_tree "sys/external/bsd/compiler_rt/dist/lib/builtins/$a" \
	    -name '*.c' -o -name '*.h' -o -name '*.S'
done

echo "done.  $(find "$here/sys" "$here/common" -type f | wc -l) files vendored."
