/*
 * FreeBSD/amd64 boot support.
 *
 * exec_netbsd() in src/exec_fbsd_hook.c looks at the file first and sends
 * FreeBSD kernels here; everything else goes to efiboot's own loader.
 */

#ifndef _EFIFREEBSD_H
#define _EFIFREEBSD_H

bool	exec_freebsd_probe(const char *);
int	exec_freebsd(const char *, const char *);

/* The vendored exec.c is compiled with -Dexec_netbsd=<this>. */
int	EFIBOOT_EXEC_NETBSD_IMPL(const char *, const char *);

/* src/freebsd_tramp.S */
typedef void (*freebsd_tramp_fn)(uint64_t, uint64_t, uint64_t, uint64_t,
	    uint64_t);
extern uintptr_t	freebsd_tramp;
extern uint32_t		freebsd_tramp_size;

/*
 * MODINFO_ARGS is not used by the amd64 kernel (it reads the command line
 * flags out of MODINFOMD_HOWTO), but keep the encoding available.
 */
#define MODINFO_ARGS_UNUSED	0x0005

#endif /* !_EFIFREEBSD_H */
