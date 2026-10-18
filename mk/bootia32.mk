#	Target configuration for bootia32.efi (i386 UEFI).
#	Mirrors sys/stand/efiboot/bootia32/Makefile.
#
#	Built with the same x86 compiler as bootx64, using -m32, so a multilib
#	gcc (Debian/Ubuntu: gcc-multilib) is enough -- no separate cross
#	toolchain needed.

PROG		= bootia32.efi
NEWVERSWHAT	= "efiboot (ia32)"
VERSIONMACHINE	= i386

GNUEFIARCH	= ia32
LIBKERN_ARCH	= i386
LIBGNUEFI_ARCH	= i386
MACHINE_INCLUDE	= i386
LD_EMULATION	= elf_i386
OBJCOPY_FORMAT	= --subsystem efi-app --target=pei-i386

CPUFLAGS	= -m32 -march=i686 -mtune=i686

EFIBOOT_ACPI		?= yes
EFIBOOT_MULTIBOOT2	?= yes
EFIBOOT_FDT		?= no
EFIBOOT_MINIX		?= no
EFIBOOT_ZFS		?= no	# untested on i386
EFIBOOT_LINUX		?= no	# x86-64 kernels only
EFIBOOT_FREEBSD		?= no	# amd64 kernels only

TARGET_CPPFLAGS	= -DEFIBOOT_X86 -DEFIBOOT_ALLOCATE_MAX_ADDRESS=0x100000000ULL
TARGET_CFLAGS	= -DACPI_32BIT_PHYSICAL_ADDRESS \
		  -DEFIBOOT_ALIGN=0x200000 -DEFIBOOT_MODULE_MACHINE='"i386"'

# EXTRA_SOURCES from bootia32/Makefile (.PATH ../x86).
EXTRA_SRCS	= \
	$(EFI)/bootia32/efibootia32.c \
	$(EFI)/x86/efibootx86.c \
	$(EFI)/x86/bootinfo.c \
	$(EFI)/x86/efimemory.c \
	$(EFI)/bootia32/startprog32.S \
	$(EFI)/bootia32/multiboot32.S

LIBKERN_ARCH_SRCS = \
	$(KERN)/arch/i386/random.S \
	$(KERN)/arch/i386/scanc.S \
	$(KERN)/arch/i386/skpc.S \
	$(LIBC)/arch/i386/atomic/atomic.S \
	$(LIBC)/arch/i386/gen/byte_swap_2.S \
	$(LIBC)/arch/i386/gen/byte_swap_4.S \
	$(LIBC)/arch/i386/string/ffs.S \
	$(LIBC)/arch/i386/string/memchr.S \
	$(LIBC)/arch/i386/string/memcpy.S \
	$(LIBC)/arch/i386/string/memmove.S \
	$(LIBC)/arch/i386/string/memset.S \
	$(LIBC)/arch/i386/string/strcat.S \
	$(LIBC)/arch/i386/string/strchr.S \
	$(LIBC)/arch/i386/string/strcmp.S \
	$(LIBC)/arch/i386/string/strcpy.S \
	$(LIBC)/arch/i386/string/strlen.S \
	$(LIBC)/arch/i386/string/strrchr.S \
	$(LIBC)/gen/bswap64.c \
	$(LIBC)/atomic/atomic_add_64_cas.c \
	$(LIBC)/atomic/atomic_add_64_nv_cas.c \
	$(LIBC)/atomic/atomic_and_64_cas.c \
	$(LIBC)/atomic/atomic_and_64_nv_cas.c \
	$(LIBC)/atomic/atomic_cas_64_cas.c \
	$(LIBC)/atomic/atomic_dec_64_cas.c \
	$(LIBC)/atomic/atomic_dec_64_nv_cas.c \
	$(LIBC)/atomic/atomic_inc_64_cas.c \
	$(LIBC)/atomic/atomic_inc_64_nv_cas.c \
	$(LIBC)/atomic/atomic_nand_64_cas.c \
	$(LIBC)/atomic/atomic_or_64_cas.c \
	$(LIBC)/atomic/atomic_or_64_nv_cas.c \
	$(LIBC)/atomic/atomic_sub_64_cas.c \
	$(LIBC)/atomic/atomic_swap_64_cas.c \
	$(LIBC)/atomic/atomic_xor_64_cas.c

LIBGNUEFI_ARCH_SRCS = \
	$(GNUEFI)/lib/ia32/initplat.c \
	$(GNUEFI)/lib/ia32/math.c \
	$(GNUEFI)/lib/ia32/efi_stub.S \
	$(GNUEFI)/lib/ia32/setjmp.S
