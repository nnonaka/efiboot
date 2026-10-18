/*
 * Pick the loader for the kernel being booted.
 *
 * boot.c's command table lives in a vendored file, so rather than adding
 * commands there, this provides exec_netbsd() and the vendored
 * sys/stand/efiboot/exec.c is built with -Dexec_netbsd=<the name below>.
 * The normal "boot" command, boot.cfg entries and the menu therefore boot
 * whatever the file turns out to be, with no special syntax.
 */

#include <sys/param.h>

#include "efiboot.h"

#include <lib/libsa/stand.h>

#ifdef EFIBOOT_FREEBSD
#include "efifreebsd.h"
#else
/* The vendored exec.c is compiled with -Dexec_netbsd=<this>. */
int	EFIBOOT_EXEC_NETBSD_IMPL(const char *, const char *);
#endif
#ifdef EFIBOOT_LINUX
#include "efilinux.h"
#endif

int
exec_netbsd(const char *fname, const char *args)
{

#ifdef EFIBOOT_FREEBSD
	if (exec_freebsd_probe(fname))
		return exec_freebsd(fname, args);
#endif
#ifdef EFIBOOT_LINUX
	if (exec_linux_probe(fname))
		return exec_linux(fname, args);
#endif

	return EFIBOOT_EXEC_NETBSD_IMPL(fname, args);
}
