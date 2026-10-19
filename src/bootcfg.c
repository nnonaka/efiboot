/*
 * Configuration, in two steps: efiboot.cfg first, then boot.cfg if what is
 * being booted is NetBSD or MINIX.
 *
 * boot.cfg is NetBSD's file.  Its keys are about a NetBSD boot -- menu=,
 * default=, banner=, load=, userconf=, rndseed= -- and MINIX uses the same
 * loader and the same file.  Nothing in it is about FreeBSD or Linux, and
 * this loader boots those too, so the settings that belong to the loader
 * itself have a file of their own:
 *
 *	efiboot.cfg	always read, whatever is being booted.  Keys:
 *
 *			consdev=com0[,speed]	the loader's console
 *			timeout=5		its countdown
 *			show-ps-menu=on|off
 *			gpt-writeback=on|off
 *			lua=<path>		run a Lua script
 *
 *	boot.cfg	read after it, and only when the system on the
 *			device the kernel is expected on is NetBSD or MINIX,
 *			or when nothing recognisable is there to say
 *			otherwise.  Parsed exactly as upstream parses it.
 *
 * So a machine that boots FreeBSD does not have a NetBSD boot.cfg read at
 * it, and one that boots NetBSD behaves as it always did.  Both files are
 * looked for in the same three places (see bootcfg_find() below), and
 * neither has to exist.
 *
 * -------------------------------------------------------------------------
 *
 * Where either file is looked for.  sys/stand/efiboot/boot.c works out one
 * path and parses that: the root of the file system this .efi was loaded
 * from (fs<N>:boot.cfg), or, when the firmware will not say which file
 * system that is -- a CD, a PXE boot, firmware that answers nothing useful
 * -- "<default device>:boot.cfg".  One candidate, and nothing else is tried.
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
 * Only one of each file is parsed, never two merged: a second boot.cfg would
 * bring a second set of menu entries and its own timeout.
 */

#include <sys/param.h>

#include "efiboot.h"
#include "efifile.h"

#include <lib/libsa/stand.h>
#include <lib/libsa/bootcfg.h>

#include "bootmenu.h"				/* parsebootconf() */
#include "lspart.h"				/* psmenu_auto() */
#include "kenv.h"
#ifdef EFIBOOT_ZFS
#include "zfs/efizfs.h"
#endif
#include "module.h"
#ifdef EFIBOOT_FDT
#include "overlay.h"
#endif

int	parsebootconf_efiboot(const char *);	/* bootmenu.c, renamed */
void	command_consdev(char *);		/* x86/efibootx86.c */

#define EFIBOOT_CFG_FILENAME	"efiboot.cfg"
#define EFIBOOT_CFG_MAXSZ	8192	/* ours is a short file */

#define BOOTCFG_MAXCAND	3
#define BOOTCFG_MAXSZ	32768		/* as bootmenu.c's parsebootconf() */

static int	efiboot_cfg_timeout = -1;	/* timeout=, -1 if unset */

static void	efiboot_cfg_command(const char *, char *);

/*
 * The keys perform_bootcfg() does not know itself.  This is bootmenu.c's
 * do_bootcfg_command(), which is static there; a key added to the vendored
 * one has to be added here too, which "diff -u sys/stand/efiboot/bootmenu.c"
 * after a make sync will show.
 *
 * The keys this packaging adds are not here: they belong to efiboot.cfg,
 * and efiboot_cfg_command() below has them.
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
	/*
	 * These moved to efiboot.cfg when the two files were separated.  A
	 * boot.cfg that still has one keeps working -- nobody's machine
	 * should change behaviour because a file was split in two -- but it
	 * says where the setting belongs now.
	 */
	else if (strcmp(cmd, "show-ps-menu") == 0 ||
	    strcmp(cmd, "gpt-writeback") == 0 ||
	    strcmp(cmd, "lua") == 0) {
		printf("boot.cfg: %s belongs in %s now\n", cmd,
		    EFIBOOT_CFG_FILENAME);
		efiboot_cfg_command(cmd, arg);
	}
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
 * "<the directory this .efi was loaded from><name>", on the file system it
 * was loaded from.  efi_li->FilePath is the file path the firmware was asked
 * for, e.g. \EFI\BOOT\BOOTX64.EFI; efi_file_path() turns a name on that file
 * system into the fs<N>: form that devopen() understands.
 */
static bool
bootcfg_beside_loader(const char *file, char *buf, size_t buflen)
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
		    (size_t)(sep - path) + 1 + strlen(file) + 1 <= sizeof(name)) {
			memcpy(name, path, (size_t)(sep - path) + 1);
			strlcpy(name + (sep - path) + 1, file,
			    sizeof(name) - (size_t)(sep - path) - 1);
			ok = efi_file_path(efi_bootdp, name, buf, buflen) == 0;
		}
		FreePool(path);
	}
	FreePool(upath);

	return ok;
}

/*
 * The first of the three places that has <file>, or NULL.  "conf" is the one
 * path boot.c worked out, which names boot.cfg; for any other file the same
 * place is reached by putting the name where boot.cfg's was.
 */
static const char *
bootcfg_find(const char *conf, const char *file, char *buf, size_t buflen)
{
	static char beside[PATH_MAX], atroot[PATH_MAX], ondev[PATH_MAX];
	const char *cand[BOOTCFG_MAXCAND], *dev, *sep;
	int n = 0, i, j;

	/* 1. next to the loader, unless boot.c distrusted the fs<N>: form */
	if (strncmp(conf, "fs", 2) == 0 &&
	    bootcfg_beside_loader(file, beside, sizeof(beside)))
		cand[n++] = beside;

	/* 2. where boot.c looked, with this name */
	sep = strrchr(conf, ':');
	if (sep != NULL && (size_t)(sep - conf) + 1 + strlen(file) + 1 <=
	    sizeof(atroot)) {
		memcpy(atroot, conf, (size_t)(sep - conf) + 1);
		strlcpy(atroot + (sep - conf) + 1, file,
		    sizeof(atroot) - (size_t)(sep - conf) - 1);
		cand[n++] = atroot;
	}

	/*
	 * 3. where the kernel is expected -- but never over the network on a
	 * machine that did not come from there.  efi_net_probe() makes net0
	 * the default device whenever the firmware has an interface, so this
	 * candidate is "net0:<file>" on any ordinary PC; opening it starts a
	 * TFTP transfer, and with no server to answer, the firmware takes the
	 * machine back and PXE-boots it.  Upstream probes exactly one path
	 * and never adds a network open of its own, and neither does this.
	 */
	dev = get_default_device();
	if (dev != NULL && dev[0] != '\0' &&
	    (strncmp(dev, "net", 3) != 0 || strncmp(conf, "net", 3) == 0) &&
	    (size_t)snprintf(ondev, sizeof(ondev), "%s:%s", dev, file) <
	    sizeof(ondev))
		cand[n++] = ondev;

	for (i = 0; i < n; i++) {
		for (j = 0; j < i; j++)
			if (strcmp(cand[i], cand[j]) == 0)
				break;
		if (j < i)
			continue;		/* already tried */
		if (!bootcfg_readable(cand[i]))
			continue;
		strlcpy(buf, cand[i], buflen);
		return buf;
	}

	return NULL;
}

/*
 * efiboot.cfg's keys: this loader's own settings, the ones that are not
 * about the system being booted.
 */
static void
efiboot_cfg_command(const char *key, char *value)
{

	if (strcmp(key, "consdev") == 0) {
		/*
		 * boot.cfg has this key too, but nothing in efiboot reads
		 * what the parser stores: upstream only uses it in the i386
		 * biosboot.  Here it does what the command does.
		 */
		command_consdev(value);
	} else if (strcmp(key, "timeout") == 0) {
		efiboot_cfg_timeout = atoi(value);
	} else if (strcmp(key, "show-ps-menu") == 0) {
		command_showpsmenu(value);
	} else if (strcmp(key, "gpt-writeback") == 0) {
		command_gptwriteback(value);
#ifdef EFIBOOT_ZFS
	} else if (strcmp(key, "zfs-writeback") == 0) {
		command_zfswriteback(value);
#endif
	} else if (strncmp(key, "kenv.", 5) == 0) {
		/*
		 * A FreeBSD kernel tunable, the file's own spelling of
		 * loader.conf's "name=value" -- prefixed so that it cannot
		 * collide with a setting of this loader's.
		 */
		kenv_set(key + 5, value, "efiboot.cfg");
	} else if (strcmp(key, "lua") == 0) {
#ifdef EFIBOOT_LUA
		lua_runfile(value);
#else
		/*
		 * A recognised key rather than an unknown one: the setting is
		 * right, this binary just has no interpreter to run it with.
		 */
		printf("efiboot.cfg: lua: this build has none "
		    "(EFIBOOT_LUA=yes)\n");
#endif
	} else {
		printf("efiboot.cfg: %s: unknown setting\n", key);
	}
}

/*
 * A plain key=value file: one setting per line, "#" to end of line is a
 * comment, blank lines ignored.  Deliberately not perform_bootcfg(), which
 * resets bootcfg_info -- the NetBSD menu state -- every time it is called,
 * and which would accept menu= entries in a file that is not about them.
 */
static bool
efiboot_cfg_parse(const char *path)
{
	char *buf, *line, *next, *key, *value, *p;
	struct stat st;
	size_t size;
	ssize_t n;
	int fd;

	fd = open(path, 0);
	if (fd < 0)
		return false;

	if (fstat(fd, &st) < 0 || st.st_size <= 0 ||
	    st.st_size > EFIBOOT_CFG_MAXSZ)
		size = EFIBOOT_CFG_MAXSZ;	/* fs0: has no stat */
	else
		size = (size_t)st.st_size;

	buf = alloc(size + 1);
	if (buf == NULL) {
		(void)close(fd);
		return false;
	}

	n = read(fd, buf, size);
	(void)close(fd);
	if (n <= 0) {
		dealloc(buf, size + 1);
		return false;
	}
	buf[n] = '\0';

	for (line = buf; line != NULL && *line != '\0'; line = next) {
		next = strchr(line, '\n');
		if (next != NULL)
			*next++ = '\0';

		p = strchr(line, '#');
		if (p != NULL)
			*p = '\0';

		while (*line == ' ' || *line == '\t' || *line == '\r')
			line++;
		for (p = line + strlen(line); p > line; p--)
			if (p[-1] == ' ' || p[-1] == '\t' || p[-1] == '\r')
				p[-1] = '\0';
			else
				break;
		if (*line == '\0')
			continue;

		key = line;
		value = strchr(line, '=');
		if (value == NULL) {
			printf("efiboot.cfg: %s: not key=value\n", key);
			continue;
		}
		*value++ = '\0';
		for (p = key + strlen(key); p > key && p[-1] == ' '; p--)
			p[-1] = '\0';
		while (*value == ' ' || *value == '\t')
			value++;

		efiboot_cfg_command(key, value);
	}

	dealloc(buf, size + 1);

	return true;
}

/*
 * Is boot.cfg this machine's business?  It is NetBSD's file, so: yes when
 * the device the kernel is expected on holds NetBSD or MINIX, and yes when
 * nothing recognisable is there -- a PXE boot, an install CD, a disk this
 * loader cannot read -- since that is where upstream's behaviour has to be
 * kept.  No only when something else is positively known to be there.
 */
static bool
bootcfg_wanted(const char **why)
{
	const char *dev, *ostype;

	dev = get_default_device();
	if (dev == NULL || dev[0] == '\0')
		return true;

	/*
	 * A netbooting machine: the question cannot be asked without a TFTP
	 * transfer for every name part_ostype() knows, and upstream's answer
	 * -- read boot.cfg -- is the right one for a netboot anyway.
	 */
	if (strncmp(dev, "net", 3) == 0)
		return true;

	ostype = part_ostype(dev);
	*why = ostype;
	if (ostype == NULL)
		return true;

	return strcmp(ostype, "NetBSD") == 0 || strcmp(ostype, "MINIX") == 0;
}

int
parsebootconf(const char *conf)
{
	char path[PATH_MAX];
	const char *found, *ostype = NULL;
	int error;

	/* 1. efiboot.cfg, whatever is being booted. */
	found = bootcfg_find(conf, EFIBOOT_CFG_FILENAME, path, sizeof(path));
	if (found != NULL) {
		printf("boot: config %s\n", found);
		(void)efiboot_cfg_parse(found);
	}

	/* 2. boot.cfg, if NetBSD or MINIX is what this machine boots. */
	if (bootcfg_wanted(&ostype)) {
		found = bootcfg_find(conf, BOOTCFG_FILENAME, path,
		    sizeof(path));
		if (found != NULL && strcmp(found, conf) != 0)
			printf("boot: config %s\n", found);

		/*
		 * perform_bootcfg() rather than the vendored parsebootconf(),
		 * which is the same call with a command callback this file
		 * cannot reach.  With nothing found, the missing file is
		 * still handed to it, so it reports as it always has.
		 */
		error = perform_bootcfg(found != NULL ? found : conf,
		    bootcfg_do_command, BOOTCFG_MAXSZ);
	} else {
		/*
		 * boot.cfg is NetBSD's, and this is not a NetBSD machine.
		 * bootcfg_info still has to be set up, since boot.c reads the
		 * timeout out of it, so hand the parser a name that will not
		 * open -- its defaults are what is wanted here.
		 */
		printf("boot: %s on %s; boot.cfg is NetBSD's and is not read\n",
		    ostype, get_default_device());
		error = perform_bootcfg("", bootcfg_do_command, BOOTCFG_MAXSZ);
	}

	/*
	 * efiboot.cfg's timeout, applied after boot.cfg has had its say:
	 * perform_bootcfg() resets bootcfg_info every time, and a boot.cfg
	 * that sets its own timeout is the more specific of the two.
	 */
	if (efiboot_cfg_timeout >= 0 && bootcfg_info.timeout == DEFAULT_TIMEOUT)
		bootcfg_info.timeout = efiboot_cfg_timeout;

	/*
	 * No menu to show: no boot.cfg at all, one that defines no menu=
	 * entries, or a machine where boot.cfg is not read.  Upstream would
	 * now count down to "netbsd" on the default device, which on a
	 * machine with something else installed is a countdown to an error
	 * message; offer what is on the disks instead (src/psmenu.c), unless
	 * show-ps-menu says not to.  That boots and never returns, or returns
	 * -- nothing recognisable, the user escaped the menu, or it is turned
	 * off -- and the usual auto-boot follows.
	 */
	if (bootcfg_info.nummenu == 0)
		psmenu_auto();

	return error;
}
