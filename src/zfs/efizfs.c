/*
 * ZFS support for efiboot.
 *
 * The pool reader is FreeBSD's, vendored unmodified under freebsd/ (see
 * tools/update-freebsd-zfs.sh).  This file is the part that is ours: it
 * feeds the reader with disk reads done through the firmware, and presents
 * what it finds to libsa as a device ("zfs") plus a file system.
 *
 * Paths look like the ones FreeBSD's loader uses:
 *
 *	zfs:zroot/ROOT/default:/boot/kernel/kernel
 *	zfs:zroot:/boot/kernel/kernel		(the pool's bootfs, or its
 *	zfs:/boot/kernel/kernel			 root dataset; and with only
 *						 one pool, the pool name may
 *						 be left out entirely)
 *
 * Only reading is implemented, which is all a bootloader needs.
 */

#include "efizfs_compat.h"

#include "nvlist.h"
#include "libzfs.h"

/*
 * The reader is one translation unit: zfsimpl.c pulls in zfssubr.c, which
 * pulls in the checksum and compression code.
 */
#include "zfsimpl.c"

#undef ASSERT			/* ours, from the shim; gnu-efi has its own */
#include "efiboot.h"
#include "efizfs.h"

/*
 * The allocator behind efizfs_malloc(): the firmware's pool, which is not
 * limited to the size of efiboot's heap.
 */
void *
efizfs_pool_alloc(size_t len)
{
	EFI_STATUS status;
	void *ptr;

	status = uefi_call_wrapper(BS->AllocatePool, 3, EfiLoaderData, len,
	    &ptr);

	return EFI_ERROR(status) ? NULL : ptr;
}

void
efizfs_pool_free(void *ptr)
{

	(void)uefi_call_wrapper(BS->FreePool, 1, ptr);
}

/*
 * The file system, for devopen() to put at the head of file_system[].  It
 * lives here rather than in conf.c so that the EFIBOOT_NET=libsa
 * configuration, which uses the vendored conf.c, still links.
 */
struct fs_ops zfs_fs_ops = FS_OPS(efi_zfs_fs);

struct efizfs_vdev {
	EFI_BLOCK_IO	*bio;
	EFI_DISK_IO	*dio;
};

struct efizfs_file {
	dnode_phys_t	f_dnode;
	uint64_t	f_objnum;
	off_t		f_seekp;
	struct zfsmount	*f_mount;
};

static bool		 efizfs_probed;
static char		 efizfs_bootds[ZFS_MAXNAMELEN + 8];
			/* "zfs:pool/dataset" of the last dataset opened */

/*
 * Read from a leaf vdev.  Offsets and sizes are not necessarily multiples of
 * the block size, so prefer the Disk I/O protocol, which handles that, and
 * fall back to Block I/O with a bounce buffer.
 */
static int
efizfs_phys_read(vdev_t *vdev __unused, void *priv, off_t offset, void *buf,
    size_t bytes)
{
	struct efizfs_vdev *dev = priv;
	EFI_STATUS status;
	EFI_BLOCK_IO_MEDIA *media;
	UINT64 start, end, nblk;
	UINT32 bsize;
	char *bounce;

	if (dev->dio != NULL) {
		status = uefi_call_wrapper(dev->dio->ReadDisk, 5, dev->dio,
		    dev->bio->Media->MediaId, offset, bytes, buf);
		return EFI_ERROR(status) ? EIO : 0;
	}

	media = dev->bio->Media;
	bsize = media->BlockSize;
	if (bsize == 0)
		return EIO;

	if ((offset % bsize) == 0 && (bytes % bsize) == 0) {
		status = uefi_call_wrapper(dev->bio->ReadBlocks, 5, dev->bio,
		    media->MediaId, offset / bsize, bytes, buf);
		return EFI_ERROR(status) ? EIO : 0;
	}

	start = rounddown2((UINT64)offset, bsize);
	end = roundup2((UINT64)offset + bytes, bsize);
	nblk = end - start;
	bounce = alloc(nblk);
	if (bounce == NULL)
		return ENOMEM;
	status = uefi_call_wrapper(dev->bio->ReadBlocks, 5, dev->bio,
	    media->MediaId, start / bsize, nblk, bounce);
	if (!EFI_ERROR(status))
		memcpy(buf, bounce + (offset - start), bytes);
	dealloc(bounce, nblk);

	return EFI_ERROR(status) ? EIO : 0;
}

/*
 * Writing, which this loader does for one thing only: the pool's bootenv
 * nvlist, where a "bootonce" lives.  vdev_write_bootenv() in the vendored
 * reader lands here through vdev_label_write(), and it writes the label's
 * boot-environment block and nothing else -- not data, not metadata, not a
 * transaction group.  "zfs-writeback off" turns it off.
 *
 * The device is the same one the read path uses (the private pointer is the
 * block device), and the alignment rules are the same as src/gptwrite.c's.
 */
static bool	efizfs_writeback = true;		/* zfs-writeback */

static int
efizfs_phys_write(vdev_t *vdev __unused, off_t offset, void *buf,
    size_t bytes)
{
	struct efizfs_vdev *dev = vdev->v_priv;
	EFI_BLOCK_IO *bio;
	EFI_STATUS status;
	void *abuf, *aligned;
	size_t alloc;

	if (!efizfs_writeback)
		return EROFS;
	if (dev == NULL || dev->bio == NULL)
		return ENXIO;

	bio = dev->bio;
	if (bio->Media->ReadOnly)
		return EROFS;
	if ((offset % bio->Media->BlockSize) != 0 ||
	    (bytes % bio->Media->BlockSize) != 0)
		return EINVAL;

	if (dev->dio != NULL) {
		status = uefi_call_wrapper(dev->dio->WriteDisk, 5, dev->dio,
		    bio->Media->MediaId, offset, bytes, buf);
		return EFI_ERROR(status) ? EIO : 0;
	}

	alloc = bytes;
	if (bio->Media->IoAlign > 1)
		alloc += bio->Media->IoAlign;
	abuf = AllocatePool(alloc);
	if (abuf == NULL)
		return ENOMEM;
	aligned = bio->Media->IoAlign > 1 ?
	    (void *)roundup2((intptr_t)abuf, bio->Media->IoAlign) : abuf;
	memcpy(aligned, buf, bytes);

	status = uefi_call_wrapper(bio->WriteBlocks, 5, bio,
	    bio->Media->MediaId, offset / bio->Media->BlockSize, bytes,
	    aligned);
	if (!EFI_ERROR(status) && bio->FlushBlocks != NULL)
		(void)uefi_call_wrapper(bio->FlushBlocks, 1, bio);

	FreePool(abuf);

	return EFI_ERROR(status) ? EIO : 0;
}

bool
efi_zfs_writeback_enabled(void)
{

	return efizfs_writeback;
}

/*
 * zfs-writeback {on|off}, as a command or an efiboot.cfg line.
 */
void
command_zfswriteback(char *arg)
{

	while (*arg == ' ' || *arg == '\t')
		arg++;

	if (strcmp(arg, "on") == 0 || strcmp(arg, "yes") == 0 ||
	    strcmp(arg, "1") == 0)
		efizfs_writeback = true;
	else if (strcmp(arg, "off") == 0 || strcmp(arg, "no") == 0 ||
	    strcmp(arg, "0") == 0)
		efizfs_writeback = false;
	else if (*arg != '\0') {
		printf("zfs-writeback: %s: want on or off\n", arg);
		return;
	}

	if (*arg == '\0')
		printf("zfs-writeback is %s\n",
		    efizfs_writeback ? "on" : "off");
}

/*
 * How big the device behind a vdev is; the reader needs it to find the two
 * labels at the end of the device.
 */
uint64_t
ldi_get_size(void *priv)
{
	struct efizfs_vdev *dev = priv;
	EFI_BLOCK_IO_MEDIA *media = dev->bio->Media;

	return (uint64_t)(media->LastBlock + 1) * media->BlockSize;
}

/*
 * OpenZFS's list.c calls this from its VERIFY macros.
 */
void
vpanic(const char *fmt, va_list ap)
{

	vprintf(fmt, ap);
	panic("zfs");
}

/*
 * Offer every block device the firmware knows about to the pool reader.  A
 * vdev is usually a partition, which UEFI hands out as its own Block I/O
 * handle, so there is no need to understand partition tables here.
 */
void
efi_zfs_probe(void)
{
	EFI_BLOCK_IO *bio;
	EFI_DISK_IO *dio;
	EFI_HANDLE *handles;
	EFI_STATUS status;
	struct efizfs_vdev *dev;
	spa_t *spa;
	UINTN i, nhandles;

	zfs_init();

	status = LibLocateHandle(ByProtocol, &BlockIoProtocol, NULL,
	    &nhandles, &handles);
	if (EFI_ERROR(status) || nhandles == 0)
		return;

	for (i = 0; i < nhandles; i++) {
		status = uefi_call_wrapper(BS->HandleProtocol, 3, handles[i],
		    &BlockIoProtocol, (void **)&bio);
		if (EFI_ERROR(status) || bio->Media == NULL ||
		    !bio->Media->MediaPresent)
			continue;

		status = uefi_call_wrapper(BS->HandleProtocol, 3, handles[i],
		    &DiskIoProtocol, (void **)&dio);
		if (EFI_ERROR(status))
			dio = NULL;

		dev = alloc(sizeof(*dev));
		if (dev == NULL)
			break;
		dev->bio = bio;
		dev->dio = dio;

		spa = NULL;
		if (vdev_probe(efizfs_phys_read, efizfs_phys_write, dev,
		    &spa) != 0 || spa == NULL) {
			dealloc(dev, sizeof(*dev));
			continue;
		}
	}

	FreePool(handles);
}

void
efi_zfs_show(void)
{
	spa_t *spa;

	if (STAILQ_EMPTY(&zfs_pools)) {
		printf("no ZFS pools found\n");
		return;
	}

	STAILQ_FOREACH(spa, &zfs_pools, spa_link) {
		char dsname[ZFS_MAXNAMELEN];
		uint64_t rootid;

		printf("zfs:%s", spa->spa_name);
		if (zfs_spa_init(spa) == 0 &&
		    zfs_get_root(spa, &rootid) == 0 &&
		    zfs_rlookup(spa, rootid, dsname) == 0 && dsname[0] != '\0')
			printf(" (boots %s/%s)", spa->spa_name, dsname);
		printf("\n");
	}
}

bool
efi_zfs_found(void)
{
	return !STAILQ_EMPTY(&zfs_pools);
}

/*
 * The same, but scanning for pools first if nobody has yet.  Opening a
 * "zfs:" path is what used to trigger the scan; "lszfs" and the menu ask
 * before any path exists, so the trigger lives here now.  The scan is done
 * once -- it reads a label off every block device the firmware has.
 */
bool
efi_zfs_available(void)
{

	if (!efizfs_probed) {
		efizfs_probed = true;
		efi_zfs_probe();
		if (efi_zfs_found())
			efi_zfs_show();
	}

	return efi_zfs_found();
}

/*
 * "pool/dataset", "pool" or "" -- return the pool and the dataset's object
 * number.  With no pool named, the only pool is used.
 */
static int
efizfs_parse_dataset(const char *spec, spa_t **spap, uint64_t *objnum)
{
	char poolname[ZFS_MAXNAMELEN];
	const char *slash;
	spa_t *spa;
	size_t len;
	int rv;

	slash = NULL;
	if (*spec == '\0') {
		spa = STAILQ_FIRST(&zfs_pools);
		if (spa == NULL || STAILQ_NEXT(spa, spa_link) != NULL)
			return ENXIO;	/* no pool, or ambiguous */
	} else {
		slash = strchr(spec, '/');
		len = slash == NULL ? strlen(spec) : (size_t)(slash - spec);
		if (len == 0 || len >= sizeof(poolname))
			return EINVAL;
		memcpy(poolname, spec, len);
		poolname[len] = '\0';

		STAILQ_FOREACH(spa, &zfs_pools, spa_link)
			if (strcmp(spa->spa_name, poolname) == 0)
				break;
		if (spa == NULL)
			return ENXIO;
	}

	if (zfs_spa_init(spa) != 0)
		return EIO;

	slash = strchr(spec, '/');
	if (slash == NULL) {
		/* Whole pool: the bootfs property, or its root dataset. */
		if ((rv = zfs_get_root(spa, objnum)) != 0)
			return rv;
	} else {
		/* The dataset name is relative to the pool's root. */
		if ((rv = zfs_lookup_dataset(spa, slash + 1, objnum)) != 0)
			return rv;
	}

	*spap = spa;

	return 0;
}

/*
 * devsw entry.  efi_zfs_open() has already split the path.
 */
int
efi_zfs_dev_open(struct open_file *f, ...)
{
	struct zfsmount *mount;
	const char *dataset;
	char dsname[ZFS_MAXNAMELEN];
	spa_t *spa;
	uint64_t objnum;
	va_list ap;
	int rv;

	va_start(ap, f);
	dataset = va_arg(ap, const char *);
	va_end(ap);

	rv = efizfs_parse_dataset(dataset, &spa, &objnum);
	if (rv != 0)
		return rv;

	mount = calloc(1, sizeof(*mount));
	if (mount == NULL)
		return ENOMEM;

	rv = zfs_mount_impl(spa, objnum, mount);
	if (rv != 0) {
		free(mount);
		return rv;
	}
	if (mount->objset.os_type != DMU_OST_ZFS) {
		free(mount);
		return EINVAL;
	}

	f->f_devdata = mount;

	/*
	 * Remember what we booted from: exec_freebsd() asks for it after the
	 * file has been closed again, to fill in vfs.root.mountfrom.
	 */
	if (zfs_rlookup(spa, objnum, dsname) == 0)
		snprintf(efizfs_bootds, sizeof(efizfs_bootds), "zfs:%s%s%s",
		    spa->spa_name, dsname[0] != '\0' ? "/" : "", dsname);

	return 0;
}

int
efi_zfs_dev_close(struct open_file *f)
{
	struct zfsmount *mount = f->f_devdata;

	if (mount != NULL)
		free(mount);
	f->f_devdata = NULL;

	return 0;
}

int
efi_zfs_dev_strategy(void *devdata __unused, int rw __unused,
    daddr_t dblk __unused, size_t size __unused, void *buf __unused,
    size_t *rsize __unused)
{
	return EIO;		/* no raw access to a pool */
}

/*
 * "zfs:[pool[/dataset]]:/path", or "zfs:/path" for the only pool.
 */
int
efi_zfs_open(struct open_file *f, const char *fname, char **file)
{
	static char dataset[ZFS_MAXNAMELEN];
	const char *spec, *path;
	size_t len;
	int n, rv;

	if (strncmp(fname, "zfs:", 4) != 0)
		return EINVAL;

	/* Scan for pools the first time someone asks for one. */
	if (!efi_zfs_available())
		return ENXIO;

	spec = fname + 4;
	path = strchr(spec, ':');
	if (path == NULL) {
		/* "zfs:/path": no pool named. */
		if (*spec != '/')
			return EINVAL;
		path = spec;
		len = 0;
	} else {
		len = path - spec;
		path++;
	}
	if (len >= sizeof(dataset))
		return EINVAL;
	memcpy(dataset, spec, len);
	dataset[len] = '\0';

	for (n = 0; n < ndevs; n++)
		if (strcmp(DEV_NAME(&devsw[n]), "zfs") == 0) {
			f->f_dev = &devsw[n];
			break;
		}
	if (n == ndevs)
		return ENXIO;

	rv = DEV_OPEN(f->f_dev)(f, dataset);
	if (rv != 0)
		return rv;

	*file = __UNCONST(path);

	return 0;
}

/*
 * The file system.  All of the work is in the reader; these just keep an
 * offset and hand dnode_read() the right arguments.
 */
__compactcall int
efi_zfs_fs_open(const char *path, struct open_file *f)
{
	struct efizfs_file *fp;
	struct zfsmount *mount;
	int rv;

	if (f->f_dev == NULL || strcmp(DEV_NAME(f->f_dev), "zfs") != 0)
		return EINVAL;

	mount = f->f_devdata;
	if (mount == NULL)
		return ENXIO;

	fp = calloc(1, sizeof(*fp));
	if (fp == NULL)
		return ENOMEM;

	rv = zfs_lookup(mount, path, &fp->f_dnode, &fp->f_objnum);
	if (rv != 0) {
		free(fp);
		return rv;
	}
	fp->f_mount = mount;
	f->f_fsdata = fp;

	return 0;
}

__compactcall int
efi_zfs_fs_close(struct open_file *f)
{
	struct efizfs_file *fp = f->f_fsdata;

	if (fp != NULL)
		free(fp);
	f->f_fsdata = NULL;

	return 0;
}

__compactcall int
efi_zfs_fs_read(struct open_file *f, void *buf, size_t size, size_t *resid)
{
	struct efizfs_file *fp = f->f_fsdata;
	struct stat sb;
	size_t n;
	int rv;

	rv = zfs_dnode_stat(fp->f_mount->spa, &fp->f_dnode, &sb,
	    fp->f_mount->fsid_guid, fp->f_objnum);
	if (rv != 0)
		return rv;

	n = size;
	if (fp->f_seekp + (off_t)n > sb.st_size)
		n = sb.st_size - fp->f_seekp;

	if (n != 0) {
		rv = dnode_read(fp->f_mount->spa, &fp->f_dnode, fp->f_seekp,
		    buf, n);
		if (rv != 0)
			return rv;
		fp->f_seekp += n;
	}

	if (resid != NULL)
		*resid = size - n;

	return 0;
}

__compactcall int
efi_zfs_fs_write(struct open_file *f __unused, void *buf __unused,
    size_t size __unused, size_t *resid __unused)
{
	return EROFS;
}

__compactcall off_t
efi_zfs_fs_seek(struct open_file *f, off_t offset, int where)
{
	struct efizfs_file *fp = f->f_fsdata;
	struct stat sb;
	off_t off;

	if (zfs_dnode_stat(fp->f_mount->spa, &fp->f_dnode, &sb,
	    fp->f_mount->fsid_guid, fp->f_objnum) != 0) {
		errno = EIO;
		return -1;
	}

	switch (where) {
	case SEEK_SET:
		off = offset;
		break;
	case SEEK_CUR:
		off = fp->f_seekp + offset;
		break;
	case SEEK_END:
		off = sb.st_size + offset;
		break;
	default:
		errno = EINVAL;
		return -1;
	}
	if (off < 0) {
		errno = EINVAL;
		return -1;
	}
	fp->f_seekp = off;

	return fp->f_seekp;
}

__compactcall int
efi_zfs_fs_stat(struct open_file *f, struct stat *sb)
{
	struct efizfs_file *fp = f->f_fsdata;

	return zfs_dnode_stat(fp->f_mount->spa, &fp->f_dnode, sb,
	    fp->f_mount->fsid_guid, fp->f_objnum);
}

__compactcall void
efi_zfs_fs_ls(struct open_file *f, const char *pattern)
{
	struct efizfs_file *fp = f->f_fsdata;
	const spa_t *spa = fp->f_mount->spa;
	mzap_phys_t *mz;
	mzap_ent_phys_t *mze;
	struct stat sb;
	size_t size;
	int i;

	if (zfs_dnode_stat(spa, &fp->f_dnode, &sb, fp->f_mount->fsid_guid,
	    fp->f_objnum) != 0 || !S_ISDIR(sb.st_mode)) {
		printf("not a directory\n");
		return;
	}

	size = fp->f_dnode.dn_datablkszsec << SPA_MINBLOCKSHIFT;
	mz = alloc(size);
	if (mz == NULL)
		return;

	if (dnode_read(spa, &fp->f_dnode, 0, mz, size) != 0 ||
	    mz->mz_block_type != ZBT_MICRO) {
		/* fat ZAP: too much machinery for a directory listing */
		printf("(directory too large to list)\n");
		dealloc(mz, size);
		return;
	}

	for (i = 0; i < (int)(size / MZAP_ENT_LEN) - 1; i++) {
		mze = &mz->mz_chunk[i];
		if (mze->mze_name[0] == '\0')
			continue;
		if (pattern != NULL && *pattern != '\0' &&
		    fnmatch(pattern, mze->mze_name) != 0)
			continue;
		printf("%s\n", mze->mze_name);
	}

	dealloc(mz, size);
}

/*
 * What to tell a FreeBSD kernel to mount as root, for the dataset we booted
 * from: "zfs:pool/dataset".  Returns NULL if we did not boot from ZFS.
 */
const char *
efi_zfs_rootfs(void)
{

	return efizfs_bootds[0] != '\0' ? efizfs_bootds : NULL;
}

/*
 * -------------------------------------------------------------------------
 * Datasets and boot environments.
 *
 * FreeBSD's loader can list the datasets in a pool ("lszfs") and offer the
 * boot environments under <pool>/ROOT as things to boot, defaulting to the
 * one the pool's bootfs property names and honouring a bootonce left in the
 * pool's bootenv.  All of that is reading, and the reader below is the one
 * FreeBSD uses, so it is the same answers from the same code.
 *
 * What is deliberately not here is the writing half.  FreeBSD clears a
 * bootonce by rewriting the pool's bootenv nvlist
 * (zfs_get_bootonce_spa() does it as a side effect of reading, which is why
 * this file does not call it); efizfs_phys_write() returns EROFS and this
 * loader writes nothing to a pool.  So "bootonce" here means "offered
 * first", not "offered once" -- doc/support-freebsd.md says so.
 *
 * These live in this file because it is the translation unit that includes
 * zfsimpl.c, and everything below is reached through static functions in
 * there.
 */

/* zfs_callback_dataset() takes a callback with no argument of its own. */
static void	(*efizfs_ds_cb)(const char *, void *);
static void	 *efizfs_ds_arg;

static int
efizfs_ds_trampoline(const char *name, uint64_t objnum __unused)
{

	if (efizfs_ds_cb != NULL)
		(*efizfs_ds_cb)(name, efizfs_ds_arg);

	return 0;
}

/*
 * The datasets directly under <spec>, which is a pool ("zroot") or a
 * dataset in one ("zroot/ROOT").  Names are the last component only, as ZFS
 * stores them.
 */
int
efi_zfs_dataset_foreach(const char *spec, void (*cb)(const char *, void *),
    void *arg)
{
	char poolname[ZFS_MAXNAMELEN];
	const char *slash;
	spa_t *spa;
	uint64_t objnum;
	size_t len;
	int rv;

	/*
	 * Not efizfs_parse_dataset(): a bare pool name means the pool's
	 * bootfs there, which is what booting wants, while listing wants the
	 * pool's own root dataset -- "lszfs zroot" should show ROOT, usr, var
	 * and the rest, not the children of zroot/ROOT/default.
	 */
	slash = strchr(spec, '/');
	len = slash == NULL ? strlen(spec) : (size_t)(slash - spec);
	if (len == 0 || len >= sizeof(poolname))
		return EINVAL;
	memcpy(poolname, spec, len);
	poolname[len] = '\0';

	STAILQ_FOREACH(spa, &zfs_pools, spa_link)
		if (strcmp(spa->spa_name, poolname) == 0)
			break;
	if (spa == NULL)
		return ENXIO;
	if (zfs_spa_init(spa) != 0)
		return EIO;

	rv = zfs_lookup_dataset(spa, slash != NULL ? slash + 1 : "", &objnum);
	if (rv != 0)
		return rv;

	efizfs_ds_cb = cb;
	efizfs_ds_arg = arg;
	rv = zfs_callback_dataset(spa, objnum, efizfs_ds_trampoline);
	efizfs_ds_cb = NULL;
	efizfs_ds_arg = NULL;

	return rv;
}

/*
 * The pools, by name.
 */
void
efi_zfs_pool_foreach(void (*cb)(const char *, void *), void *arg)
{
	spa_t *spa;

	STAILQ_FOREACH(spa, &zfs_pools, spa_link)
		(*cb)(spa->spa_name, arg);
}

/*
 * The dataset the pool's bootfs property names -- the default boot
 * environment -- as "pool/dataset", or NULL.  zfs_get_root() is what
 * resolves bootfs, and zfs_rlookup() turns the object number back into a
 * name.
 */
int
efi_zfs_bootfs(const char *pool, char *buf, size_t buflen)
{
	char name[ZFS_MAXNAMELEN];
	spa_t *spa;
	uint64_t objnum, rootnum;
	int rv;

	rv = efizfs_parse_dataset(pool, &spa, &objnum);
	if (rv != 0)
		return rv;

	/* The pool's own root dataset: bootfs unset points here. */
	if (zfs_lookup_dataset(spa, "", &rootnum) == 0 && objnum == rootnum)
		return ENOENT;

	if (zfs_rlookup(spa, objnum, name) != 0)
		return ENOENT;

	snprintf(buf, buflen, "%s%s%s", spa->spa_name,
	    name[0] != '\0' ? "/" : "", name);

	return 0;
}

/*
 * A bootonce left in the pool's bootenv nvlist, as "pool/dataset".  Read
 * only: zfs_get_bootonce_spa() would clear it, which needs a write.
 */
int
efi_zfs_bootonce(const char *pool, char *buf, size_t buflen)
{
	static const char * const keys[] = {
		OS_BOOTONCE, FREEBSD_BOOTONCE, ILLUMOS_BOOTONCE,
	};
	nvlist_t *benv;
	spa_t *spa;
	uint64_t objnum;
	char *value;
	int size, rv;
	size_t n;

	rv = efizfs_parse_dataset(pool, &spa, &objnum);
	if (rv != 0)
		return rv;

	if ((rv = zfs_get_bootenv_spa(spa, &benv)) != 0)
		return rv;

	for (n = 0; n < __arraycount(keys); n++) {
		value = NULL;
		if (nvlist_find(benv, keys[n], DATA_TYPE_STRING, NULL, &value,
		    &size) == 0 && size > 0) {
			strlcpy(buf, value, buflen);
			return 0;
		}
	}

	return ENOENT;
}

/*
 * Set a bootonce, as zfsbootcfg(8) does from a running system: the pool's
 * bootenv nvlist gains a "bootonce" naming a dataset, and the next boot
 * takes it.  FreeBSD's loader can write the same nvlist through its
 * "nvstore" commands.
 */
int
efi_zfs_bootonce_set(const char *pool, const char *dataset)
{
	nvlist_t *benv;
	spa_t *spa;
	uint64_t objnum;
	int rv;

	if (!efizfs_writeback)
		return EROFS;

	rv = efizfs_parse_dataset(pool, &spa, &objnum);
	if (rv != 0)
		return rv;

	if (zfs_get_bootenv_spa(spa, &benv) != 0 || benv == NULL) {
		benv = nvlist_create(NV_UNIQUE_NAME);
		if (benv == NULL)
			return ENOMEM;
	}

	(void)nvlist_remove(benv, OS_BOOTONCE, DATA_TYPE_STRING);
	rv = nvlist_add_string(benv, OS_BOOTONCE, dataset);
	if (rv != 0)
		return rv;

	return zfs_set_bootenv_spa(spa, benv);
}

/*
 * Take the bootonce: hand back what it names and remove it from the pool,
 * which is what makes it happen once.  zfs_get_bootonce_spa() does both --
 * FreeBSD's loader calls it at startup, this loader when it is about to
 * boot, the same moment the GPT write-back happens (src/gptwrite.c).
 */
int
efi_zfs_bootonce_take(const char *pool, char *buf, size_t buflen)
{
	spa_t *spa;
	uint64_t objnum;
	int rv;

	rv = efizfs_parse_dataset(pool, &spa, &objnum);
	if (rv != 0)
		return rv;

	if (!efizfs_writeback) {
		/* Read it without consuming: the write is turned off. */
		return efi_zfs_bootonce(pool, buf, buflen);
	}

	return zfs_get_bootonce_spa(spa, OS_BOOTONCE, buf, buflen);
}

/*
 * Forget what was read about a pool, so that the next question goes to the
 * disk: FreeBSD's "reloadbe".
 */
void
efi_zfs_bootenv_reload(void)
{
	spa_t *spa;

	STAILQ_FOREACH(spa, &zfs_pools, spa_link)
		spa->spa_bootenv = NULL;
}

/*
 * The pool's non-volatile store: FreeBSD's "nvstore".
 *
 * The bootenv nvlist in the pool's labels has a nested list under
 * "<os>:nvstore" (OS_NVSTORE), and that is the store their loader's
 * nvstore commands read and write -- key/value pairs that survive a
 * reboot, beside the bootonce at the root of the same nvlist.
 *
 * Everything here is the vendored reader's nvlist code; what this file
 * supplies is the write underneath (efizfs_phys_write) and these four
 * operations over it.
 */
static int
efizfs_nvstore_get_list(const char *pool, spa_t **spap, nvlist_t **benvp,
    nvlist_t **nvp, bool create)
{
	uint64_t objnum;
	nvlist_t *nv;
	int rv;

	rv = efizfs_parse_dataset(pool, spap, &objnum);
	if (rv != 0)
		return rv;

	if (zfs_get_bootenv_spa(*spap, benvp) != 0 || *benvp == NULL) {
		if (!create)
			return ENOENT;
		*benvp = nvlist_create(NV_UNIQUE_NAME);
		if (*benvp == NULL)
			return ENOMEM;
	}

	if (nvlist_find(*benvp, OS_NVSTORE, DATA_TYPE_NVLIST, NULL, &nv,
	    NULL) != 0) {
		if (!create)
			return ENOENT;
		nv = nvlist_create(NV_UNIQUE_NAME);
		if (nv == NULL)
			return ENOMEM;
	}

	*nvp = nv;

	return 0;
}

int
efi_zfs_nvstore_print(const char *pool)
{
	nvlist_t *benv, *nv;
	nvp_header_t *nvh;
	spa_t *spa;
	int rv, n = 0;

	rv = efizfs_nvstore_get_list(pool, &spa, &benv, &nv, false);
	if (rv != 0)
		return rv;

	/*
	 * Not nvpair_print(): it formats with "%.*s", which libsa's printf
	 * does not implement -- the names come out as ".*s".  The pair is
	 * laid out as the header, the name as a counted string, then the
	 * value, which is enough to print a string pair plainly.
	 */
	nvh = NULL;
	while ((nvh = nvlist_next_nvpair(nv, nvh)) != NULL) {
		nv_string_t *name;
		nv_pair_data_t *data;
		char key[128], val[256];
		size_t len;

		name = (nv_string_t *)((uintptr_t)nvh + sizeof(*nvh));
		data = (nv_pair_data_t *)NV_ALIGN4((uintptr_t)
		    &name->nv_data[0] + name->nv_size);

		len = name->nv_size;
		if (len >= sizeof(key))
			len = sizeof(key) - 1;
		memcpy(key, name->nv_data, len);
		key[len] = '\0';

		if (data->nv_type == DATA_TYPE_STRING) {
			nv_string_t *sv = (nv_string_t *)&data->nv_data[0];

			len = sv->nv_size;
			if (len >= sizeof(val))
				len = sizeof(val) - 1;
			memcpy(val, sv->nv_data, len);
			val[len] = '\0';
			printf("%s=%s\n", key, val);
		} else {
			printf("%s (type %d, %d element%s)\n", key,
			    data->nv_type, data->nv_nelem,
			    data->nv_nelem == 1 ? "" : "s");
		}
		n++;
	}

	return n == 0 ? ENOENT : 0;
}

int
efi_zfs_nvstore_get(const char *pool, const char *key, char *buf,
    size_t buflen)
{
	nvlist_t *benv, *nv;
	spa_t *spa;
	char *value;
	int size, rv;

	rv = efizfs_nvstore_get_list(pool, &spa, &benv, &nv, false);
	if (rv != 0)
		return rv;

	if (nvlist_find(nv, key, DATA_TYPE_STRING, NULL, &value, &size) != 0)
		return ENOENT;

	strlcpy(buf, value, buflen);

	return 0;
}

/*
 * Set or remove, and commit the whole bootenv back to the labels -- the
 * nested list has to be re-added either way, since it is stored by value.
 */
static int
efizfs_nvstore_commit(spa_t *spa, nvlist_t *benv, nvlist_t *nv)
{
	int rv;

	(void)nvlist_remove(benv, OS_NVSTORE, DATA_TYPE_NVLIST);
	rv = nvlist_add_nvlist(benv, OS_NVSTORE, nv);
	if (rv != 0)
		return rv;

	return zfs_set_bootenv_spa(spa, benv);
}

int
efi_zfs_nvstore_set(const char *pool, const char *key, const char *value)
{
	nvlist_t *benv, *nv;
	spa_t *spa;
	int rv;

	if (!efizfs_writeback)
		return EROFS;

	rv = efizfs_nvstore_get_list(pool, &spa, &benv, &nv, true);
	if (rv != 0)
		return rv;

	(void)nvlist_remove(nv, key, DATA_TYPE_STRING);
	rv = nvlist_add_string(nv, key, value);
	if (rv != 0)
		return rv;

	return efizfs_nvstore_commit(spa, benv, nv);
}

int
efi_zfs_nvstore_unset(const char *pool, const char *key)
{
	nvlist_t *benv, *nv;
	spa_t *spa;
	int rv;

	if (!efizfs_writeback)
		return EROFS;

	rv = efizfs_nvstore_get_list(pool, &spa, &benv, &nv, false);
	if (rv != 0)
		return rv;

	rv = nvlist_remove(nv, key, DATA_TYPE_STRING);
	if (rv != 0)
		return ENOENT;

	return efizfs_nvstore_commit(spa, benv, nv);
}
