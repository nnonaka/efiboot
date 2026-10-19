/*
 * Boot a FreeBSD/amd64 kernel.
 *
 * FreeBSD's kernel is not loaded the way a NetBSD one is: the loader puts the
 * image at a 2MiB aligned physical address, hands the kernel a "module
 * metadata" blob (modulep) describing the kernel, its environment and the
 * firmware state, builds the page tables the kernel expects to start on, and
 * enters it through a small trampoline after ExitBootServices.
 *
 * This is a reimplementation of what FreeBSD's own loader.efi does, from
 *	stand/efi/loader/arch/amd64/elf64_freebsd.c	(page tables, handoff)
 *	stand/efi/loader/arch/amd64/amd64_tramp.S	(trampoline)
 *	stand/efi/loader/bootinfo.c			(bi_load, EFI map)
 *	stand/common/modinfo.c				(metadata encoding)
 *	stand/common/load_elf.c				(symbol table blob)
 * and from the consumer side, sys/amd64/amd64/locore.S and machdep.c.
 *
 * Addresses: everything the kernel is told about lives in "loader space",
 * where KERNBASE + loader_address is a valid kernel virtual address.  The
 * kernel's first PT_LOAD is at loader address KERNLOAD (2MiB), we load it at
 * physical address kernphys, and the page tables map KERNBASE+2MiB ->
 * kernphys, so loader address a sits at physical a + (kernphys - KERNLOAD).
 *
 * Two layouts, as loader.efi's copy_staging switch picks between:
 *
 *	FreeBSD 13 and newer export a "kernphys" symbol, which says the kernel
 *	can run wherever it was put, so it is loaded at a physical address the
 *	firmware was willing to give us and kernphys is that address.
 *
 *	Older kernels (12 and down) compute physical addresses as virtual minus
 *	KERNBASE, so they have to run at KERNLOAD, which the firmware will not
 *	allocate while boot services are up.  They are loaded into the same
 *	staging area and the trampoline copies the whole thing down to 2MiB
 *	after ExitBootServices, with kernphys = KERNLOAD, which makes the page
 *	tables below an identity map for the kernel.
 *
 * Not implemented: the framebuffer splash metadata, and module dependency
 * resolution (see src/fbsd_module.c).
 */

#include <sys/param.h>
#include <sys/exec_elf.h>
#include <sys/stat.h>

#include "efiboot.h"

#include <lib/libsa/stand.h>
#include <lib/libsa/loadfile.h>

#include "x86/efibootx86.h"
#ifdef EFIBOOT_ACPI
#include "efiacpi.h"
#endif
#ifdef EFIBOOT_ZFS
#include "zfs/efizfs.h"
#endif
#include "efifreebsd.h"
#include "kenv.h"

#ifndef EFIBOOT_X86
#error FreeBSD boot support is amd64 only
#endif

/*
 * Where a loader space address is *right now*, i.e. in the staging area.  For
 * a pre-13 kernel that is not where it will be when the kernel runs.
 */
void *
fbsd_phys(struct fbsd_kernel *k, uint64_t loaderaddr)
{
	return (void *)(uintptr_t)(loaderaddr + k->offset);
}

static void
fbsd_md_add(struct fbsd_kernel *k, uint32_t type, uint32_t size,
    const void *data)
{
	if (k->nmd == MAXMD)
		panic("exec_freebsd: too many metadata items");

	k->md[k->nmd].md_type = type;
	k->md[k->nmd].md_size = size;
	k->md[k->nmd].md_data = data;
	k->nmd++;
}

/*
 * A FreeBSD kernel is an ELF64 executable either marked with the FreeBSD
 * OS/ABI or carrying a FreeBSD ABI note.  Checking both is cheap and means a
 * NetBSD kernel never ends up here by accident.
 */
static bool
fbsd_check_note(int fd, const Elf64_Ehdr *eh)
{
	Elf64_Phdr ph;
	Elf64_Nhdr nh;
	char name[12];
	int i;

	for (i = 0; i < eh->e_phnum; i++) {
		if (lseek(fd, eh->e_phoff + (off_t)i * eh->e_phentsize,
		    SEEK_SET) < 0)
			return false;
		if (read(fd, &ph, sizeof(ph)) != sizeof(ph))
			return false;
		if (ph.p_type != PT_NOTE || ph.p_filesz < sizeof(nh))
			continue;
		if (lseek(fd, ph.p_offset, SEEK_SET) < 0)
			return false;
		if (read(fd, &nh, sizeof(nh)) != sizeof(nh))
			return false;
		if (nh.n_namesz == 0 || nh.n_namesz > sizeof(name))
			continue;
		if (read(fd, name, nh.n_namesz) != (ssize_t)nh.n_namesz)
			return false;
		name[nh.n_namesz - 1] = '\0';
		if (strcmp(name, "FreeBSD") == 0)
			return true;
	}

	return false;
}

bool
exec_freebsd_probe(const char *fname)
{
	Elf64_Ehdr eh;
	bool isfbsd;
	int fd;

	fd = open(fname, 0);
	if (fd < 0)
		return false;

	isfbsd = false;
	if (read(fd, &eh, sizeof(eh)) == sizeof(eh) &&
	    memcmp(eh.e_ident, ELFMAG, SELFMAG) == 0 &&
	    eh.e_ident[EI_CLASS] == ELFCLASS64 &&
	    eh.e_machine == EM_X86_64 &&
	    eh.e_type == ET_EXEC) {
		isfbsd = eh.e_ident[EI_OSABI] == ELFOSABI_FREEBSD ||
		    fbsd_check_note(fd, &eh);
	}
	close(fd);

	return isfbsd;
}

/*
 * Boot flags, the subset of boot_parse_cmdline() that makes sense here.
 */
static int
fbsd_howto(const char *args)
{
	int howto = 0;

	if (args == NULL)
		return 0;

	for (; *args != '\0'; args++) {
		if (*args == ' ' || *args == '\t' || *args == '-')
			continue;
		/* skip "name=value" words, they are environment */
		if (strchr(args, '=') != NULL) {
			const char *sp = strchr(args, ' ');
			const char *eq = strchr(args, '=');

			if (sp == NULL || eq < sp) {
				args = sp == NULL ? args + strlen(args) - 1 :
				    sp;
				continue;
			}
		}
		switch (*args) {
		case 'a':	howto |= FBSD_RB_ASKNAME;	break;
		case 'C':	howto |= FBSD_RB_CDROM;		break;
		case 'd':	howto |= FBSD_RB_KDB;		break;
		case 'D':	howto |= FBSD_RB_MUTE;		break;
		case 'g':	howto |= FBSD_RB_GDB;		break;
		case 'h':	howto |= FBSD_RB_SERIAL;	break;
		case 'p':	howto |= FBSD_RB_PAUSE;		break;
		case 'r':	howto |= FBSD_RB_DFLTROOT;	break;
		case 's':	howto |= FBSD_RB_SINGLE;	break;
		case 'v':	howto |= FBSD_RB_VERBOSE;	break;
		default:					break;
		}
	}

	return howto;
}

/*
 * Load the PT_LOAD segments at kernphys and note where the image ends.
 */
static int
fbsd_load_image(struct fbsd_kernel *k, int fd, const Elf64_Ehdr *eh)
{
	Elf64_Phdr ph;
	uint64_t addr;
	ssize_t got;
	int i;

	for (i = 0; i < eh->e_phnum; i++) {
		if (lseek(fd, eh->e_phoff + (off_t)i * eh->e_phentsize,
		    SEEK_SET) < 0)
			return EIO;
		if (read(fd, &ph, sizeof(ph)) != sizeof(ph))
			return EIO;
		if (ph.p_type != PT_LOAD || ph.p_memsz == 0)
			continue;

		addr = ph.p_vaddr - FBSD_KERNBASE;
		if (ph.p_filesz != 0) {
			if (lseek(fd, ph.p_offset, SEEK_SET) < 0)
				return EIO;
			got = read(fd, fbsd_phys(k, addr), ph.p_filesz);
			if (got != (ssize_t)ph.p_filesz)
				return EIO;
		}
		if (ph.p_memsz > ph.p_filesz)
			memset((char *)fbsd_phys(k, addr) + ph.p_filesz, 0,
			    ph.p_memsz - ph.p_filesz);

		if (addr + ph.p_memsz > k->kend)
			k->kend = addr + ph.p_memsz;
		twiddle();
	}

	return k->kend > k->kstart ? 0 : EFTYPE;
}

/*
 * Copy .symtab and .strtab after the image as [size][data] pairs, which is
 * what the kernel's link_elf expects between MODINFOMD_SSYM and _ESYM.  Only
 * sections that are not already part of a PT_LOAD are copied, as the loader
 * does.  Failure here is not fatal: the kernel just boots without symbols.
 */
static void
fbsd_load_symbols(struct fbsd_kernel *k, int fd, const Elf64_Ehdr *eh)
{
	Elf64_Shdr *sh;
	Elf64_Phdr ph;
	uint64_t addr, size;
	size_t shsz;
	int i, j, symidx, stridx, idx;

	if (eh->e_shoff == 0 || eh->e_shnum == 0)
		return;

	shsz = (size_t)eh->e_shnum * eh->e_shentsize;
	sh = alloc(shsz);
	if (sh == NULL)
		return;
	if (lseek(fd, eh->e_shoff, SEEK_SET) < 0 ||
	    read(fd, sh, shsz) != (ssize_t)shsz)
		goto out;

	symidx = stridx = -1;
	for (i = 0; i < eh->e_shnum; i++) {
		if (sh[i].sh_type != SHT_SYMTAB)
			continue;
		for (j = 0; j < eh->e_phnum; j++) {
			if (lseek(fd, eh->e_phoff + (off_t)j * eh->e_phentsize,
			    SEEK_SET) < 0)
				goto out;
			if (read(fd, &ph, sizeof(ph)) != sizeof(ph))
				goto out;
			if (ph.p_type == PT_LOAD &&
			    sh[i].sh_offset >= ph.p_offset &&
			    sh[i].sh_offset + sh[i].sh_size <=
			    ph.p_offset + ph.p_filesz)
				break;		/* already loaded */
		}
		if (j < eh->e_phnum)
			continue;
		symidx = i;
		stridx = sh[i].sh_link;
	}
	if (symidx < 0 || stridx < 0 || stridx >= eh->e_shnum)
		goto out;

	addr = MOD_ALIGN(k->kend);
	k->ssym = addr;
	for (idx = symidx; idx >= 0; idx = stridx) {
		size = sh[idx].sh_size;
		memcpy(fbsd_phys(k, addr), &size, sizeof(size));
		addr += sizeof(size);
		if (lseek(fd, sh[idx].sh_offset, SEEK_SET) < 0 ||
		    read(fd, fbsd_phys(k, addr), size) != (ssize_t)size) {
			k->ssym = 0;
			goto out;
		}
		addr = MOD_ALIGN(addr + size);
		twiddle();
		if (idx == symidx)
			symidx = -1;
		else
			stridx = -1;
	}
	k->esym = addr;
	k->kend = addr;

out:
	dealloc(sh, shsz);
}

/*
 * Does the kernel export "kernphys"?  That is how FreeBSD's loader tells a
 * relocatable kernel from one that has to run at KERNLOAD --
 * stand/common/load_elf.c:is_kernphys_relocatable(), which looks the symbol up
 * as an STT_OBJECT.  The symbol table has already been copied after the image
 * as [size][symtab][size][strtab], so look there rather than reading the file
 * again.  No symbols means no answer, and loader.efi treats that as "not
 * relocatable" too: the copy works either way, it just needs low memory.
 */
static bool
fbsd_kernphys_exported(struct fbsd_kernel *k)
{
	const Elf64_Sym *sym;
	const char *str;
	uint64_t addr, symsz, strsz;
	size_t i, nsym;

	if (k->ssym == 0 || k->esym <= k->ssym)
		return false;

	addr = k->ssym;
	memcpy(&symsz, fbsd_phys(k, addr), sizeof(symsz));
	sym = fbsd_phys(k, addr + sizeof(symsz));
	addr = MOD_ALIGN(addr + sizeof(symsz) + symsz);
	if (addr + sizeof(strsz) >= k->esym)
		return false;
	memcpy(&strsz, fbsd_phys(k, addr), sizeof(strsz));
	str = fbsd_phys(k, addr + sizeof(strsz));
	if (addr + sizeof(strsz) + strsz > k->esym)
		return false;

	nsym = symsz / sizeof(*sym);
	for (i = 0; i < nsym; i++) {
		if (ELF_ST_TYPE(sym[i].st_info) != STT_OBJECT)
			continue;
		if (sym[i].st_name == 0 ||
		    sym[i].st_name + sizeof("kernphys") > strsz)
			continue;
		if (memcmp(str + sym[i].st_name, "kernphys",
		    sizeof("kernphys")) == 0)
			return true;
	}

	return false;
}

/*
 * Can [start, end) be taken over once boot services are gone?  A pre-13
 * kernel is copied to a fixed physical address, so this is the one range that
 * cannot be negotiated with the firmware.
 *
 * loader.efi does not ask: efi_copy_finish() moves its whole staging area to
 * 2MiB whatever is there (only the Hyper-V workaround in
 * efi_verify_staging_size() ever limits it), and on firmware that keeps ACPI
 * tables or an S3 lockbox low that is exactly what boots.  So the types the
 * kernel can live without are taken, with a warning, and only the ones it
 * cannot are refused: the runtime services it is about to call, anything that
 * is not memory at all, and memory the firmware says is bad.
 */
static bool
fbsd_dest_usable(EFI_MEMORY_DESCRIPTOR *memmap, UINTN mapsz, UINTN descsize,
    uint64_t start, uint64_t end)
{
	EFI_MEMORY_DESCRIPTOR *desc;
	uint64_t dstart, dend, covered;
#ifdef EFIBOOT_ACPI
	uint64_t rsdp;
#endif
	UINTN i, ndesc;

	ndesc = mapsz / descsize;
	covered = 0;
	for (i = 0; i < ndesc; i++) {
		desc = (EFI_MEMORY_DESCRIPTOR *)((char *)memmap + i * descsize);
		dstart = desc->PhysicalStart;
		dend = dstart + (uint64_t)desc->NumberOfPages * EFI_PAGE_SIZE;
		if (dend <= start || dstart >= end)
			continue;

		switch (desc->Type) {
		case EfiLoaderCode:
		case EfiLoaderData:
		case EfiBootServicesCode:
		case EfiBootServicesData:
		case EfiConventionalMemory:
			break;

		case EfiReservedMemoryType:
		case EfiACPIReclaimMemory:
		case EfiACPIMemoryNVS:
			printf("boot: overwriting %llu KB of firmware memory "
			    "at 0x%llx (EFI type %u), as loader.efi does\n",
			    (unsigned long long)(desc->NumberOfPages *
			    EFI_PAGE_SIZE / 1024),
			    (unsigned long long)dstart, (unsigned)desc->Type);
			break;

		default:
			/*
			 * Runtime services code and data (the kernel calls
			 * into them), memory mapped I/O, PAL code, persistent
			 * memory, memory the firmware marked unusable.
			 */
			printf("boot: physical 0x%llx cannot be overwritten "
			    "(EFI memory type %u)\n",
			    (unsigned long long)dstart,
			    (unsigned)desc->Type);
			return false;
		}

		covered += (dend < end ? dend : end) -
		    (dstart > start ? dstart : start);
	}

	if (covered != end - start) {
		printf("boot: physical 0x%llx-0x%llx is not all memory\n",
		    (unsigned long long)start, (unsigned long long)end);
		return false;
	}

	/*
	 * The one piece of that firmware memory the kernel really does need:
	 * it is told where the RSDP is and reads the tables from there.
	 */
#ifdef EFIBOOT_ACPI
	rsdp = (uint64_t)(uintptr_t)efi_acpi_root();
	if (rsdp >= start && rsdp < end) {
		printf("boot: the ACPI tables are at 0x%llx, inside the "
		    "kernel's own memory\n", (unsigned long long)rsdp);
		return false;
	}
#endif

	return true;
}

static bool
fbsd_overlaps(uint64_t start, uint64_t len, uint64_t ostart, uint64_t olen)
{
	return start < ostart + olen && ostart < start + len;
}

/*
 * Give back what was allocated for a boot that is not going to happen -- a
 * failed "boot" command returns to the menu, where the user may well try
 * another kernel, and the staging area is tens of megabytes.
 */
static void
fbsd_unload(EFI_PHYSICAL_ADDRESS stagebase, size_t stagesz, uint64_t ptphys,
    void *tramp, UINTN tramppages)
{
	if (tramp != NULL)
		uefi_call_wrapper(BS->FreePages, 2,
		    (EFI_PHYSICAL_ADDRESS)(uintptr_t)tramp, tramppages);
	if (ptphys != 0)
		uefi_call_wrapper(BS->FreePages, 2,
		    (EFI_PHYSICAL_ADDRESS)ptphys, 9);
	if (stagebase != 0)
		uefi_call_wrapper(BS->FreePages, 2, stagebase,
		    EFI_SIZE_TO_PAGES(stagesz));
}

/*
 * Hand the firmware an identity virtual map for its runtime regions, the way
 * loader.efi's efi_do_vmap() does.  Without it the kernel reports "EFI
 * runtime services table has an invalid pointer" and efirt(4) stays
 * unavailable.  Called after ExitBootServices(), so the scratch buffer has to
 * be allocated beforehand.
 */
static void
fbsd_vmap(EFI_MEMORY_DESCRIPTOR *memmap, UINTN mapsz, UINTN descsize,
    UINT32 descver, void *vmap)
{
	EFI_MEMORY_DESCRIPTOR *desc, *viter;
	UINTN i, ndesc;
	int nset;

	if (vmap == NULL)
		return;

	ndesc = mapsz / descsize;
	viter = vmap;
	nset = 0;
	for (i = 0, desc = memmap; i < ndesc;
	    i++, desc = NextMemoryDescriptor(desc, descsize)) {
		if ((desc->Attribute & EFI_MEMORY_RUNTIME) == 0)
			continue;
		desc->VirtualStart = desc->PhysicalStart;
		memcpy(viter, desc, descsize);
		viter = NextMemoryDescriptor(viter, descsize);
		nset++;
	}
	if (nset == 0)
		return;

	(void)uefi_call_wrapper(RT->SetVirtualAddressMap, 4, nset * descsize,
	    descsize, descver, vmap);
}

/*
 * Describe the framebuffer the firmware set up, so that vt(4) has a console
 * on a machine with no serial port.  Same fields bi_load_efi_data() fills in.
 */
static bool
fbsd_efi_fb(struct fbsd_efi_fb *fb)
{
	EFI_GRAPHICS_OUTPUT_PROTOCOL *gop;
	EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *info;

	gop = efi_gop_found();
	if (gop == NULL || gop->Mode == NULL || gop->Mode->Info == NULL)
		return false;
	info = gop->Mode->Info;

	memset(fb, 0, sizeof(*fb));
	fb->fb_addr = gop->Mode->FrameBufferBase;
	fb->fb_size = gop->Mode->FrameBufferSize;
	fb->fb_height = info->VerticalResolution;
	fb->fb_width = info->HorizontalResolution;
	fb->fb_stride = info->PixelsPerScanLine;

	switch (info->PixelFormat) {
	case PixelRedGreenBlueReserved8BitPerColor:
		fb->fb_mask_red = 0x000000ff;
		fb->fb_mask_green = 0x0000ff00;
		fb->fb_mask_blue = 0x00ff0000;
		fb->fb_mask_reserved = 0xff000000;
		break;
	case PixelBlueGreenRedReserved8BitPerColor:
		fb->fb_mask_red = 0x00ff0000;
		fb->fb_mask_green = 0x0000ff00;
		fb->fb_mask_blue = 0x000000ff;
		fb->fb_mask_reserved = 0xff000000;
		break;
	case PixelBitMask:
		fb->fb_mask_red = info->PixelInformation.RedMask;
		fb->fb_mask_green = info->PixelInformation.GreenMask;
		fb->fb_mask_blue = info->PixelInformation.BlueMask;
		fb->fb_mask_reserved = info->PixelInformation.ReservedMask;
		break;
	default:
		return false;		/* PixelBltOnly: no linear buffer */
	}

	return fb->fb_addr != 0;
}

/*
 * The kernel environment: "name=value\0" ..., terminated by an empty string.
 * Three sources, emitted in this order, and the kernel keeps the first of a
 * repeated name (kern/kern_environment.c):
 *
 *	1. "name=value" words on the boot command line, the rest being boot
 *	   flags, so that what was just typed wins:
 *
 *		boot /boot/kernel/kernel -s vfs.root.mountfrom=ufs:/dev/ada0p2
 *
 *	2. the store in src/kenv.c -- loader.conf, "kenv.<name>=" lines in
 *	   efiboot.cfg, and "set" at the prompt;
 *	3. what this file adds when nothing above has: the ZFS root,
 *	   acpi.rsdp, and a port for the serial console.
 */
/*
 * The value of a kernel environment variable, if the command line or the
 * store already has one.  The value is not NUL terminated when it comes
 * from the command line: it is still in there.
 */
static const char *
fbsd_env_lookup(const struct fbsd_kernel *k, const char *name, size_t *lenp)
{
	const char *p, *word, *value;
	size_t namelen;

	namelen = strlen(name);

	for (p = k->args == NULL ? "" : k->args; *p != '\0'; ) {
		while (*p == ' ' || *p == '\t')
			p++;
		word = p;
		while (*p != '\0' && *p != ' ' && *p != '\t')
			p++;
		if ((size_t)(p - word) > namelen + 1 &&
		    strncmp(word, name, namelen) == 0 &&
		    word[namelen] == '=') {
			*lenp = (size_t)(p - word) - namelen - 1;
			return word + namelen + 1;
		}
	}

	value = kenv_get(name);
	if (value != NULL) {
		*lenp = strlen(value);
		return value;
	}

	return NULL;
}

static uint64_t
fbsd_copyenv(struct fbsd_kernel *k, uint64_t addr)
{
	const char *p, *word, *eq;
	char *out;
	size_t len;

	out = fbsd_phys(k, addr);

	/* 1. "name=value" words off the command line, so that they win. */
	for (p = k->args == NULL ? "" : k->args; *p != '\0'; ) {
		while (*p == ' ' || *p == '\t')
			p++;
		word = p;
		while (*p != '\0' && *p != ' ' && *p != '\t')
			p++;
		len = p - word;
		if (len == 0)
			continue;

		/* "name=value", with a name that is not a flag bundle */
		for (eq = word; eq < word + len && *eq != '='; eq++)
			continue;
		if (eq == word + len || eq == word || *word == '-')
			continue;
		if (len > 7 && strncmp(word, "module=", 7) == 0)
			continue;	/* handled by fbsd_modules_load() */

		memcpy(out, word, len);
		out += len;
		*out++ = '\0';
	}

	/*
	 * 2. loader.conf, efiboot.cfg and "set" (src/kenv.c).  "out" is
	 * already a pointer into the staging area, which ends a page
	 * directory short of stage + allocsz (stage is the allocation
	 * rounded up to 2MiB); a store that somehow filled it is truncated
	 * rather than allowed to run off the end.
	 */
	{
		char *limit = (char *)(uintptr_t)(k->stage + k->allocsz -
		    FBSD_NBPDR);

		if (limit > out)
			out += kenv_emit(out, (size_t)(limit - out));
	}

#ifdef EFIBOOT_ZFS
	/*
	 * Booted from ZFS: tell the kernel which dataset to mount, unless the
	 * user named one.  (It still needs zfs.ko; fbsd_modules_load() picks
	 * it up for a ZFS root, see doc/support-freebsd.md.)
	 */
	if (strstr(k->args == NULL ? "" : k->args, "vfs.root.mountfrom=") ==
	    NULL) {
		const char *rootfs = efi_zfs_rootfs();

		if (rootfs != NULL) {
			static const char var[] = "vfs.root.mountfrom=";

			memcpy(out, var, sizeof(var) - 1);
			out += sizeof(var) - 1;
			len = strlen(rootfs);
			memcpy(out, rootfs, len);
			out += len;
			*out++ = '\0';
			printf("boot: root on %s\n", rootfs);
		}
	}
#endif

#ifdef EFIBOOT_ACPI
	/*
	 * Where the ACPI tables are.  A FreeBSD kernel booted by EFI has no
	 * BIOS area to scan, so without this it panics in the APIC probe;
	 * loader.efi passes the same variable.
	 */
	if (efi_acpi_root() != NULL && strstr(k->args == NULL ? "" : k->args,
	    "acpi.rsdp=") == NULL) {
		static const char fmt[] = "acpi.rsdp=0x";
		uint64_t rsdp = (uint64_t)(uintptr_t)efi_acpi_root();
		int i;

		memcpy(out, fmt, sizeof(fmt) - 1);
		out += sizeof(fmt) - 1;
		for (i = 60; i >= 0; i -= 4)
			*out++ = "0123456789abcdef"[(rsdp >> i) & 0xf];
		*out++ = '\0';
	}
#endif

	/*
	 * "-h" asks for the serial console, and on its own that is not enough
	 * for a FreeBSD kernel: RB_SERIAL only raises the uart console's
	 * priority to CN_REMOTE (dev/uart/uart_tty.c:uart_cnprobe), and the
	 * port still has to be found -- from hw.uart.console, from the ACPI
	 * SPCR table, or from the /boot/device.hints that this loader does not
	 * load.  So name a port, the way loader.efi's bi_load() does when its
	 * own console turns out to be an 8250 behind the EFI console:
	 * comconsole_port and comconsole_speed if they are set, else COM1 and
	 * whatever divisor the firmware left in place.
	 */
	if ((k->howto & FBSD_RB_SERIAL) != 0 &&
	    fbsd_env_lookup(k, "hw.uart.console", &len) == NULL) {
		static const char var[] = "hw.uart.console=io:";
		static const char com1[] = "0x3f8";
		static const char brtag[] = ",br:";
		const char *port, *speed;
		size_t portlen, speedlen;

		port = fbsd_env_lookup(k, "comconsole_port", &portlen);
		if (port == NULL) {
			port = com1;
			portlen = sizeof(com1) - 1;
		}
		speed = fbsd_env_lookup(k, "comconsole_speed", &speedlen);

		memcpy(out, var, sizeof(var) - 1);
		out += sizeof(var) - 1;
		memcpy(out, port, portlen);
		out += portlen;
		if (speed != NULL) {
			memcpy(out, brtag, sizeof(brtag) - 1);
			out += sizeof(brtag) - 1;
			memcpy(out, speed, speedlen);
			out += speedlen;
		}
		*out++ = '\0';
	}

	*out++ = '\0';

	return addr + (out - (char *)fbsd_phys(k, addr));
}

/*
 * Write (or just measure, when write is false) the module info blob.  Layout
 * from stand/common/modinfo.c, 8 byte aligned because the kernel is 64 bit.
 */
static uint64_t
fbsd_copymodules(struct fbsd_kernel *k, uint64_t addr, bool write)
{
	uint64_t start = addr, v64;
	uint32_t v32;
	char *p;
	int i;

#define PUT32(x) do {							\
		v32 = (x);						\
		if (write)						\
			memcpy(fbsd_phys(k, addr), &v32, sizeof(v32));	\
		addr += sizeof(v32);					\
	} while (0)
#define PUTSTR(type, s) do {						\
		size_t _l = strlen(s) + 1;				\
		PUT32(type);						\
		PUT32(_l);						\
		if (write)						\
			memcpy(fbsd_phys(k, addr), (s), _l);		\
		addr += MOD_ALIGN(_l);					\
	} while (0)
#define PUT64VAR(type, x) do {						\
		v64 = (x);						\
		PUT32(type);						\
		PUT32(sizeof(v64));					\
		if (write)						\
			memcpy(fbsd_phys(k, addr), &v64, sizeof(v64));	\
		addr += MOD_ALIGN(sizeof(v64));				\
	} while (0)

	PUTSTR(MODINFO_NAME, k->name);		/* must come first */
	PUTSTR(MODINFO_TYPE, "elf kernel");
	if (k->args != NULL && *k->args != '\0')
		PUTSTR(MODINFO_ARGS_UNUSED, k->args);
	PUT64VAR(MODINFO_ADDR, k->kstart);
	PUT64VAR(MODINFO_SIZE, k->kend - k->kstart);

	for (i = 0; i < k->nmd; i++) {
		PUT32(MODINFO_METADATA | k->md[i].md_type);
		PUT32(k->md[i].md_size);
		if (write) {
			p = fbsd_phys(k, addr);
			memcpy(p, k->md[i].md_data, k->md[i].md_size);
		}
		addr += MOD_ALIGN(k->md[i].md_size);
	}

	for (i = 0; i < k->nmod; i++) {
		const struct fbsd_module *m = &k->mod[i];

		PUTSTR(MODINFO_NAME, m->path);
		PUTSTR(MODINFO_TYPE, "elf obj module");
		PUT64VAR(MODINFO_ADDR, m->addr);
		PUT64VAR(MODINFO_SIZE, m->size);

		PUT32(MODINFO_METADATA | MODINFOMD_ELFHDR);
		PUT32(sizeof(m->ehdr));
		if (write)
			memcpy(fbsd_phys(k, addr), &m->ehdr, sizeof(m->ehdr));
		addr += MOD_ALIGN(sizeof(m->ehdr));

		PUT32(MODINFO_METADATA | MODINFOMD_SHDR);
		PUT32(m->shdrsz);
		if (write)
			memcpy(fbsd_phys(k, addr), m->shdr, m->shdrsz);
		addr += MOD_ALIGN(m->shdrsz);
	}

	PUT32(MODINFO_END);
	PUT32(0);

#undef PUT32
#undef PUTSTR
#undef PUT64VAR

	return addr - start;
}

int
exec_freebsd(const char *fname, const char *args)
{
	struct fbsd_kernel k;
	struct fbsd_copy copy, *copyp;
	struct fbsd_efi_fb efifb;
	struct fbsd_efi_map_header *efihdr;
	EFI_MEMORY_DESCRIPTOR *memmap;
	EFI_PHYSICAL_ADDRESS addr;
	EFI_STATUS status;
	Elf64_Ehdr eh;
	UINTN nentries, mapkey, descsize, mapsz, tramppages;
	UINT32 descver;
	uint64_t *pt4, *pt3_l, *pt3_u, *pt2_l, *pt2_u;
	EFI_PHYSICAL_ADDRESS stagebase = 0;
	uint64_t ptphys, modulep, kernend, fwhandle, envp, blobsz;
	void *tramp, *vmap;
	size_t i;
	int fd, error;

	memset(&k, 0, sizeof(k));
	k.name = fname;
	k.args = args;
	k.howto = fbsd_howto(args);

	fd = open(fname, 0);
	if (fd < 0)
		return errno;
	if (read(fd, &eh, sizeof(eh)) != sizeof(eh)) {
		close(fd);
		return EIO;
	}

	k.kstart = FBSD_KERNLOAD;
	k.kend = k.kstart;

	/*
	 * Leave room for the image, the symbols, the environment and the
	 * metadata blob (including the EFI memory map, the biggest item).
	 */
	k.allocsz = (size_t)(16 * 1024 * 1024);
	status = uefi_call_wrapper(BS->GetMemoryMap, 5, &mapsz,
	    (EFI_MEMORY_DESCRIPTOR *)NULL, &mapkey, &descsize, &descver);
	if (status == EFI_BUFFER_TOO_SMALL)
		k.allocsz += mapsz + 16 * descsize;

	{
		struct stat sb;

		if (fstat(fd, &sb) == 0 && sb.st_size > 0)
			k.allocsz += (size_t)sb.st_size * 2;
		else
			k.allocsz += 64 * 1024 * 1024;
	}
	k.allocsz = MD_ALIGN(k.allocsz + FBSD_NBPDR);

	addr = 0;
	status = uefi_call_wrapper(BS->AllocatePages, 4, AllocateAnyPages,
	    EfiLoaderData, EFI_SIZE_TO_PAGES(k.allocsz), &addr);
	if (EFI_ERROR(status)) {
		printf("boot: cannot allocate %zu bytes for the kernel\n",
		    k.allocsz);
		close(fd);
		return ENOMEM;
	}

	/*
	 * The staging area.  The kernel builds 2MiB mappings, so its base has
	 * to be aligned; kernphys stays provisional until the symbols say
	 * which layout this kernel wants.
	 */
	stagebase = addr;
	k.stage = ((uint64_t)addr + FBSD_NBPDR - 1) & ~(uint64_t)(FBSD_NBPDR - 1);
	k.offset = k.stage - k.kstart;
	k.kernphys = k.stage;

	printf("Loading %s at 0x%llx (phys 0x%llx)\n", fname,
	    (unsigned long long)(FBSD_KERNBASE + k.kstart),
	    (unsigned long long)k.stage);

	error = fbsd_load_image(&k, fd, &eh);
	if (error != 0) {
		printf("boot: %s: not a loadable FreeBSD kernel\n", fname);
		close(fd);
		return error;
	}
	fbsd_load_symbols(&k, fd, &eh);
	close(fd);
	k.entry = eh.e_entry;

	/*
	 * A kernel that does not export "kernphys" has to run at KERNLOAD, so
	 * the page tables become an identity map for it and the trampoline
	 * moves the staging area down there at the very end.  That is a
	 * property of the kernel, not of its version number: a 13.0-CURRENT
	 * from before the relocatable work landed in 2020 lands here too, and
	 * the message says so rather than calling it "pre-13".
	 */
	k.legacy = !fbsd_kernphys_exported(&k);
	if (k.legacy) {
		k.kernphys = FBSD_KERNLOAD;
		printf("boot: kernel is not relocatable, moving it to "
		    "physical 0x%llx at handoff\n",
		    (unsigned long long)FBSD_KERNLOAD);
	}

#ifdef EFIBOOT_ZFS
	k.zfsroot = efi_zfs_rootfs() != NULL;
#endif
	(void)fbsd_conf_load(&k);

	/*
	 * loader.efi's bi_load() turns console=comconsole into RB_SERIAL;
	 * do the same, so a loader.conf that asks for a serial console gets
	 * one without also having to pass -h.
	 */
	{
		const char *val;
		size_t vallen;

		val = fbsd_env_lookup(&k, "console", &vallen);
		if (val != NULL && vallen == sizeof("comconsole") - 1 &&
		    strncmp(val, "comconsole", vallen) == 0)
			k.howto |= FBSD_RB_SERIAL;
	}
	error = fbsd_modules_load(&k);
	if (error != 0)
		return error;

	/* Environment, then the metadata blob, each page aligned. */
	envp = MD_ALIGN(k.kend);
	k.envp = envp;
	k.kend = fbsd_copyenv(&k, envp);
	modulep = MD_ALIGN(k.kend);
	k.modulep = modulep;

	/*
	 * The page tables and the trampoline have to be reachable with the
	 * 1:1 mapping below 4GB that the kernel starts on.
	 */
	addr = 0xffffffffULL;
	status = uefi_call_wrapper(BS->AllocatePages, 4, AllocateMaxAddress,
	    EfiLoaderData, 9, &addr);
	if (EFI_ERROR(status)) {
		printf("boot: cannot allocate page tables\n");
		return ENOMEM;
	}
	ptphys = addr;
	memset((void *)(uintptr_t)ptphys, 0, 9 * EFI_PAGE_SIZE);

	tramppages = EFI_SIZE_TO_PAGES(freebsd_tramp_size);
	addr = 0xffffffffULL;
	status = uefi_call_wrapper(BS->AllocatePages, 4, AllocateMaxAddress,
	    EfiLoaderCode, tramppages, &addr);
	if (EFI_ERROR(status)) {
		printf("boot: cannot allocate trampoline\n");
		return ENOMEM;
	}
	tramp = (void *)(uintptr_t)addr;
	memset(tramp, 0, tramppages * EFI_PAGE_SIZE);
	memcpy(tramp, (const void *)&freebsd_tramp, freebsd_tramp_size);

	/*
	 * Page tables, as elf64_freebsd.c builds them for a relocatable
	 * kernel: the low 4GB 1:1, and the top 2GB mapping physical 0 for the
	 * first 2MiB and the kernel after that.
	 */
	pt4 = (uint64_t *)(uintptr_t)ptphys;
	pt3_l = &pt4[1 * FBSD_NPTEPG];
	pt3_u = &pt4[2 * FBSD_NPTEPG];
	pt2_l = &pt4[3 * FBSD_NPTEPG];	/* 4 pages, 4GB of 2MiB mappings */
	pt2_u = &pt4[7 * FBSD_NPTEPG];	/* 2 pages, 2GB of 2MiB mappings */

	pt4[0] = (uint64_t)(uintptr_t)pt3_l | PG_V | PG_RW;
	for (i = 0; i < 4; i++)
		pt3_l[i] = ((uint64_t)(uintptr_t)pt2_l + i * EFI_PAGE_SIZE) |
		    PG_V | PG_RW;
	for (i = 0; i < 4 * FBSD_NPTEPG; i++)
		pt2_l[i] = ((uint64_t)i * FBSD_NBPDR) | PG_V | PG_RW | PG_PS;

	pt4[FBSD_NPTEPG - 1] = (uint64_t)(uintptr_t)pt3_u | PG_V | PG_RW;
	pt3_u[FBSD_NPTEPG - 2] = (uint64_t)(uintptr_t)pt2_u | PG_V | PG_RW;
	pt3_u[FBSD_NPTEPG - 1] = ((uint64_t)(uintptr_t)pt2_u + EFI_PAGE_SIZE) |
	    PG_V | PG_RW;
	pt2_u[0] = PG_V | PG_RW | PG_PS;		/* phys 0, compat */
	for (i = 1; i < 2 * FBSD_NPTEPG; i++)
		pt2_u[i] = (k.kernphys + (i - 1) * FBSD_NBPDR) | PG_V | PG_RW |
		    PG_PS;

	/*
	 * Metadata.  The EFI memory map is the one item that has to be
	 * captured with the key ExitBootServices() is called with, so grab it
	 * last and write the blob out once boot services are gone.
	 */
	fwhandle = (uint64_t)(uintptr_t)ST;
	fbsd_md_add(&k, MODINFOMD_ELFHDR, sizeof(eh), &eh);
	fbsd_md_add(&k, MODINFOMD_HOWTO, sizeof(k.howto), &k.howto);
	fbsd_md_add(&k, MODINFOMD_ENVP, sizeof(k.envp), &k.envp);
	if (k.ssym != 0) {
		fbsd_md_add(&k, MODINFOMD_SSYM, sizeof(k.ssym), &k.ssym);
		fbsd_md_add(&k, MODINFOMD_ESYM, sizeof(k.esym), &k.esym);
	}
	fbsd_md_add(&k, MODINFOMD_KERNEND, sizeof(k.kernend), &k.kernend);
	fbsd_md_add(&k, MODINFOMD_MODULEP, sizeof(k.modulep), &k.modulep);
	fbsd_md_add(&k, MODINFOMD_FW_HANDLE, sizeof(fwhandle), &fwhandle);
	fbsd_md_add(&k, MODINFOMD_EFI_ARCH, sizeof("amd64"), "amd64");
	if (fbsd_efi_fb(&efifb))
		fbsd_md_add(&k, MODINFOMD_EFI_FB, sizeof(efifb), &efifb);

	memmap = efi_memory_get_map(&nentries, &mapkey, &descsize, &descver,
	    false);
	mapsz = nentries * descsize;
	efihdr = alloc(EFISZ + mapsz);
	vmap = alloc(mapsz);
	if (efihdr == NULL || vmap == NULL)
		return ENOMEM;
	fbsd_md_add(&k, MODINFOMD_EFI_MAP, EFISZ + mapsz, efihdr);

	/*
	 * Everything is in place; work out where the blob ends so that
	 * MODINFOMD_KERNEND is right before it is written out.
	 */
	blobsz = fbsd_copymodules(&k, modulep, false);
	kernend = MD_ALIGN(modulep + blobsz);
	k.kernend = kernend;

	if (k.modulep > 0xffffffffULL || kernend > 0xffffffffULL) {
		printf("boot: metadata above 4GB, kernel cannot reach it\n");
		fbsd_unload(stagebase, k.allocsz, ptphys, tramp, tramppages);
		return ENOMEM;
	}

	/*
	 * The staging copy, for a kernel that has to run at KERNLOAD.  Its
	 * destination is low memory that the firmware is still using, so it
	 * can only be checked, not reserved -- and the trampoline, its stack
	 * and the page tables have to be outside it, since they are used after
	 * the copy has overwritten whatever was there.
	 */
	copyp = NULL;
	if (k.legacy && k.stage != k.kstart) {
		copy.dst = k.kstart;
		copy.src = k.stage;
		copy.len = kernend - k.kstart;
		copyp = &copy;

		error = ENOMEM;
		if (k.stage < k.kstart)
			printf("boot: staging area below 0x%llx\n",
			    (unsigned long long)k.kstart);
		else if (!fbsd_dest_usable(memmap, mapsz, descsize, copy.dst,
		    copy.dst + copy.len))
			printf("boot: this kernel has to run at physical "
			    "0x%llx-0x%llx, which is not available\n",
			    (unsigned long long)copy.dst,
			    (unsigned long long)(copy.dst + copy.len));
		else if (fbsd_overlaps(ptphys, 9 * EFI_PAGE_SIZE, copy.dst,
		    copy.len) ||
		    fbsd_overlaps((uint64_t)(uintptr_t)tramp,
		    (uint64_t)tramppages * EFI_PAGE_SIZE, copy.dst, copy.len))
			printf("boot: the trampoline is inside the kernel's "
			    "own memory\n");
		else
			error = 0;

		if (error != 0) {
			fbsd_unload(stagebase, k.allocsz, ptphys, tramp,
			    tramppages);
			return error;
		}
	}

	printf("Starting FreeBSD at 0x%llx (modulep 0x%llx, kernend 0x%llx)\n",
	    (unsigned long long)k.entry, (unsigned long long)modulep,
	    (unsigned long long)kernend);

	/* No EFI or console calls from here on. */
	status = uefi_call_wrapper(BS->ExitBootServices, 2, IH, mapkey);
	if (EFI_ERROR(status)) {
		memmap = efi_memory_get_map(&nentries, &mapkey, &descsize,
		    &descver, false);
		mapsz = nentries * descsize;
		status = uefi_call_wrapper(BS->ExitBootServices, 2, IH,
		    mapkey);
		if (EFI_ERROR(status))
			panic("ExitBootServices failed");
	}

	fbsd_vmap(memmap, mapsz, descsize, descver, vmap);

	efihdr->memory_size = mapsz;
	efihdr->descriptor_size = descsize;
	efihdr->descriptor_version = descver;
	memcpy((char *)efihdr + EFISZ, memmap, mapsz);
	k.md[k.nmd - 1].md_size = EFISZ + mapsz;

	(void)fbsd_copymodules(&k, modulep, true);

	((freebsd_tramp_fn)tramp)((uint64_t)(uintptr_t)tramp +
	    tramppages * EFI_PAGE_SIZE - 8, kernend, modulep, ptphys,
	    k.entry, copyp);

	/* NOTREACHED */
	panic("exec_freebsd: trampoline returned");
}
