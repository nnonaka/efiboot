/*
 * Device and file system tables for the UEFI native network configuration
 * (EFIBOOT_NET=uefi).  Same as sys/stand/efiboot/conf.c except that the "net"
 * device and the TFTP file system come from src/efinet_pxe.c, and there is no
 * NFS client and no libsa netif driver.
 *
 * Based on sys/stand/efiboot/conf.c:
 *	Copyright (c) 2018 Jared McNeill <jmcneill@invisible.ca>
 *	All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include "efiboot.h"
#include "efifile.h"
#include "efiblock.h"

#include <lib/libsa/stand.h>
#include <lib/libsa/ufs.h>
#include <lib/libsa/dosfs.h>
#include <lib/libsa/cd9660.h>
#include <lib/libsa/ext2fs.h>
#include <lib/libsa/minixfs3.h>

#include "efinet_pxe.h"
#ifdef EFIBOOT_ZFS
#include "zfs/efizfs.h"
#endif

struct devsw devsw[] = {
	{ "efifile", efi_file_strategy, efi_file_open, efi_file_close, noioctl },
	{ "efiblock", efi_block_strategy, efi_block_open, efi_block_close, efi_block_ioctl },
	{ "net", efi_net_dev_strategy, efi_net_dev_open, efi_net_dev_close, noioctl },
#ifdef EFIBOOT_ZFS
	{ "zfs", efi_zfs_dev_strategy, efi_zfs_dev_open, efi_zfs_dev_close, noioctl },
#endif
};
int ndevs = __arraycount(devsw);

struct fs_ops file_system[] = {
	FS_OPS(null),
	FS_OPS(ffsv1),
	FS_OPS(ffsv2),
	FS_OPS(dosfs),
	FS_OPS(cd9660),
	/*
	 * libsa builds ext2fs.c and minixfs3.c either way (lib/libsa/Makefile
	 * has them unconditionally), but upstream's conf.c never puts them in
	 * this table, so neither file system could be opened.  The MINIX tree's
	 * conf.c has both, under SUPPORT_EXT2FS and SUPPORT_MINIXFS3; here the
	 * sources are always compiled, so they are always registered.  See
	 * doc/support-minix.md and doc/support-linux.md.
	 */
	FS_OPS(ext2fs),
	FS_OPS(minixfs3),
};
int nfsys = __arraycount(file_system);

struct fs_ops null_fs_ops = FS_OPS(null);
struct fs_ops tftp_fs_ops = FS_OPS(efi_tftp);

/*
 * devopen() picks this when DHCP handed out a root path.  Without libsa's
 * NFS client there is nothing to mount, and efinet_configure() deliberately
 * leaves rootpath empty, so this is only here to satisfy the reference.
 */
struct fs_ops nfs_fs_ops = FS_OPS(null);

