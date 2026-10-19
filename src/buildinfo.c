/*
 * "version", with what this binary was built from and with.
 *
 *	> version
 *	Version         : 1.0 (Sun Oct 18 16:40:52 UTC 2026) (11.0)
 *	EFI             : 2.70
 *	Firmware        : EDK II (rev 0x10000)
 *	Config path     : fs0:boot.cfg
 *	Base            : NetBSD efiboot 2.16
 *	Options         : acpi multiboot2 freebsd linux zfs, timeout 5
 *	File systems    : ffsv1 ffsv2 msdos cd9660 ext2 minixfs3 zfs
 *	Compiler        : gcc 12.2.0
 *	show-ps-menu    : on
 *	gpt-writeback   : on
 *
 * Everything above "Base" is boot.c's command_version(), called from here:
 * this is upstream's command plus six lines, not a replacement for it.  The
 * command table in boot.c is a vendored array that cannot be extended from
 * outside, so src/prompt.c has a table of its own that is consulted first,
 * and "version" and "ver" in it shadow the vendored entries.
 *
 * Why it is worth printing: the knobs that decide what a bootx64.efi can do
 * are all compile time (make help lists them), so two builds of this tree can
 * differ in which systems they boot with nothing in the banner to tell them
 * apart.  "Base" is upstream's own version number, out of the vendored
 * sys/stand/efiboot/version, which this tree's 1.0 would otherwise hide --
 * see src/version.
 */

#include <sys/param.h>

#include "efiboot.h"
#include "lspart.h"

#include <lib/libsa/stand.h>

#ifndef EFIBOOT_BASE_REV
#define EFIBOOT_BASE_REV	"unknown"	/* the Makefile passes this in */
#endif

#ifdef __clang__
#define EFIBOOT_CC	__VERSION__		/* "Clang 16.0.6 (...)" */
#else
#define EFIBOOT_CC	"gcc " __VERSION__	/* __VERSION__ is "12.2.0" */
#endif

void	command_version(char *);		/* boot.c */

/*
 * The EFIBOOT_* knobs that reach CPPFLAGS as -D, in the order the Makefile
 * has them.  A knob that changes nothing a user can see from the prompt is
 * not here; EFIBOOT_TIMEOUT is below, as the one with a value.
 */
static const char * const options[] = {
#ifdef EFIBOOT_ACPI
	"acpi",
#endif
#ifdef EFIBOOT_MULTIBOOT2
	"multiboot2",
#endif
#ifdef EFIBOOT_FDT
	"fdt",
#endif
#ifdef EFIBOOT_MINIX
	"minix",
#endif
#ifdef EFIBOOT_FREEBSD
	"freebsd",
#endif
#ifdef EFIBOOT_LINUX
	"linux",
#endif
#ifdef EFIBOOT_ZFS
	"zfs",
#endif
#ifdef EFIBOOT_LUA
	"lua",
#endif
#ifdef EFIBOOT_DEBUG
	"debug",
#endif
};

/*
 * What file_system[] in src/conf.c holds, which is not discoverable at run
 * time: struct fs_ops has no name in it.  A file system added there has to be
 * added here too.
 */
static const char * const filesystems[] = {
	"ffsv1", "ffsv2", "msdos", "cd9660", "ext2", "minixfs3",
#ifdef EFIBOOT_ZFS
	"zfs",
#endif
};

static void
printlist(const char *key, const char * const *list, size_t n)
{
	size_t i;

	command_printtab(key, "");
	if (n == 0)
		printf("none");
	for (i = 0; i < n; i++)
		printf("%s%s", i == 0 ? "" : " ", list[i]);
}

void
command_versionbuild(char *arg)
{
	command_version(arg);

	command_printtab("Base", "NetBSD efiboot %s\n", EFIBOOT_BASE_REV);
	printlist("Options", options, __arraycount(options));
	printf(", timeout %d\n", DEFAULT_TIMEOUT);
	printlist("File systems", filesystems, __arraycount(filesystems));
	printf("\n");
	command_printtab("Compiler", "%s\n", EFIBOOT_CC);

	/*
	 * The two lines here that are state rather than build facts, printed
	 * under the names that change them so each line is something that can
	 * be typed back at the prompt.  Both start out "on" and either
	 * boot.cfg or the prompt can have turned them off since: whether the
	 * disks get offered as a menu (src/psmenu.c), and whether this loader
	 * will write to one (src/gptwrite.c).
	 */
	command_printtab("show-ps-menu", "%s\n",
	    psmenu_show_enabled() ? "on" : "off");
	command_printtab("gpt-writeback", "%s\n",
	    gpt_writeback_enabled() ? "on" : "off");
}
