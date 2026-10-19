#	Standalone build of the NetBSD/MINIX EFI bootloader (efiboot).
#
#	This tree is a self contained copy of sys/stand/efiboot and the parts of
#	the NetBSD source tree it depends on (libsa, libkern, libz, libgnuefi,
#	gnu-efi, libfdt and the headers they include).  It builds with a plain
#	host toolchain and GNU make -- no NetBSD build.sh, no nbmake, no
#	tooldir, no DESTDIR.
#
#	Usage:
#		make				bootx64.efi (amd64)
#		make TARGET=bootia32		bootia32.efi (i386, needs -m32)
#		make qemu			boot it under OVMF in QEMU
#		make qemu TFTPDIR=<dir>		... with <dir> served over TFTP
#		make clean | cleandir
#		make sync			re-vendor from a netminix tree
#		make update-gnu-efi		re-vendor gnu-efi from upstream
#		make update-lua			re-vendor Lua from a FreeBSD tree
#		make help
#
#	Knobs (see also mk/<target>.mk):
#		EFIBOOT_ACPI=yes|no		ACPI boot support
#		EFIBOOT_MULTIBOOT2=yes|no	multiboot2 kernels
#		EFIBOOT_MINIX=yes|no		MINIX kernels (needs EFIBOOT_FDT=yes)
#		EFIBOOT_FDT=yes|no		devicetree boot support
#		EFIBOOT_FREEBSD=yes|no		boot FreeBSD/amd64 kernels too
#		EFIBOOT_LINUX=yes|no		boot Linux/x86-64 kernels too
#		EFIBOOT_ZFS=yes|no		read ZFS pools (zfs:pool/ds:/path)
#		EFIBOOT_TIMEOUT=5		boot menu timeout
#		EFIBOOT_DEBUG=yes|no		-DEFIBOOT_DEBUG
#		WERROR=yes|no			treat warnings as errors
#		V=1				echo the command lines
#
#	Toolchain: CC/LD/AR/OBJCOPY/OBJDUMP, or CROSS_COMPILE=<prefix>-.

TOPDIR		:= $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
TARGET		?= bootx64
O		?= build/$(TARGET)

CROSS_COMPILE	?=
ifeq ($(origin CC),default)
CC		:= $(CROSS_COMPILE)gcc
endif
ifeq ($(origin AR),default)
AR		:= $(CROSS_COMPILE)ar
endif
LD		?= $(CROSS_COMPILE)ld
OBJCOPY		?= $(CROSS_COMPILE)objcopy
OBJDUMP		?= $(CROSS_COMPILE)objdump

EFIBOOT_TIMEOUT	?= 5
EFIBOOT_DEBUG	?= no
#	A Lua interpreter at the prompt: see doc/support-lua.md.
EFIBOOT_LUA	?= no
WERROR		?= no

ifeq ($(wildcard $(TOPDIR)/mk/$(TARGET).mk),)
$(error unknown TARGET '$(TARGET)'; available: \
    $(patsubst $(TOPDIR)/mk/%.mk,%,$(filter-out %/sources.mk,$(wildcard $(TOPDIR)/mk/*.mk))))
endif

include mk/sources.mk
include mk/$(TARGET).mk

#
#	The configuration this output directory was built with.  make cannot
#	see that a -D changed, so a build with different knobs in the same
#	directory used to mix objects: the link would then fail on symbols
#	whose source is no longer in the list (EFIBOOT_FDT=yes and back was
#	the way to see it), or worse, succeed with a stale object in it.
#
#	So the knobs are recorded in $(O)/.config and compared here, while
#	the makefile is being read and before any rule has run.  Different
#	from last time: the directory goes, and the build starts fresh.
#	"make config" shows what is recorded; "make reconfig" does the check
#	on its own.
#
CONFIG_SIG	= TARGET=$(TARGET) ACPI=$(EFIBOOT_ACPI) \
		  MULTIBOOT2=$(EFIBOOT_MULTIBOOT2) FDT=$(EFIBOOT_FDT) \
		  MINIX=$(EFIBOOT_MINIX) FREEBSD=$(EFIBOOT_FREEBSD) \
		  ZFS=$(EFIBOOT_ZFS) LINUX=$(EFIBOOT_LINUX) \
		  LUA=$(EFIBOOT_LUA) TIMEOUT=$(EFIBOOT_TIMEOUT) \
		  DEBUG=$(EFIBOOT_DEBUG) WERROR=$(WERROR) \
		  CC=$(CC) CROSS=$(CROSS_COMPILE)
CONFIG_FILE	= $(O)/.config

#	Not for the targets that are about to remove the directory anyway,
#	and not for the ones that do not build (help, sync, the updates).
CONFIG_SKIP	= clean cleandir distclean help sync update-gnu-efi \
		  update-freebsd-zfs update-lua config
ifeq ($(filter $(CONFIG_SKIP),$(MAKECMDGOALS)),)
CONFIG_OLD	:= $(shell cat $(CONFIG_FILE) 2>/dev/null)
ifneq ($(CONFIG_OLD),)
ifneq ($(CONFIG_OLD),$(CONFIG_SIG))
$(info   CONFIG  options changed, cleaning $(O))
$(info           was: $(CONFIG_OLD))
$(info           now: $(CONFIG_SIG))
$(shell rm -rf $(O))
endif
endif
$(shell mkdir -p $(O) && printf '%s\n' '$(CONFIG_SIG)' > $(CONFIG_FILE))
endif

LDSCRIPT	= $(GNUEFI)/gnuefi/elf_$(GNUEFIARCH)_efi.lds
# This build's own version, not $(EFI)/version -- see src/version.
VERSIONFILE	= src/version

#	Upstream's number, for "version" to print as "Base": the last version
#	in the vendored version file, read the way newvers_stand.sh reads it.
BASEREVFILE	= $(EFI)/version
BASEREV		:= $(shell awk -F: '$$1 ~ /^[0-9.]*$$/ { it = $$1; } \
		       END { print it }' $(BASEREVFILE))

#
#	Sources.
#

PROG_SRCS	= \
	$(GNUEFI)/gnuefi/crt0-efi-$(GNUEFIARCH).S \
	$(GNUEFI)/gnuefi/reloc_$(GNUEFIARCH).c \
	$(EFIBOOT_SRCS) \
	$(EXTRA_SRCS)

ifeq ($(EFIBOOT_ACPI),yes)
PROG_SRCS	+= $(EFIBOOT_SRCS.acpi)
OPT_CPPFLAGS	+= -DEFIBOOT_ACPI
endif
ifeq ($(EFIBOOT_MULTIBOOT2),yes)
PROG_SRCS	+= $(EFIBOOT_SRCS.multiboot2)
OPT_CPPFLAGS	+= -DEFIBOOT_MULTIBOOT2
endif
ifeq ($(EFIBOOT_FDT),yes)
PROG_SRCS	+= $(EFIBOOT_SRCS.fdt) $(LIBFDT_SRCS)
OPT_CPPFLAGS	+= -DEFIBOOT_FDT -I$(FDT)
endif
ifeq ($(EFIBOOT_MINIX),yes)
ifneq ($(EFIBOOT_FDT),yes)
$(error EFIBOOT_MINIX=yes requires EFIBOOT_FDT=yes)
endif
PROG_SRCS	+= $(EFIBOOT_SRCS.minix)
OPT_CPPFLAGS	+= -DEFIBOOT_MINIX
endif
ifeq ($(EFIBOOT_DEBUG),yes)
OPT_CPPFLAGS	+= -DEFIBOOT_DEBUG
endif

#	Networking.  DHCP and TFTP are the firmware's job
#	(EFI_PXE_BASE_CODE); libsa's own IP stack is not built.
ifdef EFIBOOT_NET
$(error EFIBOOT_NET is gone: DHCP and TFTP are always the firmware's \
    (EFI_PXE_BASE_CODE) and libsa's IP stack is not built.  See the \
    networking section of doc/packaging.md)
endif
PROG_SRCS	+= $(EFIBOOT_SRCS.net)

#	ZFS.  src/devopen.c replaces the vendored one so that "zfs:..." paths
#	reach the reader; the vendored copy is left out of the build.
ifeq ($(EFIBOOT_ZFS),yes)
PROG_SRCS	+= $(EFIBOOT_SRCS.zfs)
ZFS_OBJS	 = $(call toobj,$(EFIBOOT_SRCS.zfs))
OPT_CPPFLAGS	+= -DEFIBOOT_ZFS -Isrc
else
PROG_SRCS	+= $(EFI)/devopen.c
endif

#	Lua.  Unmodified upstream sources compiled against libsa: the shim
#	headers in src/include/lua stand in for <string.h> and friends, and
#	FreeBSD's liblua directory supplies luaconf.local.h (which its own
#	luaconf.h includes) along with float.h, math.h and locale.h.  Both
#	directories are on the include path for these objects only.
#	pnpautoload needs both a FreeBSD kernel to load modules for and a
#	devicetree to find them from, as it does on FreeBSD.
ifeq ($(EFIBOOT_FREEBSD)$(EFIBOOT_FDT),yesyes)
EFIBOOT_SRCS.fbsdpnp = src/fbsd_pnp.c
endif

ifeq ($(EFIBOOT_LUA),yes)
PROG_SRCS	+= $(EFIBOOT_SRCS.lua)
LUA_OBJS	 = $(call toobj,$(EFIBOOT_SRCS.lua))
OPT_CPPFLAGS	+= -DEFIBOOT_LUA
endif

#	The block layer.  src/efiblock.c replaces the vendored one, to reach
#	FreeBSD slices and MINIX partitions.
PROG_SRCS	+= $(EFIBOOT_SRCS.block)

#	boot.cfg lookup.  src/bootcfg.c is the parsebootconf() that boot.c
#	calls; rename the vendored one it hands off to.
PROG_SRCS	+= $(EFIBOOT_SRCS.bootcfg)

#	The prompt, and the commands added to it (lspart).
PROG_SRCS	+= $(EFIBOOT_SRCS.commands) $(EFIBOOT_SRCS.ext2)

#	Booting other systems.  src/exec_hook.c provides exec_netbsd() and
#	dispatches on what the file turns out to be, so the vendored exec.c is
#	renamed out of the way rather than edited.
ifeq ($(EFIBOOT_FREEBSD),yes)
ifneq ($(TARGET),bootx64)
$(error EFIBOOT_FREEBSD=yes needs TARGET=bootx64 (amd64 kernels only))
endif
PROG_SRCS	+= $(EFIBOOT_SRCS.freebsd)
OPT_CPPFLAGS	+= -DEFIBOOT_FREEBSD
endif

ifeq ($(EFIBOOT_LINUX),yes)
ifneq ($(TARGET),bootx64)
$(error EFIBOOT_LINUX=yes needs TARGET=bootx64 (x86-64 kernels only))
endif
PROG_SRCS	+= $(EFIBOOT_SRCS.linux)
OPT_CPPFLAGS	+= -DEFIBOOT_LINUX
endif

ifneq ($(EFIBOOT_FREEBSD)$(EFIBOOT_LINUX),nono)
PROG_SRCS	+= $(EFIBOOT_SRCS.exechook)
OPT_CPPFLAGS	+= -DEFIBOOT_EXEC_NETBSD_IMPL=exec_netbsd_efiboot
endif

KERN_SRCS	= $(LIBKERN_SRCS) $(LIBKERN_ARCH_SRCS) $(COMPILER_RT_SRCS)
GNUEFI_SRCS	= $(LIBGNUEFI_SRCS) $(LIBGNUEFI_ARCH_SRCS)

#	src -> $(O)/src.o, for both .c and .S
toobj		= $(addprefix $(O)/,$(addsuffix .o,$(basename $(1))))

PROG_OBJS	= $(call toobj,$(PROG_SRCS)) $(O)/vers.o
LIBSA_OBJS	= $(call toobj,$(LIBSA_SRCS))
LIBKERN_OBJS	= $(call toobj,$(KERN_SRCS))
LIBZ_OBJS	= $(call toobj,$(LIBZ_SRCS))
LIBGNUEFI_OBJS	= $(call toobj,$(GNUEFI_SRCS))
CRT_OBJS	= $(call toobj,$(COMPILER_RT_SRCS))

ALL_OBJS	= $(PROG_OBJS) $(LIBSA_OBJS) $(LIBKERN_OBJS) $(LIBZ_OBJS) \
		  $(LIBGNUEFI_OBJS)

#	Link order from Makefile.efiboot: libsa is listed twice on purpose.
LIBS		= $(O)/libgnuefi.a $(O)/libsa.a $(O)/libz.a $(O)/libkern.a \
		  $(O)/libsa.a

#
#	Flags.  These are the flags the NetBSD build uses for this program,
#	with the sysroot and tooldir specific bits dropped.
#
#	-D__NetBSD__ replaces what the NetBSD cross compiler predefines: the
#	vendored sources use it to pick <sys/stdint.h> and <sys/exec_elf.h>
#	over the host's <stdint.h>/<elf.h>, so with -nostdinc every header
#	comes from this tree and no sysroot is needed.
#
#	gnu-efi is vendored unmodified, so it is told the same thing with its
#	own knobs: __GNU_EFI_NO_GLIBC selects its built-in ELF definitions
#	(inc/subst/elf.h) over <elf.h>, GNU_EFI_USE_EXTERNAL_STDARG makes it
#	use <stdarg.h>, and compat/ holds the three sysroot headers it expects
#	(<stdint.h>, <stddef.h>, <stdarg.h>), each a one-line include of the
#	<sys/...> version.
#

KLINKS		= $(O)/include

INCLUDES	= \
	-I$(KLINKS) \
	-Isrc/include \
	-I$(GNUEFI)/inc -I$(GNUEFI)/inc/$(GNUEFIARCH) -I$(GNUEFI)/inc/protocol \
	-Isys -I$(EFI) -I$(EFI)/$(TARGET) -I$(SA) \
	-Icommon/include -Icommon/include/libc \
	-I$(LIBC)/quad -I$(LIBC)/string -I$(LIBC)/hash/sha3 \
	-I$(LIBC)/arch/$(LIBKERN_ARCH)/string \
	-I$(LIBC)/arch/$(LIBKERN_ARCH)/atomic \
	-I$(KERN)/arch/$(LIBKERN_ARCH) \
	-I$(LIBZ) -I$(ZLIB) \
	-Isys/lib/libgnuefi -Isys/lib/libgnuefi/arch/$(LIBGNUEFI_ARCH) \
	-I$(GNUEFI)/lib \
	-Icompat

CPPFLAGS	= $(CPUFLAGS) $(TARGET_CPPFLAGS) $(OPT_CPPFLAGS) $(INCLUDES) \
	-nostdinc -D_STANDALONE -DEFIBOOT -DPROGRESS_FN=efi_progress \
	-D__NetBSD__ \
	-D__GNU_EFI_NO_GLIBC -DGNU_EFI_USE_EXTERNAL_STDARG \
	-DHEAP_VARIABLE \
	-DSUPPORT_CD9660 -D'devb2cdb(bno)=(bno)' \
	-DSUPPORT_DOSFS \
	-DLIBSA_ENABLE_LS_OP -DLIBSA_FFS_EI -DLIBSA_DISKLABEL_EI \
	-DDEFAULT_TIMEOUT=$(EFIBOOT_TIMEOUT) \
	-Wall -Wmissing-prototypes -Wno-pointer-sign

#	libsa's own CPPFLAGS (Makefile.efiboot: SAMISCCPPFLAGS, plus what
#	libsa/Makefile adds for this configuration).
SA_CPPFLAGS	= \
	-DLIBSA_PRINTF_LONGLONG_SUPPORT -DLIBSA_PRINTF_WIDTH_SUPPORT \
	-D'cdb2devb(bno)=(bno)' \
	-DCOMPAT_UFS -D__INTERNAL_LIBSA_CREAD -DLIBSA_BIENDIAN_SUPPORT

CFLAGS		= $(TARGET_CFLAGS) \
	-std=gnu11 -O2 -g -fpic -fshort-wchar -fno-strict-aliasing \
	-ffreestanding -fno-stack-protector \
	-Wno-address-of-packed-member -Wno-error=unused-but-set-variable
ifeq ($(WERROR),yes)
CFLAGS		+= -Werror
endif

AFLAGS		= -x assembler-with-cpp

#	The hand written libkern .S files have no .note.GNU-stack; GNU ld warns
#	about that even though it is meaningless for an EFI image.
LD_NOWARN	:= $(shell $(LD) --help 2>/dev/null | \
		     grep -q no-warn-execstack && echo --no-warn-execstack)

LDFLAGS		= -m $(LD_EMULATION) --no-dynamic-linker --noinhibit-exec \
	-nostdlib -T $(LDSCRIPT) -Bsymbolic -shared --defsym=EFI_SUBSYSTEM=0xa \
	$(LD_NOWARN)

#	Per group and per file warning tweaks, as in the NetBSD Makefiles.
$(LIBSA_OBJS):	XCPPFLAGS = $(SA_CPPFLAGS)
$(CRT_OBJS):	XCFLAGS = -Wno-missing-prototypes -Wno-old-style-definition \
			  -Wno-strict-prototypes -Wno-uninitialized
#	gnu-efi is not built with -Wmissing-prototypes upstream (_relocate,
#	_entry and friends have no header), so do not ask for it here.
$(LIBGNUEFI_OBJS) $(call toobj,$(GNUEFI)/gnuefi/reloc_$(GNUEFIARCH).c): \
		XCFLAGS = -Wno-missing-prototypes
$(O)/$(GNUEFI)/lib/boxdraw.o:	XCFLAGS = -Wno-missing-prototypes \
				  -Wno-missing-field-initializers
$(O)/$(GNUEFI)/lib/guid.o:	XCFLAGS = -Wno-missing-prototypes \
				  -Wno-missing-field-initializers
$(O)/$(GNUEFI)/lib/hw.o:	XCFLAGS = -Wno-missing-prototypes -Wno-shadow
$(O)/$(GNUEFI)/lib/smbios.o:	XCFLAGS = -Wno-missing-prototypes \
				  -Wno-int-to-pointer-cast
$(O)/$(UTIL)/snprintb.o:	XCFLAGS = -Wno-format-nonliteral
ifeq ($(EFIBOOT_ZFS),yes)
#	The vendored ZFS reader wants FreeBSD's include layout and a few libc
#	headers; src/zfs/compat/ has the shims, and none of it is visible to
#	the rest of the tree.
ZFS_CPPFLAGS	= -Isrc/zfs -Isrc/zfs/compat -I$(FBSD)/include \
		  -I$(FBSD)/stand/libsa/zfs -I$(FBSD)/sys/cddl/boot/zfs \
		  -I$(FBSD)/lz4 -include src/zfs/efizfs_compat.h
$(ZFS_OBJS):	XCPPFLAGS = $(ZFS_CPPFLAGS)
#	Upstream does not build this with our warning set; do not make its
#	warnings fatal (WERROR=yes applies to our own code).
$(ZFS_OBJS):	XCFLAGS = -Wno-missing-prototypes -Wno-unused-function \
			  -Wno-sign-compare -Wno-unused-but-set-variable \
			  -Wno-maybe-uninitialized -Wno-error
endif

ifneq ($(EFIBOOT_FREEBSD)$(EFIBOOT_LINUX),nono)
#	src/exec_hook.c is the exec_netbsd() the rest of efiboot calls;
#	rename the vendored one it falls back to.
$(call toobj,$(EFI)/exec.c):	XCPPFLAGS = -Dexec_netbsd=exec_netbsd_efiboot
endif

ifeq ($(EFIBOOT_LUA),yes)
#	Lua compiles against the shim headers in src/include/lua and FreeBSD's
#	liblua, which are on the path for these objects and nothing else.
#	-D_NETBSD_SOURCE because Lua's lprefix.h defines _XOPEN_SOURCE, which
#	is what otherwise stops <sys/types.h> from declaring u_long for
#	libsa's own header.
$(LUA_OBJS):	XCPPFLAGS = -Isrc/include/lua -I$(LIBLUA) -I$(LUA) \
			    -D_NETBSD_SOURCE -DLUA_PATH='"/boot/lua"'
#	Upstream Lua is not written to this tree's warning settings and is not
#	ours to fix: unused parameters, sign compares, missing prototypes.
$(LUA_OBJS):	XCFLAGS = -Wno-unused-parameter -Wno-sign-compare \
			  -Wno-missing-prototypes -Wno-unused-variable \
			  -Wno-unused-value -Wno-error
#	lstd.c takes the O_* flags and malloc/free from FreeBSD's <stand.h>,
#	which has both; libsa's has neither, so hand it the shims that do.
#	Without the second, malloc() is implicitly declared int and its pointer
#	is truncated on amd64.
$(call toobj,$(LIBLUA)/lstd.c):	XCPPFLAGS += -include fcntl.h \
					     -include stdlib.h
endif

#	"version" prints what upstream's version number was; only this file
#	needs it, so a re-vendor does not rebuild the tree.  The prerequisite
#	that goes with it is below "all", where a real rule cannot take the
#	default goal.
$(call toobj,src/buildinfo.c):	XCPPFLAGS = -DEFIBOOT_BASE_REV='"$(BASEREV)"'

#	Likewise src/bootcfg.c is the parsebootconf() boot.c calls.
$(call toobj,$(EFI)/bootmenu.c):	XCPPFLAGS = \
	-Dparsebootconf=parsebootconf_efiboot
#	From libkern/Makefile.compiler-rt.
$(O)/$(CRT)/int_util.o:		XCPPFLAGS = -DKERNEL_USE
$(O)/$(CRT)/udivmoddi4.o:	XCFLAGS += -fnon-call-exceptions

#
#	Rules.
#

ifeq ($(V),1)
Q =
else
Q = @
endif

all: $(O)/$(PROG)

#	-DEFIBOOT_BASE_REV comes out of the vendored version file: re-read it.
$(call toobj,src/buildinfo.c):	$(BASEREVFILE)

#	Flags live in these files, so a change to them invalidates the objects.
$(ALL_OBJS): $(MAKEFILE_LIST)

#	The "machine", "x86", ... include links that the NetBSD build creates
#	with bsd.klinks.mk.
$(KLINKS)/.stamp:
	$(Q)mkdir -p $(KLINKS)
	$(Q)ln -sfn $(TOPDIR)/sys/arch/$(MACHINE_INCLUDE)/include $(KLINKS)/machine
	$(Q)for a in amd64 i386 x86; do \
		test -d $(TOPDIR)/sys/arch/$$a/include && \
		    ln -sfn $(TOPDIR)/sys/arch/$$a/include $(KLINKS)/$$a; \
	done
	$(Q)touch $@

$(O)/vers.c: $(VERSIONFILE) $(TOPDIR)/sys/conf/newvers_stand.sh
	@echo "  VERS    $@"
	$(Q)mkdir -p $(O)
	$(Q)cd $(O) && TOOL_AWK=awk TOOL_DATE=date sh \
	    $(TOPDIR)/sys/conf/newvers_stand.sh -m $(VERSIONMACHINE) \
	    $(if $(SOURCE_DATE_EPOCH),-D $(SOURCE_DATE_EPOCH)) \
	    $(TOPDIR)/$(VERSIONFILE) $(NEWVERSWHAT)

$(O)/vers.o: $(O)/vers.c | $(KLINKS)/.stamp
	@echo "  CC      $(<:$(O)/%=%)"
	$(Q)$(CC) $(CPPFLAGS) $(XCPPFLAGS) $(CFLAGS) $(XCFLAGS) \
	    -MD -MP -c -o $@ $<

$(O)/%.o: %.c | $(KLINKS)/.stamp
	@echo "  CC      $<"
	$(Q)mkdir -p $(dir $@)
	$(Q)$(CC) $(XCPPFLAGS) $(CPPFLAGS) $(CFLAGS) $(XCFLAGS) \
	    -MD -MP -c -o $@ $<

$(O)/%.o: %.S | $(KLINKS)/.stamp
	@echo "  AS      $<"
	$(Q)mkdir -p $(dir $@)
	$(Q)$(CC) $(CPPFLAGS) $(XCPPFLAGS) $(AFLAGS) -MD -MP -c -o $@ $<

$(O)/libsa.a: $(LIBSA_OBJS)
	@echo "  AR      $@"
	$(Q)rm -f $@ && $(AR) crD $@ $^

$(O)/libkern.a: $(LIBKERN_OBJS)
	@echo "  AR      $@"
	$(Q)rm -f $@ && $(AR) crD $@ $^

$(O)/libz.a: $(LIBZ_OBJS)
	@echo "  AR      $@"
	$(Q)rm -f $@ && $(AR) crD $@ $^

$(O)/libgnuefi.a: $(LIBGNUEFI_OBJS)
	@echo "  AR      $@"
	$(Q)rm -f $@ && $(AR) crD $@ $^

$(O)/$(PROG).so: $(PROG_OBJS) $(LIBS) $(LDSCRIPT) $(MAKEFILE_LIST)
	@echo "  LD      $@"
	$(Q)$(LD) $(LDFLAGS) -o $@.tmp $(PROG_OBJS) $(LIBS)
	$(Q)if $(OBJDUMP) -t $@.tmp | grep '\*UND\*'; then \
		echo "Undefined symbols" >&2; rm -f $@.tmp; exit 1; \
	fi
	$(Q)mv $@.tmp $@

#	Section list from gnu-efi's own Make.rules (plus .dynsym, which
#	Makefile.efiboot copies).  .rodata matters: since gnu-efi 4.x the
#	linker script gives it its own section instead of folding it into
#	.data, so leaving it out produces an image with no string literals.
$(O)/$(PROG): $(O)/$(PROG).so
	@echo "  OBJCOPY $@"
	$(Q)$(OBJCOPY) -j .text -j .sdata -j .data -j .rodata -j .dynamic \
	    -j .dynsym -j .rel -j .rela -j .rel.* -j .rela.* -j .rel* \
	    -j .rela* -j .areloc -j .reloc \
	    $(OBJCOPY_FORMAT) $< $@
	@echo "  ==>     $@"

#
#	Boot the result under OVMF.  The ESP is served to the firmware
#	straight out of a directory, so there is no image to build.
#
#	Quit QEMU with "C-a x".  The ESP is handed to the firmware straight out
#	of a directory (QEMU's vvfat), so drop a kernel into build/<target>/esp
#	and it will show up as hd0 in the bootloader.
QEMU.bootx64	 = qemu-system-x86_64
QEMU.bootia32	 = qemu-system-i386
QEMU		?= $(QEMU.$(TARGET))

OVMF_CODE.bootx64  = /usr/share/OVMF/OVMF_CODE_4M.fd /usr/share/edk2/x64/OVMF_CODE.fd
OVMF_VARS.bootx64  = /usr/share/OVMF/OVMF_VARS_4M.fd /usr/share/edk2/x64/OVMF_VARS.fd
OVMF_CODE.bootia32 = /usr/share/OVMF/OVMF32_CODE_4M.fd /usr/share/edk2/ia32/OVMF_CODE.fd
OVMF_VARS.bootia32 = /usr/share/OVMF/OVMF32_VARS_4M.fd /usr/share/edk2/ia32/OVMF_VARS.fd
OVMF_CODE	?= $(firstword $(wildcard $(OVMF_CODE.$(TARGET))))
OVMF_VARS	?= $(firstword $(wildcard $(OVMF_VARS.$(TARGET))))

QEMUFLAGS	?= -m 512 -machine q35 -display none -serial mon:stdio -no-reboot

#	TFTPDIR=<dir> serves <dir> from QEMU's built-in TFTP server at
#	10.0.2.2, which is what "boot net0:<file>" then talks to.  Without it
#	QEMU's default NIC is used, which still answers DHCP.
BOOTFILE	?= netbsd
ifneq ($(TFTPDIR),)
QEMUNET		 = -netdev user,id=n0,tftp=$(TFTPDIR),bootfile=$(BOOTFILE) \
		   -device e1000,netdev=n0
endif

ESP		?= $(O)/esp
ESPNAME.bootx64	 = BOOTX64.EFI
ESPNAME.bootia32 = BOOTIA32.EFI

esp: $(O)/$(PROG)
	$(Q)mkdir -p $(ESP)/EFI/BOOT
	$(Q)cp $(O)/$(PROG) $(ESP)/EFI/BOOT/$(ESPNAME.$(TARGET))
	@echo "  ==>     $(ESP)/EFI/BOOT/$(ESPNAME.$(TARGET))"
ifeq ($(EFIBOOT_LUA),yes)
#	The menu scripts, where the loader looks for them.  Only with Lua
#	built in; without it they would be dead weight on the ESP.
	$(Q)mkdir -p $(ESP)/boot/lua
	$(Q)cp $(TOPDIR)/boot/lua/loader.lua $(TOPDIR)/boot/lua/menu.lua \
	    $(ESP)/boot/lua/
	@echo "  ==>     $(ESP)/boot/lua/{loader,menu}.lua"
endif

$(O)/ovmf_vars.fd:
	@test -n "$(OVMF_VARS)" || \
	    { echo "no OVMF variable store found; set OVMF_VARS=" >&2; exit 1; }
	$(Q)cp $(OVMF_VARS) $@

qemu: esp $(O)/ovmf_vars.fd
	@test -n "$(OVMF_CODE)" || \
	    { echo "no OVMF firmware found; set OVMF_CODE=" >&2; exit 1; }
	$(QEMU) $(QEMUFLAGS) $(QEMUNET) \
	    -drive if=pflash,format=raw,unit=0,readonly=on,file=$(OVMF_CODE) \
	    -drive if=pflash,format=raw,unit=1,file=$(O)/ovmf_vars.fd \
	    -drive file=fat:rw:$(ESP),format=raw,if=ide

#
#	Housekeeping.
#

clean:
	rm -rf $(O)

cleandir distclean:
	rm -rf build

sync:
	$(TOPDIR)/tools/sync-from-netminix.sh $(NETMINIX_SRC)

#	gnu-efi comes from upstream, not from netminix; GNU_EFI_REF picks the
#	tag/branch (default: the version in sys/external/bsd/gnu-efi/VERSION).
update-gnu-efi:
	$(TOPDIR)/tools/update-gnu-efi.sh $(GNU_EFI_REF)

#	The ZFS reader comes from a FreeBSD source tree.
update-freebsd-zfs:
	$(TOPDIR)/tools/update-freebsd-zfs.sh $(FREEBSD_SRC)

#	So does Lua: upstream Lua as FreeBSD carries it, plus the standalone
#	glue that makes it build without floating point.
update-lua:
	$(TOPDIR)/tools/update-lua.sh $(FREEBSD_SRC)

#	What this directory was built with, and the check on its own.
config:
	@echo "current:   $(CONFIG_SIG)"
	@echo "recorded:  $$(cat $(CONFIG_FILE) 2>/dev/null || echo '(nothing yet)')"

reconfig:
	@:		# the comparison above has already run

TARGETS = $(patsubst mk/%.mk,%,$(filter-out mk/sources.mk,$(wildcard mk/*.mk)))

help:
	@echo "targets:   $(TARGETS)   (make TARGET=<name>)"
	@echo "current:   TARGET=$(TARGET) -> $(O)/$(PROG)"
	@echo "toolchain: CC=$(CC) LD=$(LD) OBJCOPY=$(OBJCOPY)"
	@echo "options:   EFIBOOT_ACPI=$(EFIBOOT_ACPI)" \
	    "EFIBOOT_MULTIBOOT2=$(EFIBOOT_MULTIBOOT2)" \
	    "EFIBOOT_FDT=$(EFIBOOT_FDT) EFIBOOT_MINIX=$(EFIBOOT_MINIX)" \
	    "EFIBOOT_FREEBSD=$(EFIBOOT_FREEBSD) EFIBOOT_LINUX=$(EFIBOOT_LINUX)" \
	    "EFIBOOT_ZFS=$(EFIBOOT_ZFS) EFIBOOT_LUA=$(EFIBOOT_LUA)"
	@echo "gnu-efi:   $(shell sed -n 's/^version:[[:space:]]*/version /p' \
	    $(TOPDIR)/sys/external/bsd/gnu-efi/VERSION 2>/dev/null)"
	@echo "rules:     all esp qemu clean cleandir config reconfig sync" \
	    "update-gnu-efi update-freebsd-zfs update-lua help"
ifeq ($(EFIBOOT_LUA),yes)
	@echo "lua:       $(shell cat $(TOPDIR)/lua/VERSION 2>/dev/null)"
endif
	@echo "objects:   $(words $(ALL_OBJS)) in $(O)"

.PHONY: all clean cleandir distclean esp qemu config reconfig sync \
	update-lua update-gnu-efi \
	update-freebsd-zfs help
.SUFFIXES:
.SECONDARY:

-include $(ALL_OBJS:.o=.d)
