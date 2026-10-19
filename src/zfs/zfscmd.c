/*
 * "lszfs" and "bootenv": the pool and boot-environment commands FreeBSD's
 * loader has.
 *
 *	> lszfs
 *	zroot
 *	> lszfs zroot
 *	ROOT
 *	tmp
 *	usr
 *	> bootenv
 *	   zroot/ROOT/default			<- bootfs
 *	   zroot/ROOT/13.2-RELEASE
 *	> bootenv 13.2-RELEASE
 *	bootenv: boot zfs:zroot/ROOT/13.2-RELEASE:/boot/kernel/kernel
 *
 * A boot environment is a dataset under <pool>/ROOT holding a whole system,
 * which is how FreeBSD does upgrades and rollbacks: the pool's bootfs
 * property names the one to boot, and a "bootonce" in the pool's bootenv
 * names one to try next time.  Both are read here (src/zfs/efizfs.c), and
 * neither is written: this loader does not write to a pool, so a bootonce
 * is offered first rather than consumed -- see doc/support-freebsd.md.
 *
 * The listing is what the reader can see, so it is the same answer
 * FreeBSD's loader gives, from the same code.
 */

#include <sys/param.h>

#include "efiboot.h"
#include "lspart.h"
#include "zfs/efizfs.h"

#include <lib/libsa/stand.h>

void	command_boot(char *);		/* boot.c */

#define ZFSBE_ROOT	"ROOT"		/* where boot environments live */

static void
zfscmd_print(const char *name, void *arg __unused)
{

	printf("%s\n", name);
}

/*
 * lszfs [<pool>[/<dataset>]] -- the pools, or what is under one of them.
 */
void
command_lszfs(char *arg)
{

	while (*arg == ' ' || *arg == '\t')
		arg++;

	if (!efi_zfs_available()) {
		printf("lszfs: no ZFS pools\n");
		return;
	}

	if (*arg == '\0') {
		efi_zfs_pool_foreach(zfscmd_print, NULL);
		return;
	}

	if (efi_zfs_dataset_foreach(arg, zfscmd_print, NULL) != 0)
		printf("lszfs: %s: no such pool or dataset\n", arg);
}

struct zfsbe_list {
	const char	*pool;
	const char	*dflt;		/* bootfs, "pool/ROOT/x" */
	const char	*once;		/* bootonce, same form */
	int		n;
};

static void
zfsbe_one(const char *name, void *arg)
{
	struct zfsbe_list *l = arg;
	char full[ZFSBE_MAXNAME];

	snprintf(full, sizeof(full), "%s/%s/%s", l->pool, ZFSBE_ROOT, name);

	printf("   %-40s", full);
	if (l->dflt != NULL && strcmp(full, l->dflt) == 0)
		printf("  <- bootfs");
	if (l->once != NULL && strcmp(full, l->once) == 0)
		printf("  <- bootonce");
	printf("\n");

	l->n++;
}

/*
 * The boot environments of one pool, with the two that are marked.  Returns
 * how many there were.
 */
static int
zfsbe_list_pool(const char *pool)
{
	char dflt[ZFSBE_MAXNAME], once[ZFSBE_MAXNAME], root[ZFSBE_MAXNAME];
	struct zfsbe_list l;

	l.pool = pool;
	l.dflt = efi_zfs_bootfs(pool, dflt, sizeof(dflt)) == 0 ? dflt : NULL;
	l.once = efi_zfs_bootonce(pool, once, sizeof(once)) == 0 ? once : NULL;
	l.n = 0;

	snprintf(root, sizeof(root), "%s/%s", pool, ZFSBE_ROOT);
	if (efi_zfs_dataset_foreach(root, zfsbe_one, &l) != 0)
		return 0;		/* no ROOT: not a boot-environment pool */

	return l.n;
}

static void
zfsbe_list_all(const char *pool, void *arg)
{
	int *total = arg;

	*total += zfsbe_list_pool(pool);
}

/*
 * Which environment to boot when none was named: bootonce if the pool has
 * one, else bootfs.  The same order FreeBSD takes them in.
 */
static bool
zfsbe_default(const char *pool, char *buf, size_t buflen)
{

	if (efi_zfs_bootonce(pool, buf, buflen) == 0)
		return true;

	return efi_zfs_bootfs(pool, buf, buflen) == 0;
}

/*
 * Which pool a bare name, or the menu, is about: the one this loader came
 * from if it did, else the only one there is.  efi_zfs_rootfs() is set when
 * a "zfs:" path has been opened, which at menu time has not happened yet,
 * so the single-pool case is the one that usually answers.
 */
struct zfsbe_pick {
	char	name[ZFSBE_MAXNAME];
	int	n;
};

static void
zfsbe_pick_one(const char *pool, void *arg)
{
	struct zfsbe_pick *p = arg;

	if (p->n++ == 0)
		strlcpy(p->name, pool, sizeof(p->name));
}

static bool
zfsbe_pool(char *buf, size_t buflen)
{
	struct zfsbe_pick p;
	const char *rootfs, *slash;

	rootfs = efi_zfs_rootfs();		/* "zfs:pool/dataset" */
	if (rootfs != NULL) {
		rootfs += 4;			/* past "zfs:" */
		slash = strchr(rootfs, '/');
		strlcpy(buf, rootfs, slash == NULL ? buflen :
		    MIN(buflen, (size_t)(slash - rootfs) + 1));
		return true;
	}

	p.name[0] = '\0';
	p.n = 0;
	efi_zfs_pool_foreach(zfsbe_pick_one, &p);
	if (p.n != 1)
		return false;			/* none, or ambiguous */

	strlcpy(buf, p.name, buflen);

	return true;
}

/*
 * bootenv [<name>|<pool>/ROOT/<name>] -- list them, or boot one.  A bare
 * name is taken in the pool this loader came from, as "boot" takes a bare
 * path on the default device.
 */
void
command_bootenv(char *arg)
{
	char be[ZFSBE_MAXNAME], cmd[PATH_MAX], pool[ZFSBE_MAXNAME];
	int n = 0;

	while (*arg == ' ' || *arg == '\t')
		arg++;

	if (!efi_zfs_available()) {
		printf("bootenv: no ZFS pools\n");
		return;
	}

	if (!zfsbe_pool(pool, sizeof(pool)))
		pool[0] = '\0';

	if (*arg == '\0') {
		efi_zfs_pool_foreach(zfsbe_list_all, &n);
		if (n == 0)
			printf("bootenv: no boot environments "
			    "(no <pool>/%s datasets)\n", ZFSBE_ROOT);
		return;
	}

	if (strchr(arg, '/') != NULL)
		strlcpy(be, arg, sizeof(be));
	else if (pool[0] != '\0')
		snprintf(be, sizeof(be), "%s/%s/%s", pool, ZFSBE_ROOT, arg);
	else {
		printf("bootenv: %s: name the pool too, there is more than "
		    "one\n", arg);
		return;
	}

	snprintf(cmd, sizeof(cmd), "zfs:%s:/boot/kernel/kernel", be);
	printf("bootenv: boot %s\n", cmd);
	command_boot(cmd);
}

/*
 * For src/psmenu.c: the boot environment a pool would boot, so that a ZFS
 * root can be offered beside the partitions.  ZFS is not a partition this
 * loader can probe like the others -- nothing opens "hd0p4:/netbsd" on a
 * freebsd-zfs partition -- so without this a machine that boots ZFS has
 * nothing in the menu at all.
 */
bool
zfsbe_menu_default(char *buf, size_t buflen)
{
	char pool[ZFSBE_MAXNAME];

	if (!efi_zfs_available() || !zfsbe_pool(pool, sizeof(pool)))
		return false;

	return zfsbe_default(pool, buf, buflen);
}
