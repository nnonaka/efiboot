/* ZFS build shim: what sys/cddl/boot/zfs/gzip.c uses out of zutil.h. */
#ifndef _EFIBOOT_ZFS_ZUTIL_H
#define _EFIBOOT_ZFS_ZUTIL_H
#include <../common/dist/zlib/zlib.h>
#ifndef DEF_WBITS
#define DEF_WBITS	MAX_WBITS
#endif
#endif
