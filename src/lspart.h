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

/* src/lspart.c */
void		command_lspart(char *);
bool		part_is_esp(struct efi_block_part *);
void		part_label(struct efi_block_part *, char *, size_t);
const char	*part_ostype(const char *);
bool		part_glob(const char *, const char *, char *, size_t);
uint64_t	part_bootattr(struct efi_block_part *);
void		part_attrstr(uint64_t, char *, size_t);

/* src/psmenu.c */
void		command_psmenu(char *);
bool		psmenu_bootcmd_dev(const char *, char *, size_t);
void		psmenu_boot_dev(const char *);
void		command_showpsmenu(char *);
bool		psmenu_show_enabled(void);
void		psmenu_auto(void);

/* src/buildinfo.c */
void		command_versionbuild(char *);

#ifdef EFIBOOT_LUA
/* src/lua_efiboot.c */
void		command_lua(char *);
void		lua_runfile(const char *);
bool		lua_automenu(void);
#endif

/* src/gptwrite.c */
int		gpt_bootattr_set(struct efi_block_part *, uint64_t, uint64_t);
int		gpt_bootonce_conv(struct efi_block_dev *);
bool		gpt_writeback_enabled(void);
void		command_gptwriteback(char *);

void		efi_block_readahead_flush(void);	/* efiblock.c */

#endif /* !_EFIBOOT_LSPART_H */
