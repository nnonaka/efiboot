/*
 * ZFS build shim: the ASSERT family OpenZFS's list.c and friends use.  The
 * loader only reads pools, so these check nothing in a release build; the
 * VERIFY forms, which upstream keeps even when debugging is off, panic.
 */
#ifndef _EFIBOOT_ZFS_DEBUG_H
#define _EFIBOOT_ZFS_DEBUG_H

#include <lib/libsa/stand.h>

#undef ASSERT			/* gnu-efi's efidebug.h has one too */

#define VERIFY(x)	do {						\
	if (!(x))							\
		panic("zfs: %s:%d: %s", __FILE__, __LINE__, #x);	\
} while (/*CONSTCOND*/0)
#define VERIFY3_IMPL(l, op, r)	VERIFY((l) op (r))

#define VERIFY3B(l, op, r)	VERIFY3_IMPL(l, op, r)
#define VERIFY3S(l, op, r)	VERIFY3_IMPL(l, op, r)
#define VERIFY3U(l, op, r)	VERIFY3_IMPL(l, op, r)
#define VERIFY3P(l, op, r)	VERIFY3_IMPL(l, op, r)
#define VERIFY0(x)		VERIFY((x) == 0)

#define ASSERT(x)		((void)0)
#define ASSERT3B(l, op, r)	((void)0)
#define ASSERT3S(l, op, r)	((void)0)
#define ASSERT3U(l, op, r)	((void)0)
#define ASSERT3P(l, op, r)	((void)0)
#define ASSERT0(x)		((void)0)
#define ASSERTV(x)
#define IMPLY(a, b)		((void)0)
#define EQUIV(a, b)		((void)0)

#endif /* !_EFIBOOT_ZFS_DEBUG_H */
