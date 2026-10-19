#!/bin/sh
#
# Re-vendor Lua and FreeBSD's standalone glue for it.
#
# Usage:
#	tools/update-lua.sh [/path/to/freebsd-src]
#
# The default source tree is $FREEBSD_SRC, else ../freebsd/freebsd-src
# relative to this repository, the same default tools/update-freebsd-zfs.sh
# uses.
#
# Two things come out of it:
#
#	lua/			upstream Lua, as FreeBSD carries it in
#				contrib/lua.  Their copy is upstream plus one
#				line -- luaconf.h includes <luaconf.local.h>
#				at the end -- and that line is what lets the
#				configuration below be applied without
#				patching Lua here.
#	freebsd/stand/liblua/	the standalone glue: luaconf.local.h, which
#				makes lua_Number an int64 so that no floating
#				point is needed, plus the FILE and math shims
#				that go with it.
#
# Neither is modified.  What this tree adds is in src/lua_efiboot.c (the
# "lua" command and the loader table) and src/include/lua (shim headers for
# <string.h> and friends, which libsa does not have).  See doc/support-lua.md.
#
# Not vendored: the parts of liblua that belong to FreeBSD's loader rather
# than to Lua -- lutils.c (its own bindings), lpager.c, gfx_utils.c -- and
# the Lua libraries this build leaves out (lcorolib, ldblib, lmathlib,
# loslib, ltablib, liolib, lutf8lib), which FreeBSD leaves out too.
# lerrno.c is copied for completeness but is not built: see mk/sources.mk.

set -e

here=$(cd "$(dirname "$0")/.." && pwd)
src=${1:-${FREEBSD_SRC:-$(cd "$here/.." && pwd)/freebsd/freebsd-src}}

if [ ! -f "$src/contrib/lua/src/lua.h" ]; then
	echo "$0: $src does not look like a FreeBSD source tree" >&2
	exit 1
fi

echo "vendoring Lua from $src"

mkdir -p "$here/lua" "$here/freebsd/stand/liblua"

# Core Lua: the sources this build compiles, every header, and the licence
# text that sits at the end of lua.h.
for f in lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject \
    lopcodes lparser lstate lstring ltable ltm lundump lvm lzio \
    lauxlib lbaselib lstrlib loadlib; do
	cp "$src/contrib/lua/src/$f.c" "$here/lua/"
done
cp "$src"/contrib/lua/src/*.h "$here/lua/"
cp "$src/contrib/lua/README" "$here/lua/README"

# FreeBSD's glue.
for f in lstd.c lstd.h lerrno.c lerrno.h luaconf.local.h float.h math.h \
    locale.h; do
	cp "$src/stand/liblua/$f" "$here/freebsd/stand/liblua/"
done

# The version, for the record and for doc/support-lua.md.
awk '/define LUA_VERSION_(MAJOR|MINOR|RELEASE)[ \t]/ { gsub(/"/, "", $3);
    v = v sep $3; sep = "." } END { print v }' \
    "$here/lua/lua.h" > "$here/lua/VERSION"

echo "lua $(cat "$here/lua/VERSION")"
echo
echo "now rebuild with EFIBOOT_LUA=yes and run the tests in"
echo "doc/support-lua.md; if a new Lua needs another libc name, it goes in"
echo "src/include/lua."
