#	Target configuration for bootx64.efi (amd64 / x86_64 UEFI).
#	Mirrors sys/stand/efiboot/bootx64/Makefile.

PROG		= bootx64.efi
NEWVERSWHAT	= "EFI Boot (x64)"
VERSIONMACHINE	= amd64

GNUEFIARCH	= x86_64
LIBKERN_ARCH	= x86_64
LIBGNUEFI_ARCH	= x86_64
MACHINE_INCLUDE	= amd64
LD_EMULATION	= elf_x86_64
OBJCOPY_FORMAT	= --subsystem efi-app --target=pei-x86-64

CPUFLAGS	= -march=x86-64

EFIBOOT_ACPI		?= yes
EFIBOOT_MULTIBOOT2	?= yes
EFIBOOT_FDT		?= no
EFIBOOT_MINIX		?= no
EFIBOOT_ZFS		?= yes
EFIBOOT_LINUX		?= yes
EFIBOOT_FREEBSD		?= yes

TARGET_CPPFLAGS	= -DEFI_FUNCTION_WRAPPER -DEFIBOOT_X86 \
		  -DEFIBOOT_ALLOCATE_MAX_ADDRESS=0x100000000ULL
TARGET_CFLAGS	= -mno-red-zone -DACPI_64BIT_PHYSICAL_ADDRESS \
		  -DEFIBOOT_ALIGN=0x200000 -DEFIBOOT_MODULE_MACHINE='"amd64"'

# EXTRA_SOURCES from bootx64/Makefile (.PATH ../x86).
EXTRA_SRCS	= \
	$(EFI)/bootx64/efibootx64.c \
	$(EFI)/x86/efibootx86.c \
	$(EFI)/x86/bootinfo.c \
	$(EFI)/x86/efimemory.c \
	$(EFI)/bootx64/startprog64.S \
	$(EFI)/bootx64/multiboot64.S

LIBKERN_ARCH_SRCS = \
	$(KERN)/arch/x86_64/random.S \
	$(KERN)/arch/x86_64/scanc.S \
	$(KERN)/arch/x86_64/skpc.S \
	$(LIBC)/arch/x86_64/atomic/atomic.S \
	$(LIBC)/arch/x86_64/gen/byte_swap_2.S \
	$(LIBC)/arch/x86_64/gen/byte_swap_4.S \
	$(LIBC)/arch/x86_64/gen/byte_swap_8.S \
	$(LIBC)/arch/x86_64/string/ffs.S \
	$(LIBC)/arch/x86_64/string/memchr.S \
	$(LIBC)/arch/x86_64/string/memcpy.S \
	$(LIBC)/arch/x86_64/string/memmove.S \
	$(LIBC)/arch/x86_64/string/memset.S \
	$(LIBC)/arch/x86_64/string/strcat.S \
	$(LIBC)/arch/x86_64/string/strchr.S \
	$(LIBC)/arch/x86_64/string/strcmp.S \
	$(LIBC)/arch/x86_64/string/strcpy.S \
	$(LIBC)/arch/x86_64/string/strlen.S \
	$(LIBC)/arch/x86_64/string/strrchr.S

LIBGNUEFI_ARCH_SRCS = \
	$(GNUEFI)/lib/x86_64/callwrap.c \
	$(GNUEFI)/lib/x86_64/initplat.c \
	$(GNUEFI)/lib/x86_64/math.c \
	$(GNUEFI)/lib/x86_64/efi_stub.S \
	$(GNUEFI)/lib/x86_64/setjmp.S
