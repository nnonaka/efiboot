/*
 * FreeBSD/amd64 boot support.
 *
 * exec_netbsd() in src/exec_hook.c looks at the file first and sends
 * FreeBSD kernels here; everything else goes to efiboot's own loader.
 */

#ifndef _EFIFREEBSD_H
#define _EFIFREEBSD_H

#include <sys/exec_elf.h>

/* sys/amd64/include/vmparam.h */
#define FBSD_KERNBASE		0xffffffff80000000ULL
#define FBSD_KERNLOAD		0x200000ULL	/* KERNBASE + NBPDR */

/* sys/sys/linker.h */
#define MODINFO_END		0x0000
#define MODINFO_NAME		0x0001
#define MODINFO_TYPE		0x0002
#define MODINFO_ADDR		0x0003
#define MODINFO_SIZE		0x0004
#define MODINFO_METADATA	0x8000

#define MODINFOMD_ELFHDR	0x0002
#define MODINFOMD_SSYM		0x0003
#define MODINFOMD_ESYM		0x0004
#define MODINFOMD_ENVP		0x0006
#define MODINFOMD_HOWTO		0x0007
#define MODINFOMD_KERNEND	0x0008
#define MODINFOMD_SHDR		0x0009
#define MODINFOMD_FW_HANDLE	0x000c

/* sys/x86/include/metadata.h */
#define MODINFOMD_EFI_MAP	0x1004
#define MODINFOMD_EFI_FB	0x1005
#define MODINFOMD_MODULEP	0x1006
#define MODINFOMD_EFI_ARCH	0x1008

/* sys/sys/reboot.h, the bits boot_parse_cmdline() would set */
#define FBSD_RB_ASKNAME		0x001
#define FBSD_RB_SINGLE		0x002
#define FBSD_RB_NOSYNC		0x004
#define FBSD_RB_HALT		0x008
#define FBSD_RB_DFLTROOT	0x020
#define FBSD_RB_KDB		0x040
#define FBSD_RB_VERBOSE		0x800
#define FBSD_RB_SERIAL		0x1000
#define FBSD_RB_CDROM		0x2000
#define FBSD_RB_GDB		0x8000
#define FBSD_RB_MUTE		0x10000
#define FBSD_RB_PAUSE		0x100000
#define FBSD_RB_DUAL		0x40000000

/* amd64 page table bits (sys/amd64/include/pmap.h) */
#define PG_V			0x001
#define PG_RW			0x002
#define PG_PS			0x080

#define FBSD_NPTEPG		512	/* entries per page table page */
#define FBSD_NBPDR		(2 * 1024 * 1024)	/* 2MiB page */

#define PAGE_MASK4K		(EFI_PAGE_SIZE - 1)
#define MD_ALIGN(x)		(((x) + PAGE_MASK4K) & ~(uint64_t)PAGE_MASK4K)
#define MOD_ALIGN(x)		(((x) + 7) & ~(uint64_t)7)

struct fbsd_efi_fb {			/* struct efi_fb */
	uint64_t	fb_addr;
	uint64_t	fb_size;
	uint32_t	fb_height;
	uint32_t	fb_width;
	uint32_t	fb_stride;
	uint32_t	fb_mask_red;
	uint32_t	fb_mask_green;
	uint32_t	fb_mask_blue;
	uint32_t	fb_mask_reserved;
};

struct fbsd_efi_map_header {		/* struct efi_map_header */
	uint64_t	memory_size;
	uint64_t	descriptor_size;
	uint32_t	descriptor_version;
};
#define EFISZ		((sizeof(struct fbsd_efi_map_header) + 0xf) & ~0xfUL)

/*
 * One metadata item, in the order they are emitted.  The payload is kept in
 * loader memory until the blob is written out after ExitBootServices.
 */
struct fbsd_md {
	uint32_t	md_type;
	uint32_t	md_size;
	const void	*md_data;
};
#define MAXMD		12

#define FBSD_MAXMODULES	8

/*
 * A pre-13 kernel has to run at physical FBSD_KERNLOAD, which the firmware
 * will not hand out while boot services are up.  It is loaded into a staging
 * area instead and the trampoline copies it down, as loader.efi's
 * efi_copy_finish() does.  len is a multiple of 8 and dst < src.
 */
struct fbsd_copy {
	uint64_t	dst;
	uint64_t	src;
	uint64_t	len;
};

/* A preloaded module (src/fbsd_module.c). */
struct fbsd_module {
	const char	*path;		/* as the user named it */
	uint64_t	addr;		/* loader space */
	uint64_t	size;
	Elf64_Ehdr	ehdr;
	void		*shdr;		/* section headers, with sh_addr set */
	size_t		shdrsz;
};

struct fbsd_kernel {
	/* loader space */
	uint64_t	kstart;		/* first PT_LOAD */
	uint64_t	kend;		/* end of everything loaded so far */
	uint64_t	ssym, esym;	/* symbol blob, 0 if none */
	uint64_t	envp;
	uint64_t	modulep;
	uint64_t	kernend;
	/* physical */
	uint64_t	stage;		/* where kstart is while loading */
	uint64_t	kernphys;	/* where kstart is once the kernel runs */
	uint64_t	offset;		/* stage - kstart */
	uint64_t	entry;		/* ELF entry (virtual) */
	size_t		allocsz;
	const char	*name;
	const char	*args;
	int		howto;
	bool		zfsroot;	/* booted off ZFS */
	bool		legacy;		/* pre-13: must run at FBSD_KERNLOAD */
	struct fbsd_md	md[MAXMD];
	int		nmd;
	struct fbsd_module mod[FBSD_MAXMODULES];
	int		nmod;
};

void	*fbsd_phys(struct fbsd_kernel *, uint64_t);
int	 fbsd_module_load(struct fbsd_kernel *, const char *);

/* src/fbsd_moddep.c */
int		fbsd_module_load_path(struct fbsd_kernel *, const char *);
int		fbsd_module_load_deps(struct fbsd_kernel *, const char *);
void		fbsd_moddep_reset(void);
bool		fbsd_modpath_nth(const char *, int, char *, size_t);
void		fbsd_module_request(const char *);
int		fbsd_modules_pending(struct fbsd_kernel *);

#if defined(EFIBOOT_FDT)
/* src/fbsd_pnp.c */
void		command_pnpautoload(char *);
void		command_pnpmatch(char *);
#endif
int	 fbsd_modules_load(struct fbsd_kernel *);
bool	 fbsd_module_named(const struct fbsd_kernel *, const char *);
char	*strdup_sa(const char *);

/* src/fbsd_conf.c: /boot/loader.conf */
int		 fbsd_conf_load(struct fbsd_kernel *);

bool	exec_freebsd_probe(const char *);
int	exec_freebsd(const char *, const char *);

/* The vendored exec.c is compiled with -Dexec_netbsd=<this>. */
int	EFIBOOT_EXEC_NETBSD_IMPL(const char *, const char *);

/* src/freebsd_tramp.S */
typedef void (*freebsd_tramp_fn)(uint64_t, uint64_t, uint64_t, uint64_t,
	    uint64_t, const struct fbsd_copy *);
extern uintptr_t	freebsd_tramp;
extern uint32_t		freebsd_tramp_size;

/*
 * MODINFO_ARGS is not used by the amd64 kernel (it reads the command line
 * flags out of MODINFOMD_HOWTO), but keep the encoding available.
 */
#define MODINFO_ARGS_UNUSED	0x0005

#endif /* !_EFIFREEBSD_H */
