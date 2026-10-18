/* ZFS build shim: libsa keeps errno and the E* values in stand.h/saerrno.h. */
#ifndef _EFIBOOT_ZFS_ERRNO_H
#define _EFIBOOT_ZFS_ERRNO_H
#include <lib/libsa/stand.h>
#include <lib/libsa/saerrno.h>
#endif
