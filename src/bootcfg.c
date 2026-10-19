/*
 * Where boot.cfg is looked for.
 *
 * sys/stand/efiboot/boot.c works out one path and parses that: the root of
 * the file system this .efi was loaded from (fs<N>:boot.cfg), or, when the
 * firmware will not say which file system that is -- a CD, a PXE boot,
 * firmware that answers nothing useful -- "<default device>:boot.cfg".  One
 * candidate, and nothing else is tried.
 *
 * Two more places are worth looking, and this file adds them by replacing
 * parsebootconf(): the vendored bootmenu.c is built with
 * -Dparsebootconf=parsebootconf_efiboot, so the call in boot.c lands here
 * instead and the real parser is still one call away.  No vendored file is
 * edited.
 *
 * The order, first file that opens wins:
 *
 *	1. next to the loader itself, e.g. fs0:\EFI\BOOT\boot.cfg -- the
 *	   directory the firmware loaded this .efi from, which is where an
 *	   ESP with several loaders in it wants its configuration;
 *	2. the path boot.c worked out (the root of that file system);
 *	3. "<default device>:boot.cfg" -- the device the kernel is expected
 *	   on, which efiblock.c set to the first FFS, ISO9660 or RAID
 *	   partition of the disk this .efi came from.  That is where a normal
 *	   installation keeps boot.cfg: on the root file system, next to the
 *	   kernel, with only the loader on the ESP.
 *
 * (1) is skipped when boot.c took its own fallback, so a CD or a PXE boot
 * behaves exactly as before: the fs<N>: mapping is what cannot be trusted in
 * those cases, and that is the one thing (1) relies on.
 *
 * Only one file is parsed, never two merged: a second boot.cfg would bring a
 * second set of menu entries and its own timeout.
 */

#include <sys/param.h>

#include "efiboot.h"
#include "efifile.h"

#include <lib/libsa/stand.h>
#include <lib/libsa/bootcfg.h>

#include "bootmenu.h"				/* parsebootconf() */
#include "lspart.h"				/* psmenu_auto() */
#include "module.h"
#ifdef EFIBOOT_FDT
#include "overlay.h"
#endif

int	parsebootconf_efiboot(const char *);	/* bootmenu.c, renamed */

#define BOOTCFG_MAXCAND	3
#define BOOTCFG_MAXSZ	32768		/* as bootmenu.c's parsebootconf() */

/*
 * The keys perform_bootcfg() does not know itself.  This is bootmenu.c's
 * do_bootcfg_command(), which is static there, plus "show-ps-menu",
 * "gpt-writeback" and "lua"; a key added to the vendored one has to be
 * added here too,
 * which "diff -u sys/stand/efiboot/bootmenu.c" after a make sync will show.
 */
static void
bootcfg_do_command(const char *cmd, char *arg)
{
	if (strcmp(cmd, BOOTCFG_CMD_LOAD) == 0)
		module_add(arg);
	else if (strcmp(cmd, BOOTCFG_CMD_USERCONF) == 0)
		userconf_add(arg);
#ifdef EFIBOOT_FDT
	else if (strcmp(cmd, "dtoverlay") == 0)
		dtoverlay_add(arg);
#endif
	else if (strcmp(cmd, "show-ps-menu") == 0)
		command_showpsmenu(arg);
	else if (strcmp(cmd, "gpt-writeback") == 0)
		command_gptwriteback(arg);
#ifdef EFIBOOT_LUA
	else if (strcmp(cmd, "lua") == 0)
		lua_runfile(arg);
#endif
}

static bool
bootcfg_readable(const char *path)
{
	int fd;

	fd = open(path, 0);
	if (fd < 0)
		return false;
	(void)close(fd);

	return true;
}

/*
 * "<the directory this .efi was loaded from>boot.cfg", on the file system it
 * was loaded from.  efi_li->FilePath is the file path the firmware was asked
 * for, e.g. \EFI\BOOT\BOOTX64.EFI; efi_file_path() turns a name on that file
 * system into the fs<N>: form that devopen() understands.
 */
static bool
bootcfg_beside_loader(char *buf, size_t buflen)
{
	char name[PATH_MAX], *path, *sep;
	CHAR16 *upath;
	bool ok = false;

	if (efi_li == NULL || efi_li->FilePath == NULL || efi_bootdp == NULL)
		return false;

	upath = DevicePathToStr(efi_li->FilePath);
	if (upath == NULL)
		return false;

	path = NULL;
	if (ucs2_to_utf8(upath, &path) == 0) {
		sep = strrchr(path, '\\');
		if (sep == NULL)
			sep = strrchr(path, '/');
		if (sep != NULL &&
		    (size_t)(sep - path) + 1 + sizeof(BOOTCFG_FILENAME) <=
		    sizeof(name)) {
			memcpy(name, path, (size_t)(sep - path) + 1);
			memcpy(name + (sep - path) + 1, BOOTCFG_FILENAME,
			    sizeof(BOOTCFG_FILENAME));
			ok = efi_file_path(efi_bootdp, name, buf, buflen) == 0;
		}
		FreePool(path);
	}
	FreePool(upath);

	return ok;
}

int
parsebootconf(const char *conf)
{
	char beside[PATH_MAX], ondev[PATH_MAX];
	const char *cand[BOOTCFG_MAXCAND], *dev, *found;
	int n = 0, i, j, error;

	/* 1. next to the loader, unless boot.c distrusted the fs<N>: form */
	if (strncmp(conf, "fs", 2) == 0 &&
	    bootcfg_beside_loader(beside, sizeof(beside)))
		cand[n++] = beside;

	/* 2. what boot.c worked out */
	cand[n++] = conf;

	/* 3. where the kernel is expected */
	dev = get_default_device();
	if (dev != NULL && dev[0] != '\0' &&
	    (size_t)snprintf(ondev, sizeof(ondev), "%s:%s", dev,
	    BOOTCFG_FILENAME) < sizeof(ondev))
		cand[n++] = ondev;

	found = NULL;
	for (i = 0; i < n && found == NULL; i++) {
		for (j = 0; j < i; j++)
			if (strcmp(cand[i], cand[j]) == 0)
				break;
		if (j < i)
			continue;		/* already tried */
		if (!bootcfg_readable(cand[i]))
			continue;
		if (strcmp(cand[i], conf) != 0)
			printf("boot: config %s\n", cand[i]);
		found = cand[i];
	}

	/*
	 * perform_bootcfg() rather than the vendored parsebootconf(), which
	 * is the same call with a command callback this file cannot reach.
	 * With nothing found, the missing file is still handed to it, so it
	 * reports as it always has.
	 */
	error = perform_bootcfg(found != NULL ? found : conf, bootcfg_do_command,
	    BOOTCFG_MAXSZ);

	/*
	 * No menu to show: no boot.cfg at all, or one that defines no menu=
	 * entries.  Upstream would now count down to "netbsd" on the default
	 * device, which on a machine with something else installed is a
	 * countdown to an error message; offer what is on the disks instead
	 * (src/psmenu.c), unless show-ps-menu says not to.  That boots and
	 * never returns, or returns -- nothing recognisable, the user escaped
	 * the menu, or it is turned off -- and the usual auto-boot follows.
	 */
	if (bootcfg_info.nummenu == 0)
		psmenu_auto();

	return error;
}
