/*
 * ZFS build shim: BLAKE3 is only reachable through a pool that sets
 * checksum=blake3, which this loader does not support.  See skein.h.
 */
#ifndef _EFIBOOT_ZFS_BLAKE3_H
#define _EFIBOOT_ZFS_BLAKE3_H

#include <lib/libsa/stand.h>

#define BLAKE3_KEY_LEN		32
#define BLAKE3_OUT_LEN		32

typedef struct {
	uint64_t	opaque[64];
} BLAKE3_CTX;

static inline void
Blake3_InitKeyed(BLAKE3_CTX *ctx, const uint8_t *key)
{
	panic("zfs: checksum=blake3 is not supported");
}

static inline void
Blake3_Update(BLAKE3_CTX *ctx, const void *input, size_t len)
{
	panic("zfs: checksum=blake3 is not supported");
}

static inline void
Blake3_Final(const BLAKE3_CTX *ctx, uint8_t *out)
{
	panic("zfs: checksum=blake3 is not supported");
}

#endif /* !_EFIBOOT_ZFS_BLAKE3_H */
