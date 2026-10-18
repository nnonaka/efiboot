/*
 * "ps-menu": pick a system off the disks and boot it.
 *
 *	> ps-menu
 *	 1. hd1d "FreeBSD11"      FreeBSD
 *	 2. hd1e "FreeBSD12"      FreeBSD
 *	 3. hd1f "FreeBSD13"      FreeBSD
 *	choose 1-3, RETURN for 1, anything else for the prompt: 10 seconds.
 *
 * The partitions are the ones "lspart" lists, less the ones nothing here
 * recognises: a menu entry has to know what to boot.  With exactly one of
 * them there is nothing to choose, so no list is printed and it is booted
 * straight away.  RETURN or the timeout takes the first entry; a digit takes
 * that one; any other key leaves the menu and returns to the prompt.
 *
 *	ps-menu [seconds]	default 10
 *
 * It is also what runs by itself when there is no menu to show -- no
 * boot.cfg anywhere, or one without menu= entries -- unless turned off with
 *
 *	show-ps-menu {on|off}		default on
 *
 * as a boot.cfg line or a command.  See psmenu_auto() at the end of this
 * file and src/bootcfg.c.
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

static void
psmenu_boot(const struct psmenu_entry *e)
{
	static const char * const netbsd[] = { "/netbsd", "/onetbsd" };
	/* not "linux": gcc has that as a predefined macro */
	static const char * const lnx[] = { "/boot/vmlinuz*", "/vmlinuz" };
	static const char * const initrd[] = {
		"/boot/initramfs*", "/boot/initrd.img*", "/boot/initrd*",
		"/initrd.img", "/initrd",
	};
	char cmd[PATH_MAX], kernel[PATH_MAX], extra[PATH_MAX];

	if (strcmp(e->ostype, "NetBSD") == 0) {
		if (!psmenu_find(e->dev, netbsd, __arraycount(netbsd),
		    kernel, sizeof(kernel)))
			goto gone;
		snprintf(cmd, sizeof(cmd), "%s:%s", e->dev, kernel);
		printf("ps-menu: boot %s\n", cmd);
		command_boot(cmd);
		return;
	}

	if (strcmp(e->ostype, "FreeBSD") == 0) {
		snprintf(cmd, sizeof(cmd), "%s:/boot/kernel/kernel", e->dev);
		printf("ps-menu: boot %s\n", cmd);
		command_boot(cmd);
		return;
	}

	if (strcmp(e->ostype, "Linux") == 0) {
		if (!psmenu_find(e->dev, lnx, __arraycount(lnx),
		    kernel, sizeof(kernel)))
			goto gone;
		if (psmenu_find(e->dev, initrd, __arraycount(initrd),
		    extra, sizeof(extra)))
			snprintf(cmd, sizeof(cmd), "%s:%s initrd=%s:%s",
			    e->dev, kernel, e->dev, extra);
		else
			snprintf(cmd, sizeof(cmd), "%s:%s", e->dev, kernel);
		printf("ps-menu: boot %s\n", cmd);
		printf("ps-menu: Linux usually wants a root= argument too\n");
		command_boot(cmd);
		return;
	}

#ifdef EFIBOOT_MULTIBOOT2
	if (strcmp(e->ostype, "MINIX") == 0) {
		snprintf(extra, sizeof(extra), "%s:/boot/minix_default/mod*",
		    e->dev);
		module_add_glob(extra);
		snprintf(cmd, sizeof(cmd), "%s:/boot/minix_default/kernel",
		    e->dev);
		printf("ps-menu: multiboot2 %s\n", cmd);
		printf("ps-menu: MINIX usually wants a rootdevname= argument "
		    "too\n");
		command_multiboot2(cmd);
		return;
	}
#endif

	printf("ps-menu: %s: nothing here boots %s\n", e->dev, e->ostype);
	return;

gone:
	printf("ps-menu: %s: the %s kernel is no longer there\n", e->dev,
	    e->ostype);
}

/*
 * quiet: say nothing when there is nothing to offer.  That is for the
 * automatic use below, where a machine that boots off the network or has no
 * recognisable system on its disks should just carry on as before.
 */
static void
psmenu_run(int timeout, bool quiet)
{
	struct psmenu menu;
	int i, choice;
	char c;

	memset(&menu, 0, sizeof(menu));
	efi_block_foreach_part(psmenu_collect, &menu);

	if (menu.n == 0) {
		if (!quiet)
			printf("ps-menu: nothing to boot; try lspart\n");
		return;
	}

	if (menu.n == 1) {
		/* Nothing to choose: boot it. */
		printf("ps-menu: %s (%s)\n", menu.entry[0].dev,
		    menu.entry[0].ostype);
		psmenu_boot(&menu.entry[0]);
		return;
	}

	for (i = 0; i < menu.n; i++)
		printf("%2d. %-6s %-16s %s\n", i + 1, menu.entry[i].dev,
		    menu.entry[i].label[0] != '\0' ? menu.entry[i].label : "-",
		    menu.entry[i].ostype);

	printf("choose 1-%d, RETURN for 1, anything else for the prompt: ",
	    menu.n);
	c = awaitkey(timeout, 1);
	printf("\n");

	if (c == '\r' || c == '\n' || c == '\0')
		choice = 1;			/* timed out, or RETURN */
	else if (c >= '1' && c < '1' + menu.n)
		choice = c - '0';
	else {
		printf("ps-menu: cancelled\n");
		return;
	}

	psmenu_boot(&menu.entry[choice - 1]);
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
void
psmenu_auto(void)
{
	if (!psmenu_show)
		return;

	psmenu_run(PSMENU_TIMEOUT, true);
}
