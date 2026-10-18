/*
 * Send FreeBSD kernels to exec_freebsd(), everything else to efiboot's own
 * loader.
 *
 * boot.c's command table lives in a vendored file, so instead of adding a
 * "freebsd" command there, this provides exec_netbsd() and the vendored
 * sys/stand/efiboot/exec.c is built with -Dexec_netbsd=<the name below>.
 * The normal "boot" command, boot.cfg entries and the menu therefore all
 * boot a FreeBSD kernel with no special syntax.
 */

#include <sys/param.h>

#include "efiboot.h"

#include <lib/libsa/stand.h>

#include "efifreebsd.h"

int
exec_netbsd(const char *fname, const char *args)
{

	if (exec_freebsd_probe(fname))
		return exec_freebsd(fname, args);

	return EFIBOOT_EXEC_NETBSD_IMPL(fname, args);
}
