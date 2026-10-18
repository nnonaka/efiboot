/* ZFS build shim: lz4.c's asserts, mapped onto libsa's panic(). */
#ifndef _EFIBOOT_ZFS_ASSERT_H
#define _EFIBOOT_ZFS_ASSERT_H
#include <lib/libsa/stand.h>
#ifndef assert
#define assert(x)	do {						\
	if (!(x))							\
		panic("%s:%d: assertion failed: %s", __FILE__,		\
		    __LINE__, #x);					\
} while (/*CONSTCOND*/0)
#endif
#endif
