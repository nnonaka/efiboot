/*
 * "ps-menu": pick a system off the disks and boot it.
 *
 *	> ps-menu
 *	   1. hd1d "FreeBSD11"      FreeBSD  -
 *	   2. hd1e "FreeBSD12"      FreeBSD  bootme
 *	-> 3. hd1f "FreeBSD13"      FreeBSD  bootme bootonce
 *	choose 1-3, RETURN for 3, anything else for the prompt: 10 seconds.
 *
 * The partitions are the ones "lspart" lists, less the ones nothing here
 * recognises: a menu entry has to know what to boot.  With exactly one of
 * them there is nothing to choose, so no list is printed and it is booted
 * straight away.  RETURN or the timeout takes the default entry, marked
 * "->" and named in the prompt and chosen by the GPT boot attributes (see
 * psmenu_default() below); a digit takes that one; any other key leaves the
 * menu and returns to the prompt.
 *
 *	ps-menu [seconds]	default 10
 *
 * It is also what runs by itself when there is no menu to show -- no
 * boot.cfg anywhere, or one without menu= entries -- unless turned off with
 *
 *	show-ps-menu {on|off}		default on
 *
 * as a boot.cfg line or a command.  See psmenu_auto() at the end of this
 * file and src/bootcfg.c.  With EFIBOOT_LUA=yes, a
 * /boot/lua/loader.lua takes the place of this menu -- see
 * src/lua_efiboot.c and doc/support-lua.md.
 *
 * Booting an entry that has bootonce writes the GPT back the way gptboot
 * does -- see psmenu_writeback() below and src/gptwrite.c, and
 * "gpt-writeback off" to leave disks alone.
 *
 * What each entry boots:
 *
 *	NetBSD		/netbsd (or /onetbsd)
 *	FreeBSD		/boot/kernel/kernel, which reads its own
 *			/boot/loader.conf and preloads the modules in it
 *	MINIX		/boot/minix_default/kernel through multiboot2, with
 *			the modules beside it loaded first
 *	Linux		the newest /boot/vmlinuz* (or /vmlinuz), with a
 *			matching initrd beside it when there is one
 *
 * What it cannot know is the arguments a particular installation wants:
 * Linux normally needs a "root=" and MINIX a "rootdevname=", which only that
 * system's own boot.cfg or loader configuration has.  Boot it from here to
 * get going, use "boot" with arguments when it needs them.  OpenBSD is
 * recognised by "lspart" but not offered here, since this loader cannot boot
 * it at all.
 */

#include <sys/param.h>

#include "efiboot.h"
#include "efiblock.h"
#include "lspart.h"
#include "module.h"
#ifdef EFIBOOT_ZFS
#include "zfs/efizfs.h"
#endif

#include <lib/libsa/stand.h>

#define PSMENU_MAX	9		/* one digit per entry */
#define PSMENU_TIMEOUT	10

static bool	psmenu_show = true;	/* show-ps-menu */

void	command_boot(char *);		/* boot.c */
#ifdef EFIBOOT_MULTIBOOT2
void	command_multiboot2(char *);	/* boot.c */
#endif

struct psmenu_entry {
	char		dev[16];
	char		label[48];
	const char	*ostype;
	uint64_t	attr;		/* bootme/bootonce/bootfailed */
	struct efi_block_dev	*bdev;	/* for the write-back, src/gptwrite.c */
	struct efi_block_part	*bpart;
};

struct psmenu {
	struct psmenu_entry entry[PSMENU_MAX];
	int		n;
};

static void
psmenu_collect(struct efi_block_dev *bdev, struct efi_block_part *bpart,
    void *arg)
{
	struct psmenu *menu = arg;
	struct psmenu_entry *e;
	const char *ostype;
	char devname[16];

	if (menu->n == PSMENU_MAX || part_is_esp(bpart))
		return;

	snprintf(devname, sizeof(devname), "hd%u%c", bdev->index,
	    bpart->index + 'a');

	ostype = part_ostype(devname);
	if (ostype == NULL || strcmp(ostype, "OpenBSD") == 0)
		return;			/* nothing here can boot it */

	e = &menu->entry[menu->n++];
	strlcpy(e->dev, devname, sizeof(e->dev));
	part_label(bpart, e->label, sizeof(e->label));
	e->ostype = ostype;
	e->attr = part_bootattr(bpart);
	e->bdev = bdev;
	e->bpart = bpart;
}

/*
 * The first of a list of candidates that is there, resolved through
 * part_glob() so that a versioned name is found.
 */
static bool
psmenu_find(const char *dev, const char * const *cand, size_t ncand,
    char *buf, size_t buflen)
{
	size_t n;

	for (n = 0; n < ncand; n++)
		if (part_glob(dev, cand[n], buf, buflen))
			return true;

	return false;
}

/*
 * What booting an entry means, as a command line: which kernel each system
 * keeps and where.  Split out of psmenu_boot() so that the per-system
 * knowledge stays in one place and a menu written in Lua can show it --
 * psmenu_bootcmd_dev() below is how src/lua_efiboot.c reaches it, by device
 * name, so that struct psmenu_entry stays inside this file.
 *
 * MINIX is the one that does not fit in a line: its modules have to be
 * loaded before the kernel, so this gives what will be multibooted and
 * psmenu_boot() below does the loading.
 */
static bool
psmenu_bootcmd(const struct psmenu_entry *e, char *buf, size_t buflen)
{
	static const char * const netbsd[] = { "/netbsd", "/onetbsd" };
	/* not "linux": gcc has that as a predefined macro */
	static const char * const lnx[] = { "/boot/vmlinuz*", "/vmlinuz" };
	static const char * const initrd[] = {
		"/boot/initramfs*", "/boot/initrd.img*", "/boot/initrd*",
		"/initrd.img", "/initrd",
	};
	char kernel[PATH_MAX], extra[PATH_MAX];

	if (strcmp(e->ostype, "NetBSD") == 0) {
		if (!psmenu_find(e->dev, netbsd, __arraycount(netbsd),
		    kernel, sizeof(kernel)))
			return false;
		snprintf(buf, buflen, "%s:%s", e->dev, kernel);
		return true;
	}

	if (strcmp(e->ostype, "FreeBSD") == 0) {
#ifdef EFIBOOT_ZFS
		if (strcmp(e->dev, "zfs") == 0) {
			snprintf(buf, buflen, "zfs:%s:/boot/kernel/kernel",
			    e->label);
			return true;
		}
#endif

		snprintf(buf, buflen, "%s:/boot/kernel/kernel", e->dev);
		return true;
	}

	if (strcmp(e->ostype, "Linux") == 0) {
		if (!psmenu_find(e->dev, lnx, __arraycount(lnx),
		    kernel, sizeof(kernel)))
			return false;
		if (psmenu_find(e->dev, initrd, __arraycount(initrd),
		    extra, sizeof(extra)))
			snprintf(buf, buflen, "%s:%s initrd=%s:%s",
			    e->dev, kernel, e->dev, extra);
		else
			snprintf(buf, buflen, "%s:%s", e->dev, kernel);
		return true;
	}

#ifdef EFIBOOT_MULTIBOOT2
	if (strcmp(e->ostype, "MINIX") == 0) {
		snprintf(buf, buflen, "%s:/boot/minix_default/kernel", e->dev);
		return true;
	}
#endif

	return false;
}

static void
psmenu_boot(const struct psmenu_entry *e)
{
	char cmd[PATH_MAX];
#ifdef EFIBOOT_MULTIBOOT2
	char extra[PATH_MAX];
#endif

	if (!psmenu_bootcmd(e, cmd, sizeof(cmd))) {
		if (strcmp(e->ostype, "NetBSD") == 0 ||
		    strcmp(e->ostype, "Linux") == 0)
			printf("ps-menu: %s: the %s kernel is no longer "
			    "there\n", e->dev, e->ostype);
		else
			printf("ps-menu: %s: nothing here boots %s\n", e->dev,
			    e->ostype);
		return;
	}

#ifdef EFIBOOT_MULTIBOOT2
	if (strcmp(e->ostype, "MINIX") == 0) {
		snprintf(extra, sizeof(extra), "%s:/boot/minix_default/mod*",
		    e->dev);
		module_add_glob(extra);
		printf("ps-menu: multiboot2 %s\n", cmd);
		printf("ps-menu: MINIX usually wants a rootdevname= argument "
		    "too\n");
		command_multiboot2(cmd);
		return;
	}
#endif

#ifdef EFIBOOT_ZFS
	/* A ZFS bootonce is taken here, as the GPT one is in psmenu_writeback(). */
	if (strcmp(e->dev, "zfs") == 0)
		zfsbe_boot_taken(e->label);
#endif

	printf("ps-menu: boot %s\n", cmd);
	if (strcmp(e->ostype, "Linux") == 0)
		printf("ps-menu: Linux usually wants a root= argument too\n");
	command_boot(cmd);
}

/*
 * Which entry RETURN and the timeout take, by the rule FreeBSD's gptboot
 * uses (stand/libsa/gpt.c, gptread): of the partitions it would consider,
 * the first with both bootme and bootonce, failing that the first with
 * bootme and not bootonce, failing that simply the first.  Same order here,
 * over the entries this menu is offering; see part_bootattr() in
 * src/lspart.c for the bits and doc/support-freebsd.md for what sets them.
 *
 * The entries are left in device order rather than sorted by this, so the
 * numbering does not move around between boots; the default is marked
 * instead.  Nothing is hidden either: gptboot, having one partition to pick,
 * ignores everything without bootme once anything has it, while a menu is
 * there to be looked at, and the other systems on the disk are still worth
 * offering.
 *
 * What is deliberately missing is the other half of gptboot: it clears
 * bootme before trying a bootonce partition and turns a leftover bootonce
 * into bootfailed, which is what stops a bootonce from being retried for
 * ever.  Writing to the GPT is not something this loader does, so a bootonce
 * entry stays the default until the system itself clears it -- "boot it
 * once" becomes "boot it until told otherwise", and an installation that
 * hangs will be offered again.  bootfailed on its own does not move an entry
 * up or down: gptboot's own fallback does not look at it either.
 */
static int
psmenu_default(const struct psmenu *menu)
{
	const uint64_t both = GPT_ENT_ATTR_BOOTME | GPT_ENT_ATTR_BOOTONCE;
	int i;

	for (i = 0; i < menu->n; i++)
		if ((menu->entry[i].attr & both) == both)
			return i + 1;

	for (i = 0; i < menu->n; i++)
		if ((menu->entry[i].attr & GPT_ENT_ATTR_BOOTME) != 0 &&
		    (menu->entry[i].attr & GPT_ENT_ATTR_BOOTONCE) == 0)
			return i + 1;

	return 1;
}

/*
 * gptboot's write-back, for the entry about to be booted (src/gptwrite.c has
 * the three steps and what they are for).  Steps 1 and 2:
 *
 *	- a bootonce left over from a boot that did not come back becomes
 *	  bootfailed.  gptboot does this when it reads the table, which for
 *	  it is the same moment; here it waits until a boot is actually
 *	  happening, so looking at a menu and walking away writes nothing;
 *	- the chosen entry's bootme is cleared if it has bootonce, which is
 *	  what makes the next boot see a bootonce with no bootme and so know
 *	  that this attempt was made.
 *
 * Only the disk being booted from is touched, as gptboot only ever has the
 * one disk.  Nothing is written for an entry with no bootonce anywhere on
 * its disk, which is every ordinary installation.
 */
static void
psmenu_writeback(const struct psmenu_entry *e)
{
	int nconv;

	if (e->bpart == NULL || e->bpart->type != EFI_BLOCK_PART_GPT ||
	    !gpt_writeback_enabled())
		return;

	nconv = gpt_bootonce_conv(e->bdev);
	if (nconv > 0)
		printf("ps-menu: hd%u: %d stale bootonce -> bootfailed\n",
		    e->bdev->index, nconv);

	if ((e->attr & GPT_ENT_ATTR_BOOTONCE) != 0) {
		printf("ps-menu: %s: bootonce, clearing bootme\n", e->dev);
		(void)gpt_bootattr_set(e->bpart, 0, GPT_ENT_ATTR_BOOTME);
	}
}

/*
 * Step 3: psmenu_boot() came back, so the kernel was not loaded.  gptboot
 * calls gptbootfailed() here, which records the attempt instead of letting
 * it be retried for ever.
 */
static void
psmenu_bootfailed(const struct psmenu_entry *e)
{

	if (e->bpart == NULL || e->bpart->type != EFI_BLOCK_PART_GPT ||
	    !gpt_writeback_enabled())
		return;

	if ((e->attr & GPT_ENT_ATTR_BOOTONCE) == 0)
		return;

	printf("ps-menu: %s: boot failed, marking it bootfailed\n",
	    e->dev);
	(void)gpt_bootattr_set(e->bpart, GPT_ENT_ATTR_BOOTFAILED,
	    GPT_ENT_ATTR_BOOTONCE | GPT_ENT_ATTR_BOOTME);
}

/*
 * Boot an entry, with the write-back around it.  psmenu_boot() returning
 * means the boot failed; a boot that works never comes back.
 */
static void
psmenu_boot_entry(struct psmenu_entry *e)
{

	psmenu_writeback(e);
	psmenu_boot(e);
	psmenu_bootfailed(e);
	e->attr = part_bootattr(e->bpart);
}

/*
 * quiet: say nothing when there is nothing to offer.  That is for the
 * automatic use below, where a machine that boots off the network or has no
 * recognisable system on its disks should just carry on as before.
 */
/*
 * A ZFS root, which is not a partition this loader can probe: nothing opens
 * "hd0d:/boot/kernel/kernel" on a freebsd-zfs partition, so without this a
 * machine that boots ZFS has nothing in the menu.  The entry is the boot
 * environment the pool would boot -- bootonce if it has one, else bootfs --
 * and booting it is the same "boot zfs:..." anyone would type.
 */
#ifdef EFIBOOT_ZFS
static void
psmenu_collect_zfs(struct psmenu *menu)
{
	char be[ZFSBE_MAXNAME];
	struct psmenu_entry *e;

	if (menu->n == PSMENU_MAX || !zfsbe_menu_default(be, sizeof(be)))
		return;

	e = &menu->entry[menu->n++];
	memset(e, 0, sizeof(*e));
	snprintf(e->dev, sizeof(e->dev), "zfs");
	strlcpy(e->label, be, sizeof(e->label));
	e->ostype = "FreeBSD";
}
#endif

static void
psmenu_run(int timeout, bool quiet)
{
	struct psmenu menu;
	char attrs[32];
	int i, choice, dflt;
	char c;

	memset(&menu, 0, sizeof(menu));
	efi_block_foreach_part(psmenu_collect, &menu);
#ifdef EFIBOOT_ZFS
	psmenu_collect_zfs(&menu);
#endif

	if (menu.n == 0) {
		if (!quiet)
			printf("ps-menu: nothing to boot; try lspart\n");
		return;
	}

	if (menu.n == 1) {
		/* Nothing to choose: boot it. */
		printf("ps-menu: %s (%s)\n", menu.entry[0].dev,
		    menu.entry[0].ostype);
		psmenu_boot_entry(&menu.entry[0]);
		return;
	}

	dflt = psmenu_default(&menu);

	for (i = 0; i < menu.n; i++) {
		part_attrstr(menu.entry[i].attr, attrs, sizeof(attrs));
		printf("%s%2d. %-6s %-16s %-8s %s\n",
		    i + 1 == dflt ? "-> " : "   ", i + 1, menu.entry[i].dev,
		    menu.entry[i].label[0] != '\0' ? menu.entry[i].label : "-",
		    menu.entry[i].ostype, attrs);
	}

	printf("choose 1-%d, RETURN for %d, anything else for the prompt: ",
	    menu.n, dflt);
	c = awaitkey(timeout, 1);
	printf("\n");

	if (c == '\r' || c == '\n' || c == '\0')
		choice = dflt;			/* timed out, or RETURN */
	else if (c >= '1' && c < '1' + menu.n)
		choice = c - '0';
	else {
		printf("ps-menu: cancelled\n");
		return;
	}

	psmenu_boot_entry(&menu.entry[choice - 1]);
}

/*
 * For src/lua_efiboot.c: a menu written in Lua asks what the partitions are
 * and what each would boot (loader.bootcommand), then asks for one to be
 * booted (loader.boot) -- which goes through psmenu_boot_entry(), so the
 * gptboot write-back happens there exactly as it does for this menu.
 */
static bool
psmenu_entry_find(const char *devname, struct psmenu_entry *out)
{
	struct psmenu menu;
	int i;

	memset(&menu, 0, sizeof(menu));
	efi_block_foreach_part(psmenu_collect, &menu);

	for (i = 0; i < menu.n; i++)
		if (strcmp(menu.entry[i].dev, devname) == 0) {
			*out = menu.entry[i];
			return true;
		}

	return false;
}

bool
psmenu_bootcmd_dev(const char *devname, char *buf, size_t buflen)
{
	struct psmenu_entry e;

	return psmenu_entry_find(devname, &e) &&
	    psmenu_bootcmd(&e, buf, buflen);
}

void
psmenu_boot_dev(const char *devname)
{
	struct psmenu_entry e;

	if (!psmenu_entry_find(devname, &e)) {
		printf("ps-menu: %s: not a bootable partition\n", devname);
		return;
	}

	psmenu_boot_entry(&e);
}

void
command_psmenu(char *arg)
{
	int timeout = PSMENU_TIMEOUT;

	while (*arg == ' ' || *arg == '\t')
		arg++;
	if (*arg != '\0') {
		timeout = atoi(arg);
		if (timeout < 0)
			timeout = PSMENU_TIMEOUT;
	}

	psmenu_run(timeout, false);
}

/*
 * show-ps-menu {on|off}, as a command or a boot.cfg line.  With no argument
 * it says which it is.
 */
void
command_showpsmenu(char *arg)
{
	while (*arg == ' ' || *arg == '\t')
		arg++;

	if (strcmp(arg, "on") == 0 || strcmp(arg, "yes") == 0 ||
	    strcmp(arg, "1") == 0)
		psmenu_show = true;
	else if (strcmp(arg, "off") == 0 || strcmp(arg, "no") == 0 ||
	    strcmp(arg, "0") == 0)
		psmenu_show = false;
	else if (*arg != '\0') {
		printf("show-ps-menu: %s: want on or off\n", arg);
		return;
	}

	if (*arg == '\0')
		printf("show-ps-menu is %s\n", psmenu_show ? "on" : "off");
}

/*
 * When there is no menu to show (src/bootcfg.c), this is what the loader
 * does instead of counting down to "netbsd" on a device that may not have
 * one.  Silent when there is nothing to offer, and it returns if the user
 * escapes the menu, so the usual auto-boot still follows.
 */
bool
psmenu_show_enabled(void)
{

	return psmenu_show;
}

void
psmenu_auto(void)
{
	if (!psmenu_show)
		return;

#ifdef EFIBOOT_LUA
	/*
	 * A menu written in Lua, where FreeBSD's loader keeps one, takes
	 * precedence: it is there because someone put it there.  Without one
	 * -- the usual case -- this is the menu.
	 */
	if (lua_automenu())
		return;
#endif

	psmenu_run(PSMENU_TIMEOUT, true);
}
