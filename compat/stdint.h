/*
 * Stand-in for the <stdint.h> the NetBSD sysroot would provide, for code
 * (gnu-efi) that includes it.  Same content as NetBSD's include/stdint.h:
 * everything comes from the kernel side header.
 */
#ifndef _EFIBOOT_COMPAT_STDINT_H
#define _EFIBOOT_COMPAT_STDINT_H
#include <sys/stdint.h>
#endif
