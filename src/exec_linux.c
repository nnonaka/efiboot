/*
 * Boot a Linux/x86-64 kernel.
 *
 * The 64-bit boot protocol, as a UEFI loader uses it: load the kernel's
 * protected mode image, fill in the "zero page" (struct boot_params) with the
 * setup header, the command line, the initrd, the framebuffer and the EFI
 * state, leave boot services, and jump to the 64-bit entry point with %rsi
 * pointing at the zero page.  The kernel's EFI stub is not involved: this is
 * the same handoff a BIOS loader does, with efi_info filled in so that the
 * kernel knows the firmware is still there.
 *
 * Written against Limine's implementation, which was the reference for the
 * layouts and the order of operations:
 *	common/protos/linux_x86.c		(the protocol)
 *	common/protos/linux_64.asm_uefi_x86_64	(the handoff, see
 *						 src/linux_tramp.S)
 *	Limine is Copyright (C) 2019-2026 Mintsuki and contributors,
 *	BSD-2-Clause.
 * and against Documentation/arch/x86/boot.rst in the Linux tree.
 *
 * Not implemented: the 32-bit entry (a kernel without XLF_KERNEL_64 is
 * refused), loading above 4GiB, the EFI handover protocol, setup_data beyond
 * the 128 e820 entries the zero page holds, and TPM measurement.
 */

#include <sys/param.h>

#include "efiboot.h"

#include <lib/libsa/stand.h>

#include "x86/efibootx86.h"
#ifdef EFIBOOT_ACPI
#include "efiacpi.h"
#endif
#include "efilinux.h"

#define LINUX_HDR_MAGIC		0x53726448	/* "HdrS" at 0x202 */

#define LOADFLAGS_LOADED_HIGH	0x01
#define LOADFLAGS_QUIET		0x20

#define XLF_KERNEL_64		0x01
#define XLF_CAN_BE_LOADED_ABOVE_4G 0x02

#define VIDEO_TYPE_EFI		0x70

#define E820_RAM		1
#define E820_RESERVED		2
#define E820_ACPI		3
#define E820_NVS		4
#define E820_UNUSABLE		5
#define E820_PMEM		7

#define E820_MAX_ENTRIES_ZEROPAGE 128

/* Everything below sits inside the 4KiB zero page, at fixed offsets. */

struct linux_screen_info {
	uint8_t		reserved_00[6];
	uint8_t		orig_video_mode;
	uint8_t		orig_video_cols;
	uint8_t		flags;
	uint8_t		reserved_09[1];
	uint16_t	orig_video_ega_bx;
	uint8_t		reserved_0c[2];
	uint8_t		orig_video_lines;
	uint8_t		orig_video_isVGA;
	uint16_t	orig_video_points;
	uint16_t	lfb_width;
	uint16_t	lfb_height;
	uint16_t	lfb_depth;
	uint32_t	lfb_base;
	uint32_t	lfb_size;
	uint8_t		reserved_20[4];
	uint16_t	lfb_linelength;
	uint8_t		red_size;
	uint8_t		red_pos;
	uint8_t		green_size;
	uint8_t		green_pos;
	uint8_t		blue_size;
	uint8_t		blue_pos;
	uint8_t		reserved_2c[10];
	uint32_t	capabilities;
	uint32_t	ext_lfb_base;
	uint8_t		reserved_3e[2];
} __packed;

struct linux_efi_info {
	uint32_t	efi_loader_signature;
	uint32_t	efi_systab;
	uint32_t	efi_memdesc_size;
	uint32_t	efi_memdesc_version;
	uint32_t	efi_memmap;
	uint32_t	efi_memmap_size;
	uint32_t	efi_systab_hi;
	uint32_t	efi_memmap_hi;
} __packed;

struct linux_e820_entry {
	uint64_t	addr;
	uint64_t	size;
	uint32_t	type;
} __packed;

struct linux_setup_header {
	uint8_t		setup_sects;		/* 0x1f1 */
	uint8_t		reserved_1f2[2];
	uint8_t		reserved_1f4[4];
	uint8_t		reserved_1f8[2];
	uint16_t	vid_mode;		/* 0x1fa */
	uint8_t		reserved_1fc[2];
	uint8_t		reserved_1fe[2];
	uint8_t		jump[2];		/* 0x200 */
	uint32_t	header;			/* 0x202, "HdrS" */
	uint16_t	version;		/* 0x206 */
	uint8_t		reserved_208[4];
	uint8_t		reserved_20c[2];
	uint16_t	kernel_version;		/* 0x20e */
	uint8_t		type_of_loader;		/* 0x210 */
	uint8_t		loadflags;		/* 0x211 */
	uint8_t		reserved_212[2];
	uint32_t	code32_start;		/* 0x214 */
	uint32_t	ramdisk_image;		/* 0x218 */
	uint32_t	ramdisk_size;		/* 0x21c */
	uint8_t		reserved_220[4];
	uint16_t	heap_end_ptr;		/* 0x224 */
	uint8_t		reserved_226[1];
	uint8_t		reserved_227[1];
	uint32_t	cmd_line_ptr;		/* 0x228 */
	uint32_t	initrd_addr_max;	/* 0x22c */
	uint32_t	kernel_alignment;	/* 0x230 */
	uint8_t		relocatable_kernel;	/* 0x234 */
	uint8_t		reserved_235[1];
	uint16_t	xloadflags;		/* 0x236 */
	uint32_t	cmdline_size;		/* 0x238 */
	uint8_t		reserved_23c[4];
	uint8_t		reserved_240[8];
	uint8_t		reserved_248[4];
	uint8_t		reserved_24c[4];
	uint64_t	setup_data;		/* 0x250 */
	uint64_t	pref_address;		/* 0x258 */
	uint32_t	init_size;		/* 0x260 */
	uint8_t		reserved_264[4];
	uint8_t		reserved_268[4];
} __packed;

struct linux_boot_params {
	struct linux_screen_info screen_info;		/* 0x000 */
	uint8_t		reserved_040[0x30];
	uint64_t	acpi_rsdp_addr;			/* 0x070 */
	uint8_t		reserved_078[0x148];
	struct linux_efi_info efi_info;			/* 0x1c0 */
	uint8_t		reserved_1e0[8];
	uint8_t		e820_entries;			/* 0x1e8 */
	uint8_t		reserved_1e9[3];
	uint8_t		secure_boot;			/* 0x1ec */
	uint8_t		reserved_1ed[4];
	struct linux_setup_header hdr;			/* 0x1f1 */
	uint8_t		reserved_26c[0x290 - 0x26c];
	uint8_t		edd_mbr_sig_buffer[0x40];	/* 0x290 */
	struct linux_e820_entry e820_table[E820_MAX_ENTRIES_ZEROPAGE];
	uint8_t		reserved_cd0[0x330];
} __packed;

__CTASSERT(offsetof(struct linux_boot_params, acpi_rsdp_addr) == 0x070);
__CTASSERT(offsetof(struct linux_boot_params, efi_info) == 0x1c0);
__CTASSERT(offsetof(struct linux_boot_params, e820_entries) == 0x1e8);
__CTASSERT(offsetof(struct linux_boot_params, secure_boot) == 0x1ec);
__CTASSERT(offsetof(struct linux_boot_params, hdr) == 0x1f1);
__CTASSERT(offsetof(struct linux_boot_params, hdr.version) == 0x206);
__CTASSERT(offsetof(struct linux_boot_params, hdr.type_of_loader) == 0x210);
__CTASSERT(offsetof(struct linux_boot_params, hdr.cmd_line_ptr) == 0x228);
__CTASSERT(offsetof(struct linux_boot_params, hdr.xloadflags) == 0x236);
__CTASSERT(offsetof(struct linux_boot_params, hdr.pref_address) == 0x258);
__CTASSERT(offsetof(struct linux_boot_params, hdr.init_size) == 0x260);
__CTASSERT(offsetof(struct linux_boot_params, edd_mbr_sig_buffer) == 0x290);
__CTASSERT(offsetof(struct linux_boot_params, e820_table) == 0x2d0);
__CTASSERT(sizeof(struct linux_boot_params) == 4096);

/*
 * Memory for things the kernel reaches through 32-bit pointers in the zero
 * page, so all of it has to live below 4GiB.
 */
static void *
linux_alloc_low(size_t len, uint64_t align, EFI_PHYSICAL_ADDRESS at)
{
	EFI_PHYSICAL_ADDRESS addr;
	EFI_STATUS status;
	UINTN pages;

	if (at != 0) {
		addr = at;
		pages = EFI_SIZE_TO_PAGES(len);
		status = uefi_call_wrapper(BS->AllocatePages, 4,
		    AllocateAddress, EfiLoaderData, pages, &addr);
		return EFI_ERROR(status) ? NULL : (void *)(uintptr_t)addr;
	}

	pages = EFI_SIZE_TO_PAGES(len + (align > EFI_PAGE_SIZE ? align : 0));
	addr = 0xffffffffULL;
	status = uefi_call_wrapper(BS->AllocatePages, 4, AllocateMaxAddress,
	    EfiLoaderData, pages, &addr);
	if (EFI_ERROR(status))
		return NULL;
	if (align > EFI_PAGE_SIZE)
		addr = (addr + align - 1) & ~(align - 1);

	return (void *)(uintptr_t)addr;
}

/*
 * Read until the end of the file.  The size is not asked for up front for two
 * reasons: a file opened on the ESP is a raw device as far as libsa is
 * concerned, where neither fstat() nor SEEK_END works, and libsa's read()
 * inflates gzipped files as it goes (lib/libsa/cread.c), so the size on disk
 * is not the size of what arrives here anyway.
 */
static ssize_t
linux_read_all(int fd, void *buf, size_t max)
{
	size_t done = 0;
	ssize_t got;

	while (done < max) {
		got = read(fd, (char *)buf + done, max - done);
		if (got < 0)
			return -1;
		if (got == 0)
			break;
		done += got;
		twiddle();
	}

	return done;
}

/*
 * The same, for a file that has to be grown into because its size is not
 * known in advance: read it into pool memory, doubling as needed, then hand
 * back a page aligned copy below 4GiB.
 */
#define LINUX_READ_CHUNK	(1024 * 1024)

static void *
linux_read_file_low(int fd, size_t *lenp)
{
	EFI_STATUS status;
	void *pool, *bigger, *out;
	size_t cap = 8 * 1024 * 1024, len = 0;
	ssize_t got;

	status = uefi_call_wrapper(BS->AllocatePool, 3, EfiLoaderData, cap,
	    &pool);
	if (EFI_ERROR(status))
		return NULL;

	for (;;) {
		size_t want = MIN(cap - len, LINUX_READ_CHUNK);

		got = read(fd, (char *)pool + len, want);
		if (got < 0) {
			uefi_call_wrapper(BS->FreePool, 1, pool);
			return NULL;
		}
		len += got;
		twiddle();
		if (got == 0)
			break;
		if (len < cap)
			continue;

		status = uefi_call_wrapper(BS->AllocatePool, 3, EfiLoaderData,
		    cap * 2, &bigger);
		if (EFI_ERROR(status)) {
			uefi_call_wrapper(BS->FreePool, 1, pool);
			return NULL;
		}
		memcpy(bigger, pool, len);
		uefi_call_wrapper(BS->FreePool, 1, pool);
		pool = bigger;
		cap *= 2;
	}

	out = len == 0 ? NULL : linux_alloc_low(len, EFI_PAGE_SIZE, 0);
	if (out != NULL)
		memcpy(out, pool, len);
	uefi_call_wrapper(BS->FreePool, 1, pool);
	*lenp = len;

	return out;
}

bool
exec_linux_probe(const char *fname)
{
	uint32_t magic;
	bool islinux;
	int fd;

	fd = open(fname, 0);
	if (fd < 0)
		return false;

	islinux = false;
	if (lseek(fd, 0x202, SEEK_SET) == 0x202 &&
	    read(fd, &magic, sizeof(magic)) == sizeof(magic))
		islinux = magic == LINUX_HDR_MAGIC;
	close(fd);

	return islinux;
}

/*
 * The command line, with the initrd= argument taken out (that one is for us,
 * not for the kernel), and the initrd path it named.
 */
static char *
linux_cmdline(const char *args, char *initrd, size_t initrdlen)
{
	static char buf[2048];
	const char *p, *word;
	size_t len, used = 0;

	*initrd = '\0';

	for (p = args == NULL ? "" : args; *p != '\0'; ) {
		while (*p == ' ' || *p == '\t')
			p++;
		word = p;
		while (*p != '\0' && *p != ' ' && *p != '\t')
			p++;
		len = p - word;
		if (len == 0)
			continue;

		if (len > 7 && strncmp(word, "initrd=", 7) == 0) {
			if (len - 7 < initrdlen) {
				memcpy(initrd, word + 7, len - 7);
				initrd[len - 7] = '\0';
			}
			continue;
		}

		if (used + len + 2 > sizeof(buf))
			break;
		if (used != 0)
			buf[used++] = ' ';
		memcpy(buf + used, word, len);
		used += len;
	}
	buf[used] = '\0';

	return buf;
}

static int
linux_load_initrd(const char *path, struct linux_setup_header *hdr)
{
	void *buf;
	uint64_t max;
	size_t len;
	int fd;

	fd = open(path, 0);
	if (fd < 0) {
		printf("boot: %s: %s\n", path, strerror(errno));
		return errno;
	}

	buf = linux_read_file_low(fd, &len);
	close(fd);
	if (buf == NULL) {
		printf("boot: %s: cannot read the initrd\n", path);
		return EIO;
	}

	/*
	 * initrd_addr_max is where the kernel can still reach it; it is a
	 * 32-bit field, and so are ramdisk_image/ramdisk_size.
	 */
	max = hdr->initrd_addr_max != 0 ? hdr->initrd_addr_max : 0x37ffffff;
	if (max > 0xffffffffULL)
		max = 0xffffffffULL;
	if ((uint64_t)(uintptr_t)buf + len > max) {
		printf("boot: initrd landed above 0x%llx, where the kernel "
		    "cannot reach it\n", (unsigned long long)max);
		return ENOMEM;
	}

	hdr->ramdisk_image = (uint32_t)(uintptr_t)buf;
	hdr->ramdisk_size = (uint32_t)len;

	printf("boot: initrd %s at 0x%llx (%llu bytes)\n", path,
	    (unsigned long long)(uintptr_t)buf, (unsigned long long)len);

	return 0;
}

static void
linux_set_screen_info(struct linux_boot_params *bp)
{
	EFI_GRAPHICS_OUTPUT_PROTOCOL *gop;
	EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *info;
	struct linux_screen_info *si = &bp->screen_info;

	gop = efi_gop_found();
	if (gop == NULL || gop->Mode == NULL || gop->Mode->Info == NULL ||
	    gop->Mode->FrameBufferBase == 0)
		return;
	info = gop->Mode->Info;

	si->orig_video_isVGA = VIDEO_TYPE_EFI;
	si->lfb_width = info->HorizontalResolution;
	si->lfb_height = info->VerticalResolution;
	si->lfb_base = (uint32_t)gop->Mode->FrameBufferBase;
	si->ext_lfb_base = (uint32_t)(gop->Mode->FrameBufferBase >> 32);
	if (si->ext_lfb_base != 0)
		si->capabilities |= 0x02;	/* VIDEO_CAPABILITY_64BIT_BASE */
	si->lfb_size = gop->Mode->FrameBufferSize;
	si->lfb_linelength = info->PixelsPerScanLine * 4;
	si->lfb_depth = 32;

	switch (info->PixelFormat) {
	case PixelBlueGreenRedReserved8BitPerColor:
		si->red_size = si->green_size = si->blue_size = 8;
		si->red_pos = 16;
		si->green_pos = 8;
		si->blue_pos = 0;
		break;
	case PixelRedGreenBlueReserved8BitPerColor:
		si->red_size = si->green_size = si->blue_size = 8;
		si->red_pos = 0;
		si->green_pos = 8;
		si->blue_pos = 16;
		break;
	default:
		si->orig_video_isVGA = 0;	/* cannot describe it */
		break;
	}
}

static uint32_t
linux_e820_type(UINT32 efitype)
{
	switch (efitype) {
	case EfiLoaderCode:
	case EfiLoaderData:
	case EfiBootServicesCode:
	case EfiBootServicesData:
	case EfiConventionalMemory:
		return E820_RAM;
	case EfiACPIReclaimMemory:
		return E820_ACPI;
	case EfiACPIMemoryNVS:
		return E820_NVS;
	case EfiUnusableMemory:
		return E820_UNUSABLE;
	case EfiPersistentMemory:
		return E820_PMEM;
	default:
		return E820_RESERVED;
	}
}

/*
 * Turn the EFI memory map into the e820 table, merging neighbours of the
 * same type as they are added.
 */
static void
linux_set_e820(struct linux_boot_params *bp, EFI_MEMORY_DESCRIPTOR *memmap,
    UINTN nentries, UINTN descsize)
{
	EFI_MEMORY_DESCRIPTOR *md;
	struct linux_e820_entry *e;
	uint64_t addr, size;
	uint32_t type;
	UINTN i;
	int n = 0;

	for (i = 0, md = memmap; i < nentries;
	    i++, md = NextMemoryDescriptor(md, descsize)) {
		addr = md->PhysicalStart;
		size = (uint64_t)md->NumberOfPages * EFI_PAGE_SIZE;
		type = linux_e820_type(md->Type);
		if (size == 0)
			continue;

		if (n > 0) {
			e = &bp->e820_table[n - 1];
			if (e->type == type && e->addr + e->size == addr) {
				e->size += size;
				continue;
			}
		}
		if (n == E820_MAX_ENTRIES_ZEROPAGE)
			break;
		e = &bp->e820_table[n++];
		e->addr = addr;
		e->size = size;
		e->type = type;
	}

	bp->e820_entries = n;
}

int
exec_linux(const char *fname, const char *args)
{
	char initrd[PATH_MAX];
	struct linux_boot_params *bp;
	struct linux_setup_header *hdr;
	EFI_MEMORY_DESCRIPTOR *memmap;
	EFI_STATUS status;
	char *cmdline, *cmdbuf;
	uint8_t jump1;
	uint64_t align, allocsz, entry;
	UINTN nentries, mapkey, descsize;
	UINT32 descver;
	size_t hdrlen, rmsize;
	ssize_t got;
	void *kernel;
	int fd, error;

	fd = open(fname, 0);
	if (fd < 0) {
		printf("boot: %s: %s\n", fname, strerror(errno));
		return errno;
	}

	bp = linux_alloc_low(sizeof(*bp), EFI_PAGE_SIZE, 0);
	if (bp == NULL) {
		printf("boot: no memory for the zero page\n");
		close(fd);
		return ENOMEM;
	}
	memset(bp, 0, sizeof(*bp));
	hdr = &bp->hdr;

	/* The setup header is as long as the byte at 0x201 says. */
	if (lseek(fd, 0x201, SEEK_SET) != 0x201 ||
	    read(fd, &jump1, 1) != 1) {
		printf("boot: %s: cannot read the setup header length\n",
		    fname);
		close(fd);
		return EIO;
	}
	hdrlen = 0x202 + jump1 - 0x1f1;
	if (hdrlen > sizeof(*hdr))
		hdrlen = sizeof(*hdr);
	if (lseek(fd, 0x1f1, SEEK_SET) != 0x1f1 ||
	    read(fd, hdr, hdrlen) != (ssize_t)hdrlen) {
		printf("boot: %s: cannot read the setup header\n", fname);
		close(fd);
		return EIO;
	}

	if (hdr->header != LINUX_HDR_MAGIC || hdr->version < 0x020c ||
	    (hdr->xloadflags & XLF_KERNEL_64) == 0) {
		printf("boot: %s: not a Linux kernel with a 64 bit entry "
		    "point\n", fname);
		close(fd);
		return EFTYPE;
	}
	if ((hdr->loadflags & LOADFLAGS_LOADED_HIGH) == 0) {
		printf("boot: %s: kernels that load at 0x10000 are not "
		    "supported\n", fname);
		close(fd);
		return EFTYPE;
	}

	printf("Loading %s (boot protocol %u.%02u)\n", fname,
	    hdr->version >> 8, hdr->version & 0xff);

	/*
	 * The protected mode image follows the real mode part and is at most
	 * init_size long -- that is the memory the kernel says it needs, and
	 * the compressed image it is read from is smaller still.
	 */
	rmsize = (hdr->setup_sects != 0 ? hdr->setup_sects : 4) * 512 + 512;
	allocsz = hdr->init_size;
	if (allocsz == 0) {
		close(fd);
		return EFTYPE;
	}
	align = hdr->kernel_alignment > 0x100000 ? hdr->kernel_alignment :
	    0x100000;

	if (hdr->relocatable_kernel != 0) {
		kernel = linux_alloc_low(allocsz, align, 0);
	} else {
		/* It has to go exactly where it was linked for. */
		kernel = linux_alloc_low(allocsz, align,
		    hdr->pref_address != 0 ? hdr->pref_address : 0x100000);
	}
	if (kernel == NULL) {
		printf("boot: no memory for the kernel (%llu bytes)\n",
		    (unsigned long long)allocsz);
		close(fd);
		return ENOMEM;
	}

	if (lseek(fd, rmsize, SEEK_SET) != (off_t)rmsize) {
		printf("boot: %s: cannot seek to the kernel image\n", fname);
		close(fd);
		return EIO;
	}
	got = linux_read_all(fd, kernel, allocsz);
	close(fd);
	if (got <= 0) {
		printf("boot: %s: cannot read the kernel\n", fname);
		return EIO;
	}

	hdr->type_of_loader = 0xff;		/* "unknown bootloader" */
	hdr->loadflags &= ~LOADFLAGS_QUIET;	/* let it print early */
	hdr->vid_mode = 0xffff;
	hdr->code32_start = (uint32_t)(uintptr_t)kernel;

	cmdline = linux_cmdline(args, initrd, sizeof(initrd));
	cmdbuf = linux_alloc_low(strlen(cmdline) + 1, EFI_PAGE_SIZE, 0);
	if (cmdbuf == NULL)
		return ENOMEM;
	strcpy(cmdbuf, cmdline);
	hdr->cmd_line_ptr = (uint32_t)(uintptr_t)cmdbuf;

	if (initrd[0] != '\0') {
		error = linux_load_initrd(initrd, hdr);
		if (error != 0)
			return error;
	}

	linux_set_screen_info(bp);
#ifdef EFIBOOT_ACPI
	bp->acpi_rsdp_addr = (uint64_t)(uintptr_t)efi_acpi_root();
#endif

	entry = (uint64_t)(uintptr_t)kernel + 0x200;
	printf("Starting Linux at 0x%llx (zero page 0x%llx, cmdline \"%s\")\n",
	    (unsigned long long)entry, (unsigned long long)(uintptr_t)bp,
	    cmdline);

	/* No EFI or console calls from here on. */
	memmap = efi_memory_get_map(&nentries, &mapkey, &descsize, &descver,
	    false);
	status = uefi_call_wrapper(BS->ExitBootServices, 2, IH, mapkey);
	if (EFI_ERROR(status)) {
		memmap = efi_memory_get_map(&nentries, &mapkey, &descsize,
		    &descver, false);
		status = uefi_call_wrapper(BS->ExitBootServices, 2, IH,
		    mapkey);
		if (EFI_ERROR(status))
			panic("ExitBootServices failed");
	}

	memcpy(&bp->efi_info.efi_loader_signature, "EL64", 4);
	bp->efi_info.efi_systab = (uint32_t)(uintptr_t)ST;
	bp->efi_info.efi_systab_hi = (uint32_t)((uint64_t)(uintptr_t)ST >> 32);
	bp->efi_info.efi_memmap = (uint32_t)(uintptr_t)memmap;
	bp->efi_info.efi_memmap_hi =
	    (uint32_t)((uint64_t)(uintptr_t)memmap >> 32);
	bp->efi_info.efi_memmap_size = nentries * descsize;
	bp->efi_info.efi_memdesc_size = descsize;
	bp->efi_info.efi_memdesc_version = descver;
	bp->secure_boot = 2;			/* disabled */

	linux_set_e820(bp, memmap, nentries, descsize);

	linux_tramp((void *)(uintptr_t)entry, bp);

	/* NOTREACHED */
	panic("exec_linux: kernel returned");
}
