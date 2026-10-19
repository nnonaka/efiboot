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

static bool	zfsbe_pool(char *, size_t);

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

/*
 * Every boot environment of every pool, for something other than printing
 * -- the Lua menu asks through loader.bootenvs().  The marks are the two
 * that decide a default: the pool's bootfs, and a bootonce if it has one.
 */
struct zfsbe_walk {
	void	(*cb)(const char *pool, const char *be, bool bootfs,
		    bool bootonce, void *);
	void	*arg;
	const char *pool;
	const char *dflt;
	const char *once;
};

static void
zfsbe_walk_one(const char *name, void *arg)
{
	struct zfsbe_walk *w = arg;
	char full[ZFSBE_MAXNAME];

	snprintf(full, sizeof(full), "%s/%s/%s", w->pool, ZFSBE_ROOT, name);
	(*w->cb)(w->pool, full,
	    w->dflt != NULL && strcmp(full, w->dflt) == 0,
	    w->once != NULL && strcmp(full, w->once) == 0, w->arg);
}

static void
zfsbe_walk_pool(const char *pool, void *arg)
{
	char dflt[ZFSBE_MAXNAME], once[ZFSBE_MAXNAME], root[ZFSBE_MAXNAME];
	struct zfsbe_walk *w = arg;

	w->pool = pool;
	w->dflt = efi_zfs_bootfs(pool, dflt, sizeof(dflt)) == 0 ? dflt : NULL;
	w->once = efi_zfs_bootonce(pool, once, sizeof(once)) == 0 ? once : NULL;

	snprintf(root, sizeof(root), "%s/%s", pool, ZFSBE_ROOT);
	(void)efi_zfs_dataset_foreach(root, zfsbe_walk_one, w);
}

void
zfsbe_foreach(void (*cb)(const char *, const char *, bool, bool, void *),
    void *arg)
{
	struct zfsbe_walk w;

	if (!efi_zfs_available())
		return;

	memset(&w, 0, sizeof(w));
	w.cb = cb;
	w.arg = arg;
	efi_zfs_pool_foreach(zfsbe_walk_pool, &w);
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
 * About to boot this environment: if it is the one a bootonce names, take
 * the bootonce -- read it and clear it, in one write to the pool's label.
 * FreeBSD's loader does this at startup; here it waits until a boot is
 * actually happening, as the GPT write-back does, so that looking at a menu
 * and walking away changes nothing.
 */
void
zfsbe_boot_taken(const char *be)
{
	char pool[ZFSBE_MAXNAME], once[ZFSBE_MAXNAME];

	if (!efi_zfs_writeback_enabled() || !zfsbe_pool(pool, sizeof(pool)))
		return;
	if (efi_zfs_bootonce(pool, once, sizeof(once)) != 0 ||
	    strcmp(once, be) != 0)
		return;

	if (efi_zfs_bootonce_take(pool, once, sizeof(once)) == 0)
		printf("bootenv: %s: bootonce taken\n", be);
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
 * reloadbe [<pool>] -- forget what was read from the pool's bootenv, so
 * that the next question goes to the disk.  FreeBSD's command re-reads the
 * boot environments after something changed them.
 */
void
command_reloadbe(char *arg __unused)
{

	if (!efi_zfs_available()) {
		printf("reloadbe: no ZFS pools\n");
		return;
	}

	efi_zfs_bootenv_reload();
	printf("reloadbe: boot environments will be read again\n");
}

/*
 * bootenv [-o] [<name>|<pool>/ROOT/<name>] -- list them, boot one, or set
 * the bootonce.  A bare
 * name is taken in the pool this loader came from, as "boot" takes a bare
 * path on the default device.
 */
void
command_bootenv(char *arg)
{
	char be[ZFSBE_MAXNAME], cmd[PATH_MAX], pool[ZFSBE_MAXNAME];
	bool once = false;
	int n = 0, rv;

	while (*arg == ' ' || *arg == '\t')
		arg++;
	if (strncmp(arg, "-o", 2) == 0) {
		once = true;
		arg += 2;
		while (*arg == ' ' || *arg == '\t')
			arg++;
	}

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

	/*
	 * -o writes the bootonce and stops: the next boot takes it and
	 * clears it, which is what "once" means.  zfsbootcfg(8) does this
	 * from a running system.
	 */
	if (once) {
		if (pool[0] == '\0') {
			printf("bootenv: name the pool too\n");
			return;
		}
		rv = efi_zfs_bootonce_set(pool, be);
		if (rv == EROFS)
			printf("bootenv: zfs-writeback is off\n");
		else if (rv != 0)
			printf("bootenv: %s: cannot set bootonce: %s\n", be,
			    strerror(rv));
		else
			printf("bootenv: %s will be booted once\n", be);
		return;
	}

	zfsbe_boot_taken(be);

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

/*
 * nvstore -- the pool's non-volatile store, with FreeBSD's option surface
 * (stand/common/nvstore.c):
 *
 *	nvstore -l			the stores there are
 *	nvstore <pool> -l		the keys in one
 *	nvstore <pool> -g <key>		one key
 *	nvstore <pool> -d <key>		forget one
 *	nvstore <pool> <key> <value>	set one
 *
 * A store is a pool, named as the pool is, and the keys live in the nested
 * "<os>:nvstore" list of the bootenv in its labels -- beside the bootonce,
 * not in it.  Setting one writes to the pool, so "zfs-writeback off" stops
 * it, as it stops a bootonce being taken.
 *
 * FreeBSD's command takes "-t <type>" as well; everything this one stores
 * is a string, which is what their loader writes for anything typed at the
 * prompt.
 */
static void
nvstore_usage(void)
{

	printf("usage: nvstore -l\n");
	printf("       nvstore <pool> -l\n");
	printf("       nvstore <pool> -g <key>\n");
	printf("       nvstore <pool> -d <key>\n");
	printf("       nvstore <pool> <key> <value>\n");
}

static void
nvstore_list_one(const char *pool, void *arg)
{
	int *n = arg;

	printf("\t%s\n", pool);
	(*n)++;
}

void
command_nvstore(char *arg)
{
	char pool[ZFSBE_MAXNAME], value[ZFSBE_MAXNAME];
	char *word, *key, *rest;
	int n = 0, rv;

	while (*arg == ' ' || *arg == '\t')
		arg++;

	if (!efi_zfs_available()) {
		printf("nvstore: no ZFS pools\n");
		return;
	}

	if (strcmp(arg, "-l") == 0) {
		printf("stores:\n");
		efi_zfs_pool_foreach(nvstore_list_one, &n);
		if (n == 0)
			printf("\t(none)\n");
		return;
	}

	/* <pool> ... */
	word = arg;
	rest = strchr(arg, ' ');
	if (rest == NULL) {
		nvstore_usage();
		return;
	}
	*rest++ = '\0';
	while (*rest == ' ')
		rest++;
	strlcpy(pool, word, sizeof(pool));

	if (strcmp(rest, "-l") == 0) {
		rv = efi_zfs_nvstore_print(pool);
		if (rv == ENOENT)
			printf("nvstore: %s: nothing stored\n", pool);
		else if (rv != 0)
			printf("nvstore: %s: %s\n", pool, strerror(rv));
		return;
	}

	if (strncmp(rest, "-g", 2) == 0 || strncmp(rest, "-d", 2) == 0) {
		bool del = rest[1] == 'd';

		key = rest + 2;
		while (*key == ' ')
			key++;
		if (*key == '\0') {
			nvstore_usage();
			return;
		}

		if (del) {
			rv = efi_zfs_nvstore_unset(pool, key);
			if (rv == EROFS)
				printf("nvstore: zfs-writeback is off\n");
			else if (rv == ENOENT)
				printf("nvstore: %s: %s: not set\n", pool, key);
			else if (rv != 0)
				printf("nvstore: %s: %s\n", key, strerror(rv));
			return;
		}

		rv = efi_zfs_nvstore_get(pool, key, value, sizeof(value));
		if (rv == 0)
			printf("%s=%s\n", key, value);
		else if (rv == ENOENT)
			printf("nvstore: %s: %s: not set\n", pool, key);
		else
			printf("nvstore: %s: %s\n", key, strerror(rv));
		return;
	}

	/* <key> <value> */
	key = rest;
	rest = strchr(key, ' ');
	if (rest == NULL) {
		nvstore_usage();
		return;
	}
	*rest++ = '\0';
	while (*rest == ' ')
		rest++;

	rv = efi_zfs_nvstore_set(pool, key, rest);
	if (rv == EROFS)
		printf("nvstore: zfs-writeback is off\n");
	else if (rv != 0)
		printf("nvstore: %s: %s\n", key, strerror(rv));
}
