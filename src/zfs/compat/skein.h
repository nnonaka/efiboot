/*
 * ZFS build shim: Skein is only reachable through a pool that sets
 * checksum=skein, which this loader does not support.  Declare just enough
 * for sys/cddl/boot/zfs/skein_zfs.c to compile; the stubs fail loudly rather
 * than returning a wrong checksum.
 */
#ifndef _EFIBOOT_ZFS_SKEIN_H
#define _EFIBOOT_ZFS_SKEIN_H

#include <lib/libsa/stand.h>

typedef struct {
	uint64_t	opaque[16];
} Skein_512_Ctxt_t;

static inline int
Skein_512_InitExt(Skein_512_Ctxt_t *ctx, size_t hashbits, uint64_t treeinfo,
    const uint8_t *key, size_t keybytes)
{
	panic("zfs: checksum=skein is not supported");
	/* NOTREACHED */
	return 0;
}

static inline int
Skein_512_Update(Skein_512_Ctxt_t *ctx, const uint8_t *msg, size_t len)
{
	panic("zfs: checksum=skein is not supported");
	/* NOTREACHED */
	return 0;
}

static inline int
Skein_512_Final(Skein_512_Ctxt_t *ctx, uint8_t *hash)
{
	panic("zfs: checksum=skein is not supported");
	/* NOTREACHED */
	return 0;
}

#endif /* !_EFIBOOT_ZFS_SKEIN_H */
