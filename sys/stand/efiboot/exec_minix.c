/*	$NetBSD$	*/

/*
 * This software is released under the BSD license. See the LICENSE file
 * included in the main directory of this source distribution for the
 * license terms and conditions.
 */

/*
 * Boot a MINIX kernel on a platform that describes itself with a device
 * tree (the "minix" command).  The x86 MINIX kernels are multiboot2
 * kernels, see exec_multiboot2.c; this is for those that are not.
 *
 * The kernel is not relocatable: it is an ELF image that runs in a direct
 * map of physical memory, and LOADADDR() of its link addresses is where in
 * physical memory it has to be, so that is where it is loaded, or it is not
 * loaded at all.  It is entered as efi_boot_kernel() enters a NetBSD
 * kernel, with the MMU and the caches off and the device tree in x0.
 *
 * The device tree is the firmware's, or the one named with "dtb".  Firmware
 * that describes the machine with ACPI tables has none (QEMU's has one with
 * "-machine acpi=off" only), and then it is the tree that a NetBSD kernel
 * is given in that case, see efi_fdt_create_acpifdt(): one that is
 * compatible with "netbsd,generic-acpi" and has nothing of the machine in
 * it, but in /chosen "netbsd,acpi-root-table", the address of the RSDP that
 * the tables are found with.  The kernel reads the tables itself; the
 * firmware's memory map has them in memory that is not listed as free here.
 * Either way the tree says what the kernel needs to know beyond what the
 * machine is:
 *  - /memory lists the memory that is free once boot services are gone.
 *    That includes what is allocated here; the kernel knows where it is
 *    itself, and where the tree and the modules are.
 *  - /chosen "bootargs" is the kernel command line.
 *  - /chosen "linux,initrd-start" and "linux,initrd-end" delimit the boot
 *    modules, the programs of the MINIX boot image.  They are the files
 *    named with "load" and "load_mods", in that order, each on a page
 *    boundary in one piece of memory that starts with a table of where
 *    they are.  minix/releasetools/arm64_qemu_image.sh makes the same
 *    archive as a file, for booting without a boot loader.
 */

#include "efiboot.h"
#include "efifdt.h"
#ifdef EFIBOOT_ACPI
#include "efiacpi.h"
#endif
#include "module.h"

#include <sys/param.h>
#include <sys/reboot.h>

#include <loadfile.h>

/*
 * The table: struct boot_mods_hdr of minix/kernel/arch/aarch64/pre_init.c,
 * with BOOT_MODS_MAGIC and MULTIBOOT_MAX_MODS.  The kernel counts itself
 * as a module, so there may be one less than that.
 */
#define MINIX_MODS_MAGIC	0x444f4d584e494d00ULL	/* "\0MINXMOD" */
#define MINIX_MODS_MAX		20

struct minix_mods_hdr {
	uint64_t	magic;
	uint32_t	count;		/* number of modules */
	uint32_t	size;		/* of the whole archive, in bytes */
	struct {
		uint32_t	offset;	/* from the start of the archive */
		uint32_t	len;
	} mods[MINIX_MODS_MAX];
};

/* Room for the device tree to grow in, as efi_fdt_prepare_boot() gives it. */
#define MINIX_FDT_SIZE		(2 * 1024 * 1024)

extern char twiddle_toggle;
extern u_long load_offset;

/*
 * State of the walk over the module list.  It is walked twice: to find
 * out how large the archive gets (minix_mods is NULL), and to fill it.
 */
static struct minix_mods_hdr *minix_mods;
static u_long minix_mods_size;
static u_int minix_mods_count;
static int minix_mods_nfail;

#ifdef EFIBOOT_ACPI
/* The device tree is the one made here for want of one, of ACPI tables. */
static int minix_acpi_fdt;
#endif

static void
minix_module_cb(const char *path)
{
	struct stat st;
	ssize_t len;
	int fd;

	if (minix_mods_count >= MINIX_MODS_MAX - 1) {
		if (minix_mods == NULL)
			printf("minix: %s: too many boot modules\n", path);
		minix_mods_nfail++;
		return;
	}

	fd = open(path, 0);
	if (fd < 0 || fstat(fd, &st) < 0 || st.st_size <= 0) {
		if (minix_mods == NULL)
			printf("minix: %s: %s\n", path,
			    fd < 0 ? strerror(errno) : "cannot load");
		if (fd >= 0)
			close(fd);
		minix_mods_nfail++;
		return;
	}

	if (minix_mods != NULL) {
		printf("minix: loading %s ", path);
		len = read(fd, (char *)minix_mods + minix_mods_size,
		    st.st_size);
		if (len != st.st_size) {
			printf("FAILED\n");
			close(fd);
			minix_mods_nfail++;
			return;
		}
		printf("done.\n");
		minix_mods->mods[minix_mods_count].offset = minix_mods_size;
		minix_mods->mods[minix_mods_count].len = st.st_size;
	}
	close(fd);

	minix_mods_size += roundup(st.st_size, EFI_PAGE_SIZE);
	minix_mods_count++;
}

/* Walk the module list; returns nonzero if not all of it could be had. */
static int
minix_walk_modules(struct minix_mods_hdr *hdr)
{
	minix_mods = hdr;
	minix_mods_size = roundup(sizeof(*hdr), EFI_PAGE_SIZE);
	minix_mods_count = 0;
	minix_mods_nfail = 0;
	module_foreach(minix_module_cb);

	return minix_mods_nfail;
}

int
exec_minix(const char *fname, const char *args)
{
	EFI_PHYSICAL_ADDRESS kern_addr = 0, mods_addr = 0, fdt_addr = 0;
	EFI_PHYSICAL_ADDRESS dtb_addr = 0;
	u_long marks[MARK_MAX], kern_size = 0, mods_size = 0, dtb_size = 0;
	struct minix_mods_hdr *hdr;
	EFI_STATUS status;
	int fd, ohowto;

	twiddle_toggle = 0;

	if (load_file(get_dtb_path(), 0, false, &dtb_addr, &dtb_size) == 0 &&
	    dtb_addr != 0) {
		if (efi_fdt_set_data((void *)(uintptr_t)dtb_addr) != 0) {
			printf("minix: %s is not a device tree\n",
			    get_dtb_path());
			goto cleanup;
		}
#ifdef EFIBOOT_ACPI
		minix_acpi_fdt = 0;
#endif
	}
#ifdef EFIBOOT_ACPI
	/*
	 * No device tree: make the one that points at the ACPI tables, if
	 * there are any and "acpi off" does not have it otherwise.  A tree
	 * of the firmware's or of the user's is preferred to the tables.
	 */
	if (efi_fdt_size() == 0 && efi_acpi_available()) {
		if (efi_fdt_create_acpifdt() != 0) {
			printf("minix: failed to make a device tree for the "
			    "ACPI tables\n");
			goto cleanup;
		}
		minix_acpi_fdt = 1;
	} else if (minix_acpi_fdt && !efi_acpi_available()) {
		printf("minix: no device tree, and ACPI is disabled "
		    "(\"acpi on\" enables it)\n");
		goto cleanup;
	}
#endif
	if (efi_fdt_size() == 0) {
		printf("minix: no device tree and no ACPI tables: the "
		    "firmware has neither (or ACPI\nis disabled with "
		    "\"acpi off\"), and no tree was loaded with \"dtb\"\n");
		goto cleanup;
	}

	/* The kernel: find out where it is to go, and put it there. */
	memset(marks, 0, sizeof(marks));
	load_offset = 0;
	ohowto = howto;
	howto |= AB_SILENT;
	fd = loadfile(fname, marks, COUNT_TEXT | COUNT_DATA | COUNT_BSS);
	howto = ohowto;
	if (fd < 0) {
		printf("minix: %s: %s\n", fname, strerror(errno));
		goto cleanup;
	}
	close(fd);

	kern_addr = rounddown(marks[MARK_START], EFI_PAGE_SIZE);
	kern_size = roundup(marks[MARK_END], EFI_PAGE_SIZE) - kern_addr;
	status = uefi_call_wrapper(BS->AllocatePages, 4, AllocateAddress,
	    EfiLoaderData, EFI_SIZE_TO_PAGES(kern_size), &kern_addr);
	if (EFI_ERROR(status)) {
		printf("minix: %s has to be loaded at 0x%lx-0x%lx, which the "
		    "firmware does not have free (error %lu)\n", fname,
		    (u_long)kern_addr, (u_long)kern_addr + kern_size - 1,
		    (u_long)status);
		kern_addr = 0;
		goto cleanup;
	}

	memset(marks, 0, sizeof(marks));
	fd = loadfile(fname, marks, LOAD_TEXT | LOAD_DATA | LOAD_BSS);
	if (fd < 0) {
		printf("minix: %s: %s\n", fname, strerror(errno));
		goto cleanup;
	}
	close(fd);

	/* The boot modules. */
	if (minix_walk_modules(NULL) != 0)
		goto cleanup;
	if (minix_mods_count == 0) {
		printf("minix: no boot modules: name them with \"load\" or "
		    "\"load_mods\"\n");
		goto cleanup;
	}
	mods_size = minix_mods_size;
	status = uefi_call_wrapper(BS->AllocatePages, 4, AllocateAnyPages,
	    EfiLoaderData, EFI_SIZE_TO_PAGES(mods_size), &mods_addr);
	if (EFI_ERROR(status)) {
		printf("minix: failed to allocate %lu bytes for the boot "
		    "modules (error %lu)\n", mods_size, (u_long)status);
		mods_addr = 0;
		goto cleanup;
	}
	hdr = (void *)(uintptr_t)mods_addr;
	memset(hdr, 0, mods_size);
	if (minix_walk_modules(hdr) != 0 || minix_mods_size != mods_size) {
		printf("minix: failed to load the boot modules\n");
		goto cleanup;
	}
	hdr->magic = MINIX_MODS_MAGIC;
	hdr->count = minix_mods_count;
	hdr->size = mods_size;
	efi_dcache_flush(mods_addr, mods_size);

	/*
	 * The device tree, in room of its own.  Nothing may fail from here
	 * on: there is no way back to the tree that this one is made of.
	 */
	status = uefi_call_wrapper(BS->AllocatePages, 4, AllocateAnyPages,
	    EfiLoaderData, EFI_SIZE_TO_PAGES(MINIX_FDT_SIZE), &fdt_addr);
	if (EFI_ERROR(status)) {
		printf("minix: failed to allocate %u bytes for the device "
		    "tree (error %lu)\n", MINIX_FDT_SIZE, (u_long)status);
		fdt_addr = 0;
		goto cleanup;
	}
	efi_fdt_init(fdt_addr, MINIX_FDT_SIZE);
	efi_fdt_initrd(mods_addr, mods_size);
	efi_fdt_bootargs(args);
	/*
	 * The framebuffer the firmware found, as a "simple-framebuffer"
	 * node under /chosen: the kernel takes its geometry from there
	 * (minix/kernel/arch/aarch64/pre_init.c) and TTY draws the console
	 * on it.  Nothing is added where the firmware has no graphics
	 * output protocol, which is the case for a machine with no display.
	 */
	efi_fdt_gop();
	efi_fdt_memory_map();

	efi_cleanup();

	efi_fdt_fini();

	efi_boot_kernel(marks);

	/* This should not happen.. */
	printf("boot returned\n");

cleanup:
	if (fdt_addr)
		uefi_call_wrapper(BS->FreePages, 2, fdt_addr,
		    EFI_SIZE_TO_PAGES(MINIX_FDT_SIZE));
	if (mods_addr)
		uefi_call_wrapper(BS->FreePages, 2, mods_addr,
		    EFI_SIZE_TO_PAGES(mods_size));
	if (kern_addr)
		uefi_call_wrapper(BS->FreePages, 2, kern_addr,
		    EFI_SIZE_TO_PAGES(kern_size));
	if (dtb_addr)
		uefi_call_wrapper(BS->FreePages, 2, dtb_addr,
		    EFI_SIZE_TO_PAGES(dtb_size));

	return EIO;
}
