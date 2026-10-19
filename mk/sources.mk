#	Source lists for the standalone efiboot build.
#
#	These mirror the NetBSD build: sys/stand/efiboot/Makefile.efiboot plus
#	the object lists that sys/lib/{libsa,libkern,libz,libgnuefi}/Makefile
#	produce for a standalone (SA_AS=library) bootloader.  Machine dependent
#	pieces live in mk/<target>.mk.
#
#	All paths are relative to the top of this tree.

EFI	= sys/stand/efiboot
SA	= sys/lib/libsa
KERN	= sys/lib/libkern
LIBC	= common/lib/libc
GNUEFI	= sys/external/bsd/gnu-efi/dist
CRT	= sys/external/bsd/compiler_rt/dist/lib/builtins
ZLIB	= common/dist/zlib
LIBZ	= sys/lib/libz
PPATH	= common/lib/libppath
PROP	= common/lib/libprop
UTIL	= common/lib/libutil
FDT	= sys/external/bsd/libfdt/dist

# The bootloader itself (Makefile.efiboot: SOURCES).  devopen.c and efiblock.c
# are not here: they are picked by EFIBOOT_ZFS and EFIBOOT_FREEBSD, which need
# their own.
EFIBOOT_SRCS = \
	$(EFI)/boot.c \
	$(EFI)/bootmenu.c \
	$(EFI)/console.c \
	$(EFI)/exec.c \
	$(EFI)/lsext.c \
	$(EFI)/module.c \
	$(EFI)/panic.c \
	$(EFI)/userconf.c \
	$(EFI)/efiboot.c \
	$(EFI)/efichar.c \
	$(EFI)/efidev.c \
	$(EFI)/efigetsecs.c \
	$(EFI)/efifile.c \
	$(EFI)/efirng.c \
	$(EFI)/efiwatchdog.c \
	$(EFI)/efigop.c \
	$(EFI)/smbios.c

# Networking: DHCP and TFTP are left to the firmware's EFI_PXE_BASE_CODE
# protocol, so these replace the vendored conf.c, dev_net.c, efinet.c and
# efipxe.c, and libsa's IP stack is not built at all.  src/globals.c replaces
# libsa's, which needs <netinet/in.h>; src/include/lib/libsa/net.h shadows
# the header that pulled in the networking trees.
EFIBOOT_SRCS.net	= src/conf.c src/efinet_pxe.c src/globals.c

# ZFS (EFIBOOT_ZFS).  The reader is FreeBSD's, vendored under freebsd/;
# src/zfs/efizfs.c includes zfsimpl.c (and through it zfssubr.c and the
# checksum/compression code) and adds the efiboot glue.
FBSD	= freebsd
# Lua, the way FreeBSD's loader builds it: upstream Lua 5.4 under lua/, with
# FreeBSD's standalone glue (an int64 lua_Number, so no floating point, plus
# the FILE/errno shims) under $(FBSD)/stand/liblua.  src/lua_efiboot.c is the
# part that is ours -- the "lua" command and what the scripts can call.  See
# doc/support-lua.md.
LUA	= lua
LIBLUA	= $(FBSD)/stand/liblua

EFIBOOT_SRCS.lua	= $(LUA)/lapi.c $(LUA)/lcode.c $(LUA)/lctype.c \
			  $(LUA)/ldebug.c $(LUA)/ldo.c $(LUA)/ldump.c \
			  $(LUA)/lfunc.c $(LUA)/lgc.c $(LUA)/llex.c \
			  $(LUA)/lmem.c $(LUA)/lobject.c $(LUA)/lopcodes.c \
			  $(LUA)/lparser.c $(LUA)/lstate.c $(LUA)/lstring.c \
			  $(LUA)/ltable.c $(LUA)/ltm.c $(LUA)/lundump.c \
			  $(LUA)/lvm.c $(LUA)/lzio.c \
			  $(LUA)/lauxlib.c $(LUA)/lbaselib.c $(LUA)/lstrlib.c \
			  $(LIBLUA)/lstd.c \
			  src/lua_efiboot.c

# $(LIBLUA)/lerrno.c is deliberately not in that list: it is the errno table
# for Lua's io library, which this build does not have, and it names errno
# values that exist only on FreeBSD (EDOOFUS, ENOTCAPABLE, ERESTART ...).
# It is vendored so that a diff against FreeBSD still shows the whole of
# liblua.

EFIBOOT_SRCS.zfs	= src/zfs/efizfs.c src/zfs/zfscmd.c src/devopen.c \
			  $(FBSD)/stand/libsa/zfs/nvlist.c \
			  $(FBSD)/stand/libsa/zfs/list.c \
			  $(FBSD)/lz4/lz4.c

# Where boot.cfg is looked for: src/bootcfg.c provides parsebootconf(), and
# the vendored bootmenu.c is built with its own renamed out of the way.
EFIBOOT_SRCS.bootcfg	= src/bootcfg.c

# The command prompt, plus the commands this packaging adds to it: src/
# prompt.c is the vendored one with a second command table, see its head
# comment.
EFIBOOT_SRCS.commands	= src/prompt.c src/lspart.c src/psmenu.c \
			  src/buildinfo.c src/gptwrite.c src/kenv.c

# The block layer: the vendored one plus FreeBSD slices and the MINIX GPT
# type, which is why it replaces $(EFI)/efiblock.c.  See its head comment.
EFIBOOT_SRCS.block	= src/efiblock.c

# The ext2 reader: the vendored one with the three fixes its head comment
# describes, which is why it replaces $(SA)/ext2fs.c.
EFIBOOT_SRCS.ext2	= src/ext2fs.c

# FreeBSD/amd64 boot support (EFIBOOT_FREEBSD).
# Only with a devicetree to walk: FreeBSD's pnpautoload is an FDT feature.
EFIBOOT_SRCS.fbsdpnp	=
EFIBOOT_SRCS.freebsd	= src/exec_freebsd.c src/fbsd_module.c src/fbsd_moddep.c \
			  $(EFIBOOT_SRCS.fbsdpnp) \
			  src/fbsd_conf.c src/freebsd_tramp.S

# Linux/x86-64 boot support (EFIBOOT_LINUX).
EFIBOOT_SRCS.linux	= src/exec_linux.c src/linux_tramp.S

# Dispatch: built whenever one of the two above is.
EFIBOOT_SRCS.exechook	= src/exec_hook.c

# Optional pieces, selected by the EFIBOOT_* knobs in the Makefile.
EFIBOOT_SRCS.acpi	= $(EFI)/efiacpi.c
EFIBOOT_SRCS.multiboot2	= $(EFI)/exec_multiboot2.c
EFIBOOT_SRCS.minix	= $(EFI)/exec_minix.c
EFIBOOT_SRCS.fdt	= $(EFI)/efifdt.c $(EFI)/overlay.c

# libfdt, only used when EFIBOOT_FDT=yes.
LIBFDT_SRCS = \
	$(FDT)/fdt.c \
	$(FDT)/fdt_addresses.c \
	$(FDT)/fdt_empty_tree.c \
	$(FDT)/fdt_overlay.c \
	$(FDT)/fdt_ro.c \
	$(FDT)/fdt_rw.c \
	$(FDT)/fdt_strerror.c \
	$(FDT)/fdt_sw.c \
	$(FDT)/fdt_wip.c

# libsa, as configured by Makefile.efiboot (SA_USE_LOADFILE, SA_USE_CREAD,
# SA_ENABLE_LS_OP, SA_ENABLE_BIENDIAN), less the IP stack (no SA_INCLUDE_NET).
# globals.c is src/globals.c here, and inet_addr.c is gone with libsa's IP
# stack: nothing calls it, and it was the last source needing <netinet/in.h>.
LIBSA_SRCS = \
	$(LIBC)/stdlib/getopt.c \
	$(LIBC)/string/bcopy.c \
	$(LIBC)/string/bzero.c \
	$(SA)/alloc.c \
	$(SA)/atoi.c \
	$(SA)/bootcfg.c \
	$(SA)/byteorder.c \
	$(SA)/cd9660.c \
	$(SA)/checkpasswd.c \
	$(SA)/close.c \
	$(SA)/closeall.c \
	$(SA)/cread.c \
	$(SA)/dev.c \
	$(SA)/disklabel.c \
	$(SA)/dosfs.c \
	$(SA)/errno.c \
	$(SA)/exit.c \
	$(SA)/ffs_bswap.c \
	$(SA)/ffsv1.c \
	$(SA)/ffsv2.c \
	$(SA)/files.c \
	$(SA)/fnmatch.c \
	$(SA)/fstat.c \
	$(SA)/getfile.c \
	$(SA)/gets.c \
	$(SA)/ioctl.c \
	$(SA)/lfsv1.c \
	$(SA)/lfsv2.c \
	$(SA)/loadfile.c \
	$(SA)/loadfile_aout.c \
	$(SA)/loadfile_ecoff.c \
	$(SA)/loadfile_elf32.c \
	$(SA)/loadfile_elf64.c \
	$(SA)/lookup_elf32.c \
	$(SA)/lookup_elf64.c \
	$(SA)/ls.c \
	$(SA)/lseek.c \
	$(SA)/minixfs3.c \
	$(SA)/nullfs.c \
	$(SA)/open.c \
	$(SA)/panic.c \
	$(SA)/printf.c \
	$(SA)/qsort.c \
	$(SA)/read.c \
	$(SA)/snprintf.c \
	$(SA)/stat.c \
	$(SA)/strerror.c \
	$(SA)/subr_prf.c \
	$(SA)/twiddle.c \
	$(SA)/ufs.c \
	$(SA)/ustarfs.c \
	$(SA)/write.c


# libkern (machine independent part).
LIBKERN_SRCS = \
	$(LIBC)/cdb/cdbr.c \
	$(LIBC)/gen/ptree.c \
	$(LIBC)/gen/radixtree.c \
	$(LIBC)/gen/rb.c \
	$(LIBC)/gen/rpst.c \
	$(LIBC)/gmon/mcount.c \
	$(LIBC)/hash/murmurhash/murmurhash.c \
	$(LIBC)/hash/rmd160/rmd160.c \
	$(LIBC)/hash/sha1/sha1.c \
	$(LIBC)/hash/sha2/sha2.c \
	$(LIBC)/hash/sha3/keccak.c \
	$(LIBC)/hash/sha3/sha3.c \
	$(LIBC)/md/md4c.c \
	$(LIBC)/md/md5c.c \
	$(LIBC)/stdlib/heapsort.c \
	$(LIBC)/stdlib/mi_vector_hash.c \
	$(LIBC)/stdlib/strtoi.c \
	$(LIBC)/stdlib/strtoimax.c \
	$(LIBC)/stdlib/strtoll.c \
	$(LIBC)/stdlib/strtou.c \
	$(LIBC)/stdlib/strtoul.c \
	$(LIBC)/stdlib/strtoull.c \
	$(LIBC)/stdlib/strtoumax.c \
	$(LIBC)/string/consttime_memequal.c \
	$(LIBC)/string/explicit_memset.c \
	$(LIBC)/string/memcmp.c \
	$(LIBC)/string/memmem.c \
	$(LIBC)/string/popcount32.c \
	$(LIBC)/string/popcount64.c \
	$(LIBC)/string/strcasecmp.c \
	$(LIBC)/string/strcspn.c \
	$(LIBC)/string/strlcat.c \
	$(LIBC)/string/strlcpy.c \
	$(LIBC)/string/strncasecmp.c \
	$(LIBC)/string/strncat.c \
	$(LIBC)/string/strncmp.c \
	$(LIBC)/string/strncpy.c \
	$(LIBC)/string/strnlen.c \
	$(LIBC)/string/strpbrk.c \
	$(LIBC)/string/strsep.c \
	$(LIBC)/string/strspn.c \
	$(LIBC)/string/strstr.c \
	$(LIBC)/sys/cpuset.c \
	$(PPATH)/ppath.c \
	$(PPATH)/ppath_extant.c \
	$(PPATH)/ppath_kmem_alloc.c \
	$(PROP)/prop_array.c \
	$(PROP)/prop_array_util.c \
	$(PROP)/prop_bool.c \
	$(PROP)/prop_data.c \
	$(PROP)/prop_dictionary.c \
	$(PROP)/prop_dictionary_util.c \
	$(PROP)/prop_extern.c \
	$(PROP)/prop_ingest.c \
	$(PROP)/prop_intern.c \
	$(PROP)/prop_kern.c \
	$(PROP)/prop_number.c \
	$(PROP)/prop_object.c \
	$(PROP)/prop_stack.c \
	$(PROP)/prop_string.c \
	$(UTIL)/getfstypename.c \
	$(UTIL)/proc_compare.c \
	$(UTIL)/snprintb.c \
	$(KERN)/__main.c \
	$(KERN)/copystr.c \
	$(KERN)/crc32.c \
	$(KERN)/disklabel_swap.c \
	$(KERN)/dkcksum.c \
	$(KERN)/entpool.c \
	$(KERN)/hexdump.c \
	$(KERN)/imax.c \
	$(KERN)/imin.c \
	$(KERN)/intoa.c \
	$(KERN)/kern_assert.c \
	$(KERN)/lmax.c \
	$(KERN)/lmin.c \
	$(KERN)/pmatch.c \
	$(KERN)/rngtest.c \
	$(KERN)/strlist.c \
	$(KERN)/strnvisx.c \
	$(KERN)/uimax.c \
	$(KERN)/uimin.c \
	$(KERN)/ulmax.c \
	$(KERN)/ulmin.c \
	$(KERN)/xlat_mbr_fstype.c

# compiler-rt builtins pulled in by libkern.
COMPILER_RT_SRCS = \
	$(CRT)/absvdi2.c \
	$(CRT)/absvsi2.c \
	$(CRT)/absvti2.c \
	$(CRT)/addvdi3.c \
	$(CRT)/addvsi3.c \
	$(CRT)/addvti3.c \
	$(CRT)/ashldi3.c \
	$(CRT)/ashlti3.c \
	$(CRT)/ashrdi3.c \
	$(CRT)/ashrti3.c \
	$(CRT)/clzdi2.c \
	$(CRT)/clzsi2.c \
	$(CRT)/clzti2.c \
	$(CRT)/cmpdi2.c \
	$(CRT)/cmpti2.c \
	$(CRT)/ctzdi2.c \
	$(CRT)/ctzsi2.c \
	$(CRT)/ctzti2.c \
	$(CRT)/divdi3.c \
	$(CRT)/divmoddi4.c \
	$(CRT)/divmodsi4.c \
	$(CRT)/divsi3.c \
	$(CRT)/divti3.c \
	$(CRT)/ffsdi2.c \
	$(CRT)/ffsti2.c \
	$(CRT)/int_util.c \
	$(CRT)/lshrdi3.c \
	$(CRT)/lshrti3.c \
	$(CRT)/moddi3.c \
	$(CRT)/modsi3.c \
	$(CRT)/modti3.c \
	$(CRT)/muldi3.c \
	$(CRT)/mulodi4.c \
	$(CRT)/mulosi4.c \
	$(CRT)/muloti4.c \
	$(CRT)/multi3.c \
	$(CRT)/mulvdi3.c \
	$(CRT)/mulvsi3.c \
	$(CRT)/mulvti3.c \
	$(CRT)/negdi2.c \
	$(CRT)/negti2.c \
	$(CRT)/negvdi2.c \
	$(CRT)/negvsi2.c \
	$(CRT)/negvti2.c \
	$(CRT)/paritydi2.c \
	$(CRT)/paritysi2.c \
	$(CRT)/parityti2.c \
	$(CRT)/popcountdi2.c \
	$(CRT)/popcountsi2.c \
	$(CRT)/popcountti2.c \
	$(CRT)/subvdi3.c \
	$(CRT)/subvsi3.c \
	$(CRT)/subvti3.c \
	$(CRT)/ucmpdi2.c \
	$(CRT)/ucmpti2.c \
	$(CRT)/udivdi3.c \
	$(CRT)/udivmoddi4.c \
	$(CRT)/udivmodsi4.c \
	$(CRT)/udivmodti4.c \
	$(CRT)/udivsi3.c \
	$(CRT)/udivti3.c \
	$(CRT)/umoddi3.c \
	$(CRT)/umodsi3.c \
	$(CRT)/umodti3.c

# libz, for the gzipped kernel support in libsa cread.c.
LIBZ_SRCS = \
	$(ZLIB)/adler32.c \
	$(ZLIB)/compress.c \
	$(ZLIB)/deflate.c \
	$(ZLIB)/infback.c \
	$(ZLIB)/inffast.c \
	$(ZLIB)/inflate.c \
	$(ZLIB)/inftrees.c \
	$(ZLIB)/trees.c \
	$(ZLIB)/uncompr.c \
	$(LIBZ)/zalloc.c

# libgnuefi (machine independent part).  This is upstream's own lib/Makefile
# FILES list (minus the ia64 and arm pieces); the linker pulls what efiboot
# actually references out of the archive.
LIBGNUEFI_SRCS = \
	$(GNUEFI)/lib/boxdraw.c \
	$(GNUEFI)/lib/cmdline.c \
	$(GNUEFI)/lib/console.c \
	$(GNUEFI)/lib/crc.c \
	$(GNUEFI)/lib/ctors.S \
	$(GNUEFI)/lib/data.c \
	$(GNUEFI)/lib/debug.c \
	$(GNUEFI)/lib/dpath.c \
	$(GNUEFI)/lib/entry.c \
	$(GNUEFI)/lib/error.c \
	$(GNUEFI)/lib/event.c \
	$(GNUEFI)/lib/exit.c \
	$(GNUEFI)/lib/guid.c \
	$(GNUEFI)/lib/hand.c \
	$(GNUEFI)/lib/hw.c \
	$(GNUEFI)/lib/init.c \
	$(GNUEFI)/lib/lock.c \
	$(GNUEFI)/lib/misc.c \
	$(GNUEFI)/lib/pause.c \
	$(GNUEFI)/lib/print.c \
	$(GNUEFI)/lib/runtime/efirtlib.c \
	$(GNUEFI)/lib/runtime/rtdata.c \
	$(GNUEFI)/lib/runtime/rtlock.c \
	$(GNUEFI)/lib/runtime/rtstr.c \
	$(GNUEFI)/lib/runtime/vm.c \
	$(GNUEFI)/lib/smbios.c \
	$(GNUEFI)/lib/sread.c \
	$(GNUEFI)/lib/str.c \
	$(GNUEFI)/lib/va_print.c
