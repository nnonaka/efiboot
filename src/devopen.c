/*
 * devopen() with ZFS in the chain.
 *
 * Same as sys/stand/efiboot/devopen.c, except that a "zfs:..." path is
 * handed to the ZFS reader first, and the file system used for it is picked
 * the way the net case already does it.
 */

#include "efiboot.h"
#include "efifile.h"
#include "efiblock.h"

#include <lib/libsa/stand.h>

#ifdef EFIBOOT_ZFS
#include "zfs/efizfs.h"
#endif

int
devopen(struct open_file *f, const char *fname, char **file)
{
	int error;

#ifdef EFIBOOT_ZFS
	if (strncmp(fname, "zfs:", 4) == 0) {
		error = efi_zfs_open(f, fname, file);
		if (error == 0) {
			file_system[0] = zfs_fs_ops;
			return 0;
		}
		return error;
	}
#endif

	error = efi_net_open(f, fname, file);
	if (error)
		file_system[0] = null_fs_ops;
	else if (rootpath[0] != '\0')
		file_system[0] = nfs_fs_ops;
	else
		file_system[0] = tftp_fs_ops;

	if (error)
		error = efi_block_open(f, fname, file);
	if (error)
		error = efi_file_open(f, fname);

	return error;
}
