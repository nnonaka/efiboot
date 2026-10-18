/*
 * UEFI native network support for efiboot.
 *
 * Interface between src/conf.c and src/efinet_pxe.c.  The efi_net_* entry
 * points declared in sys/stand/efiboot/efiboot.h keep their meaning, so the
 * rest of the bootloader does not know which backend it is talking to.
 */

#ifndef _EFINET_PXE_H
#define _EFINET_PXE_H

/* "net" device switch entry. */
int	efi_net_dev_open(struct open_file *, ...);
int	efi_net_dev_close(struct open_file *);
int	efi_net_dev_strategy(void *, int, daddr_t, size_t, void *, size_t *);

/*
 * File system on top of the firmware's TFTP (EFI_PXE_BASE_CODE.Mtftp).
 * FS_DEF() declares the entry points the way libsa expects them, which on
 * i386 means __compactcall (regparm(3)) -- hand written prototypes would
 * give FS_OPS() function pointers with the wrong calling convention.
 */
FS_DEF(efi_tftp);

#endif /* !_EFINET_PXE_H */
