/*
 * ZFS support for efiboot: what the rest of the loader calls.
 */

#ifndef _EFIZFS_H
#define _EFIZFS_H

void		efi_zfs_probe(void);
void		efi_zfs_show(void);
bool		efi_zfs_found(void);
bool		efi_zfs_available(void);
const char	*efi_zfs_rootfs(void);

/* "zfs" device switch entry. */
int	efi_zfs_open(struct open_file *, const char *, char **);
int	efi_zfs_dev_open(struct open_file *, ...);
int	efi_zfs_dev_close(struct open_file *);
int	efi_zfs_dev_strategy(void *, int, daddr_t, size_t, void *, size_t *);

/* File system, declared the way libsa wants it (see src/efinet_pxe.h). */
FS_DEF(efi_zfs_fs);

#define ZFSBE_MAXNAME	256	/* pool/ROOT/name, with room to spare */

void	command_lszfs(char *);		/* src/zfs/zfscmd.c */
void	command_bootenv(char *);
bool	zfsbe_menu_default(char *, size_t);
void	zfsbe_boot_taken(const char *);
void	zfsbe_foreach(void (*)(const char *, const char *, bool, bool,
	    void *), void *);

int	efi_zfs_dataset_foreach(const char *, void (*)(const char *, void *),
	    void *);
void	efi_zfs_pool_foreach(void (*)(const char *, void *), void *);
int	efi_zfs_bootfs(const char *, char *, size_t);
int	efi_zfs_bootonce(const char *, char *, size_t);
int	efi_zfs_bootonce_set(const char *, const char *);
int	efi_zfs_bootonce_take(const char *, char *, size_t);
void	efi_zfs_bootenv_reload(void);
bool	efi_zfs_writeback_enabled(void);
void	command_zfswriteback(char *);
void	command_reloadbe(char *);
void	command_nvstore(char *);

int	efi_zfs_nvstore_print(const char *);
int	efi_zfs_nvstore_get(const char *, const char *, char *, size_t);
int	efi_zfs_nvstore_set(const char *, const char *, const char *);
int	efi_zfs_nvstore_unset(const char *, const char *);

extern struct fs_ops zfs_fs_ops;

#endif /* !_EFIZFS_H */
