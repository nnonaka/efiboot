/*
 * "lspart": the partitions this loader can boot from, and what is on them.
 */

#ifndef _EFIBOOT_LSPART_H
#define _EFIBOOT_LSPART_H

/*
 * sys/stand/efiboot/efiblock.h has no include guard, so take the two types
 * by name rather than including it; whoever needs their contents includes it
 * itself.
 */
struct efi_block_dev;
struct efi_block_part;

typedef void (*efi_block_part_fn)(struct efi_block_dev *,
	    struct efi_block_part *, void *);

void	efi_block_foreach_part(efi_block_part_fn, void *);	/* efiblock.c */
void	command_lspart(char *);					/* lspart.c */

#endif /* !_EFIBOOT_LSPART_H */
