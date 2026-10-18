#!/bin/sh
#
# Re-vendor FreeBSD's standalone ZFS reader into freebsd/.
#
# Usage:
#	tools/update-freebsd-zfs.sh [/path/to/freebsd-src]
#
# The default source tree is $FREEBSD_SRC, else ../freebsd/freebsd-src
# relative to this repository.  Paths under freebsd/ mirror FreeBSD's own, so
# the vendored files keep their #include paths; nothing is patched.  What the
# code needs from its environment that NetBSD's libsa does not provide is in
# src/zfs/efizfs_compat.h and src/zfs/compat/, and the glue that gives it
# disk reads and presents a file system to libsa is src/zfs/efizfs.c.
#
# Deliberately not vendored: skein, blake3 and zstd (pools using those
# checksums or that compression are refused -- see src/zfs/compat/skein.h),
# and the loader-specific zfs.c, which src/zfs/efizfs.c replaces.

set -e

here=$(cd "$(dirname "$0")/.." && pwd)
src=${1:-${FREEBSD_SRC:-$(cd "$here/.." && pwd)/freebsd/freebsd-src}}

if [ ! -f "$src/stand/libsa/zfs/zfsimpl.c" ]; then
	echo "$0: $src does not look like a FreeBSD source tree" >&2
	exit 1
fi

echo "vendoring the ZFS reader from $src"

dst=$here/freebsd
mkdir -p "$dst/sys/cddl/boot/zfs" "$dst/stand/libsa/zfs" "$dst/lz4" \
    "$dst/include/sys"

# The on-disk format and the checksum/compression code, self contained.
cp -p "$src"/sys/cddl/boot/zfs/*.c "$src"/sys/cddl/boot/zfs/*.h \
    "$dst/sys/cddl/boot/zfs/"

# The pool reader itself, plus the nvlist and list code it uses.
cp -p "$src"/stand/libsa/zfs/zfsimpl.c "$src"/stand/libsa/zfs/nvlist.c \
    "$src"/stand/libsa/zfs/nvlist.h "$src"/stand/libsa/zfs/libzfs.h \
    "$dst/stand/libsa/zfs/"
cp -p "$src"/sys/contrib/openzfs/module/os/freebsd/spl/list.c \
    "$dst/stand/libsa/zfs/"

# lz4 is the default compression, so it is not optional.
cp -p "$src"/sys/cddl/contrib/opensolaris/common/lz4/lz4.c \
    "$src"/sys/cddl/contrib/opensolaris/common/lz4/lz4.h "$dst/lz4/"

# The few OpenZFS headers the above include.
cp -p "$src"/sys/contrib/openzfs/include/os/freebsd/spl/sys/list.h \
    "$src"/sys/contrib/openzfs/include/os/freebsd/spl/sys/list_impl.h \
    "$src"/sys/contrib/openzfs/include/sys/zfs_bootenv.h \
    "$src"/sys/contrib/openzfs/include/os/freebsd/zfs/sys/zfs_bootenv_os.h \
    "$dst/include/sys/"

version=$(awk -F'"' '/^REVISION=/ { print $2 }' "$src/sys/conf/newvers.sh")
branch=$(awk -F'"' '/^BRANCH=/ { print $2 }' "$src/sys/conf/newvers.sh")
commit=$(git -C "$src" rev-parse --short HEAD 2>/dev/null || echo unknown)

cat > "$dst/VERSION" <<EOF
# Vendored FreeBSD standalone ZFS reader, see tools/update-freebsd-zfs.sh.
source:  $src
version: ${version:-?}-${branch:-?}
commit:  $commit
files:   sys/cddl/boot/zfs/, stand/libsa/zfs/{zfsimpl,nvlist,list}.c, lz4/,
         and the OpenZFS headers they include.  Unmodified.
EOF
cat "$dst/VERSION"

echo "done.  $(find "$dst" -type f | wc -l) files vendored."
