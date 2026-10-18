#!/bin/sh
#
# Re-vendor gnu-efi from upstream (https://github.com/ncroxon/gnu-efi) into
# sys/external/bsd/gnu-efi/dist, then re-apply the local patch series in
# patches/gnu-efi/.
#
# Usage:
#	tools/update-gnu-efi.sh [ref]		# ref defaults to the pinned one
#	GNU_EFI_REPO=/path/to/clone tools/update-gnu-efi.sh 4.0.4
#
# Only what the x86 build needs is copied: inc/ (all headers), gnuefi/ and
# lib/ with the runtime, x86_64 and ia32 subdirectories.  The version that is
# vendored is recorded in sys/external/bsd/gnu-efi/VERSION.
#
# gnu-efi itself is otherwise kept verbatim: the NetBSD/standalone
# adaptations live in the build (compat/ holds <stdint.h>, <stddef.h> and
# <stdarg.h>, and the Makefile passes -D__GNU_EFI_NO_GLIBC and
# -DGNU_EFI_USE_EXTERNAL_STDARG), so this script only has to apply the two
# patches that cannot be expressed as flags.

set -e

here=$(cd "$(dirname "$0")/.." && pwd)
ref=${1:-$(sed -n 's/^version:[[:space:]]*//p' "$here/sys/external/bsd/gnu-efi/VERSION" 2>/dev/null)}
ref=${ref:-4.0.4}
repo=${GNU_EFI_REPO:-https://github.com/ncroxon/gnu-efi}

dist=$here/sys/external/bsd/gnu-efi/dist
work=${TMPDIR:-/tmp}/gnu-efi-$$
trap 'rm -rf "$work"' EXIT INT TERM
mkdir -p "$work"

echo "fetching gnu-efi $ref from $repo"
git -c advice.detachedHead=false clone -q "$repo" "$work/src"
git -C "$work/src" -c advice.detachedHead=false checkout -q "$ref"
commit=$(git -C "$work/src" rev-parse HEAD)
git -C "$work/src" archive HEAD | tar -x -C "$work" --exclude=src
mkdir -p "$work/pristine"
git -C "$work/src" archive HEAD | tar -x -C "$work/pristine"

# copy_set <relative dir> <maxdepth|-> <find expression...>
copy_set() {
	rel=$1
	depth=$2
	shift 2
	[ -d "$work/pristine/$rel" ] || { echo "  skip $rel (absent upstream)"; return 0; }
	mkdir -p "$dist/$rel"
	if [ "$depth" = - ]; then
		(cd "$work/pristine/$rel" &&
		    find . -type f \( "$@" \) -print0 | tar -cf - --null -T -) |
		    tar -xf - -C "$dist/$rel"
	else
		(cd "$work/pristine/$rel" &&
		    find . -maxdepth "$depth" -type f \( "$@" \) -print0 |
		    tar -cf - --null -T -) | tar -xf - -C "$dist/$rel"
	fi
	echo "  $rel"
}

echo "replacing $dist"
rm -rf "$dist"
mkdir -p "$dist"
copy_set inc - -name '*.h'
copy_set gnuefi 1 -name '*.c' -o -name '*.S' -o -name '*.lds' -o -name '*.h'
copy_set lib 1 -name '*.c' -o -name '*.h' -o -name '*.S'
for sub in runtime x86_64 ia32; do
	copy_set "lib/$sub" - -name '*.c' -o -name '*.h' -o -name '*.S'
done
for f in LICENSE README.md; do
	[ -f "$work/pristine/$f" ] && cp -p "$work/pristine/$f" "$dist/$f"
done

echo "applying patches"
for p in "$here"/patches/gnu-efi/*.patch; do
	[ -f "$p" ] || continue
	echo "  $(basename "$p")"
	(cd "$dist" && patch -s -p1 --no-backup-if-mismatch) < "$p"
done

cat > "$here/sys/external/bsd/gnu-efi/VERSION" <<EOF
# Vendored gnu-efi, see tools/update-gnu-efi.sh.
repo:    $repo
version: $ref
commit:  $commit
files:   inc/ gnuefi/ lib/ (+ runtime, x86_64, ia32), unmodified except for
         the patches in patches/gnu-efi/
EOF
cat "$here/sys/external/bsd/gnu-efi/VERSION"

echo "done.  $(find "$dist" -type f | wc -l) files vendored."
